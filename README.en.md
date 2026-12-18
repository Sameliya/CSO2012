<p align="center">
  <img src=".github/banner.svg" alt="CSO 2012 Community Server for Windows" width="100%">
</p>

<p align="center">
  <a href="README.md">简体中文</a> · <strong>English</strong><br>
  <a href="https://github.com/Sameliya/CSO2012/actions/workflows/ci.yml"><img src="https://github.com/Sameliya/CSO2012/actions/workflows/ci.yml/badge.svg?branch=main" alt="Windows CI"></a>
</p>

# CSO 2012 Community Server

The goal is a complete, independently deployable replacement server for the original 2012 mainland China client of Counter-Strike Online, covering accounts, lobbies, rooms, matches, and the in-game economy.

[Play](docs/en/getting-started.md) · [Host a two-player server](docs/en/maintainers/packaging.md) · [Explore the architecture](docs/en/architecture.md)

## Server code and original game modules

| Layer | Responsibility |
| --- | --- |
| [Bun master server](packages/master-server/src/main.ts) | Handles registration and lobby connections and manages channels, rooms, and seats. Once the room is ready, the solo or two-player flow starts the match host. |
| [PostgreSQL](packages/master-server/src/database.ts) | Stores accounts, inventory, shop transactions, and end-of-match rewards. |
| [Windows runtime](packages/dedicated-host/host.cpp) | The launcher and two-player join tool provide player entry points. An isolated x86 host loads matching game modules, and the project's Direct3D 11 renderer draws maps and models. |

The original `GameUI.dll` provides the lobby, shop, and inventory UI. `client.dll` provides the player view and HUD, and `mp.dll` drives bot behavior, infection, and rounds. Connecting directly to the server and entering a map with the full original client's main EXE is still pending. Rendering through the original `hw.dll` is also pending.

## What you can play

The playable scenario today is a zombie match on “Tree of Life” (生命之树).

- **Local solo play** supports 1 to 11 bots. An account on your server gives you access to the shop, inventory, and end-of-match rewards. [Solo guide](docs/en/play/single-player.md)
- **Two players on one PC** can join the same match in separate windows.
- **Standalone two-player servers** use one-time invites. Host a guest server with no sign-in requirement or an account server with persistent accounts, loadouts, and end-of-match rewards. [Multiplayer guide](docs/en/play/multiplayer.md)

Standalone two-player servers have been tested over TLS loopback on a single Windows PC. LAN testing across two physical devices and a full account-server match at normal speed in the regular game windows remain to be verified. [Test coverage](docs/en/testing.md)

## Run from source

This repository ships only the project source and supporting files. Hosts and players must each supply a legally held copy of the matching `cso2012.zip`, which provides the original game modules, maps, models, and audio.

Use Windows 10 or 11 x64 with Windows PowerShell 5.1 and .NET Framework 4.8. Install Python 3.11 or later, Node.js and npm, the MSVC x86 build tools, the Windows 10 SDK, and the Visual C++ v14 x64 runtime. Place the archive in the repository root and run these commands there.

```powershell
python -m pip install pefile capstone
.\Start-CSO2012.cmd
```

On first launch, setup verifies the archive, prepares dependencies from the lockfiles, builds the native programs, and initializes the local database. In the launcher, select Account Registration (账号注册) to create an account on your server, then select Start Game (开始游戏). [Setup and archive guide](docs/en/getting-started.md)

Run `.\Start-Server.cmd` on its own to start the local master server. Add `-battle-account` to run a two-player account server or `-battle` to run a two-player guest server. [Server operation and configuration](docs/en/maintainers/runtime.md)

## Documentation and contributions

[Documentation index](docs/en/README.md) · [Source package index](packages/README.md) · [Contributing](CONTRIBUTING.en.md) · [Security reporting](SECURITY.md)

## License

@Sameliya's custom source-available license applies to original work the project is entitled to license. It permits use, modification, and free redistribution and allows voluntary donations when hosting a server with free access. Selling or charging to distribute covered material and charging for access are prohibited. Free redistribution requires keeping the copyright notice and including the full license. Game files, trademarks, and third-party dependencies are subject to their own terms. [License text](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.md)
