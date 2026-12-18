# CSO 2012 · Windows

在 Windows 上游玩 2012 年国服「生命之树」生化对局。项目提供自建启动器、Bun 服务端和隔离的 x86 游戏宿主。游戏模块、地图、模型和声音由玩家从自己合法持有的同版 `cso2012.zip` 提供。

- **本机单人**可与 1 至 11 名 BOT 对局。注册本服账号后可结算奖励、使用商店和仓库。[单人指南](docs/play/single-player.md)
- **同机双人**可打开两个窗口。**独立双人服**提供一次性邀请，可开访客服或支持账号、配装与结算的账号服。[双人指南](docs/play/multiplayer.md)

## 从源码运行

使用 Windows 10 或 11 x64、Windows PowerShell 5.1 和 .NET Framework 4.8。准备 Python 3.11 以上、Node.js 与 npm、MSVC x86、Windows 10 SDK 和 Visual C++ v14 x64 运行库。把同版 `cso2012.zip` 放在项目根目录，在该目录执行下面两条命令。

```powershell
python -m pip install pefile capstone
.\Start-CSO2012.cmd
```

首次运行会校验原包、准备锁定的依赖、构建本机程序并初始化账户库。在启动器中注册本服账号，再点击“开始游戏”。[环境准备](docs/getting-started.md)

原版 EXE 进图和 `hw.dll` 渲染尚未接通。双人联机在 Windows 单机 TLS 回环下验证，两台实体设备仍待联调。[验证范围](docs/testing.md)

## 开发与部署

| 要做的事 | 入口 |
| --- | --- |
| 找到客户端、服务端或宿主源码 | [源码包导航](packages/README.md) · [架构](docs/architecture.md) |
| 运行源码检查或提交改动 | [测试指南](docs/testing.md) · [贡献指南](CONTRIBUTING.md) |
| 配置服务或构建便携包 | [本机服务](docs/maintainers/runtime.md) · [打包与部署](docs/maintainers/packaging.md) |
| 查找玩家与维护文档 | [文档目录](docs/README.md) |

项目原创且有权授权的部分采用 @Sameliya 的自定义源码可用许可，允许修改、自用、免费分享及免费开服收取自愿捐赠，禁止出售源码或成品及付费准入。游戏和第三方依赖适用各自条款。[项目许可](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md) · [安全报告](SECURITY.md)
