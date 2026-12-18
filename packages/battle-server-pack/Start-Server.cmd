@echo off
setlocal
set "PSModulePath=%SystemRoot%\System32\WindowsPowerShell\v1.0\Modules"
set "WinPS=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
set "Entry=%~dp0packages\battle-server-pack\Run-Server.ps1"
if not "%~2"=="" goto usage
if /i "%~1"=="-battle-account" goto start
if /i "%~1"=="-stop" goto stop
:usage
echo Usage: Start-Server.cmd [-battle-account ^| -stop]
exit /b 2
:start
"%WinPS%" -NoProfile -File "%Entry%"
exit /b %errorlevel%
:stop
"%WinPS%" -NoProfile -File "%Entry%" -Stop
exit /b %errorlevel%
