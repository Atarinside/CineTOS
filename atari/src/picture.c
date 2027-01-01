/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Falcon sound path, volume, and picture settings (brightness, contrast, saturation, tint). */

/* Falcon sound: direct path from the DMA to the converter, at the STE frequencies. */
static void falcon_sound(int on)
{
  if (machine_id != FALCON) return;
  if (on) {
    Locksnd();
    saved_left = Soundcmd(0, -1);
    saved_right = Soundcmd(1, -1);
    saved_adder = Soundcmd(4, -1);
    Soundcmd(6, 0);
    Setsndmode(2);
    Settracks(0, 0);
    Devconnect(0, 8, 0, 0, 1);
  } else {
    Soundcmd(0, saved_left);
    Soundcmd(1, saved_right);
    if (falcon_muted) Soundcmd(4, saved_adder);
    falcon_muted = 0;
    Unlocksnd();
  }
}

/* Supervisor. Falcon: attenuation of the converter. STE, Mega STE, TT: master volume of the LMC1992, 2 dB per step. ST:
 * the YM level table is squeezed around its middle. */
static void apply_volume(void)
{
  int i, k;
  if (machine_id == FALCON) {
    /* the adder input is only touched for silence */
    int attenuation = volume ? (10 - volume) * 3 / 2 * 16 : 240;
    Soundcmd(0, attenuation);
    Soundcmd(1, attenuation);
    if (!volume || falcon_muted) Soundcmd(4, volume ? saved_adder : 0);
    falcon_muted = !volume;
    return;
  }
  if (audio_dma_active) {
    int level = volume ? 30 + volume : 0;
    for (i = 0; i < 2000 && *(volatile u16 *)0xFFFF8924UL != 0x7FF; i++)
      if (i > 200) break;
    *(volatile u16 *)0xFFFF8924UL = 0x7FF;
    *(volatile u16 *)0xFFFF8922UL = 0x4C0 | level;
  } else
    for (i = 0; i < 256; i++) {
      int source = 128 + (i - 128) * volume / 10;
      for (k = 0; k < 3; k++) ((u32 *)ym_lut)[i * 3 + k] = ((u32 *)ym_levels_full)[source * 3 + k];
    }
}

/* Difference between the wanted setting and the one already applied by the server, as an index into a table. */
static int setting_gap(int which, int middle)
{
  int gap = setting[which] - stream_setting[which] + middle;
  return gap < 0 ? 0 : gap > 2 * middle ? 2 * middle : gap;
}

/* Supervisor. Brightness, contrast, saturation and tint. The Atari corrects its colours at once; the server makes a
   clean picture when the panel is closed. Builds channel_curve (256 colours) or colour_table (every possible 12-bit
   colour -> corrected colour). */
static void apply_picture_settings(void)
{
  static u8 tone[256];
  static s16 mix[3][3][16];
  static u16 direct[3][16], level_word[3][1280];
  const int step = is_256 ? 1 : 17;
  int r, g, b, i, sat;
  u16 *out = colour_table;
  const u8 *light = light_curve[setting_gap(0, 8)], *contrast = contrast_curve[setting_gap(1, 10)];
  s32 sum;
  settings_neutral = 1;
  for (i = 0; i < 4; i++)
    if (setting[i] != stream_setting[i]) settings_neutral = 0;
  colours_direct = settings_neutral && machine_id;
  /* gain in 1/256; the server picture cannot be re-coloured if it was sent in black and white */
  sat = stream_setting[2] ? setting[2] * 256 / stream_setting[2] : 0;
  if (sat > 1280) sat = 1280;
  saturation_gap = sat;
  for (i = 0; i < 256; i += step) {
    int a = i, d = i >> 4, f = i & 15;
    if (setting[0] != stream_setting[0]) {
      a = light[d] * 17;
      a += (((d < 15 ? light[d + 1] * 17 : 255) - a) * f) >> 4;
    }
    if (setting[1] != stream_setting[1]) {
      d = a / 17;
      f = a % 17;
      a = contrast[d];
      if (d < 15) a += (contrast[d + 1] - a) * f / 17;
    }
    tone[i] = a;
  }
  for (g = 0; g < 3; g++) {
    u32 gain = tint_gain[g == 1 ? 10 : g ? 20 - setting_gap(3, 10) : setting_gap(3, 10)];
    for (i = 0; i < 256; i += step) {
      u32 v = (u16)tone[i] * (u16)gain >> 8;
      channel_curve[g][i] = v > 255 ? 255 : v;
    }
  }
  setting_serial++;
  if (is_256) {
    if (pause) pal_due = cur_img;
    return;
  }
/* colour level 0-15 -> STE or ST bit order */
#define COLOUR_BITS(o) (machine_id ? (o) >> 1 | ((o) & 1) << 3 : (o) >> 1)
  /* level in 1/8 steps -> clamped level, at its place in the colour word */
  if (!level_word[0][1279])
    for (i = 0; i < 1280; i++) {
      int o = (i - 576) >> 3;
      o = o < 0 ? 0 : o > 15 ? 15 : o;
      for (b = 0; b < 3; b++) level_word[b][i] = COLOUR_BITS(o) << (8 - 4 * b);
    }
  /* each of the 4096 colours is a sum of three contributions: no multiplication in the inner loop */
  for (r = 0; r < 16; r++) {
    int v = machine_id ? (r & 7) << 1 | r >> 3 : (r & 7) * 2 + ((r & 7) > 3);
    for (i = 0; i < 3; i++) {
      static const u8 y[3] = {77, 150, 29};
      int a = channel_curve[i][v * 17], o = (a * 15 + 128) >> 8;
      direct[i][r] = COLOUR_BITS(o) << (8 - 4 * i);
      for (b = 0; b < 3; b++) {
        sum = (s32)a * 15 * (((256L - sat) * y[i]) >> 8) + (b == i ? (s32)a * 15 * sat : 0);
        mix[i][b][r] = (sum >> 13) + (i ? 0 : 580);
      }
    }
  }
  if (sat == 256)
    for (r = 0; r < 16; r++)
      for (g = 0; g < 16; g++) {
        u16 red_green = direct[0][r] | direct[1][g];
        for (b = 0; b < 16; b++) *out++ = red_green | direct[2][b];
      }
  else
    for (r = 0; r < 16; r++)
      for (g = 0; g < 16; g++) {
        const u16 *x = level_word[0] + mix[0][0][r] + mix[1][0][g], *y = level_word[1] + mix[0][1][r] + mix[1][1][g],
                  *z = level_word[2] + mix[0][2][r] + mix[1][2][g];
        const s16 *blue_r = mix[2][0], *v = mix[2][1], *blue_b = mix[2][2];
        for (b = 16; b; b--) *out++ = x[*blue_r++] | y[*v++] | z[*blue_b++];
      }
  if (pause) pal_due = cur_img;
}
