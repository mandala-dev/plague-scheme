@echo off
setlocal
pushd "%~dp0" || exit /b 1

git add -A -- . || goto :failed
git commit -m "Verify compiler import scopes and Linux error recovery" -m "Compare all standard library exports, exercise generated program diagnostics and import recovery, and record Linux qualification and remaining host coverage." || goto :failed
git push origin main || goto :failed

popd
exit /b 0

:failed
set "git_status=%errorlevel%"
popd
exit /b %git_status%
