# CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later
"""Cards: the picture and the short text shown next to the list for the selected film.

They are made in the background by two threads. The picture is kept as a JPEG in CACHE, then reduced for each kind of
Atari: 112 points wide, 15 colours, 5 of them already used by the list."""

import collections
import hashlib
import os
import struct
import subprocess
import threading
import time

from .library import find, scan
from .media import Media, summarise
from .settings import CACHE, FILMS, POSTERS
from .text import atari, sort_key, tidy, word

WIDTH, HEIGHT = 112, 128
PICTURES = (".jpg", ".jpeg", ".png", ".webp")
# Colours 0 to 4 belong to the list. The picture may use 0 and 1, and has 5 to 14 for itself
LIST_BLACK, LIST_WHITE = (0, 0, 73), (255, 255, 255)
CACHE_VERSION = 4  # change it when the content of the cache changes

NOT_READY = (b"FILMFICH" + bytes(4)).ljust(512 + WIDTH * HEIGHT // 2, b"\0")

_changed = threading.Condition()  # protects the next two
_cards = collections.OrderedDict()  # identifier -> (lines of text, JPEG)
_requests = []  # identifiers, the last one is served first
_lock = threading.Lock()
_drawn = collections.OrderedDict()  # (identifier, STE colours?, square pixels?) -> draw()


def ffmpeg(*arguments, data=None, timeout=25):
    command = ["ffmpeg", "-v", "error", "-nostdin", "-threads", "2", *arguments]
    source = {"input": data} if data is not None else {"stdin": subprocess.DEVNULL}
    return subprocess.run(command, capture_output=True, timeout=timeout, **source).stdout


def poster_of(path):
    """Picture stored with the film: same name; or poster, folder, cover... or the only picture, when the film is alone
    in its folder; or in POSTERS, named like the film or its folder."""

    def pictures(folder):
        try:
            return sorted(n for n in os.listdir(folder) if n.lower().endswith(PICTURES) and not n.startswith("."))
        except OSError:
            return []

    def key(name):
        return sort_key(tidy(os.path.splitext(name)[0]))

    folder = os.path.dirname(path)
    names, nearby = [key(os.path.basename(path))], pictures(folder)
    for name in nearby:
        if key(name) == names[0]:
            return os.path.join(folder, name)
    if folder != FILMS and len(scan(folder)[1]) == 1:
        names.append(sort_key(os.path.basename(folder)))
        for usual in ("poster", "affiche", "folder", "cover", "movie"):
            for name in nearby:
                if usual in name.lower():
                    return os.path.join(folder, name)
        if len(nearby) == 1:
            return os.path.join(folder, nearby[0])
    for name in pictures(POSTERS):
        if key(name) in names:
            return os.path.join(POSTERS, name)
    return None


def picture_from_film(media):
    """A frame which is neither black nor too dark."""
    jpeg = ["-frames:v", "1", "-c:v", "mjpeg", "-q:v", "3", "-f", "image2pipe", "pipe:1"]
    kept = b""
    for part in (0.2, 0.35, 0.5, 0.08, 0):
        filters = "scale=480:'2*trunc(240/dar)'," + media.tone_mapping("yuv420p") + "thumbnail=3,format=yuvj420p"
        seek = ["-ss", "%.2f" % (media.duration * part), "-skip_frame", "nokey", "-i", media.path]
        try:
            found = ffmpeg(*seek, "-map", "0:V:0", "-an", "-sn", "-vf", filters, *jpeg)
        except subprocess.TimeoutExpired:
            break
        if not found:
            continue
        grey = ffmpeg(
            "-i", "pipe:0", "-vf", "scale=32:20,format=gray", "-f", "rawvideo", "pipe:1", data=found, timeout=10
        )
        kept = kept or found
        if grey and sum(grey) / len(grey) > 38:
            return found
    return kept


def make_card(path):
    """(lines of text, JPEG or b"")"""
    media = Media(path)
    if not media.video:
        return [word("s_bad")], b""
    jpeg = ["-vf", "scale='min(480,iw)':-2,format=yuvj420p", "-frames:v", "1", "-c:v", "mjpeg", "-q:v", "3"]
    jpeg += ["-f", "image2pipe", "pipe:1"]
    poster, picture = poster_of(path), b""
    if poster:
        picture = ffmpeg("-i", poster, *jpeg)
    if not picture and media.cover is not None:
        picture = ffmpeg("-i", path, "-map", "0:%d" % media.cover, *jpeg)
    return summarise(media), picture or picture_from_film(media)


def cache_name(path):
    """Changes with the film, and with its poster."""
    try:
        film, poster = os.stat(path), poster_of(path)
        poster_date = os.path.getmtime(poster) if poster else 0
    except OSError:
        return None
    key = "%d|%s|%d|%d|%s|%d" % (CACHE_VERSION, path, film.st_size, film.st_mtime, poster, poster_date)
    return os.path.join(CACHE, hashlib.sha1(key.encode("utf8", "surrogateescape")).hexdigest()[:20])


def cached_card(path):
    """make_card(), or the same thing from the cache. Works without a cache folder."""
    name = cache_name(path)
    try:
        with open(name + ".txt", encoding="utf8") as text, open(name + ".jpg", "rb") as picture:
            return text.read().split("\n"), picture.read()
    except (OSError, TypeError):
        pass
    card = make_card(path)
    try:
        with open(name + ".jpg", "wb") as picture, open(name + ".txt", "w", encoding="utf8") as text:
            picture.write(card[1])
            text.write("\n".join(card[0]))
    except (OSError, TypeError):
        pass
    return card


def worker():
    while True:
        with _changed:
            while not _requests:
                _changed.wait()
            i = _requests.pop()
            if i in _cards:
                continue
        card = [word("s_bad")], b""
        try:
            path = find(i)
            if path and os.path.isfile(path):
                card = cached_card(path)
        except Exception as e:  # a strange file must not stop the thread
            print("cannot make the card of", i, repr(e), flush=True)
        with _changed:
            _cards[i] = card
            while len(_cards) > 400:
                _cards.popitem(last=False)
            _changed.notify_all()


def distance(a, b):
    return 3 * (a[0] - b[0]) ** 2 + 6 * (a[1] - b[1]) ** 2 + 2 * (a[2] - b[2]) ** 2


def choose_colours(rgb, hardware):
    """Ten colours for a picture, added to the two of the list: first the ones which are missing most, then k-means."""
    bins = collections.Counter(zip(*([x >> 3 for x in rgb[c::3]] for c in range(3))))
    points = [(tuple(c * 255 / 31 for c in colour), weight) for colour, weight in bins.items()]
    palette = [LIST_BLACK, LIST_WHITE]
    missing = [min(distance(p, q) for q in palette) for p, _ in points]
    for _ in range(10):
        new = points[max(range(len(points)), key=lambda i: missing[i] * points[i][1] ** 0.6)][0]
        palette.append(new)
        missing = [min(m, distance(p, new)) for m, (p, _) in zip(missing, points)]
    for _ in range(6):
        sums = [[0, 0, 0, 0] for _ in palette]
        for p, weight in points:
            s = sums[min(range(12), key=lambda k: distance(p, palette[k]))]
            for c in range(3):
                s[c] += p[c] * weight
            s[3] += weight
        for k in range(2, 12):
            if sums[k][3]:
                palette[k] = tuple(hardware(v / sums[k][3]) for v in sums[k][:3])
    return [tuple(hardware(v) for v in colour) for colour in palette[2:]]


def draw(jpeg, ste, square):
    """(height, palette: 10 words, picture: 4 interleaved bit planes) with error diffusion. ste: 4096 colours instead of
    512; square: VGA screen, where the points are nearly square."""
    ratio = (4 / 3 if square else 1.475) / 1.6  # width of a point / its height
    box = {"r": ratio, "w": WIDTH, "h": HEIGHT}
    filters = (
        "scale='if(gt(iw/ih/%(r)f,%(w)d/%(h)d),%(w)d,max(16,trunc(%(h)d*iw/ih/%(r)f)))'"
        ":'if(gt(iw/ih/%(r)f,%(w)d/%(h)d),max(8,trunc(%(w)d*ih/iw*%(r)f)),%(h)d)':flags=area,"
        "eq=gamma=1.15:saturation=1.1,pad=%(w)d:'8*ceil(ih/8)':(ow-iw)/2:0:color=0x000049,format=rgb24" % box
    )
    rgb = ffmpeg("-i", "pipe:0", "-frames:v", "1", "-vf", filters, "-f", "rawvideo", "pipe:1", data=jpeg, timeout=10)
    height = len(rgb) // (WIDTH * 3)
    if not height:
        return 0, bytes(20), b""
    top = 15 if ste else 7  # highest level of a component
    colours = choose_colours(rgb, lambda v: round(v * top / 255) * 255 / top)
    table = [(0, LIST_BLACK), (1, LIST_WHITE)] + [(5 + k, colour) for k, colour in enumerate(colours)]

    palette = b""
    for colour in colours:
        levels = [round(v * top / 255) for v in colour]
        if ste:  # its lowest bit is stored at the top
            levels = [v >> 1 | (v & 1) << 3 for v in levels]
        palette += struct.pack(">H", levels[0] << 8 | levels[1] << 4 | levels[2])

    planes = bytearray()
    below = [[0.0] * 3 for _ in range(WIDTH + 2)]
    for y in range(height):
        errors, below = below, [[0.0] * 3 for _ in range(WIDTH + 2)]
        row = []
        for x in range(WIDTH):
            at = (y * WIDTH + x) * 3
            if rgb[at] == 0 and rgb[at + 1] == 0 and rgb[at + 2] in (72, 73, 74):  # margin: colour of the list
                row.append(0)
                continue
            wanted = [min(255, max(0, rgb[at + c] + errors[x + 1][c])) for c in range(3)]
            index, colour = min(table, key=lambda entry: distance(wanted, entry[1]))
            row.append(index)
            for c in range(3):  # Floyd-Steinberg, slightly reduced
                error = (wanted[c] - colour[c]) * 0.9
                if x < WIDTH - 1:
                    errors[x + 2][c] += error * 7 / 16
                below[x][c] += error * 3 / 16
                below[x + 1][c] += error * 5 / 16
                below[x + 2][c] += error / 16
        for x in range(0, WIDTH, 16):
            for plane in range(4):
                planes += struct.pack(">H", sum((row[x + i] >> plane & 1) << (15 - i) for i in range(16)))
    return height, palette, bytes(planes)


def card(i, ste, square):
    """Answer for the Atari (see docs/PROTOCOL.md). Comes back quickly: "not ready" if the card is still being made."""
    limit = time.time() + 0.12
    with _changed:
        if i not in _cards:
            if i in _requests:
                _requests.remove(i)
            _requests.append(i)
            del _requests[:-6]  # the user moves through the list: only the last films matter
            _changed.notify_all()
            while i not in _cards and time.time() < limit:
                _changed.wait(0.03)
        found = _cards.get(i)
    if not found:
        return NOT_READY
    lines, jpeg = found
    key = (i, ste, square)
    drawing = _drawn.get(key)
    if drawing is None:
        drawing = (0, bytes(20), b"")
        if jpeg:
            try:
                drawing = draw(jpeg, ste, square)
            except Exception as e:  # the text is enough
                print("cannot draw the picture of", i, repr(e), flush=True)
        with _lock:
            _drawn[key] = drawing
            while len(_drawn) > 200:
                _drawn.popitem(last=False)
    height, palette, planes = drawing
    out = (b"FILMFICH" + struct.pack(">2H", 1, height) + palette).ljust(64, b"\0")
    for line in (lines + [""] * 6)[:6]:
        out += atari(line, 14) + b"\0\0"
    return out.ljust(512, b"\0") + planes.ljust(WIDTH * HEIGHT // 2, b"\0")


def start():
    for _ in range(2):
        threading.Thread(target=worker, daemon=True).start()
