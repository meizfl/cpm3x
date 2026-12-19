#!/usr/bin/env python3
"""Preserve ELF32 REL addends when objcopy changes the container to ELF64.

Only the small x86 bootstrap object is accepted; unsupported relocations fail.
No CPU instructions are generated or modified, except zeroing relocation slots.
"""
from pathlib import Path
import struct
import sys

path = Path(sys.argv[1])
data = bytearray(path.read_bytes())
if data[:6] != b"\x7fELF\x02\x01" or len(data) < 64:
    raise SystemExit("Expected little-endian ELF64 from objcopy")
header = struct.unpack_from("<16sHHIQQQIHHHHHH", data)
if header[1:3] != (1, 62):
    raise SystemExit("Expected relocatable x86_64 container")
shoff, shsize, count = header[6], header[11], header[12]
if shsize != 64 or shoff + count * shsize > len(data):
    raise SystemExit("Invalid section table")
sections = [list(struct.unpack_from("<IIQQQQIIQQ", data, shoff + i * shsize)) for i in range(count)]
for section in sections:
    if section[1] != 9:  # SHT_REL
        continue
    if section[9] != 16 or section[5] % 16 or section[7] >= count:
        raise SystemExit("Invalid REL section")
    target = sections[section[7]]
    if section[4] + section[5] > len(data):
        raise SystemExit("Truncated REL section")
    entries = []
    for pos in range(section[4], section[4] + section[5], 16):
        offset, info = struct.unpack_from("<QQ", data, pos)
        kind = info & 0xFFFFFFFF
        if kind not in (2, 10, 11) or offset + 4 > target[5] or target[4] + offset + 4 > len(data):
            raise SystemExit(f"Unsupported relocation or range: {kind}")
        slot = target[4] + offset
        addend = int.from_bytes(data[slot:slot + 4], "little", signed=kind in (2, 11))
        entries.append(struct.pack("<QQq", offset, info, addend))
        data[slot:slot + 4] = bytes(4)
    data.extend(bytes((-len(data)) % 8))
    section[1], section[4], section[5], section[8], section[9] = 4, len(data), 24 * len(entries), 8, 24
    data.extend(b"".join(entries))
for i, section in enumerate(sections):
    struct.pack_into("<IIQQQQIIQQ", data, shoff + i * shsize, *section)
path.write_bytes(data)
