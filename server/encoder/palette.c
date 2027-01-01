/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Choice of the palettes: one for the picture (16 or 256 colours), or one per band of 16 lines (13 bands).

   A palette is kept as long as it suits the film: a new one costs bytes, and makes flat areas flicker. */

#define MIX_POINTS 32

/* points which render one shade, from dark to light; valid if "version" is the one of the band */
struct mix {
  uint16_t version;
  uint8_t colour[MIX_POINTS];
};

static struct band_state {
  int palette[256][3];
  uint8_t *lut;        /* 256 colours: shade -> colour number */
  uint16_t words[16];  /* palette as Atari colour words */
  struct mix *mixes;   /* 16 colours: one per shade, 6 bits per component */
  uint16_t version;    /* counts the palette changes */
  long reference_cost; /* palette_cost() when the palette was made */
  int y0, y1, is_new, has_white;
  uint8_t by_brightness[16];
} bands[13], *band; /* band: the one being worked on */

static int band_count;

static uint32_t histogram[32768];
static int bins[32768], bin_count; /* non-empty bins */

/* Squared distance between two colours, weighted like the eye (green counts most, blue least). */
static inline int colour_distance(int r, int g, int b, const int *p)
{
  int x = r - p[0], y = g - p[1], z = b - p[2];
  return 3 * x * x + 6 * y * y + 2 * z * z;
}

/* Nearest level the Atari can show. */
static int to_hardware(int v)
{
  int level = (v * (levels - 1) + 127) / 255;
  return level * 255 / (levels - 1);
}

/* Colours are counted in 32x32x32 bins; middle colour of a bin: */
static int bin_red(int k) { return (k >> 10) * 255 / 31; }

static int bin_green(int k) { return ((k >> 5) & 31) * 255 / 31; }

static int bin_blue(int k) { return (k & 31) * 255 / 31; }

/* Counts the colours of the current band. With 13 bands, 4 lines of the neighbours are included, so that two
   neighbouring palettes look alike. */
static void make_histogram(void)
{
  int i, from = band->y0, to = band->y1;
  if (band_count > 1) {
    const int neighbour_lines = 4;
    from -= neighbour_lines;
    to += neighbour_lines;
    if (from < 0) from = 0;
    if (to > H) to = H;
  }
  memset(histogram, 0, sizeof histogram);
  for (i = from * W * 3; i < to * W * 3; i += 3)
    histogram[(rgb[i] >> 3) << 10 | (rgb[i + 1] >> 3) << 5 | rgb[i + 2] >> 3]++;
  bin_count = 0;
  for (i = 0; i < 32768; i++)
    if (histogram[i]) bins[bin_count++] = i;
}

/* How badly the current palette renders the histogram. */
static long palette_cost(void)
{
  long cost = 0;
  int i, j;
  for (i = 0; i < bin_count; i++) {
    int bin = bins[i], r = bin_red(bin), g = bin_green(bin), b = bin_blue(bin), nearest = 1 << 30;
    for (j = 0; j < usable; j++) {
      int d = colour_distance(r, g, b, band->palette[j]);
      if (d < nearest) nearest = d;
    }
    cost += (long)nearest * histogram[bin] >> 4;
  }
  return cost;
}

/* K-means: each colour moves to the mean of the bins which use it. */
static void improve_palette(int rounds)
{
  static int64_t sum[256][4];
  while (rounds--) {
    int i, j, changed = 0;
    memset(sum, 0, sizeof sum);
    for (i = 0; i < bin_count; i++) {
      int bin = bins[i], r = bin_red(bin), g = bin_green(bin), b = bin_blue(bin), nearest = 1 << 30, best = 0;
      uint32_t weight = histogram[bin];
      for (j = 0; j < usable; j++) {
        int d = colour_distance(r, g, b, band->palette[j]);
        if (d < nearest) nearest = d, best = j;
      }
      sum[best][0] += (int64_t)weight * r;
      sum[best][1] += (int64_t)weight * g;
      sum[best][2] += (int64_t)weight * b;
      sum[best][3] += weight;
    }
    for (j = first_free; j < usable - band->has_white; j++)
      if (sum[j][3])
        for (i = 0; i < 3; i++) {
          int value = to_hardware(sum[j][i] / sum[j][3]);
          if (value != band->palette[j][i]) changed = 1;
          band->palette[j][i] = value;
        }
    if (!changed) break;
  }
}

