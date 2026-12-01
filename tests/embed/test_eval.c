#include "embed/eval.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    pscm_vm *vm;
    int64_t counter;
    pscm_handle *tick;
} host_t;

static scm_val counter_add(void *data, size_t argc, const scm_val *args) {
    (void)argc;
    host_t *host = data;
    if (!scm_is_fixnum(args[0])) pscm_fail("counter-add!: expected integer");
    scm_val sum = scm_from_fixnum(host->counter + scm_to_fixnum(args[0]));
    host->counter = scm_to_fixnum(sum);
    return sum;
}

static scm_val on(void *data, size_t argc, const scm_val *args) {
    (void)argc;
    host_t *host = data;
    if (!scm_is_symbol(args[0]) || strcmp(((scm_symbol_t *)scm_to_ptr(args[0]))->name, "tick") ||
        !scm_is_closure(args[1])) pscm_fail("on!: expected tick and procedure");
    pscm_handle *next = pscm_retain(host->vm, args[1]);
    if (!next) pscm_fail("out of memory");
    pscm_release(host->tick);
    host->tick = next;
    return SCM_VOID;
}

static int dispatch(host_t *host, scm_val input, scm_val *output, pscm_error *error) {
    if (!host->tick) { *output = SCM_VOID; return 1; }
    return pscm_call(host->vm, pscm_value(host->tick), 1, &input, output, error);
}

static int interrupted(void *context) {
    return *(int *)context;
}

static scm_val read_again(void *data, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    pscm_error error;
    scm_val value;
    if (pscm_eval(data, "nested", "(read-counter)", &value, &error) != PSCM_OK)
        pscm_fail(error.message);
    return value;
}

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #expr, error.message); return 1; } } while (0)

