#requires -Version 5.1
# For an orphaned local database after a console window was closed abruptly.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$store = Join-Path $root '.local\postgres'
$data = Join-Path $store 'data'
$pgctl = Join-Path $PSScriptRoot 'windows-tools\node_modules\@embedded-postgres\windows-x64\native\bin\pg_ctl.exe'
if (!(Test-Path -LiteralPath (Join-Path $data 'postmaster.pid'))) {
    Write-Host 'No local PostgreSQL cluster is running.'
    return
}
foreach ($folder in (Join-Path $root '.local'),$store,$data) {
    if ((Get-Item -LiteralPath $folder).LinkType) { throw 'Refusing a redirected database directory.' }
}
try {
    $lock = [IO.File]::Open((Join-Path $store 'session.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
} catch { throw 'Close the local launcher or server first.' }
try {
    & $pgctl -D $data status
    if ($LASTEXITCODE -ne 0) { throw 'Unable to confirm that this database is active.' }
    & $pgctl -D $data -m fast -w -t 30 stop
    if ($LASTEXITCODE -ne 0) { throw 'Check postgres.log for shutdown details.' }
} finally {
    $lock.Dispose()
}
