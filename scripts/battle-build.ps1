#requires -Version 5.1
[CmdletBinding()]
param([switch]$NoHostBuild, [switch]$Account, [string]$OutputDirectory)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$source = Join-Path $root 'packages\battle-window'
$launcher = Join-Path $root 'packages\launcher'
$local = Join-Path $root '.local'
. (Join-Path $root 'packages\battle-server-pack\Runtime-Tools.ps1')
Assert-LocalDirectory $root
Assert-LocalDirectory (Join-Path $root 'manifests')
$manifest = (Get-ToolFile (Join-Path $root 'manifests\client-2012.json')).FullName
if ((Get-FileHash -Algorithm SHA256 -LiteralPath $manifest).Hash -ne
    '79B96AAA320297619FD20C46C9B59989BDFB0A5EFA06427BF3F12B258B3E6135') {
    throw 'Verified 2012 original-file manifest required.'
}
$legalFiles = [ordered]@{}
foreach ($name in @('LICENSE', 'THIRD_PARTY_NOTICES.md')) {
    $file = Get-ToolFile (Join-Path $root $name)
    if (!$file.Length) { throw "Required legal document is empty: $name" }
    $legalFiles.Add($name, $file.FullName)
}
$target = if ($OutputDirectory) {
    $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
} elseif ($Account) { Join-Path $root '.local\battle-account' }
else { Join-Path $root '.local\battle' }
$checker = Join-Path $root '.local\host\build\host-check.exe'
$hostFile = Join-Path $root '.local\host\runtime\cso2012-ds.exe'
$builder = Join-Path $PSScriptRoot 'host-build.ps1'
foreach ($dir in @($local, (Join-Path $local 'host'), (Split-Path -Parent $checker), (Split-Path -Parent $hostFile))) {
    if (Test-Path -LiteralPath $dir) { Assert-LocalDirectory $dir }
}
$built = Get-Item -LiteralPath $checker -ErrorAction SilentlyContinue
$src = @(Get-ChildItem -LiteralPath (Join-Path $root 'packages\dedicated-host') -File) +
    @(Get-Item -LiteralPath $builder)
if (!$built -or !(Test-Path -LiteralPath $hostFile) -or
    ($src | Where-Object { $_.LastWriteTimeUtc -gt $built.LastWriteTimeUtc })) {
    if ($NoHostBuild) { throw 'Current x86 host build required. Native build was skipped.' }
    & $builder
}
foreach ($file in @($checker, $hostFile)) {
    Assert-LocalDirectory (Split-Path -Parent $file)
    $null = Get-ToolFile $file
}
$builtHost = (Get-ToolFile (Join-Path (Split-Path -Parent $checker) 'cso2012-ds.exe')).FullName
if ((Get-FileHash -Algorithm SHA256 -LiteralPath $builtHost).Hash -ne
    (Get-FileHash -Algorithm SHA256 -LiteralPath $hostFile).Hash) {
    throw 'The staged native host does not match its build output.'
}
if (!(Test-Path -LiteralPath $target)) {
    $parent = [IO.DirectoryInfo]::new($target).Parent
    while ($parent -and !$parent.Exists) { $parent = $parent.Parent }
    if (!$parent) { throw 'Use a local build output directory.' }
    Assert-LocalDirectory $parent.FullName
    $null = [IO.Directory]::CreateDirectory($target)
}
Assert-LocalDirectory $target
$programName = 'Join-CSO2012.exe'
$readmeName = 'README.txt'
$sumsName = 'SHA256SUMS.txt'
$zipName = 'CSO2012-Player.zip'
$payload = @($programName, $readmeName) + @($legalFiles.Keys)
$members = $payload + @($sumsName)
$outputs = @($programName, $zipName)
$staging = Join-Path $target ('.build-' + [Guid]::NewGuid().ToString('N'))
New-Item -Path $staging -ItemType Directory | Out-Null
try {
    $exe = Join-Path $staging $programName
    $note = Join-Path $staging $readmeName
    $sums = Join-Path $staging $sumsName
    $zip = Join-Path $staging $zipName
    $csc = Join-Path $env:SystemRoot 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
    $options = @(
        '/nologo','/codepage:65001','/langversion:5','/platform:x64','/optimize+','/warnaserror+',
        '/target:winexe','/main:Reunion.Battle.JoinWindow',"/out:$exe",'/reference:System.Windows.Forms.dll','/reference:System.Drawing.dll',
        '/reference:System.Web.Extensions.dll','/reference:System.IO.Compression.dll',
        "/win32manifest:$launcher\launcher.manifest", "/resource:$manifest,client.json",
        "/resource:$checker,host-check.exe","/resource:$hostFile,cso2012-ds.exe",
        "$launcher\Controls.cs", "$launcher\OriginalSurface.cs", "$launcher\OriginalShop.cs",
        "$root\packages\game-window\GameSignIn.cs",
        "$source\OriginalFiles.cs", "$source\BattleLink.cs", "$source\OriginalLogin.cs", "$source\BattleAccount.cs",
        "$source\BattlePreparation.cs", "$source\OriginalCommerce.cs",
        "$source\SeatProcess.cs", "$source\JoinWindow.cs"
    )
    & $csc @options
    if ($LASTEXITCODE -ne 0) { throw 'Windows battle player build failed' }

    $instructions = [IO.File]::ReadAllText((Join-Path $source 'README-Player.txt'))
    [IO.File]::WriteAllText($note, $instructions, [Text.UTF8Encoding]::new($true))
    foreach ($name in $legalFiles.Keys) {
        [IO.File]::Copy($legalFiles[$name], (Join-Path $staging $name))
    }
    $hashes = foreach ($name in $payload) {
        $digest = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $staging $name)).Hash.ToLowerInvariant()
        "$digest  $name"
    }
    [IO.File]::WriteAllLines($sums, [string[]]$hashes, [Text.Encoding]::ASCII)
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($name in $members) {
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, (Join-Path $staging $name), $name,
                [IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    } finally { $archive.Dispose() }

    foreach ($name in $outputs) {
        $path = Join-Path $target $name
        $existing = Get-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
        if ($existing -and ($existing.PSIsContainer -or ($existing.Attributes -band [IO.FileAttributes]::ReparsePoint))) {
            throw "Unexpected output type at $path"
        }
    }
    foreach ($name in $outputs) {
        $output = Join-Path $target $name
        $incoming = Join-Path $staging $name
        if ([IO.File]::Exists($output)) { [IO.File]::Replace($incoming, $output, [NullString]::Value) }
        else { [IO.File]::Move($incoming, $output) }
        Get-FileHash -Algorithm SHA256 -LiteralPath $output
    }
} finally {
    foreach ($name in ($members + @($zipName))) { [IO.File]::Delete((Join-Path $staging $name)) }
    [IO.Directory]::Delete($staging)
}
