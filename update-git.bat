@echo off
setlocal
pushd "%~dp0" || exit /b 1

git add -A -- . || goto :failed
git commit -m "Speed up evaluator global lookup and case dispatch" -m "Index persistent bindings, exercise native case through the embedding API, and link the playable examples." || goto :failed
git push origin main || goto :failed

popd
exit /b 0

:failed
set "git_status=%errorlevel%"
popd
exit /b %git_status%
