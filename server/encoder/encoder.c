/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Turns the pictures and the sound decoded by ffmpeg into the film the Atari plays. The format is described in
   docs/FORMAT.md. Started by cinetos.py; one process per film.

   encoder COLOURS LEVELS FPS_X100 PICTURES GAMMA_X100 DELAY_MS KB_PER_S SUBTITLES HALF_TILES DEPTH [WORK...]

     COLOURS     16, 256, or 13: 16 colours per band of 16 lines (13 bands)
     LEVELS      per component: 8 (ST), 16 (STE, TT), 64 (Falcon in 256 colours)
     KB_PER_S    speed of the link: only the tiles which changed are sent. 0: whole pictures, no compression
     SUBTITLES   0 none, 1 SRT text on descriptor 4, 2 pictures: each picture is 320x400, subtitles in the lower half
     HALF_TILES  256 colours, when too many tiles change at once: 1 allows half definition, 2 also families of colours
     DEPTH       8 or 16 bits per component on the input
     WORK        what the Atari needs, in microseconds: per KB read, per tile, per row copied, per picture; then how
   many pictures it has in reserve. Nothing is sent that it could not show in time. IMAGE       (environment) contrast,
   saturation, tint: three letters from A to K, F is neutral

   Input: pictures on descriptor 0, sound on descriptor 3 (16 bits, mono, 25033 Hz). Output: descriptor 1. */
#include "common.h"
#include "palette.c"
#include "dither.c"
#include "subtitles.c"
#include "late.c"
#include "tiles.c"
#include "sound.c"
#include "ym_table.h"

#define SOUND_HZ 25033

static int fps; /* x 100 */
static long picture_count;
static int raw, half_tiles, deep; /* whole pictures; half definition allowed; 16 bits per component */

/* Link: bytes earned at each picture, bytes available, and their limit (one second) */
static double bytes_per_picture, budget, budget_max;
/* Atari: cost of each operation, and time it has in advance. See WORK above */
static double us_per_kb, us_per_tile, us_per_row, us_per_picture, us_reserve_max, us_free;

/* --- input --- */

static uint8_t gamma_table[65536], tone_curve[3][256];
static int tone_changed, saturation = 256;

/* Brightness, then the picture settings chosen on the Atari. Black always stays black. */
static void prepare_tone(double gamma)
{
  const char *settings = getenv("IMAGE");
  int i, j, contrast, tint;
  if (deep)
    for (i = 0; i < 65536; i++) gamma_table[i] = i < 384 ? 0 : (int)(255 * pow((i - 384) / 65151., 1 / gamma) + .5);
  else
    for (i = 0; i < 256; i++) gamma_table[i] = (int)(255 * pow(i / 255., 1 / gamma) + .5);
  if (!settings || strlen(settings) != 3) return;
  contrast = settings[0] - 'F';
  saturation = (settings[1] - 'A') * 256 / 5;
  tint = settings[2] - 'F';
  tone_changed = contrast || tint || saturation != 256;
  if (!tone_changed) return;
  for (j = 0; j < 3; j++)
    for (i = 0; i < 256; i++) {
      double x = i / 255., power = pow(1.12, contrast), middle = .35;
      x = x < middle ? middle * pow(x / middle, power) : 1 - (1 - middle) * pow((1 - x) / (1 - middle), power);
      x = 255 * x * pow(1.05, j == 1 ? 0 : j ? -tint : tint) + .5;
      tone_curve[j][i] = x > 255 ? 255 : x;
    }
}

static int clamp_255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* Next picture, and its subtitle picture if there is one. 0 at the end of the film. */
static int read_picture(int brighter)
{
  static uint16_t wide[W * H * 3];
  int i;
  if (deep) {
    if (read_full(0, (uint8_t *)wide, sizeof wide) != sizeof wide) return 0;
    if (subtitle_kind == 2) {
      static uint8_t lower[sizeof wide];
      if (read_full(0, lower, sizeof lower) != sizeof lower) return 0;
      for (i = 0; i < W * H * 3; i++) subtitle_rgb[i] = lower[2 * i + 1];
    }
    for (i = 0; i < W * H * 3; i++) rgb[i] = gamma_table[wide[i]];
  } else {
    if (read_full(0, rgb, sizeof rgb) != sizeof rgb) return 0;
    if (subtitle_kind == 2 && read_full(0, subtitle_rgb, sizeof rgb) != sizeof rgb) return 0;
    if (brighter)
      for (i = 0; i < W * H * 3; i++) rgb[i] = gamma_table[rgb[i]];
  }
  if (tone_changed)
    for (i = 0; i < W * H * 3; i += 3) {
      int r = tone_curve[0][rgb[i]], g = tone_curve[1][rgb[i + 1]], b = tone_curve[2][rgb[i + 2]];
      if (saturation != 256) {
        int grey = (77 * r + 150 * g + 29 * b) >> 8;
        r = clamp_255(grey + ((r - grey) * saturation >> 8));
        g = clamp_255(grey + ((g - grey) * saturation >> 8));
        b = clamp_255(grey + ((b - grey) * saturation >> 8));
      }
      rgb[i] = r;
      rgb[i + 1] = g;
      rgb[i + 2] = b;
    }
  return 1;
}

