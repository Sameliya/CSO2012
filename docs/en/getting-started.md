# Getting started

[简体中文](../getting-started.md) / English

## Prepare the original archive and tools

1. Use Windows 10 or 11 x64, Windows PowerShell 5.1, and .NET Framework 4.8. Install Visual Studio Build Tools with MSVC x86 support, the Windows 10 SDK, and the Visual C++ v14 x64 runtime. The x86 toolchain builds the native host. The x64 runtime is for PostgreSQL.

   Your effective Windows PowerShell 5.1 execution policy must allow reviewed local scripts to run. If the policy blocks a preparation script, run `Get-ExecutionPolicy -List` to see which scope controls it. Contact your administrator if your organization manages the policy.
2. Install Python 3.11 or later, Node.js, and npm. Run the following command from the repository root to install the Python libraries used by the native build.

   ```powershell
   python -m pip install pefile capstone
   ```

3. Place a legally obtained, version-matched `cso2012.zip` from the 2012 mainland China release of Counter-Strike Online (CSO) in the repository root. Keep the original directory structure inside the ZIP. The preparation tool checks file names, sizes, and SHA-256 digests. [2012 client file manifest](../../manifests/client-2012.json)

To verify the original ZIP in place, run this command from the repository root.

```powershell
python -B .\packages\launcher\prepare.py --verify-only
```

## Launch the game

Run this command from the repository root.

```powershell
.\Start-CSO2012.cmd
```

The first run prepares the matching client files, builds the native host and launcher, and initializes the local database. If Bun, PostgreSQL, or workspace dependencies are missing, startup installs the locked versions using the relevant package sources or a complete local cache. To prepare the tools and run temporary database checks ahead of time, use this command.

```powershell
powershell.exe -NoProfile -File .\scripts\check-windows.ps1 -Setup
```

In the launcher, select **账号注册** (Register) and create an account for this server. Then select **开始游戏** (Start Game), sign in, and enter the **巨树** room for Tree of Life (生命之树). [Local single-player](play/single-player.md) · [Two-player matches](play/multiplayer.md) · [Server configuration](maintainers/runtime.md)

## Optional launcher image

You can place an image you have permission to use at `assets/launcher-reference.jpg` in the repository root. It must be at least 1024 × 866 pixels. The launcher reads that local image at startup and uses its built-in background if the file is missing. The launcher builds and passes its self-check from a source checkout using the built-in background. [Windows source checks](testing.md#source-checks)
