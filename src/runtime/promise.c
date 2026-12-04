#include "promise.h"
#include "session.h"

int scm_is_promise(scm_val v) { return scm_is_ptr(v) && scm_ptr_type(v) == SCM_TYPE_PROMISE; }
static void trace_promise(scm_marker_t *mark, void *data) {
    scm_mark_value(mark, ((scm_promise_t *)data)->content);
}
scm_val scm_new_promise(scm_promise_state_t state, scm_val v) {
    scm_promise_t *p = scm_session_object(sizeof(*p), trace_promise, NULL);
    p->header = (scm_header_t){.type = SCM_TYPE_PROMISE, .size = sizeof(*p)};
    p->state = state;
    p->content = v;
    return scm_from_ptr(p);
}

scm_promise_t *scm_promise_root(scm_val v) {
    scm_promise_t *first = scm_to_ptr(v), *p = first;
    while (p->state == SCM_PROMISE_FORWARD)
        p = scm_to_ptr(p->content);
    if (first != p) first->content = scm_from_ptr(p);
    return p;
}

void scm_publish_promise(scm_promise_t *p, scm_val thunk, scm_val result) {
    // A recursive force or a resumed continuation may already have published the result.
    if (p->state != SCM_PROMISE_READY && p->content == thunk) {
        if (p->state == SCM_PROMISE_LAZY) {
            if (!scm_is_promise(result)) scm_runtime_error("delay-force expected a promise");
            scm_promise_t *next = scm_promise_root(result);
            if (next != p) {
                p->state = next->state;
                p->content = next->content;
                next->state = SCM_PROMISE_FORWARD;
                next->content = scm_from_ptr(p);
            }
        } else {
            p->state = SCM_PROMISE_READY;
            p->content = result;
        }
    }
}

scm_val scm_delay_thunk(scm_val thunk) { return scm_new_promise(SCM_PROMISE_DELAYED, thunk); }
scm_val scm_delay_force_thunk(scm_val thunk) { return scm_new_promise(SCM_PROMISE_LAZY, thunk); }

scm_val scm_make_promise(scm_val value) {
    return scm_is_promise(value) ? value : scm_new_promise(SCM_PROMISE_READY, value);
}

scm_val scm_promise_p(scm_val value) {
    return scm_is_promise(value) ? SCM_TRUE : SCM_FALSE;
}

static scm_val force_step(scm_promise_t *p, scm_val k);

static scm_val receive_forced(scm_val self, scm_val result) {
    scm_closure_t *receiver = scm_to_ptr(self);
    scm_promise_t *p = scm_promise_root(receiver->free_vars[0]);
    scm_publish_promise(p, receiver->free_vars[1], result);
    return force_step(p, receiver->free_vars[2]);
}

static scm_val force_step(scm_promise_t *p, scm_val k) {
    if (p->state == SCM_PROMISE_READY) return scm_bounce(k, p->content);
    scm_val value = scm_make_closure((void *)receive_forced, 3);
    scm_closure_t *receiver = scm_to_ptr(value);
    receiver->free_vars[0] = scm_from_ptr(p);
    receiver->free_vars[1] = p->content;
    receiver->free_vars[2] = k;
    return scm_bounce(p->content, value);
}

scm_val scm_compiled_force(scm_val self, scm_val k, size_t argc, const scm_val *argv) {
    (void)self;
    if (argc != 1) scm_runtime_error("force expects one argument");
    if (!scm_is_promise(argv[0])) return scm_bounce(k, argv[0]);
    return force_step(scm_promise_root(argv[0]), k);
}
