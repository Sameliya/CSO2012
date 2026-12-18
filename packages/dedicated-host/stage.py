"""Prepare only the verified 2012 runtime for the restricted host."""
import hashlib
import json
import os
from pathlib import Path
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = ROOT / "manifests/client-2012.json"
RUNTIME = ROOT / ".local" / "host" / "runtime"
PREFIX = "cso2012/Counter-Strike Online/"


def stage() -> None:
    manifest = json.loads(MANIFEST.read_text("utf-8"))
    for folder in (ROOT / ".local", RUNTIME.parent, RUNTIME):
        folder.mkdir(exist_ok=True)
        if folder.resolve() != folder:
            raise ValueError(f"Unexpected path redirect: {folder}")
    files = {k: v for k, v in manifest.items() if k.startswith(("Bin/", "Data/"))}
    allowed = set(files) | {"Bin", "Bin/HShield", "Data", "cso2012-ds.exe"}
    # Recognize regular files left by older builds when reusing a verified runtime.
    previous_build = {"Bin/cso2012-ds.exe", "host-layout.dll"}
    for existing in RUNTIME.rglob("*"):
        relative = existing.relative_to(RUNTIME).as_posix()
        regular_file = existing.is_file()
        if (existing.resolve() != existing
                or (relative not in allowed and not (relative in previous_build and regular_file))
                or (regular_file and existing.stat().st_nlink != 1)):
            raise ValueError(f"Unexpected host runtime entry: {existing}")
    count = 0
    with ZipFile(ROOT / "cso2012.zip") as archive:
        for name, expected in files.items():
            target = RUNTIME / name
            if not target.resolve().is_relative_to(RUNTIME):
                raise ValueError("Invalid runtime path")
            source = archive.getinfo(PREFIX + name)
            if source.file_size != expected["size"]:
                raise ValueError(f"Size mismatch: {name}")
            if target.exists():
                with target.open("rb") as stream:
                    digest = hashlib.file_digest(stream, "sha256").hexdigest()
            else:
                target.parent.mkdir(parents=True, exist_ok=True)
                hash_state = hashlib.sha256()
                with archive.open(source) as stream, target.open("xb") as out:
                    while data := stream.read(1024 * 1024):
                        hash_state.update(data)
                        out.write(data)
                digest = hash_state.hexdigest()
                count += 1
            if digest != expected["sha256"] or os.stat(target).st_nlink != 1:
                raise ValueError(f"Runtime file failed verification: {target}")
    print(f"2012 host runtime: {len(files)} verified, {count} staged.")


if __name__ == "__main__":
    stage()
