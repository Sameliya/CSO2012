#requires -Version 5.1
[CmdletBinding()]
param([switch]$Check)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$source = Join-Path $root 'packages\launcher'
$output = Join-Path $root '.local\launcher'
$csc = Join-Path $env:SystemRoot 'Microsoft.NET\Framework\v4.0.30319\csc.exe'
if (-not (Test-Path -LiteralPath $csc)) { throw 'Windows .NET Framework compiler is required.' }
foreach ($dir in @((Join-Path $root '.local'), $output)) {
    New-Item -Path $dir -ItemType Directory -Force | Out-Null
    if ((Get-Item -LiteralPath $dir).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Unexpected directory link: $dir"
    }
}
$options = @(
    '/nologo', '/codepage:65001', '/langversion:5', '/platform:x86', '/optimize+', '/warnaserror+',
    '/reference:System.Windows.Forms.dll', '/reference:System.Drawing.dll', '/reference:System.Net.Http.dll',
    '/reference:System.Web.Extensions.dll', "/win32manifest:$source\launcher.manifest"
)
$production = @(
    "/resource:$root\manifests\client-2012.json,client.json",
    "$source\Client.cs", "$source\Controls.cs", "$source\Launcher.cs", "$source\RegistrationWindow.cs",
    "$source\OriginalSurface.cs", "$source\OriginalLobby.cs", "$source\OriginalShop.cs"
)
& $csc /target:winexe "/out:$output\Reunion.exe" @options @production
if ($LASTEXITCODE -ne 0) { throw "Launcher compilation failed ($LASTEXITCODE)." }
& $csc /target:winexe "/out:$output\ReunionGame.exe" @options "$source\OriginalSurface.cs" "$root\packages\game-window\GameSignIn.cs"
if ($LASTEXITCODE -ne 0) { throw "Game login compilation failed ($LASTEXITCODE)." }
Write-Host "Launcher: $output\Reunion.exe"
if ($Check) {
    & $csc /target:exe "/out:$output\LauncherChecks.exe" @options "/reference:$output\Reunion.exe" "$source\Checks.cs"
    if ($LASTEXITCODE -ne 0) { throw "Launcher check compilation failed ($LASTEXITCODE)." }
    & "$output\LauncherChecks.exe"
    if ($LASTEXITCODE -ne 0) { throw "Launcher check failed ($LASTEXITCODE)." }
}
