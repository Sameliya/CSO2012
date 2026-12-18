# 开始使用

简体中文 / [English](en/getting-started.md)

## 准备原包和工具

1. 使用 Windows 10 或 11 x64、Windows PowerShell 5.1 和 .NET Framework 4.8。安装带 MSVC x86 的 Visual Studio Build Tools、Windows 10 SDK 及 Visual C++ v14 x64 运行库。x86 工具链用于编译宿主，x64 运行库用于 PostgreSQL。

   Windows PowerShell 5.1 的有效执行策略须允许执行已审阅的本地脚本。若执行策略阻止准备脚本启动，请运行 `Get-ExecutionPolicy -List` 查看各作用域的设置，确认有效策略的来源。策略由组织管理时，请联系管理员。
2. 安装 Python 3.11 或更新版本、Node.js 和 npm。在项目根目录安装原生构建所需的 Python 库。

   ```powershell
   python -m pip install pefile capstone
   ```

3. 将自己合法持有的同版 `cso2012.zip` 放在项目根目录，保留 ZIP 内的原始目录结构。准备程序核对文件名、字节数和 SHA-256。[文件清单](../manifests/client-2012.json)

可以先逐项核对原包内容，检查过程中保持原包与运行目录原样。

```powershell
python -B .\packages\launcher\prepare.py --verify-only
```

## 打开游戏

```powershell
.\Start-CSO2012.cmd
```

首次启动会准备同版文件、编译宿主和启动器并初始化本机数据库。缺少 Bun、PostgreSQL 或工作区依赖时，入口会按锁文件安装，需要相应包源或完整的本地缓存。可以提前从项目根运行 `powershell.exe -NoProfile -File .\scripts\check-windows.ps1 -Setup` 准备工具和运行临时数据库检查。

在启动器中选“账号注册”，创建本服专用账号，再点“开始游戏”登录并进入巨树房间。[单人操作](play/single-player.md) · [双人加入](play/multiplayer.md) · [服务端配置](maintainers/runtime.md)

## 可选启动器参考图

可以在项目根的 `assets/launcher-reference.jpg` 放一张自己有权使用的图片，至少为 1024 × 866 像素。启动器打开时读取这张本地图像，缺少图片时使用内置背景。源码检出的启动器可直接编译和自检，图片保存在本机。[Windows 源码检查](testing.md#源码检查)
