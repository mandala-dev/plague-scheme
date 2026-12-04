#include "compiled.h"
#include "internal.h"
#include "files.h"
#include <string.h>
#include <stdlib.h>
#include <limits.h>

#ifdef _WIN32
#define process_environment _environ
#else
extern char **environ;
#define process_environment environ
#endif

typedef struct {
    pscm_vm *vm;
    const pscm_compiled_import *imports;
    const pscm_compiled_library *libraries;
    form_t *source;
    const char *filename;
    void (*run)(void);
} compiled_program;

static scm_val run(void *context, size_t argc, const scm_val *argv) {
    (void)argc;
    (void)argv;
    compiled_program *program = context;
    program->source = pscm_own_form(program->vm, NULL, program->filename);
    if (!program->source) scm_runtime_error("out of memory");
    program->vm->current_form = program->source;
    for (const pscm_compiled_library *lib = program->libraries; lib && lib->declaration; lib++)
        pscm_register_compiled_library(program->vm, lib);
    pscm_error error;
    for (const pscm_compiled_import *i = program->imports; i->name; i++) {
        if (!strcmp(i->name, "%parameterize")) *i->slot = pscm_parameterize_procedure(program->vm);
        else if (!strcmp(i->name, "%run-control")) *i->slot = pscm_compiled_entry(program->vm);
        else if (!pscm_lookup(program->vm, i->name, i->slot, &error)) pscm_fail(error.message);
    }
    program->run();
    return SCM_VOID;
}

int pscm_run_compiled(char **argv, const pscm_compiled_import *imports, scm_val *const *roots,
                      const pscm_compiled_library *libraries, void (*program)(void)) {
    pscm_error error;
    pscm_vm *vm = pscm_vm_create(stdout, &error);
    compiled_program context = {vm, imports, libraries, NULL, argv && argv[0] ? argv[0] : ".", program};
    file_resolver_t files = {0};
    int status = 0;
    if (vm) {
        pscm_vm_set_budget(vm, UINT_MAX);
        pscm_vm_set_gc_interval(vm, 1024 * 1024);
        vm->compiled_roots = roots;
        pscm_vm_set_include_resolver(vm, pscm_load_relative, &files);
        pscm_vm_set_library_resolver(vm, pscm_load_library_file, &files);
    }
    if (!vm || !pscm_vm_set_process_context(vm, (const char *const *)argv,
                                             (const char *const *)process_environment, &error) ||
        !pscm_with_vm(vm, run, &context, 0, NULL, NULL, &error)) {
        if (error.status == PSCM_EXIT || error.status == PSCM_EMERGENCY_EXIT) {
            scm_val value = error.exit_value;
            status = value == SCM_TRUE ? 0 : 1;
            if (scm_is_fixnum(value) && scm_to_fixnum(value) >= 0 && scm_to_fixnum(value) <= 255)
                status = (int)scm_to_fixnum(value);
        } else {
            fprintf(stderr, "%s\n", error.message);
            status = 1;
        }
    }
    if (context.source) pscm_release_form(vm, context.source);
    pscm_vm_destroy(vm);
    free(files.filename);
    return status;
}
