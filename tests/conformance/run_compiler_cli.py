"""Check observable output, process status and compiler diagnostics at the CLI."""
import argparse
import os
from pathlib import Path
import tempfile
from compiled_driver import compiler_options, run_program


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    compiler_options(parser)
    args = parser.parse_args()
    if not (args.compiler and args.runtime):
        parser.error("supply --compiler and --runtime")
    with tempfile.TemporaryDirectory(prefix="plague-compiler-cli-") as work:
        source = Path(work) / "check.scm"

        def run(program, status=0, output=b"", diagnostic=None):
            source.write_text(program, encoding="utf-8")
            result = run_program(args, source, ["argument with spaces"],
                                 env={**os.environ, "PSCM_BOUNDARY_TEST": "a=b"})
            if (result.returncode != status or result.stdout != output or
                    (diagnostic not in result.stderr if diagnostic else bool(result.stderr))):
                raise RuntimeError(f"{program}: exit {result.returncode}, "
                                   f"stdout {result.stdout!r}, stderr {result.stderr!r}")

        run("42")
        run("(define (f n) (+ 1 n)) (display (f 41)) (newline)", output=b"42" + os.linesep.encode())
        run("(define x", 1, diagnostic=b"check.scm:1:")
        run("(lambda (x x) x)", 1, diagnostic=b"duplicate formal")
        run("(define-record-type bad (make x) bad? (x bad?))", 1, diagnostic=b"duplicate record binding")
        run('(define-syntax check-bindings (syntax-rules () ((_) #t)'
            ' ((_ (name value) tail ...) (check-bindings tail ...))'
            ' ((_ bad tail ...) (syntax-error "bad binding"))))'
            ' (check-bindings (a 1) bad (c 3))', 1, diagnostic=b"bad binding")
        imports = "(import (scheme base) (scheme process-context))"
        for proc in ("exit", "emergency-exit"):
            for value, code in (("", 0), ("#f", 1), ("#t", 0), ("23", 23), ("256", 1)):
                run(f'{imports} (write-string "before") ({proc} {value}) (write-string "after")',
                    code, b"before")
            after = b"1234" if proc == "exit" else b"12"
            run(imports + '(dynamic-wind (lambda () (write-string "1"))'
                ' (lambda () (dynamic-wind (lambda () (write-string "2"))'
                f' (lambda () ({proc} 17)) (lambda () (write-string "3"))))'
                ' (lambda () (write-string "4"))) (write-string "after")', 17, after)
        run(imports + '(write-string (cadr (command-line))) (write-string "|")'
            ' (write-string (get-environment-variable "PSCM_BOUNDARY_TEST"))',
            output=b"argument with spaces|a=b")
    print("PASS compiled CLI")


if __name__ == "__main__":
    main()
