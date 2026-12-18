#requires -Version 5.1
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$script = Join-Path $PSScriptRoot '..\packages\launcher\prepare.py'
& python.exe -B -X utf8 $script
if ($LASTEXITCODE -ne 0) { throw "2012 client preparation failed (exit $LASTEXITCODE)." }
