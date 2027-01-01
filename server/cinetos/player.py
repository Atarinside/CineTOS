# CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later
"""One film being converted: ffmpeg decodes, the encoder makes the film for the Atari, and some of it is kept in advance.

ffmpeg (picture, text subtitles)  ->  encoder  ->  Session.blocks  ->  Atari
ffmpeg (sound)                    ->"""

import collections
import fcntl
import os
import struct
import subprocess
import threading
import time

from .media import TEXT, Media, choose_subtitle, describe
from .settings import BUFFER_MB, HERE, MAX_FILMS, THREADS
from .text import atari, number, tidy, word

ENCODER = os.path.join(os.path.dirname(HERE), "encoder", "encoder")
HEADER = 32768  # bytes at the start of a film
IDLE = 60  # seconds before a film nobody reads is stopped

# Low frequencies are cut and peaks limited: the speaker of an Atari crackles otherwise. The limiter comes last.
SOUND = (
    "aformat=channel_layouts=mono,aresample=48000:async=1:first_pts=0,highpass=f=90,dynaudnorm=f=500:g=15:p=0.75:m=12,"
    "alimiter=limit=0.8:attack=5:release=120:level=0,aresample=25033:filter_size=64"
)

# Everything the Atari asks for. See docs/PROTOCOL.md
Request = collections.namedtuple(
    "Request",
    "client film ste screen fps start_ms light delay_ms colours rate fine subtitle country half_tiles card_speed image",
)

_slots = threading.BoundedSemaphore(MAX_FILMS)
_lock = threading.Lock()
_sessions = {}  # Request -> Session


def high_pipe():
    """A pipe whose descriptors are above 20: the shell can copy them to 3 and 4 without overwriting one of them."""
    ends = []
    for end in os.pipe():
        ends.append(fcntl.fcntl(end, fcntl.F_DUPFD_CLOEXEC, 20))
        os.close(end)
    return ends


def atari_work(request):
    """What the Atari needs, in microseconds, measured on real machines: per KB read, per tile written, per row copied;
    then the time allowed per picture, and the number of pictures it has in reserve."""
    if request.half_tiles < 2 or not request.card_speed:
        return []
    per_kb = 1120000 // max(100, request.card_speed)
    per_tile, per_row = (48, 1090) if request.fine else (25, 1000)  # Falcon, TT
    per_picture = 100000000 // request.fps * 90 // 100
    return [per_kb, per_tile, per_row, per_picture, 7]


