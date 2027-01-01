#!/usr/bin/env python3
"""conv.py INPUT OUTPUT - Motorola assembly syntax (vasm, Devpac) -> GNU as, with --register-prefix-optional.

Only handles what player.s uses."""
import re
import sys

DATA = {"dc.b": ".byte", "dc.w": ".short", "dc.l": ".long"}
SIZE = {"b": 1, "w": 2, "l": 4}


def strip_comment(line):
    """Removes what follows a ';' which is not inside quotes."""
    out, quoted = "", False
    for ch in line:
        if ch == "'":
            quoted = not quoted
        if ch == ";" and not quoted:
            break
        out += ch
    return out.rstrip()


def numbers(arg):
    arg = re.sub(r"'(.)'", lambda m: str(ord(m[1])), arg)
    return re.sub(r"\$([0-9a-fA-F]+)", r"0x\1", arg)


def convert(line):
    label, op, arg = re.match(r"^(\w+:)?\s*(\S+)?\s*(.*)$", strip_comment(line)).groups(default="")
    op = re.sub(r"^(b\w\w)\.s$", r"\1", op)  # short branches: as finds them by itself
    low = op.lower()
    if low == "section":
        return "\t." + arg.strip()
    if low == "xdef":
        return "\t.globl " + arg
    if low == "even":
        return label + "\t.balign 2"
    if low in DATA:
        op = DATA[low]
    elif low.startswith("ds."):
        op, arg = ".space", "(%s)*%d" % (arg, SIZE[low[-1]])
    return label + "\t" + op + "\t" + numbers(arg)


with open(sys.argv[1], encoding="utf8") as source:
    lines = [convert(line.rstrip("\r\n")) for line in source]
with open(sys.argv[2], "w") as out:
    out.write("\n".join(lines) + "\n")
