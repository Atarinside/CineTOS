# CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later
"""HTTP server. The addresses and the answers are described in docs/PROTOCOL.md.

An Atari with a CosmosEx does not talk to us directly: the audio module of the CosmosEx opens our addresses with ffmpeg,
and hands over "8-bit sound". So our data are dressed up as a mono .AU file at 50066 Hz, and go through without changing
by a single byte. An Atari with a network card asks for the data alone (n=1)."""

import os
import re
import socket
import struct
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

from . import cards, library, player, settings
from .library import FILM, FOLDER

AU_HEADER = b".snd" + struct.pack(">IIIII", 32, 0xFFFFFFFF, 2, 50066, 1) + b"Atari\0\0\0"
SPEED_TEST = bytes(range(256)) * 2048  # 512 KB, to measure a network card
STATE_NOT_READY = b"FILMETAT".ljust(1024, b"\0")

_lock = threading.Lock()
_tasks = {}  # key -> _Task


class _Task:
    def __init__(self):
        self.result, self.done = None, threading.Event()


def quickly(key, function, otherwise, delay=0.15):
    """The result of function() if it comes quickly, else "otherwise". Then the function goes on, and its result answers
    the next request with the same key. The CosmosEx is blocked as long as a request is not answered, and a sleeping disk
    needs several seconds to start."""
    with _lock:
        task, is_new = _tasks.get(key), key not in _tasks
        if is_new:
            task = _tasks[key] = _Task()

    def forget():
        with _lock:
            if _tasks.get(key) is task:
                del _tasks[key]

    def run():
        start = time.time()
        try:
            task.result = function()
        except Exception as e:
            print("error:", key, repr(e), flush=True)
        task.done.set()
        if time.time() - start > delay:  # somebody may come back for it, or not
            timer = threading.Timer(20, forget)
            timer.daemon = True
            timer.start()

    if is_new:
        threading.Thread(target=run, daemon=True).start()
    if not task.done.wait(delay):
        return otherwise
    forget()
    return task.result


def whole(query, name, default, low, high):
    return min(high, max(low, int(query.get(name) or default)))


def film_request(client, film, query):
    """The options of a film, from its address."""
    colours = {"13": 13, "256": 256}.get(query.get("p"), 16)
    rate = whole(query, "k", 0, 0, 2000)
    if colours == 256 and not rate:
        rate = 800  # this mode is always compressed
    image = query.get("u", "")
    return player.Request(
        client=client,
        film=film,
        ste=query.get("c") != "8",
        screen=whole(query, "v", 0, 0, 2),
        fps=1250 if query.get("f") == "1250" else 2500,
        start_ms=whole(query, "m", 0, 0, 86400000),
        light=whole(query, "l", 4, 0, 9),
        delay_ms=whole(query, "d", 30, -500, 500),
        colours=colours,
        rate=rate,
        fine=query.get("g") == "64",
        subtitle=whole(query, "s", 0, 0, 99),
        country=whole(query, "h", 2, 0, 99),
        half_tiles={"1": 1, "2": 1, "3": 2}.get(query.get("z"), 0),
        card_speed=whole(query, "w", 0, 0, 3000),
        image=image if re.fullmatch("[A-K]{3}", image) else "FFF",
    )


