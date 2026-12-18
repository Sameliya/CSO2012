"""Check the source intended for publication without running project binaries."""

import argparse
import hashlib
from html.parser import HTMLParser
import io
import json
from math import isfinite
import os
from pathlib import Path, PurePosixPath
import posixpath
import re
import stat
import subprocess
import sys
import unicodedata
from urllib.parse import unquote, urlsplit
from xml.parsers import expat


ROOT = Path(__file__).resolve().parents[2]
MAX_BYTES = 1024 * 1024
BANNER = ".github/banner.svg"
BANNER_MAX_BYTES = 120 * 1024
MANIFEST = "manifests/client-2012.json"
MANIFEST_SHA256 = "79b96aaa320297619fd20c46c9b59989bdfb0a5efa06427bf3f12b258b3e6135"
GUIDE_FILES = {
    f"{folder}/{name}"
    for folder in ("docs", "docs/en")
    for name in (
        "README.md", "architecture.md", "getting-started.md", "testing.md",
        "maintainers/packaging.md", "maintainers/runtime.md", "play/multiplayer.md", "play/single-player.md",
    )
}
REQUIRED_FILES = GUIDE_FILES | {
    ".gitattributes", ".gitignore", ".github/workflows/ci.yml", BANNER,
    "CONTRIBUTING.md", "CONTRIBUTING.en.md", "LICENSE", "README.md", "README.en.md",
    "THIRD_PARTY_NOTICES.md", "Start-CSO2012.cmd", "Start-Server.cmd",
    "bun.lock", "package.json", "server.config.example.toml", "tsconfig.json", MANIFEST,
    "packages/launcher/prepare.py", "packages/launcher/launcher.manifest",
    "packages/master-server/package.json", "packages/master-server/src/main.ts",
    "packages/tools/package.json", "scripts/windows-tools/package.json",
    "scripts/windows-tools/package-lock.json",
    "scripts/check-windows.ps1", "scripts/client-prepare.ps1", "scripts/host-build.ps1",
    "scripts/launcher-build.ps1", "scripts/open-reunion.ps1", "scripts/start-local.ps1",
    "scripts/ci/check_repository.py", "scripts/ci/check-windows.ps1", "scripts/ci/render-markdown.ts",
    "scripts/ci/test_client_prepare.py", "scripts/ci/test_repository.py", "scripts/ci/test_source.py",
}
PUBLIC_FILES = REQUIRED_FILES | {
    ".editorconfig", ".github/pull_request_template.md", "CHANGELOG.md", "SECURITY.md", "packages/README.md",
    "packages/dedicated-host/README.md", "packages/master-server/README.md", "packages/tools/README.md",
    "packages/dedicated-host/arguments.hpp", "packages/dedicated-host/commerce-flow.hpp",
    "packages/dedicated-host/hud-transfer.hpp", "packages/dedicated-host/pair-flow.hpp",
    "packages/dedicated-host/solo-seat.hpp", "packages/dedicated-host/catalog.py",
    "packages/dedicated-host/game_catalog.py", "packages/dedicated-host/stage.py",
    "packages/dedicated-host/host.cpp", "packages/dedicated-host/lifecycle-test.cpp",
    "packages/dedicated-host/sandbox.cpp", "packages/tools/WinFormsCheck.cs",
    "scripts/battle-build.ps1", "scripts/battle-cert.ps1", "scripts/battle-player-check.ps1",
    "scripts/battle-server-pack.ps1", "scripts/check-scene.ps1", "scripts/database-bun.ps1",
    "scripts/host-check.ps1", "scripts/launcher-check.ps1", "scripts/native-capture.ps1",
    "scripts/stop-local-db.ps1",
}
SOURCE_SUFFIXES = {
    ".github/ISSUE_TEMPLATE": {".md", ".yaml", ".yml"},
    ".github/workflows": {".yaml", ".yml"},
    "docs/maintainers": {".md"},
    "docs/play": {".md"},
    "packages/battle-server-pack": {".cmd", ".cs", ".ps1", ".toml", ".ts", ".txt"},
    "packages/battle-window": {".cs", ".txt"},
    "packages/game-window": {".cs"},
    "packages/launcher": {".cs"},
    "packages/master-server/migrations": {".sql"},
    "packages/master-server/src": {".ts"},
    "packages/master-server/test": {".ts"},
    "packages/tools": {".ts"},
    "packages/tools/test": {".ts"},
}
NATIVE_HEADER_PREFIXES = ("client-", "duo-", "game-", "scene-")
SOURCE_DIRS = set(SOURCE_SUFFIXES) | {
    parent.as_posix()
    for name in PUBLIC_FILES | set(SOURCE_SUFFIXES)
    for parent in PurePosixPath(name).parents
    if parent.parts
}
PRIVATE_COMPONENTS = {
    "agents.md", "credentials.json", "node_modules", "__pycache__", "secrets.json", "server.config.toml",
}
WINDOWS_RESERVED = re.compile(r"(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³])\b", re.I)
TOKENS = (
    re.compile(r"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY-----"),
    re.compile(r"\b(?:gh[pousr]_[A-Za-z0-9]{36,}|github_pat_[A-Za-z0-9_]{60,})\b"),
    re.compile(r"\b(?:AKIA|ASIA)[A-Z0-9]{16}\b"),
    re.compile(r"\b(?:https?|postgres(?:ql)?|rediss?)://[^/\s:@]+:[^/\s@]+@", re.I),
)
PRIVATE_PATH = re.compile(
    r"\b[A-Z]:[\\/]+(?:Users|Documents and Settings|Projects?|home|workspaces?)[\\/]+"
    r"|(?<![\w:/])/(?:Users|home)/[^\s/$<>`{]+/",
    re.I,
)
BINARY_CONTROLS = re.compile(r"[\x00-\x08\x0b\x0c\x0e-\x1f]")

