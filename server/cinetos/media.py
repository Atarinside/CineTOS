# CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later
"""What a film contains: streams, languages, subtitles, and the information shown on the Atari."""

import collections
import json
import os
import re
import subprocess

from .settings import AUDIO, SUBTITLES
from .text import number, word

CODECS = {"h264": "H.264", "hevc": "H.265", "mpeg4": "MPEG-4", "msmpeg4v3": "DivX 3", "mpeg2video": "MPEG-2", "vp9": "VP9",
          "vp8": "VP8", "av1": "AV1", "wmv3": "WMV", "vc1": "VC-1", "ac3": "AC-3", "eac3": "E-AC-3", "aac": "AAC",
          "mp3": "MP3", "mp2": "MP2", "dts": "DTS", "truehd": "TrueHD", "flac": "FLAC", "opus": "Opus",
          "vorbis": "Vorbis"}  # fmt: skip

# Two-letter code -> codes found in the files
LANGUAGES = {"fr": ("fre", "fra"), "en": ("eng",), "de": ("ger", "deu"), "es": ("spa",), "it": ("ita",), "ja": ("jpn",),
             "nl": ("dut", "nld"), "pt": ("por",), "sv": ("swe",), "da": ("dan",), "no": ("nor", "nob"), "fi": ("fin",),
             "ru": ("rus",), "pl": ("pol",), "cs": ("cze", "ces"), "hu": ("hun",), "tr": ("tur",), "ar": ("ara",),
             "zh": ("chi", "zho"), "ko": ("kor",)}  # fmt: skip
SHORT = {code: short for short, codes in LANGUAGES.items() for code in codes + (short,)}

# Country code of the TOS -> language: USA, Germany, France, UK, Spain, Italy, Sweden, Switzerland (French, German)...
TOS_LANGUAGES = ["en", "de", "fr", "en", "es", "it", "sv", "fr", "de", "tr", "fi", "no", "da", "", "nl", "cs", "hu"]

TEXT_SUBTITLES = {"subrip", "srt", "ass", "ssa", "mov_text", "webvtt", "text"}
PICTURE_SUBTITLES = {"hdmv_pgs_subtitle", "dvd_subtitle", "dvb_subtitle"}
TEXT, PICTURES = 1, 2
HDR = ("smpte2084", "arib-std-b67")

# index: among the subtitle streams; language: as written in the file; short: two letters, or ""
Subtitle = collections.namedtuple("Subtitle", "index kind name forced short")

FIELDS = (
    "format=duration,size,bit_rate,format_name"
    ":stream=codec_type,codec_name,color_transfer,width,height,avg_frame_rate,pix_fmt,channels,channel_layout,sample_rate"
    ":stream_disposition=attached_pic,default,forced:stream_tags=language,title"
)


class Media:
    """Result of ffprobe for one file."""

    def __init__(self, path):
        self.path = path
        try:
            command = ["ffprobe", "-v", "error", "-show_entries", FIELDS, "-of", "json", path]
            found = json.loads(subprocess.run(command, capture_output=True, timeout=30).stdout or b"{}")
        except (subprocess.TimeoutExpired, ValueError):
            found = {}
        self.streams = found.get("streams", [])
        container = found.get("format", {})
        self.duration = float(container.get("duration") or 0)
        self.size = int(container.get("size") or 0)
        self.bit_rate = int(container.get("bit_rate") or 0)
        videos = [s for s in self.streams if s.get("codec_type") == "video"]
        films = [s for s in videos if not s.get("disposition", {}).get("attached_pic")]
        self.video = films[0] if films else None  # None: nothing to show
        self.cover = next((k for k, s in enumerate(self.streams) if s in videos and s not in films), None)
        self.audio = [s for s in self.streams if s.get("codec_type") == "audio"]
        self.subtitles = list_subtitles(self.streams)

    @property
    def is_hdr(self):
        return self.video.get("color_transfer") in HDR

    def tone_mapping(self, pixels):
        """ffmpeg filters which bring an HDR film back to ordinary colours."""
        if not self.is_hdr:
            return ""
        return (
            "zscale=t=linear:npl=100,format=gbrpf32le,tonemap=hable:desat=0,zscale=p=bt709:t=bt709:m=bt709:r=tv,"
            "format=%s," % pixels
        )

    @property
    def rate(self):
        """Pictures per second."""
        top, bottom = (self.video.get("avg_frame_rate") or "0/1").split("/")
        return float(top) / float(bottom) if float(bottom or 0) else 0

    def choose_audio(self):
        """Number of the sound track, in the order of preference of the settings. None for a silent film."""
        for wanted in AUDIO:
            if wanted == "original":
                break
            for k, stream in enumerate(self.audio):
                language = language_of(stream)
                if wanted in (SHORT.get(language), language):
                    return k
        for k, stream in enumerate(self.audio):
            if stream.get("disposition", {}).get("default"):
                return k
        return 0 if self.audio else None


def language_of(stream):
    return stream.get("tags", {}).get("language", "").lower()


def codec_name(stream):
    return CODECS.get(stream["codec_name"], stream["codec_name"])


