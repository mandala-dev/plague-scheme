#ifndef PSCM_RUNTIME_SESSION_H
#define PSCM_RUNTIME_SESSION_H

#include "types.h"
#include <setjmp.h>

typedef struct scm_allocation scm_allocation_t;
typedef struct { scm_allocation_t *pending; } scm_marker_t;
typedef void (*scm_trace_fn)(scm_marker_t *, void *);
typedef void (*scm_dispose_fn)(void *);
enum { SCM_HANDLER_LIMIT = 64 };
enum { SCM_CLOSURE_MANAGED_DATA = 1 };
typedef struct {
    scm_val identity, escape_target, escape_value;
    int escaping, escaped, handler_count;
    scm_val handlers[SCM_HANDLER_LIMIT];
} scm_control_t;
typedef struct {
    scm_allocation_t *allocations;
    size_t bytes;
    scm_val symbols[1024];
    scm_host_services_t services;
    scm_val input_port, output_port, error_port;
    scm_control_t control;
} scm_runtime_session_t;

typedef struct scm_error_boundary {
    struct scm_error_boundary *previous;
    scm_runtime_session_t *previous_session;
    jmp_buf jump;
    char *message;
    size_t message_size;
    scm_val *condition;
    int *has_condition;
} scm_error_boundary_t;

void scm_runtime_enter(scm_runtime_session_t *session, scm_error_boundary_t *error);
void scm_runtime_leave(void);
scm_val scm_unhandled_condition(scm_val object, const char *message);
void scm_runtime_clear(scm_runtime_session_t *session);
void *scm_session_alloc(size_t size);
void *scm_session_object(size_t size, scm_trace_fn trace, scm_dispose_fn dispose);
void scm_mark_pointer(scm_marker_t *marker, void *ptr);
void scm_mark_value(scm_marker_t *marker, scm_val value);
void scm_mark_control(scm_marker_t *marker, const scm_control_t *control);
void scm_runtime_collect(scm_runtime_session_t *session, scm_trace_fn roots, void *context);
scm_control_t *scm_control(void);
const scm_host_services_t *scm_services(void);
void scm_session_free(void *pointer);
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noreturn, format(printf, 1, 2)))
#elif defined(_MSC_VER)
__declspec(noreturn)
#endif
void scm_runtime_error(const char *format, ...);
scm_val scm_pack_magnitude(int integer, int64_t coefficient, const uint32_t *limbs, size_t count);

#endif
