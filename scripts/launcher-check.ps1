#requires -Version 5.1
[CmdletBinding()]
param([string]$ApiBase = 'http://127.0.0.1:8080', [switch]$RegisterTestAccount)
$ErrorActionPreference = 'Stop'
$checks = Join-Path $PSScriptRoot '..\.local\launcher\LauncherChecks.exe'
if (-not (Test-Path -LiteralPath $checks)) {
    & (Join-Path $PSScriptRoot 'launcher-build.ps1') -Check
}
$parameters = @($ApiBase)
if ($RegisterTestAccount) { $parameters += '--register' }
& $checks @parameters
if ($LASTEXITCODE -ne 0) { throw "Launcher integration check failed ($LASTEXITCODE)." }
