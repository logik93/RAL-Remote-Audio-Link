@echo off
pushd "%~dp0" || exit /b 1
".\ral-server.exe" --local
if errorlevel 1 pause
popd
