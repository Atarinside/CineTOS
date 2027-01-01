#!/usr/bin/env python3
"""texts.py LANG_FOLDER OUTPUT.h - checks the language files and makes texts.h (built-in English) from ENGLISH.LNG.

A translation is refused if a text is missing, unknown, too long for its place on the screen, uses letters the Atari
does not have, or changes the order of %d, %2, %x, %s."""
import glob
import os
import re
import sys

# The server sends these texts as one-byte words. Same order as WORDS in server/cinetos/text.py; always add at the end.
SERVER = """films s_source s_rate s_frames s_sound s_stereo s_channels s_file s_gb s_mb s_kbs s_packed s_convert s_speed
s_silent s_subs s_sub s_nosubs s_bad s_forced s_deaf s_full s_track e_many e_server e_video e_end none col16 col16b
col256 fps l_fr l_en l_de l_es l_it l_ja l_nl l_pt l_sv l_da l_no l_fi l_ru l_pl l_cs l_hu l_tr l_ar l_zh l_ko""".split()
ABOUT = ("name", "tos", "translator")  # lines which describe the file

ATARI = dict(zip("ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ", range(0x80, 0x9B)))
ATARI.update({"ß": 0x9E, "á": 0xA0, "í": 0xA1, "ó": 0xA2, "ú": 0xA3, "ñ": 0xA4, "Ñ": 0xA5, "¿": 0xA8, "¡": 0xAD,
              "ã": 0xB0, "õ": 0xB1, "Ø": 0xB2, "ø": 0xB3, "À": 0xB6, "Ã": 0xB7, "Õ": 0xB8})  # fmt: skip

# Room on the screen, in characters; 38 for the others
ROOM = {"loading": 24, "parent": 21, "resume": 24, "keys_list": 24, "keys_letter": 24, "keys_help": 24, "page": 24,
        "col16": 21, "col16b": 21, "col256": 21, "minutes": 3, "light": 10, "contrast": 10, "saturation": 10, "tint": 10,
        "reset": 7, "ok": 7, "info_set": 40, "info_net": 40, "info_ce": 40, "s_silent": 14, "s_nosubs": 14, "s_bad": 14,
        "s_subs": 11}  # fmt: skip


def atari(text):
    return bytes(ord(c) if ord(c) < 128 else ATARI[c] for c in text)


def read(path):
    texts = {}
    for line in open(path, encoding="utf8").read().split("\n"):
        line = line.strip()
        if line and line[0] != "#" and "=" in line:
            key, value = line.split("=", 1)
            texts[key.strip()] = value.strip()
    return texts


def width(key, text):
    """Length on the screen, with the longest usual numbers."""
    text = text.replace("%2", "00")
    if key in ("resume", "prepare"):
        text = text.replace("%d", "1")
    elif key in ("volume", "bright", "info_set", "info_net", "info_ce"):
        text = text.replace("%d/10", "10/10").replace("%s%d ms", "+120 ms")
    elif key == "net_addr":
        text = text.replace("%d", "192")
    if key in ("info_net", "info_ce"):
        text = text.replace("%d", "28", 2).replace("%d", "2")
    return len(text.replace("%d", "10").replace("%s", "").replace("%x", "FFFFF"))


def check(path, english, keys):
    errors, texts = [], read(path)
    if not re.fullmatch("[A-Z0-9_]{1,8}[.]LNG", os.path.basename(path)):
        errors.append("file name: 8 capital letters at most")
    errors += ["%s: unknown" % key for key in texts if key not in english]
    for key in keys:
        if key not in texts:
            errors.append("%s: missing" % key)
            continue
        text, room = texts[key], 12 if key[:2] == "l_" else ROOM.get(key, 38)
        if re.findall("%.", text) != re.findall("%.", english[key]):
            errors.append("%s: not the same %% as in English" % key)
        if any(ord(c) > 127 and c not in ATARI for c in text):
            errors.append("%s: letter unknown to the Atari" % key)
        if width(key, text) > room:
            errors.append("%s: %d characters, room for %d" % (key, width(key, text), room))
    for error in errors:
        print("%s: %s" % (path, error))
    return not errors


def c_string(text):
    return '"%s"' % "".join(chr(b) if 32 <= b < 127 and chr(b) not in '"\\' else "\\%03o" % b for b in atari(text))


def lines(items, width=116):
    out = [""]
    for item in items:
        if len(out[-1]) + len(item) > width:
            out.append("")
        out[-1] += item + ", "
    return "\n".join("  " + line.rstrip() for line in out)


folder, output = sys.argv[1:]
english = read(folder + "/ENGLISH.LNG")
keys = SERVER + [key for key in english if key not in SERVER + list(ABOUT)]
files = sorted(glob.glob(folder + "/*.LNG"))
if not all([check(path, english, keys) for path in files]):
    sys.exit(1)
with open(output, "w") as out:
    out.write("/* Made by tools/texts.py from LANG/ENGLISH.LNG - do not edit */\n")
    out.write("enum {\n%s\n  NT\n};\n" % lines("T_" + key for key in keys))
    out.write("static const char *const text_keys[NT] = {\n%s\n};\n" % lines('"%s"' % key for key in keys))
    out.write("static const char *const english_text[NT] = {\n%s};\n" % "".join("  %s,\n" % c_string(english[k]) for k in keys))
print("%d texts, %d languages" % (len(keys), len(files)))
