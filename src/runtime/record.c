#include "record.h"
#include "session.h"

typedef struct {
    scm_header_t header;
    record_type_t *type;
    scm_val values[];
} record_t;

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

record_type_t *scm_new_record_type(size_t field_count, size_t arity) {
    size_t bytes = sizeof(record_type_t) + arity * sizeof(size_t);
    record_type_t *t = scm_session_alloc(bytes);
    t->header = (scm_header_t){.type = SCM_TYPE_RECORD_TYPE, .size = (uint32_t)bytes};
    t->fields = field_count;
    t->arity = arity;
    return t;
}

scm_val scm_record_operation(record_type_t *t, record_operation_t op, size_t field) {
    record_proc_t *p = scm_session_object(sizeof(*p), trace_proc, NULL);
    *p = (record_proc_t){t, op, field};
    scm_val proc = scm_make_array_proc(record_call, p);
    ((scm_closure_t *)scm_to_ptr(proc))->header.flags |= SCM_CLOSURE_MANAGED_DATA;
    return proc;
}

// The compiler emits constant field indices after checking the declaration.
scm_val scm_record_descriptor(scm_val count, scm_val order) {
    scm_vector_t *v = scm_to_ptr(order);
    record_type_t *t = scm_new_record_type((size_t)scm_to_fixnum(count), v->length);
    for (size_t i = 0; i < v->length; i++) t->order[i] = (size_t)scm_to_fixnum(v->elements[i]);
    return scm_from_ptr(t);
}

scm_val scm_record_binding(scm_val type, scm_val op, scm_val field) {
    return scm_record_operation(scm_to_ptr(type), (record_operation_t)scm_to_fixnum(op),
                                (size_t)scm_to_fixnum(field));
}
