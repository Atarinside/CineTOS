# For developers

```
atari/     program for the Atari (C and 68000 assembly, no C library)
  src/       cinetos.c includes the other .c files: start with its header comment
  tools/     conversion to a TOS program, check of the language files
  LANG/      language files
server/    server, in a Docker image
  cinetos/   Python, standard library only: HTTP, list of films, start of ffmpeg and of the encoder
  encoder/   C program: pictures and sound from ffmpeg -> film for the Atari
unraid/    template and installation script for Unraid
docs/      format of the films, protocol between the Atari and the server
bin/       program ready to use
```

## Building the Atari program

On Debian or Ubuntu:

```
sudo apt install gcc-m68k-linux-gnu binutils-m68k-linux-gnu python3
atari/build.sh
```

It makes `atari/CINETOS.TOS`. The result only depends on the sources and on the compiler: the one of `bin/` was made with
gcc 13.3.0. `cinetos.c` and the files it includes are one compilation unit; `net.c` (NetUSBee), `support.S` and `player.s`
are separate.

`player.s` uses the Motorola syntax, like ST Video from which it comes; `tools/conv.py` converts it for GNU as.

Points to know before changing something:

- **Everything runs on a 68000.** The compiler must never emit 68020 instructions; `support.S` replaces the divisions of
  libgcc for that reason. The few 68030 instructions are written as words, and protected by a test of the processor.
- **Timer B changes the palette between two bands** while the beam is in the border. The code between the wait for the line
  and the last colour must stay as short as it is.
- **`film_controls()` runs between two pictures.** Redraw only what changed, or the film stutters. The information page (I)
  shows the cuts.
- **No command must block the CosmosEx.** It holds the ACSI bus while it waits for the server: this is why the server always
  answers quickly.

## Running the server without Docker

```
gcc -O3 -o server/encoder/encoder server/encoder/encoder.c -lm
cd server && FILMS=/path/to/films CACHE=/tmp python3 -m cinetos
```

It needs Python 3.8 or later, bash, and ffmpeg built with zscale (for HDR films).

The encoder can be used alone: its options are described at the top of `encoder.c`.

## Adding a text

Add it to `atari/LANG/ENGLISH.LNG` and to the other files: `build.sh` makes `src/texts.h` from the English file, and refuses a
text which is too long for its place. `_(key)` gives it in the program. A text sent by the server must also be added **at the
end** of the lists in `tools/texts.py` and `server/cinetos/text.py`: programs already installed know the words by their number.

## Style

`.clang-format` for C, `black -l 118` for Python.
