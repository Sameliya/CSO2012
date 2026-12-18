#requires -Version 5.1
[CmdletBinding(DefaultParameterSetName='Server')]
param(
    [Parameter(ParameterSetName='Launcher')][switch]$Launcher,
    [Parameter(ParameterSetName='Server')][switch]$Console,
    [Parameter(ParameterSetName='BattleAccount')][switch]$BattleAccount,
    [Parameter(ParameterSetName='Check')][switch]$CheckWindow,
    [Parameter(ParameterSetName='Check')][switch]$Check,
    [Parameter(ParameterSetName='RestartTest')][switch]$TestPersistence
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$tools = Join-Path $PSScriptRoot 'windows-tools\node_modules'
$bun = Join-Path $tools '@oven\bun-windows-x64\bin\bun.exe'
$pg = Join-Path $tools '@embedded-postgres\windows-x64\native\bin'
$pgctl = Join-Path $pg 'pg_ctl.exe'
. (Join-Path $PSScriptRoot 'database-bun.ps1')
if (!(Test-Path -LiteralPath $bun) -or !(Test-Path -LiteralPath $pgctl)) {
    throw 'Run scripts/check-windows.ps1 -Setup first.'
}

function Get-LocalDatabasePassword([string]$Name) {
    $file = Join-Path $store $Name
    if (!(Test-Path -LiteralPath $file)) {
        if (Test-Path -LiteralPath $data) { throw "Missing $Name for an existing database. Restore the backup." }
        $new = [guid]::NewGuid().ToString('N') + [guid]::NewGuid().ToString('N')
        $secured = ConvertTo-SecureString -String $new -AsPlainText -Force
        ConvertFrom-SecureString -SecureString $secured | Set-Content -LiteralPath $file -Encoding ascii
    }
    if ((Get-Item -LiteralPath $file).LinkType) { throw "Invalid key path for $Name" }
    $secret = (Get-Content -LiteralPath $file -Raw).Trim() | ConvertTo-SecureString
    return [Net.NetworkCredential]::new('', $secret).Password
}

function Invoke-LocalSession {
    $owner = Get-LocalDatabasePassword 'owner.dpapi'
    $runtime = Get-LocalDatabasePassword 'runtime.dpapi'
    if (!(Test-Path -LiteralPath $data)) {
        $initdb = Join-Path $pg 'initdb.exe'
        if ($BattleAccount) {
            Initialize-LocalPostgres -File $initdb -Directory $data -Role local_owner -Password $owner
        } else {
            $pwfile = [IO.Path]::GetTempFileName()
            try {
                Set-Content -LiteralPath $pwfile -Value $owner -Encoding ascii
                & $initdb -D $data -U local_owner --encoding=UTF8 --locale=C --auth=scram-sha-256 "--pwfile=$pwfile"
                if ($LASTEXITCODE -ne 0) { throw 'Failed to initialize local PostgreSQL' }
            } finally {
                Remove-Item -LiteralPath $pwfile -Force
            }
        }
    }
    if ((Get-Item -LiteralPath $data).LinkType -or !(Test-Path -LiteralPath (Join-Path $data 'PG_VERSION'))) {
        throw 'Invalid local database directory. No data was overwritten.'
    }
    $serverPid = Join-Path $data 'postmaster.pid'
    if (Test-Path -LiteralPath $serverPid) {
        & $pgctl -D $data status
        if ($LASTEXITCODE -eq 0) { throw 'This workspace already has a running database. Use scripts/stop-local-db.ps1 after closing the server.' }
    }
    $listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
    $listener.Start()
    try { $port = $listener.LocalEndpoint.Port } finally { $listener.Stop() }
    $log = Join-Path $store 'postgres.log'
    $options = "-h 127.0.0.1 -p $port"
    if ($TestPersistence) { $options += ' -c cluster_name=reunion_restart_test' }
    & $pgctl -D $data -l $log -o $options -w -t 30 start
    if ($LASTEXITCODE -ne 0) { throw "Cannot start the local database. Inspect $log" }
    try {
        if ($BattleAccount) {
            Invoke-DatabaseBun -File $bun -WorkingDirectory $root -Arguments @(
                'packages/master-server/src/database.ts', '--stdin'
            ) -InputData @{port=$port; owner=$owner; password=$runtime}
            $owner = $null
            Invoke-DatabaseBun -File $bun -WorkingDirectory $root -Arguments @(
                'packages/master-server/src/main.ts', '--battle-account'
            ) -InputData @{port=$port; password=$runtime} -AcceptedExit @(0, -1073741510, 130)
            return
        }
        $env:CSO_PG_PORT = "$port"
        $env:CSO_PG_PASSWORD = $runtime
        $env:CSO_PG_OWNER = $owner
        & $bun '.\packages\master-server\src\database.ts'
        if ($LASTEXITCODE -ne 0) { throw 'Database migration failed.' }
        $env:CSO_PG_OWNER = $null
        $parameters = @('.\packages\master-server\src\main.ts')
        if ($Check -or $CheckWindow) { $parameters += '--check' }
        if ($TestPersistence) { $parameters = @('.\packages\tools\restart-check.ts') }
        if ($Launcher -or $CheckWindow) { $parameters += '--launcher' }
        if ($Console) { $parameters += '--console' }
        & $bun @parameters
        if ($LASTEXITCODE -notin @(0, -1073741510, 130)) { throw "Local server returned $LASTEXITCODE" }
    } finally {
        $env:CSO_PG_OWNER = $null
        $env:CSO_PG_PASSWORD = $null
        $env:CSO_PG_PORT = $null
        if (Test-Path -LiteralPath $serverPid) {
            & $pgctl -D $data -m fast -w -t 30 stop
            if ($LASTEXITCODE -ne 0) { throw "Check database shutdown in $log" }
        }
    }
}

$saved = @{}
foreach ($key in 'CSO_PG_PASSWORD','CSO_PG_PORT','CSO_PG_OWNER','CSO_CHECK_USER','CSO_CHECK_EXPECT','CSO_TEST_PASSPHRASE') {
    $saved[$key] = [Environment]::GetEnvironmentVariable($key)
    [Environment]::SetEnvironmentVariable($key, $null)
}
$lock = $null
Push-Location -LiteralPath $root
try {
    $local = Join-Path $root '.local'
    $store = Join-Path $local 'postgres'
    if ($TestPersistence) { $store = Join-Path $local 'test-postgres' }
    foreach ($folder in $local, $store) {
        if (!(Test-Path -LiteralPath $folder)) { $null = New-Item -ItemType Directory -Path $folder }
        if ((Get-Item -LiteralPath $folder).LinkType) { throw "Invalid directory $folder" }
    }
    $data = Join-Path $store 'data'
    try {
        $lock = [IO.File]::Open((Join-Path $store 'session.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
    } catch { throw 'This local server is already starting or running.' }
    if ($TestPersistence) {
        $env:CSO_CHECK_USER = 'probe_' + [guid]::NewGuid().ToString('N').Substring(0, 8)
        $env:CSO_TEST_PASSPHRASE = [guid]::NewGuid().ToString('N')
        $env:CSO_CHECK_EXPECT = '201'
        Invoke-LocalSession
        $env:CSO_CHECK_EXPECT = '409'
        Invoke-LocalSession
        Write-Host 'Registration, login and inventory survived full database and server restart.'
    } else {
        Invoke-LocalSession
    }
} finally {
    if ($lock) { $lock.Dispose() }
    foreach ($key in $saved.Keys) { [Environment]::SetEnvironmentVariable($key, $saved[$key]) }
    Pop-Location
}
