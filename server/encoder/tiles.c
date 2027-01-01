/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   The four ways to send a tile in 256 colours: 1 in full (128 bytes), 2 one family of 16 colours (64 bytes + the number
   of the family), 3 half definition, one line out of two (64), 4 both (32 + 1). */

static const int way_bytes[5] = {0, 128, 65, 64, 33};
static uint8_t half_rgb[W * H * 3], way_pixels[TILES][5][128], way_family[TILES][5];
static float way_error[TILES][5];

#define EYE_ERROR(v, p)                                                                                                \
  (3 * ((v)[0] - (p)[0]) * ((v)[0] - (p)[0]) + 6 * ((v)[1] - (p)[1]) * ((v)[1] - (p)[1]) +                             \
   3 * ((v)[2] - (p)[2]) * ((v)[2] - (p)[2]))

/* 256 colours: draws a tile in the four ways, and measures the error of each. */
static void try_ways(int tile)
{
  int x0 = tile % TILES_X * 16, y0 = tile / TILES_X * 8, x, y, c, halved, i, first, shift = 8 - lut_bits;
  const int half_amp = dither_amp * 2 / 3;
  /* half definition: mean of two lines */
  for (y = 0; y < 8; y += 2)
    for (x = x0; x < x0 + 16; x++)
      for (c = 0; c < 3; c++) {
        int at = ((y0 + y) * W + x) * 3 + c;
        half_rgb[at] = half_rgb[at + W * 3] = (rgb[at] + rgb[at + W * 3] + 1) >> 1;
      }
  double full_error = 0, half_error = 0;
  for (y = 0; y < 8; y++)
    for (x = 0; x < 16; x++) {
      int at = (y0 + y) * W + x0 + x, number = pixels[at];
      const uint8_t *wanted = rgb + at * 3, *half = half_rgb + at * 3;
      way_pixels[tile][1][y * 16 + x] = number;
      full_error += EYE_ERROR(wanted, band->palette[number]);
      int offset = (bayer[(at / W >> 1) & 7][x & 7] * 2 - 63) * half_amp / 64 + 256;
      number = half[0] + half[1] + half[2] < 9 ? band->lut[0]
                                               : band->lut[(clamp_table[half[0] + offset] >> shift) << 2 * lut_bits |
                                                           (clamp_table[half[1] + offset] >> shift) << lut_bits |
                                                           clamp_table[half[2] + offset] >> shift];
      way_pixels[tile][3][y * 16 + x] = number;
      half_error += EYE_ERROR(wanted, band->palette[number]);
    }
  way_error[tile][1] = full_error;
  way_error[tile][3] = half_error;
  /* one family: the two best candidates are drawn, in full then in half definition */
  for (i = 0; i < 32; i++) {
    int line = y0 + i / 8 * 2 + ((i >> 1) & 1), column = x0 + (i & 7) * 2 + ((i >> 3) & 1);
    for (c = 0; c < 3; c++) samples[tile][i][c] = rgb[(line * W + column) * 3 + c];
  }
  for (halved = 0; halved < 2; halved++) {
    double best_error = 1e30, distance[16];
    for (first = 0; first < 16; first++) distance[first] = family_error(tile, first);
    int attempt;
    for (attempt = 0; attempt < 2; attempt++) {
      int family = 0;
      for (i = 1; i < 16; i++)
        if (distance[i] < distance[family]) family = i;
      distance[family] = 1e30;
      first = family * 16;
      int count = first == 240 ? 12 : 16;
      double error = 0;
      uint8_t drawn[128];
      for (y = 0; y < 8; y++) {
        if (halved && (y & 1)) {
          memcpy(drawn + y * 16, drawn + y * 16 - 16, 16);
          for (x = 0; x < 16; x++)
            error += EYE_ERROR(rgb + ((y0 + y) * W + x0 + x) * 3, band->palette[drawn[y * 16 + x]]);
          continue;
        }
        for (x = 0; x < 16; x++) {
          int at = (y0 + y) * W + x0 + x, line = halved ? (y0 + y) >> 1 : y0 + y,
              offset = (bayer[line & 7][x & 7] * 2 - 63) * (halved ? half_amp : dither_amp) / 64, wanted[3],
              nearest = 1 << 30, number = first;
          const uint8_t *src = (halved ? half_rgb : rgb) + at * 3;
          int is_black = src[0] + src[1] + src[2] < 9;
          for (i = 0; i < 3; i++) wanted[i] = is_black ? 0 : src[i] + offset;
          for (i = first; i < first + count; i++) {
            int d = EYE_ERROR(wanted, band->palette[i]);
            if (d < nearest) nearest = d, number = i;
          }
          drawn[y * 16 + x] = number;
          error += EYE_ERROR(rgb + at * 3, band->palette[number]);
        }
      }
      if (error < best_error) {
        best_error = error;
        memcpy(way_pixels[tile][halved ? 4 : 2], drawn, 128);
        way_family[tile][halved ? 4 : 2] = family;
      }
    }
    way_error[tile][halved ? 4 : 2] = best_error;
  }
}

/* Pixels -> interleaved bit planes of the Atari screen. */
static void to_planes(uint8_t *out, int planes)
{
  int y, x, k, plane;
  for (y = 0; y < H; y++)
    for (x = 0; x < W; x += 16)
      for (plane = 0; plane < planes; plane++) {
        int word = 0;
        const uint8_t *src = pixels + y * W + x;
        for (k = 0; k < 16; k++) word = word << 1 | (src[k] >> plane & 1);
        *out++ = word >> 8;
        *out++ = word;
      }
}