/* Starting palette: the most frequent colour, then each time the bin which needs a new colour most. Entry 0 is black
   when the Atari uses it for the border, the last one is white when subtitles are drawn in this band. */
static void seed_palette(void)
{
  static int nearest[32768];
  int i, j, n;
  long best;
  int next = 0;
  for (i = 0; i < bin_count; i++) {
    nearest[i] = 1 << 30;
    if (histogram[bins[i]] > histogram[bins[next]]) next = i;
  }
  if (first_free) {
    band->palette[0][0] = band->palette[0][1] = band->palette[0][2] = 0;
    best = -1;
    for (i = 0; i < bin_count; i++) {
      int bin = bins[i];
      nearest[i] = colour_distance(bin_red(bin), bin_green(bin), bin_blue(bin), band->palette[0]);
      long need = (long)nearest[i] * histogram[bin];
      if (need > best) best = need, next = i;
    }
  }
  if (band->has_white) {
    int *white_entry = band->palette[usable - 1];
    white_entry[0] = white_entry[1] = white_entry[2] = 255;
    if (!first_free)
      for (i = 0; i < bin_count; i++) nearest[i] = 1 << 30;
    for (best = -1, i = 0; i < bin_count; i++) {
      int bin = bins[i];
      j = colour_distance(bin_red(bin), bin_green(bin), bin_blue(bin), white_entry);
      if (j < nearest[i]) nearest[i] = j;
      long need = (long)nearest[i] * histogram[bin];
      if (need > best) best = need, next = i;
    }
  }
  for (n = first_free; n < usable - band->has_white; n++) {
    int bin_chosen = bins[next];
    band->palette[n][0] = bin_red(bin_chosen);
    band->palette[n][1] = bin_green(bin_chosen);
    band->palette[n][2] = bin_blue(bin_chosen);
    best = -1;
    for (i = 0; i < bin_count; i++) {
      int bin = bins[i];
      j = colour_distance(bin_red(bin), bin_green(bin), bin_blue(bin), band->palette[n]);
      if (j < nearest[i]) nearest[i] = j;
      long need = colours == 16 ? (long)nearest[i] * histogram[bin] : (long)(nearest[i] * sqrt(histogram[bin]));
      if (need > best) best = need, next = i;
    }
  }
}

/* Each colour takes the number of the most similar one in the band above (and below). If the Atari changes its
   palette a little late, because the disk holds the bus, it hardly shows. */
static void match_neighbours(void)
{
  int i, j, swap, changed = 1, end = usable - band->has_white;
  long cost[16][16];
  struct band_state *above = band > bands ? band - 1 : 0,
                    *below = band < bands + band_count - 1 && !band[1].is_new && band[1].version > 1 ? band + 1 : 0;
  if (band_count < 2 || (!above && !below)) return;
  for (i = first_free; i < end; i++)
    for (j = first_free; j < end; j++) {
      const int *colour = band->palette[i];
      cost[i][j] = (above ? colour_distance(colour[0], colour[1], colour[2], above->palette[j]) : 0) +
                   (below ? colour_distance(colour[0], colour[1], colour[2], below->palette[j]) : 0);
    }
  int order[16];
  for (i = 0; i < 16; i++) order[i] = i;
  while (changed) {
    changed = 0;
    for (i = first_free; i < end; i++)
      for (j = i + 1; j < end; j++)
        if (cost[order[j]][i] + cost[order[i]][j] < cost[order[i]][i] + cost[order[j]][j]) {
          swap = order[i];
          order[i] = order[j];
          order[j] = swap;
          changed = 1;
        }
  }
  int sorted[16][3];
  for (j = 0; j < 16; j++) memcpy(sorted[j], band->palette[order[j]], 12);
  memcpy(band->palette, sorted, sizeof sorted);
}

/* --- 16 colours: tuning for mixed shades --- */
#define TEST_POINTS 8
static int shade_count, shades[64][4];    /* r, g, b, weight */
static double stray_linear, stray_square; /* penalty of a colour far from the shade */

