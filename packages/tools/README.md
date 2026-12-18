# 运行与诊断工具

此包把服务层、Windows 窗口和受监督的宿主接在一起。修改运行模块的位置时，先核对调用它的启动脚本、便携包清单和其他包。账号服便携包显式列出它需要的 TypeScript 文件。[原生宿主](../dedicated-host/README.md)、[账号服打包脚本](../../scripts/battle-server-pack.ps1)

| 现象 | 从哪里追踪 |
| --- | --- |
| 单人启动或离场后无法返回房间 | 单人对局驱动、原房间和成员确认。[solo-room.ts](solo-room.ts)、[return-room.ts](return-room.ts) |
| 同机双人无法交接窗口，或一席离场时另一席挂起 | 同机准备、宿主与两个视角之间的控制及清理。[duo-room.ts](duo-room.ts)、[duo-play.ts](duo-play.ts) |
| 邀请、配对或准备阶段失败 | 先看访客或账号入口，再查邀请期限、证书指纹、座位和消息队列。[battle-server.ts](battle-server.ts)、[registered-battle.ts](registered-battle.ts)、[battle-link.ts](battle-link.ts)、[battle-session.ts](battle-session.ts) |
| 窗口已打开，商店、仓库或房间没有按预期更新 | 检查主控快照、原生手势确认和页面绘制回执。[original-commerce.ts](original-commerce.ts)、[native-directory.ts](native-directory.ts)、[original-window.ts](original-window.ts) |
| 同版文件校验失败 | 用 `python -B .\packages\launcher\prepare.py --verify-only` 核对本机原包。[准备程序](../launcher/prepare.py)、[同版文件清单](../../manifests/client-2012.json) |

## 协议和时序

- 双人会话保留邀请绑定的原座位。修改帧形状、序号或状态时，更新 Bun、C# 和原生管道的对应边界，检查每席截止时间、结束回执和一席离场后剩余席位能否继续对局。[battle-session.ts](battle-session.ts)、[BattleLink.cs](../battle-window/BattleLink.cs)、[duo-state.hpp](../dedicated-host/duo-state.hpp)
- 商店和仓库的回执与当前账号快照及原生动作相绑定。修改确认顺序时，覆盖过期快照、关闭页面、重复动作和重登后的已提交状态。[original-commerce.test.ts](test/original-commerce.test.ts)、[本机交易](../master-server/src/local-commerce.ts)、[准备阶段交易](../master-server/src/registered-commerce.ts)

## 验证

从项目根运行 `bun test packages/tools/test`，覆盖窗口动作、商店回执与账号加入。用 `bun run test:python` 检查安装准备和公开文件边界。

账号、房间和双人的 Windows 预检由运行脚本调用 `*-check.ts` 或集成入口。按测试指南选择对应模式，使用它准备的临时数据和回环地址。[测试指南](../../docs/testing.md)、[PostgreSQL 预检入口](postgres-check.ts)
