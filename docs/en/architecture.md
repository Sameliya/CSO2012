# Architecture and source guide

[简体中文](../architecture.md) / English

The client and server CMD entry points use PowerShell to prepare and start the Windows environment. Bun services manage sessions, rooms, and the ledger. The Windows x86 host loads version-matched game modules and uses Direct3D 11 to draw the map and models. Entering a map through the original EXE and rendering through `hw.dll` are still pending. [Client entry point](../../Start-CSO2012.cmd) · [Server entry point](../../Start-Server.cmd) · [Startup script](../../scripts/open-reunion.ps1)

```mermaid
flowchart LR
    Launcher["Local WinForms launcher"] --> Core["Bun master service"]
    Join["Match joiner"] -->|"TLS"| Battle["Two-player service"]
    Core --> Logic["Accounts, rules, and ledger"]
    Battle --> Logic
    Logic --> Store["PostgreSQL"]
    Core -->|"Private pipe"| Supervisor["x86 supervisor"]
    Battle -->|"Private pipe"| Supervisor
    Join -->|"Private pipe"| Supervisor
    Supervisor --> Native["x86 host in an AppContainer"]
    Files["Verified 2012 assets"] -->|"Read only"| Native
```

## Source entry points

| Area | Entry points |
| --- | --- |
| Player windows, original file preparation, and joining by invitation | [Launcher](../../packages/launcher/Launcher.cs) · [File verification](../../packages/launcher/prepare.py) · [Game sign-in](../../packages/game-window/GameSignIn.cs) · [Joiner](../../packages/battle-window/JoinWindow.cs) |
| Local master service, lobby, rooms, and single-player matches | [Master service](../../packages/master-server/src/main.ts) · [Lobby TCP listener](../../packages/master-server/src/listener2012.ts) · [Rooms](../../packages/master-server/src/rooms.ts) · [Single-player matches](../../packages/master-server/src/local-play.ts) |
| Same-machine two-player play, standalone TLS guest and account servers | [Same-machine play](../../packages/tools/duo-play.ts) · [Guest server](../../packages/tools/battle-server.ts) · [Account server](../../packages/tools/registered-battle.ts) |
| Supervised game rules, rendering, and input | [Supervisor](../../packages/dedicated-host/sandbox.cpp) · [Host entry point](../../packages/dedicated-host/host.cpp) · [Map view](../../packages/dedicated-host/scene-window.hpp) |

See the package source guide for each package's main callers, configuration, and regression checks. [Source packages (简体中文)](../../packages/README.md)

## Data and process boundaries

- The original `GameUI.dll` draws the lobby, sign-in, shop, and inventory screens. The UI adapter provides the state those screens need. Both full member lists and incremental updates use the roles and seats in the server's room state. The host binds the in-game HUD to the room and player before video initialization. [Room UI adapter](../../packages/dedicated-host/client-room-ui.hpp) · [Member state tests](../../packages/master-server/test/members2012.test.ts)
- The account server shares the master service's inventory, loadout, and ledger logic. At match start it checks the active loadout group and expiration of rented items, then binds the authorized loadout to the original seat. The server records successful purchase receipts in the same transaction as the balance deduction and inventory update. Match rewards go to PostgreSQL based on participation verified by the server. [Local commerce](../../packages/master-server/test/local-commerce.test.ts) · [Account server commerce](../../packages/master-server/test/registered-commerce.test.ts) · [Two-player ledger](../../packages/master-server/src/battle-economy.ts)
- The joiners connect to the two-player service over TLS and each retain their assigned seat. When changing message frames, snapshots, or disconnect sequencing, check the Bun, C#, and native pipe endpoints together. Verify that one player can continue after the other leaves. [Session tests](../../packages/master-server/test/battle-session.test.ts) · [Joiner connection](../../packages/battle-window/BattleLink.cs) · [Native two-player state](../../packages/dedicated-host/duo-state.hpp)
- The original `mp.dll` drives bots, infection, rounds, and scoring. `client.dll` provides the player view and HUD. The supervisor runs the modules in a time-limited, single-process AppContainer with read-only assets and no network capability. It prevents child processes. When changing runtime files or callbacks, check the version-matched manifest, isolation, and shutdown order. [Host staging](../../packages/dedicated-host/stage.py) · [Host maintenance (简体中文)](../../packages/dedicated-host/README.md) · [Testing](testing.md)
