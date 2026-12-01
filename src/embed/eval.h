#ifndef PSCM_EVAL_H
#define PSCM_EVAL_H

#ifdef __cplusplus
extern "C" {
#endif
#include "runtime/types.h"

typedef struct pscm_vm pscm_vm;
typedef struct pscm_handle pscm_handle;
typedef struct { char message[512]; } pscm_error;
typedef enum { PSCM_ERROR, PSCM_OK, PSCM_INCOMPLETE } pscm_status;

// All operations on a VM run on one thread. output is borrowed; NULL selects stdout.
pscm_vm *pscm_vm_create(FILE *output, pscm_error *error);
void pscm_vm_destroy(pscm_vm *vm);
typedef struct {
    size_t heap_bytes;    // Includes allocator headers, excludes parser and host allocations.
    size_t source_forms;  // Parsed top-level forms still owned by the VM.
} pscm_memory_stats;
pscm_memory_stats pscm_vm_memory(const pscm_vm *vm);
// Collect between calls. Returns zero if this VM is executing a callback or evaluating.
// Retain host-owned values before collection and release their handles when finished.
int pscm_vm_collect(pscm_vm *vm);
// The budget applies to one outermost evaluation or call, including native re-entry.
// A nonzero poll result requests cancellation on the VM thread.
void pscm_vm_set_budget(pscm_vm *vm, unsigned steps);
void pscm_vm_set_interrupt(pscm_vm *vm, int (*poll)(void *), void *context);
// Submit the accumulated input buffer again when this returns PSCM_INCOMPLETE.
pscm_status pscm_eval(pscm_vm *vm, const char *filename, const char *source,
                      scm_val *result, pscm_error *error);
int pscm_lookup(pscm_vm *vm, const char *name, scm_val *value, pscm_error *error);
int pscm_call(pscm_vm *vm, scm_val procedure, size_t argc, const scm_val *argv,
              scm_val *result, pscm_error *error);
typedef scm_val (*pscm_native_fn)(void *context, size_t argc, const scm_val *argv);
int pscm_register(pscm_vm *vm, const char *name, size_t minimum, size_t maximum,
                  pscm_native_fn function, void *context, pscm_error *error);
// Run a C operation (including allocating Scheme arguments) within the VM error boundary.
int pscm_with_vm(pscm_vm *vm, pscm_native_fn function, void *context, size_t argc,
                  const scm_val *argv, scm_val *result, pscm_error *error);
void pscm_fail(const char *message);
pscm_handle *pscm_retain(pscm_vm *vm, scm_val value);
scm_val pscm_value(const pscm_handle *handle);
void pscm_release(pscm_handle *handle);
void pscm_write_value(FILE *output, scm_val value);
#ifdef __cplusplus
}
#endif
#endif
