#requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Archive,
    [string]$ToolsDirectory
)

$ErrorActionPreference = 'Stop'
if (![Environment]::Is64BitProcess) { throw 'Use 64-bit Windows PowerShell.' }
$support = Join-Path $PSScriptRoot 'packages\battle-server-pack'
. (Join-Path $support 'Runtime-Tools.ps1')
$env:PSModulePath = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\Modules'
Add-Type -Path (Join-Path $support 'PortableRuntime.dll')
$original = (Resolve-Path -LiteralPath $Archive).Path
if ($ToolsDirectory) { $ToolsDirectory = (Resolve-Path -LiteralPath $ToolsDirectory).Path }
$session = [Reunion.Battle.PortableRuntime]::Open($PSScriptRoot, $original)
try {
    Install-VerifiedTools $PSScriptRoot $ToolsDirectory
    Write-Host 'Verified 78 original files, two native programs, Bun 1.4.5 and PostgreSQL 17.12.'
} finally { $session.Dispose() }
