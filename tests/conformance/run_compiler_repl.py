"""Drive the evaluator REPL linked into a generated executable."""
import argparse
from pathlib import Path
import tempfile

from compiled_driver import compiler_options, run_program


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    compiler_options(parser)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="plague-compiled-repl-") as work:
        source = Path(work) / "counter.scm"
        source.write_text("""
(define-library (stored)
  (import (scheme base))
  (export tick)
  (begin (define hidden 100) (define (tick) (set! hidden (+ hidden 1)) hidden)))
(import (scheme base) (stored))
(define counter (tick))
(define (bump n) (set! counter (+ counter n)) counter)
(define (use f) (f counter))
""", encoding="utf-8")
        transcript = b"""(define retained bump)
(define (twice x)
  (* x 2))
]
(set! counter 20)
(values (retained 1) 'ok)
(error "recover")
(use twice)
(define counter 50)
(bump 2)
hidden
(import (stored))
(tick)
(exit 17)
"""
        result = run_program(args, source, compiler_args=["--repl"], stdin=transcript)
        errors = result.stderr.decode().splitlines()
        if (result.returncode != 17 or result.stdout.splitlines() != [b"21", b"ok", b"42", b"52", b"102"]
                or len(errors) != 3 or "<stdin>" not in errors[0] or "recover" not in errors[1]
                or "unbound variable hidden" not in errors[2]):
            raise RuntimeError(f"exit {result.returncode}, stdout {result.stdout!r}, stderr {result.stderr!r}")

        source.write_text("(define flag 42)", encoding="utf-8")
        result = run_program(args, source, compiler_args=["--repl"], stdin=b"flag\n")
        if result.returncode or result.stdout.splitlines() != [b"42"] or result.stderr:
            raise RuntimeError(f"EOF transcript: {result}")
    print("PASS compiled bindings in evaluated REPL")


if __name__ == "__main__":
    main()