SVG_NAMESPACE = "http://www.w3.org/2000/svg"
SVG_COMMON_ATTRIBUTES = {
    "alignment-baseline", "aria-describedby", "aria-hidden", "aria-label", "aria-labelledby",
    "color", "dominant-baseline", "fill", "fill-opacity", "fill-rule", "font-family", "font-size",
    "font-style", "font-weight", "id", "letter-spacing", "opacity", "paint-order", "role",
    "shape-rendering", "stroke", "stroke-dasharray", "stroke-dashoffset", "stroke-linecap",
    "stroke-linejoin", "stroke-miterlimit", "stroke-opacity", "stroke-width", "text-anchor",
    "text-rendering", "transform", "vector-effect", "word-spacing",
}
SVG_TEXT_POSITION = {"x", "y", "dx", "dy", "rotate", "textLength", "lengthAdjust"}
SVG_GRADIENT_ATTRIBUTES = {"gradientTransform", "gradientUnits", "spreadMethod"}
SVG_ATTRIBUTES = {
    "svg": {"viewBox", "width", "height", "preserveAspectRatio", "version"},
    "defs": set(),
    "title": set(),
    "desc": set(),
    "g": set(),
    "path": {"d", "pathLength"},
    "rect": {"x", "y", "width", "height", "rx", "ry"},
    "polygon": {"points"},
    "polyline": {"points"},
    "line": {"x1", "y1", "x2", "y2"},
    "circle": {"cx", "cy", "r"},
    "ellipse": {"cx", "cy", "rx", "ry"},
    "text": SVG_TEXT_POSITION,
    "tspan": SVG_TEXT_POSITION,
    "linearGradient": SVG_GRADIENT_ATTRIBUTES | {"x1", "y1", "x2", "y2"},
    "radialGradient": SVG_GRADIENT_ATTRIBUTES | {"cx", "cy", "r", "fx", "fy", "fr"},
    "stop": {"offset", "stop-color", "stop-opacity"},
}
SVG_NUMBER = r"([+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)"
SVG_VIEW_BOX = re.compile(r"(?:[ \t\r\n]*,[ \t\r\n]*|[ \t\r\n]+)".join([SVG_NUMBER] * 4))
SVG_ID = r"[A-Za-z_][A-Za-z0-9_.-]*"
SVG_GRADIENT_REFERENCE = re.compile(rf"url\(\s*#({SVG_ID})\s*\)", re.I)
SVG_COLOR = re.compile(r"[a-z]+|#[0-9a-f]{3,4}|#[0-9a-f]{6}(?:[0-9a-f]{2})?"
                       r"|(?:rgba?|hsla?)\([0-9e.+%, /-]+\)", re.I)
SVG_RESOURCE = re.compile(
    r"//[^/\s]|\b(?:url\s*\(|(?:blob|data|file|ftp|https?|javascript|mailto|vbscript):|base64\b)", re.I,
)
SVG_UNSAFE_ATTRIBUTE = re.compile(r"[\\;<>@]|/\*|\bexpression\s*\(", re.I)


