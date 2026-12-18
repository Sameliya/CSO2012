#requires -Version 5.1
[CmdletBinding()]
param([string]$OutputDirectory)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$source = Join-Path $root 'packages\battle-server-pack'
. (Join-Path $source 'Runtime-Tools.ps1')
Assert-LocalDirectory $root
$null = Get-ToolFile (Join-Path $root 'cso2012.zip')
Assert-LocalDirectory (Join-Path $root 'manifests')
$manifest = Get-ToolFile (Join-Path $root 'manifests\client-2012.json')
if ((Get-FileHash -Algorithm SHA256 -LiteralPath $manifest.FullName).Hash -ne
    '79B96AAA320297619FD20C46C9B59989BDFB0A5EFA06427BF3F12B258B3E6135') {
    throw 'Verified 2012 original-file manifest required.'
}
$legalNames = @('LICENSE', 'THIRD_PARTY_NOTICES.md')
foreach ($name in $legalNames) {
    $file = Get-ToolFile (Join-Path $root $name)
    if (!$file.Length) { throw "Required legal document is empty: $name" }
}

$target = if ($OutputDirectory) {
    $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
} else {
    $local = Join-Path $root '.local'
    if (!(Test-Path -LiteralPath $local)) { $null = [IO.Directory]::CreateDirectory($local) }
    Assert-LocalDirectory $local
    Join-Path $local 'server-package'
}
if (!(Test-Path -LiteralPath $target)) {
    Assert-LocalDirectory (Split-Path -Parent $target)
    $null = [IO.Directory]::CreateDirectory($target)
}
Assert-LocalDirectory $target
$target = [IO.DirectoryInfo]::new($target).FullName
$output = Join-Path $target 'CSO2012-Server.zip'
if (Test-Path -LiteralPath $output) { throw 'The archive already exists. Choose a new output directory.' }
$staging = Join-Path $target ('.pack-' + [Guid]::NewGuid().ToString('N'))
$payload = Join-Path $staging 'payload'
$build = Join-Path $staging 'native'
$support = 'packages/battle-server-pack'
$zip = Join-Path $staging 'CSO2012-Server.zip'
$files = [ordered]@{
    'Start-Server.cmd' = "$support/Start-Server.cmd"
    'Prepare-Server.ps1' = "$support/Prepare-Server.ps1"
    'README.txt' = "$support/README.txt"
    'server.config.example.toml' = "$support/server.config.example.toml"
}
foreach ($name in $legalNames) { $files.Add($name, $name) }
# Preserve the relative script, certificate and migration paths of the stock entry.
foreach ($path in @(
    "$support/Run-Server.ps1", "$support/Runtime-Tools.ps1", "$support/account-server.ts",
    'scripts/start-local.ps1', 'scripts/stop-local-db.ps1', 'scripts/database-bun.ps1', 'scripts/battle-cert.ps1',
    'packages/master-server/src/accounts.ts', 'packages/master-server/src/battle-economy.ts',
    'packages/master-server/src/commerce-packet.ts', 'packages/master-server/src/database.ts',
    'packages/master-server/src/economy.ts', 'packages/master-server/src/items2012.ts',
    'packages/master-server/src/loadouts.ts', 'packages/master-server/src/lobby.ts',
    'packages/master-server/src/native-preparation.ts', 'packages/master-server/src/player-id2012.ts',
    'packages/master-server/src/profile2012.ts', 'packages/master-server/src/registered-commerce.ts',
    'packages/master-server/src/registered-room.ts', 'packages/master-server/src/rooms.ts',
    'packages/master-server/src/rules.ts', 'packages/master-server/src/solo-round.ts',
    'packages/master-server/migrations/001-accounts.sql', 'packages/master-server/migrations/002-inventory.sql',
    'packages/master-server/migrations/003-loadout-groups.sql',
    'packages/tools/battle-controls.ts', 'packages/tools/battle-link.ts', 'packages/tools/battle-server.ts',
    'packages/tools/battle-session.ts', 'packages/tools/duo-play.ts', 'packages/tools/registered-battle.ts',
    'packages/tools/shop-offers.ts'
)) { $files.Add($path, $path) }

