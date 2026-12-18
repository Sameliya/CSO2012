# CSO 2012 · 自建服务端

本项目的目标是为 2012 年国服《反恐精英 Online》的原版客户端提供一套可独立部署的完整替代服务端，覆盖账号、大厅、房间、对局与经济系统。

## 当前实现

Bun 主控启动注册接口与大厅监听，大厅维护频道、房间和席位。[主控入口](packages/master-server/src/main.ts) · [大厅监听](packages/master-server/src/listener2012.ts) · [房间管理](packages/master-server/src/rooms.ts)

房间就绪后，单人流程或双人服务启动对局宿主。[单人对局](packages/master-server/src/local-play.ts) · [双人账号服](packages/tools/registered-battle.ts)

账号、库存、商店交易与完局奖励保存在 PostgreSQL。[账号](packages/master-server/src/accounts.ts) · [交易与结算](packages/master-server/src/economy.ts) · [数据库](packages/master-server/src/database.ts)

Windows 封装由启动器、双人加入器和隔离的 x86 宿主组成。宿主调用原版 `GameUI.dll` 提供大厅和商店界面，调用 `client.dll` 提供视角和 HUD，并由 `mp.dll` 推进 BOT 行为与回合。地图和模型由项目的 Direct3D 11 渲染器绘制。原版 EXE 直连进图和 `hw.dll` 渲染尚未接通。[宿主入口](packages/dedicated-host/host.cpp) · [场景渲染](packages/dedicated-host/scene-d3d.hpp)

房主和玩家均需自备合法持有的同版 `cso2012.zip`，游戏模块、地图、模型和声音取自原包。

## 当前可玩范围

目前可玩场景为「生命之树」生化对局。

- **本机单人**可与 1 至 11 名 BOT 对局。注册本服账号后可结算奖励、使用商店和仓库。[单人指南](docs/play/single-player.md)
- **同机双人**可打开两个窗口。**独立双人服**提供一次性邀请，可开访客服或支持账号、配装与结算的账号服。[双人指南](docs/play/multiplayer.md)

独立双人服已在 Windows 单机 TLS 回环下验证。[验证范围](docs/testing.md)

## 从源码运行

使用 Windows 10 或 11 x64、Windows PowerShell 5.1 和 .NET Framework 4.8。准备 Python 3.11 以上、Node.js 与 npm、MSVC x86、Windows 10 SDK 和 Visual C++ v14 x64 运行库。把同版 `cso2012.zip` 放在项目根目录，在该目录执行下面两条命令。

```powershell
python -m pip install pefile capstone
.\Start-CSO2012.cmd
```

首次运行会校验原包、准备锁定的依赖、构建本机程序并初始化账户库。在启动器中注册本服账号，再点击“开始游戏”。[环境准备](docs/getting-started.md)

单独启动本机主控可运行 `.\Start-Server.cmd`。独立双人服用 `.\Start-Server.cmd -battle-account` 启动账号服，或用 `.\Start-Server.cmd -battle` 启动访客服。

## 开发与部署

| 要做的事 | 入口 |
| --- | --- |
| 找到客户端、服务端或宿主源码 | [源码包导航](packages/README.md) · [架构](docs/architecture.md) |
| 运行源码检查或提交改动 | [测试指南](docs/testing.md) · [贡献指南](CONTRIBUTING.md) |
| 配置服务或构建便携包 | [本机服务](docs/maintainers/runtime.md) · [打包与部署](docs/maintainers/packaging.md) |
| 查找玩家与维护文档 | [文档目录](docs/README.md) |

项目原创且有权授权的部分采用 @Sameliya 的自定义源码可用许可，允许修改、自用、免费分享及免费开服收取自愿捐赠，禁止出售源码或成品及付费准入。游戏和第三方依赖适用各自条款。[项目许可](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md) · [安全报告](SECURITY.md)
