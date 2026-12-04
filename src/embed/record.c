#include "internal.h"
#include "runtime/record.h"
#include <string.h>

static void bind_proc(environment_t *env, ast_node_t *name, record_type_t *t, record_operation_t op,
                      size_t field) {
    if (pscm_find_binding(env, identifier_key(name))) pscm_eval_error(name, "duplicate record binding");
    pscm_define(env, identifier_key(name), scm_record_operation(t, op, field));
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
    record_type_t *t = scm_new_record_type(field_count, arity);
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
