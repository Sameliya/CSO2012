# 测试指南

简体中文 / [English](en/testing.md)

## 源码检查

在项目根目录使用 `packageManager` 指定的 Bun 与 Python 3.11 或更新版本。Windows 检查需要 Windows PowerShell 5.1 与 .NET Framework 4.8。[依赖清单](../package.json)

```powershell
bun install --frozen-lockfile --ignore-scripts
bun run typecheck
bun run test
bun run test:python
bun run check:windows
```

TypeScript 检查覆盖大厅、房间、双人会话、交易与结算。Python 测试校验安装准备与公开文件边界。Windows 检查解析 PowerShell 脚本，编译启动器和登录窗口并自检控件。只复查启动器时可运行 `powershell.exe -NoProfile -File .\scripts\launcher-build.ps1 -Check`。

提交前运行 `bun run check:repo`，核对 Git 索引的源码范围、清单字节和 Markdown 链接。检验独立源码导出时运行 `bun run check:repo --export-dir <源码导出目录>`。[源码检查工作流](../.github/workflows/ci.yml)

## Windows 集成验证

`.\Start-Server.cmd -check` 使用临时 PostgreSQL 和回环地址检查服务、注册、交易、房间和 WinForms。下表的原版模块检查另需同版原包和构建环境。请在独立工作目录和 Windows PowerShell 5.1 中运行，原版模块通过监督器加载。[环境准备](getting-started.md) · [宿主构建](../scripts/host-build.ps1)

| 命令 | 建议用于确认 |
| --- | --- |
| `.\Start-Server.cmd -native-check` | 大厅选服、频道、房间、准备状态、BOT 和原版模块隔离 |
| `.\Start-CSO2012.cmd -check-account` | 单人注册、13 回合、完局结算、取消和确认开箱 |
| `.\scripts\check-windows.ps1 -AccountEquipmentCheck` | 单人沙鹰购买、换装、租期与装备回退。先运行宿主构建 |
| `.\Start-CSO2012.cmd -view -check` | 地图视角、移动、击发、换弹和感染 |
| `.\Start-CSO2012.cmd -duo -check` | 同机双视角、双席完局和一人离场 |
| `.\Start-Server.cmd -battle -check` | 访客邀请、断线、留场和无奖励 |
| `.\Start-Server.cmd -battle-account -check` | 账号入场、配装、完局奖励、离场和账本 |
| `.\scripts\check-windows.ps1 -BattleStore -BattlePlayerOne <目录一> -BattlePlayerTwo <目录二>` | 两套已准备的便携加入器经 TLS 验证商店、确认与取消、开箱和持久化。先在 Windows PowerShell 5.1 运行宿主构建 |
| `.\scripts\host-check.ps1 -Mode isolation` 与 `-Mode scene` | AppContainer 隔离及实际场景、输入、HUD 和回合的回归检查 |

原生回归的其余模式和对应源码见[宿主验证](../packages/dedicated-host/README.md#验证)。记录操作系统、命令、是否打开普通窗口、是否加速游戏时钟，以及观察到的结果。

## 已验证范围

- 单人普通窗口覆盖注册、开局、完局、结算与回房。独立预检覆盖换装、租期与开箱。
- 双人账号服普通入口在单机 TLS 回环覆盖注册登录、商店、仓库、准备、首轮、退出和重启重登。完整结算、两席配装和交易持久化已在加速预检中验证。
- 双人访客服在单机回环验证进场、一席离场、留场者完赛和无奖励。

两台实体设备的局域网联调和账号服普通窗口的常速满局仍待验收。原版 EXE 进图与 `hw.dll` 渲染尚未接通。[双人操作](play/multiplayer.md)
