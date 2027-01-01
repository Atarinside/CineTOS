/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Languages. The texts are in LANG\*.LNG files ("key = text" lines). English is built in (texts.h, made from
   LANG/ENGLISH.LNG), so the program works without any file. _(key) gives the text in the current language. */

#include "texts.h"
#define _(k) text[T_##k]
/* texts of the current language; they point into the file kept in memory */
static const char *text[NT], *translator, *language_name = "English";
static char *language_file;
static char language_list[24][10], language_now[10], language_saved[10];
static int language_count;
/* Unicode U+00C0 to U+00FF -> Atari character set. Letters which the Atari does not have lose their accent */
static const u8 latin1_to_atari[64] = {'A',  'A',  'A',  0xB7, 0x8E, 0x8F, 0x92, 0x80, 'E',  0x90, 'E',  'E',  'I',
                                       'I',  'I',  'I',  'D',  0xA5, 'O',  'O',  'O',  0xB8, 0x99, 'x',  0xB2, 'U',
                                       'U',  'U',  0x9A, 'Y',  'P',  0x9E, 0x85, 0xA0, 0x83, 0xB0, 0x84, 0x86, 0x91,
                                       0x87, 0x8A, 0x82, 0x88, 0x89, 0x8D, 0xA1, 0x8C, 0x8B, 'd',  0xA4, 0x95, 0xA2,
                                       0x93, 0xB1, 0x94, 0xF6, 0xB3, 0x97, 0xA3, 0x96, 0x81, 'y',  'p',  0x98};

static int same_text(const char *a, const char *b)
{
  while (*a && *a == *b) a++, b++;
  return *a == *b;
}

/* UTF-8 -> Atari characters, in place. Text already in Atari characters is left as it is. */
static void decode_utf8(char *s)
{
  u8 *dst = (u8 *)s, *src = (u8 *)s;
  while (*src) {
    if ((*src == 0xC2 || *src == 0xC3) && (src[1] & 0xC0) == 0x80) {
      u8 c = src[1];
      *dst++ = *src == 0xC3 ? c == 0x80 ? 0xB6 : latin1_to_atari[c & 63]
               : c == 0xA9 ? 0xBD
               : c == 0xBF  ? 0xA8
               : c == 0xA1  ? 0xAD
               : c == 0xB0  ? 0xF8
                            : ' ';
      src += 2;
    } else if (*src >= 0xC4 && *src < 0xE0 && (src[1] & 0xC0) == 0x80) {
      *dst++ = '?';
      src += 2;
    } else if (*src >= 0xE0 && *src < 0xF0 && (src[1] & 0xC0) == 0x80 && (src[2] & 0xC0) == 0x80) {
      *dst++ = src[1] == 0x80 && src[2] == 0x99 ? '\'' : '?';
      src += 3;
    } else
      *dst++ = *src++;
  }
  *dst = 0;
}

/* Same %d, %s, %x in the same order? If not, the translated line would crash the formatting: the English one is kept.
 */
static int same_arguments(const char *a, const char *b)
{
  for (;;) {
    while (*a && *a != '%') a++;
    while (*b && *b != '%') b++;
    if (!*a || !*b) return *a == *b;
    if (*++a != *++b) return 0;
    a++;
    b++;
  }
}

/* FRANCAIS -> LANG\FRANCAIS.LNG */
static void language_path(char *out, const char *language) { format(out, "LANG\\%s.LNG", language); }

/* Loads LANG\<language>.LNG. Every text starts as the built-in English one, so a missing file, line or argument is
   never a problem. */
static void load_language(const char *language)
{
  char path[24], *p, *key, *value, *end;
  s16 handle;
  s32 size;
  int i;
  for (i = 0; i < NT; i++) text[i] = english_text[i];
  translator = "";
  language_name = "English";
  language_now[0] = 0;
  if (language_file) {
    Mfree(language_file);
    language_file = 0;
  }
  if (!language[0]) return;
  language_path(path, language);
  handle = Fopen(path, 0);
  if (handle < 0) return;
  size = Fseek(0L, handle, 2);
  Fseek(0L, handle, 0);
  if (size > 0 && size < 30000) language_file = (char *)Malloc(size + 2);
  if ((s32)language_file <= 0) language_file = 0;
  size = language_file ? Fread(handle, size, language_file) : 0;
  Fclose(handle);
  if (size <= 0) return;
  language_file[size] = 0;
  memcpy(language_now, language, 10);
  p = language_file;
  if ((u8)p[0] == 0xEF && (u8)p[1] == 0xBB) p += 3;
  while (*p) {
    key = p;
    while (*p && *p != '\n' && *p != '\r') p++;
    if (*p) *p++ = 0;
    while (*key == ' ' || *key == 9) key++;
    if (!*key || *key == '#') continue;
    for (value = key; *value && *value != '='; value++);
    if (!*value) continue;
    end = value++;
    while (end > key && (end[-1] == ' ' || end[-1] == 9)) end--;
    *end = 0;
    while (*value == ' ' || *value == 9) value++;
    for (end = value; *end; end++);
    while (end > value && (end[-1] == ' ' || end[-1] == 9)) end--;
    *end = 0;
    if (!*value) continue;
    decode_utf8(value);
    for (i = 0; value[i]; i++) /* a line too long would overflow the screen and our buffers */
      if (i == 44) {
        value[i] = 0;
        break;
      }
    if (same_text(key, "name"))
      language_name = value;
    else if (same_text(key, "translator"))
      translator = value;
    else
      for (i = 0; i < NT; i++)
        if (same_text(key, text_keys[i])) {
          if (same_arguments(value, english_text[i])) text[i] = value;
          break;
        }
  }
}

