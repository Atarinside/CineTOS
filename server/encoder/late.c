/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   STE: protection against a palette change which comes too late. */

#define LATE_POINTS 112
static uint16_t band_words[13][16]; /* palettes really sent */

/* When the CosmosEx holds the bus of the STE, the palette may change late: the beginning of the first line of a band
   is shown with the colours of the band above. So for each picture the colours are renumbered: the ones used there
   take the number of the nearest colour of the band above, above all the last numbers, which are written last. Points
   still at risk take a similar colour which does not move. */
static void hide_late_palette(void)
{
  int b, i, j, x, changed;
  static int palette[13][16][3];
  for (b = 0; b < band_count; b++) {
    memcpy(palette[b], bands[b].palette, sizeof palette[b]);
    memcpy(band_words[b], bands[b].words, 32);
  }
  for (b = 1; b < band_count; b++) {
    int end = usable - (bands[b].has_white || bands[b - 1].has_white), order[16], new_number[16], sorted[16][3];
    double cost[16][16], risk[16];
    uint8_t *line = pixels + bands[b].y0 * W;
    uint16_t words[16];
    for (i = 0; i < 16; i++) risk[i] = .4, order[i] = i;
    for (x = 0; x < LATE_POINTS; x++) risk[line[x]] += 1 - x / (double)LATE_POINTS;
    for (i = first_free; i < end; i++)
      for (j = first_free; j < end; j++)
        cost[i][j] = risk[i] * (.4 + j / 15.) *
                     sqrt(colour_distance(palette[b][i][0], palette[b][i][1], palette[b][i][2], palette[b - 1][j]));
    for (changed = 1; changed;) {
      changed = 0;
      for (i = first_free; i < end; i++)
        for (j = i + 1; j < end; j++)
          if (cost[order[j]][i] + cost[order[i]][j] < cost[order[i]][i] + cost[order[j]][j] - 1e-9) {
            int swap = order[i];
            order[i] = order[j];
            order[j] = swap;
            changed = 1;
          }
    }
    for (j = 0; j < 16; j++) {
      new_number[order[j]] = j;
      memcpy(sorted[j], palette[b][order[j]], 12);
      words[j] = band_words[b][order[j]];
    }
    memcpy(palette[b], sorted, sizeof sorted);
    memcpy(band_words[b], words, 32);
    for (i = 0; i < (bands[b].y1 - bands[b].y0) * W; i++) line[i] = new_number[line[i]];
    for (j = 0; j < 16; j++)
      risk[j] =
          (.4 + j / 15.) * colour_distance(palette[b][j][0], palette[b][j][1], palette[b][j][2], palette[b - 1][j]);
    for (x = 0; x < LATE_POINTS; x++) {
      int old = line[x], best = old;
      double weight = .5 * (1 - x / (double)LATE_POINTS), error = weight * risk[old];
      if (text_mask[bands[b].y0 * W + x]) continue;
      for (j = 0; j < usable; j++) {
        double d =
            colour_distance(palette[b][j][0], palette[b][j][1], palette[b][j][2], palette[b][old]) + weight * risk[j];
        if (d < error) error = d, best = j;
      }
      line[x] = best;
    }
  }
}
