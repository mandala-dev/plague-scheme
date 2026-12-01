#include "embed/eval.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#define interactive_input() _isatty(_fileno(stdin))
#else
#include <unistd.h>
#define interactive_input() isatty(STDIN_FILENO)
#endif

enum { SOURCE_MAX = 65536 };

static int run_file(pscm_vm *vm, const char *path, char *buffer) {
    FILE *file = fopen(path, "rb");
    if (!file) { perror(path); return 0; }
    size_t size = fread(buffer, 1, SOURCE_MAX + 1, file);
    int failed = ferror(file);
    fclose(file);
    if (failed || size > SOURCE_MAX || memchr(buffer, 0, size)) {
        fprintf(stderr, "%s: unreadable, oversized or non-text Scheme source\n", path);
        return 0;
    }
    buffer[size] = 0;
    pscm_error error;
    if (pscm_eval(vm, path, buffer, NULL, &error) == PSCM_OK) return 1;
    fprintf(stderr, "%s\n", error.message);
    return 0;
}

static int repl(pscm_vm *vm, char *buffer) {
    size_t size = 0;
    int tty = interactive_input();
    pscm_error error;
    for (;;) {
        if (tty) { fputs(size ? "... " : "> ", stdout); fflush(stdout); }
        if (!fgets(buffer + size, (int)(SOURCE_MAX + 2 - size), stdin)) {
            if (size) fprintf(stderr, "%s\n", error.message);
            return !size && !ferror(stdin);
        }
        size += strlen(buffer + size);
        if (size > SOURCE_MAX) {
            fprintf(stderr, "<stdin>: source exceeds 64 KiB\n");
            return 0;
        }
        scm_val value;
        pscm_status status = pscm_eval(vm, "<stdin>", buffer, &value, &error);
        if (status == PSCM_INCOMPLETE) continue;
        if (status == PSCM_ERROR) fprintf(stderr, "%s\n", error.message);
        else if (value != SCM_VOID) { pscm_write_value(stdout, value); fputc('\n', stdout); }
        pscm_vm_collect(vm);
        size = 0;
    }
}

int main(int argc, char **argv) {
    int prompt = argc == 1 || strcmp(argv[1], "--repl") == 0;
    int first = prompt ? 2 : 1;
    if (argc > first + 1) {
        fprintf(stderr, "usage: %s [--repl] [script.scm]\n", argv[0]);
        return 2;
    }
    pscm_error error;
    pscm_vm *vm = pscm_vm_create(stdout, &error);
    if (!vm) { fprintf(stderr, "%s\n", error.message); return 1; }
    char *buffer = malloc(SOURCE_MAX + 2);
    int ok = buffer != NULL;
    if (ok && argc > first) ok = run_file(vm, argv[first], buffer);
    if (ok && prompt) ok = repl(vm, buffer);
    free(buffer);
    pscm_vm_destroy(vm);
    return ok ? 0 : 1;
}
