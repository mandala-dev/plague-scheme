@echo off
setlocal
pushd "%~dp0" || exit /b 1

git add -A -- . || goto :failed
git commit -m "Expand R7RS-small compiler parity and qualify both engines on Linux" -m "Connect generated procedures, continuations, library imports, macros, records and promises to the shared runtime. Verify compiled behavior with the portable corpus, Chibi, binding probes and focused regressions." -m "Add Linux CI and qualification tooling, publish the measured coverage matrix, and document the remaining compiler and Windows checks." || goto :failed
git push origin main || goto :failed

popd
exit /b 0

:failed
set "git_status=%errorlevel%"
popd
exit /b %git_status%
