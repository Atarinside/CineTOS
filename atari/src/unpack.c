/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Picture modes, and unpacking of the film. A film is a series of packets; each one holds the sound of one picture and
   the tiles of 16x8 pixels which changed since the previous picture. The format is described in docs/FORMAT.md.

   The player shows pictures from a ring. In 16 colours, tiles go into a reference picture which is then copied to the
   ring. In 256 colours that copy would be too slow: tiles are written directly into the new picture of the ring, and
   the ones it misses are taken from the previous picture. To know what is missing, each tile remembers when it last
   changed. */

#define NMODES 5

/* The five picture modes. Colours: 13 = 16 colours per band of 16 lines, 256, or 16. Rate in hundredths of pictures
   per second. machines: one bit per machine (1 ST, 2 STE, 4 TT, 8 Falcon) which may use it with a CosmosEx [0], with
   a network card [1]. */
static const struct {
  int colours, fps;
  u8 machines[2];
} modes[NMODES] = {
    {13, 2500, {6, 0}}, {13, 1250, {6, 6}}, {256, 1250, {4, 12}}, {16, 2500, {7, 12}}, {16, 1250, {7, 15}},
};

/* setting: what the user wants; stream_setting: what the server already applied to the current stream */
#define LIGHT setting[0]
static int setting[4], stream_setting[4], setting_serial, settings_neutral, saturation_gap;
static u8 channel_curve[3][256];
static u32 clock_200;

/* Supervisor. */
static s32 read_clock_200(void)
{
  clock_200 = HZ_200;
  return 0;
}

/* speeds in KB/s; packed_rate = 0 when the film is not compressed */
static int mode = -1, forced_rate, card_speed, packed_rate;

/* Is this picture mode possible on this machine, with this connection? */
static int mode_allowed(int which) { return modes[which].machines[use_network] >> machine_id & 1; }

/* Mode used the first time: the best allowed one, except on the plain ST, too slow for 25 frames/s. */
static int first_mode(void)
{
  int which;
  if (!machine_id) return 4;
  for (which = 0; !mode_allowed(which); which++);
  return which;
}

/* Rate to ask for, in KB/s. The network card is measured once; only a share of its speed is used, because the
   processor also has to unpack the picture and feed the sound. */
static int choose_rate(void)
{
  static const u8 share[4] = {15, 38, 50, 44};
  u32 start, total = 0;
  s32 got;
  int i, limit = modes[mode].colours == 256 ? 800 : modes[mode].fps == 2500 ? 820 : 430;
  u8 *buffer;
  if (forced_rate) return forced_rate;
  /* through the CosmosEx. Measured on a real TT in 256 colours: at 750 KB/s a picture took 83 ms instead of 80 */
  if (!use_network) return 380;
  if (!card_speed) {
    if ((s32)(buffer = (u8 *)Malloc(16384L)) <= 0) return 150;
    draw_text_id(5, 3, T_measure);
    format(url, "http://%s/t", server);
    if (!stream_open(url)) {
      Mfree(buffer);
      return 0;
    }

    /* slices of 64 KB, the best one counts: a lost packet does not spoil the measure */
    for (i = 0; i < 8; i++) {
      s32 speed;
      supexec(read_clock_200);
      start = clock_200;
      for (got = 0; got < 65536L; got += 16384)
        if (stream_read(buffer, 16384L) != 16384L) break;
      supexec(read_clock_200);
      start = clock_200 - start;
      if (got < 65536L) break;
      speed = 12800 / (start ? start : 1);
      if (speed > card_speed) card_speed = speed;
      total += start;
      if (total > 500) break;
    }
    stream_close();
    Mfree(buffer);
    if (!card_speed) return 0;
  }
  i = (s32)card_speed * share[machine_id] / 100;
  return i < 45 ? 45 : i > limit ? limit : i;
}

/* Time is counted in pictures unpacked ("turn"): when each tile and each row last changed, when each slot of the ring
   was filled */
static u16 tile_changed[500];
static u8 *previous_image;
/* One block of memory for the whole film, and its parts */
static u8 *film_block, *reference, *packet, *bar_canvas, *bar_buffer_a, *bar_buffer_b, *bar_scratch;
static u32 packet_max, image_size, film_height, meta_offset;
static int planes, line_bytes, bar_rows_dirty;
static u32 row_changed[25], slot_drawn[48], turn;
extern u8 *ring_base;
/* Palettes: as received, ready for the TT, per band, and corrected by the picture settings */
static u16 tt_palette_ready[256] __attribute__((aligned(4)));
static u16 palette_no, shown_palette_no;
static int shown_serial;
static u8 bar_canvas_16[6400] __attribute__((aligned(4)));
static u16 saved_tt_palette[256], band_palettes[208];
static u8 film_palette[1024] __attribute__((aligned(4)));
static u32 palette_out[256];
extern u16 tt_banks;
static u8 saved_tt_bank;

