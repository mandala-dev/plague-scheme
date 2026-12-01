#include "embed/eval.h"
#include <stdio.h>
#include <locale.h>
#include <string.h>

#define CHECK(test)                                                                                          \
    do {                                                                                                     \
        if (!(test)) {                                                                                       \
            fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #test, error.message);                           \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)

int main(void) {
    pscm_error error = {0};
    pscm_vm *vm = pscm_vm_create(NULL, &error);
    CHECK(vm);
    scm_val value;
    CHECK(pscm_eval(vm, "setup",
                    "(define s (string-copy \"abc\")) (define v (vector 1 2))"
                    "(define b (bytevector 0 255))",
                    NULL, &error) == PSCM_OK);
    const char *invalid[] = {"(string-copy! s 2 s 0 2)",
                             "(string-set! s 3 #\\x3bb)",
                             "(string-fill! s #\\a 2 1)",
                             "(utf8->string #u8(192 128))",
                             "(utf8->string #u8(237 160 128))",
                             "(utf8->string #u8(206 187) 1)",
                             "(integer->char 4294967361)",
                             "(integer->char 55296)",
                             "(vector-copy! v 1 v)",
                             "(bytevector-copy! b -1 b)",
                             "(make-bytevector 2 #t)",
                             "(make-vector 2305843009213693952)",
                             "(floor/ 1 0)",
                             "(floor/ 2.5 2)",
                             "(exact-integer-sqrt -1)",
                             "(expt 2 2048)",
                             "(number->string 1 3)"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); i++) {
        CHECK(pscm_eval(vm, "invalid", invalid[i], NULL, &error) == PSCM_ERROR);
        CHECK(pscm_vm_collect(vm));
    }
    CHECK(pscm_eval(vm, "unchanged", "(equal? (list s v b) '(\"abc\" #(1 2) #u8(0 255)))", &value, &error) ==
              PSCM_OK &&
          value == SCM_TRUE);
    CHECK(pscm_eval(vm, "bounds",
                    "(and (= (remainder -4611686018427387904 -1) 0)"
                    " (> 9007199254740993 9007199254740992.0)"
                    " (call-with-values (lambda () (exact-integer-sqrt 4611686018427387903))"
                    "  (lambda (q r) (and (= q 2147483647) (= r 4294967294))))"
                    " (inexact? (sqrt 4611686018427387903))"
                    " (= (string->number (number->string -4611686018427387904 2) 2) -4611686018427387904)"
                    " (not (string->number \"1\\x0;\")) (not (string->number \"0x10\"))"
                    " (= (string->number \"4611686018427387904\") (quotient -4611686018427387904 -1)))",
                    &value, &error) == PSCM_OK &&
          value == SCM_TRUE);
    CHECK(pscm_eval(vm, "wide-exact",
                    "(define huge (expt 2 1000)) (define tiny (/ -1 (expt 2 1074)))"
                    "(and (exact-integer? huge) (odd? (+ huge 1)) (even? huge)"
                    " (< (- huge 1) (inexact huge) (+ huge 1))"
                    " (= tiny (exact (inexact tiny))) (negative? tiny)"
                    " (= (floor tiny) -1) (= (ceiling tiny) (round tiny) 0)"
                    " (= (abs (- huge)) (gcd (* 6 huge) (* 35 huge)))"
                    " (= (inexact (expt 2 1024)) +inf.0) (< (expt 2 1024) +inf.0)"
                    " (= (string->number (number->string huge 2) 2) huge)"
                    " (= #e1e100 (expt 10 100))"
                    " (equal? #u8(100000000000000000000/100000000000000000000) #u8(1))"
                    " (not (string->number \"4611686018427387905/993\")))",
                    &value, &error) == PSCM_OK && value == SCM_TRUE);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "after-collection",
                    "(and (= (denominator tiny) (expt 2 1074)) (= huge (expt 2 1000)))",
                    &value, &error) == PSCM_OK && value == SCM_TRUE);
    CHECK(pscm_eval(vm, "features",
                    "(and (cond-expand (full-unicode (= (char->integer (integer->char #x10ffff)) #x10ffff)) "
                    "(else #f))"
                    " (cond-expand (ieee-float (and (infinite? +inf.0) (nan? +nan.0) (eqv? -0.0 "
                    "(string->number \"-0.0\")))) (else #f))"
                    " (cond-expand (exact-complex (exact? #e1.2+3.4i)) (else #f))"
                    " (= (floor-remainder 9007199254740993 2.0) 1.0)"
                    " (= (string->number \"-9223372036854775808/2\") -4611686018427387904))",
                    &value, &error) == PSCM_OK &&
          value == SCM_TRUE);
    CHECK(pscm_eval(vm, "record-promise",
                    "(import (scheme lazy))"
                    "(let () (define-record-type <r> (make x) r? (x get))"
                    " (let* ((x (string-copy \"ok\")) (p (delay (get (make x))))) (lambda () (force p))))",
                    &value, &error) == PSCM_OK);
    pscm_handle *get = pscm_retain(vm, value);
    CHECK(get && pscm_vm_collect(vm));
    for (int i = 0; i < 2; i++) {
        CHECK(pscm_call(vm, pscm_value(get), 0, NULL, &value, &error));
        CHECK(scm_is_string(value) && !strcmp(((scm_string_t *)scm_to_ptr(value))->data, "ok"));
        CHECK(pscm_vm_collect(vm));
    }
    CHECK(pscm_eval(vm, "retry",
                    "(define attempts 0) (define pending (delay (begin "
                    "(set! attempts (+ attempts 1)) (if (= attempts 1) (error \"retry\") attempts)))) (force "
                    "pending)",
                    NULL, &error) == PSCM_ERROR);
    CHECK(pscm_vm_collect(vm));
    CHECK(pscm_eval(vm, "force-again", "(= (force pending) (force pending) attempts 2)", &value, &error) ==
              PSCM_OK &&
          value == SCM_TRUE);
    CHECK(pscm_eval(vm, "bad-record", "(define-record-type <bad> (bad x) bad? (x bad?))", NULL, &error) ==
          PSCM_ERROR);
    CHECK(!pscm_lookup(vm, "bad", &value, &error));
    CHECK(pscm_eval(vm, "case-directive",
                    "#!fold-case (eq? 'Stra\xc3\x9f"
                    "e 'STRASSE)",
                    &value, &error) == PSCM_OK &&
          value == SCM_TRUE);
    if (setlocale(LC_NUMERIC, "de-DE") || setlocale(LC_NUMERIC, "de_DE.UTF-8")) {
        CHECK(pscm_eval(vm, "locale",
                        "(and (= 0.125 (string->number \"0.125\")) (string=? (number->string 0.1) \"0.1\"))",
                        &value, &error) == PSCM_OK &&
              value == SCM_TRUE);
        CHECK(!strcmp(localeconv()->decimal_point, ","));
        setlocale(LC_NUMERIC, "C");
    }
    pscm_release(get);
    CHECK(pscm_vm_collect(vm));
    pscm_vm_destroy(vm);
    return 0;
}
