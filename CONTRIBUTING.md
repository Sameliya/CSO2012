# 贡献指南

从默认分支开工作分支，每次提交围绕一个问题。修改入口、配置或测试命令时，同步更新对应文档。目录与调用关系见[架构](docs/architecture.md)，验证范围见[测试指南](docs/testing.md)。

## 本地检查

在仓库根目录使用 [package.json](package.json) 中 `packageManager` 指定的 Bun 和 Python 3.11 或更新版本。Windows 检查另需 Windows PowerShell 5.1 和 .NET Framework 4.8。

```powershell
bun install --frozen-lockfile --ignore-scripts
bun run typecheck
bun run test
bun run test:python
bun run check:windows
```

暂存本次变更后运行 `bun run check:repo`，检查 Git 索引中的路径、文件内容和文档链接。校验源码导出时，在安装依赖和构建前使用 `bun run check:repo --export-dir <源码导出目录>`。

新增目录、入口或文档时，核对忽略规则、发布准入表与对应测试是否覆盖新增路径，并按需更新。[忽略规则](.gitignore) · [准入检查](scripts/ci/check_repository.py) · [边界测试](scripts/ci/test_repository.py)

改动 Windows 启动器或 PowerShell 时运行 Windows 检查。涉及原版模块、数据库持久化或两台设备互联时，按[测试指南](docs/testing.md)选用对应的本地验收，并在 PR 里写明运行条件和实际结果。

## 提交问题和变更

- 报告问题时请提供版本或提交号、系统版本、项目入口、预期结果和实际现象。提供日志片段前，去掉账号、凭据、本机绝对路径和可识别的网络地址。
- 提交源码或文档前，确认贡献符合[源码许可](LICENSE)，并核对[第三方说明](THIRD_PARTY_NOTICES.md)。请把游戏原文件、生成的便携包、个人配置、完整日志和数据库留在本地。
- 如涉及凭据、越权或数据泄露，请按[安全报告流程](SECURITY.md)联系维护者。