/* The 64 most frequent shades of the band (4 bits per component). */
static void find_shades(void)
{
  static int64_t sum[4096][4];
  static int used[4096];
  int i, j, count = 0;
  memset(sum, 0, sizeof sum);
  for (i = 0; i < bin_count; i++) {
    int bin = bins[i], shade = (bin >> 11) << 8 | ((bin >> 6) & 15) << 4 | ((bin >> 1) & 15);
    uint32_t weight = histogram[bin];
    if (!sum[shade][3]) used[count++] = shade;
    sum[shade][0] += (int64_t)weight * bin_red(bin);
    sum[shade][1] += (int64_t)weight * bin_green(bin);
    sum[shade][2] += (int64_t)weight * bin_blue(bin);
    sum[shade][3] += weight;
  }
  for (shade_count = 0; shade_count < 64 && shade_count < count; shade_count++) {
    int heaviest = shade_count;
    for (j = shade_count + 1; j < count; j++)
      if (sum[used[j]][3] > sum[used[heaviest]][3]) heaviest = j;
    i = used[shade_count];
    used[shade_count] = used[heaviest];
    used[heaviest] = i;
    i = used[shade_count];
    for (j = 0; j < 3; j++) shades[shade_count][j] = sum[i][j] / sum[i][3];
    shades[shade_count][3] = (int)sqrt((double)sum[i][3]);
  }
}

typedef float v4 __attribute__((vector_size(16)));
typedef int i4 __attribute__((vector_size(16)));

/* Number of the smallest of 16 values. All 16 colours are compared together, four at a time. */
static inline int smallest(const v4 *error)
{
  v4 lowest = error[0];
  i4 where = {0, 1, 2, 3}, numbers = where;
  int a;
  for (a = 1; a < 4; a++) {
    numbers += 4;
    i4 lower = error[a] < lowest;
    lowest = (v4)(((i4)error[a] & lower) | ((i4)lowest & ~lower));
    where = (numbers & lower) | (where & ~lower);
  }
  int best = 0;
  for (a = 1; a < 4; a++)
    if (lowest[a] < lowest[best] || (lowest[a] == lowest[best] && where[a] < where[best])) best = a;
  return where[best];
}

/* gap_*: each palette entry minus the shade; penalty: see stray_linear */
#define COLOUR_GAPS(r, g, b)                                                                                           \
  v4 gap_r[4], gap_g[4], gap_b[4], penalty[4];                                                                         \
  for (i = 0; i < 16; i++) {                                                                                           \
    const int *p = band->palette[i];                                                                                   \
    ((float *)gap_r)[i] = p[0] - (r);                                                                                  \
    ((float *)gap_g)[i] = p[1] - (g);                                                                                  \
    ((float *)gap_b)[i] = p[2] - (b);                                                                                  \
  }

/* How far the best mix of 8 points is from a shade, grain included. */
static double shade_error(const int *shade)
{
  int n, i, a;
  const float grain = band_count > 1 ? .05 : .15;
  COLOUR_GAPS(shade[0], shade[1], shade[2]) float sum_r = 0, sum_g = 0, sum_b = 0, grain_sum = 0;
  v4 plain[4];
  for (a = 0; a < 4; a++) {
    v4 d = 3 * gap_r[a] * gap_r[a] + 6 * gap_g[a] * gap_g[a] + 2 * gap_b[a] * gap_b[a];
    plain[a] = d;
    penalty[a] = (d * (float)stray_linear + d * d * (float)(stray_square / 40)) / 256;
  }
  for (i = usable; i < 16; i++) ((float *)penalty)[i] = 1e30f;
  for (n = 1; n <= TEST_POINTS; n++) {
    v4 error[4];
    float scale = 1.f / (n * n);
    for (a = 0; a < 4; a++) {
      v4 x = gap_r[a] + sum_r, y = gap_g[a] + sum_g, z = gap_b[a] + sum_b;
      error[a] = (3 * x * x + 6 * y * y + 4 * z * z) * scale + penalty[a];
    }
    int chosen = smallest(error);
    grain_sum += ((float *)plain)[chosen];
    sum_r += ((float *)gap_r)[chosen];
    sum_g += ((float *)gap_g)[chosen];
    sum_b += ((float *)gap_b)[chosen];
  }
  sum_r /= TEST_POINTS;
  sum_g /= TEST_POINTS;
  sum_b /= TEST_POINTS;
  return 3 * sum_r * sum_r + 6 * sum_g * sum_g + 4 * sum_b * sum_b + grain * grain_sum / TEST_POINTS;
}

/* The same for all the shades of the band. Stops as soon as the result is worse than "stop_at". */
static double mix_error(double stop_at)
{
  double error = 0;
  int s, i;
  for (s = 0; s < shade_count; s++) {
    int nearest = 1 << 30;
    for (i = 0; i < usable; i++) {
      int d = colour_distance(shades[s][0], shades[s][1], shades[s][2], band->palette[i]);
      if (d < nearest) nearest = d;
    }
    error += shades[s][3] * (shade_error(shades[s]) + .03 * nearest);
    if (error >= stop_at) break;
  }
  return error;
}

