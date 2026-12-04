"""Exercise each Appendix A import under its own prefix in a fresh program."""
import argparse
import csv
import os
from pathlib import Path
from compiled_driver import compiler_options, check_driver, run_program
import tempfile

ROOT = Path(__file__).resolve().parent


def rows(filename):
    with (ROOT / filename).open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path, nargs="?")
    compiler_options(parser)
    parser.add_argument("--results", type=Path, help="write the per-import evidence table")
    args = parser.parse_args()
    check_driver(parser, args)
    exports = rows("exports.tsv")
    specs = rows("binding-behavior.tsv")
    probes = {row["identifier"]: row for row in specs}
    if len(probes) != len(specs) or set(probes) != {row["identifier"] for row in exports}:
        raise ValueError("behavior inventory differs from the exported identifiers")
    libraries = sorted({row["library"] for row in exports})
    helpers = " ".join(f"(scheme {lib})" for lib in libraries)
    results = []
    with tempfile.TemporaryDirectory(prefix="plague-bindings-") as work:
        for index, row in enumerate(exports):
            lib, name = row["library"], row["identifier"]
            probe = probes[name]
            subject = f"tested:{name}"
            expr = probe["predicate"].replace("OP", subject)
            if subject not in expr:
                raise ValueError(f"{name} has no invocation")
            directory = Path(work) / str(index)
            directory.mkdir()
            for path, contents in {"fixture.txt": "hello\n", "load.scm": "(define loaded 29)",
                                   "extra.scm": "(define included 7)", "fold.scm": "(DEFINE INCLUDED 8)"}.items():
                (directory / path).write_text(contents, encoding="utf-8")
            program = directory / "check.scm"
            program.write_text(f"(import {helpers} (prefix (scheme {lib}) tested:))\n"
                               f'(if {expr} (write-string "PASS") (error "predicate failed"))\n',
                               encoding="utf-8")
            proc = run_program(args, program, ["argument with spaces"],
                               env={**os.environ, "PSCM_BOUNDARY_TEST": "a=b"}, timeout=20)
            ok = proc.returncode == 0 and proc.stdout == b"PASS" and not proc.stderr
            if name in ("exit", "emergency-exit"):
                ok = proc.returncode == 23 and not proc.stdout and not proc.stderr
            elif name == "syntax-error":
                ok = proc.returncode == 1 and b"intentional qualification diagnostic" in proc.stderr
            if not ok:
                print(f"FAIL (scheme {lib}) {name}: exit {proc.returncode}, "
                      f"{(proc.stderr or proc.stdout).decode('utf-8', 'replace').strip()}")
            results.append((lib, name, probe["section"], "PASS" if ok else "FAIL"))
    if args.results:
        with args.results.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
            writer.writerow(("library", "identifier", "section", "compiler" if args.compiler else "evaluator"))
            writer.writerows(results)
    passed = sum(row[-1] == "PASS" for row in results)
    print(f"{passed}/{len(results)} imported bindings passed their behavioral probes")
    return int(passed != len(results))


if __name__ == "__main__":
    raise SystemExit(main())
