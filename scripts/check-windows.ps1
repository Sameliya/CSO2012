#requires -Version 5.1
[CmdletBinding()]
param([switch]$Setup, [switch]$Launcher, [switch]$OriginalLobby, [switch]$CheckLobby, [switch]$SoloLobby, [switch]$OwnerRoom, [switch]$AccountCheck, [switch]$AccountEquipmentCheck, [switch]$PairCheck, [switch]$Duo, [switch]$Battle, [switch]$BattleAccount, [switch]$BattleLedger, [switch]$BattleStore, [string]$BattlePlayerOne, [string]$BattlePlayerTwo)

$ErrorActionPreference = 'Stop'
$accountChecks = @($BattleAccount, $BattleLedger, $BattleStore).Where({ $_.IsPresent }).Count
if (($Duo -or $Battle) -and (($Duo -and $Battle) -or $Launcher -or $PairCheck -or $AccountCheck -or $SoloLobby -or $OwnerRoom)) {
    throw 'Choose the temporary battle separately from other tests.'
}
if ($accountChecks -and ($accountChecks -gt 1 -or $Battle -or $Duo -or
    $Launcher -or $OriginalLobby -or $PairCheck -or $AccountCheck -or $AccountEquipmentCheck -or $SoloLobby -or $OwnerRoom)) {
    throw 'Choose an account battle check separately from other tests.'
}
if (($BattlePlayerOne -or $BattlePlayerTwo -or $BattleStore) -and
    (!($BattleStore -or ($BattleAccount -and $CheckLobby)) -or !$BattlePlayerOne -or !$BattlePlayerTwo)) {
    throw 'Specify two prepared player directories with -BattleStore or -BattleAccount -CheckLobby.'
}
$players = if ($BattlePlayerOne) {
    $first = Get-Item -LiteralPath $BattlePlayerOne
    $second = Get-Item -LiteralPath $BattlePlayerTwo
    if (!$first.PSIsContainer -or !$second.PSIsContainer -or $first.LinkType -or $second.LinkType -or
        $first.FullName -eq $second.FullName) { throw 'Use two distinct local player directories.' }
    if ($BattleStore) {
        foreach ($player in $first, $second) {
            $program = Get-Item -LiteralPath (Join-Path $player.FullName 'Join-CSO2012.exe')
            if ($program.PSIsContainer -or $program.LinkType) { throw 'Expected the prepared portable player program.' }
        }
    }
    @($first.FullName, $second.FullName)
}
if ($AccountEquipmentCheck -and ($Battle -or $Duo -or $PairCheck -or $AccountCheck -or $SoloLobby -or $OwnerRoom)) {
    throw 'Choose the temporary account equipment check separately from other tests.'
}
if ($Battle -or $accountChecks -or $Duo -or $PairCheck -or $AccountCheck -or $AccountEquipmentCheck) { $OriginalLobby = $true }
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot 'database-bun.ps1')
$tools = Join-Path $PSScriptRoot 'windows-tools'
$bun = Join-Path $tools 'node_modules\@oven\bun-windows-x64\bin\bun.exe'
$pg = Join-Path $tools 'node_modules\@embedded-postgres\windows-x64\native\bin'
$csc = Join-Path $env:SystemRoot 'Microsoft.NET\Framework\v4.0.30319\csc.exe'
$oldPath = $env:Path
$oldPort = $env:CSO_CHECK_PORT
$oldPassword = $env:CSO_CHECK_PASSWORD
$oldGuiTest = $env:CSO_LAUNCHER_TEST

function Invoke-CheckedProgram([string]$File, [string[]]$Arguments) {
    & $File @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$File returned $LASTEXITCODE" }
}

function Test-TemporaryPostgres([string]$Directory) {
    $data = Join-Path $Directory 'data'
    $log = Join-Path $Directory 'postgres.log'
    $pgctl = Join-Path $pg 'pg_ctl.exe'
    $password = [Guid]::NewGuid().ToString('N') + [Guid]::NewGuid().ToString('N')
    Initialize-LocalPostgres -File (Join-Path $pg 'initdb.exe') -Directory $data -Role preflight -Password $password -NoSync

    $listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
    $listener.Start()
    try { $port = $listener.LocalEndpoint.Port } finally { $listener.Stop() }
    try {
        Invoke-CheckedProgram $pgctl @(
            '-D', $data, '-l', $log, '-o', "-h 127.0.0.1 -p $port", '-w', '-t', '20', 'start'
        )
        if ($accountChecks) {
            $inputData = @{port=$port; password=$password}
            if ($players) { $inputData.players = $players }
            $entry = if ($BattleLedger) { @('packages/tools/check-battle-ledger.ts') }
                elseif ($BattleStore) { @('packages/tools/postgres-check.ts', '--check-battle-store') }
                else { @('packages/tools/postgres-check.ts', '--check-battle-account') }
            Invoke-DatabaseBun -File $bun -WorkingDirectory $root -Arguments $entry -InputData $inputData
            return
        }
        $env:CSO_CHECK_PORT = "$port"
        $env:CSO_CHECK_PASSWORD = $password
        if ($OriginalLobby) {
            $mode = if ($Battle) {
                if ($CheckLobby) { '--check-battle' } else { '--battle' }
            } elseif ($Duo) {
                if ($CheckLobby) { '--check-duo' } else { '--duo' }
            } elseif ($PairCheck) { '--check-pair' } elseif ($AccountCheck) { '--check-account' } elseif ($AccountEquipmentCheck) {
                '--check-account-equipment'
            } elseif ($OwnerRoom) {
                if ($CheckLobby) { '--check-owner-room' } else { '--owner-room' }
            } elseif ($SoloLobby) {
                if ($CheckLobby) { '--check-solo-lobby' } else { '--solo-lobby' }
            } elseif ($CheckLobby) { '--check-original-lobby' } else { '--original-lobby' }
            Invoke-CheckedProgram $bun @('packages/tools/postgres-check.ts', $mode)
        } else {
            Invoke-CheckedProgram $bun @('run', 'check:db')
        }
    } catch {
        if (!$accountChecks -and (Test-Path -LiteralPath $log)) { Get-Content -LiteralPath $log -Tail 8 }
        throw
    } finally {
        $env:CSO_CHECK_PASSWORD = $oldPassword
        $env:CSO_CHECK_PORT = $oldPort
        if (Test-Path -LiteralPath (Join-Path $data 'postmaster.pid')) {
            Invoke-CheckedProgram $pgctl @('-D', $data, '-m', 'fast', '-w', '-t', '20', 'stop')
        }
    }
}

