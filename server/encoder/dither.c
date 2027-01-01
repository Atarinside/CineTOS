/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   From the picture to colour numbers, with the palettes of palette.c. */

#include "blue_noise.h"

static const uint8_t bayer[8][8] = {{0, 48, 12, 60, 3, 51, 15, 63}, {32, 16, 44, 28, 35, 19, 47, 31},
                                    {8, 56, 4, 52, 11, 59, 7, 55},  {40, 24, 36, 20, 43, 27, 39, 23},
                                    {2, 50, 14, 62, 1, 49, 13, 61}, {34, 18, 46, 30, 33, 17, 45, 29},
                                    {10, 58, 6, 54, 9, 57, 5, 53},  {42, 26, 38, 22, 41, 25, 37, 21}};

/* 256 colours: ordered dithering with an 8x8 Bayer matrix, then the lookup table. */
static void draw_ordered(void)
{
  int x, y, k, shift = 8 - lut_bits;
  const uint8_t *src = rgb + band->y0 * W * 3;
  uint8_t *out = pixels + band->y0 * W;
  for (y = band->y0; y < band->y1; y++) {
    int8_t threshold[8];
    for (k = 0; k < 8; k++) threshold[k] = (bayer[y & 7][k] * 2 - 63) * dither_amp / 64;
    for (x = 0; x < W; x++, src += 3) {
      if ((src[0] | src[1] | src[2]) < 3) {
        *out++ = band->lut[0];
        continue;
      }
      int offset = threshold[x & 7] + 256;
      *out++ = band->lut[(clamp_table[src[0] + offset] >> shift) << 2 * lut_bits |
                         (clamp_table[src[1] + offset] >> shift) << lut_bits | clamp_table[src[2] + offset] >> shift];
    }
  }
}

#define BLUE_WEIGHT 4 /* mixing: a blue error shows more on large areas than on points */

/* 16 colours: a shade is rendered by 32 points taken from the palette. For each point we take the colour which brings
   the mean closest to the shade: the mean is right, so two bands with different palettes still match. Colours far
   from the shade are penalised (stray_*), they look like isolated dots. Computed on demand and kept (6 bits per
   component). */
static void make_mix(int shade, struct mix *mix)
{
  int r = shade >> 12, g = shade >> 6 & 63, b = shade & 63, i, n, a;
  r = r ? 4 * r + 1 + (r > 31) : 0;
  g = g ? 4 * g + 1 + (g > 31) : 0;
  b = b ? 4 * b + 1 + (b > 31) : 0;
  int times[16] = {0};
  float sum_r = 0, sum_g = 0, sum_b = 0;
  COLOUR_GAPS(r, g, b)
  for (a = 0; a < 4; a++) {
    v4 d = 3 * gap_r[a] * gap_r[a] + 6 * gap_g[a] * gap_g[a] + 2 * gap_b[a] * gap_b[a];
    penalty[a] = (d * (float)stray_linear + d * d * (float)(stray_square / 40)) / 256;
  }
  for (i = usable; i < 16; i++) ((float *)penalty)[i] = 1e30f;
  for (n = 1; n <= MIX_POINTS; n++) {
    v4 error[4];
    float scale = 1.f / (n * n);
    for (a = 0; a < 4; a++) {
      v4 x = gap_r[a] + sum_r, y = gap_g[a] + sum_g, z = gap_b[a] + sum_b;
      error[a] = (3 * x * x + 6 * y * y + BLUE_WEIGHT * z * z) * scale + penalty[a];
    }
    int chosen = smallest(error);
    times[chosen]++;
    sum_r += ((float *)gap_r)[chosen];
    sum_g += ((float *)gap_g)[chosen];
    sum_b += ((float *)gap_b)[chosen];
  }
  for (i = n = 0; i < usable; i++) {
    int chosen = band->by_brightness[i], j;
    for (j = 0; j < times[chosen]; j++) mix->colour[n++] = chosen;
  }
  mix->version = band->version;
}

/* 16 colours: the blue noise matrix chooses which point of the mix goes where. */
static void draw_mixed(void)
{
  int x, y;
  const uint8_t *src = rgb + band->y0 * W * 3;
  uint8_t *out = pixels + band->y0 * W;
  for (y = band->y0; y < band->y1; y++)
    for (x = 0; x < W; x++, src += 3) {
      int shade = (src[0] >> 2) << 12 | (src[1] >> 2) << 6 | src[2] >> 2;
      struct mix *mix = band->mixes + shade;
      if (mix->version != band->version) make_mix(shade, mix);
      *out++ = mix->colour[blue_noise[y & 63][x & 63] * MIX_POINTS >> 8];
    }
}

