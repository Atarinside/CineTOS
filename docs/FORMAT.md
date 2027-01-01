# Film format

Everything is big-endian. Pictures are 320x200; sound is mono, 8-bit signed, 25033 Hz (one sample out of two or three is
used on an ST without DMA sound).

## Header: 32768 bytes

| Offset | Size | Content |
|---|---|---|
| 0 | 8 | `STFVID5` + 0 (packets), or `STFVID4` + 0 (whole pictures) |
| 8 | 4 | number of pictures |
| 12 | 4 | 25033 |
| 16 | 4 | 25, or 1250 for 12.5 pictures/s |
| 20 | 4 | `STFVID4`: size of a picture |
| 24 | 4 | colours: 16 or 256 |
| 28 | 4 | `STFVID4`: offset of the 13 band palettes in a picture, or 0 |
| 32 | 4 | number of bands: 13 or 1 |
| 256 | 3072 | YM2149 levels: for each of the 256 levels, three 32-bit words to write to the sound chip |

## `STFVID4`: whole pictures

Used through a CosmosEx, which is fast enough in 16 colours.

| Offset | Content |
|---|---|
| 0 | 32000 bytes: ST low resolution screen |
| 32000 | 16 colour words |
| 32032 | number of sound bytes, then the sound |
| value at 28 of the header | 13 palettes of 16 words: one per band of 16 lines, the last band has 8 lines |

Size: 33280 bytes at 25 pictures/s, 34304 at 12.5; 512 more with band palettes.

## `STFVID5`: packets

Only the tiles of 16x8 points which changed are sent: 20 per row, 25 rows. A packet is a multiple of 512 bytes, so the
Atari can read it directly from a disk controller.

| Offset | Size | Content |
|---|---|---|
| 0 | 2 | `TR` |
| 2 | 2 | number of 512-byte blocks after the first one |
| 4 | 2 | flags, see below |
| 6 | 2 | number of sound bytes (even) |
| 8 | 2 | number of full tiles |
| 10 | 2 | palette number, changes with the palette |
| 12 | 100 | flag 4: map of the tiles in half definition |
| 112 | 6 | 256 colours: numbers of tiles in half definition, one family, both (for information) |
| 32 | 32 | 16 colours: palette (16 words). Shares its place with the map above, which only exists in 256 colours |
| 128 | 100 | map of the full tiles |
| 256 | | the data, in this order: |

1. flag 1: 256 colours of 4 bytes, `R G 0 B`. Entries 252 to 255 belong to the control bar;
2. flag 2: 13 palettes of 16 words;
3. the sound;
4. the full tiles: 64 bytes in 16 colours, 128 in 256 colours, as 8 lines of interleaved bit planes;
5. flag 4: the tiles in half definition (256 colours): 4 lines, 64 bytes. Each line is shown twice;
6. flag 8: tiles using a single family of 16 colours. Two maps of 100 bytes (full definition, then half definition), one
   family number per tile (one more byte if the count is odd), then the tiles: 4 planes, 64 or 32 bytes. The family number
   gives the other 4 planes.

A map has one 32-bit word per row; the highest bit is the left tile.

## Colours

- ST: 3 bits per component. STE and TT: 4 bits, the lowest one stored at the top of each nibble.
- In band mode, entry 0 is always black: it is also the colour of the border.
- 256 colours are 16 families of 16, learnt from the picture: a tile whose colours all come from one family needs half the
  data.
