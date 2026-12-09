"""Run individual R7RS programs through a compiler, a Scheme program runner, or both."""
import argparse
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def cases():
    seen = set()
    for line in Path(__file__).with_name("cases.txt").read_text(encoding="utf-8-sig").splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        name, libraries, predicate = (part.strip() for part in line.split("|", 2))
        if name in seen:
            raise ValueError(f"duplicate case {name}")
        seen.add(name)
        imports = " ".join(f"(scheme {lib})" for lib in ["base", *libraries.split()])
        source = (f"(import {imports})\n"
                  f'(if {predicate}\n    (begin (write-string "PASS {name}") (newline))\n'
                  f'    (error "failed {name}"))\n')
        yield name, source


def invoke(args, directory, timeout):
    result = subprocess.run(args, cwd=directory, capture_output=True, timeout=timeout)
    if result.returncode:
        diagnostic = (result.stderr or result.stdout).decode("utf-8", "replace")
        raise RuntimeError(f"{Path(args[0]).name} exited {result.returncode}: {diagnostic[:600]}")
    return result.stdout.decode("utf-8", "replace").splitlines()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", type=Path, help="path to the Scheme-to-C compiler")
    parser.add_argument("--runner", type=Path, help="executable accepting one Scheme program path")
    parser.add_argument("--runner-arg", action="append", default=[], help="argument before the Scheme program path")
    parser.add_argument("--cc", default="clang")
    parser.add_argument("--cc-arg", action="append", default=[], help="C compiler or linker flag")
    parser.add_argument("--case", action="append", help="run a named case (repeatable)")
    parser.add_argument("--emit", type=Path, help="write standalone Scheme programs here")
    parser.add_argument("--timeout", type=int, default=20, help="seconds allowed per process")
    args = parser.parse_args()
    if not (args.compiler or args.runner or args.emit):
        parser.error("supply --compiler, --runner, or --emit")
    corpus = dict(cases())
    names = args.case or corpus.keys()
    if set(names) - corpus.keys():
        parser.error("unknown case name")
    failures = 0
    with tempfile.TemporaryDirectory(prefix="plague-r7rs-") as work:
        directory = Path(work)
        objects = []
        if args.compiler:
            for unit in ["runtime/record", "runtime/promise", "runtime/types", "runtime/prims",
                         "compiler/read", "compiler/parser", "compiler/lexer", "compiler/memory",
                         "compiler/syntax", "compiler/features", "repl/loop", "embed/compiled", "embed/files", "embed/eval",
                         "embed/machine", "embed/record", "embed/library", "embed/syntax"]:
                obj = directory / (unit.replace("/", "-") + ".o")
                invoke([args.cc, *args.cc_arg, "-c", ROOT / "src" / (unit + ".c"),
                        "-I", ROOT / "src", "-o", obj], directory, args.timeout)
                objects.append(obj)
        for name in names:
            source = corpus[name]
            case_dir = directory / name
            case_dir.mkdir(exist_ok=True)
            program = case_dir / (name + ".scm")
            program.write_text(source, encoding="utf-8")
            if args.emit:
                args.emit.mkdir(parents=True, exist_ok=True)
                (args.emit / program.name).write_text(source, encoding="utf-8")
            for mode, engine in [("compiled", args.compiler), ("runner", args.runner)]:
                if not engine:
                    continue
                try:
                    if mode == "compiled":
                        invoke([engine.resolve(), "-o", "main.c", program], case_dir, args.timeout)
                        exe = case_dir / ("program.exe" if os.name == "nt" else "program")
                        libraries = [] if os.name == "nt" else ["-lm"]
                        invoke([args.cc, *args.cc_arg, "main.c", *objects, "-I", ROOT / "src",
                                *libraries, "-o", exe], case_dir, args.timeout)
                        command = [exe]
                    else:
                        command = [engine.resolve(), *args.runner_arg, program]
                    lines = invoke(command, case_dir, args.timeout)
                    if lines != [f"PASS {name}"]:
                        raise RuntimeError(f"unexpected program output {lines[:4]}")
                    print(f"PASS {mode} {name}")
                except (RuntimeError, subprocess.TimeoutExpired, OSError) as exc:
                    failures += 1
                    print(f"FAIL {mode} {name}: {exc}")
            shutil.rmtree(case_dir)
    return int(bool(failures))


if __name__ == "__main__":
    raise SystemExit(main())