int main(void) {
    pscm_error error = {{0}};
    FILE *stream = tmpfile();
    CHECK(stream);
    host_t host = {.vm = pscm_vm_create(stream, &error)};
    CHECK(host.vm);
    CHECK(pscm_register(host.vm, "counter-add!", 1, 1, counter_add, &host, &error));
    CHECK(pscm_register(host.vm, "on!", 2, 2, on, &host, &error));
    scm_val value;
    CHECK(pscm_eval(host.vm, "arity", "(counter-add!)", NULL, &error) == PSCM_ERROR);
    CHECK(strstr(error.message, "wrong number") && host.counter == 0);
    const char *script =
        "(define (add x) (counter-add! x))\n(display (add 3)) (newline)\n"
        "(let ((n 0)) (on! 'tick (lambda (delta) (set! n (+ n delta)) (add n))))";
    CHECK(pscm_eval(host.vm, "host.scm", script, NULL, &error) == PSCM_OK);
    rewind(stream);
    char line[16];
    CHECK(fgets(line, sizeof(line), stream) && !strcmp(line, "3\n"));
    CHECK(pscm_eval(host.vm, "host.scm", "(add #f)", NULL, &error) == PSCM_ERROR);
    CHECK(strstr(error.message, "expected integer") && host.counter == 3);
    CHECK(dispatch(&host, scm_from_fixnum(2), &value, &error) && scm_to_fixnum(value) == 5);
    CHECK(!dispatch(&host, SCM_FALSE, &value, &error));
    CHECK(dispatch(&host, scm_from_fixnum(4), &value, &error) && scm_to_fixnum(value) == 11);
    CHECK(pscm_eval(host.vm, "prompt", "(add 1) (define (read-counter)", &value, &error) == PSCM_INCOMPLETE);
    CHECK(host.counter == 11);
    CHECK(pscm_eval(host.vm, "prompt", "(define (read-counter)\n (add 0))", NULL, &error) == PSCM_OK);
    CHECK(pscm_eval(host.vm, "prompt", "\n]", NULL, &error) == PSCM_ERROR);
    CHECK(strstr(error.message, "prompt:2:1"));
    CHECK(pscm_lookup(host.vm, "read-counter", &value, &error));
    CHECK(pscm_call(host.vm, value, 0, NULL, &value, &error) && scm_to_fixnum(value) == 11);
    pscm_release(host.tick);
    host.tick = NULL;
    CHECK(dispatch(&host, scm_from_fixnum(20), &value, &error) && value == SCM_VOID);
    CHECK(host.counter == 11);
    CHECK(pscm_register(host.vm, "read-again", 0, 0, read_again, host.vm, &error));
    CHECK(pscm_eval(host.vm, "nested-test", "(read-again)", &value, &error) == PSCM_OK);
    CHECK(scm_to_fixnum(value) == 11);
    int cancel = 1;
    pscm_vm_set_interrupt(host.vm, interrupted, &cancel);
    CHECK(pscm_eval(host.vm, "cancel", "(add 1)", NULL, &error) == PSCM_ERROR);
    CHECK(strstr(error.message, "interrupted") && host.counter == 11);
    cancel = 0;
    pscm_vm_set_budget(host.vm, 1);
    CHECK(pscm_eval(host.vm, "budget", "(add 1)", NULL, &error) == PSCM_ERROR);
    CHECK(strstr(error.message, "step limit") && host.counter == 11);
    pscm_vm_set_budget(host.vm, 1000);
    FILE *other_output = tmpfile();
    CHECK(other_output);
    pscm_vm *other = pscm_vm_create(other_output, &error);
    CHECK(other && !pscm_lookup(other, "read-counter", &value, &error));
    CHECK(pscm_eval(other, "other", "(define add 27) add", &value, &error) == PSCM_OK);
    CHECK(scm_to_fixnum(value) == 27);
    CHECK(pscm_eval(other, "runner-test.scm", "(define (twice x) (* 2 x))\n(display (twice 21)) (newline)\n", NULL, &error) == PSCM_OK);
    rewind(other_output);
    CHECK(fgets(line, sizeof(line), other_output) && !strcmp(line, "42\n"));
    CHECK(fgetc(other_output) == EOF && fgetc(stream) == EOF);
    CHECK(pscm_eval(host.vm, "original", "(add 1)", &value, &error) == PSCM_OK);
    CHECK(scm_to_fixnum(value) == 12);
    CHECK(pscm_vm_collect(host.vm));
    pscm_memory_stats baseline = pscm_vm_memory(host.vm);
    CHECK(pscm_vm_set_gc_interval(host.vm, 2048));
    for (int generation = 1; generation <= 512; generation++) {
        char edit[192];
        snprintf(edit, sizeof(edit), "(let ((version %d)) (on! 'tick (lambda (n) "
                 "(if n (+ version n) (error \"tick failed\")))))", generation);
        CHECK(pscm_eval(host.vm, "live.scm", edit, NULL, &error) == PSCM_OK);
        CHECK(pscm_eval(host.vm, "live.scm", "(on! 'tick (lambda (", NULL, &error) == PSCM_INCOMPLETE);
        CHECK(pscm_eval(host.vm, "live.scm", "]", NULL, &error) == PSCM_ERROR);
        cancel = 1;
        CHECK(pscm_eval(host.vm, "live.scm", "(on! 'tick (lambda (n) -1))", NULL, &error) == PSCM_ERROR);
        CHECK(strstr(error.message, "interrupted"));
        cancel = 0;
        CHECK(!dispatch(&host, SCM_FALSE, &value, &error) && strstr(error.message, "tick failed"));
        CHECK(dispatch(&host, scm_from_fixnum(3), &value, &error) && value == scm_from_fixnum(generation + 3));
        if (generation % 32 == 0) {
            CHECK(pscm_vm_collect(host.vm));
            CHECK(pscm_vm_memory(host.vm).source_forms == baseline.source_forms + 1);
            pscm_release(host.tick);
            host.tick = NULL;
            CHECK(pscm_vm_collect(host.vm));
            CHECK(pscm_vm_memory(host.vm).heap_bytes == baseline.heap_bytes);
            CHECK(pscm_vm_memory(host.vm).source_forms == baseline.source_forms);
        }
    }
    pscm_vm_destroy(other);
    fclose(other_output);
    pscm_vm_destroy(host.vm);
    fclose(stream);
    return 0;
}
