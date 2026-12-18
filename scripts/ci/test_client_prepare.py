"""Check the client preparation entry point with local synthetic ZIPs."""

from contextlib import redirect_stdout
import hashlib
import io
import json
import os
from pathlib import Path
import stat
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from zipfile import BadZipFile, ZIP_DEFLATED, ZipFile, ZipInfo

from packages.launcher import prepare


class ClientPreparation(unittest.TestCase):
    first = "Bin/client.exe"
    last = "Data/client.nar"

    def setUp(self):
        self.root = Path(self.enterContext(TemporaryDirectory()))
        self.parent = self.root / ".local" / "client"
        self.target = self.parent / prepare.CLIENT
        self.archive = self.root / "cso2012.zip"
        self.manifest_path = self.root / "client-2012.json"
        self.enterContext(patch.multiple(prepare, ARCHIVE=self.archive, MANIFEST=self.manifest_path, PARENT=self.parent))
        self.files = {self.first: b"synthetic client"}
        self.files.update({f"Data/file-{index:02}.txt": b"" for index in range(77)})
        self.files[self.last] = b"synthetic data" * 80000
        self.manifest = {
            name: {"size": len(content), "sha256": hashlib.sha256(content).hexdigest()}
            for name, content in self.files.items()
        }
        self.save_manifest(self.manifest)

    def save_manifest(self, entries):
        self.manifest_path.write_text(json.dumps(entries), encoding="utf-8")

    def save_archive(self, files=None, extra=()):
        with ZipFile(self.archive, "w", compression=ZIP_DEFLATED) as archive:
            archive.writestr(prepare.PREFIX, b"")
            archive.writestr("cso2012/readme.txt", b"Outside the client directory")
            for name, content in (self.files if files is None else files).items():
                archive.writestr(prepare.PREFIX + name, content)
            for entry, content in extra:
                archive.writestr(entry, content)

    def assert_no_installation(self):
        self.assertFalse(self.target.exists())
        if self.parent.is_dir():
            self.assertEqual(list(self.parent.iterdir()), [])

    def test_verify_only_checks_zip_without_writing_directories(self):
        self.save_archive()
        output = io.StringIO()
        with patch("sys.argv", ["prepare.py", "--verify-only", str(self.archive)]), redirect_stdout(output):
            prepare.main()
        self.assertIn("79 files verified by SHA-256", output.getvalue())
        self.assertFalse(self.parent.parent.exists())

    def test_prepare_installs_exact_bytes_and_reuses_a_verified_copy(self):
        self.save_archive()
        self.assertEqual(prepare.prepare(), self.target)
        extracted = {path.relative_to(self.target).as_posix(): path.read_bytes()
                     for path in self.target.rglob("*") if path.is_file()}
        self.assertEqual(extracted, self.files)
        with patch.object(prepare, "ARCHIVE", self.root / "missing.zip"):
            self.assertEqual(prepare.prepare(), self.target)
        self.assertEqual(list(self.parent.iterdir()), [self.target])

    def test_prepare_preserves_existing_file_with_wrong_hash(self):
        self.save_archive()
        installed = prepare.prepare() / self.first
        changed = b"x" * len(self.files[self.first])
        installed.write_bytes(changed)
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            prepare.prepare()
        self.assertEqual(installed.read_bytes(), changed)

    def test_prepare_rejects_unexpected_files_and_leaves_them_untouched(self):
        self.save_archive()
        extra = prepare.prepare() / "Bin" / "unexpected.dll"
        extra.write_bytes(b"synthetic extra")
        with self.assertRaisesRegex(ValueError, "Unexpected file in clean baseline"):
            prepare.prepare()
        self.assertEqual(extra.read_bytes(), b"synthetic extra")

    def test_prepare_rejects_hardlinked_installation_files(self):
        self.save_archive()
        installed = prepare.prepare() / self.first
        other = self.root / "outside.txt"
        os.link(installed, other)
        with self.assertRaisesRegex(ValueError, "Expected a plain file"):
            prepare.prepare()
        self.assertEqual(other.read_bytes(), self.files[self.first])

    def test_prepare_rejects_a_regular_file_in_place_of_a_directory(self):
        self.parent.mkdir(parents=True)
        self.target.write_bytes(b"existing target")
        with self.assertRaisesRegex(ValueError, "Expected a plain directory"):
            prepare.prepare()
        self.assertEqual(self.target.read_bytes(), b"existing target")

    def test_archive_must_include_each_manifest_file_once(self):
        self.save_archive({name: data for name, data in self.files.items() if name != self.first})
        with self.assertRaisesRegex(ValueError, "missing manifest files"):
            prepare.prepare()
        self.assert_no_installation()

        with self.assertWarnsRegex(UserWarning, "Duplicate name"):
            self.save_archive(extra=[(prepare.PREFIX + self.first, self.files[self.first])])
        with self.assertRaisesRegex(ValueError, "duplicate archive file"):
            prepare.prepare()
        self.assert_no_installation()

    def test_archive_rejects_extra_alias_and_traversal_names(self):
        for name in ("Bin/unexpected.dll", "BIN/client.exe", "../../outside.txt"):
            with self.subTest(name=name):
                self.save_archive(extra=[(prepare.PREFIX + name, b"synthetic extra")])
                with self.assertRaisesRegex(ValueError, "Unexpected or duplicate archive file"):
                    prepare.prepare()
                self.assert_no_installation()
                self.assertFalse((self.parent / "outside.txt").exists())

    def test_archive_rejects_symlink_and_reparse_member_types(self):
        for system, attributes in ((3, (stat.S_IFLNK | 0o777) << 16),
                                   (0, stat.FILE_ATTRIBUTE_REPARSE_POINT)):
            with self.subTest(system=system):
                entry = ZipInfo(prepare.PREFIX + self.first)
                entry.create_system = system
                entry.external_attr = attributes
                self.save_archive({name: data for name, data in self.files.items() if name != self.first},
                                  extra=[(entry, self.files[self.first])])
                with self.assertRaisesRegex(ValueError, "Expected a plain archive file"):
                    prepare.prepare()
                self.assert_no_installation()

    def test_rejects_incorrect_zip_size_and_hash_with_no_partial_installation(self):
        payload = self.files[self.last]
        for replacement, message in ((payload[:-1], "File size mismatch"),
                                     (payload[:-1] + b"!", "SHA-256 mismatch")):
            with self.subTest(message=message):
                self.save_archive({**self.files, self.last: replacement})
                with self.assertRaisesRegex(ValueError, message):
                    prepare.prepare()
                self.assert_no_installation()
                with self.assertRaisesRegex(ValueError, message):
                    prepare.check_archive(self.archive, prepare.checked_manifest())

    def test_corrupt_zip_fails_before_publication(self):
        self.archive.write_bytes(b"invalid ZIP")
        with self.assertRaises(BadZipFile):
            prepare.prepare()
        self.assert_no_installation()

    def test_manifest_rejects_windows_unsafe_paths_before_preparing(self):
        for name in (".", "/outside.txt", "../outside.txt", "Bin/../outside.txt", "C:/target.txt",
                     r"Bin\file.txt", "Bin/file:stream", "NUL/folder/file.txt", "Bin/folder. /file.txt",
                     "Bin/file\u0000.txt"):
            with self.subTest(name=name):
                entries = self.manifest.copy()
                entries[name] = entries.pop(self.first)
                self.save_manifest(entries)
                with self.assertRaisesRegex(ValueError, "Invalid manifest name"):
                    prepare.prepare()
        self.assertFalse(self.parent.parent.exists())

    def test_manifest_rejects_path_collisions(self):
        for name in ("bin/CLIENT.exe", "data/distinct.txt", "Data"):
            with self.subTest(name=name):
                entries = self.manifest.copy()
                entries[name] = entries.pop(self.last)
                self.save_manifest(entries)
                with self.assertRaisesRegex(ValueError, "differ only in case|directory conflicts"):
                    prepare.prepare()

    def test_manifest_rejects_duplicate_keys_and_invalid_specs(self):
        entries = json.dumps(self.manifest)
        duplicate = json.dumps({self.first: self.manifest[self.first]})
        self.manifest_path.write_text(duplicate[:-1] + "," + entries[1:], encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Duplicate manifest key"):
            prepare.prepare()
        for spec in ({"size": True, "sha256": "a" * 64}, {"size": 1, "sha256": "invalid"}):
            with self.subTest(spec=spec):
                self.save_manifest({**self.manifest, self.first: spec})
                with self.assertRaisesRegex(ValueError, "Invalid size or SHA-256"):
                    prepare.prepare()

    def test_prepare_preserves_a_target_created_during_extraction(self):
        self.save_archive()
        original = prepare.check_archive
        marker = self.target / "created-during-extraction.txt"

        def prepare_with_existing_target(archive, manifest, folder):
            original(archive, manifest, folder)
            self.target.mkdir()
            marker.write_bytes(b"other process")

        with patch.object(prepare, "check_archive", side_effect=prepare_with_existing_target):
            with self.assertRaisesRegex(ValueError, "Target appeared during extraction"):
                prepare.prepare()
        self.assertEqual(marker.read_bytes(), b"other process")
        self.assertEqual(list(self.parent.iterdir()), [self.target])
