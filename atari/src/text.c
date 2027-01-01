/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Text on the screen: a small printf, and drawing of character cells. On ST to TT the text goes through the VT52
   console of the TOS; on the Falcon we draw it ourselves, because the console does not follow our video mode. */

/* gcc may call these two on its own, so they must exist even without a C library. */
void *memcpy(void *d, const void *s, unsigned long n)
{
  u8 *a = d;
  const u8 *b = s;
  while (n--) *a++ = *b++;
  return d;
}

void *memset(void *d, int c, unsigned long n)
{
  u8 *a = d;
  while (n--) *a++ = c;
  return d;
}

/* scan codes; KEY(): keys without an ASCII code, as returned by wait_key() */
enum {
  SCAN_ESC = 0x01,
  SCAN_BACKSPACE = 0x0E,
  SCAN_F1 = 0x3B,
  SCAN_F2 = 0x3C,
  SCAN_F3 = 0x3D,
  SCAN_F4 = 0x3E,
  SCAN_F5 = 0x3F,
  SCAN_F6 = 0x40,
  SCAN_F10 = 0x44,
  SCAN_UP = 0x48,
  SCAN_LEFT = 0x4B,
  SCAN_RIGHT = 0x4D,
  SCAN_DOWN = 0x50,
  SCAN_DELETE = 0x53,
  SCAN_HELP = 0x62
};

#define KEY(scan) (0x100 + (scan))

/* machine_id: same numbers as the _MCH cookie. The Mega STE is an STE */
enum { ST, STE, TT, FALCON };

int cpu_type;
static int machine_id, ce_acsi_id = -1, stream_id;
/* 2 KB for the answers of the server, used everywhere; aligned on 256 bytes */
static u8 sector_storage[2560] __attribute__((aligned(4)));
static u8 *sector;
static char server[64], url[220];

/* Small printf: %d unsigned decimal, %2 two digits at least, %x hexadecimal, %s string. Everything else is copied. */
static char *format_list(char *out, const char *form, va_list args)
{
  for (; *form; form++) {
    if (*form != '%') {
      *out++ = *form;
      continue;
    }
    form++;
    if (*form == 's') {
      const char *text_arg = va_arg(args, const char *);
      while (*text_arg) *out++ = *text_arg++;
    } else {
      char digits[12];
      int count = 0;
      u32 value = va_arg(args, u32), base = *form == 'x' ? 16 : 10;
      do {
        digits[count++] = "0123456789ABCDEF"[value % base];
        value /= base;
      } while (value);
      if (*form == '2' && count < 2) digits[count++] = '0';
      while (count) *out++ = digits[--count];
    }
  }
  *out = 0;
  return out;
}

/* format(out, "...", ...): see format_list. */
static void format(char *out, const char *form, ...)
{
  va_list args;
  va_start(args, form);
  format_list(out, form, args);
  va_end(args);
}

/* Falcon only: screen where the text is drawn, and 8x8 system font */
static u8 *falcon_screen;
static const u8 *font;
static int font_stride;

/* Supervisor. Finds the 8x8 system font, to draw text ourselves where the TOS console cannot be used. */
static s32 find_font(void)
{
  const u8 *header = system_fonts();
  font = *(const u8 **)(header + 76);
  font_stride = *(const u16 *)(header + 80);
  return 0;
}

/* Text through the TOS console. On the Falcon the console does not follow our video mode: only "clear screen" is
   honoured there. */
static void console_print(const char *s)
{
  if (falcon_screen) {
    u32 *p = (u32 *)falcon_screen;
    int i;
    /* 'E' after an escape: clear the screen */
    while (*s && *s != 'E') s++;
    if (*s)
      for (i = 0; i < 8000; i++) p[i] = 0;
    return;
  }
  Cconws(s);
}

/* Writes s over "columns" character cells, padded with spaces. VT52 codes on ST to TT, our own drawing on the Falcon.
 */
static void draw_cells(int first, int columns, int row, int colour, int back, const char *s)
{
  char vt52[64];
  int n = 0, i;
  if (falcon_screen) {
    int column, plane;
    if (!font) find_font();
    for (column = first; column < first + columns; column++) {
      u8 letter = *s ? *s++ : ' ', *dst = falcon_screen + (s32)row * 1280 + (column >> 1) * 8 + (column & 1);
      for (i = 0; i < 8; i++, dst += 160) {
        u8 glyph = font[letter + i * font_stride];
        for (plane = 0; plane < 4; plane++)
          dst[plane * 2] = (colour >> plane & 1 ? glyph : 0) | (back >> plane & 1 ? (u8)~glyph : 0);
      }
    }
    return;
  }
  vt52[n++] = 27;
  vt52[n++] = 'Y';
  vt52[n++] = 32 + row;
  vt52[n++] = 32 + first;
  vt52[n++] = 27;
  vt52[n++] = 'b';
  vt52[n++] = 48 + colour;
  vt52[n++] = 27;
  vt52[n++] = 'c';
  vt52[n++] = 48 + back;
  for (i = 0; i < columns; i++) vt52[n++] = *s ? *s++ : ' ';
  vt52[n] = 0;
  console_print(vt52);
}

/* A whole line of the screen. */
static void draw_line(int row, int colour, int back, const char *s) { draw_cells(0, 40, row, colour, back, s); }
