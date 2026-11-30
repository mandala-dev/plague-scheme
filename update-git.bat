@echo off
setlocal
pushd "%~dp0" || exit /b 1

git init --initial-branch=main || goto :failed
git remote add origin https://github.com/mandala-dev/plague-scheme.git || goto :failed
git add -A -- . || goto :failed
git commit -m "Initial commit of the Scheme compiler, runtime, and tests" || goto :failed
git push -u origin main || goto :failed

popd
exit /b 0

:failed
set "git_status=%errorlevel%"
popd
exit /b %git_status%
