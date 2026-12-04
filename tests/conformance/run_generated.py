"""Reproduce generated evaluator checks with --seed N --count 1."""
import argparse
from fractions import Fraction
from math import gcd, isqrt
from pathlib import Path
import random
from compiled_driver import compiler_options, check_driver, run_program
import tempfile


def arithmetic(rng, depth, checks):
    if not depth:
        value = Fraction(rng.randrange(-9, 10), rng.randrange(1, 6))
        return str(value), value
    left, x = arithmetic(rng, depth - 1, checks)
    right, y = arithmetic(rng, depth - 1, checks)
    operation = rng.choice(["+", "-", "*", "/"] if y else ["+", "-", "*"])
    if operation == "+":
        expected = x + y
    elif operation == "-":
        expected = x - y
    elif operation == "*":
        expected = x * y
    else:
        expected = x / y
    body = f"({operation} a b)"
    expressions = [f"(let ((a {left}) (b {right})) {body})",
                   f"((lambda (a b) {body}) {left} {right})",
                   f"(let-values (((a b) (values {left} {right}))) {body})"]
    expr = rng.choice(expressions)
    # Check smaller subtrees first so a failure prints a reduced reproducer.
    checks.append((expr, expected))
    return expr, expected


def wide_arithmetic(rng):
    a = rng.getrandbits(rng.randint(70, 900)) * rng.choice((-1, 1))
    b = (rng.getrandbits(rng.randint(65, 700)) | 1) * rng.choice((-1, 1))
    root = isqrt(abs(a))
    q = int(Fraction(a, b))
    reciprocal = Fraction(1, b)
    return [
        (f"(+ {a} {b})", a + b), (f"(- {a} {b})", a - b), (f"(* {a} {b})", a * b),
        (f"(floor-quotient {a} {b})", a // b), (f"(modulo {a} {b})", a % b),
        (f"(quotient {a} {b})", q), (f"(remainder {a} {b})", a - b * q),
        (f"(gcd {a} {b})", gcd(a, b)), (f"(lcm {a} {b})", abs(a * b) // gcd(a, b)),
        (f"(call-with-values (lambda () (exact-integer-sqrt {abs(a)})) list)",
         f"'({root} {abs(a) - root * root})"),
        (f"(number->string {a} 16)", f'"{a:x}"'), (f"(inexact {a})", repr(float(a))),
        (f"(/ 1 {b})", reciprocal), (f"(inexact {reciprocal})", repr(float(reciprocal))),
    ]


def graph(rng):
    size = rng.randint(2, 9)
    edges = [rng.randrange(size) for _ in range(size)]
    return f"""
    (let ((nodes (make-vector {size})) (edges '#({' '.join(map(str, edges))})))
      (do ((i 0 (+ i 1))) ((= i {size}))
        (vector-set! nodes i (vector i #f #f)))
      (do ((i 0 (+ i 1))) ((= i {size}))
        (let ((v (vector-ref nodes i)))
          (vector-set! v 1 (vector-ref nodes (modulo (+ i 1) {size})))
          (vector-set! v 2 (vector-ref nodes (vector-ref edges i)))))
      (let ((p (open-output-string)))
        (write-shared nodes p)
        (let ((copy (read (open-input-string (get-output-string p)))))
          (let loop ((i 0))
            (or (= i {size})
                (let ((v (vector-ref copy i)))
                  (and (= i (vector-ref v 0))
                       (eq? (vector-ref v 1) (vector-ref copy (modulo (+ i 1) {size})))
                       (eq? (vector-ref v 2) (vector-ref copy (vector-ref edges i)))
                       (loop (+ i 1)))))))))
    """


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path, nargs="?")
    compiler_options(parser)
    parser.add_argument("--seed", type=int, default=7000)
    parser.add_argument("--count", type=int, default=96)
    args = parser.parse_args()
    if args.count < 1:
        parser.error("--count must be positive")
    check_driver(parser, args)
    arithmetic_count = 0
    with tempfile.TemporaryDirectory(prefix="plague-generated-") as work:
        program = Path(work) / "generated.scm"
        for seed in range(args.seed, args.seed + args.count):
            rng = random.Random(seed)
            checks = []
            arithmetic(rng, 3, checks)
            # The Scheme checker shows the exact expression, expected value and observation.
            forms = ["(import (scheme base) (scheme read) (scheme write))",
                     "(define-syntax check (syntax-rules () ((_ expr want)"
                     " (let ((actual expr)) (if (equal? actual want) #t"
                     " (error \"generated mismatch\" 'expr want actual))))))"]
            graph_expr = graph(rng)
            checks.extend(wide_arithmetic(rng))
            arithmetic_count += len(checks)
            forms.extend(f"(check {expr} {value})" for expr, value in checks)
            forms.extend([f"(check {graph_expr} #t)", '(write-string "PASS")'])
            program.write_text("\n".join(forms), encoding="utf-8")
            run = run_program(args, program, runner_args=("--steps", "200000"), timeout=30)
            if run.returncode or run.stdout != b"PASS" or run.stderr:
                print(f"Seed {seed}: {(run.stderr or run.stdout).decode('utf-8', 'replace')}")
                return 1
    print(f"{arithmetic_count} arithmetic and {args.count} graph checks passed from seed {args.seed}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