class Session:
    def __init__(self, path, request):
        self.path, self.request = path, request
        self.picture_size = {(16, 2500): 33280, (16, 1250): 34304, (13, 2500): 33792, (13, 1250): 34816}.get(
            (request.colours, request.fps), 66000
        )  # when it is not compressed
        self.advance = BUFFER_MB << 20
        if request.rate:
            self.advance = max(1 << 20, min(self.advance, request.rate * 1024 * 30))
        self.information, self.subtitles, self.subtitle = [], [], 0
        self.duration, self.error = 0, ""
        self.first_picture = self.pictures = self.speed = 0
        self.changed = threading.Condition()  # protects the next four
        self.blocks, self.size = collections.deque(), 0
        self.finished = self.stopped = False
        self.processes = []
        self.seen, self.taken, self.late = time.time(), False, 0
        threading.Thread(target=self.convert, daemon=True).start()

    # --- for the Atari ---

    def is_ready(self):
        """Two seconds in advance, or a few pictures of a compressed film."""
        rate = self.request.rate
        with self.changed:
            enough = rate * 1024 * 2 if rate else 33280 * 50
            return self.finished or self.size > enough or (rate and self.pictures > 4 * self.request.fps / 100)

    def read(self, timeout=None):
        """Next block: the header, then one picture each time. b"" at the end, None if nothing came in time."""
        limit = None if timeout is None else time.time() + timeout
        with self.changed:
            while not self.blocks and not self.finished and not self.stopped:
                if limit is not None and time.time() >= limit:
                    return None
                self.changed.wait(1 if limit is None else min(1, max(0.01, limit - time.time())))
            if not self.blocks or self.stopped:
                return b""
            block = self.blocks.popleft()
            self.size -= len(block)
            self.changed.notify_all()
            return block

    def still_picture(self, block):
        """Silence and no movement, sent when the conversion is late: the Atari and the CosmosEx always get an answer."""
        if not self.request.rate:
            sound = int.from_bytes(block[32032:32034], "big")
            return (block[:32034] + bytes(sound) + block[32034 + sound :]) * 2
        sound = int.from_bytes(block[6:8], "big")
        blocks = (256 + sound + 511) // 512
        return (
            block[:2] + struct.pack(">4H", blocks - 1, 0, sound, 0) + block[10:128] + bytes(blocks * 512 - 128)
        ) * 25

    def state(self):
        """Answer to "is my film ready?", 1024 bytes (see docs/PROTOCOL.md)."""
        code = 2 if self.error else 1 if self.is_ready() else 0
        lines = list(self.information)
        if lines:
            rate = self.request.rate or round(self.picture_size * self.request.fps / 102400)
            line = "%s %d %s" % (word("s_packed" if self.request.rate else "s_convert"), rate, word("s_kbs"))
            lines.append(line + (", %s %s" % (number(self.speed), word("s_speed")) if self.speed else ""))
        title = tidy(os.path.splitext(os.path.basename(self.path))[0])
        out = b"FILMETAT" + struct.pack(">3I", code, int(self.duration), self.size >> 10)
        out = (out + atari(title, 52) + atari(self.error, 52)).ljust(128, b"\0")
        for line in (lines + [""] * 6)[:6]:
            out += atari(line, 39) + b"\0"
        out = out.ljust(512, b"\0") + struct.pack(">2H", len(self.subtitles), self.subtitle)
        for track in self.subtitles:
            out += atari(track.name, 29) + b"\0"
        return out.ljust(1024, b"\0")

    def stop(self):
        with self.changed:
            self.stopped = True
            self.changed.notify_all()
        for process in list(self.processes):
            if process.poll() is None:
                process.kill()

    # --- conversion, in its own thread ---

    def convert(self):
        has_slot = _slots.acquire(timeout=5)
        try:
            if has_slot:
                self.run()
            else:
                self.error = word("e_many")
        except Exception as e:
            self.error = word("e_server")
            print("error:", self.path, repr(e), flush=True)
        finally:
            for process in self.processes:
                if process.poll() is None:
                    process.kill()
                process.wait()
            if has_slot:
                _slots.release()
            with self.changed:
                self.finished = True
                self.changed.notify_all()

    def launch(self, command, **options):
        process = subprocess.Popen(command, start_new_session=True, **options)
        self.processes.append(process)

        return process

    def run(self):
        request, media = self.request, Media(self.path)
        start = request.start_ms / 1000
        self.duration = media.duration
        if not media.video:
            self.error = word("e_video")
            return
        pictures = int(max(0, media.duration - start) * request.fps / 100) if media.duration else 0x7FFFFF
        if pictures < 1:
            self.error = word("e_end")
            return
        audio = media.choose_audio()
        self.subtitles = media.subtitles
        self.subtitle = choose_subtitle(media.subtitles, request.subtitle, request.country)
        self.information = describe(media, audio, request.fps, request.colours)
        track = self.subtitles[self.subtitle - 1] if self.subtitle else None

        picture_out, picture_in = high_pipe()
        sound_out, sound_in = high_pipe()
        text_out, text_in = high_pipe() if track and track.kind == TEXT else (None, None)
        # One ffmpeg per stream: none can block the other, even if the file is badly interleaved or silent
        source = ["ffmpeg", "-v", "error", "-nostdin", "-threads", THREADS]
        if int(media.video.get("width") or 0) > 2000:
            source += ["-skip_loop_filter", "all"]  # 4K: this finishing does not show once reduced to 320 points
        source += (["-ss", str(start)] if start else []) + ["-i", self.path]
        self.launch(
            source + self.picture_options(media, track, text_in),
            stdin=subprocess.DEVNULL,
            stdout=picture_in,
            pass_fds=(text_in,) if text_in else (),
        )
        if audio is not None:
            options = [
                "-map",
                "0:a:%d" % audio,
                "-vn",
                "-sn",
                "-dn",
                "-ac",
                "1",
                "-af",
                SOUND,
                "-f",
                "s16le",
                "pipe:1",
            ]
            self.launch(source + options, stdin=subprocess.DEVNULL, stdout=sound_in)
        encoder = self.launch_encoder(pictures, track, picture_out, sound_out, text_out)
        for end in (picture_out, picture_in, sound_out, sound_in, text_out, text_in):
            if end is not None:
                os.close(end)
        with encoder.stdout:
            self.store(encoder.stdout)

    def picture_options(self, media, track, text_in):
        """ffmpeg options: 320x200 pictures, 16 bits per component, black bars, subtitles."""
        # The points of an Atari are not square: 320x200 is a 4/3 picture on the VGA screen of a TT, about 1.475 on an
        # ST at 50 Hz, and the real 320/200 in the 256-colour modes
        shape = {0: 1.475, 1: 4 / 3}.get(self.request.screen, 1.6)
        size = (
            "scale='if(gt(dar,%(s)f),320,2*trunc(160*dar/%(s)f))':'if(gt(dar,%(s)f),2*trunc(100*%(s)f/dar),200)'"
            ":flags=bilinear,format=yuv444p10le" % {"s": shape}
        )
        filters = "fps=%s:start_time=0,%s,%spad=320:200:(ow-iw)/2:(oh-ih)/2,setsar=1" % (
            self.request.fps / 100,
            size,
            media.tone_mapping("yuv444p10le"),
        )
        output = ["-pix_fmt", "rgb48le", "-f", "rawvideo", "pipe:1"]
        if track and track.kind != TEXT:
            # Picture subtitles: enlarged by half, put under the film in a picture twice as high
            height = round(480 / (16 / 9) * shape / 1.6 / 2) * 2
            graph = (
                "[0:V:0]%s,pad=320:400:0:0:black[v];"
                "[0:s:%d]scale=480:%d:flags=area,pad=480:max(ih\\,200):0:oh-ih:color=black@0,crop=320:200:80:ih-200[s];"
                "[v][s]overlay=0:200:format=rgb:eof_action=pass[o]" % (filters, track.index, height)
            )
            return ["-filter_complex", graph, "-map", "[o]", "-an"] + output
        options = ["-map", "0:V:0", "-an", "-sn", "-dn", "-vf", filters] + output
        if track:
            # Text: given by the same ffmpeg along the film, without reading the whole file first
            options += ["-map", "0:s:%d" % track.index, "-c:s", "srt", "-output_ts_offset", "3600"]
            options += ["-flush_packets", "1", "-f", "srt", "pipe:%d" % text_in]
        return options

    def launch_encoder(self, pictures, track, picture_out, sound_out, text_out):
        request = self.request
        levels = 64 if request.fine else 16 if request.ste else 8
        gamma = round(100 * 1.15 ** (request.light - 2))
        command = [ENCODER, request.colours, levels, request.fps, pictures, gamma, request.delay_ms, request.rate]
        command += [track.kind if track else 0, request.half_tiles, 16] + atari_work(request)
        # The encoder expects the sound on descriptor 3 and the text on 4
        redirect = "exec 3<&%d" % sound_out + (" 4<&%d" % text_out if text_out else "") + '; exec "$@"'
        return self.launch(
            ["bash", "-c", redirect, "encoder"] + [str(x) for x in command],
            env=dict(os.environ, IMAGE=request.image),
            stdin=picture_out,
            stdout=subprocess.PIPE,
            pass_fds=(sound_out,) + ((text_out,) if text_out else ()),
        )

    def store(self, film):
        """Cuts the output of the encoder into pictures."""
        header = film.read(HEADER)
        if len(header) < HEADER:
            return
        self.add(header)
        while True:
            if self.request.rate:  # 512 bytes which give the length of the rest
                block = film.read(512)
                if len(block) < 512:
                    return
                block += film.read(512 * int.from_bytes(block[2:4], "big"))
            else:
                block = film.read(self.picture_size)
                if len(block) < self.picture_size:
                    return
            self.first_picture = self.first_picture or time.time()
            self.pictures += 1
            elapsed = time.time() - self.first_picture
            if (
                self.size < self.advance - 80000 and elapsed > 0.2
            ):  # when the buffer is full, it only follows the film
                self.speed = self.pictures / (self.request.fps / 100) / elapsed
            if not self.add(block):
                return

    def add(self, block):
        with self.changed:
            while self.size > self.advance and not self.stopped:
                self.changed.wait(1)
            if self.stopped:
                return False
            self.blocks.append(block)
            self.size += len(block)
            self.changed.notify_all()
            return True


def get(request):
    """The session already prepared for this request, if the film has not started yet."""
    with _lock:
        session = _sessions.get(request)
        return session if session and not session.taken and not session.stopped else None


def get_or_start(request, path):
    with _lock:
        session = _sessions.get(request)
        if session and (session.taken or session.stopped):
            session = None
        for key, other in list(_sessions.items()):  # one film per Atari
            if other is not session and not other.taken and key.client == request.client:
                other.stop()
                del _sessions[key]
        if not session:
            session = _sessions[request] = Session(path, request)
        session.seen = time.time()
        return session


def forget(request, session):
    session.stop()
    with _lock:
        if _sessions.get(request) is session:
            del _sessions[request]


def stop_idle_sessions():
    while True:
        time.sleep(20)
        with _lock:
            for key, session in list(_sessions.items()):
                if not session.taken and time.time() - session.seen > IDLE:
                    session.stop()
                    del _sessions[key]


def start():
    threading.Thread(target=stop_idle_sessions, daemon=True).start()
