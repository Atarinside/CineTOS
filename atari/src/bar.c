/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Control bar at the bottom of the film: 40 lines (160 to 199). It is drawn in bar_canvas, copied to one of two
   buffers, and the interrupt of the player puts it over each new picture. Nothing here may be slow: the film is
   playing.

   In 16 colours the bar has its own palette, except on the Falcon (one palette for the whole picture: see choose_inks).
   In 256 colours the film never uses the last entries of the palette, they belong to the bar. */

/* What the user can ask for. The first twelve have a button in the bar, in this order */
enum {
  BACK_10,
  BACK_1,
  FRAME_BACK,
  PLAY_PAUSE,
  FRAME_NEXT,
  AHEAD_1,
  AHEAD_10,
  VOLUME_DOWN,
  VOLUME_UP,
  PICTURE,
  INFO,
  QUIT,
  BUTTONS,
  LIGHT_DOWN,
  LIGHT_UP,
  HELP
};

#define BUTTON_Y 14
static u8 ym_levels_full[3072];
#define BAR_MARGIN 8
static char film_info[6][40], bar_message[42];
/* start_ms: position of the first picture of the stream; frame_ms: 40 or 80; target_ms: where the next stream starts */
static u32 start_ms, frame_ms, target_ms, film_seconds, shown_second, bar_time, message_time;
/* bar_page: 0 buttons, 1 and 2 information, 3 picture settings */
static int shown_seek, frames_to_skip, panel_row, mouse_x = 160, mouse_y = 20, button_over = -1, mouse_was_down,
                                                  bar_page, bar_painted, was_paused;
static const u16 bar_colours[16] = {0x000, 0xFFF, 0xF00, 0xFF0, 0x02F, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFFF};

/* Subtitle tracks of the film; 99 = let the server choose */
static char subtitle_names[15][30];
static int subtitle_count, subtitle_on, subtitle_choice, subtitle_wanted = 99;
static u32 subtitle_time;
/* Jump being prepared: 0 none, 1 with the keys or buttons, 2 slider held with the mouse */
static int seek_mode;
static u32 seek_ms, seek_time;
static void bar_say(const char *);

/* Supervisor. Next key pressed, without waiting: ASCII code in bits 0-7, scan code in bits 16-23; 0 if none. */
static u32 read_key(void) { return Bconstat(2) ? Bconin(2) : 0; }

/* S key: next subtitle track, or none. The film restarts a little later, to leave time to choose. */
static void next_subtitle(u32 now)
{
  char line[80];
  if (!subtitle_count) {
    bar_say(_(no_subtitles));
    return;
  }
  subtitle_choice = (subtitle_choice + 1) % (subtitle_count + 1);
  subtitle_time = now;
  format(line, _(subtitles), subtitle_choice ? subtitle_names[subtitle_choice - 1] : _(none));
  bar_say(line);
}

/* Colours of the bar: background, text, highlight, title, button */
static u8 ink[5];
static u16 seen_palette[16];

/* One component of an STE colour, 0 to 15. The STE keeps its lowest bit at the top, for compatibility with the ST. */
static int ste_level(u16 colour, int shift)
{
  int level = colour >> shift & 15;
  return (level & 7) << 1 | level >> 3;
}

/* Falcon, 16 colours: one palette for the whole picture, so the bar uses the nearest colours found in the film. 1 if
   they changed. */
static int choose_inks(void)
{
  static const u8 wanted[5][3] = {{0, 0, 1}, {15, 15, 15}, {15, 0, 0}, {15, 15, 0}, {0, 4, 15}};
  int i, j, changed = 0;
  for (i = 0; i < 16; i++)
    if (seen_palette[i] != shown_palette[i]) {
      seen_palette[i] = shown_palette[i];
      changed = 1;
    }
  if (!changed) return 0;
  for (i = 0; i < 5; i++) {
    int best = 0;
    s32 nearest = 0x7FFFFFFFL;
    for (j = 0; j < 16; j++) {
      int dr = ste_level(seen_palette[j], 8) - wanted[i][0], dg = ste_level(seen_palette[j], 4) - wanted[i][1],
          db = ste_level(seen_palette[j], 0) - wanted[i][2];
      s32 distance = 3 * dr * dr + 6 * dg * dg + 2 * db * db;
      if (i > 1 && (j == ink[0] || j == ink[1])) distance += 60;
      if (distance < nearest) {
        nearest = distance;
        best = j;
      }
    }
    ink[i] = best;
  }
  return 1;
}

