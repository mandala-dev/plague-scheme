# Windows embedded evaluator qualification

On December 1, 2026 the embedded evaluator passed all 21 evaluator gates on x86-64 Windows in Debug, Release and an instrumented RelWithDebInfo build. The Debug and Release runs also passed the Scheme-to-C regression gate. A full measurement of the compiler gave 79 passes and 94 failures on the 173-program corpus. Compiler parity and Linux qualification remain separate milestones. [Evaluator baseline](../tests/conformance/evaluator-baseline.tsv) · [Compiler results and diagnostics](../tests/conformance/compiler-baseline.tsv)

| What ran | Windows result |
| --- | --- |
| Standalone Scheme programs with explicit imports | 173/173 |
| Individually prefixed Appendix A bindings | 557/557 across 16 libraries, covering 339 distinct names |
| Unmodified pinned Chibi R7RS-small fixture | 1,240/1,240 assertions in 18 groups |
| Generated arithmetic compared with Python integers, fractions and binary64 | 2,016/2,016 checks |
| Shared cyclic vectors written, read and inspected for identity | 96/96 graphs |
| Public API, collection, runner and REPL | Passed, including a million mutual tail calls, continuation re-entry after collection, host error recovery and a silent top-level expression |

The Debug host sampled a peak managed heap of 1,152,636 bytes while one evaluation discarded 50,000 strings of 4 KiB each with a 1 MiB collection interval. The callback fixture replaced a retained procedure through 512 edits and checked heap and source-form counts after release. A separate host injected allocation failures into the shared parser and called a retained procedure after each failure. All three fixtures passed in each configuration. [Collection test](../tests/embed/test_active_collection.c), [callback test](../tests/embed/test_eval.c) and [reader allocation test](../tests/embed/test_reader_oom.c).

The new probes found evaluator defects in renamed `syntax-rules` wildcards and ellipses, bytevector and numeric datum patterns, identifiers beginning with `@`, escaped NULs in names, and contextual Unicode lowercasing. Regression cases cover each through the reader or evaluator. The file runner also checks that a library name containing U+0000 cannot accidentally resolve to an existing file with the same prefix. [Portable programs](../tests/conformance/cases.txt) · [Reader fixture](../tests/embed/test_reader.c) · [Runner fixture](../tests/embed/runner.cmake)

Running the original upstream assertions exposed failures in sections 4.2, 6.2 and 6.13. The evaluator now calculates the large integer square roots and remainders, compares exact integers with binary64 values around `2^1000`, and preserves the exact denominators of small binary fractions. Numeric output satisfies both the specified round trips and the accepted decimal spellings. The test driver verifies the fixture checksum before running it. [Chibi fixture and harness](../tests/conformance/chibi/README.md) and [Numeric profile](DATA-NUMERIC-PROFILE.md)

The [Windows matrix](qualification/windows-matrix.tsv) joins 137 named grammar productions, 342 procedure signatures printed in chapter 6, 114 semantic observations, 33 numbered errata entries, the 557 bindings and the portable cases to executable evidence. A row passes when all its linked evaluator gates pass. Profile choices, allowed outcomes, host diagnostics, editorial entries and the disputed numeric example carry their own labels. The signatures inventory follows the report's printed headings. The bindings inventory also exercises the composed accessors abbreviated in the report. The optional-argument fixture checks omitted and supplied bounds, comparators, ports, radices, and numeric arguments. The compiler column records measurements for standalone programs. [Grammar](../tests/conformance/grammar.tsv) · [Signatures](../tests/conformance/signatures.tsv) · [Semantic obligations](../tests/conformance/semantics.tsv) · [Errata dispositions](../tests/conformance/errata.tsv) · [Binding predicates](../tests/conformance/binding-behavior.tsv)

## December 4 compiler qualification

