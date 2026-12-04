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

## Resume from the December 3 Linux checkpoint

- Milestone 7 reached 173/173 portable compiler programs with Clang and GCC. Linux Debug and Release each passed 30/30 gates. All 21 sanitized evaluator gates passed. The full sanitized compiler gate passed on retry after `tail-mutual` exceeded 20 seconds during concurrent qualification. All 1,240 compiled Chibi assertions also passed under ASan/UBSan. Use the source fingerprint and per-row results in the [Linux report](docs/R7RS-LINUX.md) and [checkpoint matrix](docs/qualification/linux-matrix.tsv).
- Resume with the seven rows whose `compiler` column contains `unmeasured`. Four concern read-error recovery, numeric and source bounds, conflicting imports, and exact standard-library exports. Three concern collection, persistent REPL recovery, and per-VM process, file and clock services. For those three, establish which behavior a generated executable exposes before assigning compiler credit.
- On the original Linux checkout, `build/linux-work/next-src/` holds an ignored scratch copy with follow-up work on shared formal and binding validation, improper forms, import recovery, source bounds, and a compiler export enumerator. Compare individual files against the checkpoint before porting them. Only focused checks ran on that copy. A fresh clone can reconstruct the work from the four obligations above. For the exact export check, enumerate the compiler scope after an ordinary import and compare every name with `tests/conformance/exports.tsv` across all 16 libraries.
- Run the three Linux configurations sequentially with `./tools/qualify-linux.sh` and the arguments `Debug`, `Release` and `Sanitized` when qualifying the next source revision. Native Windows qualification of the compiler changes remains open. Use the Windows commands above and record results against the revision tested.

## Git preparation

When the user says `git prepare` or makes an equivalent request, create a Windows batch file named `update-git.bat` in the repository root for the user to run. Before preparing the script, review the full repository status, including staged changes, unstaged changes, and all non-ignored untracked files. Unless the user specifies a narrower scope, include every addition, modification, and deletion, including changes made by the user. Stage them from the repository root with `git add -A -- .`, commit them with a message describing the full change set, and push to `origin/main`. Follow any branch, remote, commit message, or scope the user specifies. The script should stop if a Git command fails. Execute it only if the user asks.
