# Contributing

[简体中文](CONTRIBUTING.md) · [Project overview](README.en.md) · [Documentation](docs/en/README.md)

Create a working branch from the default branch and keep each commit focused on one issue. Update the relevant documentation when you change an entry point, configuration, or test command. See the [architecture guide](docs/en/architecture.md) for the source layout and how components interact, and the [testing guide](docs/en/testing.md) for coverage.

## Commit messages

Use Conventional Commits in the form `type(scope): imperative summary`. The `scope` is optional. Write a short English summary that starts with an imperative verb.

- `fix(launcher): preserve the selected client path`
- `docs: clarify LAN setup`
- `test(ci): cover banner validation`

For a breaking change, add `!` after the type or scope, or describe the impact in a `BREAKING CHANGE:` footer.

## Local checks

From the repository root, use the Bun version specified by `packageManager` in [package.json](package.json) and Python 3.11 or later. The Windows checks also require Windows PowerShell 5.1 and .NET Framework 4.8.

```powershell
bun install --frozen-lockfile --ignore-scripts
bun run typecheck
bun run test
bun run test:python
bun run check:windows
```

After staging your changes, run `bun run check:repo` to check paths, file contents, and documentation links in the Git index. To validate a source export, run `bun run check:repo --export-dir <source-export-directory>` before installing dependencies or building.

When adding a directory, entry point, or document, check whether the [ignore rules](.gitignore), [repository check](scripts/ci/check_repository.py), and [boundary tests](scripts/ci/test_repository.py) cover the new path. Update them as needed.

Run the Windows checks when changing the Windows launcher or PowerShell scripts. For changes involving original client modules, database persistence, or connections between two devices, choose the relevant local checks from the [testing guide](docs/en/testing.md) and record the conditions and results in the pull request.

## Issues and pull requests

- Include the release version or commit, OS version, entry point, expected behavior, and what happened. Remove account details, credentials, local absolute paths, and identifying network addresses from log excerpts.
- Make sure source and documentation contributions comply with the [source license](LICENSE), and review the [third-party notices](THIRD_PARTY_NOTICES.md). Keep original game files, generated portable builds, personal configuration, full logs, and databases local.
- Follow the [security reporting process](SECURITY.md) for issues involving credentials, unauthorized access, or data exposure.
