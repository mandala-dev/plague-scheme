#ifndef PSCM_PROMISE_H
#define PSCM_PROMISE_H
#include "types.h"

typedef enum { SCM_PROMISE_DELAYED, SCM_PROMISE_LAZY, SCM_PROMISE_READY, SCM_PROMISE_FORWARD } scm_promise_state_t;
typedef struct {
    scm_header_t header;
    scm_promise_state_t state;
    scm_val content;
} scm_promise_t;

int scm_is_promise(scm_val value);
scm_val scm_new_promise(scm_promise_state_t state, scm_val value);
scm_promise_t *scm_promise_root(scm_val value);
void scm_publish_promise(scm_promise_t *promise, scm_val thunk, scm_val result);
scm_val scm_delay_thunk(scm_val thunk);
scm_val scm_delay_force_thunk(scm_val thunk);
scm_val scm_make_promise(scm_val value);
scm_val scm_promise_p(scm_val value);
scm_val scm_compiled_force(scm_val self, scm_val k, size_t argc, const scm_val *argv);
#endif
