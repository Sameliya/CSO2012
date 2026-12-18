<p align="center">
  <img src=".github/banner.svg" alt="CSO 2012 Windows 自建服务端" width="100%">
</p>

<p align="center">
  <strong>简体中文</strong> · <a href="README.en.md">English</a><br>
  <a href="https://github.com/Sameliya/CSO2012/actions/workflows/ci.yml"><img src="https://github.com/Sameliya/CSO2012/actions/workflows/ci.yml/badge.svg?branch=main" alt="Windows 源码检查"></a>
</p>

# CSO 2012 自建服务端

本项目的目标是为 2012 年国服《反恐精英 Online》原版客户端提供一套可独立部署的完整替代服务端，覆盖账号、大厅、房间、对局与经济系统。

[开始游戏](docs/getting-started.md) · [部署双人服](docs/maintainers/packaging.md) · [查看架构](docs/architecture.md)

## 自建服务与原版模块

| 层 | 职责 |
| --- | --- |
| [Bun 主控](packages/master-server/src/main.ts) | 处理注册与大厅连接，管理频道、房间和席位。房间就绪后，单人或双人流程启动对局宿主。 |
| [PostgreSQL](packages/master-server/src/database.ts) | 保存账号、库存、商店交易与完局奖励。 |
| [Windows 运行层](packages/dedicated-host/host.cpp) | 启动器和双人加入器提供玩家入口，隔离的 x86 宿主加载同版游戏模块，项目的 Direct3D 11 渲染器绘制地图与模型。 |

原版 `GameUI.dll` 提供大厅、商店和仓库界面，`client.dll` 提供玩家视角和 HUD，`mp.dll` 推进 BOT 行为、感染与回合。完整原版客户端通过主 EXE 直连服务端并进入地图的流程仍待接通，原版 `hw.dll` 渲染也尚未接入。

## 当前可玩范围

目前可玩的是「生命之树」生化对局。

- **本机单人**可与 1 至 11 名 BOT 对局。本服账号支持商店、仓库与完局结算。[单人指南](docs/play/single-player.md)
- **同机双人**可在同一台电脑的两个窗口中加入同一场对局。
- **独立双人服**通过一次性邀请加入，可开免登录的访客服，或支持配装和完局结算的持久账号服。[双人指南](docs/play/multiplayer.md)

独立双人服已在 Windows 单机 TLS 回环下验证。两台实体设备的局域网联调和账号服普通窗口的常速满局仍待验收。[验证范围](docs/testing.md)

## 从源码运行

本仓库仅提供本项目源码和配套文件。房主与玩家须各自准备合法持有的同版 `cso2012.zip`，从原包读取游戏模块、地图、模型与声音。

使用 Windows 10 或 11 x64、Windows PowerShell 5.1 和 .NET Framework 4.8。准备 Python 3.11 或更新版本、Node.js 和 npm、MSVC x86、Windows 10 SDK 及 Visual C++ v14 x64 运行库。把原包放在项目根目录，再在该目录运行以下命令。

```powershell
python -m pip install pefile capstone
.\Start-CSO2012.cmd
```

首次启动会校验原包、按锁文件准备依赖、构建本机程序并初始化数据库。在启动器中点击“账号注册”创建本服账号，再点击“开始游戏”。[环境与原包准备](docs/getting-started.md)

用 `.\Start-Server.cmd` 单独启动本机主控，或加 `-battle-account` 启动双人账号服、加 `-battle` 启动双人访客服。[服务启停与配置](docs/maintainers/runtime.md)

## 文档与贡献

[文档目录](docs/README.md) · [源码包导航](packages/README.md) · [贡献指南](CONTRIBUTING.md) · [安全报告](SECURITY.md)

## 许可

@Sameliya 的自定义源码可用许可适用于项目中有权授权的原创部分，允许使用、修改、免费再分发及免费开服时接受完全自愿的捐赠，禁止销售、收费分发和付费准入。免费再分发须保留版权声明并随附许可全文。游戏文件、商标和第三方依赖适用各自条款。[许可原文](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md)