static int16_t samples_in[2400];
static int has_sound = 1;
static long silence; /* samples to add before the sound; negative: samples to skip */

/* Sound which goes with picture n. The number of samples is even, and never drifts. */
static int read_sound(long n)
{
  int from = (int)((int64_t)n * SOUND_HZ * 100 / fps) & ~1, to = (int)((int64_t)(n + 1) * SOUND_HZ * 100 / fps) & ~1;
  int count = to - from, quiet;
  while (silence < 0 && has_sound) {
    int skip = silence < -1200 ? 1200 : -silence;
    if (read_full(3, (uint8_t *)samples_in, skip * 2) < skip * 2) has_sound = 0;
    silence += skip;
  }
  memset(samples_in, 0, sizeof samples_in);
  quiet = silence > count ? count : silence;
  silence -= quiet;
  if (has_sound && quiet < count &&
      read_full(3, (uint8_t *)(samples_in + quiet), (count - quiet) * 2) < (count - quiet) * 2)
    has_sound = 0;
  return count;
}

/* --- palettes --- */

/* Bands sent in full at each picture: each palette is also made again from time to time, one band at a time */
static int next_refresh = -1, palette_age[13];
static long cost_then[13], cost_now[13];

static void new_palette(void)
{
  prepare_band();
  if (++band->version == 0) band->version = 1;
  band->is_new = 1;
}

/* Tries a fresh palette for a band whose picture has slowly changed. Kept only if it is clearly better. */
static int refresh_palette(int b, long cost)
{
  static int kept[256][3];
  double before, after;
  memcpy(kept, band->palette, sizeof kept);
  find_shades();
  before = mix_error(1e30);
  palette_age[b] = 0;
  seed_palette();
  improve_palette(8);
  refine_palette(2);
  after = mix_error(1e30);
  if (after < before * .88) {
    match_neighbours();
    new_palette();
    cost_then[b] = band->reference_cost = palette_cost();
    return 1;
  }
  memcpy(band->palette, kept, sizeof kept);
  cost_then[b] = cost;
  return 0;
}

/* Palette of one band for picture n: kept, slightly adapted, or made again (new scene). */
static void choose_palette(int b, long n)
{
  enum { KEEP, ADAPT, REMAKE } what = KEEP;

  const long points = (band->y1 - band->y0) * W;
  static int old[256][3];
  long cost;
  make_histogram();
  cost = n ? palette_cost() : 0;
  if (!n || cost > band->reference_cost * (colours == 16 ? 1.4 : 1.6) + points * (colours == 16 ? 20. : 2))
    what = REMAKE;
  else if (band_count > 1 && raw && cost > band->reference_cost * 1.1 + points * 3.)
    what = ADAPT;
  if (band_count > 1 && raw) {
    if (what == REMAKE)
      palette_age[b] = 0, cost_then[b] = 0;
    else
      palette_age[b]++;
    if (b == next_refresh && what == KEEP && refresh_palette(b, cost)) return;
    cost_now[b] = cost;
  }
  if (what == KEEP) {
    band->is_new = 0;
    return;
  }
  memcpy(old, band->palette, sizeof old);
  if (what == REMAKE) {
    seed_palette();
    improve_palette(8);
    if (colours == 16) refine_palette(6);
  } else {
    improve_palette(3);
    if (colours == 16) refine_palette(1);
  }
  band->is_new = !n || memcmp(old, band->palette, sizeof old);
  if (band->is_new) {
    if (what == REMAKE) match_neighbours();
    if (use_families) learn_families();
    new_palette();
  }
  band->reference_cost = palette_cost();
  /* an adaptation which brings little: do not try again at each picture */
  if (what == ADAPT && band->reference_cost >= cost * 9 / 10) band->reference_cost = cost;
}