/* The mean colour really obtained differs a little from one band to the next. First the error itself is corrected;
   then what remains is shared between both bands, more and more towards the seam: a sharp step becomes a gradient,
   which the eye hardly sees. Measured on blocks of 16x8 points, smoothed horizontally ("half" = half a band). */
static void blend_seams(void)
{
  static float gap[26][TILES_X + 2][3], share[26][TILES_X][3];

  enum { TONE_PASSES = 2, SEAM_PASSES = 2, LIMIT = 16 };

  const float strength = .8;
  int pass, half, x, y, k, i;
  static float seam_shift[26][TILES_X][3], tone_shift[26][TILES_X][3];
  memset(seam_shift, 0, sizeof seam_shift);
  memset(tone_shift, 0, sizeof tone_shift);
  for (pass = 0; pass < SEAM_PASSES + TONE_PASSES; pass++) {
    for (half = 0; half < 25; half++) {
      const struct band_state *b = bands + (half / 2 > 12 ? 12 : half / 2);
      for (i = 0; i < TILES_X; i++) {
        long sum[3] = {0, 0, 0};
        for (y = half * 8; y < half * 8 + 8; y++)
          for (x = i * 16; x < i * 16 + 16; x++) {
            const int *got = b->palette[pixels[y * W + x]];
            const uint8_t *v = rgb + (y * W + x) * 3;
            for (k = 0; k < 3; k++) sum[k] += got[k] - v[k];
          }
        for (k = 0; k < 3; k++) gap[half][i + 1][k] = sum[k] / 128.f;
      }
      for (k = 0; k < 3; k++) gap[half][0][k] = gap[half][1][k], gap[half][TILES_X + 1][k] = gap[half][TILES_X][k];
    }
    /* first passes: correct the error itself */
    if (pass < TONE_PASSES) {
      for (half = 0; half < 25; half++)
        for (i = 0; i < TILES_X; i++)
          for (k = 0; k < 3; k++) {
            float v = tone_shift[half][i][k] -
                      strength * (gap[half][i][k] + 2 * gap[half][i + 1][k] + gap[half][i + 2][k]) / 4;
            tone_shift[half][i][k] = v > LIMIT ? LIMIT : v < -LIMIT ? -LIMIT : v;
          }
      memset(share, 0, sizeof share);
    } else
      for (half = 1; half + 1 < 25; half += 2)
        for (i = 0; i < TILES_X; i++)
          for (k = 0; k < 3; k++) {
            float above = (gap[half][i][k] + 2 * gap[half][i + 1][k] + gap[half][i + 2][k]) / 4,
                  below = (gap[half + 1][i][k] + 2 * gap[half + 1][i + 1][k] + gap[half + 1][i + 2][k]) / 4,
                  step = (below - above) / 2;
            share[half][i][k] = step;
            share[half + 1][i][k] = -step;
          }
    for (half = 1; half < 25; half++)
      for (i = 0; i < TILES_X; i++)
        for (k = 0; k < 3; k++) {
          float v = seam_shift[half][i][k] + share[half][i][k];
          seam_shift[half][i][k] = v > LIMIT ? LIMIT : v < -LIMIT ? -LIMIT : v;
        }
    for (half = 0; half < 25; half++) {
      band = bands + half / 2;
      if (half == 24 && band_count > 12) band = bands + 12;
      for (y = half * 8; y < half * 8 + 8; y++) {
        float ramp = (half & 1 ? (y & 7) + 1 : 8 - (y & 7)) / 4.5f;
        if (ramp > 1.4f) ramp = 1.4f;
        const uint8_t *v = rgb + y * W * 3;
        uint8_t *out = pixels + y * W;
        for (x = 0; x < W; x++, v += 3) {
          if ((v[0] | v[1] | v[2]) < 3) continue;
          int left = (x - 8) >> 4, target[3];
          float f = ((x - 8) & 15) / 16.f;
          int right = left + 1;
          if (left < 0) left = 0;
          if (right > TILES_X - 1) right = TILES_X - 1;
          for (k = 0; k < 3; k++) {
            target[k] =
                v[k] + (int)lrintf(((1 - f) * seam_shift[half][left][k] + f * seam_shift[half][right][k]) * ramp +
                                   (1 - f) * tone_shift[half][left][k] + f * tone_shift[half][right][k]);
            target[k] = target[k] < 0 ? 0 : target[k] > 255 ? 255 : target[k];
          }
          int shade = (target[0] >> 2) << 12 | (target[1] >> 2) << 6 | target[2] >> 2;
          struct mix *mix = band->mixes + shade;
          if (mix->version != band->version) make_mix(shade, mix);
          out[x] = mix->colour[blue_noise[y & 63][x & 63] * MIX_POINTS >> 8];
        }
      }
    }
  }
}
