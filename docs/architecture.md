# 架构与代码导航

简体中文 / [English](en/architecture.md)

客户端和服务端的 CMD 入口由 PowerShell 准备环境并启动。Bun 管理会话、房间和账本。Windows x86 宿主调用同版游戏模块，用 Direct3D 11 绘制地图和模型。[客户端入口](../Start-CSO2012.cmd) · [服务端入口](../Start-Server.cmd) · [启动编排](../scripts/open-reunion.ps1)

```mermaid
flowchart LR
    Launcher["本机 WinForms"] --> Core["Bun 主控"]
    Join["双人加入器"] -->|"TLS"| Battle["双人服务"]
    Core --> Logic["账号、规则与账本"]
    Battle --> Logic
    Logic --> Store["PostgreSQL"]
    Core -->|"私有管道"| Supervisor["x86 监督器"]
    Battle -->|"私有管道"| Supervisor
    Join -->|"私有管道"| Supervisor
    Supervisor --> Native["AppContainer 内的 x86 宿主"]
    Files["经校验的 2012 资源"] -->|"只读"| Native
```

## 源码入口

| 分工 | 入口 |
| --- | --- |
| 客户端窗口、同版文件准备和邀请加入 | [启动器](../packages/launcher/Launcher.cs) · [文件校验](../packages/launcher/prepare.py) · [游戏登录](../packages/game-window/GameSignIn.cs) · [加入器](../packages/battle-window/JoinWindow.cs) |
| 本机主控、大厅、房间和单人对局 | [主控入口](../packages/master-server/src/main.ts) · [大厅 TCP](../packages/master-server/src/listener2012.ts) · [房间](../packages/master-server/src/rooms.ts) · [单人对局](../packages/master-server/src/local-play.ts) |
| 同机双人窗口、TLS 访客服和账号服 | [同机双人](../packages/tools/duo-play.ts) · [访客服](../packages/tools/battle-server.ts) · [账号服](../packages/tools/registered-battle.ts) |
| 受监督的游戏规则、画面和输入 | [监督器](../packages/dedicated-host/sandbox.cpp) · [宿主入口](../packages/dedicated-host/host.cpp) · [地图视图](../packages/dedicated-host/scene-window.hpp) |

每个包的主要调用方、配置和回归入口见[源码包导航](../packages/README.md)。

## 数据与进程边界

- 原版 `GameUI.dll` 绘制大厅、登录、商店与仓库，界面适配层接收所需的状态。成员整表和增量更新都以服务端房间的角色与座位为准。战斗 HUD 在视频初始化前绑定房间和玩家。[房间适配](../packages/dedicated-host/client-room-ui.hpp) · [成员状态测试](../packages/master-server/test/members2012.test.ts)
- 账号服复用主控的库存、配装和账本。开局时检查活动组和租期，将授权绑定到原座位。交易成功回执与扣款和库存变更在同一事务中记录。完局奖励依据服务端校验的参与状态记入 PostgreSQL。[本机交易](../packages/master-server/test/local-commerce.test.ts) · [账号服交易](../packages/master-server/test/registered-commerce.test.ts) · [双人账本](../packages/master-server/src/battle-economy.ts)
- 双人会话通过 TLS 连接加入器，各自保留原座位。修改帧、快照或离场时序时，同步核对 Bun、C# 和原生管道，并验证一席离场后的继续对局。[会话测试](../packages/master-server/test/battle-session.test.ts) · [加入器连接](../packages/battle-window/BattleLink.cs) · [原生双人状态](../packages/dedicated-host/duo-state.hpp)
- 原版 `mp.dll` 推进 BOT、感染、回合和计分，`client.dll` 提供玩家视角与 HUD。监督器将游戏模块放在资源只读、无网络、限时的单进程 AppContainer 中运行，并禁止子进程。修改运行文件或回调时，复核同版清单、隔离与退出时序。[宿主准备](../packages/dedicated-host/stage.py) · [宿主维护](../packages/dedicated-host/README.md) · [测试指南](testing.md)
