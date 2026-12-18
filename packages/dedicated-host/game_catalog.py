"""Generate local x86 game metadata from the two verified 2012 files.

Only decode the constant declarations for precache entity sizes and weapon
records. No module is loaded. Output defaults to .local/host/build.
"""
import argparse
from contextlib import nullcontext
import hashlib
import json
from pathlib import Path
import re
import struct
from zipfile import ZipFile

import capstone
import pefile

from stage import MANIFEST, PREFIX

ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / ".local/host"


class Image:
    def __init__(self, name, archive=None):
        member = "Bin/" + name
        expected = json.loads(MANIFEST.read_text("utf8"))[member]
        if archive is None:
            data = (HOST / "runtime" / member).read_bytes()
        else:
            entry = archive.getinfo(PREFIX + member)
            if entry.file_size != expected["size"]:
                raise ValueError("Unexpected 2012 image size")
            data = archive.read(entry)
        if len(data) != expected["size"] or hashlib.sha256(data).hexdigest() != expected["sha256"]:
            raise ValueError("Unexpected 2012 image")
        with pefile.PE(data=data, fast_load=True) as pe:
            self.base = pe.OPTIONAL_HEADER.ImageBase
            self.data = pe.get_memory_mapped_image()
            pe.parse_data_directories(directories=[0])
            self.exports = {e.name.decode("ascii"): e.address for e in pe.DIRECTORY_ENTRY_EXPORT.symbols if e.name}

    def u32(self, va):
        return struct.unpack_from("<I", self.data, va - self.base)[0]

    def string(self, va):
        start = va - self.base
        if not 0 <= start < len(self.data):
            raise ValueError("Bad game string")
        raw = self.data[start:self.data.index(0, start, start + 128)].decode("ascii")
        if raw and not re.fullmatch(r"[A-Za-z0-9_ ./+#-]+", raw):
            raise ValueError("Invalid catalog name")
        return raw

    def instructions(self, start, end):
        decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        return decoder.disasm(self.data[start - self.base:end - self.base], start)


def entity_sizes(game):
    names = set()
    sizes = {}
    last = None
    for ins in game.instructions(0x10206fd0, 0x10209000):
        if ins.mnemonic == "ret":
            break
        if ins.mnemonic == "push" and ins.op_str.startswith("0x102"):
            last = int(ins.op_str, 16)
        if ins.mnemonic == "call" and ins.op_str in ("0x101fdf80", "0x10206ee0"):
            names.add(game.string(last))
    if len(names) != 234:
        raise ValueError("Incomplete precache classes")
    # Some weapons also pre-cache projectile entities inside their own calls.
    names.update(("svd_rocket", "m79_rocket", "m32_rocket", "oicw_grenade",
                  "crossbow_bolt", "at4rocket", "hvr_rocket"))
    for name in names:
        offset = game.exports[name]
        # Each of these entity exports passes an immediate allocation size
        # to engine slot 64. This is only the size, never a callable address.
        matches = re.findall(rb"\x68(....)\x50\xff\x15\xb0\x6d\x34\x10",
                             game.data[offset:offset+128], re.S)
        if len(matches) != 1 or not re.fullmatch(r"\w+", name):
            raise ValueError("Unknown precache constructor")
        size = int.from_bytes(matches[0], "little")
        if size < 256 or size > 684 or size % 4:
            raise ValueError("Unexpected precache entity size")
        sizes[name] = size
    return sizes


