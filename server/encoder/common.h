/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Sizes, global data and small functions used everywhere in the encoder. */

#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define W 320
#define H 200
/* the picture is sent as tiles of 16x8 points */
#define TILES_X 20
#define TILES_Y 25
#define TILES 500

/* rgb: picture to render, 8 bits per component; pixels: the same as colour numbers */
static uint8_t rgb[W * H * 3], pixels[W * H];
/* what the Atari has on screen now: colour numbers, and the picture they stand for */
static uint8_t shown[W * H], sent_rgb[W * H * 3];

/* colours: 16 or 256; levels: per component on this Atari; usable: entries the picture may use; first_free: 1 if
   entry 0 must stay black */
static int colours, levels, usable, first_free, lut_bits, dither_amp;
static uint8_t clamp_table[768];

static int read_full(int fd, uint8_t *buffer, int size)
{
  int done = 0;
  while (done < size) {
    int got = read(fd, buffer + done, size - done);
    if (got <= 0) break;
    done += got;
  }
  return done;
}

static int write_full(const uint8_t *buffer, int size)
{
  while (size > 0) {
    int done = write(1, buffer, size);
    if (done <= 0) return 0;
    buffer += done;
    size -= done;
  }
  return 1;
}

/* The film is big-endian. */
static void put32(uint8_t *p, uint32_t v)
{
  p[0] = v >> 24;
  p[1] = v >> 16;
  p[2] = v >> 8;
  p[3] = v;
}

static void put16(uint8_t *p, int v)
{
  p[0] = v >> 8;
  p[1] = v;
}

struct candidate {
  double value;
  int t;
};

static int by_value(const void *a, const void *b)
{
  double x = ((struct candidate *)a)->value, y = ((struct candidate *)b)->value;
  return x < y ? 1 : x > y ? -1 : 0;
}
