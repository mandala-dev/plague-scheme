"""Build and run a generated Scheme executable against the configured runtime."""
from pathlib import Path
import os
import subprocess

ROOT = Path(__file__).resolve().parents[2]


def compiler_options(parser):
    parser.add_argument("--compiler", type=Path)
    parser.add_argument("--cc", default="clang")
    parser.add_argument("--cc-arg", action="append", default=[])
    parser.add_argument("--runtime", type=Path, help="CMake-built runtime archive")


def run_program(args, program, arguments=(), *, timeout=30, env=None, runner_args=(),
                compiler_args=(), stdin=None):
    if args.compiler:
        generated = program.with_suffix(".c")
        executable = program.with_suffix(".exe" if os.name == "nt" else ".run")
        commands = [[args.compiler.resolve(), *compiler_args, program, "-o", generated],
                    [args.cc, *args.cc_arg, generated, args.runtime.resolve(), "-I", ROOT / "src",
                     *([] if os.name == "nt" else ["-lm"]), "-o", executable],
                    [executable, *arguments]]
    else:
        commands = [[args.runner.resolve(), *runner_args, program, *arguments]]
    try:
        for cmd in commands:
            result = subprocess.run(cmd, cwd=program.parent, capture_output=True, timeout=timeout, env=env,
                                    input=stdin if cmd is commands[-1] else None)
            if result.returncode:
                break
        return result
    finally:
        if args.compiler:
            generated.unlink(missing_ok=True)
            executable.unlink(missing_ok=True)


def check_driver(parser, args):
    if bool(args.compiler) == bool(args.runner):
        parser.error("select an evaluator runner or --compiler")
    if args.compiler and not args.runtime:
        parser.error("--compiler requires --runtime")


if __name__ == "__main__":
    import argparse
    import shutil
    import sys
    import tempfile

    parser = argparse.ArgumentParser(description=__doc__)
    compiler_options(parser)
    parser.add_argument("--expect-line", help="require exactly this line on stdout")
    parser.add_argument("source", type=Path)
    options = parser.parse_args()
    if not (options.compiler and options.runtime):
        parser.error("supply --compiler and --runtime")
    with tempfile.TemporaryDirectory(prefix="plague-compiled-") as directory:
        source = Path(directory) / options.source.name
        shutil.copyfile(options.source, source)
        result = run_program(options, source)
        sys.stdout.buffer.write(result.stdout)
        sys.stderr.buffer.write(result.stderr)
        if options.expect_line is not None and result.stdout.splitlines() != [options.expect_line.encode()]:
            sys.exit(f"Expected output line {options.expect_line!r}, got {result.stdout!r}")
        raise SystemExit(result.returncode)
