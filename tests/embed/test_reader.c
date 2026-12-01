#include "embed/eval.h"
#include <stdio.h>
#include <string.h>

static int expect(pscm_vm *vm, const char *source, pscm_status status) {
    pscm_error error;
    scm_val value;
    pscm_status actual = pscm_eval(vm, "reader.scm", source, &value, &error);
    if (actual == status && (status != PSCM_OK || value == SCM_TRUE)) return 1;
    fprintf(stderr, "expected %d, got %d for %s\n%s\n", status, actual, source, error.message);
    return 0;
}

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

int main(void) {
    pscm_error error;
    FILE *input = tmpfile();
    CHECK(input);
    fputs("#|skip #|nested|#|# #0=(1 . #0#)\xce\xbb 42;last\r#u8(#e1.0 #xFF)", input);
    rewind(input);
    pscm_vm *vm = pscm_vm_create_with_ports(input, NULL, NULL, &error);
    CHECK(vm);
    CHECK(expect(vm, "(import (scheme base) (scheme read) (scheme write))"
                     "(define ring (read)) (eq? ring (cdr ring))", PSCM_OK));
    CHECK(pscm_vm_collect(vm));
    CHECK(expect(vm, "(and (eq? ring (cdr ring)) (equal? (peek-char) #\\x3bb)"
                     " (equal? (read-char) #\\x3bb) (= (read) 42)"
                     " (equal? (peek-char) #\\;) (equal? (read) #u8(1 255))"
                     " (eof-object? (read)))", PSCM_OK));
    CHECK(expect(vm, "(define out (open-output-string)) (write ring out)"
                     "(define snapshot (get-output-string out)) (display \"extra\" out)"
                     "(define copy (read (open-input-string snapshot)))"
                     "(and (eq? copy (cdr copy)) (equal? ring copy) (not (list? copy))"
                     " (not (equal? ring '#0=(2 . #0#))))", PSCM_OK));
    CHECK(expect(vm, "(define shared '#(#1=(|a\\|b| \"a\\x0;b\") #1#))"
                     "(define dest (open-output-string)) (write-shared shared dest)"
                     "(define restored (read (open-input-string (get-output-string dest))))"
                     "(and (equal? shared restored) (eq? (vector-ref restored 0) (vector-ref restored 1)))", PSCM_OK));
    CHECK(expect(vm, "(define loop #1=#(#1#)) (eq? loop (vector-ref loop 0))", PSCM_OK));
    CHECK(expect(vm, "(= (let ((\xce\xbb #e#x2a)) \xce\xbb) 42)", PSCM_OK));
    CHECK(expect(vm, "(equal? '(#;#1=(ignored) #1=x #1# . #;y z) '(x x . z))", PSCM_OK));
    CHECK(expect(vm, "(define p (open-input-string \"#1=x #1# 7\")) (eq? (read p) 'x)", PSCM_OK));
    CHECK(expect(vm, "(read p)", PSCM_ERROR));
    CHECK(expect(vm, "(= (read p) 7)", PSCM_OK));
    const char *invalid[] = {"'#1=#1#", "'(#1=a #1=b)", "'(#1# #1=a)", "#b102", "#e/2", "#x",
                             "#u8(3/2)", "#u8(256)", "#\\xd800", "\"\\x110000;\""};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); i++)
        CHECK(expect(vm, invalid[i], PSCM_ERROR));
    const char *partial[] = {"#| unclosed", "|abc", "'", "#;", "(", "#", "(define incomplete 1) #|"};
    for (size_t i = 0; i < sizeof(partial) / sizeof(*partial); i++)
        CHECK(expect(vm, partial[i], PSCM_INCOMPLETE));
    CHECK(expect(vm, "incomplete", PSCM_ERROR));
    CHECK(expect(vm, "(= 42 #e#b101010)", PSCM_OK));
    CHECK(expect(vm, "'\xD9\xA1" "abc", PSCM_ERROR)); /* Nd cannot start a bare identifier. */
    CHECK(expect(vm, "'a\xE2\x80\x8B" "b", PSCM_ERROR)); /* U+200B is outside the bare repertoire. */
    pscm_vm_destroy(vm);
    fclose(input);
    return 0;
}