/* Supervisor. 256 colours of the TT and its current bank. */
static s32 save_tt_palette(void)
{
  saved_tt_bank = *(volatile u8 *)0xFFFF8263UL;
  int i;
  for (i = 0; i < 256; i++) saved_tt_palette[i] = ((volatile u16 *)0xFFFF8400UL)[i];
  return 0;
}

static s32 restore_tt_palette(void)
{
  *(volatile u8 *)0xFFFF8263UL = saved_tt_bank;
  int i;
  for (i = 0; i < 256; i++) ((volatile u16 *)0xFFFF8400UL)[i] = saved_tt_palette[i];
  return 0;
}

static u8 line_counts[7];

/* Supervisor. Number of displayed lines, counted by Timer B: 200, or 400 (read as 144, modulo 256) when the screen
   doubles them. A late interrupt can spoil one measure: seven are made and the most frequent value wins. */
static s32 count_screen_lines(void)
{
  volatile u8 *mfp = (volatile u8 *)0xFFFFFA00UL;
  volatile u32 *vbl_counter = (volatile u32 *)0x466UL;
  u32 vbl;
  u8 control = mfp[0x1B], enabled = mfp[7];
  int i, j, same, best = 0;
  mfp[7] = enabled & ~1;
  mfp[0x1B] = 0;
  vbl = *vbl_counter;
  while (*vbl_counter == vbl);
  for (i = 0; i < 7; i++) {
    mfp[0x1B] = 0;
    mfp[0x21] = 0;
    mfp[0x1B] = 8;
    vbl = *vbl_counter;
    while (*vbl_counter == vbl);
    line_counts[i] = -mfp[0x21];
  }
  mfp[0x1B] = control;
  mfp[0xB] = 0xFE;
  mfp[7] = enabled;
  for (i = 0; i < 7; i++) {
    for (same = j = 0; j < 7; j++) same += line_counts[j] == line_counts[i];
    if (same > best) {
      best = same;
      screen_lines = line_counts[i];
    }
  }
  return 0;
}

/* Called by the player before a film: sizes of the pictures, buffers, video mode. Returns 0 if memory is short. */
s32 film_begin(void)
{
  u32 size;
  u8 *next;
  int double_lines = machine_id == TT ? 2 : 1;
  is_256 = modes[mode].colours == 256;
  planes = is_256 ? 8 : 4;
  line_bytes = planes * 40;
  film_block = 0;
  palette_no = 0;
  shown_palette_no = 0xFFFF;
  bar_rows_dirty = 0;
  memset(row_changed, 0, sizeof row_changed);
  memset(slot_drawn, 0, sizeof slot_drawn);
  turn = 1;
  previous_image = 0;
  memset(tile_changed, 0, sizeof tile_changed);
  bar_buffer_a = bar_image;
  bar_buffer_b = bar_image_2;
  bar_canvas = bar_canvas_16;
  film_rez = 0;
  ring_max = packed_rate ? modes[mode].fps == 1250 ? 28 : 40 : 40;
  /* Size of a picture of the ring: screen, colours, sound */
  if (!is_256) {
    image_size = modes[mode].colours == 13 ? modes[mode].fps == 2500 ? 33792 : 34816
                 : modes[mode].fps == 2500 ? 33280
                                           : 34304;
    sound_offset = 32032;
    bar_offset = 25600;
    bar_blocks = 200;
  } else {
    film_height = machine_id == TT ? 480 : is_vga ? 240 : 200;
    meta_offset = film_height * 320;
    sound_offset = meta_offset + 8;
    image_size = meta_offset + 3840;
    bar_offset = (film_height - 40 * double_lines) * 320;
    bar_blocks = 400 * double_lines;
    if (machine_id == TT) film_rez = 7;
  }
  if (modes[mode].colours == 13) supexec(count_screen_lines);
  tt_banks = machine_id == TT && modes[mode].colours == 13;
  if (tt_banks) supexec(save_tt_palette);
  if (!packed_rate) return 1;
  /* Buffers of the compressed film */
  packet_max = is_256 ? 67584 : 35328;
  size = planes * 8000L + 512 + packet_max + (is_256 ? 25600 + 25600L * double_lines : 0);
  if ((s32)(film_block = next = (u8 *)Malloc(size + 16)) <= 0) {
    film_block = 0;
    return 0;
  }
  next = (u8 *)(((u32)next + 15) & ~15UL);
  reference = next;
  next += planes * 8000L;
  packet = next;
  next += 512 + packet_max;
  memset(reference, 0, planes * 8000L);
  if (is_256) {
    bar_canvas = next;
    bar_scratch = next + 12800;
    bar_buffer_a = next + 25600;
    bar_buffer_b = bar_buffer_a + 12800L * double_lines;
    if (machine_id == TT)
      supexec(save_tt_palette);
    else {
      /* Falcon: black palette during the mode change */
      VsetRGB(0, 256, reference);
      Vsync();
      VsetMode((is_vga ? 0x113 : 3) | (saved_mode & 0x20));
      VsetRGB(0, 256, reference);
    }
  }
  return 1;
}