Push-Location -LiteralPath $root
try {
    if ($Setup) {
        Push-Location -LiteralPath $tools
        try {
            Invoke-CheckedProgram 'npm.cmd' @('ci', '--ignore-scripts', '--no-audit', '--no-fund', '--prefer-offline')
        } finally { Pop-Location }
    }
    if (-not (Test-Path -LiteralPath $bun)) { throw 'Run scripts/check-windows.ps1 -Setup first.' }
    $env:Path = (Split-Path -Parent $bun) + ';' + $oldPath
    if ($Setup) {
        Invoke-CheckedProgram $bun @('install', '--frozen-lockfile', '--ignore-scripts')
    }
    if (!$OriginalLobby) {
        Invoke-CheckedProgram $bun @('run', 'typecheck')
        Invoke-CheckedProgram $bun @('run', 'test')
    }
    if ($Launcher) {
        & (Join-Path $PSScriptRoot 'launcher-build.ps1') -Check
        $env:CSO_LAUNCHER_TEST = '1'
    }

    $tempRoot = (Get-Item -LiteralPath ([IO.Path]::GetTempPath())).FullName.TrimEnd('\')
    $runName = 'cso2012-check-' + [Guid]::NewGuid().ToString('N')
    $run = New-Item -ItemType Directory -Path (Join-Path $tempRoot $runName)
    try {
        if ($OriginalLobby) {
            Test-TemporaryPostgres $run.FullName
            if ($AccountCheck -or $AccountEquipmentCheck) {
                . (Join-Path $PSScriptRoot 'native-capture.ps1')
                $folder = Get-Item -LiteralPath (Join-Path $root '.local\host\client-ui') -Force
                $pages = if ($AccountCheck) {
                    @('shop','stock','shop-detail','shop-confirm','shop-result','stock-rentals',
                        'stock-box-cancel','stock-box-confirm','stock-box-result','stock-box-after')
                } else {
                    @('kit-shop','kit-shop-detail','kit-shop-confirm','kit-shop-result','kit-stock-deagle','kit-stock-usp','kit-stock-expired',
                        'kit-stock-expiry-reply')
                }
                foreach ($page in $pages) {
                    $rows = Get-Item -LiteralPath (Join-Path $folder.FullName "$page.rows") -Force
                    if ($folder.LinkType -or $rows.LinkType -or $rows.PSIsContainer -or $rows.Length -gt 4300000) {
                        throw 'Unexpected temporary account menu report'
                    }
                    Save-NativeCapture ([IO.File]::ReadAllLines($rows.FullName, [Text.Encoding]::ASCII)) $page
                    Remove-Item -LiteralPath $rows.FullName
                }
            }
            return
        }
        $probe = Join-Path $run.FullName 'WinFormsCheck.exe'
        Invoke-CheckedProgram $csc @(
            '/nologo', '/target:exe', '/platform:x86', '/reference:System.Windows.Forms.dll',
            '/reference:System.Drawing.dll', '/win32manifest:packages\launcher\launcher.manifest',
            "/out:$probe", 'packages\tools\WinFormsCheck.cs'
        )
        Invoke-CheckedProgram $probe @()
        Test-TemporaryPostgres $run.FullName
    } finally {
        $path = (Resolve-Path -LiteralPath $run.FullName).Path
        if ((Split-Path -Parent $path) -ne $tempRoot -or (Split-Path -Leaf $path) -ne $runName -or
            (Get-Item -LiteralPath $path).LinkType -or (Test-Path -LiteralPath (Join-Path $path 'data\postmaster.pid'))) {
            throw "Check directory left in place for inspection: $path"
        }
        Remove-Item -LiteralPath $path -Recurse -Force
    }
    if ($env:CSO_CHECK_NATIVE -eq '1') {
        . (Join-Path $PSScriptRoot 'native-capture.ps1')
        foreach ($page in @('server-list','channel-list','room-list','members')) {
            $folder = Get-Item -LiteralPath (Join-Path $root '.local\host\client-ui') -Force
            $rows = Get-Item -LiteralPath (Join-Path $folder.FullName "$page.rows") -Force
            if ($folder.LinkType -or $rows.LinkType -or $rows.PSIsContainer -or $rows.Length -gt 4300000) {
                throw 'Unexpected native menu report'
            }
            Save-NativeCapture ([IO.File]::ReadAllLines($rows.FullName, [Text.Encoding]::ASCII)) $page
            Remove-Item -LiteralPath $rows.FullName
        }
        Write-Host 'Original 2012 menu and game modules checked inside a read-only, zero-capability AppContainer.'
    } else {
        Write-Host 'Local network, registration and transaction checks passed. No game binaries were executed.'
    }
} finally {
    $env:CSO_LAUNCHER_TEST = $oldGuiTest
    $env:Path = $oldPath
    Pop-Location
}