/* The oldest palette whose band has changed a little will be tried again at the next picture. */
static void choose_next_refresh(void)
{
  int b;
  next_refresh = -1;
  for (b = 0; b < band_count; b++)
    if (palette_age[b] >= 6 && fabs((double)cost_now[b] - cost_then[b]) > cost_then[b] * .03 + 1000 &&
        (next_refresh < 0 || palette_age[b] > palette_age[next_refresh]))
      next_refresh = b;
}

/* Draws picture n in "pixels". 1 if a palette changed. */
static int draw_picture(long n)
{
  int b, changed = 0;
  for (b = 0; b < band_count; b++) {
    band = bands + b;
    choose_palette(b, n);
    changed |= band->is_new;
    if (colours == 16)
      draw_mixed();
    else
      draw_ordered();
  }
  if (band_count > 1 && raw) choose_next_refresh();
  if (band_count > 1) blend_seams();
  if (subtitle_kind) draw_subtitles((long)((n + .5) * 100000 / fps));
  return changed;
}

/* --- output --- */

static uint8_t packet[80000];

/* Header of the film: 32768 bytes, big-endian */
static int write_header(int picture_size, int palettes_at)
{
  static uint8_t header[32768];
  int i;
  memcpy(header, raw ? "STFVID4" : "STFVID5", 8);
  put32(header + 8, picture_count);
  put32(header + 12, SOUND_HZ);
  put32(header + 16, fps == 2500 ? 25 : 1250);
  put32(header + 20, picture_size);
  put32(header + 24, colours);
  put32(header + 28, palettes_at);
  put32(header + 32, band_count);
  for (i = 0; i < 768; i++) put32(header + 256 + 4 * i, ym_table[i]);
  return write_full(header, sizeof header);
}

/* No compression: screen, palette, sound, palettes of the bands. */
static int write_raw(int picture_size, int palettes_at, int sound_size)
{
  int i, b;
  if (band_count > 1)
    hide_late_palette();
  else
    memcpy(band_words[0], bands[0].words, 32);
  memset(packet, 0, picture_size);
  to_planes(packet, 4);
  for (i = 0; i < 16; i++) put16(packet + 32000 + 2 * i, band_words[0][i]);
  put16(packet + 32032, sound_size);
  for (i = 0; i < sound_size; i++) packet[32034 + i] = (uint8_t)to_8_bits(samples_in[i]);
  if (palettes_at)
    for (b = 0; b < 13; b++)
      for (i = 0; i < 16; i++) put16(packet + palettes_at + 32 * b + 2 * i, band_words[b][i]);
  return write_full(packet, picture_size);
}

/* way[t]: how tile t is sent, see tiles.c; 0 if it is not */
static uint8_t way[TILES];
static int tile_age[TILES];          /* pictures since it was last sent */
static struct candidate late[TILES]; /* tiles which could be sent, and how wrong they look */
static int late_count;
static double work_this_picture; /* of the Atari, without the tiles */
static int sent_tiles;

static int text_changed(int x0, int y0)
{
  int y;
  for (y = y0; y < y0 + 8; y++)
    if (memcmp(text_mask + y * W + x0, text_shown + y * W + x0, 16)) return 1;
  return 0;
}

/* Which tiles differ from what the Atari shows? Returns how many must be sent: new palette, or subtitle. The others
   go to the "late" list. Small differences are noise: they wait a little, longer if the link is busy. */
static int find_tiles(void)
{
  int t, must = 0;
  memset(way, 0, sizeof way);
  late_count = 0;
  for (t = 0; t < TILES; t++) {
    int x0 = t % TILES_X * 16, y0 = t / TILES_X * 8, x, y, differs = 0;
    double error = 0;
    for (y = y0; y < y0 + 8; y++) {
      int at = y * W + x0;
      if (memcmp(pixels + at, shown + at, 16)) differs = 1;
      for (x = 0; x < 48; x++) {
        int d = rgb[at * 3 + x] - sent_rgb[at * 3 + x];
        error += d * d;
      }
    }
    error /= 384;
    tile_age[t]++;
    if (bands[band_count > 1 ? y0 / 16 : 0].is_new || (subtitle_kind && text_changed(x0, y0))) {
      way[t] = 1;
      must++;
      continue;
    }
    if (!differs || (error < 6 && (tile_age[t] < 5 || (tile_age[t] < fps / 50 && budget < budget_max / 2)))) continue;
    late[late_count].t = t;
    late[late_count++].value = error * (1 + tile_age[t] * .15);
  }
  return must;
}

