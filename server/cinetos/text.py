# CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later
"""Text for the Atari: its character set, and words sent as numbers.

The Atari knows its language, the server does not. So the words of the server are sent as two bytes, 1 then 0x21 + the
number of the word, and the program takes the text from its language file. In Python a word is one character of the
private area of Unicode, so that it can be mixed with ordinary text."""

import re
import unicodedata

# Same order as SERVER in atari/tools/texts.py. Always add at the end: the programs already installed know these numbers.
WORDS = """films s_source s_rate s_frames s_sound s_stereo s_channels s_file s_gb s_mb s_kbs s_packed s_convert s_speed
s_silent s_subs s_sub s_nosubs s_bad s_forced s_deaf s_full s_track e_many e_server e_video e_end none col16 col16b
col256 fps l_fr l_en l_de l_es l_it l_ja l_nl l_pt l_sv l_da l_no l_fi l_ru l_pl l_cs l_hu l_tr l_ar l_zh l_ko""".split()
FIRST_WORD = 0xE000

ACCENTS = {"é": 0x82, "â": 0x83, "ä": 0x84, "à": 0x85, "ç": 0x87, "ê": 0x88, "ë": 0x89, "è": 0x8A, "ï": 0x8B, "î": 0x8C,
           "É": 0x90, "ô": 0x93, "ö": 0x94, "û": 0x96, "ù": 0x97, "ü": 0x81, "ñ": 0xA4, "Ç": 0x80, "À": 0xB6, "°": 0xF8}  # fmt: skip


def word(key):
    return chr(FIRST_WORD + WORDS.index(key))


def atari(text, size):
    """Exactly "size" bytes, padded with zeros. A text too long ends with "..."."""
    out = bytearray()
    for c in unicodedata.normalize("NFC", text.replace("’", "'").replace("œ", "oe").replace("–", "-")):
        if " " <= c < "\x7f":
            out.append(ord(c))
        elif c in ACCENTS:
            out.append(ACCENTS[c])
        elif FIRST_WORD <= ord(c) < FIRST_WORD + len(WORDS):
            out += bytes((1, 0x21 + ord(c) - FIRST_WORD))
        else:
            out += unicodedata.normalize("NFKD", c).encode("ascii", "ignore") or b"?"
    if len(out) > size:
        out = out[: size - 3]
        if out.endswith(b"\1"):  # half a word
            out.pop()
        out += b"..."
    return bytes(out).ljust(size, b"\0")


def number(value, digits=1):
    """ "23,976", "5". The Atari replaces the comma by the decimal sign of its language."""
    return ("%.*f" % (digits, value)).rstrip("0").rstrip(".").replace(".", ",")


def sort_key(text):
    """Without accents, capitals or leading punctuation."""
    plain = unicodedata.normalize("NFKD", text).encode("ascii", "ignore").decode().lower()
    return re.sub(r"^[^a-z0-9]+", "", plain)


def tidy(name):
    """ "My.film_2019" -> "My film 2019"."""
    return re.sub(r"\s+", " ", name.replace(".", " ").replace("_", " ")).strip()
