#requires -Version 5.1
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path

function Get-SourceScript([string]$Directory) {
    Get-ChildItem -LiteralPath $Directory -Filter '*.ps1' -File
    foreach ($folder in Get-ChildItem -LiteralPath $Directory -Directory) {
        if ($folder.Name -notin @('node_modules', '__pycache__', '.local') -and
            -not ($folder.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            Get-SourceScript $folder.FullName
        }
    }
}

$files = @(
    Get-ChildItem -LiteralPath $root -Filter '*.ps1' -File
    Get-SourceScript (Join-Path $root 'scripts')
    Get-SourceScript (Join-Path $root 'packages')
)
$failed = $false
foreach ($file in $files) {
    if ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Unexpected linked script.' }
    $tokens = $null
    $issues = $null
    [void][Management.Automation.Language.Parser]::ParseFile($file.FullName, [ref]$tokens, [ref]$issues)
    foreach ($issue in $issues) {
        $failed = $true
        $name = $file.FullName.Substring($root.Length + 1)
        Write-Warning ('{0}({1},{2}) {3}' -f $name, $issue.Extent.StartLineNumber,
            $issue.Extent.StartColumnNumber, $issue.Message)
    }
}
if ($failed) { throw 'PowerShell script parsing failed.' }
Write-Host "Parsed $($files.Count) PowerShell scripts."

& (Join-Path $root 'scripts\launcher-build.ps1') -Check
