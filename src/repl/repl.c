#include "embed/eval.h"
#include "runtime/prims.h"
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#define interactive_input() _isatty(_fileno(stdin))
#define process_environment _environ
#else
#include <unistd.h>
#define interactive_input() isatty(STDIN_FILENO)
extern char **environ;
#define process_environment environ
#endif

enum { SOURCE_MAX = 65536 };

typedef struct {
    char *filename;
    char source[SOURCE_MAX + 2];
} file_resolver_t;

static int load_relative(void *context, const char *from, const char *path,
                         const char **filename, const char **source) {
    file_resolver_t *files = context;
    size_t dir = 0;
    for (size_t i = 0; from[i]; i++) {
        if (from[i] == '/'
#ifdef _WIN32
            || from[i] == '\\'
#endif
            ) dir = i + 1;
    }
    if (*path == '/'
#ifdef _WIN32
        || *path == '\\' || (*path && path[1] == ':')
#endif
        ) dir = 0;
    size_t n = strlen(path) + 1;
    char *full = malloc(dir + n);
    if (!full) return 0;
    memcpy(full, from, dir);
    memcpy(full + dir, path, n);
    FILE *stream = fopen(full, "rb");
    if (!stream) { free(full); return 0; }
    size_t size = fread(files->source, 1, SOURCE_MAX + 1, stream);
    int ok = !ferror(stream) && size <= SOURCE_MAX && !memchr(files->source, 0, size);
    fclose(stream);
    if (!ok) { free(full); return 0; }
    files->source[size] = 0;
    free(files->filename);
    files->filename = full;
    *filename = full;
    *source = files->source;
    return 1;
}

static int load_library_file(void *context, const char *from, scm_val name,
                             const char **filename, const char **source) {
    // Map each name component to one directory or basename.
    char *path = malloc(SOURCE_MAX + 1);
    if (!path) return 0;
    size_t used = 0;
    int ok = 0;
    for (; scm_is_pair(name); name = scm_cdr(name)) {
        scm_val part = scm_car(name);
        const char *text;
        char number[32];
        if (scm_is_fixnum(part)) {
            snprintf(number, sizeof(number), "%lld", (long long)scm_to_fixnum(part));
            text = number;
        } else if (scm_is_bigint(part)) {
            scm_string_t *s = scm_to_ptr(scm_number_to_string(part));
            text = s->data;
        } else if (scm_is_symbol(part)) {
            scm_symbol_t *symbol = scm_to_ptr(part);
            if (memchr(symbol->name, 0, symbol->length)) goto done;
            text = symbol->name;
        } else goto done;
        size_t n = strlen(text);
        if (!n || !strcmp(text, ".") || !strcmp(text, "..") || strpbrk(text, "/\\:") ||
            used + n + 5 > SOURCE_MAX) goto done;
        if (used) path[used++] = '/';
        memcpy(path + used, text, n);
        used += n;
    }
    memcpy(path + used, ".sld", 5);
    ok = load_relative(context, from, path, filename, source);
done:
    free(path);
    return ok;
}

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

static pscm_status repl(pscm_vm *vm, char *buffer, pscm_error *error) {
    size_t size = 0;
    int tty = interactive_input();
    for (;;) {
        if (tty) { fputs(size ? "... " : "> ", stdout); fflush(stdout); }
        if (!fgets(buffer + size, (int)(SOURCE_MAX + 2 - size), stdin)) {
            if (size) fprintf(stderr, "%s\n", error->message);
            return !size && !ferror(stdin) ? PSCM_OK : PSCM_ERROR;
        }
        size += strlen(buffer + size);
        if (size > SOURCE_MAX) {
            fprintf(stderr, "<stdin>: source exceeds 64 KiB\n");
            return PSCM_ERROR;
        }
        scm_val value;
        pscm_status status = pscm_eval(vm, "<stdin>", buffer, &value, error);
        if (status == PSCM_INCOMPLETE) continue;
        if (status == PSCM_EXIT || status == PSCM_EMERGENCY_EXIT) return status;
        if (status == PSCM_ERROR) fprintf(stderr, "%s\n", error->message);
        else {
            size_t count = scm_values_count(value);
            for (size_t i = 0; i < count; i++) {
                scm_val item;
                scm_values_ref(value, i, &item);
                if (item != SCM_VOID) { pscm_write_value(stdout, item); fputc('\n', stdout); }
            }
        }
        pscm_vm_collect(vm);
        size = 0;
    }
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
    pscm_vm_set_include_resolver(vm, load_relative, &files);
    pscm_vm_set_library_resolver(vm, load_library_file, &files);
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
    if (status == PSCM_OK && prompt) status = repl(vm, buffer, &error);
    int code = status == PSCM_OK ? 0 : 1;
    if (status == PSCM_EXIT || status == PSCM_EMERGENCY_EXIT) code = exit_code(error.exit_value);
    free(files.filename);
    free(buffer);
    pscm_vm_destroy(vm);
    return code;
}
