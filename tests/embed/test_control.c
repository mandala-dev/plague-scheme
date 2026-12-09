#include "embed/eval.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #expr, error.message);                           \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)

static scm_val invoke_from_c(void *context, size_t argc, const scm_val *argv) {
    (void)argc;
    scm_val value;
    pscm_error error;
    if (!pscm_call(context, argv[0], 0, NULL, &value, &error)) pscm_fail(error.message);
    return value;
}

int main(void) {
    pscm_error error = {0};
    pscm_vm *vm = pscm_vm_create(NULL, &error);
    CHECK(vm);
    scm_val value;
    pscm_vm_set_budget(vm, 30000000);
    CHECK(pscm_eval(vm, "million.scm",
                    "(letrec ((a (lambda (n) (if (= n 0) #t (apply b (- n 1) '()))))"
                    "         (b (lambda (n) (if (= n 0) #t (a (- n 1))))))"
                    " (a 1000000))",
                    &value, &error) == PSCM_OK &&
          value == SCM_TRUE);
    CHECK(pscm_vm_memory(vm).heap_bytes < 1024 * 1024);
    CHECK(pscm_vm_collect(vm));

    CHECK(pscm_vm_set_gc_interval(vm, 128));
    CHECK(pscm_eval(vm, "control.scm",
                    "(define k #f) (define trace '()) (define conversions 0)"
                    "(define p (make-parameter 1 (lambda (x) (set! conversions (+ conversions 1)) x)))"
                    "(define (mark tag) (set! trace (cons tag trace)))"
                    "(define (take)"
                    " (dynamic-wind (lambda () (mark 1))"
                    "  (lambda () (parameterize ((p 7))"
                    "   (dynamic-wind (lambda () (mark 2))"
                    "    (lambda () (with-exception-handler (lambda (x) (+ x (p)))"
                    "      (lambda () (call-with-values"
                    "         (lambda () (call/cc (lambda (c) (set! k c) (values 2 3))))"
                    "         (lambda args (raise-continuable (apply + args)))))))"
                    "    (lambda () (mark 3)))))"
                    "  (lambda () (mark 4)))) (take)",
                    &value, &error) == PSCM_OK);
    CHECK(scm_to_fixnum(value) == 12);
    CHECK(pscm_lookup(vm, "k", &value, &error));
    pscm_handle *saved = pscm_retain(vm, value);
    CHECK(saved && pscm_eval(vm, "clear", "(set! k #f) (set! take #f)", NULL, &error) == PSCM_OK);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_call(vm, pscm_value(saved), 0, NULL, &value, &error) && scm_to_fixnum(value) == 7);
    CHECK(pscm_vm_collect(vm));
    scm_val args[] = {scm_from_fixnum(10), scm_from_fixnum(20)};
    CHECK(pscm_call(vm, pscm_value(saved), 2, args, &value, &error) && scm_to_fixnum(value) == 37);
    CHECK(pscm_eval(vm, "verify",
                    "(and (= conversions 2) (= (p) 1) (equal? (reverse trace) '(1 2 3 4 1 2 3 4 1 2 3 4)))",
                    &value, &error) == PSCM_OK &&
          value == SCM_TRUE);
    pscm_release(saved);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "bad-letrec", "(letrec ((x x)) x)", NULL, &error) == PSCM_ERROR);
    CHECK(strstr(error.message, "uninitialized"));
    CHECK(pscm_eval(vm, "bindings",
                    "(let*-values (((x . r) (values 1 2 3)) ((y) (+ x (apply + r)))) (= y 6))", &value,
                    &error) == PSCM_OK &&
          value == SCM_TRUE);
    CHECK(pscm_eval(vm, "counts", "(let-values (((x) (values))) x)", NULL, &error) == PSCM_ERROR);
    CHECK(pscm_eval(vm, "top-level",
                    "(define revisits 0) (call/cc (lambda (c) (set! k c) 0))"
                    "(set! revisits (+ revisits 1)) revisits",
                    &value, &error) == PSCM_OK &&
          scm_to_fixnum(value) == 1);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "replay", "(k 0)", &value, &error) == PSCM_OK && scm_to_fixnum(value) == 2);
    CHECK(pscm_eval(vm, "replay", "(k 0)", &value, &error) == PSCM_OK && scm_to_fixnum(value) == 3);
    CHECK(pscm_vm_set_gc_interval(vm, 32768));
    CHECK(pscm_eval(vm, "non-tail", "(letrec ((f (lambda (n) (if (= n 0) 0 (+ 1 (f (- n 1))))))) (f 2000))",
                    &value, &error) == PSCM_OK &&
          scm_to_fixnum(value) == 2000);
    CHECK(pscm_register(vm, "invoke-from-c", 1, 1, invoke_from_c, vm, &error));
    CHECK(pscm_eval(vm, "native-boundary", "(invoke-from-c (lambda () (call/cc (lambda (c) (set! k c) 1))))",
                    &value, &error) == PSCM_OK &&
          scm_to_fixnum(value) == 1);
    CHECK(pscm_eval(vm, "expired-native-frame", "(k 9)", NULL, &error) == PSCM_ERROR);
    CHECK(strstr(error.message, "native callback boundary"));
    CHECK(pscm_eval(vm, "macro",
                    "(define-syntax capture (syntax-rules () ((_) (call/cc (lambda (c) (set! k c) 1)))))"
                    "(let ((x 10) (y (capture))) (lambda () (+ x y)))",
                    &value, &error) == PSCM_OK);
    pscm_handle *original = pscm_retain(vm, value);
    CHECK(original && pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "fresh-locations", "(k 5)", &value, &error) == PSCM_OK);
    CHECK(pscm_call(vm, value, 0, NULL, &value, &error) && scm_to_fixnum(value) == 15);
    CHECK(pscm_call(vm, pscm_value(original), 0, NULL, &value, &error) && scm_to_fixnum(value) == 11);
    pscm_release(original);
    CHECK(pscm_eval(vm, "mapped",
                    "(map (lambda (x) (if (= x 2) (call/cc (lambda (c) (set! k c) x)) x)) '(1 2 3))", NULL,
                    &error) == PSCM_OK);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "mapped-replay", "(k 9)", &value, &error) == PSCM_OK);
    CHECK(scm_to_fixnum(scm_car(value)) == 1 && scm_to_fixnum(scm_car(scm_cdr(value))) == 9 &&
          scm_to_fixnum(scm_car(scm_cdr(scm_cdr(value)))) == 3);
    CHECK(pscm_eval_program(vm, "case-bindings",
        "(import (rename (scheme base) (case choose) (=> send) (else otherwise)))"
        "(let ((calls 0) (case +) (=> 9))"
        " (and (= (choose (begin (set! calls (+ calls 1)) 2)"
        "           ((2.0) (error \"inexact key\")) ((1 2) send (lambda (k) (case k 3)))) 5)"
        "      (= calls 1) (= (choose 3 (otherwise send (lambda (k) (+ k 4)))) 7)"
        "      (= (choose 'x ((x) =>)) 9)))", &value, &error) == PSCM_OK && value == SCM_TRUE);
    CHECK(pscm_eval(vm, "case-capture",
        "(case (call/cc (lambda (c) (set! k c) 1)) ((1) 'first) ((2) => (lambda (v) (+ 5 v))))",
        &value, &error) == PSCM_OK);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "case-resume", "(k 2)", &value, &error) == PSCM_OK && scm_to_fixnum(value) == 7);
    CHECK(pscm_eval(vm, "case-values", "(case (values 1 2) (else 'bad))", &value, &error) == PSCM_ERROR);
    pscm_vm_destroy(vm);
    return 0;
}