/* Moves the least useful colour to the shade which is rendered worst. 1 if something was gained. */
static int move_useless_colour(double *error)
{
  int s, j, k, moved = -1, done = 0, worst[3] = {-1, -1, -1};
  double badness[64];
  /* the three worst shades */
  for (s = 0; s < shade_count; s++) badness[s] = shades[s][3] * shade_error(shades[s]);
  for (k = 0; k < 3; k++) {
    for (s = 0; s < shade_count; s++)
      if ((k < 1 || s != worst[0]) && (k < 2 || s != worst[1]) && (worst[k] < 0 || badness[s] > badness[worst[k]]))
        worst[k] = s;
    if (worst[k] < 0) break;
  }
  for (k = 0; k < 3 && worst[k] >= 0; k++) {
    int kept[3];
    moved = -1;
    for (j = first_free; j < usable - band->has_white; j++) {
      memcpy(kept, band->palette[j], 12);
      for (s = 0; s < 3; s++) band->palette[j][s] = to_hardware(shades[worst[k]][s]);
      double new_error = mix_error(*error);
      if (new_error < *error * .995) *error = new_error, moved = j;
      memcpy(band->palette[j], kept, 12);
    }
    if (moved >= 0) {
      for (s = 0; s < 3; s++) band->palette[moved][s] = to_hardware(shades[worst[k]][s]);
      done = 1;
      break;
    }
  }
  return done;
}

/* Tunes the palette for what mixing can do. A dark pure shade (night blue, burgundy) needs a colour just as pure in
   the palette, otherwise the band drifts to grey and shows next to its neighbour. Each colour is tried one step away
   on each component, what lowers the error is kept. */
static void refine_palette(int rounds)
{
  int j, component, direction, changed = 1, moves = 10, new_scene = rounds > 2;
  find_shades();
  double error = mix_error(1e30);
  if (!new_scene) moves = 1;
  while (moves-- > 0 && move_useless_colour(&error));
  const int step = 255 / (levels - 1);
  while (rounds-- && changed) {
    changed = 0;
    for (j = first_free; j < usable - band->has_white; j++)
      for (component = 0; component < 3; component++)
        for (direction = -1; direction < 2; direction += 2) {
          int old = band->palette[j][component], wanted = to_hardware(old) + direction * step;
          if (levels == 8) wanted = to_hardware(old + direction * 37);
          if (wanted < 0 || wanted > 255) continue;
          band->palette[j][component] = wanted;
          double new_error = mix_error(error);
          if (new_error < error * .999)
            error = new_error, changed = 1;
          else
            band->palette[j][component] = old;
        }
  }
}

/* --- 256 colours: families --- */
#define FAMILIES 16
static int use_families;
static int family_palette[FAMILIES][16][3], family_size[FAMILIES], tile_family[TILES];
static uint8_t samples[TILES][32][3]; /* 32 points per tile are enough to choose */

/* Error of a tile drawn with one family only. */
static double family_error(int tile, int family)
{
  double error = 0;
  int i, k;
  for (i = 0; i < 32; i++) {
    int nearest = 1 << 30;
    for (k = 0; k < family_size[family]; k++) {
      int d = colour_distance(samples[tile][i][0], samples[tile][i][1], samples[tile][i][2], family_palette[family][k]);
      if (d < nearest) nearest = d;
    }
    error += nearest;
  }
  return error;
}