/* 16 colours: the worst tiles first, as many as the link allows. */
static void choose_tiles(int must, int sound_size, int tile_size)
{
  double room = (budget - 256 - sound_size - 256) / tile_size - must;
  int i, count = room < 0 ? 0 : room > late_count ? late_count : (int)room;
  if (count < late_count) qsort(late, late_count, sizeof *late, by_value);
  for (i = 0; i < count; i++) way[late[i].t] = 1;
}

static int has_text(int t)
{
  int x0 = t % TILES_X * 16, y0 = t / TILES_X * 8, x, y;
  if (!subtitle_kind) return 0;
  for (y = y0; y < y0 + 8; y++)
    for (x = x0; x < x0 + 16; x++)
      if (text_mask[y * W + x]) return 1;
  return 0;
}

/* 256 colours: everything which moved is sent, each tile in the best way the link and the Atari can afford. */
static void choose_ways(int palette_changed, int sound_size)
{
  static struct candidate upgrade[TILES * 4]; /* t: tile * 8 + way; value: error removed per byte */
  static uint8_t wanted[TILES], row_used[TILES_Y];
  double room = budget - 256 - sound_size - 512 - (palette_changed ? 1024 : 0);
  int i, t, round, upgrades = 0, count = 0;
  band = bands;
  memcpy(wanted, way, TILES);
  for (i = 0; i < late_count; i++) wanted[late[i].t] = 1;
  memset(way, 0, TILES);
  memset(row_used, 0, sizeof row_used);

  /* the work of the Atari counts as much as the bytes: reading, writing the tiles, copying rows 20 to 24 */
  work_this_picture = 2500 + us_per_kb * (256 + sound_size + 200 + (palette_changed ? 1024 : 0)) / 1024.;
  for (t = 0; t < TILES; t++)
    if (wanted[t]) count++, row_used[t / TILES_X] = 1;
  for (i = 20; i < TILES_Y; i++) work_this_picture += row_used[i] * us_per_row;
  if (us_per_kb > 0) {
    double left = (us_free - work_this_picture - count * us_per_tile) / us_per_kb * 1024;
    if (left < room) room = left;
  }

  /* start with the cheapest way, and list what each improvement would bring */
  for (t = 0; t < TILES; t++)
    if (wanted[t]) {
      const int cheapest = half_tiles < 2 ? 3 : 4;
      int middle;
      try_ways(t);
      if (has_text(t)) {
        way[t] = 1;
        room -= way_bytes[1];
        continue;
      }
      if (half_tiles < 2) way_error[t][2] = way_error[t][4] = 1e30;
      middle = way_error[t][2] <= way_error[t][3] ? 2 : 3;
      way[t] = cheapest;
      room -= way_bytes[cheapest];
      if (cheapest == 4) {
        upgrade[upgrades].t = t * 8 + middle;
        upgrade[upgrades++].value = (way_error[t][4] - way_error[t][middle]) / 32;
      }
      upgrade[upgrades].t = t * 8 + 1;
      upgrade[upgrades++].value = (way_error[t][cheapest == 4 ? middle : 3] - way_error[t][1]) / 64;
    }

  /* even so, too much for the Atari: the least wrong tiles wait */
  if (room < 0 && us_per_kb > 0 && !bands[0].is_new) {
    qsort(late, late_count, sizeof *late, by_value);
    for (i = late_count - 1; i >= 0 && room < 0; i--) {
      t = late[i].t;
      if (way[t] > 1) {
        room += way_bytes[way[t]] + us_per_tile / us_per_kb * 1024;
        way[t] = 0;
      }
    }
  }

  /* spend what is left on the best improvements. Twice: a tile goes from 4 to 2 or 3, then to 1 */
  qsort(upgrade, upgrades, sizeof *upgrade, by_value);
  for (round = 0; round < 2; round++)
    for (i = 0; i < upgrades; i++) {
      int better = upgrade[i].t & 7, now, extra;
      t = upgrade[i].t / 8;
      now = way[t];
      if (now < 2 || upgrade[i].value <= 0 || (better == 1) == (now == 4)) continue;
      extra = way_bytes[better] - way_bytes[now];
      if (extra <= room) way[t] = better, room -= extra;
    }
  for (sent_tiles = t = 0; t < TILES; t++) sent_tiles += way[t] != 0;
}

