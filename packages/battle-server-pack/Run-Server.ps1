#requires -Version 5.1
[CmdletBinding()]
param([switch]$Stop)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
. (Join-Path $PSScriptRoot 'Runtime-Tools.ps1')
$tools = Join-Path $root 'scripts\windows-tools\node_modules'
if ($Stop) {
    $null = Get-VerifiedTools $tools
    & (Join-Path $root 'scripts\stop-local-db.ps1')
    return
}

if ([Console]::IsOutputRedirected) { throw 'Open an interactive local console for the account server.' }
Add-Type -Path (Join-Path $PSScriptRoot 'PortableRuntime.dll')
$session = [Reunion.Battle.PortableRuntime]::Open($root, $null)
try {
    $null = Get-VerifiedTools $tools
    Write-Host 'Verified 78 original files and two native programs.'
    & (Join-Path $root 'scripts\start-local.ps1') -BattleAccount
} finally {
    $session.Dispose()
}
