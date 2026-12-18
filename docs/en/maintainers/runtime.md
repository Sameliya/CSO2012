# Local services and troubleshooting

[简体中文](../../maintainers/runtime.md) / English

## Start, stop, and configure services

| Entry point | Behavior |
| --- | --- |
| `.\Start-CSO2012.cmd` | Starts the local master service and WinForms launcher. The service shuts down when the launcher closes. |
| `.\Start-Server.cmd` | Starts the standalone local master service and PostgreSQL. Press Enter in the console to stop. |
| `.\Start-CSO2012.cmd -connect` | Connects to a running local master service for status, registration, and guest play. |
| `.\Start-Server.cmd -battle-account` | Starts a standalone two-player account server using the same account database as the local master service in that directory. |
| `.\Start-Server.cmd -battle` | Runs one standalone guest match with a temporary database. |
| `.\Start-Server.cmd -check` | Checks the local project services with dynamically assigned loopback ports and a temporary database. |

The default desktop launcher, standalone local master service, and two-player account server share the deployment's persistent database. Stop the current service before switching entry points. If PostgreSQL keeps running after the master service stops, run `.\scripts\stop-local-db.ps1` in Windows PowerShell 5.1 from the same repository root. For a portable deployment, run `.\Start-Server.cmd -stop` from its own directory.

Copy `server.config.example.toml` to `server.config.toml` and edit it as needed. HTTP and the 2012 lobby TCP listener are limited to loopback, with default ports 8080 and 19001, respectively. The `[battle]` section configures the standalone two-player TLS server. [Configuration example](../../../server.config.example.toml) · [Private LAN setup](../play/multiplayer.md#private-lan)

`GET /health` checks whether the master service responds. `GET /api/status` shows registration and lobby readiness. With the default HTTP port, run this PowerShell command to check status.

```powershell
Invoke-RestMethod http://127.0.0.1:8080/api/status
```

Local PostgreSQL stores accounts, coins, experience, and items. It binds to loopback, chooses a port dynamically, and uses SCRAM authentication. Stop the service before backing up the entire `.local\postgres` directory, including the DPAPI-protected credential files. Restore it on the same machine under the same Windows user. [Database management script](../../../scripts/start-local.ps1)

## Troubleshoot by symptom

| Symptom | Where to look first |
| --- | --- |
| Tool setup, compilation, or archive verification fails | Read the error for a missing file or dependency. [Getting started](../getting-started.md) · [2012 client file manifest](../../../manifests/client-2012.json) · [Host build](../../../scripts/host-build.ps1) |
| The master service is running and registration or room entry fails | Check `/api/status` first. [Accounts](../../../packages/master-server/src/accounts.ts) · [Lobby listener](../../../packages/master-server/src/listener2012.ts) · [Rooms](../../../packages/master-server/src/rooms.ts) |
| Players cannot connect or only one seat reaches preparation | Check the invitation type, time limit, and server listening address. [TLS session](../../../packages/tools/battle-link.ts) · [Account preparation](../../../packages/tools/registered-battle.ts) |
| A purchase, loadout change, box opening, or reward is missing | Sign in again to check the saved state. [Economy transactions](../../../packages/master-server/src/economy.ts) · [Loadout expiration](../../../packages/master-server/src/loadouts.ts) · [Two-player ledger](../../../packages/master-server/src/battle-economy.ts) |
| The map, player view, or HUD misbehaves | Check the supervisor's exit status first. [Supervisor](../../../packages/dedicated-host/sandbox.cpp) · [Original HUD](../../../packages/dedicated-host/client-ui.hpp) · [Map window](../../../packages/dedicated-host/scene-window.hpp) |

When changing the database or service entry points, test from a separate working directory with a temporary database. In bug reports, include the entry point, steps to reproduce, and redacted output. [Master service maintenance (简体中文)](../../../packages/master-server/README.md) · [Testing](../testing.md) · [Reporting guidelines](../../../CONTRIBUTING.en.md)
