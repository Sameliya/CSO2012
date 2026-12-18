# 便携打包与部署

简体中文 / [English](../en/maintainers/packaging.md)

## 从源码打包

备齐同版原包和编译工具，在项目根目录用 Windows PowerShell 5.1 运行。为每个 ZIP 选择新的输出目录。[环境准备](../getting-started.md)

```powershell
New-Item -ItemType Directory -Force -Path .\out | Out-Null
.\scripts\battle-build.ps1 -Account -OutputDirectory .\out\account-player
.\scripts\battle-build.ps1 -OutputDirectory .\out\guest-player
.\scripts\battle-server-pack.ps1 -OutputDirectory .\out\account-server
```

`CSO2012-Player.zip` 随附 `Join-CSO2012.exe` 和玩家说明。每种玩法使用相应的包与邀请。[玩家包脚本](../../scripts/battle-build.ps1)

`CSO2012-Server.zip` 随附服务入口、准备程序、运行时校验器、必要源码和迁移，以及本次构建的自有宿主程序。游戏原版内容由玩家和房主分别准备。[账号服脚本](../../scripts/battle-server-pack.ps1)

各 ZIP 包含 `LICENSE` 和 `THIRD_PARTY_NOTICES.md` 全文。包内 `SHA256SUMS.txt` 列出其余各文件的摘要。第三方声明中的源码链接在完整源码树中打开。

## 核对版本和摘要

交付时记录源码版本和每个 ZIP 的 SHA-256。先核对 ZIP 摘要，再核对包内文件。从项目根目录运行以下命令可检查账号玩家包和账号服务器包的 ZIP 摘要，并验证玩家包的目录与内部摘要。

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath .\out\account-player\CSO2012-Player.zip, .\out\account-server\CSO2012-Server.zip
.\scripts\battle-player-check.ps1 -PackageOnly -PlayerZip .\out\account-player\CSO2012-Player.zip
```

在服务器包的解压目录可用以下命令核对全部内部摘要。

```powershell
foreach ($line in Get-Content -LiteralPath .\SHA256SUMS.txt) {
    if ($line -cnotmatch '^([0-9a-f]{64})  (.+)$') { throw "Invalid checksum line: $line" }
    $expected, $path = $Matches[1], $Matches[2]
    $actual = (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash
    if ($actual -ne $expected) { throw "SHA-256 mismatch: $path" }
}
```

## 准备便携服务

房主使用 Windows 10 或 11 x64、Windows PowerShell 5.1、.NET Framework 4.8、Visual C++ v14 x64 运行库。选短而可写的本机目录，便于使用原版模块的 Win32 ANSI 路径。保留约 3 GB 额外空间。

Windows PowerShell 5.1 的有效执行策略须允许执行已审阅的本地脚本。若执行策略阻止准备脚本启动，请运行 `Get-ExecutionPolicy -List` 查看各作用域的设置，确认有效策略的来源。策略由组织管理时，请联系管理员。

1. 解压服务器包，准备自己持有的同版 `cso2012.zip`。
2. 准备离线工具目录，包含 `@oven\bun-windows-x64\bin\bun.exe` 和 `@embedded-postgres\windows-x64\native`，保留依赖附带的许可和公告。在源码目录运行 `npm.cmd ci --prefix scripts/windows-tools --ignore-scripts --no-audit --no-fund` 可按锁文件安装到 `scripts\windows-tools\node_modules`。[Windows 工具锁文件](../../scripts/windows-tools/package-lock.json)
3. 在服务器包的解压目录运行准备脚本，将两个参数改为本机现有文件和目录。脚本会复核所选原包的运行文件、内嵌的自建程序和工具。

   ```powershell
   .\Prepare-Server.ps1 -Archive ..\cso2012.zip -ToolsDirectory ..\offline-tools
   ```

4. 执行 `.\Start-Server.cmd -battle-account`。用两套匹配的便携加入器验证入场、准备和退出。重启时使用同一个解压目录和 Windows 用户。控制台中按 Ctrl+C 停服，异常退出后可从同一个解压目录运行 `.\Start-Server.cmd -stop` 停止本服的数据库。[双人操作](../play/multiplayer.md)

部署时使用准备好的 Bun 和 PostgreSQL。编译器、Python、Node.js 和 npm 用于源码构建或工具准备。[随包部署说明](../../packages/battle-server-pack/README.txt) · [随包玩家说明](../../packages/battle-window/README-Player.txt) · [测试指南](../testing.md)
