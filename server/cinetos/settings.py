# CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later
"""Settings, read once from the environment (Docker variables). The names used before version 2.1 still work."""

import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))


def _text(names, default):
    for name in names:
        value = os.environ.get(name, "").strip()
        if value:
            return value
    return default


def _number(names, default, low, high):
    value = _text(names, str(default))
    try:
        number = int(value)
    except ValueError:
        print("%s: %r is not a number, using %d" % (names[0], value, default), flush=True)
        number = default
    return min(high, max(low, number))


def _folder(names, *places):
    """A variable, or else the first place which exists."""
    return _text(names, next((p for p in places if os.path.isdir(p)), places[0]))


FILMS = os.path.realpath(_text(["FILMS"], "/films"))
CACHE = _text(["CACHE"], "/cache")  # optional: keeps the pictures of the list
POSTERS = _folder(["POSTERS", "AFFICHES"], "/posters", "/affiches")  # optional: pictures named like the films
PORT = _number(["PORT"], 8321, 1, 65535)
MAX_FILMS = _number(["MAX_FILMS"], 3, 1, 16)  # conversions at the same time
THREADS = str(_number(["THREADS", "FILS"], 4, 1, 32))  # decoding threads per film
BUFFER_MB = _number(["BUFFER_MB", "RESERVE_MO"], 24, 8, 256)  # film converted in advance, per player

# In order of preference; "original" (or the French "vo") is the default track of the film
AUDIO = [x for x in re.split(r"[\s,;]+", _text(["AUDIO", "LANGUE_SON"], "original").lower()) if x]
AUDIO = ["original" if x == "vo" else x for x in AUDIO]

# At the start of a film: forced, full or none
SUBTITLES = _text(["SUBTITLES", "SOUS_TITRES"], "forced").lower()
SUBTITLES = {"forces": "forced", "complets": "full", "aucun": "none"}.get(SUBTITLES, SUBTITLES)
