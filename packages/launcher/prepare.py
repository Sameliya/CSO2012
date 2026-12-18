"""Verify the 2012 client ZIP or prepare a clean local installation."""

import argparse
from contextlib import nullcontext
import hashlib
import json
import ntpath
import os
from pathlib import Path, PureWindowsPath
import re
import stat
import tempfile
from zipfile import BadZipFile, ZipFile


ROOT = Path(__file__).resolve().parents[2]
PARENT = ROOT / ".local" / "client"
CLIENT = "Counter-Strike Online"
PREFIX = f"cso2012/{CLIENT}/"
MANIFEST = ROOT / "manifests/client-2012.json"
ARCHIVE = ROOT / "cso2012.zip"
FILE_COUNT = 79


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate manifest key: {key!r}")
        result[key] = value
    return result


def reserved_name(part: str) -> bool:
    if hasattr(ntpath, "isreserved"):
        return ntpath.isreserved(part)
    return PureWindowsPath(part).is_reserved()


def checked_manifest() -> dict[str, dict]:
    entries = json.loads(MANIFEST.read_text(encoding="utf-8"), object_pairs_hook=unique_object)
    if not isinstance(entries, dict) or len(entries) != FILE_COUNT:
        raise ValueError("Unexpected 2012 client manifest")
    file_names = {name.casefold() for name in entries}
    if len(file_names) != len(entries):
        raise ValueError("Manifest file names differ only in case")

    directory_names = {}
    for name, spec in entries.items():
        path = PureWindowsPath(name)
        if (not path.parts or path.drive or path.root or path.as_posix() != name
                or any(part == ".." or reserved_name(part) or part.endswith((" ", "."))
                       or any(ord(char) < 32 or char in ':*?"<>|' for char in part)
                       for part in path.parts)):
            raise ValueError(f"Invalid manifest name: {name!r}")
        for parent in path.parents:
            spelling = parent.as_posix()
            if spelling == ".":
                break
            folded = spelling.casefold()
            if folded in file_names or directory_names.setdefault(folded, spelling) != spelling:
                raise ValueError(f"Manifest directory conflicts with another path: {spelling!r}")
        if (not isinstance(spec, dict) or set(spec) != {"size", "sha256"}
                or type(spec["size"]) is not int or spec["size"] < 0
                or not isinstance(spec["sha256"], str) or not re.fullmatch(r"[0-9a-f]{64}", spec["sha256"])):
            raise ValueError(f"Invalid size or SHA-256 in manifest: {name!r}")
    return entries


def is_link(info: os.stat_result) -> bool:
    return bool(stat.S_ISLNK(info.st_mode)
                or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT)


def plain_directory(path: Path) -> None:
    info = path.lstat()
    if is_link(info) or not stat.S_ISDIR(info.st_mode):
        raise ValueError(f"Expected a plain directory: {path}")


def check_existing(folder: Path, manifest: dict[str, dict]) -> None:
    plain_directory(folder)
    for name, spec in manifest.items():
        parts = name.split("/")
        directory = folder
        for part in parts[:-1]:
            directory /= part
            plain_directory(directory)
        path = directory / parts[-1]
        info = path.lstat()
        if is_link(info) or not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
            raise ValueError(f"Expected a plain file: {name}")
        if info.st_size != spec["size"]:
            raise ValueError(f"File size mismatch: {name}")
        with path.open("rb") as stream:
            if hashlib.file_digest(stream, "sha256").hexdigest() != spec["sha256"]:
                raise ValueError(f"SHA-256 mismatch: {name}")

    def raise_walk_error(error):
        raise error

    for current, directories, files in os.walk(folder, onerror=raise_walk_error):
        for name in directories:
            plain_directory(Path(current) / name)
        for name in files:
            relative = (Path(current) / name).relative_to(folder).as_posix()
            if relative not in manifest:
                raise ValueError(f"Unexpected file in clean baseline: {relative}")


def check_archive(archive: Path, manifest: dict[str, dict], folder: Path | None = None) -> None:
    with ZipFile(archive) as source:
        entries = {}
        for info in source.infolist():
            if not info.filename.startswith(PREFIX) or info.is_dir():
                continue
            name = info.filename.removeprefix(PREFIX)
            if name not in manifest or name in entries:
                raise ValueError(f"Unexpected or duplicate archive file: {name!r}")
            if (info.orig_filename != info.filename
                    or info.external_attr & stat.FILE_ATTRIBUTE_REPARSE_POINT
                    or (info.create_system == 3 and stat.S_IFMT(info.external_attr >> 16) not in (0, stat.S_IFREG))):
                raise ValueError(f"Expected a plain archive file: {name!r}")
            if info.file_size != manifest[name]["size"]:
                raise ValueError(f"File size mismatch: {name}")
            entries[name] = info
        if entries.keys() != manifest.keys():
            raise ValueError("2012 archive is missing manifest files")

        for name, spec in manifest.items():
            writer = nullcontext()
            if folder is not None:
                path = folder / name
                path.parent.mkdir(parents=True, exist_ok=True)
                writer = path.open("xb")
            checksum = hashlib.sha256()
            size = 0
            with writer as output, source.open(entries[name]) as reader:
                while chunk := reader.read(1024 * 1024):
                    checksum.update(chunk)
                    size += len(chunk)
                    if output is not None:
                        output.write(chunk)
            if size != spec["size"]:
                raise ValueError(f"File size mismatch: {name}")
            if checksum.hexdigest() != spec["sha256"]:
                raise ValueError(f"SHA-256 mismatch: {name}")


def prepare() -> Path:
    manifest = checked_manifest()
    for directory in (PARENT.parent, PARENT):
        directory.mkdir(exist_ok=True)
        plain_directory(directory)
    target = PARENT / CLIENT
    if os.path.lexists(target):
        check_existing(target, manifest)
        return target

    with tempfile.TemporaryDirectory(dir=PARENT, prefix="staging-") as staging:
        folder = Path(staging) / CLIENT
        check_archive(ARCHIVE, manifest, folder)
        if os.path.lexists(target):
            raise ValueError("Target appeared during extraction. Existing files left untouched.")
        folder.rename(target)
    return target


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verify-only", action="store_true", help="check every archive file without extracting it")
    parser.add_argument("archive", nargs="?", type=Path, help="optional ZIP path for --verify-only")
    options = parser.parse_args()
    if options.archive is not None and not options.verify_only:
        parser.error("an archive path requires --verify-only")
    try:
        if options.verify_only:
            check_archive(options.archive or ARCHIVE, checked_manifest())
            print(f"2012 client archive: {FILE_COUNT} files verified by SHA-256.")
        else:
            directory = prepare()
            print(f"2012 client: {FILE_COUNT} files verified by SHA-256. Ready at {directory}")
    except (BadZipFile, OSError, RuntimeError, ValueError) as error:
        parser.exit(1, f"Client preparation failed: {error}\n")


if __name__ == "__main__":
    main()
