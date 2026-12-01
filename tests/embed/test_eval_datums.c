#include "embed/eval.h"
#include <stdio.h>
#include <string.h>

// Each submission uses the same host VM, including the ones following errors.
static int submit(pscm_vm *vm, const char *source, pscm_status status, scm_val want,
                  const char *diagnostic) {
    pscm_error error = {0};
    scm_val value;
    pscm_status actual = pscm_eval(vm, "datum-test", source, &value, &error);
    if (actual == status && (status != PSCM_OK || value == want) &&
        (!diagnostic || strstr(error.message, diagnostic))) return 1;
    fprintf(stderr, "Failed source: %s\nStatus %d, diagnostic: %s\n", source, actual, error.message);
    return 0;
}

static int check_datums(pscm_vm *vm) {
    return submit(vm,
        "(define e (environment '(scheme base)))"
        "(define restricted (environment '(rename (only (scheme base) + * list) (+ sum))))"
        "(define operands (list 2 3))"
        "(equal? (eval (list 'list (cons 'sum operands) (cons '* operands)) restricted) '(5 6))",
        PSCM_OK, SCM_TRUE, NULL) &&
        submit(vm, "(eval '(+ 1 2) restricted)", PSCM_ERROR, SCM_VOID, "unbound") &&
        submit(vm,
            "(let* ((d (list operands operands))"
            "       (r (eval (list 'list (cons '+ operands) (list 'quote d)) e)))"
            "  (and (= (car r) 5) (eq? (car (cadr r)) (cadr (cadr r)))))",
            PSCM_OK, SCM_TRUE, NULL) &&
        submit(vm,
            "(let ((p (list 7)) (v (make-vector 2)))"
            "  (set-cdr! p v) (vector-set! v 0 p) (vector-set! v 1 v)"
            "  (let ((r (eval (list 'list (list 'quote p) v) e)))"
            "    (and (eq? (car r) (vector-ref (cdr (car r)) 0))"
            "         (eq? (cadr r) (vector-ref (cadr r) 1)))))", PSCM_OK, SCM_TRUE, NULL) &&
        submit(vm,
            "(let ((call '(tick)))"
            "  (= (eval (list 'let '((n 0)) '(define (tick) (set! n (+ n 1)) n)"
            "                 (list '+ call call)) e) 3))", PSCM_OK, SCM_TRUE, NULL) &&
        submit(vm,
            "(let* ((vars (list 'a 'b)) (vec (vector vars vars))"
            "       (rules '(syntax-rules () ((_ #((x ...) (y ...))) (list (list x ...) (list y ...)))))"
            "       (body (list 'let-syntax (list (list 'gather rules)) (list 'gather vec))))"
            "  (equal? (eval (list (list 'lambda vars body) 2 3) e) '((2 3) (2 3))))",
            PSCM_OK, SCM_TRUE, NULL) &&
        submit(vm, "(let ((p (list '+ 1))) (set-cdr! (cdr p) p) (eval p e))",
               PSCM_ERROR, SCM_VOID, NULL) &&
        submit(vm, "(eval '(+ 20 22) e)", PSCM_OK, scm_from_fixnum(42), NULL);
}