/* 8 pixels of the bar: "mask" in one colour, the rest in another. */
static void put_byte(int column, int y, int mask, int colour, int back)
{
  u8 *dst = bar_canvas + (u32)(u16)(y + BAR_MARGIN) * (u16)line_bytes + (column >> 1) * planes * 2 + (column & 1);
  int plane;
  colour = ink[colour];
  back = ink[back];
  for (plane = 0; plane < planes; plane++, dst += 2)
    *dst = (colour >> plane & 1 ? mask : 0) | (back >> plane & 1 ? ~mask : 0);
}

/* Text in the bar, "length" characters, padded with spaces. */
static void bar_text(int column, int y, const char *s, int length, int colour, int back)
{
  int row;
  for (; length--; column++) {
    u8 letter = *s ? *s++ : ' ';
    for (row = 0; row < 8; row++) put_byte(column, y + row, font[letter + row * font_stride], colour, back);
  }
}

/* One 24-pixel button, highlighted when the mouse is over it. */
static void draw_button(int button)
{
  const u8 *icon = icons[button == PLAY_PAUSE && !pause ? BUTTONS : button];
  int y, column = button * 3, colour = button == button_over ? 2 : 1, back = button == button_over ? 3 : 4;
  for (y = 0; y < 18; y++) {
    /* one pixel between two buttons */
    int frame = y == 0 || y == 17;
    put_byte(column, BUTTON_Y + y, frame ? 0 : icon[(y - 1) * 3] & 0x7F, colour, frame ? 0 : back);
    put_byte(column + 1, BUTTON_Y + y, frame ? 0 : icon[(y - 1) * 3 + 1], colour, frame ? 0 : back);
    put_byte(column + 2, BUTTON_Y + y, frame ? 0 : icon[(y - 1) * 3 + 2] & 0xFE, colour, frame ? 0 : back);
    if (!frame) {
      u8 *dst = bar_canvas + (s32)(BUTTON_Y + BAR_MARGIN + y) * line_bytes + ((column + 2) >> 1) * planes * 2 +
                ((column + 2) & 1);
      int plane;
      for (plane = 0; plane < planes; plane++) dst[2 * plane] = (dst[2 * plane] & 0xFE) | (ink[0] >> plane & 1);
    }
  }
}

/* Position in the film, in ms. */
static u32 film_position(void) { return start_ms + (frames_shown ? frames_shown - 1 : 0) * frame_ms; }

/* Seconds -> h:mm:ss */
static void format_time(char *out, u32 seconds)
{
  format(out, "%d:%2:%2", seconds / 3600, seconds / 60 % 60, seconds % 60);
}

/* Time gauge: first character column, width in pixels */
#define GAUGE_COL 9
#define GAUGE_DOTS 144

/* Sets some pixels without touching the others. */
static void put_dots(int column, int y, int mask, int colour)
{
  u8 *dst = bar_canvas + (u32)(u16)(y + BAR_MARGIN) * (u16)line_bytes + (column >> 1) * planes * 2 + (column & 1);
  int plane;
  for (plane = 0; plane < planes; plane++)
    dst[2 * plane] = colour >> plane & 1 ? dst[2 * plane] | mask : dst[2 * plane] & ~mask;
}

/* Position in the film -> pixel of the time gauge. */
static int gauge_x(u32 seconds)
{
  u32 x = film_seconds ? seconds * GAUGE_DOTS / film_seconds : 0;
  return x > GAUGE_DOTS ? GAUGE_DOTS : (int)x;
}

/* Time, gauge with its slider, duration (or the distance of the jump being prepared), or the current message. Unless
   "full", only draws the digits and pixels which changed: the film must not wait. */