/* Colours of a family from its tiles: first the farthest points, then k-means. */
static void rebuild_family(int family, int from_scratch)
{
  static uint8_t(*points[500 * 32])[3];
  int count = 0, tile, i, k, round;
  for (tile = 0; tile < 500; tile++)
    if (tile_family[tile] == family)
      for (i = 0; i < 32; i++) points[count++] = &samples[tile][i];
  if (!count) return;
  if (from_scratch) {
    double mean[3] = {0};
    for (i = 0; i < count; i++)
      for (k = 0; k < 3; k++) mean[k] += (*points[i])[k];
    for (k = 0; k < 3; k++) family_palette[family][0][k] = mean[k] / count;
    static int nearest[500 * 32];
    for (i = 0; i < count; i++) nearest[i] = 1 << 30;
    for (k = 1; k < family_size[family]; k++) {
      long farthest = -1;
      int next = 0;
      for (i = 0; i < count; i++) {
        int d = colour_distance((*points[i])[0], (*points[i])[1], (*points[i])[2], family_palette[family][k - 1]);
        if (d < nearest[i]) nearest[i] = d;
        if (nearest[i] > farthest) farthest = nearest[i], next = i;
      }
      for (i = 0; i < 3; i++) family_palette[family][k][i] = (*points[next])[i];
    }
  }
  for (round = 0; round < (from_scratch ? 4 : 2); round++) {
    double sum[16][4];
    memset(sum, 0, sizeof sum);
    for (i = 0; i < count; i++) {
      int nearest = 1 << 30, mean = 0;
      for (k = 0; k < family_size[family]; k++) {
        int d = colour_distance((*points[i])[0], (*points[i])[1], (*points[i])[2], family_palette[family][k]);
        if (d < nearest) nearest = d, mean = k;
      }
      for (k = 0; k < 3; k++) sum[mean][k] += (*points[i])[k];
      sum[mean][3]++;
    }
    for (k = 0; k < family_size[family]; k++)
      if (sum[k][3])
        for (i = 0; i < 3; i++) family_palette[family][k][i] = sum[k][i] / sum[k][3] + .5;
  }
}

/* 256 colours = 16 families of 16, learnt from the tiles of the picture. Each tile goes to the family which renders
   it best, then each family recomputes its colours from its tiles. A family goes from dark to light in the shades of
   one part of the picture, so a tile can be sent with 4 planes instead of 8. Black is entry 0; 252 to 255 belong to
   the control bar of the Atari, so the last family has 12 colours. */
static void learn_families(void)
{
  int tile, i, k, family, round;
  static double mean[500][3];
  for (family = 0; family < FAMILIES; family++) family_size[family] = family == FAMILIES - 1 ? 12 : 16;
  for (tile = 0; tile < 500; tile++) {
    memset(mean[tile], 0, 24);
    for (i = 0; i < 32; i++) {
      int y = tile / TILES_X * 8 + i / 8 * 2 + ((i >> 1) & 1), x = tile % TILES_X * 16 + (i & 7) * 2 + ((i >> 3) & 1);
      for (k = 0; k < 3; k++) {
        samples[tile][i][k] = rgb[(y * W + x) * 3 + k];
        mean[tile][k] += samples[tile][i][k] / 32.;
      }
    }
  }

  /* start: the tiles which differ most */
  static double centre[FAMILIES][3], nearest[500];
  for (tile = 0; tile < 500; tile++) nearest[tile] = 1e30;
  memcpy(centre[0], mean[250], 24);
  for (family = 1; family < FAMILIES; family++) {
    int best = 0;
    for (tile = 0; tile < 500; tile++) {
      double d = 0;
      for (k = 0; k < 3; k++) d += (mean[tile][k] - centre[family - 1][k]) * (mean[tile][k] - centre[family - 1][k]);
      if (d < nearest[tile]) nearest[tile] = d;
      if (nearest[tile] > nearest[best]) best = tile;
    }
    memcpy(centre[family], mean[best], 24);
  }
  for (round = 0; round < 5; round++) {
    double sum[FAMILIES][4];
    memset(sum, 0, sizeof sum);
    for (tile = 0; tile < 500; tile++) {
      double best = 1e30;
      for (family = 0; family < FAMILIES; family++) {
        double d = 0;
        for (k = 0; k < 3; k++) d += (mean[tile][k] - centre[family][k]) * (mean[tile][k] - centre[family][k]);
        if (d < best) best = d, tile_family[tile] = family;
      }
      for (k = 0; k < 3; k++) sum[tile_family[tile]][k] += mean[tile][k];
      sum[tile_family[tile]][3]++;
    }
    for (family = 0; family < FAMILIES; family++)
      if (sum[family][3])
        for (k = 0; k < 3; k++) centre[family][k] = sum[family][k] / sum[family][3];
  }
  for (family = 0; family < FAMILIES; family++) rebuild_family(family, 1);
  for (round = 0; round < 4; round++) {
    static double error[500];
    int members[FAMILIES] = {0};
    for (tile = 0; tile < 500; tile++) {
      double best = 1e30;
      for (family = 0; family < FAMILIES; family++) {
        double d = family_error(tile, family);
        if (d < best) best = d, tile_family[tile] = family;
      }
      error[tile] = best;
      members[tile_family[tile]]++;
    }

    /* a family with no tile, or only one, starts again from the worst tile */
    int restarted[FAMILIES] = {0};
    if (round < 3)
      for (family = 0; family < FAMILIES; family++)
        if (members[family] < 2) {
          int best = 0;
          for (tile = 0; tile < 500; tile++)
            if (error[tile] > error[best]) best = tile;
          error[best] = 0;
          members[tile_family[best]]--;
          tile_family[best] = family;
          restarted[family] = 1;
        }
    for (family = 0; family < FAMILIES; family++) rebuild_family(family, restarted[family]);
  }

  /* each family keeps a dark colour; family 0 has true black as entry 0 */
  int darkest = 0;
  double darkest_level = 1e30;
  for (family = 0; family < FAMILIES - 1; family++) {
    double lowest = 1e30;
    for (k = 0; k < 16; k++) {
      double level = 3 * family_palette[family][k][0] + 6 * family_palette[family][k][1] + family_palette[family][k][2];
      if (level < lowest) lowest = level;
    }
    if (lowest < darkest_level) darkest_level = lowest, darkest = family;
  }
  {
    int x[16][3];
    memcpy(x, family_palette[0], sizeof x);
    memcpy(family_palette[0], family_palette[darkest], sizeof x);
    memcpy(family_palette[darkest], x, sizeof x);
  }
  {
    int best = 0;
    for (k = 1; k < 16; k++)
      if (3 * family_palette[0][k][0] + 6 * family_palette[0][k][1] + family_palette[0][k][2] <
          3 * family_palette[0][best][0] + 6 * family_palette[0][best][1] + family_palette[0][best][2])
        best = k;
    int x[3];
    memcpy(x, family_palette[0][best], 12);
    memcpy(family_palette[0][best], family_palette[0][0], 12);
    family_palette[0][0][0] = family_palette[0][0][1] = family_palette[0][0][2] = 0;
  }
  for (family = 0; family < FAMILIES; family++)
    for (k = 0; k < family_size[family]; k++)
      for (i = 0; i < 3; i++) band->palette[family * 16 + k][i] = to_hardware(family_palette[family][k][i]);
}

