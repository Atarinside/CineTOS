/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Subtitles inside the film. Text: SRT sent by ffmpeg while it decodes the film, drawn with the font of font.h.
   Pictures (Blu-ray, DVD): ffmpeg puts them under the film, in a picture twice as high. */

#include "font.h"

/* ffmpeg adds one hour (-output_ts_offset): otherwise it shifts the texts which started before the first picture */
#define SRT_OFFSET 3600000L

static int subtitle_kind, white; /* 0 none, 1 text, 2 pictures; white: its colour number */
/* text_mask: 1 white, 2 black outline; text_shown: the one the Atari has on screen */
static uint8_t text_mask[W * H], text_shown[W * H], subtitle_rgb[W * H * 3];

static struct subtitle {
  long from, until;
  char text[400];
} queue[64];

static int queue_length;

/* Next character of a UTF-8 text, as a character of our font; 0 if it is invisible. */
static int next_letter(const uint8_t **cursor)
{
  const uint8_t *s = *cursor;
  int code = *s++;
  if (code >= 0xC0) {
    int more = code >= 0xF0 ? 3 : code >= 0xE0 ? 2 : 1;
    code &= 0x3F >> more;
    while (more-- && (*s & 0xC0) == 0x80) code = code << 6 | (*s++ & 63);
  }
  *cursor = s;
  switch (code) {
  case 0x20AC: return 0x80;
  case 0x153: return 0x81;
  case 0x152: return 0x82;
  case 0x2026: return 0x83;
  case 0x266A:
  case 0x266B: return 0x84;
  case 0x178: return 0x85;
  case 0x2018:
  case 0x2019: return 39;
  case 0x201C:
  case 0x201D: return '"';
  case 0x2013:
  case 0x2014:
  case 0x2010:
  case 0x2011: return '-';
  case 0xA0:
  case 0x202F:
  case 0x2009: return ' ';
  case 0x200B:
  case 0xFEFF:
  case 0xAD:
  case 0x200E:
  case 0x200F: return 0;
  }
  return code < 32 ? 0 : code < 256 && font_width[code - 32] ? code : code < 256 ? 0 : '?';
}

/* "hh:mm:ss,mmm" -> ms, -1 if it is something else. */
static long parse_time(const char *s)
{
  int h, m, seconds, ms;
  return sscanf(s, "%d:%d:%d,%d", &h, &m, &seconds, &ms) == 4 ? ((h * 60L + m) * 60 + seconds) * 1000 + ms : -1;
}

/* One SRT block: number, times, lines. <...> and {...} tags are removed. */
static void parse_srt_block(char *block)
{
  char *arrow = strstr(block, " --> ");
  long from, until;
  struct subtitle *entry;
  int length = 0, tag_end = 0;
  if (!arrow) return;
  {
    char *start = arrow;
    while (start > block && start[-1] != '\n') start--;
    from = parse_time(start);
  }
  until = parse_time(arrow + 5);
  if (from < 0 || until <= from) return;
  from -= SRT_OFFSET;
  until -= SRT_OFFSET;
  if (until <= 0) return;
  arrow = strchr(arrow, '\n');
  if (!arrow) return;
  if (queue_length == 64) {
    memmove(queue, queue + 1, 63 * sizeof *queue);
    queue_length--;
  }
  entry = queue + queue_length;
  entry->from = from;
  entry->until = until;
  const uint8_t *p = (uint8_t *)arrow + 1;
  while (*p && length < 398) {
    if (*p == '\n') {
      p++;
      entry->text[length++] = '\n';
      continue;
    }
    if (*p == '\\' && (p[1] == 'N' || p[1] == 'n' || p[1] == 'h')) {
      entry->text[length++] = p[1] == 'h' ? ' ' : '\n';
      p += 2;
      continue;
    }
    if (*p == '<' && (p[1] == '/' || (p[1] | 32) == 'i' || (p[1] | 32) == 'b' || (p[1] | 32) == 'u' ||
                      (p[1] | 32) == 'f' || (p[1] | 32) == 's')) {
      tag_end = '>';
    } else if (*p == '{' && (p[1] == '\\' || p[1] == '*'))
      tag_end = '}';
    if (tag_end) {
      while (*p && *p != tag_end) p++;
      if (*p) p++;
      tag_end = 0;
      continue;
    }
    {
      int letter = next_letter(&p);
      if (letter) entry->text[length++] = letter;
    }
  }
  while (length && (entry->text[length - 1] == '\n' || entry->text[length - 1] == ' ')) length--;
  entry->text[length] = 0;
  if (length) queue_length++;
}

