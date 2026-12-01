#include "embed/eval.h"
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #expr, error.message); return 1; } } while (0)

static scm_val make_cycle(void *context, size_t argc, const scm_val *argv) {
    (void)context; (void)argc; (void)argv;
    scm_val pair = scm_cons(scm_make_string("payload", 7), SCM_NIL);
    scm_set_cdr(pair, pair);
    return scm_make_vector(2, pair);
}

static scm_val try_collection(void *context, size_t argc, const scm_val *argv) {
    (void)argc; (void)argv;
    return pscm_vm_collect(context) ? SCM_TRUE : SCM_FALSE;
}

static scm_val return_continuation(scm_val closure, scm_val continuation) {
    (void)closure;
    return continuation;
}

static scm_val get_continuation(void *context, size_t argc, const scm_val *argv) {
    (void)context; (void)argc; (void)argv;
    return scm_call(scm_make_closure((void *)return_continuation, 0), 0);
}

int main(void) {
    pscm_error error = {{0}};
    pscm_vm *vm = pscm_vm_create(NULL, &error);
    CHECK(vm);
    CHECK(pscm_register(vm, "collect-inside", 0, 0, try_collection, vm, &error));
    scm_val value;
    CHECK(pscm_eval(vm, "active", "(collect-inside)", &value, &error) == PSCM_OK && value == SCM_FALSE);
    CHECK(pscm_vm_collect(vm));
    pscm_memory_stats empty = pscm_vm_memory(vm);
    CHECK(empty.source_forms == 0);

    // Drop the outer closure, then create another closure from the retained one.
    const char *factory = "(let ((x \"captured\")) (lambda () (lambda () x)))";
    CHECK(pscm_eval(vm, "factory", factory, &value, &error) == PSCM_OK);
    pscm_handle *outer = pscm_retain(vm, value);
    CHECK(outer && pscm_vm_collect(vm));
    CHECK(pscm_call(vm, pscm_value(outer), 0, NULL, &value, &error));
    pscm_handle *inner = pscm_retain(vm, value);
    pscm_release(outer);
    CHECK(inner && pscm_vm_collect(vm));
    CHECK(pscm_vm_memory(vm).source_forms == 1);
    CHECK(pscm_call(vm, pscm_value(inner), 0, NULL, &value, &error));
    CHECK(scm_is_string(value) && !strcmp(((scm_string_t *)scm_to_ptr(value))->data, "captured"));
    pscm_release(inner);

    CHECK(pscm_with_vm(vm, make_cycle, NULL, 0, NULL, &value, &error));
    pscm_handle *cycle = pscm_retain(vm, value);
    CHECK(cycle && pscm_vm_collect(vm));
    scm_val pair = ((scm_vector_t *)scm_to_ptr(pscm_value(cycle)))->elements[1];
    CHECK(scm_cdr(pair) == pair && scm_is_string(scm_car(pair)));
    pscm_release(cycle);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_vm_memory(vm).heap_bytes == empty.heap_bytes && !pscm_vm_memory(vm).source_forms);

    // The two symbols collide. Removing the first must preserve lookup of the second.
    CHECK(pscm_eval(vm, "symbols", "'aa 'b@", &value, &error) == PSCM_OK);
    pscm_handle *symbol = pscm_retain(vm, value);
    CHECK(symbol && pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "symbol", "'b@", &value, &error) == PSCM_OK && value == pscm_value(symbol));
    pscm_release(symbol);

    // A cached compiled continuation is a VM root even without a host handle.
    scm_val continuation;
    CHECK(pscm_with_vm(vm, get_continuation, NULL, 0, NULL, &continuation, &error));
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_with_vm(vm, get_continuation, NULL, 0, NULL, &value, &error) && value == continuation);
    for (int i = 0; i < 16; i++) {
        pscm_vm *other = pscm_vm_create(NULL, &error);
        CHECK(other && pscm_with_vm(other, get_continuation, NULL, 0, NULL, &value, &error));
        CHECK(value != continuation && pscm_vm_collect(other));
        pscm_vm_destroy(other);
    }

    // A surviving hash table owns its comparator closures, keys and values.
    CHECK(pscm_eval(vm, "map",
        "(define table (make-hash-table (make-comparator string? string=? #f string-hash))) "
        "(hash-table-set! table \"k\" (lambda () 19))", NULL, &error) == PSCM_OK);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "lookup", "((hash-table-ref/default table \"k\" #f))", &value, &error) == PSCM_OK);
    CHECK(scm_to_fixnum(value) == 19);
    CHECK(pscm_eval(vm, "clear", "(hash-table-delete! table \"k\")", NULL, &error) == PSCM_OK);
    CHECK(pscm_vm_collect(vm));
    pscm_memory_stats live = pscm_vm_memory(vm);
    CHECK(live.source_forms == 0);

    // More distinct symbols than the intern table can hold simultaneously.
    for (int i = 0; i < 2048; i++) {
        char source[128];
        snprintf(source, sizeof(source), "(let ((x 'symbol-%d)) (list x (lambda () x)))", i);
        CHECK(pscm_eval(vm, "loop", source, NULL, &error) == PSCM_OK);
        CHECK(pscm_eval(vm, "error", "((lambda (x) (error x)) \"stop\")", NULL, &error) == PSCM_ERROR);
        CHECK(pscm_eval(vm, "partial", "(list 1) (", NULL, &error) == PSCM_INCOMPLETE);
        if (i % 16 == 15) {
            CHECK(pscm_vm_collect(vm));
            CHECK(pscm_vm_memory(vm).heap_bytes == live.heap_bytes && !pscm_vm_memory(vm).source_forms);
        }
    }
    pscm_vm_destroy(vm);
    return 0;
}