$null = New-Item -ItemType Directory -Path $staging
try {
    $null = [IO.Directory]::CreateDirectory($build)
    $null = [IO.Directory]::CreateDirectory((Join-Path $payload $support))
    & (Join-Path $PSScriptRoot 'host-build.ps1') -BuildOnlyDirectory $build
    $resources = foreach ($name in @('host-check.exe', 'cso2012-ds.exe')) {
        $file = Get-ToolFile (Join-Path $build $name)
        "/resource:$($file.FullName),$name"
    }
    $runtime = "$support/PortableRuntime.dll"
    $csc = Join-Path $env:SystemRoot 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
    $options = @(
        '/nologo', '/codepage:65001', '/langversion:5', '/platform:x64', '/target:library', '/optimize+', '/warnaserror+',
        '/reference:System.Web.Extensions.dll', '/reference:System.IO.Compression.dll',
        "/out:$(Join-Path $payload $runtime)", "/resource:$($manifest.FullName),client.json",
        (Join-Path $source 'PortableRuntime.cs'), (Join-Path $root 'packages\battle-window\OriginalFiles.cs')
    )
    & $csc @options @resources
    if ($LASTEXITCODE -ne 0) { throw 'Portable runtime verifier failed to compile.' }
    foreach ($name in $files.Keys) {
        $inputPath = Join-Path $root $files[$name]
        Assert-LocalDirectory (Split-Path -Parent $inputPath)
        $inputPath = (Get-ToolFile $inputPath).FullName
        $path = Join-Path $payload $name
        $null = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($path))
        if ($name -eq 'README.txt') {
            [IO.File]::WriteAllText($path, [IO.File]::ReadAllText($inputPath), [Text.UTF8Encoding]::new($true))
        } elseif ($name -eq 'Start-Server.cmd') {
            [IO.File]::WriteAllText($path, ([IO.File]::ReadAllText($inputPath) -replace '\r?\n', "`r`n"), [Text.Encoding]::ASCII)
        } else {
            [IO.File]::Copy($inputPath, $path)
        }
    }

    $entry = 'packages/master-server/src/main.ts'
    [IO.File]::WriteAllLines((Join-Path $payload $entry), [string[]]@(
        'import { runAccountServer } from "../../battle-server-pack/account-server.ts";',
        'await runAccountServer();'
    ))
    $members = @($files.Keys) + @($runtime, $entry)
    $hashes = foreach ($name in $members) {
        $digest = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $payload $name)).Hash.ToLowerInvariant()
        "$digest  $name"
    }
    [IO.File]::WriteAllLines((Join-Path $payload 'SHA256SUMS.txt'), [string[]]$hashes, [Text.Encoding]::ASCII)
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $bundle = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($name in ($members + @('SHA256SUMS.txt'))) {
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($bundle, (Join-Path $payload $name), $name,
                [IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    } finally { $bundle.Dispose() }

    [IO.File]::Move($zip, $output)
    Get-FileHash -Algorithm SHA256 -LiteralPath $output
    Write-Host ("Archive bytes: " + (Get-Item -LiteralPath $output).Length + "; entries: " + ($members.Count + 1))
} finally {
    Assert-LocalDirectory $staging
    if ([IO.Path]::GetDirectoryName($staging).TrimEnd('\') -ne $target.TrimEnd('\') -or
        [IO.Path]::GetFileName($staging) -notmatch '^\.pack-[a-f0-9]{32}$') {
        throw 'Unexpected package staging directory.'
    }
    $folders = [Collections.Generic.Stack[string]]::new()
    $folders.Push($staging)
    while ($folders.Count) {
        foreach ($entry in Get-ChildItem -LiteralPath $folders.Pop() -Force) {
            if ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw 'Unexpected redirect in package staging directory.'
            }
            if ($entry.PSIsContainer) { $folders.Push($entry.FullName) }
        }
    }
    Remove-Item -LiteralPath $staging -Recurse -Force
}
