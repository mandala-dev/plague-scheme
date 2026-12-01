#include "internal.h"
#include <string.h>

typedef struct {
    scm_header_t header;
    size_t fields, arity;
    size_t order[];
} record_type_t;

typedef struct {
    scm_header_t header;
    record_type_t *type;
    scm_val values[];
} record_t;

typedef enum { CONSTRUCT, PREDICATE, ACCESS, MUTATE } record_operation_t;
typedef struct {
    record_type_t *type;
    record_operation_t op;
    size_t field;
} record_proc_t;

static void trace_record(scm_marker_t *marker, void *data) {
    record_t *r = data;
    scm_mark_pointer(marker, r->type);
    for (size_t i = 0; i < r->type->fields; i++)
        scm_mark_value(marker, r->values[i]);
}

static void trace_proc(scm_marker_t *marker, void *data) {
    scm_mark_pointer(marker, ((record_proc_t *)data)->type);
}

static scm_val record_call(void *data, size_t argc, const scm_val *argv) {
    record_proc_t *p = data;
    record_type_t *t = p->type;
    if (p->op == CONSTRUCT) {
        if (argc != t->arity) scm_runtime_error("record constructor: wrong arity");
        size_t bytes = sizeof(record_t) + t->fields * sizeof(scm_val);
        record_t *r = scm_session_object(bytes, trace_record, NULL);
        r->header = (scm_header_t){.type = SCM_TYPE_RECORD, .size = (uint32_t)bytes};
        r->type = t;
        for (size_t i = 0; i < t->fields; i++)
            r->values[i] = SCM_VOID;
        for (size_t i = 0; i < argc; i++)
            r->values[t->order[i]] = argv[i];
        return scm_from_ptr(r);
    }
    if (argc != (p->op == MUTATE ? 2u : 1u)) scm_runtime_error("record procedure: wrong arity");
    record_t *r =
        scm_is_ptr(argv[0]) && scm_ptr_type(argv[0]) == SCM_TYPE_RECORD ? scm_to_ptr(argv[0]) : NULL;
    if (p->op == PREDICATE) return r && r->type == t ? SCM_TRUE : SCM_FALSE;
    if (!r || r->type != t) scm_runtime_error("record procedure: wrong record type");
    if (p->op == ACCESS) return r->values[p->field];
    r->values[p->field] = argv[1];
    return SCM_VOID;
}

static void bind_proc(environment_t *env, ast_node_t *name, record_type_t *t, record_operation_t op,
                      size_t field) {
    if (pscm_find_binding(env, identifier_key(name))) pscm_eval_error(name, "duplicate record binding");
    record_proc_t *p = scm_session_object(sizeof(*p), trace_proc, NULL);
    *p = (record_proc_t){t, op, field};
    pscm_define(env, identifier_key(name), pscm_managed_procedure(record_call, p));
}

static size_t field_index(ast_node_t *fields, ast_node_t *name) {
    size_t i = 0;
    for (; ast_is_pair(fields); fields = ast_cdr(fields), i++) {
        ast_node_t *field = ast_car(ast_car(fields));
        if (!strcmp(identifier_key(field), identifier_key(name))) return i;
    }
    pscm_eval_error(name, "undeclared record field");
    return 0;
}

void pscm_define_record(environment_t *env, ast_node_t *args) {
    if (env->immutable) scm_runtime_error("cannot define a record in an immutable environment");
    if (pscm_form_length(args, args) < 3)
        pscm_eval_error(args, "expected record type, constructor and predicate");
    ast_node_t *name = ast_car(args), *ctor = ast_car(ast_cdr(args)), *tail = ast_cdr(ast_cdr(args));
    ast_node_t *pred = ast_car(tail), *fields = ast_cdr(tail);
    if (!ast_is_symbol(name) || !ast_is_symbol(pred) || !ast_is_symbol(ast_car(ctor)))
        pscm_eval_error(args, "expected record identifiers");
    size_t arity = pscm_form_length(ctor, ctor) - 1;
    size_t field_count = pscm_form_length(fields, args);
    for (ast_node_t *l = fields; ast_is_pair(l); l = ast_cdr(l)) {
        ast_node_t *field = ast_car(l);
        size_t n = pscm_form_length(field, field);
        if (n < 2 || n > 3) pscm_eval_error(field, "expected field, accessor and optional mutator");
        for (ast_node_t *p = field; ast_is_pair(p); p = ast_cdr(p))
            if (!ast_is_symbol(ast_car(p))) pscm_eval_error(field, "expected a record identifier");
    }
    size_t bytes = sizeof(record_type_t) + arity * sizeof(size_t);
    record_type_t *t = scm_session_alloc(bytes);
    t->header = (scm_header_t){.type = SCM_TYPE_RECORD_TYPE, .size = (uint32_t)bytes};
    t->fields = field_count;
    t->arity = arity;
    size_t i = 0;
    for (ast_node_t *l = ast_cdr(ctor); ast_is_pair(l); l = ast_cdr(l), i++) {
        ast_node_t *id = ast_car(l);
        if (!ast_is_symbol(id)) pscm_eval_error(id, "expected constructor field");
        t->order[i] = field_index(fields, id);
        for (size_t j = 0; j < i; j++)
            if (t->order[i] == t->order[j]) pscm_eval_error(id, "duplicate constructor field");
    }
    i = 0;
    for (ast_node_t *l = fields; ast_is_pair(l); l = ast_cdr(l), i++)
        if (field_index(fields, ast_car(ast_car(l))) != i)
            pscm_eval_error(ast_car(l), "duplicate record field");

    environment_t *prepared = pscm_make_environment(NULL);
    pscm_define(prepared, identifier_key(name), scm_from_ptr(t));
    bind_proc(prepared, ast_car(ctor), t, CONSTRUCT, 0);
    bind_proc(prepared, pred, t, PREDICATE, 0);
    i = 0;
    for (ast_node_t *l = fields; ast_is_pair(l); l = ast_cdr(l), i++) {
        ast_node_t *accessors = ast_cdr(ast_car(l));
        bind_proc(prepared, ast_car(accessors), t, ACCESS, i);
        if (ast_is_pair(ast_cdr(accessors))) bind_proc(prepared, ast_car(ast_cdr(accessors)), t, MUTATE, i);
    }
    pscm_publish_definitions(env, prepared);
}
