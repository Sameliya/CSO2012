# Testing

[简体中文](../testing.md) / English

## Source checks

Run these commands from the repository root with the Bun version pinned in `packageManager` (1.4.5) and Python 3.11 or later. The Windows checks also need Windows PowerShell 5.1 and .NET Framework 4.8. [Workspace dependencies](../../package.json)

```powershell
bun install --frozen-lockfile --ignore-scripts
bun run typecheck
bun run test
bun run test:python
bun run check:windows
```

The TypeScript tests cover the lobby, rooms, two-player sessions, commerce, and match rewards. The Python tests verify client preparation and the public source boundary. The Windows check parses PowerShell scripts, compiles the launcher and sign-in windows, and checks their controls. To check just the launcher, run `powershell.exe -NoProfile -File .\scripts\launcher-build.ps1 -Check`.

After staging your changes, run `bun run check:repo` to check source paths, the exact manifest bytes, and Markdown links in the Git index. From the root of a standalone source export, run `bun run check:repo --export-dir .` before installing dependencies or building. [Source check workflow](../../.github/workflows/ci.yml)

## Windows integration checks

`.\Start-Server.cmd -check` uses temporary PostgreSQL and loopback addresses to check services, registration, commerce, rooms, and WinForms. The original-module checks below additionally need a version-matched original archive and the build environment. Run them from a separate working directory in Windows PowerShell 5.1. The supervisor loads the original modules. [Getting started](getting-started.md) · [Host build](../../scripts/host-build.ps1)

| Command | What it checks |
| --- | --- |
| `.\Start-Server.cmd -native-check` | Lobby server selection, channels, rooms, ready state, bots, and original module isolation |
| `.\Start-CSO2012.cmd -check-account` | Single-player registration, all 13 rounds, final rewards, and canceling or confirming a box opening |
| `.\scripts\check-windows.ps1 -AccountEquipmentCheck` | Single-player Desert Eagle purchase, equipping, rental expiration, and fallback to the permanent USP. Build the host first. |
| `.\Start-CSO2012.cmd -view -check` | Map view, movement, firing, reloading, and infection |
| `.\Start-CSO2012.cmd -duo -check` | Two views on one PC, both players finishing, and one player leaving |
| `.\Start-Server.cmd -battle -check` | Guest invitations, disconnecting, the remaining player continuing, and zero rewards |
| `.\Start-Server.cmd -battle-account -check` | Account sign-in, loadouts, match rewards, leaving, and the ledger |
| `.\scripts\check-windows.ps1 -BattleStore -BattlePlayerOne .\out\player-one -BattlePlayerTwo .\out\player-two` | Shop access over TLS, confirmations and cancellations, box opening, and persistence with two prepared portable joiners. Build the host first and use the paths to your prepared player directories. |
| `.\scripts\host-check.ps1 -Mode isolation` and `.\scripts\host-check.ps1 -Mode scene` | AppContainer isolation and regression checks for the live scene, input, HUD, and rounds |

For other native regression modes and their source entry points, see the host verification guide. When reporting results, record the operating system, the command, whether you used the regular interactive windows, whether you accelerated the game clock, and what happened. [Host verification (简体中文)](../../packages/dedicated-host/README.md#验证)

## Validated scope

- The normal single-player window flow covers registration, starting and finishing a match, rewards, and returning to the room. Separate preflight checks cover changing equipment, rental expiration, and box opening.
- The normal two-player account server flow over TLS loopback on one Windows machine covers registration and sign-in, the shop and inventory, readying up, the first round, leaving, and signing in again after a restart. Accelerated preflight checks cover full match settlement, both seats' loadouts, and transaction persistence.
- The two-player guest server over TLS loopback on one Windows machine covers entry, one player leaving, the other player finishing, and zero rewards.

LAN play across two physical devices and a full account match at normal speed in the regular windows still need validation. Map entry through the original EXE and rendering through `hw.dll` are still pending. [Two-player matches](play/multiplayer.md)