/* Called by the player after a film: gives back the memory, the colours and the video mode. */
void film_end(void)
{
  if (tt_banks) supexec(restore_tt_palette);
  tt_banks = 0;
  if (is_256 && film_block) {
    if (machine_id == TT)
      supexec(restore_tt_palette);
    else {
      Vsync();
      VsetMode(menu_mode);
    }
  }
  if (film_block) Mfree(film_block);
  film_block = 0;
  is_256 = 0;
  reference = 0;
}

static int clamp_255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* Moves a colour away from (or towards) the grey of the same brightness. */
static void saturate(int *r, int *g, int *b)
{
  int grey = (int)((77L * *r + 150L * *g + 29L * *b) >> 8);
  *r = clamp_255(grey + (int)(((s32)(*r - grey) * saturation_gap) >> 8));
  *g = clamp_255(grey + (int)(((s32)(*g - grey) * saturation_gap) >> 8));
  *b = clamp_255(grey + (int)(((s32)(*b - grey) * saturation_gap) >> 8));
}

/* Interrupt. Loads the 256 colours of a picture, if they changed: new scene, or new picture settings. */
void show_palette_256(const u8 *image)
{
  const u8 *colours = image + meta_offset + 2304;
  int i;
  u16 number = *(const u16 *)(image + meta_offset);
  if (number == shown_palette_no && shown_serial == setting_serial) return;
  /* usual case: nothing to compute */
  if (settings_neutral) {
    shown_palette_no = number;
    shown_serial = setting_serial;
    if (machine_id == TT) {
      const u32 *from = (const u32 *)(image + meta_offset + 3328);
      volatile u32 *to = (volatile u32 *)0xFFFF8400UL;
      for (i = 0; i < 16; i++) {
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
      }
    } else {
      const u32 *from = (const u32 *)colours;
      volatile u32 *to = (volatile u32 *)0xFFFF9800UL;
      for (i = 0; i < 32; i++) {
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
        *to++ = *from++;
      }
    }
    return;
  }
  shown_palette_no = number;
  shown_serial = setting_serial;
  for (i = 0; i < 256; i++, colours += 4) {
    int r = colours[0], g = colours[1], b = colours[3];
    if (i < 252) {
      r = channel_curve[0][r];
      g = channel_curve[1][g];
      b = channel_curve[2][b];
      if (saturation_gap != 256) saturate(&r, &g, &b);
    }
    if (machine_id == TT)
      ((u16 *)palette_out)[i] = (r >> 4) << 8 | (g & 0xF0) | b >> 4;
    else
      palette_out[i] = (u32)r << 24 | (u32)g << 16 | b;
  }
  if (machine_id == TT)
    for (i = 0; i < 128; i++) ((volatile u32 *)0xFFFF8400UL)[i] = palette_out[i];
  else
    for (i = 0; i < 256; i++) ((volatile u32 *)0xFFFF9800UL)[i] = palette_out[i];
}

/* Number of this picture in the ring */
static int ring_slot(const u8 *image)
{
  u16 slot = (u32)(image - ring_base) / 256 / (image_size / 256);
  return slot > 47 ? 47 : slot;
}

/* 16 colours: reference picture -> picture of the ring. Only copies the rows (16x8 tiles) which changed since this
   slot was last used, and the ones where the control bar may have been drawn. */
