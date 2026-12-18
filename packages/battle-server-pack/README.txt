CSO 2012 双人账号服 · Windows x64

1. 将包解压到可写的本机短路径，例如 C:\CSO2012-Server。使用 Windows
   10 或 11 x64、普通权限的 Windows PowerShell 5.1、.NET Framework 4.8
   和 Visual C++ v14 x64 运行库（PostgreSQL 需要 VCRUNTIME140.dll）。
   保留约 3 GB 可用空间。

2. 用自己保存的同版 cso2012.zip 原包。准备本机离线工具目录，其中应有
   @oven\bun-windows-x64\bin\bun.exe（1.4.5）及
   @embedded-postgres\windows-x64\native（17.12.0-beta.19）。
   可使用已就绪工具目录的 node_modules。准备程序会先后核对本机工具和
   安装副本的 SHA-256。它核验原包的 78 个清单文件并准备本地运行目录。

   .\Prepare-Server.ps1 -Archive 'D:\原包\cso2012.zip' -ToolsDirectory 'D:\本机工具\node_modules'

3. 在此目录的 Windows 交互终端运行以下命令。默认监听本机回环随机端口。

   .\Start-Server.cmd -battle-account

   两名玩家分别使用本版账号服 Join-CSO2012.exe 和本场的专用邀请。邀请
   三分钟内有效、每条只可用一次，请私下逐人发送。玩家用此服专用账号
   注册并登录。可在准备窗口进入原版“商店”和“我的信息”，按 Esc 返回，
   备齐后点“准备”。两人都准备才进图。准备阶段可点“退出本场”离开。
   满足结算条件的玩家完整打完 13 回合可领 100 金币、60 经验和一对开箱
   材料，下次登录后可用。退出本场后可再次运行开服命令取得新邀请。终端
   内按 Ctrl+C 可停服。

4. 首次开服时在此目录的 .local\postgres 创建独立账户库。为保持账号，
   本机重新开服仍使用同一目录和 Windows 用户。原包可留在所选位置。
   整个库的备份应在停服后进行，包含两个受 Windows DPAPI 保护的凭据
   文件。另一个 Windows 用户或另一台电脑应以空目录开始。

   异常关窗后，可在此解压目录运行 .\Start-Server.cmd -stop 停止本服的库。

5. 已有私网配置可从 server.config.example.toml 复制为 server.config.toml，
   再按需填写本机私有 IPv4 和端口。数据库始终只监听回环。默认配置下，
   玩家端与服务端运行在同一台电脑。

SHA256SUMS.txt 列出包内各项的 SHA-256（清单本身除外）。ZIP 含本工程的
服务端代码、启动脚本、迁移、本地原版清单和受监督的两个自建 x86 原生
程序。玩家另取账号服玩家包并依自己的原包准备客户端。

根目录的 LICENSE 提供本项目原创部分的源码可用许可全文。
THIRD_PARTY_NOTICES.md 提供第三方声明，其中指向源码的相对链接可在完整
源码树中打开。运行依赖由使用者独立准备，请保留工具来源的许可文件。
便携服务运行使用第 2 步的 Bun 和 PostgreSQL 工具。