/* After a palette change: colour words of the Atari, order from dark to light, lookup table for 256 colours. */
static void prepare_band(void)
{
  int i, j, n = 1 << lut_bits, mask = n - 1;
  if (band_count == 1 && colours == 16)
    for (i = 0; i < 16; i++)
      for (j = i + 1; j < 16; j++)
        if (band->palette[j][0] * 3 + band->palette[j][1] * 6 + band->palette[j][2] <
            band->palette[i][0] * 3 + band->palette[i][1] * 6 + band->palette[i][2]) {
          int t[3];
          memcpy(t, band->palette[i], 12);
          memcpy(band->palette[i], band->palette[j], 12);
          memcpy(band->palette[j], t, 12);
        }
  if (colours == 16)
    for (i = 0; i < 16; i++) {
      int word[3];
      for (j = 0; j < 3; j++) {
        int level = (band->palette[i][j] * (levels - 1) + 127) / 255;
        word[j] = levels == 16 ? (level >> 1) | ((level & 1) << 3) : level;
      }
      band->words[i] = word[0] << 8 | word[1] << 4 | word[2];
    }
  if (colours == 16) {
    for (i = 0; i < 16; i++) band->by_brightness[i] = i;
    for (i = 0; i < 16; i++)
      for (j = i + 1; j < 16; j++) {
        int *a = band->palette[band->by_brightness[i]], *b = band->palette[band->by_brightness[j]];
        if (a[0] * 3 + a[1] * 6 + a[2] > b[0] * 3 + b[1] * 6 + b[2]) {
          uint8_t t = band->by_brightness[i];
          band->by_brightness[i] = band->by_brightness[j];
          band->by_brightness[j] = t;
        }
      }
  }
  if (colours == 256)
    for (i = 0; i < n * n * n; i++) {
      int r = (i >> 2 * lut_bits) * 255 / mask, g = ((i >> lut_bits) & mask) * 255 / mask, b = (i & mask) * 255 / mask,
          nearest = 1 << 30, best = 0;
      for (j = 0; j < usable; j++) {
        int t = colour_distance(r, g, b, band->palette[j]);
        if (t < nearest) nearest = t, best = j;
      }
      band->lut[i] = best;
    }
}
