"""Regression checks for the source boundary using synthetic files and links."""

from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from scripts.ci import check_repository as gate


class SourceBoundary(unittest.TestCase):
    def test_published_paths(self):
        for name in ("docs/play/快速入门.md", "packages/dedicated-host/game-module.hpp",
                     "packages/master-server/test/room.test.ts", *gate.REQUIRED_FILES):
            self.assertTrue(gate.public_path(name), name)
            self.assertFalse(gate.public_path(name, directory=True), name)
        for name in (".github/workflows", "docs/maintainers", "docs/play", "manifests",
                     "packages/master-server/migrations", "packages/tools/test", "scripts/ci"):
            self.assertTrue(gate.public_path(name, directory=True), name)
        for name in (".git/config", "docs/play/.local/report.md", "scripts/node_modules/a.ts",
                     "packages/battle-server-pack/server.config.toml", "packages/tools/CON.ts",
                     "docs/play/a:stream.md", "packages/tools/program.exe", "docs/play/old.md.",
                     "docs/play/AGENTS.md", "docs/maintainers/secret.pem"):
            self.assertFalse(gate.public_path(name), name)

    def test_local_and_retired_paths_cannot_be_published(self):
        for name in ("assets", "docs/history", "docs/evidence", "docs/play/archive", "manifests/archive",
                     "packages/client-probe", "packages/master-server/src/experiments", "scripts/archive"):
            self.assertFalse(gate.public_path(name, directory=True), name)
        for name in (
            "assets/README.md", "assets/launcher-reference.jpg", "docs/history/runtime.md",
            "docs/evidence/client-2012.json", "docs/client-experiments.md", "docs/play/archive/run.md",
            "manifests/example.json", "manifests/archive/client-2012.json", "manifests/Client-2012.json",
            "Inspect-Original.cmd", "Test-Original.cmd", "packages/client-probe/test/framing.test.ts",
            "packages/CLIENT-PROBE/probe.cpp", "packages/dedicated-host/dedicated.hpp",
            "packages/dedicated-host/HostGuest.cs", "packages/dedicated-host/layout.cpp",
            "packages/dedicated-host/kit_audit.py", "packages/dedicated-host/test_kit_audit.py",
            "packages/tools/check_imports.py", "packages/tools/game_interface.py",
            "packages/tools/GuestFileCheck.cs", "packages/tools/inspect_install.py",
            "packages/tools/test_inspect_install.py", "packages/tools/verify_client.py",
            "scripts/client-desktop.ps1", "scripts/client-offline.ps1", "scripts/client-probe.ps1",
            "scripts/host-offline.ps1", "scripts/ui-resources.ps1",
        ):
            self.assertFalse(gate.public_path(name), name)

    def test_release_requires_its_manifest_licenses_and_entry_points(self):
        issues = []
        gate.check_files([], issues.append)
        for name in ("LICENSE", "README.md", "THIRD_PARTY_NOTICES.md", "Start-CSO2012.cmd", "Start-Server.cmd",
                     ".github/workflows/ci.yml", "scripts/ci/check-windows.ps1", "scripts/ci/test_source.py",
                     "packages/launcher/prepare.py", "scripts/client-prepare.ps1", gate.MANIFEST):
            self.assertIn(f"Missing public file {name!r}", issues)

    def test_manifest_requires_exact_bytes(self):
        issues = []
        gate.check_files([(gate.MANIFEST, b"{}\n")], issues.append)
        self.assertIn(f"The bytes of {gate.MANIFEST!r} have changed", issues)

    def test_release_content_and_case_conflicts(self):
        issues = []
        token = "gh" + "p_" + "a" * 36
        data = [
            ("docs/play/guide.md", b"\x00"),
            ("packages/tools/Helper.ts", token.encode()),
            ("packages/tools/helper.ts", b"version https://git-lfs.github.com/spec/v1"),
        ]
        gate.check_files(data, issues.append)
        output = "\n".join(issues)
        for message in ("non-text bytes", "differs only in case", "credential-like", "Git LFS pointer"):
            self.assertIn(message, output)
        self.assertNotIn(token, output)

    def test_index_checks_staged_blobs_and_rejects_nonregular_entries(self):
        first, second, third = (letter * 40 for letter in (b"a", b"b", b"c"))
        records = b"\0".join((
            b"100644 " + first + b" 0\tREADME.md",
            b"120000 " + second + b" 0\tpackages/tools/link.ts",
            b"100644 " + third + b" 0\tdocs/history/note.md",
            b"",
        ))
        body = b"# Staged content\n"
        header = first + b" blob " + str(len(body)).encode("ascii") + b"\n"
        issues = []
        with patch.object(gate, "git_output", side_effect=[b"\n", records, header, header + body + b"\n"]) as git:
            self.assertEqual(list(gate.indexed_files(Path("."), issues.append)), [("README.md", body)])
        self.assertEqual(git.call_args.kwargs["data"], first + b"\n")
        self.assertEqual(len(issues), 2)
        self.assertIn("regular Git file", issues[0])
        self.assertIn("outside the public source paths", issues[1])

    def test_export_checks_directory_and_manifest_paths(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            contents = {gate.MANIFEST: b"{}\n", "manifests/extra.json": b"{}\n", "docs/history/log.md": b"# History\n"}
            for name, data in contents.items():
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data)
            issues = []
            self.assertEqual(list(gate.exported_files(root, issues.append)), [(gate.MANIFEST, contents[gate.MANIFEST])])
        self.assertEqual(len(issues), 2)
        self.assertTrue(all("outside the public source paths" in issue for issue in issues))

    def test_markdown_references_headings_and_boundaries(self):
        source_name = "docs/play/index.md"
        target_name = "docs/play/目标 页.md"
        files = {source_name, target_name, "packages/tools/code.ts"}
        directories = {".", "docs", "docs/play", "packages", "packages/tools"}
        source = """[页面][link] ![bad](../../assets/reference.jpg)

[link]: <目标 页.md#回合--计分>

<a href="../../packages/tools/code.ts#L1">源码</a>

`[example](missing.md)`

[hidden](%2e%2e/%2e%2e/%2elocal/log.md)
"""
        target = "## 回合 &amp; 计分\n\n## 回合 &amp; 计分\n\n<a name=\"named\"></a>"
        pages = dict(zip((source_name, target_name), map(gate.Page, gate.render_markdown([source, target])), strict=True))
        problems = [gate.check_link(source_name, link, files, directories, pages) for link in pages[source_name].links]
        self.assertEqual(problems, [None, "links outside the public source paths", None,
                                    "links outside the public source paths"])
        for suffix in ("#回合--计分-1", "#named"):
            self.assertIsNone(gate.check_link(source_name, "目标%20页.md" + suffix, files, directories, pages))
        self.assertIn("missing heading", gate.check_link(source_name, "目标%20页.md#absent", files, directories, pages))
        self.assertIn("missing local target", gate.check_link(source_name, "absent.md", files, directories, pages))