/* Marks a tile in a map: one 32-bit word per row, highest bit = left tile. */
static void mark(uint8_t *map, int t) { map[t / TILES_X * 4 + (t % TILES_X >> 3)] |= 0x80 >> (t % TILES_X & 7); }

/* Appends a tile to the packet, and notes what the Atari will show. */
static uint8_t *add_tile(uint8_t *out, int t)
{
  const int kind = way[t], x0 = t % TILES_X * 16, y0 = t / TILES_X * 8;
  const int planes = colours == 16 || kind == 2 || kind == 4 ? 4 : 8, line_step = kind > 2 ? 2 : 1;
  int x, y, plane;
  tile_age[t] = 0;
  for (y = 0; y < 8; y++) {
    int at = (y0 + y) * W + x0;
    const uint8_t *src = kind == 1 ? pixels + at : way_pixels[t][kind] + y * 16;
    memcpy(shown + at, src, 16);
    memcpy(text_shown + at, text_mask + at, 16);
    memcpy(sent_rgb + at * 3, (kind < 3 ? rgb : half_rgb) + at * 3, 48);
    if (y % line_step) continue;
    for (plane = 0; plane < planes; plane++) {
      int word = 0;
      for (x = 0; x < 16; x++) word = word << 1 | (src[x] >> plane & 1);
      *out++ = word >> 8;
      *out++ = word;
    }
  }
  return out;
}

static uint8_t *add_tiles(uint8_t *out, int kind, uint8_t *map)
{
  int t;
  for (t = 0; t < TILES; t++)
    if (way[t] == kind) {
      if (map) mark(map, t);
      out = add_tile(out, t);
    }
  return out;
}

/* Tiles with one family of colours: two maps, the family numbers, then the tiles. */
static uint8_t *add_family_tiles(uint8_t *out)
{
  uint8_t *maps = out;
  int kind, t, count = 0;
  memset(maps, 0, 200);
  out += 200;
  for (kind = 2; kind < 5; kind += 2)
    for (t = 0; t < TILES; t++)
      if (way[t] == kind) {
        mark(maps + (kind == 4) * 100, t);
        *out++ = way_family[t][kind];
        count++;
      }
  if (count & 1) *out++ = 0;
  return add_tiles(add_tiles(out, 2, 0), 4, 0);
}

/* 256 colours, R G 0 B. The last four belong to the control bar: blue, yellow, red, white */
static uint8_t *add_palette(uint8_t *out)
{
  static const uint8_t bar[4][3] = {{0, 68, 255}, {255, 255, 0}, {255, 0, 0}, {255, 255, 255}};
  int i;
  for (i = 0; i < 256; i++, out += 4) {
    out[0] = i < usable ? band->palette[i][0] : bar[i - 252][0];
    out[1] = i < usable ? band->palette[i][1] : bar[i - 252][1];
    out[2] = 0;
    out[3] = i < usable ? band->palette[i][2] : bar[i - 252][2];
  }
  return out;
}

/* One picture as a packet of 512-byte blocks. Returns its size, 0 if nobody reads it any more. */
static int write_packet(int palette_changed, int palette_no, int sound_size)
{
  uint8_t *out = packet + 256;
  int i, b, t, size, count[5] = {0}, flags = 0;
  for (t = 0; t < TILES; t++) count[way[t]]++;
  band = bands;
  memset(packet, 0, 256);
  if (colours == 256 && palette_changed) {
    flags |= 1;
    out = add_palette(out);
  }
  if (band_count > 1 && palette_changed) {
    flags |= 2;
    for (b = 0; b < 13; b++)
      for (i = 0; i < 16; i++, out += 2) put16(out, bands[b].words[i]);
  }
  for (i = 0; i < sound_size; i++) *out++ = (uint8_t)to_8_bits(samples_in[i]);
  out = add_tiles(out, 1, packet + 128);
  if (count[3]) {
    flags |= 4;
    out = add_tiles(out, 3, packet + 12);
  }
  if (count[2] || count[4]) {
    flags |= 8;
    out = add_family_tiles(out);
  }
  if (colours == 16)
    for (i = 0; i < 16; i++) put16(packet + 32 + 2 * i, bands[0].words[i]);
  size = (out - packet + 511) & ~511;
  memset(out, 0, packet + size - out);
  packet[0] = 'T';
  packet[1] = 'R';
  put16(packet + 2, size / 512 - 1);
  put16(packet + 4, flags);
  put16(packet + 6, sound_size);
  put16(packet + 8, count[1]);
  put16(packet + 10, palette_no);
  if (colours == 256) {
    put16(packet + 112, count[3]);
    put16(packet + 114, count[2]);
    put16(packet + 116, count[4]);
  }
  return write_full(packet, size) ? size : 0;
}

