#requires -Version 5.1
[CmdletBinding(DefaultParameterSetName = 'Players')]
param(
    [Parameter(Mandatory, ParameterSetName = 'Players')][string]$PlayerOne,
    [Parameter(Mandatory, ParameterSetName = 'Players')][string]$PlayerTwo,
    [Parameter(ParameterSetName = 'Players')][ValidateSet('all','probe','check','both','prepare')][string]$Mode = 'all',
    [Parameter(ParameterSetName = 'Players')][string]$Archive,
    [Parameter(ParameterSetName = 'Players')][switch]$Account,
    [Parameter(ParameterSetName = 'Players')]
    [Parameter(Mandatory, ParameterSetName = 'Package')][string]$PlayerZip,
    [Parameter(Mandatory, ParameterSetName = 'Package')][switch]$PackageOnly,
    [switch]$LegacyLayout
)
$ErrorActionPreference = 'Stop'
# Extract the same player ZIP into two separate test directories.
# Pass -Archive for first preparation, or omit it for already prepared roots.
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
if ($LegacyLayout -and !$PlayerZip) { throw 'Specify -PlayerZip explicitly for a legacy package.' }
$packageCheck = $PSCmdlet.ParameterSetName -eq 'Package'
if (!$packageCheck) {
    $one = (Resolve-Path -LiteralPath $PlayerOne).Path
    $two = (Resolve-Path -LiteralPath $PlayerTwo).Path
    if ($one -eq $two) { throw 'Choose two separate player directories.' }
}
if ($Archive) { $Archive = (Resolve-Path -LiteralPath $Archive).Path }

$program = 'Join-CSO2012.exe'
$names = @($program, 'README.txt')
if (!$LegacyLayout) { $names += @('LICENSE', 'THIRD_PARTY_NOTICES.md') }
$sums = 'SHA256SUMS.txt'
$members = $names + @($sums)
$zip = if ($PlayerZip) { (Resolve-Path -LiteralPath $PlayerZip).Path }
elseif ($Account) { Join-Path $root '.local\battle-account\CSO2012-Player.zip' }
else { Join-Path $root '.local\battle\CSO2012-Player.zip' }
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$bundle = [IO.Compression.ZipFile]::OpenRead($zip)
try {
    if ($bundle.Entries.Count -ne $members.Count -or
        @($bundle.Entries.FullName | Where-Object { $_ -cnotin $members }).Count) {
        throw 'Unexpected player ZIP contents.'
    }
    $entry = $bundle.GetEntry($sums)
    if (!$entry -or $entry.Length -gt 1024) { throw 'Invalid ZIP checksum list.' }
    $reader = [IO.StreamReader]::new($entry.Open(), [Text.Encoding]::ASCII)
    try {
        $hashes = foreach ($name in $names) {
            $entry = $bundle.GetEntry($name)
            if (!$entry -or !$entry.Length) { throw "Missing or empty player ZIP entry: $name" }
            $stream = $entry.Open()
            try { $hash = (Get-FileHash -Algorithm SHA256 -InputStream $stream).Hash }
            finally { $stream.Dispose() }
            if ($reader.ReadLine() -cne ($hash.ToLowerInvariant() + '  ' + $name)) {
                throw "Player ZIP checksum mismatch: $name"
            }
            $hash
        }
        if ($null -ne $reader.ReadLine()) { throw 'Invalid ZIP checksum list.' }
    } finally { $reader.Dispose() }
} finally { $bundle.Dispose() }

if (!$packageCheck) {
    foreach ($path in @($one,$two)) {
        $actual = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $path $program)).Hash
        if ($actual -ne $hashes[0]) { throw 'Extract the current Join-CSO2012.exe into each player test root.' }
    }
}
Write-Output "Player ZIP entries and SHA256 checks passed. $($hashes[0])"
if ($packageCheck) { return }
$bun = Join-Path $PSScriptRoot 'windows-tools\node_modules\@oven\bun-windows-x64\bin\bun.exe'
$entry = Join-Path $root 'packages\tools\battle-player-check.ts'
$arguments = @($entry, $Mode, $one, $two)
if ($Archive) { $arguments += $Archive }
& $bun @arguments
if ($LASTEXITCODE -ne 0) { throw 'Portable player check failed.' }