def public_path(name, directory=False):
    parts = name.split("/")
    for number, part in enumerate(parts):
        if (not part or part.endswith((" ", ".")) or part.casefold() in PRIVATE_COMPONENTS
                or any(unicodedata.category(char) in {"Cc", "Cf", "Cs"} for char in part)
                or any(char in ':*?"<>|\\' for char in part)
                or WINDOWS_RESERVED.fullmatch(part.split(".")[0].rstrip())
                or (number > 0 and part.startswith("."))):
            return False
    if directory:
        return name in SOURCE_DIRS
    if name in PUBLIC_FILES:
        return True
    parent, _, filename = name.rpartition("/")
    suffix = PurePosixPath(filename).suffix
    if parent == "packages/dedicated-host" and suffix == ".hpp":
        return filename.startswith(NATIVE_HEADER_PREFIXES)
    return suffix in SOURCE_SUFFIXES.get(parent, ())


def git_output(root, *arguments, data=None):
    result = subprocess.run(
        ["git", "--no-replace-objects", "-C", root, *arguments],
        input=data, capture_output=True, check=False,
    )
    if result.returncode != 0:
        raise ValueError(f"Git {arguments[0]} failed. Use --export-dir for a source tree without Git.")
    return result.stdout


def indexed_files(root, report):
    if git_output(root, "rev-parse", "--show-prefix").strip():
        raise ValueError("Run the check on this project's Git root or pass --export-dir.")
    records = git_output(root, "ls-files", "--stage", "-z").split(b"\0")
    entries = []
    for number, record in enumerate(records[:-1], 1):
        metadata, _, path = record.partition(b"\t")
        mode, blob, stage = metadata.split()
        try:
            name = path.decode("utf-8")
        except UnicodeDecodeError:
            report(f"Git entry {number} has a non-UTF-8 path")
            continue
        if not public_path(name):
            report(f"Git entry {number} is outside the public source paths")
        elif stage != b"0" or mode not in (b"100644", b"100755"):
            report(f"{name!r} must be a resolved, regular Git file")
        else:
            entries.append((name, blob))
    if not entries:
        return

    ids = list(dict.fromkeys(blob for _, blob in entries))
    metadata = git_output(root, "cat-file", "--batch-check", data=b"\n".join(ids) + b"\n")
    sizes = {}
    for blob, line in zip(ids, metadata.splitlines(), strict=True):
        fields = line.split()
        if len(fields) == 3 and fields[:2] == [blob, b"blob"] and int(fields[2]) <= MAX_BYTES:
            sizes[blob] = int(fields[2])
    bodies = {}
    if sizes:
        batch = git_output(root, "cat-file", "--batch", data=b"\n".join(sizes) + b"\n")
        stream = io.BytesIO(batch)
        for blob, size in sizes.items():
            if stream.readline().split() != [blob, b"blob", str(size).encode("ascii")]:
                raise ValueError("Unexpected Git blob header.")
            bodies[blob] = stream.read(size)
            if stream.read(1) != b"\n":
                raise ValueError("Unexpected Git blob size.")
    for name, blob in entries:
        if blob not in bodies:
            report(f"{name!r} is missing a Git blob or exceeds {MAX_BYTES} bytes")
        else:
            yield name, bodies[blob]


def is_link(info):
    return (stat.S_ISLNK(info.st_mode)
            or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT)


def exported_files(root, report):
    info = root.lstat()
    if not stat.S_ISDIR(info.st_mode) or is_link(info):
        raise ValueError("The export root must be a regular directory.")

    def visit(folder):
        for number, item in enumerate(sorted(folder.iterdir()), 1):
            name = item.relative_to(root).as_posix()
            info = item.lstat()
            directory = stat.S_ISDIR(info.st_mode)
            if not public_path(name, directory):
                parent = folder.relative_to(root).as_posix()
                report(f"Entry {number} in {parent!r} is outside the public source paths")
            elif is_link(info) or not (directory or stat.S_ISREG(info.st_mode)):
                report(f"{name!r} must be a regular file or directory")
            elif directory:
                yield from visit(item)
            elif info.st_size > MAX_BYTES:
                report(f"{name!r} exceeds {MAX_BYTES} bytes")
            else:
                with item.open("rb") as source:
                    yield name, source.read(MAX_BYTES + 1)

    yield from visit(root)


def heading_id(text):
    # Preserve Unicode letters and numbers, including the project's Chinese headings.
    return "".join(
        "-" if char == " " else char
        for char in text.strip().lower()
        if char in " _-" or unicodedata.category(char)[0] in "LMN"
    )


