#include "embed/files.h"
#include "embed/eval.h"
#include "loop.h"
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <string.h>
#ifdef _WIN32
#define process_environment _environ
#else
extern char **environ;
#define process_environment environ
#endif

static pscm_status run_file(pscm_vm *vm, const char *path, char *buffer, int interactive, pscm_error *error) {
    FILE *file = fopen(path, "rb");
    if (!file) { perror(path); return PSCM_ERROR; }
    size_t size = fread(buffer, 1, SOURCE_MAX + 1, file);
    int failed = ferror(file);
    fclose(file);
    if (failed || size > SOURCE_MAX || memchr(buffer, 0, size)) {
        fprintf(stderr, "%s: unreadable, oversized or non-text Scheme source\n", path);
        return PSCM_ERROR;
    }
    buffer[size] = 0;
    pscm_status status = (interactive ? pscm_eval : pscm_eval_program)(vm, path, buffer, NULL, error);
    if (status == PSCM_ERROR || status == PSCM_INCOMPLETE) fprintf(stderr, "%s\n", error->message);
    return status;
}

static int exit_code(scm_val value) {
    if (value == SCM_TRUE) return 0;
    if (scm_is_fixnum(value)) {
        int64_t code = scm_to_fixnum(value);
        if (code >= 0 && code <= 255) return (int)code;
    }
    return 1;
}

int main(int argc, char **argv) {
    int first = 1;
    unsigned long steps = 0;
    int has_budget = first < argc && !strcmp(argv[first], "--steps");
    if (has_budget) {
        char *end = NULL;
        errno = 0;
        if (++first < argc && argv[first][0] >= '0' && argv[first][0] <= '9')
            steps = strtoul(argv[first], &end, 10);
        if (!end || *end || errno == ERANGE || steps > UINT_MAX) {
            fputs("--steps requires an unsigned integer\n", stderr);
            return 1;
        }
        first++;
    }
    int prompt = first == argc || !strcmp(argv[first], "--repl");
    if (prompt && first < argc) first++;
    pscm_error error;
    pscm_vm *vm = pscm_vm_create(stdout, &error);
    if (!vm) { fprintf(stderr, "%s\n", error.message); return 1; }
    pscm_vm_set_gc_interval(vm, 1024 * 1024);
    if (has_budget) pscm_vm_set_budget(vm, (unsigned)steps);
    file_resolver_t files = {0};
    pscm_vm_set_include_resolver(vm, pscm_load_relative, &files);
    pscm_vm_set_library_resolver(vm, pscm_load_library_file, &files);
    const char *terminal_argv[] = {argv[0], NULL};
    const char *const *script_argv = argc > first ? (const char *const *)(argv + first) : terminal_argv;
    if (!pscm_vm_set_process_context(vm, script_argv, (const char *const *)process_environment, &error)) {
        fprintf(stderr, "%s\n", error.message);
        pscm_vm_destroy(vm);
        return 1;
    }
    char *buffer = malloc(SOURCE_MAX + 2);
    pscm_status status = buffer ? PSCM_OK : PSCM_ERROR;
    if (status == PSCM_OK && argc > first) status = run_file(vm, argv[first], buffer, prompt, &error);
    if (status == PSCM_OK && prompt) status = pscm_repl_loop(vm, buffer, &error);
    int code = status == PSCM_OK ? 0 : 1;
    if (status == PSCM_EXIT || status == PSCM_EMERGENCY_EXIT) code = exit_code(error.exit_value);
    free(files.filename);
    free(buffer);
    pscm_vm_destroy(vm);
    return code;
}
