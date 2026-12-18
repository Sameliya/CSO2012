# 第三方声明

项目的[源码可用许可](LICENSE)仅适用于有权授权的原创部分。第三方组件、资源和商标适用各自的授权条款。

## JavaScript 和 TypeScript 依赖

源码提供依赖清单和 `bun.lock`，下列第三方包另行安装到 `node_modules`。版本以锁文件为准。

| 用途 | 包 | 许可 |
| --- | --- | --- |
| 主控运行 | `elysia` 1.4.32、`iconv-lite` 0.7.0 | MIT |
| 开发和类型检查 | `@types/bun` 1.4.5 | MIT |
| 编译和类型检查 | `typescript` 5.9.3 | Apache-2.0，包含 `ThirdPartyNoticeText.txt` |
| 传递依赖 | `@borewit/text-codec`、`@sinclair/typebox`、`@tokenizer/inflate`、`@tokenizer/token`、`@types/node`、`bun-types`、`cookie`、`debug`、`exact-mirror`、`fast-decode-uri-component`、`file-type`、`memoirist`、`ms`、`openapi-types`、`safer-buffer`、`strtok3`、`token-types`、`uint8array-extras`、`undici-types` | MIT |
| 传递依赖 | `ieee754` 1.2.1 | BSD-3-Clause |

各包的版权声明和完整条款见对应发行件的许可与公告。可在[根清单](package.json)、[主控清单](packages/master-server/package.json)和[Bun 锁文件](bun.lock)中核对版本。

## Windows 运行工具

以下 Windows x64 工具单独安装，其二进制及源码由上游提供。版本见[Windows 工具清单](scripts/windows-tools/package.json)和[锁文件](scripts/windows-tools/package-lock.json)。

- `@oven/bun-windows-x64` 1.4.5，Bun Windows x64 运行时。包元数据标注 MIT，运行时及其所含第三方组件适用上游发行件的许可和公告。
- `@embedded-postgres/windows-x64` 17.12.0-beta.19，包含嵌入式 PostgreSQL 运行工具。包内 `LICENSE.md` 将 Lei Nelissen 的包装代码标为 MIT，包内 `README.md` 将其二进制分发标为 Apache-2.0。PostgreSQL 本体适用 PostgreSQL License，随附的 ICU、OpenSSL 等库适用各自的条款。

## 平台和 Python 工具

- C++ 宿主使用 MSVC、C++ 标准库与 Windows SDK，并调用 Win32、Direct3D 11、XInput、WinMM 和 Winsock 等系统接口。WinForms 启动器和其他 C# 工具使用 .NET Framework 4.x 与 Windows API，脚本使用 Windows PowerShell。由用户安装或由 Windows 提供的组件适用 Microsoft 的对应条款。
- Python 工具使用 Python 标准库。原生构建另需 `pefile`（MIT）和 `capstone`（BSD-3-Clause）生成本机编译数据。解释器、标准库和上述依赖不随项目源码分发。[编译数据生成](packages/dedicated-host/game_catalog.py)

## 游戏文件与本地图片

- 2012 年国服 CSO 游戏程序、模块、地图、模型、贴图、声音、字体及其他资源由用户自行按适用授权提供。源码交付不含游戏原包或本机生成的游戏数据文件。构建使用的 `game-data.inc` 从用户自备游戏包在本机生成。游戏名称及商标的权利归各自权利人。
- 启动器可读取用户自备的参考图，使用时遵循图片本身的授权。[本地参考图说明](docs/getting-started.md#可选启动器参考图)

另行分发含第三方组件的产物时，应随附相关版权声明、许可全文和上游要求的公告，并遵守所含组件的其他适用条款。
