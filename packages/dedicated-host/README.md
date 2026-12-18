# Windows x86 宿主

宿主和监督器是独立的自有程序。按阶段找最先失败的输出，从文件准备和监督器状态开始，再跟进具体宿主模式。[环境准备](../../docs/getting-started.md)、[本机服务与故障定位](../../docs/maintainers/runtime.md)

| 阶段 | 源码入口 |
| --- | --- |
| 核验同版资源和构建 x86 产物 | 运行文件准备、游戏目录元数据生成、MSVC x86 构建。[stage.py](stage.py)、[game_catalog.py](game_catalog.py)、[host-build.ps1](../../scripts/host-build.ps1) |
| 准备失败或进程提前退出 | 监督器核验产物，通过 AppContainer 启动宿主，再校验超时、退出码和所需结果。[sandbox.cpp](sandbox.cpp) |
| 地图加载、资源或回合事件异常 | 宿主模式分派、同版模块入口、世界和轮次回调。[host.cpp](host.cpp)、[game-module.hpp](game-module.hpp)、[game-world.hpp](game-world.hpp)、[game-round.hpp](game-round.hpp) |
| 画面、声音、输入或 HUD 异常 | 场景窗口、渲染和原版 UI 适配。[scene-window.hpp](scene-window.hpp)、[scene-d3d.hpp](scene-d3d.hpp)、[scene-audio.hpp](scene-audio.hpp)、[client-ui.hpp](client-ui.hpp) |
| 双人状态或一席离场不同步 | 原座位的状态和输入经过管道传到编排层。[duo-flow.hpp](duo-flow.hpp)、[duo-state.hpp](duo-state.hpp)、[duo-play.ts](../tools/duo-play.ts) |

## 修改时核对

- 资源来自玩家自备且通过同版清单核验的文件。生成的目录数据与编译产物属于本地构建和运行环境。变更文件集合或准备流程时，先核对清单、准备脚本和监督器的校验边界。[同版清单](../../manifests/client-2012.json)、[stage.py](stage.py)、[sandbox.cpp](sandbox.cpp)
- 宿主由监督器在只读资源、无网络能力、限时、单进程的 AppContainer 内运行。先验证初始化和正常退出，再观察回调、首帧和离场顺序。[host-check.ps1](../../scripts/host-check.ps1)、[生命周期测试](lifecycle-test.cpp)
- 调整输入、回合或 HUD 数据时，对照原生事件和 TS 消费方的座位、序号以及阶段。成功结算需要服务端收到并验证完整的结局。[原生双人状态](duo-state.hpp)、[双人会话](../tools/battle-session.ts)、[账号服结算](../master-server/src/battle-economy.ts)

## 验证

从项目根目录运行 `.\scripts\host-check.ps1 -Mode unit`。该命令构建 MSVC x86 宿主，并执行数据校验、视图输入、双人座位、交易手势和房间状态的合成测试。构建需要本地同版原始 ZIP。

- `-Mode isolation` 验证无网络能力、只读运行目录和进程约束。
- `-Mode resources` 核验场景和本地化需要的同版资源。`-Mode catalog` 另生成主服使用的地图、物品、等级和配装目录。
- `-Mode game-ui`、`-Mode game-login`、`-Mode client-ui` 和 `-Mode game-hud` 核对原版界面绘制和退出。
- `-Mode scene` 核对实际地图、移动、动作、声音、原版 HUD 和回合切换。
- `-Mode game-module`、`-Mode game-entities`、`-Mode game-bots`、`-Mode game-world`、`-Mode game-player` 和 `-Mode game-pair` 覆盖原版模块初始化、地图实体与单人和双人回归。

多人玩法和账号验证见[测试指南](../../docs/testing.md)。