static int check_definitions(pscm_vm *vm) {
    return submit(vm,
        "(define keep 10) (define effects 0) (define (observe) keep) (observe)",
        PSCM_OK, scm_from_fixnum(10), NULL) &&
        submit(vm, "(define-values (keep excess) (begin (set! effects 1) (values 42)))",
               PSCM_ERROR, SCM_VOID, "too few") &&
        submit(vm, "(and (= (observe) 10) (= effects 1))", PSCM_OK, SCM_TRUE, NULL) &&
        submit(vm, "excess", PSCM_ERROR, SCM_VOID, "unbound") &&
        submit(vm, "(define-values (new-name keep) (values 1 2 3))", PSCM_ERROR, SCM_VOID, "too many") &&
        submit(vm, "new-name", PSCM_ERROR, SCM_VOID, "unbound") &&
        submit(vm, "(define-values (keep) (values))", PSCM_ERROR, SCM_VOID, "too few") &&
        submit(vm, "(import (rename (only (scheme base) +) (+ locked))) (locked keep 1)",
               PSCM_OK, scm_from_fixnum(11), NULL) &&
        submit(vm, "(define-values (introduced locked keep) (values 7 8 9))",
               PSCM_ERROR, SCM_VOID, "imported binding") &&
        submit(vm, "introduced", PSCM_ERROR, SCM_VOID, "unbound") &&
        submit(vm, "(= (locked (observe) keep) 20)", PSCM_OK, SCM_TRUE, NULL) &&
        submit(vm, "(lambda (x . x) x)", PSCM_ERROR, SCM_VOID, "duplicate formal") &&
        submit(vm, "(case-lambda ((x x) x))", PSCM_ERROR, SCM_VOID, "duplicate formal") &&
        submit(vm, "(define-values (keep keep) (values 1 2))", PSCM_ERROR, SCM_VOID, "duplicate formal") &&
        submit(vm, "(letrec* ((x (begin (set! x 2) 1))) x)", PSCM_ERROR, SCM_VOID, "uninitialized") &&
        submit(vm, "(define-values (keep . extra) (values 3 4 5))"
                   "(and (= (observe) 3) (equal? extra '(4 5)))", PSCM_OK, SCM_TRUE, NULL) &&
        submit(vm,
            "(define private 99)"
            "(define-syntax expose (syntax-rules () ((_ name)"
            " (begin (define-values (private name) (values 7 8)) (list private name)))))"
            "(and (equal? (expose public) '(7 8)) (= private 99) (= public 8))", PSCM_OK, SCM_TRUE, NULL) &&
        submit(vm,
            "(define-syntax record-maker (syntax-rules () ((_ make)"
            " (define-record-type private (make) private?))))"
            "(record-maker make-one) (record-maker make-two)"
            "(and (= private 99) (not (eq? (make-one) (make-two))))", PSCM_OK, SCM_TRUE, NULL);
}

static int check_retained(pscm_vm *vm) {
    pscm_error error = {0};
    scm_val procedure;
    if (!pscm_vm_collect(vm)) return 0;
    size_t initial_forms = pscm_vm_memory(vm).source_forms;
    if (pscm_eval(vm, "make-closure",
                  "(let* ((args (list 'x 2)) (body (list 'list (cons '+ args) (cons '* args)))"
                  "       (f (eval (list 'lambda '(x) body) e))) (set-car! args 99) f)",
                  &procedure, &error) != PSCM_OK) return 0;
    pscm_handle *handle = pscm_retain(vm, procedure);
    if (!handle) return 0;
    int ok = 1;
    for (int i = 3; ok && i <= 4; i++) {
        scm_val arg = scm_from_fixnum(i), result;
        ok = pscm_vm_collect(vm) && pscm_call(vm, pscm_value(handle), 1, &arg, &result, &error)
             && scm_is_pair(result) && scm_car(result) == scm_from_fixnum(i + 2)
             && scm_is_pair(scm_cdr(result)) && scm_car(scm_cdr(result)) == scm_from_fixnum(i * 2)
             && scm_cdr(scm_cdr(result)) == SCM_NIL;
    }
    if (!ok) fprintf(stderr, "Retained eval closure: %s\n", error.message);
    pscm_release(handle);
    return ok && pscm_vm_collect(vm) && pscm_vm_memory(vm).source_forms == initial_forms;
}

static int body_file(void *data, const char *from, const char *path, const char **name, const char **source) {
    int *reads = data;
    if (!strcmp(from, "datum-test") && !strcmp(path, "defs.scm")) {
        *name = "module/defs.scm";
        *source = "(define (read-local) local) (include-ci \"more.scm\")";
    } else if (!strcmp(from, "module/defs.scm") && !strcmp(path, "more.scm")) {
        *name = "module/more.scm";
        *source = "(DEFINE LOCAL (+ START 2))";
    } else return 0;
    (*reads)++;
    return 1;
}