/* Reads what ffmpeg has written so far on descriptor 4 (non-blocking), and keeps complete blocks. */
static void read_srt(void)
{
  static char buffer[16384];
  static int length;
  int got;
  char *end;
  while ((got = read(4, buffer + length, sizeof buffer - 1 - length)) > 0) {
    int i, j;
    for (i = j = length; i < length + got; i++)
      if (buffer[i] != '\r') buffer[j++] = buffer[i];
    length = j;
    buffer[length] = 0;
    while ((end = strstr(buffer, "\n\n"))) {
      *end = 0;
      parse_srt_block(buffer);
      got = end + 2 - buffer;
      memmove(buffer, end + 2, length - got + 1);
      length -= got;
    }
    if (length > (int)sizeof buffer - 2) length = 0;
  }
}

static int text_width(const uint8_t *s, int n)
{
  int width = 0;
  while (n--) width += font_width[*s++ - 32];
  return width;
}

/* Black outline (2) around the white points (1). */
static void outline(void)
{
  int x, y, i, j;
  for (y = 1; y < H - 1; y++)
    for (x = 1; x < W - 1; x++)
      if (text_mask[y * W + x] == 1)
        for (j = -1; j < 2; j++)
          for (i = -1; i < 2; i++)
            if (!text_mask[(y + j) * W + x + i]) text_mask[(y + j) * W + x + i] = 2;
}

/* Draws the text at the bottom: 4 lines at most. Short lines stay as they are, a long one is cut in two halves of
   similar length. */
static void write_text(const char *text)
{
  static uint8_t lines[8][200];
  int line_count = 0, i, x, y, k, top;
  const uint8_t *s = (const uint8_t *)text;

  while (*s && line_count < 4) {
    int length = 0, width;
    while (s[length] && s[length] != '\n' && length < 199) length++;
    width = text_width(s, length);
    if (width > W - 12) {
      int target = width > 2 * (W - 12) ? W - 12 : width / 2 + 20, space = 0, cut = 0;
      if (target > W - 12) target = W - 12;
      for (space = 0; space < length; space++)
        if (s[space] == ' ') {
          if (text_width(s, space) <= target)
            cut = space;
          else
            break;
        }
      if (!cut)
        for (cut = length; text_width(s, cut) > W - 12; cut--);
      memcpy(lines[line_count], s, cut);
      lines[line_count++][cut] = 0;
      s += cut;
      while (*s == ' ') s++;
      continue;
    }
    if (length) {
      memcpy(lines[line_count], s, length);
      lines[line_count++][length] = 0;
    }
    s += length;
    if (*s == '\n') s++;
  }
  top = H - 3 - line_count * 14;
  for (k = 0; k < line_count; k++) {
    int length = strlen((char *)lines[k]);
    x = (W - text_width(lines[k], length)) / 2;
    if (x < 2) x = 2;
    for (i = 0; i < length; i++) {
      int letter = lines[k][i] - 32;
      for (y = 0; y < 16; y++) {
        int bit, line = top + k * 14 + y - 1;
        if (line < 0 || line >= H - 1) continue;
        for (bit = 0; bit < 16; bit++)
          if (font[letter][y] >> (15 - bit) & 1 && x + bit - 1 > 0 && x + bit - 1 < W - 1)
            text_mask[line * W + x + bit - 1] = 1;
      }
      x += font_width[letter];
    }
  }
  outline();
}

/* Subtitles of the picture shown at "ms": text, or picture subtitles (the bright points of the lower half sent by
   ffmpeg). They are drawn after the colour reduction, in pure white and black. */
static void draw_subtitles(long ms)
{
  int i, j;
  static long last_key = -1;
  if (subtitle_kind == 2) {
    memset(text_mask, 0, sizeof text_mask);
    for (i = 0; i < W * H; i++)
      if (subtitle_rgb[i * 3] + subtitle_rgb[i * 3 + 1] * 2 + subtitle_rgb[i * 3 + 2] > 4 * 105) text_mask[i] = 1;
    outline();
  } else {
    long key = -1;
    static char all[900];
    read_srt();
    for (i = j = 0; i < queue_length; i++)
      if (queue[i].until > ms) queue[j++] = queue[i];
    queue_length = j;
    all[0] = 0;
    for (i = 0; i < queue_length; i++)
      if (queue[i].from <= ms && strlen(all) < 450) {
        if (all[0]) strcat(all, "\n");
        strcat(all, queue[i].text);
        key = key * 31 + queue[i].from + i + 1;
      }
    if (key != last_key) {
      last_key = key;
      memset(text_mask, 0, sizeof text_mask);
      if (all[0]) write_text(all);
    }
  }
  for (i = 0; i < W * H; i++)
    if (text_mask[i]) pixels[i] = text_mask[i] == 1 ? white : 0;
}
