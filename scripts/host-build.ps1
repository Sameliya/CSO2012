#requires -Version 5.1
[CmdletBinding()]
param([string]$BuildOnlyDirectory)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$source = Join-Path $root 'packages\dedicated-host'
$target = Join-Path $root '.local\host'
$build = Join-Path $target 'build'
if ($BuildOnlyDirectory) {
    $build = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildOnlyDirectory)
    if ($build -notmatch '^[a-zA-Z]:\\') { throw 'Use a local native build directory.' }
    for ($dir = [IO.DirectoryInfo]::new($build); $dir; $dir = $dir.Parent) {
        if (!$dir.Exists -or ($dir.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'The native build directory must exist and cannot contain redirects.'
        }
    }
    if (Get-ChildItem -LiteralPath $build -Force) { throw 'The native build directory must be empty.' }
    if (Test-Path -LiteralPath (Join-Path $source 'game-data.inc')) { throw 'Move generated metadata out of the source directory.' }
    & python.exe -B (Join-Path $source 'game_catalog.py') --archive (Join-Path $root 'cso2012.zip') --output (Join-Path $build 'game-data.inc')
} else {
    & python.exe (Join-Path $source 'stage.py')
    if ($LASTEXITCODE -ne 0) { throw 'Failed to verify 2012 files' }
    $null = New-Item -ItemType Directory -Force -Path $build
    if ((Get-Item -LiteralPath $build).LinkType) { throw 'Invalid build output directory' }
    & python.exe -B (Join-Path $source 'game_catalog.py')
}
if ($LASTEXITCODE -ne 0) { throw 'Failed to verify local game metadata' }
$vcTools = Get-ChildItem -Path "${env:ProgramFiles(x86)}\Microsoft Visual Studio\*\*\VC\Tools\MSVC\*", "$env:ProgramFiles\Microsoft Visual Studio\*\*\VC\Tools\MSVC\*" -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'bin\Hostx64\x86\cl.exe') } |
    Sort-Object -Property Name -Descending | Select-Object -First 1
$sdk = "${env:ProgramFiles(x86)}\Windows Kits\10"
$version = Get-ChildItem -LiteralPath (Join-Path $sdk 'Lib') -Directory |
    Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'um\x86\userenv.lib') } |
    Sort-Object -Property Name -Descending | Select-Object -First 1 -ExpandProperty Name
if (!$vcTools -or !$version) { throw 'MSVC x86 and Windows SDK 10 are required' }
$vc = $vcTools.FullName
$compiler = Join-Path $vc 'bin\Hostx64\x86\cl.exe'
$include = Join-Path $sdk "Include\$version"
$lib = Join-Path $sdk "Lib\$version"
$oldInclude = $env:INCLUDE
$oldLib = $env:LIB
$oldCompilerOptions = @{}
Push-Location -LiteralPath $build
try {
    if ($BuildOnlyDirectory) {
        foreach ($name in @('CL', '_CL_', 'LINK', '_LINK_')) {
            $oldCompilerOptions[$name] = [Environment]::GetEnvironmentVariable($name)
            [Environment]::SetEnvironmentVariable($name, $null)
        }
    }
    $env:INCLUDE = "$build;$vc\include;$include\ucrt;$include\um;$include\shared;$include\winrt"
    $env:LIB = "$vc\lib\x86;$lib\ucrt\x86;$lib\um\x86"
    $flags = @('/nologo','/utf-8','/std:c++17','/W4','/O2','/MT','/EHsc','/DUNICODE','/D_UNICODE')
    & $compiler @flags (Join-Path $source 'sandbox.cpp') '/Fe:host-check.exe' '/link' 'advapi32.lib' 'userenv.lib'
    if ($LASTEXITCODE -ne 0) { throw 'Sandbox build failed' }
    & $compiler @flags (Join-Path $source 'host.cpp') '/Fe:cso2012-ds.exe' '/link' 'advapi32.lib'
    if ($LASTEXITCODE -ne 0) { throw 'Dedicated host build failed' }
    if ($BuildOnlyDirectory) { return }
    Copy-Item -LiteralPath '.\cso2012-ds.exe' -Destination (Join-Path $target 'runtime\cso2012-ds.exe') -Force
    & $compiler @flags (Join-Path $source 'lifecycle-test.cpp') '/Fe:lifecycle-test.exe'
    if ($LASTEXITCODE -ne 0) { throw 'Lifecycle tests build failed' }
} finally {
    $env:INCLUDE = $oldInclude
    $env:LIB = $oldLib
    foreach ($name in $oldCompilerOptions.Keys) {
        [Environment]::SetEnvironmentVariable($name, $oldCompilerOptions[$name])
    }
    Pop-Location
}