/* --- start --- */

static void prepare_bands(void)
{
  int i;
  first_free = colours == 256 || band_count > 1 || subtitle_kind;
  white = colours == 256 ? 255 : 15;
  usable = colours == 256 ? 252 : 16;
  lut_bits = colours == 256 ? 6 : 5;
  dither_amp = levels == 16 ? 10 : 5;
  stray_linear = .003 * 256;
  stray_square = band_count > 1 ? .01 : .003;
  for (i = 0; i < 768; i++) clamp_table[i] = i < 256 ? 0 : i > 511 ? 255 : i - 256;
  for (i = 0; i < band_count; i++) {
    band = bands + i;
    band->lut = malloc(1 << 18);
    band->mixes = calloc(1 << 18, sizeof(struct mix));
    band->version = 1;
    /* subtitles are white: text only reaches the lower bands */
    band->has_white = subtitle_kind && colours == 16 && (band_count == 1 || subtitle_kind == 2 || i >= 8);
    band->y0 = band_count > 1 ? i * 16 : 0;
    band->y1 = band_count == 1 || i == 12 ? H : i * 16 + 16;
  }
}

int main(int argc, char **argv)
{
  int picture_size = 0, palettes_at = 0, palette_no = 0;
  double gamma;
  long n;
  if (argc < 11) {
    fprintf(stderr, "usage: see the beginning of encoder.c\n");
    return 1;
  }
  colours = atoi(argv[1]);
  levels = atoi(argv[2]);
  fps = atoi(argv[3]);
  picture_count = atol(argv[4]);
  gamma = atoi(argv[5]) / 100.;
  silence = atol(argv[6]) * SOUND_HZ / 1000;
  bytes_per_picture = atof(argv[7]) * 1024 * 100 / fps;
  subtitle_kind = atoi(argv[8]);
  half_tiles = atoi(argv[9]);
  deep = atoi(argv[10]) == 16;
  if (argc > 15) {
    us_per_kb = atof(argv[11]);
    us_per_tile = atof(argv[12]);
    us_per_row = atof(argv[13]);
    us_per_picture = atof(argv[14]);
    us_free = us_reserve_max = us_per_picture * atof(argv[15]);
  }
  band_count = colours == 13 ? 13 : 1;
  if (colours == 13) colours = 16;
  use_families = colours == 256 && half_tiles > 1;
  raw = bytes_per_picture <= 0;
  budget = budget_max = bytes_per_picture * fps / 100;
  if (raw) {
    picture_size = (fps == 2500 ? 33280 : 34304) + (band_count > 1 ? 512 : 0);
    palettes_at = band_count == 1 ? 0 : fps == 2500 ? 33040 : 34048;
  }
  if (subtitle_kind == 1) fcntl(4, F_SETFL, O_NONBLOCK);
  signal(SIGPIPE, SIG_IGN);
  prepare_bands();
  prepare_tone(gamma);
  if (!write_header(picture_size, palettes_at)) return 0;

  for (n = 0; n < picture_count && read_picture(gamma != 1); n++) {
    int changed = draw_picture(n), sound_size = read_sound(n), must, size;
    palette_no += changed;
    if (raw) {
      if (!write_raw(picture_size, palettes_at, sound_size)) return 0;
      continue;
    }
    must = find_tiles();
    if (half_tiles && colours == 256)
      choose_ways(changed, sound_size);
    else
      choose_tiles(must, sound_size, colours == 256 ? 128 : 64);
    if (!(size = write_packet(changed, palette_no, sound_size))) return 0;
    if (us_per_kb > 0) {
      us_free += us_per_picture - (work_this_picture + sent_tiles * us_per_tile + us_per_kb * (size - 512) / 1024.);
      if (us_free > us_reserve_max) us_free = us_reserve_max;
    }
    budget += bytes_per_picture - size;
    if (budget > budget_max) budget = budget_max;
  }
  return 0;
}
