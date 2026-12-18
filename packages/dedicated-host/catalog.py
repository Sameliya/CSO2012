"""Read a fixed list of 2012 tables through the isolated filesystem host."""
import csv
import hashlib
import io
import json
import re
import subprocess
from pathlib import Path

from stage import RUNTIME, stage

OUTPUT = RUNTIME.parent / "catalog"
COUNTS = {
    "MapList": (97, 69),
    "GameModeList": (26, 67),
    "DefaultItems": (2, 6),
    "item": (597, 42),
    "itemBox": (52, 6),
    "relation_product_ver2": (689, 11),
    "level": (72, 2),
    "default_bot_setting": (3, 4),
    "max_bot": (7, 3),
}


def parse_tables(report: str) -> tuple[dict, dict]:
    entries = {name: bytearray() for name in COUNTS}
    lengths = {}
    for line in report.splitlines():
        if match := re.fullmatch(r"Metadata: resource/(\w+)\.csv bytes=(\d+)", line):
            lengths[match[1]] = int(match[2])
        if match := re.fullmatch(r"CSV resource/(\w+)\.csv ([a-f0-9]{2,512})", line):
            if match[1] not in entries:
                raise ValueError("Unexpected metadata table")
            entries[match[1]].extend(bytes.fromhex(match[2]))
    info = {}
    tables = {}
    for name, (count, width) in COUNTS.items():
        content = entries[name]
        if len(content) != lengths.get(name):
            raise ValueError(f"Incomplete read for {name}")
        # Korean headers occur in some original tables. Never infer the wire codec here.
        codec = "ascii" if content.isascii() else "cp949"
        rows = list(csv.reader(io.StringIO(content.decode(codec), newline=""), strict=True))
        if len(rows) != count or any(len(row) != width for row in rows):
            raise ValueError(f"Unexpected table layout for {name}")
        tables[name] = rows
        info[name] = {"bytes": len(content), "sha256": hashlib.sha256(content).hexdigest()}
    return tables, info


def normalize(rows: dict, info: dict) -> dict:
    items = [
        {"id": int(r[0]), "name": r[1].strip(), "resource": r[2], "class": r[3],
         "category": int(r[4]), "inGameId": int(r[5]), "useType": int(r[6]),
         "team": int(r[7]), "level": int(r[8])}
        for r in rows["item"][2:]
    ]
    item_ids = {r["id"] for r in items}
    if len(item_ids) != len(items):
        raise ValueError("Duplicate item IDs")
    defaults = dict(zip(["class", "primary", "secondary", "knife", "throwable", "unknown"],
                        map(int, rows["DefaultItems"][1]), strict=True))
    if not all(key == 0 or key in item_ids for key in defaults.values()):
        raise ValueError("Unresolved default equipment")
    maps = [
        {"id": int(r[0]), "key": r[1], "filename": r[2], "maxPlayers": int(r[28]),
         "original": int(r[3]), "botOriginal": int(r[6]), "zombie": int(r[11]),
         "botZombie": int(r[66])}
        for r in rows["MapList"][1:]
    ]
    modes = [{"id": int(r[0]), "key": r[1], "maxPlayers": int(r[5])}
             for r in rows["GameModeList"][1:]]
    products = {int(r[0]): int(r[1]) if r[1] else None for r in rows["relation_product_ver2"][1:]}
    boxes = []
    for name, product, period, count, grade, weight in rows["itemBox"][2:]:
        target = products[int(product)]
        if target is not None and target not in item_ids:
            raise ValueError(f"Unresolved product {product}")
        boxes.append({"box": name, "productId": int(product), "itemId": target,
                      "period": int(period), "quantity": int(count), "grade": int(grade),
                      "weight": int(weight) if weight else None})
    return {
        "source": info, "defaults": defaults, "items": items, "maps": maps, "modes": modes,
        "levels": [{"level": int(r[0]), "value": int(r[1])} for r in rows["level"]],
        "boxes": boxes, "botSettings": [list(map(int, r)) for r in rows["default_bot_setting"][1:]],
        "botLimits": [list(map(int, r)) for r in rows["max_bot"][1:]],
    }


def create_catalog() -> None:
    stage()
    command = [RUNTIME.parent / "build" / "host-check.exe", "catalog"]
    result = subprocess.run(command, timeout=45, capture_output=True, check=False)
    if result.returncode != 0 or b"Host: clean exit" not in result.stdout:
        raise RuntimeError(f"Filesystem check failed (code {result.returncode})")
    catalog = normalize(*parse_tables(result.stdout.decode("ascii")))
    OUTPUT.mkdir(exist_ok=True)
    if OUTPUT.resolve() != OUTPUT:
        raise ValueError("Unexpected output redirect")
    destination = OUTPUT / "client-2012.json"
    temporary = OUTPUT / "client-2012.tmp"
    with temporary.open("x", encoding="utf-8", newline="\n") as stream:
        json.dump(catalog, stream, ensure_ascii=False, separators=(",", ":"), allow_nan=False)
        stream.write("\n")
    temporary.replace(destination)
    print(f"Catalog: {destination}")
    print(", ".join(f"{key}={len(catalog[key])}" for key in ["items", "modes", "maps", "boxes", "levels"]))


if __name__ == "__main__":
    create_catalog()
