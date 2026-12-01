#include "embed/eval.h"
#include <string.h>

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #expr, error.message);                           \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)

typedef struct {
    int offset, opened, removed;
} host_t;

static FILE *open_fixture(void *data, const char *path, const char *mode) {
    host_t *host = data;
    if (strcmp(path, "boot.scm") || strcmp(mode, "r"))
        return NULL;
    FILE *f = tmpfile();
    if (f) {
        host->opened++;
        fputs("(import (only (fixture counter) next)) (define host-answer (next))", f);
        rewind(f);
    }
    return f;
}

static int exists(void *data, const char *path) {
    return !strcmp(path, "virtual-file") && !((host_t *)data)->removed;
}
static int remove_file(void *data, const char *path) {
    if (!exists(data, path))
        return -1;
    ((host_t *)data)->removed = 1;
    return 0;
}
static int64_t jiffies(void *data) { return 100 + ((host_t *)data)->offset; }
static double seconds(void *data) { return 1000.25 + ((host_t *)data)->offset; }

static int library(void *data, const char *from, scm_val name, const char **filename, const char **source) {
    (void)data;
    if (strcmp(from, "boot.scm") || !scm_is_pair(name) || !scm_is_symbol(scm_car(name)))
        return 0;
    if (strcmp(((scm_symbol_t *)scm_to_ptr(scm_car(name)))->name, "fixture"))
        return 0;
    *filename = "fixture/counter.sld";
    *source = "(define-library (fixture counter) (import (scheme base)) (export next)"
              " (begin (define n 40) (define (next) (set! n (+ n 2)) n)))";
    return 1;
}

static int source(void *data, const char *from, const char *path, const char **filename, const char **text) {
    (void)data;
    if (strcmp(from, "capture") || strcmp(path, "capture.scm"))
        return 0;
    *filename = "capture.scm";
    *text = "(define result (call/cc (lambda (k) (set! saved k) 1)))"
            " (set! observed (+ result 10))";
    return 1;
}

int main(void) {
    pscm_error error = {0};
    FILE *out = tmpfile();
    CHECK(out);
    pscm_vm *vm = pscm_vm_create(out, &error), *other = pscm_vm_create(NULL, &error);
    CHECK(vm && other);
    host_t a = {1, 0, 0}, b = {2, 0, 0};
    scm_host_services_t services = {&a, open_fixture, exists, remove_file, seconds, jiffies, 50};
    CHECK(pscm_vm_set_host_services(vm, &services));
    services.context = &b;
    CHECK(pscm_vm_set_host_services(other, &services));
    services.jiffies_per_second = 0;
    CHECK(!pscm_vm_set_host_services(vm, &services));
    pscm_vm_set_library_resolver(vm, library, NULL);
    scm_val value;
    CHECK(pscm_eval(vm, "host",
                    "(load \"boot.scm\")"
                    "(define restricted (environment '(only (fixture counter) next) '(only (scheme base) +)))"
                    "(write-string (number->string (eval '(+ (next) 1) restricted)))"
                    "(and (= host-answer 42) (= (current-jiffy) 101) (= (jiffies-per-second) 50)"
                    "     (= (current-second) 1001.25) (file-exists? \"virtual-file\"))",
                    &value, &error) == PSCM_OK);
    CHECK(value == SCM_TRUE && a.opened == 1);
    rewind(out);
    CHECK(fgetc(out) == '4' && fgetc(out) == '5' && fgetc(out) == EOF);
    CHECK(pscm_eval(vm, "host", "(eval '(car 1) restricted)", &value, &error) == PSCM_ERROR);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "again",
                    "(delete-file \"virtual-file\")"
                    "(and (= (eval '(next) restricted) 46) (guard (e (else (file-error? e))) (delete-file "
                    "\"virtual-file\") #f))",
                    &value, &error) == PSCM_OK &&
          value == SCM_TRUE);
    CHECK(pscm_eval(other, "other", "(and (file-exists? \"virtual-file\") (= (current-jiffy) 102))", &value,
                    &error) == PSCM_OK &&
          value == SCM_TRUE && !b.opened);
    CHECK(pscm_eval_program(vm, "program", "(import (only (scheme base) +)) (next)", &value, &error) ==
          PSCM_ERROR);
    CHECK(pscm_eval_program(vm, "program", "(import (only (scheme base) +)) (+ 10 5)", &value, &error) ==
              PSCM_OK &&
          value == scm_from_fixnum(15));
    CHECK(pscm_eval(vm, "repeated-import",
                    "(let ((lib '(only (scheme base) +))) (= (eval '(+ 1 2) (environment lib lib)) 3))",
                    &value, &error) == PSCM_OK &&
          value == SCM_TRUE);
    pscm_vm_set_include_resolver(vm, source, NULL);
    CHECK(pscm_eval(vm, "capture", "(define saved #f) (define observed 0) (load \"capture.scm\") observed",
                    &value, &error) == PSCM_OK &&
          value == scm_from_fixnum(11));
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "resume", "(saved 7)", &value, &error) == PSCM_OK && value == scm_from_fixnum(17));
    CHECK(pscm_eval(vm, "resume-again", "(saved 9)", &value, &error) == PSCM_OK &&
          value == scm_from_fixnum(19));
    pscm_vm_destroy(other);
    pscm_vm_destroy(vm);
    fclose(out);
    return 0;
}