/* Does the "tos =" line of this file contain the country of the TOS? */
static int language_suits_country(const char *language)
{
  char path[24];
  u8 *p = sector;
  s16 handle;
  s32 size;
  int country;
  language_path(path, language);
  handle = Fopen(path, 0);
  if (handle < 0) return 0;
  size = Fread(handle, 2048L, p);
  Fclose(handle);
  if (size <= 0) return 0;
  p[size] = 0;
  for (; *p; p++)
    if ((p[0] == '\n' || p[0] == '\r') && p[1] == 't' && p[2] == 'o' && p[3] == 's' && (p[4] == ' ' || p[4] == '=')) {
      for (p += 4; *p && *p != '\r' && *p != '\n';)
        if (*p >= '0' && *p <= '9') {
          country = 0;
          while (*p >= '0' && *p <= '9') country = country * 10 + *p++ - '0';
          if (country == tos_country) return 1;
        } else
          p++;
      return 0;
    }
  return 0;
}

/* Lists the language files, in alphabetical order, then picks the saved one (G= in CINETOS.INF), or the one of the
   TOS, or English. */
static void start_language(void)
{
  static u8 dta[44];
  s16 handle;
  s32 result;
  int i, j;
  char found[10];
  u8 *p = sector;
  Fsetdta(dta);
  /* names of the files, sorted as they come */
  for (result = Fsfirst("LANG\\*.LNG", 0); !(s16)result && language_count < 24; result = Fsnext()) {
    memset(found, 0, 10);
    for (i = 0; i < 8 && dta[30 + i] && dta[30 + i] != '.'; i++) found[i] = dta[30 + i];
    for (j = language_count++; j; j--) {
      for (i = 0; found[i] && found[i] == language_list[j - 1][i]; i++);
      if ((u8)found[i] >= (u8)language_list[j - 1][i]) break;
      memcpy(language_list[j], language_list[j - 1], 10);
    }
    memcpy(language_list[j], found, 10);
  }
  handle = Fopen("CINETOS.INF", 0);
  if (handle >= 0) {
    result = Fread(handle, 199L, p);
    Fclose(handle);
    if (result > 0) {
      p[result] = 0;
      for (; *p; p++)
        if (p[0] == '\n' && p[1] == 'G' && p[2] == '=')
          for (i = 0, p += 3; i < 8 && *p > ' ';) language_saved[i++] = *p++;
    }
  }
  for (i = 0; i < language_count; i++)
    if (same_text(language_list[i], language_saved)) break;
  if (i == language_count)
    for (i = 0; i < language_count; i++)
      if (language_suits_country(language_list[i])) break;
  load_language(i < language_count ? language_list[i] : "");
}

/* F10 key. After the last file comes the built-in English, if it has no file of its own. */
static void next_language(void)
{
  int i, has_english = 0;
  for (i = 0; i < language_count; i++)
    if (same_text(language_list[i], "ENGLISH")) has_english = 1;
  for (i = 0; i < language_count && !same_text(language_list[i], language_now); i++);
  i = i < language_count ? i + 1 : 0;
  if (i == language_count && has_english) i = 0;
  load_language(i < language_count ? language_list[i] : "");
  memset(language_saved, 0, 10);
  memcpy(language_saved, language_now[0] ? language_now : "ENGLISH", 8);
}

/* Text from the server: byte 1 followed by a character stands for a word, taken from the current language. Also uses
   its decimal sign. */
static void expand_words(char *out, const char *s, int room)
{
  int word;
  const char *w, *start = s;
  for (; *s && room > 1; s++) {
    if (*s == 1) {
      if (!*++s) break;
      word = (u8)*s - 0x21;
      if (word < 0 || word >= NT) continue;
      for (w = text[word]; *w && room > 1; room--) *out++ = *w++;
    } else {
      *out++ =
          *s == ',' && s > start && s[-1] >= '0' && s[-1] <= '9' && s[1] >= '0' && s[1] <= '9' ? _(decimal)[0] : *s;
      room--;
    }
  }
  *out = 0;
}

/* One line of the screen, from the language file. */
static void draw_text_id(int row, int colour, int text_id)
{
  char line[80];
  format(line, " %s", text[text_id]);
  draw_line(row, colour, 0, line);
}
