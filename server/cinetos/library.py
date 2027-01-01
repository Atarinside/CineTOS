# CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later
"""The folder of films: short identifiers, and pages of the list shown by the Atari."""

import os
import struct
import threading
import time
import zlib

from .settings import FILMS
from .text import atari, sort_key, tidy, word

VIDEO = {".mkv", ".mp4", ".avi", ".m4v", ".mov", ".mpg", ".mpeg", ".ts", ".m2ts", ".webm", ".wmv", ".flv", ".ogv", ".divx",
         ".vob"}  # fmt: skip
SMALLEST = 1_000_000  # bytes: smaller files are not films
PAGE = 14  # lines per page on the Atari
RELOAD = 600  # seconds before a folder is read again
FOLDER, FILM, PARENT = 0, 1, 2

_lock = threading.Lock()
_paths = {"0": ""}  # identifier -> path relative to FILMS
_folders = {}  # path -> _Folder


def identify(relative):
    """Identifier of a path: 8 hexadecimal digits, always the same. "0" is the main folder."""
    if not relative:
        return "0"
    i = "%08x" % zlib.crc32(relative.encode("utf8", "surrogateescape"))
    with _lock:
        while _paths.get(i, relative) != relative:  # two paths with the same checksum
            i = "%08x" % ((int(i, 16) + 1) & 0xFFFFFFFF)
        _paths[i] = relative
    return i


def find(i):
    """Path of an identifier, None if it does not exist. Never outside the folder of films."""
    with _lock:
        relative = _paths.get(i)
    if relative is None:  # the server was restarted: look everywhere
        for base, folders, files in os.walk(FILMS):
            for name in folders + files:
                identify(os.path.relpath(os.path.join(base, name), FILMS))
        with _lock:
            relative = _paths.get(i)
    if relative is None:
        return None
    path = os.path.realpath(os.path.join(FILMS, relative))
    return path if path == FILMS or path.startswith(FILMS + os.sep) else None


def scan(folder):
    """Names of the sub-folders and of the films."""
    folders, films = [], []
    try:
        for entry in os.scandir(folder):
            if entry.name.startswith((".", "@", "#")):  # hidden, or made by a NAS
                continue
            try:
                if entry.is_dir():
                    folders.append(entry.name)
                elif os.path.splitext(entry.name)[1].lower() in VIDEO and entry.stat().st_size > SMALLEST:
                    films.append(entry.name)
            except OSError:
                pass
    except OSError:
        pass
    return folders, films


def read_folder(folder):
    """Lines of a folder: (type, identifier, name). A sub-folder with a single film becomes this film, an empty one is
    left out."""

    def identifier(*names):
        return identify(os.path.relpath(os.path.join(folder, *names), FILMS))

    folders, files = scan(folder)
    films = [(FILM, identifier(name), tidy(os.path.splitext(name)[0])) for name in files]
    others = []
    for name in folders:
        below, inside = scan(os.path.join(folder, name))
        inside = [x for x in inside if "sample" not in x.lower()] or inside
        below = [x for x in below if any(scan(os.path.join(folder, name, x)))]
        if not below and len(inside) == 1:
            films.append((FILM, identifier(name, inside[0]), tidy(name)))
        elif below or inside:
            others.append((FOLDER, identifier(name), name))

    def key(line):
        return sort_key(line[2]), line[2]

    return sorted(others, key=key) + sorted(films, key=key)


class _Folder:
    def __init__(self):
        self.lines, self.date, self.reading = None, 0, False

    def read(self, path):
        try:
            self.lines = read_folder(path)
        except Exception as e:  # a broken disk must not stop the server
            self.lines = self.lines or []
            print("cannot read a folder:", repr(e), flush=True)
        self.date, self.reading = time.time(), False


def lines(path):
    """None while the disk has not answered yet. An old list is returned at once, and read again meanwhile."""
    with _lock:
        folder = _folders.setdefault(path, _Folder())
        start = not folder.reading and time.time() - folder.date > RELOAD
        if start:
            folder.reading = True
    if start:
        threading.Thread(target=folder.read, args=(path,), daemon=True).start()
    limit = time.time() + 0.1
    while folder.lines is None and time.time() < limit:
        time.sleep(0.02)
    return folder.lines


NOT_READY = b"FILMLST2".ljust(2048, b"\0")


def page(i, number, letter=""):
    """One page of the list, 2048 bytes (see docs/PROTOCOL.md). With "letter": the page of the first film which starts
    with it."""
    path = find(i)
    if path is None or not os.path.isdir(path):
        return None
    relative = "" if path == FILMS else os.path.relpath(path, FILMS)
    all_lines = lines(path)
    if all_lines is None:
        return NOT_READY
    if relative:
        all_lines = [(PARENT, identify(os.path.dirname(relative)), "..")] + all_lines
    selected = 0
    if letter:
        found = (k for k, x in enumerate(all_lines) if x[0] == FILM and sort_key(x[2])[:1] >= letter)
        number, selected = divmod(max(next(found, len(all_lines) - 1), 0), PAGE)
    pages = max(1, (len(all_lines) + PAGE - 1) // PAGE)
    number = min(max(number, 0), pages - 1)
    visible = all_lines[number * PAGE : (number + 1) * PAGE]
    out = b"FILMLST2" + struct.pack(">4H", len(visible), number, pages, len(all_lines))
    out += atari(os.path.basename(relative) or word("films"), 46) + struct.pack(">H", selected)
    for kind, identifier, name in visible:
        out += bytes((kind, 0)) + identifier.encode().ljust(10, b"\0") + atari(name, 116)
    return out.ljust(2048, b"\0")
