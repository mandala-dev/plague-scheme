#ifndef PSCM_EVAL_H
#define PSCM_EVAL_H

#ifdef __cplusplus
extern "C" {
#endif
#include "runtime/types.h"

typedef struct pscm_vm pscm_vm;
typedef struct pscm_handle pscm_handle;
typedef enum { PSCM_ERROR, PSCM_OK, PSCM_INCOMPLETE, PSCM_EXIT, PSCM_EMERGENCY_EXIT } pscm_status;
typedef struct {
    char message[512];
    pscm_status status;
    scm_val exit_value;  // Borrowed Scheme argument on exit. Retain before collection.
    int has_condition;
    scm_val condition;   // Borrowed raised object when has_condition is set, including #f.
} pscm_error;

// All operations on a VM run on one thread. output is borrowed; NULL selects stdout.
pscm_vm *pscm_vm_create(FILE *output, pscm_error *error);
// Streams are borrowed for the VM lifetime. NULL selects stdin, stdout or stderr respectively.
pscm_vm *pscm_vm_create_with_ports(FILE *input, FILE *output, FILE *diagnostics, pscm_error *error);
void pscm_vm_destroy(pscm_vm *vm);
// Copy optional file and clock callbacks between evaluations. NULL resets defaults.
// Configure open/exists/remove together. A custom jiffy clock requires a positive frequency.
int pscm_vm_set_host_services(pscm_vm *vm, const scm_host_services_t *services);
// Resolve a missing library relative to the importing source. name is a Scheme list
// of symbols and/or nonnegative integers. Return zero if unavailable. On success
// supply a filename and NUL-terminated define-library source, valid until the next
// resolver invocation. The VM copies what it retains. NULL disables the resolver.
typedef int (*pscm_library_resolver)(void *context, const char *importer, scm_val name,
                                     const char **filename, const char **source);
// The include resolver uses the same source lifetime contract. path is the
// string from include or include-ci, relative to the importing source.
typedef int (*pscm_include_resolver)(void *context, const char *importer, const char *path,
                                     const char **filename, const char **source);
void pscm_vm_set_include_resolver(pscm_vm *vm, pscm_include_resolver resolve, void *context);
void pscm_vm_set_library_resolver(pscm_vm *vm, pscm_library_resolver resolve, void *context);
// Copy a null-terminated command line (including its program name) and NAME=VALUE
// environment entries. NULL environment selects an empty environment.
int pscm_vm_set_process_context(pscm_vm *vm, const char *const *argv,
                                const char *const *envp, pscm_error *error);
typedef struct {
    size_t heap_bytes;    // Includes allocator headers, excludes parser and host allocations.
    size_t source_forms;  // Parsed top-level forms still owned by the VM.
} pscm_memory_stats;
pscm_memory_stats pscm_vm_memory(const pscm_vm *vm);
// Set heap growth in bytes between evaluator safe-point collections (zero disables).
// Call while idle. Retain borrowed heap values across eval/call when enabled.
int pscm_vm_set_gc_interval(pscm_vm *vm, size_t bytes);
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
// Run an import-declared program in a fresh scope. An import-free script uses
// the interaction environment for compatibility with the file runner.
pscm_status pscm_eval_program(pscm_vm *vm, const char *filename, const char *source,
                              scm_val *result, pscm_error *error);
int pscm_lookup(pscm_vm *vm, const char *name, scm_val *value, pscm_error *error);
// On exit, call and with_vm return zero and report the request in error.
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
