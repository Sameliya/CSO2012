# 源码包导航

从要修改的入口找到负责的包。进程关系与跨包数据流见[架构与代码导航](../docs/architecture.md)。

| 要找的代码 | 维护入口 |
| --- | --- |
| Bun 主控、大厅、房间、配装与账本 | [主控服务](master-server/README.md) |
| 单人及双人运行编排、原版窗口交互、开发验证 | [运行与诊断工具](tools/README.md) |
| x86 监督器、原版回调、场景与 HUD | [原生宿主](dedicated-host/README.md) |
| 大厅帧解析和回归 | [framing.ts](master-server/src/framing.ts)、[帧测试](master-server/test/framing.test.ts) |
| 主启动器、同版文件准备与控件自检 | [Launcher.cs](launcher/Launcher.cs)、[prepare.py](launcher/prepare.py)、[Checks.cs](launcher/Checks.cs) |
| 本服游戏登录、双人加入和准备 | [GameSignIn.cs](game-window/GameSignIn.cs)、[JoinWindow.cs](battle-window/JoinWindow.cs) |
| 便携账号服的 PowerShell 和 Bun 入口 | [Run-Server.ps1](battle-server-pack/Run-Server.ps1)、[account-server.ts](battle-server-pack/account-server.ts) |

TypeScript 源码测试放在所属包的 `test/` 下。从项目根运行 `bun run typecheck` 和 `bun run test`。需 Windows 宿主、同版原始资源或临时数据库的验证见[测试指南](../docs/testing.md)。
