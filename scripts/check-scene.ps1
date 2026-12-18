#requires -Version 5.1
# Check binary frames and native scene events. Build first with host-build.ps1.
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$checker = Join-Path $root '.local\host\build\host-check.exe'
# The last four numbers are simulation ticks of the same accelerated round.
$frames = @(1, 28, 68, 100, 200, 3070, 3140, 3550, 5200)
$width, $height = 1280, 720
$frameBytes = $width * $height * 4

if (!(Test-Path -LiteralPath $checker -PathType Leaf)) {
    throw 'Missing host-check.exe. Run scripts\host-build.ps1 first.'
}
foreach ($path in @('.local', '.local\host', '.local\host\build', '.local\host\build\host-check.exe')) {
    $item = Get-Item -LiteralPath (Join-Path $root $path) -Force
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Unexpected link at $path" }
}

# Non-expandable streams cap the entire capture, including diagnostic output.
# Drain both pipes concurrently. The supervisor itself allows 35 s + 5 s for cleanup.
$bytes = [byte[]]::new($frames.Count * $frameBytes + 1MB)
$stdout = [IO.MemoryStream]::new($bytes, $true)
$stderr = [IO.MemoryStream]::new([byte[]]::new(64KB), $true)
$stdout.SetLength(0)
$stderr.SetLength(0)
$proc = [Diagnostics.Process]::new()
$proc.StartInfo = [Diagnostics.ProcessStartInfo]::new($checker, 'game-view')
$proc.StartInfo.WorkingDirectory = $root
$proc.StartInfo.UseShellExecute = $false
$proc.StartInfo.CreateNoWindow = $true
$proc.StartInfo.RedirectStandardOutput = $true
$proc.StartInfo.RedirectStandardError = $true
$started = $false
try {
    $started = $proc.Start()
    if (!$started) { throw 'Could not start the scene supervisor' }
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $outputTask = $proc.StandardOutput.BaseStream.CopyToAsync($stdout)
    $errorTask = $proc.StandardError.BaseStream.CopyToAsync($stderr)
    while (!$proc.WaitForExit(100)) {
        if ($outputTask.IsFaulted -or $errorTask.IsFaulted) { throw 'Scene output exceeded limits or failed' }
        if ($timer.ElapsedMilliseconds -ge 45000) { throw 'Scene supervisor timed out' }
    }
    if (!$outputTask.Wait(3000) -or !$errorTask.Wait(3000)) { throw 'Incomplete scene output' }
    if ($proc.ExitCode -ne 0 -or $stderr.Length) {
        throw "Scene supervisor failed (exit $($proc.ExitCode), stderr $($stderr.Length) bytes)"
    }
    $length = [int]$stdout.Length
} finally {
    if ($started -and !$proc.HasExited) {
        $proc.Kill()
        $null = $proc.WaitForExit(2000)
    }
    $proc.Dispose()
    $stdout.Dispose()
    $stderr.Dispose()
}

# A frame header is followed by exactly one top-down BGRA image and a newline.
# Skip its bytes before searching for the next text record, even on failure.
$frameCount = 0
$log = [Collections.Generic.List[string]]::new()
$pos = 0
while ($pos -lt $length) {
    $lf = [Array]::IndexOf($bytes, [byte]10, $pos, [Math]::Min(8192, $length - $pos))
    if ($lf -lt 0) { throw 'Invalid scene record or truncated output' }
    $line = [Text.Encoding]::ASCII.GetString($bytes, $pos, $lf - $pos).TrimEnd([char]13)
    $pos = $lf + 1
    if (!$line.StartsWith('View: frame=')) {
        $log.Add($line)
        continue
    }
    if ($frameCount -ge $frames.Count -or $line -cne "View: frame=$($frames[$frameCount])") {
        throw 'Unexpected frame number or order'
    }
    if ($length - $pos -le $frameBytes) { throw 'Truncated scene image' }
    $frameCount++
    $pos += $frameBytes
    if ($bytes[$pos] -eq 13) { $pos++ }
    if ($pos -ge $length -or $bytes[$pos] -ne 10) { throw 'Wrong scene image size' }
    $pos++
}
if ($frameCount -ne $frames.Count) { throw 'Missing scene capture' }
foreach ($marker in @('UI: HUD_VidInit verified', 'View: native weapon prediction initialized',
                     'View: native HUD reticle=200 ammoIcon=200', 'View: stopped', 'UI: original in-game view shut down',
                     'View: ammo stages=3 weapon=16 clip=12 reserve=23',
                     'View: damage, infection, score and restart verified',
                     'Host: clean exit', 'Sandbox: exit=0x00000000, timeout=no')) {
    if (@($log -ceq $marker).Count -ne 1) { throw "Missing or duplicate marker $marker" }
}
$hud = @($log -cmatch '^HUD sprites: ')
if ($hud.Count -ne 1 -or $hud[0] -cnotmatch '^HUD sprites: screen=1280x720 queries=\d+ entries=[1-9]\d* loads=\d+ sheets=([1-9]\d*) missing=0 invalid=0 ') {
    throw 'Missing or invalid 1280x720 HUD sprite report'
}
$sheets = $Matches[1]
if (@($log -cmatch '^View: hands gun=[1-9][0-9]* claws=[1-9][0-9]* fired=1 reloaded=1 zombieDraws=[1-9][0-9]*/[1-9][0-9]* missing=0$').Count -ne 1 -or
    @($log -cmatch '^View: audio waveOut=0 local=1 remote=[1-9][0-9]* reload=3 steps=[1-9][0-9]* zombie=[1-9][0-9]* missing=0 rejected=0 nonzero=[1-9][0-9]* submitted=0 deviceError=0$').Count -ne 1) {
    throw 'Scene model or sound verification failed'
}
$summary = @($log -cmatch '^View: frames=')
$pattern = '^View: frames=200 seconds=\d+\.\d+ packets=(?<packets>[1-9]\d*) maxBots=9 unsupported=0 steps=[1-9]\d* ' +
           'moved=(?<moved>\d+\.\d+) jump=(?<jump>\d+\.\d+) turn=1 shots=1 buttons=(?<buttons>[0-9a-f]{1,4})$'
if ($summary.Count -ne 1 -or $summary[0] -cnotmatch $pattern) { throw 'Invalid 200-frame scene report' }
if ([double]$Matches.moved -lt 30 -or [double]$Matches.jump -lt 20 -or
    ([Convert]::ToInt32($Matches.buttons, 16) -band 0x2001) -ne 0x2001) {
    throw 'Scene movement, attack or reload verification failed'
}
$result = "200 frames, 9 bots, moved $($Matches.moved), jump $($Matches.jump), 1 shot, HUD $sheets sheets / $($Matches.packets) messages"

Write-Output "Scene verified ($result). $frameCount frames at ${width}x$height validated."
