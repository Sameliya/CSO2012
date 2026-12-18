@echo off
setlocal
title CSO 2012 Local Server
set "PSModulePath=%SystemRoot%\System32\WindowsPowerShell\v1.0\Modules"
set "WinPS=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
set "CSO_CHECK_NATIVE="
if /i "%~1"=="-battle" goto startBattle
if /i "%~1"=="-battle-account" goto startBattleAccount
if /i "%~1"=="-native-check" (
    set "CSO_CHECK_NATIVE=1"
    "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -ServerOnly -Check
    if errorlevel 1 exit /b 1
    exit /b 0
)
if not "%~1"=="" if /i not "%~1"=="-check" (
    echo Usage: Start-Server.cmd [-check ^| -native-check ^| -battle ^| -battle-account]
    exit /b 2
)
if /i "%~1"=="-check" (
    "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -ServerOnly -Check
) else (
    "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -ServerOnly
)
if errorlevel 1 (
    echo Server startup or check failed. See the message above.
    if /i not "%~1"=="-check" pause
    exit /b 1
)
exit /b 0

:startBattle
set "BattleMode=-Battle"
goto battleArguments

:startBattleAccount
set "BattleMode=-BattleAccount"

:battleArguments
if not "%~3"=="" goto battleUsage
if /i "%~2"=="-check" goto battleCheck
if not "%~2"=="" goto battleUsage
"%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" %BattleMode%
exit /b %errorlevel%

:battleCheck
"%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" %BattleMode% -Check
exit /b %errorlevel%

:battleUsage
echo Usage: Start-Server.cmd %~1 [-check]
exit /b 2
