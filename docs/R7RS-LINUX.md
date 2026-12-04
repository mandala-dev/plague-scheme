# Linux embedded evaluator qualification

The Linux qualification uses the same report coverage inventory and public C API fixtures as the Windows qualification. Debug and Release also compile the established Scheme-to-C regression cases with Clang and GCC. The sanitizer configuration runs the evaluator gates and the portable compiler corpus with AddressSanitizer and UndefinedBehaviorSanitizer. It instruments the Scheme compiler, the generated portable executables, and their runtime, and disables sanitizer recovery. [Windows qualification](R7RS-WINDOWS.md)

The initial December 3, 2026 run used x86-64 Void Linux with kernel 6.18.66_1, glibc 2.41, Clang 21.1.8, GCC 14.2.1, CMake 4.2.2, Ninja 1.13.2 and Python 3.14.10. The working tree was based on `bb6185dbec8cf0a3ed238d3ebe23b691191ee272`. Its source and test SHA-256 was `2a68b9ba300e647320159ea79fd93adae1e8738629dbb681ccd36eee74f39940`. [Coverage validator](../tests/conformance/coverage.py)

| Gate | Debug | Release | Sanitized |
| --- | ---: | ---: | ---: |
| Evaluator CTest gates | 21/21 | 21/21 | 21/21 |
| Portable evaluator programs | 173/173 | 173/173 | 173/173 |
| Appendix A binding probes | 557/557 | 557/557 | 557/557 |
| Pinned Chibi assertions | 1,240/1,240 | 1,240/1,240 | 1,240/1,240 |
| Generated C regression cases, per C compiler | 79/79 | 79/79 | — |

All three generated coverage matrices match the Windows matrix row for row. Each records 1,349 passing evaluator rows and seven editorial or withdrawn entries. The Debug collection fixture sampled a peak managed heap of 1,166,284 bytes while discarding 50,000 strings of 4 KiB each with a 1 MiB collection interval. [Coverage matrix](qualification/windows-matrix.tsv) · [Collection fixture](../tests/embed/test_active_collection.c)

At qualification, the full 173-program compiler corpus yielded 79 passes and 94 failures with each C compiler. Clang and GCC passed the same cases as the Windows qualification. The roadmap tracks subsequent compiler parity work. [Qualification-era compiler results](qualification/windows-matrix.tsv) · [Compiler parity progress](R7RS-ROADMAP.md#milestone-7-implementation)

## Scheme-to-C parity runs

A later Linux working tree based on the same revision, with source and test SHA-256 `25c88bb596f0281e8ccdc095ae8b6e042538aee0e539695ae1f74434122d223f`, passed all 28 Debug and Release gates and all 21 sanitized evaluator gates. Generated C passed the full 173-program corpus with Clang and GCC. The Clang CTest run also passed 557 prefixed import probes, 1,240 pinned Chibi assertions, the optional-argument fixture, 2,016 arithmetic and 96 graph checks, and the compiled library fixture. A separate Linux run instrumented the Scheme compiler, runtime and all 173 Clang-generated portable executables with AddressSanitizer and UndefinedBehaviorSanitizer. All passed.

On the December 3 checkpoint with source and test SHA-256 `f67727d4a565b92d697b59ac9e0a33ccbb3b7920514eebc06d8373c2d2edfcd3`, an independent sanitizer run also passed all 1,240 compiled Chibi assertions. Sections 4.2 and 6.13 had exposed a collector bug when a compiled binding was awaiting initialization. The focused regression allocates repeatedly while both a top-level definition and a recursive local are being initialized. [Compiled semantics fixture](../tests/conformance/compiled-semantics.scm)

Debug and Release each passed 30 of 30 CTest gates on that checkpoint. Clang and GCC each passed all 173 portable compiler programs in both builds. The Debug and Release matrices are identical. Each records 1,349 passing evaluator rows and 1,342 passing compiler rows. Two compiler rows have partial evidence and five are unmeasured. Seven editorial or withdrawn rows apply to neither engine. [Checkpoint coverage matrix](qualification/linux-matrix.tsv)

All 21 sanitized evaluator gates passed on the first run. One of the 173 sanitized compiler programs, `tail-mutual`, exceeded the 20-second per-process limit while all three configurations were running. The complete compiler gate passed on retry with the same binaries and timeout. The original sanitizer JUnit report and the retry report are preserved separately in the local build directory.

## Reproduce the checks

Run from the repository root with Clang and Clang++, their sanitizer runtimes, GCC, CMake 3.21 or later, Ninja, and Python 3 installed.

```sh
./tools/qualify-linux.sh Debug
./tools/qualify-linux.sh Release
./tools/qualify-linux.sh Sanitized
```

Each command writes `results.xml`, `binding-results.tsv` and `coverage.tsv` in its build directory under `build/linux-<configuration>`. The coverage validator checks that each required evaluator gate ran and passed. The Linux workflow saves these files on pushes, pull requests, manual dispatches and scheduled runs. The `compiler_baseline` column records the portable baseline. The `compiler` column records actual CTest results. Partially covered rows list both outcomes, and `compiler_gates` identifies explicitly assigned compiler fixtures. [Qualification script](../tools/qualify-linux.sh) · [Linux workflow](../.github/workflows/linux-evaluator.yml) · [Compiler baseline](../tests/conformance/compiler-baseline.tsv)

Run the full compiler corpus separately with either C compiler. An unexpected program result or a compilation failure produces an unsuccessful exit.

```sh
python3 tests/conformance/run.py --compiler build/linux-Debug/pscm --cc clang
python3 tests/conformance/run.py --compiler build/linux-Debug/pscm --cc gcc
```