static void copy_changed_rows(u8 *image)
{
  int i, j, slot = ring_slot(image);
  u32 last_drawn = slot_drawn[slot];
  if (bar_on) bar_rows_dirty = ring_count + 3;
  slot_drawn[slot] = turn;

#define ROW_DIRTY(i) (!last_drawn || row_changed[i] > last_drawn || (bar_rows_dirty && (i) >= 20))
  for (i = 0; i < 25; i = j) {
    int dirty = ROW_DIRTY(i);
    for (j = i + 1; j < 25 && dirty == ROW_DIRTY(j); j++);
    if (dirty) copy_fast(image + i * 1280L, reference + i * 1280L, (j - i) * 1280L);
  }
  if (bar_rows_dirty) bar_rows_dirty--;
}

/* Tile routines of support.S: (picture, map, rows, data) -> next data. "map" has one 32-bit word per row, highest bit
   = left tile */
extern u8 *family_ptr;
typedef const u8 *TILE_ROUTINE(u8 *, const u32 *, int, const u8 *);
extern TILE_ROUTINE tiles_full_8, tiles_full_8_twice, tiles_half_8, tiles_half_8_twice, tiles_full_4,
    tiles_full_4_twice, tiles_half_4, tiles_half_4_twice, tiles_copy, tiles_copy_twice;

/* Clears a block whose size is a multiple of 32. */
static void clear_fast(u8 *buffer, u32 size)
{
  u32 *dst = (u32 *)buffer;
  for (size >>= 5; size; size--) {
    dst[0] = 0;
    dst[1] = 0;
    dst[2] = 0;
    dst[3] = 0;
    dst[4] = 0;
    dst[5] = 0;
    dst[6] = 0;
    dst[7] = 0;
    dst += 8;
  }
}

/* 256 colours. Rows 0 to 19: the tiles go straight into the new picture; the ones which changed since this slot was
   last used are taken from the previous picture. Rows 20 to 24, where the control bar may be drawn, go through the
   reference picture. Returns the size of the picture, as if it had been read from a file. */
static s32 unpack_256(u8 *image, const u8 *packet_head, const u8 *sound, int flags, int sound_size)
{
  int twice = machine_id == TT, i, j, n;
  u32 border = twice ? 12800 : (film_height - 200) / 2 * 320, last_drawn, sent[25], older[20],
      row_step = twice ? 5120 : 2560;
  const u32 *map[4];
  const u8 *data = sound + sound_size, *next_data = 0;
  u8 *picture = image + border;
  int slot = ring_slot(image);
  static TILE_ROUTINE *const routines[2][5] = {
      {tiles_full_8, tiles_half_8, tiles_full_4, tiles_half_4, tiles_copy},
      {tiles_full_8_twice, tiles_half_8_twice, tiles_full_4_twice, tiles_half_4_twice, tiles_copy_twice}};
  map[0] = (const u32 *)(packet_head + 128);
  map[1] = flags & 4 ? (const u32 *)(packet_head + 12) : 0;
  map[2] = map[3] = 0;
  turn++;
  last_drawn = slot_drawn[slot];
  slot_drawn[slot] = turn;
  /* maps 2 and 3: tiles in 4 planes, the other 4 come from a family number per tile */
  if (flags & 8) {
    u8 *families;
    const u8 *skip = data;
    for (j = 0; j < 2; j++)
      if (map[j])
        for (i = 0; i < 25; i++) {
          u32 bits = map[j][i];
          while (bits) {
            skip += 128 >> j;
            bits &= bits - 1;
          }
        }
    next_data = skip;
    map[2] = (const u32 *)skip;
    map[3] = (const u32 *)(skip + 100);
    skip += 200;
    families = (u8 *)skip;
    for (n = 0, j = 2; j < 4; j++)
      for (i = 0; i < 25; i++) {
        u32 bits = map[j][i];
        while (bits) {
          n++;
          bits &= bits - 1;
        }
      }
    next_data = skip + ((n + 1) & ~1);
    family_ptr = families;
  }
  if (!last_drawn) clear_fast(image, meta_offset);
  for (i = 0; i < 25; i++) {
    u32 bits = 0;
    for (j = 0; j < 4; j++)
      if (map[j]) bits |= map[j][i];
    sent[i] = bits;
    if (bits && i >= 20) row_changed[i] = turn;
  }
  /* tiles missing from this slot: they are in the previous picture */
  for (n = 0, i = 0; i < 20; i++) {
    u32 bits = sent[i], missing = 0, bit = 0x80000000UL;
    for (j = 0; j < 20; j++, n++, bit >>= 1)
      if (bits & bit)
        tile_changed[n] = turn;
      else if (tile_changed[n] > (u16)last_drawn)
        missing |= bit;
    older[i] = missing;
  }
  if (previous_image && previous_image != image) routines[twice][4](picture, older, 20, previous_image + border);
  for (j = 0; j < 4; j++)
    if (map[j]) {
      if (j == 2) data = next_data;
      data = routines[twice][j](picture, map[j], 20, data);
      data = routines[0][j](reference + 20 * 2560L, map[j] + 20, 5, data);
    }
  previous_image = image;
  if (bar_on) bar_rows_dirty = ring_count + 3;
  for (i = 20; i < 25; i = j) {
    int dirty = !last_drawn || row_changed[i] > last_drawn || bar_rows_dirty;
    for (j = i + 1; j < 25 && dirty == (!last_drawn || row_changed[j] > last_drawn || bar_rows_dirty); j++);
    if (!dirty) continue;
    if (twice)
      copy_doubled(picture + i * row_step, reference + i * 2560L, (j - i) * 8);
    else
      copy_fast(picture + i * row_step, reference + i * 2560L, (j - i) * 2560L);
  }
  if (bar_rows_dirty) {
    if (border) clear_fast(image + meta_offset - border, border);
    bar_rows_dirty--;
  }
  /* sound and colours go with the picture */
  *(u16 *)(image + sound_offset) = sound_size;
  copy_fast(image + sound_offset + 2, sound, (sound_size + 31) & ~31);
  *(u16 *)(image + meta_offset) = palette_no;
  copy_fast(image + meta_offset + 2304, film_palette, 1024);
  if (twice) copy_fast(image + meta_offset + 3328, (u8 *)tt_palette_ready, 512);
  return image_size;
}