static void draw_time_line(int full)
{
  static char drawn[10];
  static int drawn_x, drawn_state;
  char line[24];
  int y, column, x, i, first, last, state = seek_mode ? 1 : 0;
  u32 here = film_position(), target = seek_mode ? seek_ms : here, seconds = target / 1000;
  if (bar_message[0]) {
    bar_text(0, 3, "", 40, 1, 0);
    for (x = 0; bar_message[x]; x++);
    bar_text((40 - x) >> 1, 3, bar_message, x, 3, 0);
    drawn_state = -1;
    return;
  }
  if (state != drawn_state) full = 1;
  drawn_state = state;
  format_time(line, seconds);
  if (full) {
    bar_text(0, 3, " ", 1, 1, 0);
    for (i = 0; i < 9; i++) drawn[i] = 0;
  }
  for (i = 0; line[i]; i++)
    if (line[i] != drawn[i]) {
      bar_text(1 + i, 3, line + i, 1, seek_mode ? 2 : 3, 0);
      drawn[i] = line[i];
    }
  for (; i < 8; i++)
    if (drawn[i] != ' ') {
      bar_text(1 + i, 3, " ", 1, 1, 0);
      drawn[i] = ' ';
    }
  x = gauge_x(seconds);
  first = 0;
  last = GAUGE_DOTS / 8 - 1;
  if (!full) {
    first = ((x < drawn_x ? x : drawn_x) - 2) >> 3;
    if (first < 0) first = 0;
    column = ((x > drawn_x ? x : drawn_x) + 1) >> 3;
    if (column < last) last = column;
  }
  if (full || x != drawn_x)
    for (column = first; column <= last; column++) {
      int dots = x - column * 8, mask = dots >= 8 ? 0xFF : dots <= 0 ? 0 : 0xFF00 >> dots, knob = 0;
      for (i = -2; i < 2; i++)
        if (dots + i >= 0 && dots + i < 8) knob |= 0x80 >> (dots + i);
      for (y = 3; y < 11; y++) {
        int edge = y == 3 || y == 10;
        put_byte(GAUGE_COL + column, y, edge ? 0 : mask & 0xFF, 2, edge ? 0 : 1);
        if (knob) put_dots(GAUGE_COL + column, y, knob, ink[3]);
      }
    }
  drawn_x = x;
  if (seek_mode) {
    u32 gap = (target > here ? target - here : here - target) / 1000;
    format(line, " %s%d %s", target >= here ? "+" : "-", gap < 60 ? gap : (gap + 30) / 60, gap < 60 ? "s" : _(minutes));
    bar_text(GAUGE_COL + GAUGE_DOTS / 8, 3, line, 9, 2, 0);
  } else if (full) {
    format_time(line, film_seconds);
    bar_text(GAUGE_COL + GAUGE_DOTS / 8, 3, " ", 1, 1, 0);
    bar_text(GAUGE_COL + GAUGE_DOTS / 8 + 1, 3, line, 8, 1, 0);
  }
  if (full) {
    bar_text(36, 3, "", 4, 1, 0);
    if (subtitle_count) bar_text(37, 3, "ST", 2, 1, subtitle_on ? 2 : 4);
  }
}

/* Mouse pointer, drawn in the bar itself. */
static void draw_pointer(u8 *bar)
{
  static const u16 black[12] = {0x8000, 0xC000, 0xE000, 0xF000, 0xF800, 0xFC00,
                                0xFE00, 0xFF00, 0xF800, 0xD800, 0x8C00, 0x0C00};
  static const u16 white[12] = {0, 0, 0x4000, 0x6000, 0x7000, 0x7800, 0x7C00, 0x7000, 0x5000, 0x0800, 0x0800, 0};
  int y, plane, shift = mouse_x & 15;
  u16 *dst = (u16 *)(bar + (s32)(mouse_y + BAR_MARGIN) * line_bytes + (mouse_x >> 4) * planes * 2);
  for (y = 0; y < 12 && mouse_y + y < 32; y++, dst += line_bytes >> 1) {
    u32 mask = ((u32)black[y] << 16) >> shift, light = ((u32)white[y] << 16) >> shift;
    for (plane = 0; plane < planes; plane++) {
      u32 dots = (ink[1] >> plane & 1 ? light : 0) | (ink[0] >> plane & 1 ? mask & ~light : 0);
      dst[plane] = (dst[plane] & ~(mask >> 16)) | dots >> 16;
      if (mouse_x < 304) dst[plane + planes] = (dst[plane + planes] & ~mask) | dots;
    }
  }
}

/* Text centred in a button of 7 characters. */
static void panel_button(int y, const char *s)
{
  int length = 0;
  while (s[length]) length++;
  bar_text(33, y, "", 7, 1, 4);
  bar_text(33 + (length < 7 ? (7 - length) / 2 : 0), y, s, length < 7 ? length : 7, 1, 4);
}

/* Picture settings: four gauges, reset and OK. Columns: name 1, minus 12, gauge 16 to 25, plus 27, value 30, buttons 33
 * to 39. Unless "full", only draws what changed. */
