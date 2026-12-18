# Build and deploy portable packages

[简体中文](../../maintainers/packaging.md) / English

## Build from source

Prepare a version-matched original archive and the build toolchain. Run these commands from the repository root in Windows PowerShell 5.1. Use a new output directory for each ZIP. [Getting started](../getting-started.md)

```powershell
New-Item -ItemType Directory -Force -Path .\out | Out-Null
.\scripts\battle-build.ps1 -Account -OutputDirectory .\out\account-player
.\scripts\battle-build.ps1 -OutputDirectory .\out\guest-player
.\scripts\battle-server-pack.ps1 -OutputDirectory .\out\account-server
```

`CSO2012-Player.zip` contains `Join-CSO2012.exe` and instructions for players. Use the player package and invitation for the same game mode. [Player package script](../../../scripts/battle-build.ps1)

`CSO2012-Server.zip` contains the server entry point, preparation script, runtime verifier, required source and migrations, and the project-built native programs. Players and hosts each prepare their own original game files. [Account server packaging script](../../../scripts/battle-server-pack.ps1)

Each ZIP includes the full license and third-party notices. Its `SHA256SUMS.txt` lists the SHA-256 digest of every other file in the ZIP. Relative source links in the notices resolve in the full source tree. [License](../../../LICENSE) · [Third-party notices](../../../THIRD_PARTY_NOTICES.md)

## Verify the version and checksums

When handing off the packages, record the source revision and each ZIP's SHA-256. Compare each ZIP hash with the published value before checking the files inside. From the repository root, print the hashes of the account player and server ZIPs, then verify the account player package layout and internal checksums.

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath .\out\account-player\CSO2012-Player.zip, .\out\account-server\CSO2012-Server.zip
.\scripts\battle-player-check.ps1 -PackageOnly -PlayerZip .\out\account-player\CSO2012-Player.zip
```

To verify all internal checksums for the server package, run this from its extracted directory.

```powershell
foreach ($line in Get-Content -LiteralPath .\SHA256SUMS.txt) {
    if ($line -cnotmatch '^([0-9a-f]{64})  (.+)$') { throw "Invalid checksum line: $line" }
    $expected, $path = $Matches[1], $Matches[2]
    $actual = (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash
    if ($actual -ne $expected) { throw "SHA-256 mismatch: $path" }
}
```

## Prepare a portable server

Use Windows 10 or 11 x64, Windows PowerShell 5.1, .NET Framework 4.8, and the Visual C++ v14 x64 runtime. Choose a short, writable local directory for the original modules' Win32 ANSI paths. Allow about 3 GB of extra disk space.

Your effective Windows PowerShell 5.1 execution policy must allow reviewed local scripts to run. If the policy blocks a preparation script, run `Get-ExecutionPolicy -List` to see which scope controls it. Contact your administrator if your organization manages the policy.

1. Extract the server package and get your own legally obtained, version-matched `cso2012.zip` ready.
2. Prepare an offline tools directory containing `@oven\bun-windows-x64\bin\bun.exe` (Bun 1.4.5) and `@embedded-postgres\windows-x64\native` (PostgreSQL 17.12.0-beta.19). Keep the licenses and notices shipped with the dependencies. To install from the lockfile into `scripts\windows-tools\node_modules`, run the following from the repository root. [Windows tools lockfile](../../../scripts/windows-tools/package-lock.json)

   ```powershell
   npm.cmd ci --prefix scripts/windows-tools --ignore-scripts --no-audit --no-fund
   ```

3. From the extracted server directory, run the preparation script, using paths to the ZIP and tools directory on your machine. The script verifies the required files from the original archive, the bundled native programs, and the runtime tools.

   ```powershell
   .\Prepare-Server.ps1 -Archive ..\cso2012.zip -ToolsDirectory ..\offline-tools
   ```

4. Run `.\Start-Server.cmd -battle-account` from the extracted directory. Use two matching portable joiners to check joining, readying up, and leaving. Restart with the same directory and Windows user to keep the accounts. Press Ctrl+C in the console to stop the server. After an unexpected exit, run `.\Start-Server.cmd -stop` from the same extracted directory to stop its database. [Two-player matches](../play/multiplayer.md)

The portable server runs with the prepared Bun and PostgreSQL tools. The compiler, Python, Node.js, and npm are used for source builds or tool preparation. [Bundled server instructions (简体中文)](../../../packages/battle-server-pack/README.txt) · [Bundled player instructions (简体中文)](../../../packages/battle-window/README-Player.txt) · [Testing](../testing.md)
