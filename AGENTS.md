## Project priorities

- Read [the roadmap](docs/R7RS-ROADMAP.md) before choosing a milestone. Prioritize a persistent embeddable evaluator on Windows. Compiler parity and Linux qualification are later milestones. Keep application-specific event names, dispatch loops, and UI adapters in consuming projects.
- Reuse the shared reader, syntax expander, and numeric runtime when a change applies to both engines. Run the compiler regressions when changing shared behavior.

## Embedding contracts

- Exercise host-facing fixes through the [public C API](src/embed/eval.h). For error recovery, keep the same VM alive and call a previously retained procedure after the failure. For live editing, distinguish incomplete input from invalid source and test replacement of a registered callback. [Host fixture](tests/embed/test_eval.c)
- Treat Scheme heap values held by C as borrowed. Retain a replacement callback before releasing the old handle so allocation failure leaves the existing registration usable. Manual collection is the embedding default. Opt-in collection runs between outer evaluator steps and pauses during native callbacks and their nested Scheme calls. [Embedding guide](docs/EMBEDDING.md)
- For memory regressions, sample the managed heap during a long evaluation and check both heap bytes and live source forms after releasing handles and collecting. For main-loop latency claims, measure callback and collection times on a representative workload. [Active collection fixture](tests/embed/test_active_collection.c)

## Conformance and verification

- Use the corrected R7RS-small report and errata for expected behavior. Keep the pinned Chibi fixture intact and add focused regressions under `tests/conformance` or `tests/embed`. Record numeric and character repertoire choices in the [data and numeric profile](docs/DATA-NUMERIC-PROFILE.md). Track evidence for the evaluator and compiler separately.
- Run the affected CTest gates while iterating. For a Windows qualification report, run `./tools/qualify-windows.ps1 -Configuration Debug` and repeat with `Release` and `Sanitized`. Update the [qualification report](docs/R7RS-WINDOWS.md) and its coverage matrix from those results.

## Resume from the December 4 Linux qualification

- Use the [Linux report](docs/R7RS-LINUX.md) and [coverage matrix](docs/qualification/linux-matrix.tsv) for compiler evidence. Four previously open obligations now have gates for read-error recovery, numeric and serialized-datum bounds, conflicting imports, and exact exports across all 16 standard libraries.
- The recurring compiler_collection gate checks live values after allocating more than the managed heap limit. On Linux it also checks heap decreases, peak and final heap bytes, and source-form cleanup. Programs generated with --repl share the evaluator loop and expose compiled top-level value bindings. Per-VM service overrides belong to embedding hosts. Qualify standalone process, file and clock behavior separately. The Debug and Release scripts require all applicable compiler rows and require the GCC regression gate on Linux.

- Run the three Linux configurations sequentially with `./tools/qualify-linux.sh` and the arguments `Debug`, `Release` and `Sanitized` when qualifying the next source revision. Windows Debug and Release qualification passed on 3da6320. The Sanitized Windows configuration covers evaluator gates. Use the Windows commands above and record results against the revision tested.

## Git preparation

When the user says `git prepare` or makes an equivalent request, create a Windows batch file named `update-git.bat` in the repository root for the user to run. Before preparing the script, review the full repository status, including staged changes, unstaged changes, and all non-ignored untracked files. Unless the user specifies a narrower scope, include every addition, modification, and deletion, including changes made by the user. Stage them from the repository root with `git add -A -- .`, commit them with a message describing the full change set, and push to `origin/main`. Follow any branch, remote, commit message, or scope the user specifies. The script should stop if a Git command fails. Execute it only if the user asks.