def weapons(hw):
    # First 46 records use field stores. The remaining 139 call the
    # constructor with 25 constant arguments in reverse order.
    records = []
    registers = dict(esi=0, ebx=1)

    def value(x):
        if x in registers:
            return registers[x]
        return int(x, 0) & 0xffffffff

    for i in hw.instructions(0x372880f7, 0x3728e90c):
        ops = i.op_str.split(', ')
        if i.mnemonic == 'call' and i.op_str == '0x374143a0':
            row = [None] * 25
            stack = []
            registers.pop('ecx', None)
            registers.pop('edx', None)
        elif i.mnemonic == 'mov' and ops[0] in ['esi', 'ebx', 'ebp', 'edi', 'edx', 'ecx']:
            if re.fullmatch(r'-?(0x[0-9a-f]+|\d+)',ops[1]):
                registers[ops[0]] = value(ops[1])
            else:
                registers.pop(ops[0], None)
        elif i.mnemonic == 'or' and ops[0] == 'ebp':
            registers[ops[0]] = value(ops[1])
        elif i.mnemonic == 'mov' and ops[0].startswith('dword ptr [eax'):
            off = int(ops[0].split(' + ')[1][:-1], 0) if ' + ' in ops[0] else 0
            row[off // 4] = value(ops[1])
        elif i.mnemonic == 'push' and i.address >= 0x37288103 and i.op_str != 'eax':
            stack.append(value(i.op_str))
        elif i.mnemonic == 'call' and i.op_str == '0x3728eb30':
            row = stack[::-1]
        elif i.mnemonic == 'call' and i.op_str == '0x3728e9f0':
            if len(row) != 25 or None in row:
                raise ValueError("Incomplete weapon metadata")
            records.append(row)
    if len(records) != 185 or {r[0] for r in records} != set(range(1, 189)) - {2, 62, 178}:
        raise ValueError("Unexpected combat identifiers")
    return records


def generate(archive=None):
    hw = Image("hw.dll", archive)
    classes = entity_sizes(Image("mp.dll", archive))
    rows = weapons(hw)
    if {hw.string(r[3]) for r in rows} != {name for name in classes if name.startswith("weapon_")}:
        raise ValueError("Weapon descriptions and public game entities differ")
    lines = ["// Generated from the verified local 2012 package.",
             "inline const std::map<std::string, unsigned> precacheClasses{"]
    lines += ['    {"%s", %d},' % item for item in sorted(classes.items())]
    lines += ["};", "inline const AmmoData gameAmmo[] = {"]
    ammo_start = 0x37516418

    def integer(n):
        return n if n < 2**31 else n - 2**32

    def text(p):
        return json.dumps(hw.string(p)) if p else "nullptr"

    for i in range(40):
        p = ammo_start + 24*i
        if hw.u32(p) != i:
            raise ValueError("Unknown ammo id")
        fields = [str(integer(hw.u32(p+j))) for j in (0,4,8,12)]
        fields += [text(hw.u32(p+j)) for j in (16,20)]
        lines.append("    {" + ", ".join(fields) + "},")
    lines += ["};", "inline const WeaponData gameWeapons[] = {"]
    for row in sorted(rows):
        fields = [str(row[0])] + [text(n) for n in row[1:5]]
        for ptr in row[5:7]:
            idx, remainder = divmod(ptr - ammo_start, 24)
            if remainder or not 0 <= idx < 40:
                raise ValueError("Weapon references invalid ammo")
            fields.append(f"&gameAmmo[{idx}]")
        fields += [str(integer(n)) for n in row[7:11]]
        fields += ["{" + ", ".join(str(n) + "u" for n in row[11:24]) + "}", str(integer(row[24]))]
        lines.append("    {" + ", ".join(fields) + "},")
    lines += ["};", "inline const BuyEntry purchaseTable[] = {"]
    seen = set()
    for addr in range(0x3750d978, 0x37510588, 48):
        row = [hw.u32(addr + i*4) for i in range(12)]
        if row[0] in seen:
            raise ValueError("Duplicate purchase id")
        seen.add(row[0])
        fields = [str(integer(row[0]))] + [text(n) for n in row[1:5]]
        fields += [str(integer(n)) for n in row[5:10]]
        fields += [str(n) + 'u' for n in row[10:12]]
        lines.append("    {" + ", ".join(fields) + "},")
    lines.append("};")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, help="Read verified inputs directly from the local 2012 archive")
    parser.add_argument("--output", type=Path, default=HOST / "build/game-data.inc")
    args = parser.parse_args()
    target = args.output.absolute()
    if target.resolve() != target or (target.exists() and target.stat().st_nlink != 1):
        raise ValueError("Invalid build target")
    with ZipFile(args.archive) if args.archive else nullcontext() as archive:
        content = generate(archive)
    if not target.exists() or target.read_text("ascii") != content:
        target.write_text(content, encoding="ascii", newline="\n")
    print("Game metadata: 234 classes plus 7 projectiles, 185 weapons and 40 ammo records verified.")
