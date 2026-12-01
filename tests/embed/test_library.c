#include "embed/eval.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #expr, error.message); return 1; } } while (0)

static int resolve(void *context, const char *from, scm_val name, const char **filename, const char **source) {
    int *requests = context;
    scm_symbol_t *first = scm_to_ptr(scm_car(name));
    if (!strcmp(first->name, "counter") && !strcmp(from, "app/main.scm")) {
        (*requests)++;
        *filename = "modules/counter.sld";
        *source = "(define-library (counter 1) (export (rename next advance) current n choose bump!)"
                  " (import (only (scheme base) define set! + define-syntax syntax-rules begin)"
                  "         (only (support) start choose))"
                  " (begin (define n start) (define (next) (set! n (+ n 1)) n) (define (current) n)"
                  "        (define-syntax bump! (syntax-rules () ((_ delta) (begin (set! n (+ n delta)) n))))))";
        return 1;
    }
    if (!strcmp(first->name, "support") && !strcmp(from, "modules/counter.sld")) {
        (*requests)++;
        *filename = "modules/support.sld";
        *source = "(define-library (support) (export start (rename if choose))"
                  " (import (scheme base)) (begin (define start 40)))";
        return 1;
    }
    if (!strcmp(first->name, "wrong")) {
        *filename = "wrong.sld";
        *source = "(define-library (different) (export))";
        return 1;
    }
    return 0;
}

int main(void) {
    pscm_error error = {0};
    pscm_vm *vm = pscm_vm_create(NULL, &error);
    CHECK(vm);
    int requests = 0;
    pscm_vm_set_library_resolver(vm, resolve, &requests);
    scm_val value;
    CHECK(pscm_eval(vm, "app/main.scm",
        "(import (rename (only (counter 1) advance) (advance tick))"
        "        (prefix (except (counter 1) advance) c:))"
        "(and (= (tick) 41) (= c:n 41) (= (c:current) 41) (c:choose #t #t unknown))",
        &value, &error) == PSCM_OK && value == SCM_TRUE && requests == 2);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "more", "(import (only (counter 1) n)) (= (tick) n)", &value, &error) == PSCM_OK);
    CHECK(value == SCM_TRUE && requests == 2);
    CHECK(pscm_eval(vm, "macro", "(import (rename (only (counter 1) bump!) (bump! add!)))"
                    "(let ((n 100) (+ #f)) (and (= (add! 3) 45) (= n 100) (= (c:current) 45)))",
                    &value, &error) == PSCM_OK && value == SCM_TRUE);
    CHECK(pscm_eval(vm, "literals", "(define stop 1)"
                    "(define-syntax detect (syntax-rules (stop) ((_ stop) #t) ((_ other) #f)))"
                    "(and (detect stop) (let ((stop 2)) (not (detect stop))))", &value, &error) == PSCM_OK && value == SCM_TRUE);
    CHECK(pscm_eval(vm, "macro-closure", "(define-syntax getter (syntax-rules () ((_ x) (lambda () x))))"
                    "(define get-n (getter c:n)) #t", &value, &error) == PSCM_OK);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "later", "(= (get-n) 45)", &value, &error) == PSCM_OK && value == SCM_TRUE);
    CHECK(!pscm_lookup(vm, "next", &value, &error) && !pscm_lookup(vm, "start", &value, &error));
    CHECK(pscm_eval(vm, "private", "(set! n 7)", NULL, &error) == PSCM_ERROR);
    CHECK(pscm_eval(vm, "atomic", "(import (only (counter 1) advance) (only (counter 1) missing))",
                    NULL, &error) == PSCM_ERROR);
    CHECK(!pscm_lookup(vm, "advance", &value, &error));
    CHECK(pscm_eval(vm, "conflict", "(define take 0) (import (rename (only (counter 1) advance) (advance take)))",
                    NULL, &error) == PSCM_ERROR);
    CHECK(pscm_eval(vm, "cycle", "(define-library (a) (import (b))) (define-library (b) (import (a)))"
                    "(import (a))", NULL, &error) == PSCM_ERROR && strstr(error.message, "cyclic"));
    CHECK(pscm_eval(vm, "again", "(import (a))", NULL, &error) == PSCM_ERROR && strstr(error.message, "cyclic"));
    CHECK(pscm_eval(vm, "scope", "(define-library (hidden) (import (only (scheme base) define))"
                    " (begin (define x (+ 1 2)))) (import (hidden))", NULL, &error) == PSCM_ERROR);
    CHECK(strstr(error.message, "scope") && strstr(error.message, "unbound variable +"));
    CHECK(pscm_eval(vm, "host", "(import (wrong))", NULL, &error) == PSCM_ERROR && strstr(error.message, "wrong.sld"));
    char source_name[] = "closure-source.scm";
    CHECK(pscm_eval(vm, source_name, "(define (bad)\n  unknown-name)", NULL, &error) == PSCM_OK);
    source_name[0] = 'X';
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "call", "(bad)", NULL, &error) == PSCM_ERROR);
    CHECK(strstr(error.message, "closure-source.scm:2:3: unbound variable unknown-name"));
    CHECK(pscm_eval(vm, "shadow", "(let ((if +)) (= (if 1 2) 3))", &value, &error) == PSCM_OK && value == SCM_TRUE);
    CHECK(pscm_vm_collect(vm));
    pscm_vm_destroy(vm);
    return 0;
}
