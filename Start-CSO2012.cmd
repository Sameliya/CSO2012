@echo off
setlocal
title CSO 2012
rem Do not load PowerShell 7 cmdlets into Windows PowerShell 5.1.
set "PSModulePath=%SystemRoot%\System32\WindowsPowerShell\v1.0\Modules"
set "WinPS=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if /i "%~1"=="-join" goto joinBattle
if /i "%~1"=="-duo" (
    if /i "%~2"=="-check" (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -Duo -Check
    ) else (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -Duo
    )
    if errorlevel 1 exit /b 1
    exit /b 0
)
if /i "%~1"=="-check-pair" (
    "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -PairCheck
    if errorlevel 1 exit /b 1
    exit /b 0
)
if /i "%~1"=="-check-account" (
    "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -AccountCheck
    if errorlevel 1 exit /b 1
    exit /b 0
)
if /i "%~1"=="-host" (
    if /i "%~2"=="-check" (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -OwnerRoom -Check
    ) else (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -OwnerRoom
    )
    if errorlevel 1 exit /b 1
    exit /b 0
)
if /i "%~1"=="-play" (
    if /i "%~2"=="-check" (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -SoloLobby -Check
    ) else (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -SoloLobby
    )
    if errorlevel 1 exit /b 1
    exit /b 0
)
if /i "%~1"=="-view" (
    if /i "%~2"=="-check" (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -OriginalView -Check
    ) else (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -OriginalView
    )
    if errorlevel 1 exit /b 1
    exit /b 0
)
if /i "%~1"=="-lobby" (
    if /i "%~2"=="-check" (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -OriginalLobby -Check
    ) else (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -OriginalLobby
    )
    if errorlevel 1 exit /b 1
    exit /b 0
)
if /i "%~1"=="-connect" (
    if /i "%~2"=="-check" (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -Connect -Check
    ) else (
        "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -Connect
    )
    if errorlevel 1 exit /b 1
    exit /b 0
)
if /i "%~1"=="-check" (
    "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -Check
) else (
    "%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1"
)
if errorlevel 1 (
    echo.
    echo Start failed. See the message above.
    if /i not "%~1"=="-check" pause
    exit /b 1
)
exit /b 0
exit /b 0

:joinBattle
if not "%~2"=="" goto joinUsage
"%WinPS%" -NoProfile -File "%~dp0scripts\open-reunion.ps1" -JoinBattle
exit /b %errorlevel%

:joinUsage
echo Run Start-CSO2012.cmd -join and paste the invitation when asked.
exit /b 2