class Handler(BaseHTTPRequestHandler):
    disable_nagle_algorithm = True

    def log_message(self, text, *arguments):
        print(time.strftime("%H:%M:%S"), self.client_address[0], text % arguments, flush=True)

    def answer(self, data, kind="audio/basic"):
        if data is None:
            self.send_error(404)
            return
        if kind == "audio/basic":
            data = self.prefix + data
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        address = urlsplit(self.path)
        query = {name: values[0] for name, values in parse_qs(address.query).items()}
        self.prefix = b"" if query.get("n") == "1" else AU_HEADER
        try:
            if address.path == "/":
                self.home()
            elif address.path in ("/icon.png", "/icone.png"):
                with open(os.path.join(settings.HERE, "icon.png"), "rb") as icon:
                    self.answer(icon.read(), "image/png")
            elif address.path == "/t":
                self.answer(SPEED_TEST)
            elif match := re.fullmatch(r"/l/([0-9a-f]{1,8})/(\d{1,4})", address.path):
                self.list_page(match[1], int(match[2]), query.get("q", "")[:1].lower())
            elif match := re.fullmatch(r"/p/([0-9a-f]{1,8})", address.path):
                key = (match[1], query.get("c") != "8", query.get("v") == "1")
                self.answer(quickly(("card",) + key, lambda: cards.card(*key), cards.NOT_READY))
            elif match := re.fullmatch(r"/([if])/([0-9a-f]{1,8})", address.path):
                request = film_request(self.client_address[0], match[2], query)
                if match[1] == "i":
                    self.film_state(request)
                else:
                    self.film(request)
            else:
                self.send_error(404)
        except (BrokenPipeError, ConnectionResetError):
            pass  # the Atari has closed the connection
        except ValueError:
            self.send_error(400)

    def home(self):
        lines = library.lines(settings.FILMS)
        if lines is None:
            text = "Reading the folders..."
        else:
            kinds = [line[0] for line in lines]
            text = "%d films and %d folders in the list." % (kinds.count(FILM), kinds.count(FOLDER))
        self.answer(("CineTOS server is running.\n%s\n" % text).encode(), "text/plain; charset=utf-8")

    def list_page(self, folder, number, letter):
        key = ("list", folder, number, letter)
        self.answer(quickly(key, lambda: library.page(folder, number, letter), library.NOT_READY))

    @staticmethod
    def open_film(request):
        """None if there is no such film."""
        path = library.find(request.film)
        return player.get_or_start(request, path) if path and os.path.isfile(path) else None

    def film_state(self, request):
        """Starts the conversion, and says how it is going."""
        waiting = object()
        session = quickly(request, lambda: self.open_film(request), waiting)
        if session is waiting:
            self.answer(STATE_NOT_READY)
            return
        if session is None:
            self.send_error(404)
            return
        limit = time.time() + 0.15
        while not session.is_ready() and time.time() < limit:
            time.sleep(0.02)
        self.answer(session.state())

    def film(self, request):
        session = player.get(request) or self.open_film(request)
        if not session:
            self.send_error(404)
            return
        session.taken = True
        try:
            # Full packets only: the card of the Atari does not like to answer in the middle of a burst
            self.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_CORK, 1)
            self.send_response(200)
            self.send_header("Content-Type", "audio/basic")
            self.end_headers()
            self.wfile.write(self.prefix)
            self.wfile.write(session.read())  # the header of the film
            block = last = session.read()
            while block:
                self.wfile.write(block)
                block = session.read(0.25)
                while block is None:
                    self.wfile.write(session.still_picture(last))
                    session.late += 1
                    block = session.read(0.35)
                last = block or last
        finally:
            if session.late:
                print("late conversion: %d still pictures" % session.late, request.film, flush=True)
            player.forget(request, session)


def main():
    if not os.path.isdir(settings.FILMS):
        sys.exit("Folder of films not found: " + settings.FILMS)
    ThreadingHTTPServer.daemon_threads = True
    player.start()
    cards.start()
    library.lines(settings.FILMS)
    print(
        "CineTOS: films in %s, port %d, %d at the same time, %s threads, %d MB in advance, sound %s, subtitles %s"
        % (
            settings.FILMS,
            settings.PORT,
            settings.MAX_FILMS,
            settings.THREADS,
            settings.BUFFER_MB,
            " ".join(settings.AUDIO),
            settings.SUBTITLES,
        ),
        flush=True,
    )
    ThreadingHTTPServer(("", settings.PORT), Handler).serve_forever()


main()
