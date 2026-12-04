"""Exercise library expansion, initialization and isolation through generated C."""
import argparse
import csv
from pathlib import Path
import tempfile
import subprocess
from compiled_driver import compiler_options, run_program


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    compiler_options(parser)
    args = parser.parse_args()
    if not (args.compiler and args.runtime):
        parser.error("supply --compiler and --runtime")
    with tempfile.TemporaryDirectory(prefix="plague-library-") as work:
        root = Path(work)
        package = root / "pkg"
        package.mkdir()
        (package / "count.sld").write_text("""
(define-library (pkg count)
  (include-library-declarations "exports.scm")
  (import (only (scheme base) define define-syntax syntax-rules + set! begin))
  (include-ci "INIT.scm")
  (begin
    (define-syntax helper (syntax-rules () ((_ delta) (begin (set! n (+ n delta)) n))))
    (define-syntax bump! (syntax-rules () ((_ delta) (helper delta))))
    (define (next) (set! n (+ n 1)) n))
)""", encoding="utf-8")
        (package / "exports.scm").write_text("(export n bump! (rename next advance))", encoding="utf-8")
        (package / "INIT.scm").write_text("(DEFINE N 40)", encoding="utf-8")
        (package / "dynamic.sld").write_text(
            '(define-library (pkg dynamic) (import (scheme base)) (export y) (include "y.scm"))',
            encoding="utf-8")
        (package / "y.scm").write_text("(define y 88)", encoding="utf-8")
        program = root / "main.scm"
        program.write_text("""
(define-library (surface)
  (cond-expand ((library (pkg count))
    (import (prefix (pkg count) c:) (only (scheme base) if))
    (export (rename c:bump! inc!) (rename if choose)))))
(define-library (generated) (import (scheme base)) (export a b)
  (begin
    (define-syntax generate
      (syntax-rules () ((_ name initial)
        (begin (define private initial) (define-syntax name (syntax-rules () ((_) private)))))))
    (generate a 7) (generate b 13)))
(define-library (later) (import (scheme base)) (export y) (begin (define y 77)))
(import (scheme base) (scheme eval) (surface) (generated) (rename (only (pkg count) advance) (advance tick))
        (except (pkg count) bump! advance))
(define gen (environment '(generated)))
(define dyn (environment '(surface) '(pkg count) '(scheme base)))
(if (and (equal? (list (a) (b) (eval '(a) gen) (eval '(b) gen)) '(7 13 7 13))
         (= (tick) 41) (= n 41)
         (let ((n 9) (+ #f) (helper #f))
           (choose (= (inc! 3) 44) (= n 9) (error "unused")))
         (= n 44) (= (eval 'n dyn) 44)
         (= (eval '(inc! 5) dyn) 49) (= n 49)
         (eq? tick (eval 'advance dyn))
         (= (eval 'y (environment '(later))) 77)
         (= (eval 'y (environment '(pkg dynamic))) 88)
         (guard (e (else #t)) (environment '(pkg absent)) #f))
    (write-string "PASS libraries") (error "library locations"))
""", encoding="utf-8")
        result = run_program(args, program)
        if result.returncode or result.stdout != b"PASS libraries" or result.stderr:
            raise RuntimeError((result.stderr or result.stdout).decode("utf-8", "replace"))
        inventory = {}
        with Path(__file__).with_name("exports.tsv").open(encoding="utf-8-sig", newline="") as stream:
            for row in csv.DictReader(stream, delimiter="\t"):
                inventory.setdefault(row["library"], []).append(row["identifier"])
        for library, expected in inventory.items():
            program.write_text(f"(import (scheme {library}))", encoding="utf-8")
            result = subprocess.run([args.compiler.resolve(), "--list-imports", program],
                                    capture_output=True, text=True, check=True, timeout=20)
            actual = result.stdout.splitlines()
            if sorted(actual) != sorted(expected):
                raise RuntimeError(f"{library}: expected {sorted(expected)}, got {sorted(actual)}")
        negative = [
            ("(import (scheme base) (rename (only (pkg count) n) (n +)))",
             "conflicting binding: +"),
            ("(import (only (scheme base))) (+ 1 2)", "unbound identifier +"),
            ("(import (only (scheme base) +)) (if #t 1 2)", "unbound identifier if"),
            ("(import (only (pkg count) missing))", "unavailable export"),
            ("(import (scheme base) (only (pkg count) n)) (set! n 0)", "imported binding"),
            ("(define-library (bad) (import (only (scheme base) define)) "
             "(begin (define x (+ 1 2)))) (import (bad))", "unbound identifier +"),
            ("(define-library (a) (import (b))) (define-library (b) (import (a))) "
             "(import (a))", "cyclic library"),
        ]
        for source, expected in negative:
            program.write_text(source, encoding="utf-8")
            result = subprocess.run([args.compiler.resolve(), program, "-o", root / "rejected.c"],
                                    capture_output=True, timeout=20)
            if result.returncode != 1 or expected.encode() not in result.stderr:
                raise RuntimeError(f"{expected}: exit {result.returncode}, {result.stderr!r}")
    print("PASS compiled libraries")


if __name__ == "__main__":
    main()
