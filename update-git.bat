@echo off
setlocal
pushd "%~dp0" || exit /b 1

git add -A -- . || goto :failed
git commit -m "Expand R7RS-small evaluator support and qualify embedding on Windows" -m "Implement evaluator control flow, libraries, records, and hygienic macros. Share reader and syntax handling with the compiler, extend exact arithmetic and Unicode support, and update the CLI and builds." -m "Harden the host API with recoverable reader allocation failures and optional collection during evaluation. Exercise retained callbacks across live edits, interrupts, and errors." -m "Add the pinned Chibi suite, generated and portable conformance checks, binding probes, and host tests. Record compiler and evaluator baselines, document the numeric profile and embedding contract, and automate Windows sanitizer qualification." || goto :failed
git push origin main || goto :failed

popd
exit /b 0

:failed
set "git_status=%errorlevel%"
popd
exit /b %git_status%
