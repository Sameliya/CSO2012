#requires -Version 5.1
[CmdletBinding()]
param(
    [ValidateSet('isolation', 'resources', 'catalog', 'unit', 'scene', 'game-module', 'game-entities', 'game-bots', 'game-world', 'game-player', 'game-pair', 'game-hud', 'client-ui', 'game-ui', 'game-login')]
    [string]$Mode = 'resources'
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
& (Join-Path $PSScriptRoot 'host-build.ps1')
if ($Mode -eq 'unit') {
    & (Join-Path $root '.local\host\build\lifecycle-test.exe')
    if ($LASTEXITCODE -ne 0) { throw 'Synthetic lifecycle tests failed' }
    return
}
if ($Mode -eq 'catalog') {
    & python.exe -B (Join-Path $root 'packages\dedicated-host\catalog.py')
    if ($LASTEXITCODE -ne 0) { throw 'Catalog verification failed' }
    return
}
if ($Mode -eq 'scene') {
    & (Join-Path $PSScriptRoot 'check-scene.ps1')
    return
}
$checker = Join-Path $root '.local\host\build\host-check.exe'
$test = $Mode.ToLowerInvariant()
$runs = if ($test -in @('game-module', 'game-entities', 'game-bots', 'game-world', 'game-player', 'game-pair', 'game-hud', 'client-ui', 'game-ui', 'game-login')) { 2 } else { 1 }
if ($test -eq 'game-hud') {
    $rowPrefix = '^HUD row '
    $markers = @('Play: ticks=1800 humans=1 spawned=9 moving=9',
        'GameRoom: mode=24 map=115 capacity=12 humans=1 bot_request=9 difficulty=7 spawned=9 joinable=0',
        'Replay: 294 messages verified hp=1000 armor=100 ammo=12/24,11/24,12/23',
        'Replay: rounds=13 humans=9 zombies=1 CT=1 T=0 restartHumans=10',
        'UI: match HUD shutdown verified')
} elseif ($test -eq 'client-ui') {
    $rowPrefix = '^HUD row '
    $markers = @('UI: original Chinese localization verified',
        'UI: client viewport started','UI: HUD_VidInit verified',
        'UI: scoreboard ZB=02 HM=03 rounds=05 alive=9/1 armor=85 verified',
        'UI: scoreboard ZB=02 HM=03 rounds=05 alive=8/1 armor=10 verified',
        'UI: 2012 HUD_Redraw health, timer, scoreboard and reset verified',
        'UI: native client Initialize and HUD_Shutdown verified')
} elseif ($test -eq 'game-login') {
    $rowPrefix = '^Menu row '
    $markers = @('GameUI: activated state=1 visible=1',
        'GameUI: login frame=0 visible=0', 'GameUI: login frame=1 visible=0',
        'GameUI: login frame=2 visible=0', 'GameUI: login frame=3 visible=1',
        'GameUI: original LoginPopup centered, both fields empty, labels verified',
        'GameUI: native base panel initialized and released')
} elseif ($test -eq 'game-ui') {
    $rowPrefix = '^Menu row '
    $markers = @('GameUI: activated state=1 visible=1',
        'GameUI: original server list painted',
        'GameUI: native base panel initialized and released')
}
for ($n = 1; $n -le $runs; $n++) {
    $report = @(& $checker $test)
    $result = $LASTEXITCODE
    if ($test -in @('client-ui','game-ui','game-login','game-hud')) {
        $rows = @($report -cmatch $rowPrefix)
        $report = @($report -notmatch '^(HUD|Menu|Channel|Room|Member) row |Failed to get |https?://')
    }
    $report | Write-Output
    if ($result -ne 0 -or $report -notcontains 'Host: clean exit') {
        throw "Host test $test failed on run $n. See the first failing stage above."
    }
    if ($test -in @('client-ui','game-ui','game-login','game-hud')) {
        foreach ($marker in $markers) {
            if ($report -cnotcontains $marker) { throw "Missing original UI marker $marker" }
        }
        if ($n -eq 1) { $reference = $rows }
        else {
            if ($rows.Count -ne $reference.Count -or $rows.Count -lt 2) { throw "Inconsistent $test capture size" }
            for ($r = 0; $r -lt $rows.Count; $r++) {
                if ($rows[$r] -cne $reference[$r]) { throw "Original $test output changed between runs at row index $r" }
            }
            . (Join-Path $PSScriptRoot 'native-capture.ps1')
            if ($test -eq 'game-ui') {
                Save-NativeCapture $rows Menu
            } elseif ($test -eq 'game-login') {
                Save-NativeCapture $rows login
            } elseif ($test -eq 'game-hud') {
                foreach ($step in @('before','fired','reloaded','selected','score','restart')) { Save-NativeCapture $rows $step }
            } else {
                Save-NativeCapture $rows 100
                Save-NativeCapture $rows 15
            }
        }
    }
    if ($test -eq 'game-module' -and $report -notcontains 'Game DLL: native initialization verified') {
        throw 'Missing native game DLL initialization result'
    }
    if ($test -in @('game-entities','game-bots')) {
        foreach ($marker in @(
            'Game DLL: verified 124 entities and nine point spawns',
            'Game DLL: classes=17 constructed=124 keys=783 native point spawns=9',
            'Game DLL: non-world spawns=123 trains=2 world_spawn=0',
            'Game DLL: original navigation load verified',
            'Game DLL: inline models=37 walls=3 illusionary=28 safety zones=2 bounds verified',
            'Game DLL: world keys verified, sky=tdm range=25000 mode=24 map=115'
        )) {
            if ($report -notcontains $marker) { throw "Missing native result: $marker" }
        }
        if (!($report -match '^PM: native movement verified steps=372 traces=\d+ positions=372 contents=\d+$')) {
            throw 'Missing original game movement result'
        }
    }
    if ($test -in @('game-world','game-player','game-pair')) {
        $scene = if ($test -eq 'game-world') {
            @('World: released=125 BSP=124', 'World: ServerActivate extent=141 maxClients=16')
        } elseif ($test -eq 'game-pair') {
            $scores = @($report -cmatch '^Pair: round=\d+ mother=3 ')
            if ($scores.Count -ne 12) {
                throw 'Missing continuation after owner exit'
            }
            for ($i=0; $i -lt $scores.Count; ++$i) {
                if (!$scores[$i].StartsWith(('Pair: round=' + ($i+2) + ' '))) {
                    throw 'Non-contiguous pair score history'
                }
            }
            if (@($report -cmatch '^Pair: stayed slot=2 id=3102 steps=\d+ extra=[0-9.]+$').Count -ne 1 -or
                @($report -cmatch '^Pair: finished id=3102 rounds=13 restarts=12 CT=\d+ T=\d+ end=1$').Count -ne 1) {
                throw 'Missing retained player or final score'
            }
            @('World: ServerActivate extent=137 maxClients=12',
              'Pair: entered slot=1 id=3101 pending=1', 'Pair: entered slot=2 id=3102 pending=0',
              'Spawn: slot=1 bot=0 team=2 zombie=0 knife=1 usp=1 hp=1000 armor=100',
              'Spawn: slot=2 bot=0 team=2 zombie=0 knife=1 usp=1 hp=1000 armor=100',
              'Pair: shots slot1=1 slot2=1', 'Pair: owner removed', 'Pair: native disconnect complete',
              'GameRoom: mode=24 map=115 capacity=12 humans=2 bot_request=1 difficulty=7 spawned=1 joinable=0')
        } else {
            @('World: ServerActivate extent=137 maxClients=12',
              'Spawn: slot=1 bot=0 team=2 zombie=0 knife=1 usp=1 hp=1000 armor=100',
              'Spawn: slot=2 bot=1 team=2 zombie=0 knife=1 usp=1 hp=1000 armor=100',
              'Fire: slot=1 weapon=16 shots=1 clip=12/11/12 reserve=24/23 hp=1000 armor=100 seconds=120 botShots=0',
              'Play: ticks=1800 humans=1 spawned=1 moving=1',
              'Player: native disconnect complete',
              'GameRoom: mode=24 map=115 capacity=12 humans=1 bot_request=1 difficulty=2 spawned=1 joinable=0')
        }
        foreach ($marker in @(
            'World: 3 encoders and 118 message types registered',
            'World: decals=42/42',
            'World: native worldspawn returned',
            'Game DLL: non-world spawns=123 trains=2 world_spawn=1',
            'World: weapons=185 ammo=43 activationWaves=130 registered=46',
            'World: native ServerActivate returned and navigation released',
            'World: StartFrame=16 teamplay=1 stage=6 reads=6',
            'World precache: models=755 sprites=81 shared=673 original=35 geometry=163 modelMiss=0',
            'World precache: sounds=710 requests=909 generic=6 events=168 bytes=3388 eventMiss=0 unavailable=11',
            'World: ServerDeactivate returned',
            'BOT: chatter=1 profiles=1 wave=676/676 weapons=42 unmatched=0 table requests=1 rows=0'
        ) + $scene) {
            if (@($report -ceq $marker).Count -ne 1) { throw "Missing or duplicate world result $marker" }
        }
    }
    if ($test -eq 'game-bots' -and $report -notcontains 'Game DLL: native BOT manager returned and released configuration') {
        throw 'Missing native BOT manager result'
    }
}