static void draw_panel(int full)
{
  const char *names[4];
  static s16 drawn[4], drawn_row;
  int row, column, y;
  char number[8];
  names[0] = _(light);
  names[1] = _(contrast);
  names[2] = _(saturation);
  names[3] = _(tint);
  for (row = 0; row < 4; row++) {
    int value = setting[row], filled = row ? value * 8 : (value + 1) * 8, colour = row == panel_row ? 3 : 1,
        with_name = full || (panel_row != drawn_row && (row == panel_row || row == drawn_row));
    if (!with_name && value == drawn[row]) continue;
    if (with_name) {
      bar_text(0, row * 8, row == panel_row ? "\257" : "", 1, 3, 0);
      bar_text(1, row * 8, names[row], 10, colour, 0);
    }
    if (full) {
      bar_text(12, row * 8, " -", 3, 1, 4);
      bar_text(27, row * 8, " +", 3, 1, 4);
    }
    for (y = full ? 0 : 1; y < (full ? 7 : 6); y++)
      for (column = 0; column < 10; column++) {
        int dots = filled - column * 8,
            mask = dots >= 8   ? 0xFF
                   : dots <= 0 ? 0
                               : 0xFF00 >> dots,
            edge = y == 0 || y == 6;
        if (row && column == 5 && !edge) mask ^= 0x80;
        put_byte(16 + column, row * 8 + y, edge ? 0 : mask, row == panel_row ? 2 : 1, edge ? 0 : 4);
      }
    if (row)
      format(number, "%s%d", value > 5 ? "+" : value < 5 ? "-" : " ", (u32)(value < 5 ? 5 - value : value - 5));
    else
      format(number, value < 9 ? " %d" : "%d", (u32)value + 1);
    bar_text(30, row * 8, number, 2, colour, 0);
    drawn[row] = value;
  }
  drawn_row = panel_row;
  if (full) {
    panel_button(4, _(reset));
    panel_button(20, _(ok));
  }
}

/* Draws the bar: buttons and time, or one of the information pages, or the picture settings. */
static void paint_bar(int full)
{
  int i;
  char line[100];
  if (full) {
    u32 planes_01 = (ink[0] & 1 ? 0xFFFF0000UL : 0) | (ink[0] & 2 ? 0xFFFF : 0),
        planes_23 = (ink[0] & 4 ? 0xFFFF0000UL : 0) | (ink[0] & 8 ? 0xFFFF : 0);
    if (is_256)
      memset(bar_canvas, 0, 12800);
    else
      for (i = 0; i < 1600; i += 2) {
        ((u32 *)bar_canvas)[i] = planes_01;
        ((u32 *)bar_canvas)[i + 1] = planes_23;
      }
    if (bar_page == 1)
      for (i = 0; i < 4; i++) bar_text(0, i * 8, film_info[i], 40, i ? 1 : 3, 0);
    else if (bar_page == 2) {
      bar_text(0, 0, film_info[4], 40, 3, 0);
      bar_text(0, 8, film_info[5], 40, 1, 0);
      format(line, _(info_set), (u32)volume, (u32)LIGHT + 1, sound_delay < 0 ? "-" : "+",
             (u32)(sound_delay < 0 ? -sound_delay : sound_delay));
      bar_text(0, 16, line, 40, 1, 0);
      if (use_network)
        format(line, _(info_net), (u32)ready, replays, net_overflows);
      else
        format(line, _(info_ce), (u32)ready, replays);
      bar_text(0, 24, line, 40, 1, 0);
    } else if (bar_page == 3)
      draw_panel(1);
    else
      for (i = 0; i < BUTTONS; i++) draw_button(i);
  }
  if (!bar_page) draw_time_line(full);
}

/* Copies the bar to the buffer which is not on screen, adds the pointer, and hands it to the interrupt. */
static void show_bar(void)
{
  u8 *buffer = bar_ready == bar_buffer_a ? bar_buffer_b : bar_buffer_a, *work = is_256 ? bar_scratch : buffer;
  copy_fast(work, bar_canvas, is_256 ? 12800 : 6400);
  if (!bar_page || bar_page == 3) draw_pointer(work);
  if (is_256) {
    if (machine_id == TT)
      copy_doubled(buffer, work, 40);
    else
      copy_fast(buffer, work, 12800);
  }
  bar_ready = buffer;
  bar_on = 1;
  bar_update = 1;
}

/* Message in the bar, for 1.5 s. */
static void bar_say(const char *line)
{
  int i;
  for (i = 0; line[i] && i < 40; i++) bar_message[i] = line[i];
  bar_message[i] = 0;
  message_time = HZ_200;
  bar_page = 0;
}
