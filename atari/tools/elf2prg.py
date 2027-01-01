#!/usr/bin/env python3
"""elf2prg.py INPUT.elf OUTPUT.TOS [FLAGS] - 68k ELF linked at address 0 with --emit-relocs -> TOS program."""
import struct
import sys

R_68K_NONE, R_68K_32 = 0, 1
R_68K_PC = (4, 5, 6)  # relative to PC: nothing to relocate
SHT_RELA = 4

elf = open(sys.argv[1], "rb").read()
flags = int(sys.argv[3], 0) if len(sys.argv) > 3 else 7

# Section headers: name, type, flags, address, offset, size, link, info, align, entry size
table = struct.unpack(">I", elf[32:36])[0]
count, names = struct.unpack(">HH", elf[48:52])
headers = [struct.unpack(">10I", elf[table + i * 40 : table + i * 40 + 40]) for i in range(count)]


def name(offset):
    return elf[headers[names][4] + offset :].split(b"\0")[0].decode()


sections = {name(h[0]): h for h in headers}
text, data, bss = sections[".text"], sections[".data"], sections[".bss"]
text_bytes = elf[text[4] : text[4] + text[5]]
data_bytes = elf[data[4] : data[4] + data[5]]
assert text[3] == 0 and (not data[5] or data[3] == len(text_bytes)), "data must follow text"
assert bss[3] == len(text_bytes) + len(data_bytes), "bss must follow data"

# Addresses of the 32-bit words TOS must relocate
fixups = set()
for key in (".rela.text", ".rela.data"):
    section = sections.get(key)
    if not section or section[1] != SHT_RELA:
        continue
    for at in range(section[4], section[4] + section[5], 12):
        offset, info, _ = struct.unpack(">IIi", elf[at : at + 12])
        kind = info & 255
        if kind == R_68K_32:
            fixups.add(offset)
        elif kind != R_68K_NONE and kind not in R_68K_PC:
            sys.exit("relocation type %d at %x is not supported" % (kind, offset))
fixups = sorted(fixups)
assert all(f % 2 == 0 for f in fixups)

# TOS format: first address on 32 bits, then distances on one byte; 1 means "254 further", 0 is the end
if fixups:
    relocation, here = struct.pack(">I", fixups[0]), fixups[0]
    for f in fixups[1:]:
        gap, here = f - here, f
        while gap > 254:
            relocation += b"\x01"
            gap -= 254
        relocation += bytes([gap])
    relocation += b"\0"
else:
    relocation = struct.pack(">I", 0)

with open(sys.argv[2], "wb") as out:
    out.write(struct.pack(">HIIIIIIH", 0x601A, len(text_bytes), len(data_bytes), bss[5], 0, 0, flags, 0))
    out.write(text_bytes + data_bytes + relocation)
print("%s: text %d, data %d, bss %d, %d relocations" % (sys.argv[2], len(text_bytes), len(data_bytes), bss[5], len(fixups)))
