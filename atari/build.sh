#!/bin/sh
# Builds CINETOS.TOS. Needs gcc-m68k-linux-gnu, binutils-m68k-linux-gnu and Python 3.
set -e
cd "$(dirname "$0")"
B=build; mkdir -p $B
CC="m68k-linux-gnu-gcc -m68000 -Os -fno-store-merging -fomit-frame-pointer -ffreestanding -fno-pic -fno-pie -fno-builtin
    -fno-strict-aliasing -fno-stack-protector -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns
    --param=min-pagesize=0 -Wall -Wno-main -Wno-misleading-indentation -Wno-array-bounds -Wno-dangling-else"
python3 tools/texts.py LANG src/texts.h                 # checks the language files too
$CC -c src/support.S -o $B/support.o
$CC -c src/cinetos.c -o $B/cinetos.o
$CC -c src/net.c -o $B/net.o
python3 tools/conv.py src/player.s $B/player.s          # Motorola syntax -> GNU as
m68k-linux-gnu-as -m68000 --register-prefix-optional -o $B/player.o $B/player.s
LIBGCC=$(find /usr/lib/gcc-cross/m68k-linux-gnu -name libgcc.a | grep -v -E "m5|cf|mcpu" | head -1)
m68k-linux-gnu-ld -T tools/link.ld --emit-relocs --no-warn-rwx-segments --no-warn-execstack \
    $B/support.o $B/cinetos.o $B/net.o $B/player.o "$LIBGCC" -o $B/cinetos.elf
python3 tools/elf2prg.py $B/cinetos.elf CINETOS.TOS 0