class Page(HTMLParser):
    def __init__(self, html):
        super().__init__()
        self.links = []
        self.anchors = set()
        self.heading_ids = set()
        self.heading = None
        self.feed(html)
        self.close()

    def handle_starttag(self, tag, attrs):
        attributes = dict(attrs)
        if re.fullmatch(r"h[1-6]", tag):
            self.heading = []
        for key in ("href", "src", "poster"):
            if attributes.get(key):
                self.links.append(attributes[key])
        if attributes.get("id"):
            self.anchors.add(attributes["id"])
        if tag == "a" and attributes.get("name"):
            self.anchors.add(attributes["name"])

    def handle_data(self, data):
        if self.heading is not None:
            self.heading.append(data)

    def handle_endtag(self, tag):
        if self.heading is not None and re.fullmatch(r"h[1-6]", tag):
            slug = heading_id("".join(self.heading))
            candidate = slug
            suffix = 1
            while candidate in self.heading_ids:
                candidate = f"{slug}-{suffix}"
                suffix += 1
            self.heading_ids.add(candidate)
            self.heading = None


def check_link(name, href, files, directories, pages):
    try:
        url = urlsplit(href)
        path = unquote(url.path, errors="strict")
        fragment = unquote(url.fragment, errors="strict")
    except ValueError:
        return "has a malformed link"
    if url.scheme in {"http", "https", "mailto"}:
        return None
    if url.scheme or url.netloc or path.startswith("/") or "\\" in path:
        return "has an absolute path or unsupported link scheme"
    target = posixpath.normpath(posixpath.join(posixpath.dirname(name), path)) if path else name
    if target not in files and target not in directories:
        if public_path(target) or public_path(target, directory=True):
            return f"links to missing local target {target!r}"
        return "links outside the public source paths"
    if fragment:
        page = pages.get(target)
        if target in directories:
            page = pages.get(posixpath.join(target, "README.md").removeprefix("./"))
        if page and fragment not in page.anchors and fragment not in page.heading_ids:
            return f"links to a missing heading or anchor in {target!r}"
    return None


def render_markdown(sources):
    result = subprocess.run(
        ["bun", Path(__file__).with_name("render-markdown.ts")],
        input=json.dumps(sources, ensure_ascii=False).encode("utf-8"),
        capture_output=True, check=False,
    )
    if result.returncode != 0:
        raise ValueError("Bun could not render the Markdown sources.")
    return json.loads(result.stdout)


def valid_view_box(value):
    match = SVG_VIEW_BOX.fullmatch(value.strip(" \t\r\n"))
    if not match:
        return False
    bounds = tuple(map(float, match.groups()))
    return all(map(isfinite, bounds)) and min(bounds[2:]) > 0


def check_banner(document):
    parser = expat.ParserCreate(encoding="UTF-8", namespace_separator=" ")
    parser.buffer_text = True
    elements = []
    ids = {}
    references = set()

    def check_encoding(_version, encoding, _standalone):
        if encoding and encoding.casefold() != "utf-8":
            raise ValueError("must declare UTF-8 when specifying an XML encoding")

    def check_namespace(_prefix, uri):
        if uri != SVG_NAMESPACE:
            raise ValueError("uses an unsupported SVG namespace")

    def reject_doctype(*_):
        raise ValueError("must not use DTDs or entity declarations")

    def reject_processing_instruction(*_):
        raise ValueError("must not use XML processing instructions")

    def check_text(value):
        if SVG_RESOURCE.search(value):
            raise ValueError("must not use URLs or embedded resources")

    def character_data(value):
        check_text(value)
        if value.strip() and (not elements or elements[-1] not in {"title", "desc", "text", "tspan"}):
            raise ValueError("has text outside SVG text elements")

    def start_element(qualified_name, attributes):
        namespace, _, name = qualified_name.rpartition(" ")
        if not elements:
            if namespace != SVG_NAMESPACE or name != "svg":
                raise ValueError("must have an SVG root in the SVG namespace")
            if not valid_view_box(attributes.get("viewBox", "")):
                raise ValueError("must have a valid SVG viewBox")
        elif namespace != SVG_NAMESPACE or name == "svg" or name not in SVG_ATTRIBUTES:
            raise ValueError("uses an unsupported SVG element")
        if attributes.keys() - SVG_COMMON_ATTRIBUTES - SVG_ATTRIBUTES[name]:
            raise ValueError("uses an unsupported SVG attribute")

        for attribute, value in attributes.items():
            if attribute in {"fill", "stroke"}:
                reference = SVG_GRADIENT_REFERENCE.fullmatch(value.strip())
                if reference:
                    references.add(reference[1])
                    continue
            check_text(value)
            if SVG_UNSAFE_ATTRIBUTE.search(value):
                raise ValueError("uses unsupported SVG attribute syntax")
            if attribute in {"color", "fill", "stop-color", "stroke"} and not SVG_COLOR.fullmatch(value.strip()):
                raise ValueError("uses an unsupported SVG color")

        if "id" in attributes:
            identifier = attributes["id"]
            if not re.fullmatch(SVG_ID, identifier) or identifier in ids:
                raise ValueError("has an invalid or repeated SVG ID")
            ids[identifier] = name
        elements.append(name)

    def end_element(_name):
        elements.pop()

    parser.XmlDeclHandler = check_encoding
    parser.StartNamespaceDeclHandler = check_namespace
    parser.StartDoctypeDeclHandler = reject_doctype
    parser.ProcessingInstructionHandler = reject_processing_instruction
    parser.CommentHandler = check_text
    parser.CharacterDataHandler = character_data
    parser.StartElementHandler = start_element
    parser.EndElementHandler = end_element
    try:
        parser.Parse(document, True)
    except expat.ExpatError:
        raise ValueError("must be well-formed SVG XML") from None
    if any(ids.get(identifier) not in {"linearGradient", "radialGradient"} for identifier in references):
        raise ValueError("must reference gradients defined in the same SVG")


