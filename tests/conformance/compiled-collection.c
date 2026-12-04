#include "embed/eval.h"
#include "runtime/session.h"
#include <stdlib.h>

/* GNU ld wraps the collector used by the unmodified generated executable. */
static size_t decreases;
static size_t peak_before_collection;

void __real_scm_runtime_collect(scm_runtime_session_t *, scm_trace_fn, void *);
void __wrap_scm_runtime_collect(scm_runtime_session_t *session, scm_trace_fn roots, void *context) {
    size_t before = session->bytes;
    __real_scm_runtime_collect(session, roots, context);
    if (session->bytes < before) decreases++;
    if (before > peak_before_collection) peak_before_collection = before;
}

void __real_pscm_vm_destroy(pscm_vm *);
void __wrap_pscm_vm_destroy(pscm_vm *vm) {
    size_t active_decreases = decreases;
    if (!pscm_vm_collect(vm)) {
        fprintf(stderr, "Final collection failed\n");
        exit(EXIT_FAILURE);
    }
    pscm_memory_stats stats = pscm_vm_memory(vm);
    fprintf(stderr, "%zu active heap decreases, %zu peak bytes, %zu final bytes, %zu source forms\n",
            active_decreases, peak_before_collection, stats.heap_bytes, stats.source_forms);
    if (active_decreases < 100 || peak_before_collection > 4 * 1024 * 1024 ||
        stats.heap_bytes > 1024 * 1024 || stats.source_forms != 0)
        exit(EXIT_FAILURE);
    __real_pscm_vm_destroy(vm);
}