static int check_internal_definitions(pscm_vm *vm) {
    int reads = 0;
    pscm_vm_set_include_resolver(vm, body_file, &reads);
    int ok = submit(vm,
        "(define resume-init #f) (define local 'outside)"
        "(define-syntax outer? (syntax-rules (local) ((_ local) #t) ((_ _) #f)))"
        "(define (run-body escape)"
        "  (define matched (outer? local))"
        "  (define-syntax emit (syntax-rules () ((_ name expr) (begin (define name expr)))))"
        "  (emit start (call/cc (lambda (k) (set! resume-init k) (escape 17))))"
        "  (include \"defs.scm\")"
        "  (if matched -1 (read-local)))"
        "(call/cc run-body)", PSCM_OK, scm_from_fixnum(17), NULL) &&
        reads == 2 && pscm_vm_collect(vm) &&
        submit(vm, "(resume-init 7)", PSCM_OK, scm_from_fixnum(9), NULL) && reads == 2 &&
        submit(vm, "(let ((x 10)) (let () (define a x) (define x 20) a))",
               PSCM_ERROR, SCM_VOID, "uninitialized") &&
        submit(vm, "(let ((x 10)) (let () (define a (set! x 7)) (define x 20) a))",
               PSCM_ERROR, SCM_VOID, "uninitialized") &&
        submit(vm, "(let () (define x 1) (begin (define-values (a x) (values 2 3))) a)",
               PSCM_ERROR, SCM_VOID, "duplicate internal definition") &&
        submit(vm, "(let () (include \"missing.scm\") 1)", PSCM_ERROR, SCM_VOID, "missing.scm") &&
        submit(vm, "(let () (define-values (a b) (values 4 5)) (+ a b))",
               PSCM_OK, scm_from_fixnum(9), NULL) &&
        submit(vm,
            "(define-library (body-test literals) (export outer?) (import (scheme base))"
            " (begin (define-syntax outer? (syntax-rules (x) ((_ x) #t) ((_ _) #f)))))"
            "(eval '(let () (declare result (outer? x))"
            "         (cond-expand (r7rs (declare x 1)) (else)) result)"
            "      (environment '(rename (scheme base) (define declare))"
            "                   '(only (body-test literals) outer?)))", PSCM_OK, SCM_FALSE, NULL);
    pscm_vm_set_include_resolver(vm, NULL, NULL);
    return ok;
}

int main(void) {
    pscm_error error = {0};
    pscm_vm *vm = pscm_vm_create(NULL, &error);
    if (!vm) return 1;
    int ok = check_datums(vm) && check_definitions(vm) && check_retained(vm) && check_internal_definitions(vm);
    ok = ok &&
        submit(vm, "(let-syntax ((m (syntax-rules () (#(m x) x)))) (m 2))",
               PSCM_ERROR, SCM_VOID, "pattern") &&
        submit(vm, "(boolean=? #f #t 0)", PSCM_ERROR, SCM_VOID, "boolean") &&
        submit(vm, "(symbol=? 'x 'y 0)", PSCM_ERROR, SCM_VOID, "symbol") &&
        submit(vm, "(list-ref '(x) 1)", PSCM_ERROR, SCM_VOID, NULL) &&
        submit(vm, "(define-syntax check-bindings (syntax-rules () ((_) #t)"
                   " ((_ (name value) tail ...) (check-bindings tail ...))"
                   " ((_ bad tail ...) (syntax-error \"bad binding\")))) (check-bindings (a 1) (b 2))",
               PSCM_OK, SCM_TRUE, NULL) &&
        submit(vm, "(check-bindings (a 1) bad (c 3))", PSCM_ERROR, SCM_VOID, "bad binding") &&
        submit(vm, "(+ 2 3)", PSCM_OK, scm_from_fixnum(5), NULL);
    pscm_vm_destroy(vm);
    return !ok;
}
