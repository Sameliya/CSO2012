# 本机服务与故障定位

简体中文 / [English](../en/maintainers/runtime.md)

## 启停与配置

| 入口 | 行为 |
| --- | --- |
| `.\Start-CSO2012.cmd` | 启动日常主控和 WinForms，关闭启动器后随之停服 |
| `.\Start-Server.cmd` | 启动独立本机主控和 PostgreSQL，控制台回车停服 |
| `.\Start-CSO2012.cmd -connect` | 连接已运行的本机主控，可查看状态、注册和临时试玩 |
| `.\Start-Server.cmd -battle-account` | 独立账号服，使用与同目录日常主控相同的账户库 |
| `.\Start-Server.cmd -battle` | 一场独立访客对局，使用临时库 |
| `.\Start-Server.cmd -check` | 用动态回环端口和临时库验证本机自建服务 |

桌面默认入口、本机主控和账号双人服共用当前部署的持久库。切换入口前先停服。关闭主控后若 PostgreSQL 仍在运行，从同一项目目录用 Windows PowerShell 5.1 执行 `.\scripts\stop-local-db.ps1`。便携部署使用自己目录中的 `.\Start-Server.cmd -stop`。

将配置示例复制为 `server.config.toml` 后按需编辑。HTTP 与 2012 大厅 TCP 限本机回环，默认端口分别为 8080 和 19001。`[battle]` 控制独立双人 TLS 服务。[配置示例](../../server.config.example.toml) · [私有局域网配置](../play/multiplayer.md#私有局域网)

使用 `GET /health` 查看主控是否响应，使用 `GET /api/status` 查看注册和大厅是否就绪。例如，使用默认 HTTP 端口时可在 PowerShell 运行 `Invoke-RestMethod http://127.0.0.1:8080/api/status`。

账号、金币、经验和物品由本机 PostgreSQL 持久保存。数据库绑定回环，使用动态端口和 SCRAM。停服后备份完整数据目录和受 DPAPI 保护的凭据，恢复时使用同一 Windows 用户与机器。[数据库管理脚本](../../scripts/start-local.ps1)

## 从现象找入口

| 现象 | 首查位置 |
| --- | --- |
| 工具、编译器或原包校验失败 | 从错误报告找缺少的文件或依赖。[环境准备](../getting-started.md) · [同版清单](../../manifests/client-2012.json) · [宿主构建](../../scripts/host-build.ps1) |
| 主控已开，无法注册或进房 | 先读取 `/api/status`。[账号](../../packages/master-server/src/accounts.ts) · [大厅监听](../../packages/master-server/src/listener2012.ts) · [房间](../../packages/master-server/src/rooms.ts) |
| 双人连不上或只一席进了准备 | 核对邀请类型、时限和服务监听地址。[TLS 会话](../../packages/tools/battle-link.ts) · [账号准备](../../packages/tools/registered-battle.ts) |
| 购买、换装、开箱或结算没反映 | 重登读取持久状态。[经济事务](../../packages/master-server/src/economy.ts) · [配装有效期](../../packages/master-server/src/loadouts.ts) · [双人账本](../../packages/master-server/src/battle-economy.ts) |
| 地图、视角或 HUD 异常 | 先检查监督器的结束状态。[监督器](../../packages/dedicated-host/sandbox.cpp) · [原版 HUD](../../packages/dedicated-host/client-ui.hpp) · [地图窗口](../../packages/dedicated-host/scene-window.hpp) |

修改数据库或运行入口后，用独立目录和临时库验证。问题报告填写入口、步骤与脱敏输出。[主控维护](../../packages/master-server/README.md) · [测试指南](../testing.md) · [报告要求](../../CONTRIBUTING.md#提交问题和变更)