The native x86-64 Windows Server 2022 workflow tested commit `3da63206d8e867ecd734deebbaaebb583bd39888`, with source and test SHA-256 `3936de23c0d9967c140c69d832cb54ef23ba179a48b77ee491438a72293cb8c4`. Debug and Release each passed all 29 gates. Generated C passed all 173 portable cases, 1,240 Chibi assertions and 557 prefixed binding probes. The compiler scope matched the exact exports of all 16 standard libraries. Sanitized passed all 21 evaluator gates. Its test selection covers the evaluator only. [Windows run and artifacts](https://github.com/mandala-dev/plague-scheme/actions/runs/47299921750)

The Debug and Release matrices are identical. Each records 1,349 passing evaluator rows and 1,346 passing compiler rows. Two compiler rows remain unmeasured (collection and persistent REPL recovery), and per-VM host services have partial compiler evidence. Seven editorial or withdrawn rows apply to neither engine. [December 4 qualification matrix](https://github.com/mandala-dev/plague-scheme/blob/2b6a844/docs/qualification/windows-matrix.tsv)

The preceding run on `2036c81` passed the evaluator gates and the portable compiler corpus. Seven compiler fixtures failed at link time in each of Debug and Release. Generated C linked against the CMake embedding archive now selects the matching dynamic Microsoft C runtime and excludes the static runtime implicitly requested by Clang’s linker driver. [Original Windows run](https://github.com/mandala-dev/plague-scheme/actions/runs/47296063557)

## Recurring compiled collection check

At `591dee9`, Debug and Release each passed 30/30 gates. The generated collection fixture retained a live pair and verified its contents after discarding over 195 MiB of strings in a VM with a 64 MiB managed heap limit. Sanitized passed its 21 evaluator gates. The Debug and Release matrices each record 1,347 passing compiler rows. Persistent REPL recovery is unmeasured for the compiler, and per-VM host services have partial evidence. [CI results](https://github.com/mandala-dev/plague-scheme/actions/runs/47310383972) · [Windows coverage matrix](qualification/windows-matrix.tsv)

## December 9 release candidate

On `aa99b7db52a9e9de7bb2ffdbadd83fdeabd68170` (source and tests SHA-256 `2d8fa65018275cf0d54c2a15f727c527d4fe3882155e35a30699abdafc24d496`), Debug and Release each passed 30/30 gates and produced the same coverage matrix as Linux. All 1,350 applicable evaluator rows and 1,348 applicable compiler rows passed. Sanitized passed all 21 evaluator gates. The release check preserves the REPL and per-VM override obligations for the evaluator and independently requires default process, file and clock behavior for standalone executables. [Windows CI and artifacts](https://github.com/mandala-dev/plague-scheme/actions/runs/48264566635) · [Coverage matrix](qualification/windows-matrix.tsv) · [Scope and rationale](R7RS-ROADMAP.md#milestone-8-release-qualification)

## Version 0.1.0

Release qualification tested source commit `7913f7009c78c217a88ecece15ee40dec6f2a8ef`, source and test SHA-256 `6929840d64e1ae652aa03acb2ebc5924c64593268f5c7f2e6e5e40f49980dc64`. Debug and Release each passed 31/31 gates, including the compiled REPL transcript. Sanitized passed its 21 evaluator gates. The full matrix records 1,350 passing evaluator rows and 1,349 passing compiler rows. Programs built with `pscm --repl` now cover the persistent REPL row through the generated executable. Per-VM service overrides remain specific to embedding hosts. [Windows CI results](https://github.com/mandala-dev/plague-scheme/actions/runs/48266711735) · [Release matrix](qualification/windows-matrix.tsv)

## Reproduce the results

Run the following from the repository root with 64-bit LLVM, CMake, Ninja, Python, the Visual Studio C++ tools and the Windows SDK installed.

```powershell
./tools/qualify-windows.ps1 -Configuration Debug
./tools/qualify-windows.ps1 -Configuration Release
./tools/qualify-windows.ps1 -Configuration Sanitized
```

Each command writes `results.xml`, `binding-results.tsv` and `coverage.tsv` in its build directory under `build/windows-<configuration>`. The report validator checks every evidence link and rejects missing, skipped or failing evaluator gates. The Windows workflow runs the same commands on pushes, pull requests, manual dispatches and a nightly schedule. [Qualification script](../tools/qualify-windows.ps1) · [Windows workflow](../.github/workflows/windows-evaluator.yml)

The local builds used Clang 17.0.1 targeting `x86_64-pc-windows-msvc` and CMake 3.27.8 with Ninja. The instrumented build used clang-cl with AddressSanitizer and UndefinedBehaviorSanitizer, recovery disabled, the dynamic CRT and a 512 KiB executable stack. This configuration caught an incompatible variadic function-pointer call on a native closure. Both the public call path and the trampoline now use the fixed C prototype for the supplied argument count. All three builds exercised the evaluator's per-VM tracing collector.

Seeds 7000 through 7095 determine the generated programs. To replay one seed, run `python tests/conformance/run_generated.py build/windows-Debug/pscm-eval.exe --seed 7013 --count 1`. Each program checks smaller arithmetic subexpressions first. A failure reports the seed, expression, expected observation and actual value. [Generator](../tests/conformance/run_generated.py)

The tested working tree was based on `48d3c600f1f233bc809415db7cb460a7d22203ea`. Its source and test SHA-256 is `659b405bf61d8ce8c3fa312e4b13249a98148a3ac43cd8d8f82519d89e1151bc`. The validator prints this digest over sorted paths and newline-normalized contents, including uncommitted code, fixtures, and build and qualification scripts. [Coverage validator](../tests/conformance/coverage.py)

## Independent implementation comparison

The Windows static build of Chibi revision `84def8060785de272ad7dbd31b03c7aad959869b` passed 161 of the 173 standalone programs. The build omitted an unused POSIX header in the disassembler on Windows. The comparison used Chibi's own Scheme libraries with the same per-program imports and temporary directories. This run is separate from the 1,240 upstream assertions executed by Plague Scheme. [Pinned Chibi source](https://github.com/ashinn/chibi-scheme/tree/84def8060785de272ad7dbd31b03c7aad959869b) · [Upstream fixture and harness](../tests/conformance/chibi/README.md)

| Cases | Observed difference and disposition |
| --- | --- |
| `complex-external`, `imaginary-specials`, `macro-numeric-datum` | Chibi rejected a nondecimal complex literal while reading the program. The numeric grammar parameterizes rectangular form by radix. Plague Scheme supports the tested components, including exact complex values (§§6.2.5, 7.1.1). |
| `unicode-fold`, `cherokee-fold`, `lowercase-final-sigma` | Chibi returned false for these Unicode predicates. The evaluator's declared Unicode 16 repertoire covers full string folding, simple Cherokee folding, and contextual Greek sigma (§§6.6–6.7 and erratum 25). |
| `aggregate-map` | Chibi indexed past the shorter vector. Section 6.10 ends the mapping at the shortest input. |
| `environment-immutable` | Chibi did not satisfy the predicate requiring catchable conditions for both prohibited modifications. Section 6.12 calls modification an error. Plague Scheme diagnoses it and preserves the imported binding. |
| `port-kind-errors` | Chibi did not signal both mismatched port operations. Section 6.13.1 allows implementations to choose whether textual and binary port types overlap. The evaluator's memory ports distinguish the two. |
| `display-compound` | Chibi produced a different compound rendering. Section 6.13.3 specifies how component characters and strings are displayed and leaves the representation of other objects unspecified. This case records the evaluator's chosen list formatting. |
| `internal-definition-location` | The programs disagreed on a closure over an enclosing `letrec` variable when the body also defines that name. Sections 4.2.2 and 5.3.2 give the body definition its own location. The closure returns 10 and the body reference yields 20. |
| `dynamic-body-definitions` | Chibi diagnosed bad lambda syntax during expansion. Sections 4.2.6–4.2.7 permit bodies in `parameterize` and `guard`. The evaluator accepts the internal definitions and uses the guard clause's surrounding lexical scope. |

The comparison also exposed two test setup dependencies. The multiple-value port case now observes the text before automatic close and checks the port's closed state afterward. The restricted-load case delegates file cleanup to its temporary directory so the predicate measures the environment. The corrected report and numbered errata supply the expectations for these reviews. [Standard procedures](https://standards.scheme.org/corrected-r7rs/r7rs-Z-H-8.html) · [Formal syntax](https://standards.scheme.org/corrected-r7rs/r7rs-Z-H-9.html) · [Pinned errata](https://github.com/johnwcowan/r7rs-work/blob/e2e5f6882a4cf3ecea44089789c09714074c5488/R7RSSmallErrata.md)