def check_files(entries, report):
    files = set()
    directories = {"."}
    spellings = {}
    markdown = {}
    for name, data in entries:
        path = PurePosixPath(name)
        parents = {parent.as_posix() for parent in path.parents}
        for item in (name, *sorted(parents)):
            if spellings.setdefault(item.casefold(), item) != item:
                report(f"{name!r} uses a path that differs only in case")
                break
        files.add(name)
        directories.update(parents)
        if name == MANIFEST and hashlib.sha256(data).hexdigest() != MANIFEST_SHA256:
            report(f"The bytes of {MANIFEST!r} have changed")
        if name == BANNER and len(data) > BANNER_MAX_BYTES:
            report(f"{name!r} exceeds {BANNER_MAX_BYTES} bytes")
            continue
        try:
            document = data.decode("utf-8-sig")
        except UnicodeDecodeError:
            report(f"{name!r} must be UTF-8 source text")
            continue
        if len(data) > MAX_BYTES or BINARY_CONTROLS.search(document):
            report(f"{name!r} is oversized or contains non-text bytes")
        elif document.startswith("version https://git-lfs.github.com/spec/v1"):
            report(f"{name!r} is a Git LFS pointer")
        elif any(pattern.search(document) for pattern in TOKENS):
            report(f"{name!r} contains a credential-like value")
        elif PRIVATE_PATH.search(document):
            report(f"{name!r} contains an absolute workstation path")
        elif name == BANNER:
            try:
                check_banner(document)
            except ValueError as error:
                report(f"{name!r} {error}")
        elif path.suffix == ".md":
            markdown[name] = document
    for name in sorted(REQUIRED_FILES - files):
        report(f"Missing public file {name!r}")
    if markdown:
        pages = {name: Page(html) for name, html in zip(markdown, render_markdown(list(markdown.values())), strict=True)}
        for name, page in pages.items():
            for href in dict.fromkeys(page.links):
                issue = check_link(name, href, files, directories, pages)
                if issue:
                    report(f"{name!r} {issue}")
    return len(files), len(markdown)


def main():
    sys.stderr.reconfigure(errors="backslashreplace")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--export-dir", type=Path, help="Validate an unpacked source tree instead of the Git index")
    args = parser.parse_args()
    issues = []
    try:
        entries = exported_files(args.export_dir, issues.append) if args.export_dir else indexed_files(ROOT, issues.append)
        count, pages = check_files(entries, issues.append)
    except FileNotFoundError as error:
        issues.append(f"Missing {error.filename!r}. Verify that Git, Bun and the input directory are available.")
    except OSError as error:
        issues.append(f"Could not read the source tree (OS error {error.errno}).")
    except ValueError as error:
        issues.append(str(error))
    if issues:
        for issue in issues:
            print(issue, file=sys.stderr)
        return 1
    print(f"Public source check passed for {count} files and {pages} Markdown documents.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
