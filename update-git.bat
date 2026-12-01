@echo off
setlocal
pushd "%~dp0" || exit /b 1

git add -A -- . || goto :failed
git commit -m "Add a persistent Scheme evaluator and reorganize the repository" -m "Expose native bindings, retained callbacks, execution limits and per-VM collection. Add a script runner, an incremental REPL, a counter example and embedding lifecycle tests." -m "Document the embedding API and R7RS-small roadmap. Add the conformance corpus and baseline, move Scheme fixtures under tests/scheme, update CMake and Ninja builds, and remove generated artifacts from version control." || goto :failed
git push origin main || goto :failed

popd
exit /b 0

:failed
set "git_status=%errorlevel%"
popd
exit /b %git_status%
