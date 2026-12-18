#requires -Version 5.1
[CmdletBinding()]
param([switch]$Check, [switch]$ServerOnly, [switch]$Connect, [switch]$OriginalLobby, [switch]$OriginalView, [switch]$SoloLobby, [switch]$OwnerRoom, [switch]$AccountCheck, [switch]$PairCheck, [switch]$Duo, [switch]$Battle, [switch]$BattleAccount, [switch]$JoinBattle)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
Push-Location -LiteralPath $root
try {
    if ($SoloLobby -or $OwnerRoom -or $AccountCheck -or $PairCheck) { $OriginalLobby = $true }
    if ($Connect -and $ServerOnly) { throw 'Choose the client or the server.' }
    $dependencies = @(
        'scripts\windows-tools\node_modules\@oven\bun-windows-x64\bin\bun.exe',
        'scripts\windows-tools\node_modules\@embedded-postgres\windows-x64\native\bin\pg_ctl.exe',
        'packages\master-server\node_modules\elysia\package.json',
        'packages\master-server\node_modules\iconv-lite\package.json'
    )
    $needsSetup = $dependencies | Where-Object { !(Test-Path -LiteralPath $_) }
    if (($Battle -or $BattleAccount -or $JoinBattle) -and ($Duo -or $OriginalLobby -or $OriginalView -or
        $ServerOnly -or $Connect -or ($Battle -and $BattleAccount) -or
        ($JoinBattle -and ($Battle -or $BattleAccount -or $Check)))) { throw 'Choose one battle endpoint.' }
    if ($Duo -and ($OriginalLobby -or $OriginalView -or $ServerOnly -or $Connect)) {
        throw 'Choose Duo separately from other launch modes.'
    }
    if ($ServerOnly -and $Check) {
        if ($env:CSO_CHECK_NATIVE -eq '1') {
            & (Join-Path $PSScriptRoot 'host-build.ps1')
        }
        & (Join-Path $PSScriptRoot 'check-windows.ps1') -Setup:([bool]$needsSetup)
        return
    }
    if ($Battle -or $BattleAccount -or $JoinBattle -or $Duo -or $OriginalLobby -or $OriginalView -or (!$ServerOnly -and !$Connect -and !$Check)) {
        $builder = Join-Path $PSScriptRoot 'host-build.ps1'
        $checker = Get-Item -LiteralPath '.local\host\build\host-check.exe' -ErrorAction SilentlyContinue
        $hostSources = @(Get-ChildItem -LiteralPath 'packages\dedicated-host' -File) + @(Get-Item -LiteralPath $builder)
        if (!$checker -or !(Test-Path -LiteralPath '.local\host\runtime\cso2012-ds.exe') -or
            ($hostSources | Where-Object { $_.LastWriteTimeUtc -gt $checker.LastWriteTimeUtc })) {
            & $builder
        } else {
            & python.exe -B 'packages\dedicated-host\stage.py'
            if ($LASTEXITCODE -ne 0) { throw 'Failed to verify 2012 files' }
        }
    }
    if ($JoinBattle) {
        if (!(Test-Path -LiteralPath $dependencies[0])) {
            Push-Location -LiteralPath (Join-Path $PSScriptRoot 'windows-tools')
            try {
                & npm.cmd ci --ignore-scripts --no-audit --no-fund --prefer-offline
                if ($LASTEXITCODE) { throw 'Could not prepare the desktop tools.' }
            } finally { Pop-Location }
        }
        & (Join-Path $root $dependencies[0]) 'packages/tools/battle-client.ts'
        if ($LASTEXITCODE) { throw 'Battle connection ended unexpectedly.' }
        return
    }
    if ($BattleAccount) {
        if ($Check) {
            & (Join-Path $PSScriptRoot 'check-windows.ps1') -BattleAccount -CheckLobby -Setup:([bool]$needsSetup)
        } else {
            if ($needsSetup) { & (Join-Path $PSScriptRoot 'check-windows.ps1') -Setup }
            & (Join-Path $PSScriptRoot 'start-local.ps1') -BattleAccount
        }
        return
    }
    if ($Battle) {
        & (Join-Path $PSScriptRoot 'check-windows.ps1') -Battle -CheckLobby:$Check -Setup:([bool]$needsSetup)
        return
    }
    if ($Duo) {
        & (Join-Path $PSScriptRoot 'check-windows.ps1') -Duo -CheckLobby:$Check -Setup:([bool]$needsSetup)
        return
    }
    if ($OriginalView) {
        $mode = if ($Check) { 'game-view-check' } else { 'game-view-live' }
        $report = @(& (Join-Path $root '.local\host\build\host-check.exe') $mode)
        $code = $LASTEXITCODE
        $report -cmatch '^(View:|Host error:|UI: unsupported|World: unsupported|Sandbox:)' | Write-Output
        if ($code -ne 0 -or $report -cnotcontains 'View: stopped' -or
            $report -cnotcontains 'UI: original in-game view shut down' -or
            $report -cnotcontains 'Host: clean exit' -or $report -cnotcontains 'Sandbox: exit=0x00000000, timeout=no') {
            throw "Original view closed unexpectedly ($code)."
        }
        if ($Check -and ($report -cnotcontains 'View: ammo stages=3 weapon=16 clip=12 reserve=23' -or
            $report -cnotcontains 'View: damage, infection, score and restart verified' -or
            !($report -cmatch '^View: frames=200 .* maxBots=9 unsupported=0 .* turn=1 shots=1 buttons='))) {
            throw 'Movement, firing, reload or late exit was not confirmed.'
        }
        return
    }
    if ($needsSetup -and !$OriginalLobby) {
        & (Join-Path $PSScriptRoot 'check-windows.ps1') -Setup
    }
    if ($ServerOnly) {
        & (Join-Path $PSScriptRoot 'start-local.ps1') -Console
        return
    }
    $client = '.local\client\Counter-Strike Online'
    if (!$OriginalLobby -and !(Test-Path -LiteralPath $client)) {
        & (Join-Path $PSScriptRoot 'client-prepare.ps1')
    }
    $launcher = Get-Item -LiteralPath '.local\launcher\Reunion.exe' -ErrorAction SilentlyContinue
    $gameSignIn = Get-Item -LiteralPath '.local\launcher\ReunionGame.exe' -ErrorAction SilentlyContinue
    $inputs = @(Get-ChildItem -LiteralPath '.\packages\launcher', '.\packages\game-window' -File) +
              @(Get-Item -LiteralPath 'manifests\client-2012.json','scripts\launcher-build.ps1')
    if (!$ServerOnly -and (!$launcher -or !$gameSignIn -or ($inputs | Where-Object { $_.LastWriteTimeUtc -gt $launcher.LastWriteTimeUtc }))) {
        & (Join-Path $PSScriptRoot 'launcher-build.ps1')
    }
    if ($OriginalLobby) {
        & (Join-Path $PSScriptRoot 'check-windows.ps1') -OriginalLobby -SoloLobby:$SoloLobby -OwnerRoom:$OwnerRoom -AccountCheck:$AccountCheck -PairCheck:$PairCheck -CheckLobby:$Check -Setup:([bool]$needsSetup)
    } elseif ($Connect) {
        $parameters = @('.\packages\master-server\src\main.ts', '--connect')
        if ($Check) { $parameters += '--check' }
        & (Join-Path $root $dependencies[0]) @parameters
        if ($LASTEXITCODE -ne 0) { throw 'Could not attach the local launcher.' }
    } elseif ($Check) {
        & (Join-Path $PSScriptRoot 'start-local.ps1') -CheckWindow
    } else {
        & (Join-Path $PSScriptRoot 'start-local.ps1') -Launcher
    }
} finally {
    Pop-Location
}
