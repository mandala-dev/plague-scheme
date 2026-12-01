#include "embed/eval.h"
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #expr, error.message); return 1; } } while (0)

typedef struct {
    pscm_vm *vm;
    pscm_vm *independent;
    int returned_to_c;
} host_t;

static scm_val nested_exit(void *data, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    host_t *host = data;
    pscm_error error;
    if (pscm_eval(host->vm, "nested", "(exit (list 42))", NULL, &error) != PSCM_EXIT)
        pscm_fail("missing nested exit");
    // The host can finish native cleanup and still call an independent VM.
    scm_val value;
    if (pscm_eval(host->independent, "independent", "(+ 1 1)", &value, &error) == PSCM_OK &&
        scm_to_fixnum(value) == 2) host->returned_to_c++;
    return SCM_VOID;
}

int main(void) {
    pscm_error error = {0};
    host_t host = {0};
    host.vm = pscm_vm_create(NULL, &error);
    host.independent = pscm_vm_create(NULL, &error);
    CHECK(host.vm && host.independent);
    char argument[] = "two words", setting[] = "MODE=a=b";
    const char *args[] = {"host", argument, NULL};
    const char *env[] = {setting, "EMPTY=", NULL};
    CHECK(pscm_vm_set_process_context(host.vm, args, env, &error));
    argument[0] = setting[0] = 'X';
    const char *invalid[] = {"MALFORMED", NULL};
    CHECK(!pscm_vm_set_process_context(host.vm, args, invalid, &error));
    CHECK(pscm_vm_collect(host.vm));
    scm_val value;
    CHECK(pscm_eval(host.vm, "process",
        "(import (scheme process-context))"
        "(and (equal? (command-line) '(\"host\" \"two words\"))"
        " (string=? (get-environment-variable \"MODE\") \"a=b\")"
        " (equal? (get-environment-variables) '((\"MODE\" . \"a=b\") (\"EMPTY\" . \"\")))"
        " (not (get-environment-variable \"MISSING\")))", &value, &error) == PSCM_OK && value == SCM_TRUE);
    CHECK(pscm_eval(host.independent, "defaults",
        "(and (equal? (command-line) '(\"plague-scheme\")) (null? (get-environment-variables)))",
        &value, &error) == PSCM_OK && value == SCM_TRUE);
    CHECK(pscm_register(host.vm, "nested-exit", 0, 0, nested_exit, &host, &error));
    const char *setup =
        "(import (scheme base) (scheme process-context))"
        "(define trace 0)"
        "(define (mark n) (set! trace (+ (* trace 10) n)))"
        "(define (run stop)"
        "  (dynamic-wind (lambda () (mark 1))"
        "    (lambda () (dynamic-wind (lambda () (mark 2)) stop (lambda () (mark 3))))"
        "    (lambda () (mark 4))))";
    CHECK(pscm_eval(host.vm, "setup", setup, NULL, &error) == PSCM_OK);
    CHECK(pscm_eval(host.vm, "normal", "(run nested-exit) (mark 5)", NULL, &error) == PSCM_EXIT);
    CHECK(host.returned_to_c == 1 && error.status == PSCM_EXIT);
    pscm_handle *payload = pscm_retain(host.vm, error.exit_value);
    CHECK(payload && pscm_vm_collect(host.vm));
    CHECK(scm_to_fixnum(scm_car(pscm_value(payload))) == 42);
    pscm_release(payload);
    CHECK(pscm_lookup(host.vm, "trace", &value, &error) && scm_to_fixnum(value) == 1234);
    CHECK(pscm_eval(host.vm, "handler", "(set! trace 0) (lambda () (run emergency-exit))", &value, &error) == PSCM_OK);
    CHECK(!pscm_call(host.vm, value, 0, NULL, &value, &error));
    CHECK(error.status == PSCM_EMERGENCY_EXIT && error.exit_value == SCM_TRUE);
    CHECK(pscm_lookup(host.vm, "trace", &value, &error) && scm_to_fixnum(value) == 12);
    CHECK(pscm_eval(host.vm, "override",
        "(dynamic-wind (lambda () #f) (lambda () (exit 7)) (lambda () (emergency-exit 8)))",
        NULL, &error) == PSCM_EMERGENCY_EXIT && scm_to_fixnum(error.exit_value) == 8);
    CHECK(pscm_eval(host.vm, "arity", "(exit 1 2)", NULL, &error) == PSCM_ERROR);
    CHECK(error.status == PSCM_ERROR && error.exit_value == SCM_VOID);
    CHECK(pscm_eval(host.vm, "recovery", "(+ trace 1)", &value, &error) == PSCM_OK);
    CHECK(scm_to_fixnum(value) == 13 && error.status == PSCM_OK);
    pscm_vm_destroy(host.independent);
    pscm_vm_destroy(host.vm);
    puts("host survived");
    return 0;
}
