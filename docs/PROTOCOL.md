# Protocol between the Atari and the server

Plain HTTP, `GET` only, port 8321. Numbers are big-endian. Texts are in the Atari character set and padded with zeros.

- `n=1`: the data alone, for an Atari with a network card. Without it, a 32-byte `.AU` header comes first: the audio module
  of the CosmosEx opens the address with ffmpeg and believes it is a sound file.
- **Words.** In the texts, byte 1 followed by `0x21 + N` stands for word number N, which the Atari takes from its language
  file. The list is in `server/cinetos/text.py` and `atari/tools/texts.py`.
- **The answers come quickly**, in less than about 0.3 s, if necessary with "not ready yet": a CosmosEx which waits for an
  answer blocks the whole ACSI bus, and a sleeping disk needs several seconds to start. The Atari then asks again.

## `/l/FOLDER/PAGE?q=LETTER` - list, 2048 bytes

`FOLDER` is an identifier, `0` for the main folder. With `q`, the page of the first film starting with this letter.

| Offset | Content |
|---|---|
| 0 | `FILMLST2` |
| 8 | lines on this page (14 at most), page, number of pages (0: not ready yet), total number of lines: 4 words |
| 16 | title of the folder, 46 bytes |
| 62 | selected line (word) |
| 64 | 128 bytes per line: type (0 folder, 1 film, 2 parent folder), 0, identifier (10 bytes), name (116 bytes) |

## `/p/FILM?c=&v=` - card of a film, 7680 bytes

`c=8` for an ST (512 colours), 16 for the others; `v=1` on a VGA screen.

| Offset | Content |
|---|---|
| 0 | `FILMFICH` |
| 8 | 1 if it is ready (word) |
| 10 | height of the picture (word), 0 if there is none |
| 12 | 10 colour words, for colours 5 to 14. The picture also uses 0 and 1, which belong to the list |
| 64 | 6 texts of 16 bytes |
| 512 | picture: 112 points wide, 4 interleaved bit planes |

## `/i/FILM?...` - prepare a film, 1024 bytes

Starts the conversion. The Atari asks again until the film is ready.

| Option | Meaning |
|---|---|
| `c` | 8 for an ST, 16 for the others |
| `v` | shape of the points: 0 ST screen at 50 Hz, 1 VGA screen, 2 256 colours on a VGA screen |
| `f` | pictures per second x 100: 2500 or 1250 |
| `m` | start, in ms |
| `l` | brightness, 0 to 9 |
| `u` | contrast, saturation, tint: three letters from A to K, F is neutral |
| `d` | delay of the sound, in ms |
| `p` | 13 for 16 colours per band, 256, or nothing for 16 colours |
| `g` | 64: 64 levels per component (Falcon) |
| `k` | speed of the link in KB/s; the film is compressed. Nothing: whole pictures |
| `z` | 3: this program can show every kind of tile |
| `w` | measured speed of the network card, in KB/s: the server works out how much the Atari can unpack in time |
| `s` | subtitle track; 0 none, 99 the choice of the server |
| `h` | country code of the TOS, for the language of the subtitles |

| Offset | Content |
|---|---|
| 0 | `FILMETAT` |
| 8 | 0 not ready, 1 ready, 2 error (32 bits) |
| 12 | duration in seconds, then KB ready (32 bits each) |
| 20 | title, 52 bytes; error message, 52 bytes |
| 128 | 6 lines of 40 bytes about the source and the conversion |
| 512 | number of subtitle tracks, current track (words), then their names, 30 bytes each |

## `/f/FILM?...` - the film

With the same options as `/i/`. See [FORMAT.md](FORMAT.md). If the conversion is late, the server repeats the picture with
silence, so the Atari always receives something. The film stops when the connection is closed; a jump is a new request with
another `m`.

## `/t` - 512 KB, to measure the speed of a network card

## `/` - state of the server, for a browser