/* Reads one packet of the compressed film and builds the next picture of the ring. 0 in case of error or at the end.
   The format is described in docs/FORMAT.md. */
static s32 unpack(u8 *image)
{
  u8 *head = packet;
  const u8 *data = head + 256;
  s32 size;
  int i;
  u16 flags, sound_size;
  if (stream_read(head, 512) != 512 || head[0] != 'T' || head[1] != 'R') return 0;
  size = *(u16 *)(head + 2) * 512L;
  if (size > packet_max || (size && stream_read(head + 512, size) != size)) return 0;
  flags = *(u16 *)(head + 4);
  sound_size = *(u16 *)(head + 6);
  if (sound_size > 2008 || sound_size & 1) return 0;
  /* new palette of 256 colours */
  if (flags & 1) {
    copy_fast(film_palette, data, 1024);
    palette_no = *(u16 *)(head + 10);
    data += 1024;
    if (machine_id == TT)
      for (i = 0; i < 256; i++)
        tt_palette_ready[i] =
            (film_palette[4 * i] >> 4) << 8 | (film_palette[4 * i + 1] & 0xF0) | film_palette[4 * i + 3] >> 4;
  }
  /* 13 palettes, one per band of 16 lines */
  if (flags & 2) {
    copy_fast((u8 *)band_palettes, data, 416);
    data += 416;
  }
  if (is_256) return unpack_256(image, head, data, flags, sound_size);
  turn++;
  for (i = 0; i < 25; i++)
    if (((u32 *)(head + 128))[i]) row_changed[i] = turn;
  draw_tiles_4(reference, head + 128, data + sound_size);
  copy_changed_rows(image);
  *(u16 *)(image + sound_offset) = sound_size;
  copy_fast(image + sound_offset + 2, data, (sound_size + 31) & ~31);
  if (modes[mode].colours == 13) {
    copy_fast(image + (modes[mode].fps == 2500 ? 33040 : 34048), (u8 *)band_palettes, 416);
    memcpy(image + 32000, band_palettes, 32);
  } else
    memcpy(image + 32000, head + 32, 32);
  return image_size;
}

/* Called by the player to fill the ring: raw picture, or packet to unpack. The film header (32768 bytes) also goes
   through here. */
s32 read_image(u8 *buffer, s32 size)
{
  s32 got;
  if (packed_rate && size != 32768L) return size == image_size ? unpack(buffer) : 0;
  got = stream_read(buffer, size);
  if (packed_rate && got == size) {
    buffer[6] = '4';
    *(u32 *)(buffer + 20) = image_size;
    *(u32 *)(buffer + 28) = modes[mode].colours == 13 ? modes[mode].fps == 2500 ? 33040 : 34048 : 0;
  }
  return got;
}

/* Changing the resolution clears the first picture: it waits in the place of the second one. */
void first_image_keep(u8 *image) { copy_fast(image + image_size, image, image_size); }

void first_image_back(u8 *image) { copy_fast(image, image + image_size, image_size); }
