#ifndef PSCM_RECORD_H
#define PSCM_RECORD_H
#include "types.h"

typedef struct {
    scm_header_t header;
    size_t fields, arity;
    size_t order[];
} record_type_t;

typedef enum { CONSTRUCT, PREDICATE, ACCESS, MUTATE } record_operation_t;
record_type_t *scm_new_record_type(size_t field_count, size_t arity);
scm_val scm_record_operation(record_type_t *type, record_operation_t op, size_t field);
scm_val scm_record_descriptor(scm_val count, scm_val order);
scm_val scm_record_binding(scm_val type, scm_val op, scm_val field);
#endif