def list_subtitles(streams):
    """The 15 first tracks we can show."""
    found = []
    for k, stream in enumerate(s for s in streams if s.get("codec_type") == "subtitle"):
        codec = stream.get("codec_name")
        if codec not in TEXT_SUBTITLES and codec not in PICTURE_SUBTITLES:
            continue
        title, language = stream.get("tags", {}).get("title", "").strip(), language_of(stream)
        forced = bool(stream.get("disposition", {}).get("forced")) or bool(re.search(r"forc", title, re.I))
        if language in ("", "und"):  # the title often says it
            if re.search(r"\b(fr|vff?|vfq|fran[cç]ais|french)\b", title, re.I):
                language = "fre"
            elif re.search(r"\b(en|eng|english|anglais)\b", title, re.I):
                language = "eng"
        short = SHORT.get(language, "")
        if short:
            name = word("l_" + short)
        elif language not in ("", "und"):
            name = language
        else:
            name = "%s %d" % (word("s_track"), len(found) + 1)
        if forced:
            name += " " + word("s_forced")
        elif re.search(r"sdh|sourd|malentend|hearing", title, re.I):
            name += " " + word("s_deaf")
        elif re.search(r"full|complet", title, re.I):
            name += " " + word("s_full")
        found.append(Subtitle(k, TEXT if codec in TEXT_SUBTITLES else PICTURES, name, forced, short))
    return found[:15]


def choose_subtitle(tracks, wanted, country):
    """Number of the track from 1, or 0 for none. wanted = 99 leaves the choice to the settings: by default the forced
    track in the language of the TOS, or else in English."""
    if wanted != 99:
        return wanted if wanted <= len(tracks) else 0
    if SUBTITLES == "none":
        return 0
    language = TOS_LANGUAGES[country] if country < len(TOS_LANGUAGES) else ""
    choices = [(language, True), ("en", True)]
    if SUBTITLES == "full":
        choices.insert(0, (language, False))
    for language, forced in choices:
        for k, track in enumerate(tracks):
            if language and track.short == language and track.forced == forced:
                return k + 1
    return 0


def describe(media, audio, fps, colours):
    """Five lines of 39 characters: the source, then what the Atari gets. fps: x 100."""
    video = media.video
    lines = [
        "%s %s %dx%d%s"
        % (
            word("s_source"),
            codec_name(video),
            video.get("width", 0),
            video.get("height", 0),
            " 10 bits" if "10" in video.get("pix_fmt", "") else "",
        ),
        "%s %s %s%s" % (word("s_rate"), number(media.rate, 3), word("s_frames"), ", HDR" if media.is_hdr else ""),
    ]
    if audio is None:
        lines.append("%s %s" % (word("s_sound"), word("none")))
    else:
        stream = media.audio[audio]
        channels, short = stream.get("channels", 0), SHORT.get(language_of(stream))
        layout = {1: "mono", 2: word("s_stereo"), 6: "5.1", 8: "7.1"}.get(
            channels, "%d %s" % (channels, word("s_channels"))
        )
        khz = number(int(stream.get("sample_rate") or 0) / 1000)
        language = ", " + word("l_" + short) if short else ""
        lines.append("%s %s %s, %s kHz%s" % (word("s_sound"), codec_name(stream), layout, khz, language))
    kind = os.path.splitext(media.path)[1][1:].upper()
    size, rate = number(media.size / 1e9, 2), number(media.bit_rate / 1e6)
    lines.append("%s %s, %s %s, %s Mb/s" % (word("s_file"), kind, size, word("s_gb"), rate))
    mode = word({16: "col16", 13: "col16b"}.get(colours, "col256"))
    lines.append("Atari : %s, %s %s" % (mode, number(fps / 100), word("fps")))
    return lines


def definition(width, height):
    if width > 2600 or height > 1500:
        return "4K"
    if width > 1300 or height > 730:
        return "1080p"
    if width > 1000 or height > 580:
        return "720p"
    return "%dx%d" % (width, height)


def summarise(media):
    """Six short lines for the list: duration, picture, rate, sound, subtitles, size."""
    video, minutes = media.video, round(media.duration / 60)
    if minutes >= 60:
        duration = "%d h %02d" % divmod(minutes, 60)
    else:
        duration = "%d min" % minutes if minutes else "%d s" % media.duration
    size = definition(video.get("width", 0), video.get("height", 0))
    lines = [
        duration,
        "%s %s%s" % (codec_name(video), size, " HDR" if media.is_hdr else ""),
        "%s %s" % (number(media.rate, 3), word("fps")),
    ]
    audio = media.choose_audio()
    if audio is None:
        lines.append(word("s_silent"))
    else:
        stream = media.audio[audio]
        codec, channels = stream["codec_name"], stream.get("channels", 0)
        codec = CODECS.get(codec, "PCM" if codec.startswith("pcm") else codec[:8])
        layout = {1: "mono", 2: "2.0", 6: "5.1", 8: "7.1"}.get(channels, "%dv" % channels)
        lines.append("%s %s %s" % (codec, layout, SHORT.get(language_of(stream), "")))
    count = len(media.subtitles)
    lines.append("%d %s" % (count, word("s_subs" if count > 1 else "s_sub")) if count else word("s_nosubs"))
    if media.size > 1e9:
        lines.append("%s %s" % (number(media.size / 1e9), word("s_gb")))
    else:
        lines.append("%d %s" % (media.size / 1e6, word("s_mb")))
    return lines
