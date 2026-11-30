@echo off
setlocal
pushd "%~dp0" || exit /b 1

git add -A -- . || goto :failed
git commit -m "Rename Plague Scheme and add SRFI 125 hash tables" -m "Support plain built-in imports, share compiler allocation helpers, and fix GCD and LCM edge cases. Update the embedding guide and add regression coverage." || goto :failed
git push origin main || goto :failed

popd
exit /b 0

:failed
set "git_status=%errorlevel%"
popd
exit /b %git_status%
