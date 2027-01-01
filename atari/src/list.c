/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   The list of films, the card of the selected film (picture and information), the help pages, the messages. */

/* One page of the list. Type: 0 folder, 1 film, 2 parent folder */
static struct {
  char id[12], name[118];
  int type;
} entries[14];

static char folder_title[50], folder[12] = "0", last_film[12];
static u32 last_film_time;
static int entry_count, page_no, page_count, entry_total, jump_letter, jump_line;
#define LIST_WIDTH 25

/* Asks the server for one page of the film list. */
static int load_page(void)
{
  int i, tries;
  const u8 *line;
  char query[20];
  memcpy(query, "?t=1&x=1", 9);
  if (jump_letter) {
    memcpy(query + 8, "&q=x", 5);
    query[11] = jump_letter;
  }
  format(url, "http://%s/l/%s/%d%s", server, folder, (u32)page_no, query);
  {
    char text_line[60];
    format(text_line, " %s", _(loading));
    draw_cells(0, LIST_WIDTH, 23, 3, 0, text_line);
  }
  for (tries = 0;; tries++) {
    if (!fetch(url, 2048) || be32(sector) != 0x46494C4DUL) return 0;
    /* no page count yet: the server is still reading its disks */
    if (be16(sector + 12)) break;
    if (tries > 60) return 0;
    if (Cconis() && wait_key() == 27) return 0;
  }
  jump_line = jump_letter ? be16(sector + 62) : 0;
  jump_letter = 0;
  entry_count = be16(sector + 8);
  if (entry_count > 14) entry_count = 14;
  page_no = be16(sector + 10);
  page_count = be16(sector + 12);
  entry_total = be16(sector + 14);
  memcpy(folder_title, sector + 16, 46);
  for (i = 0, line = sector + 64; i < entry_count; i++, line += 128) {
    entries[i].type = line[0];
    memcpy(entries[i].id, line + 2, 10);
    memcpy(entries[i].name, line + 12, 116);
    entries[i].name[116] = 0;
  }
  return 1;
}

/* first visible character of the selected title; is the card of the film on screen? */
static int title_scroll, card_shown;

static const char *entry_name(int index) { return entries[index].type == 2 ? _(parent) : entries[index].name; }

/* One line of the list. A title too long for its column is shown from title_scroll on. */
static void draw_entry(int index, int selected)
{
  char text_line[130];
  if (index >= entry_count) {
    draw_cells(0, LIST_WIDTH, 3 + index, 1, 0, "");
    return;
  }
  format(text_line, " %s%s",
         entries[index].type == 1   ? ""
         : entries[index].type == 2 ? "< "
                                    : "> ",
         entry_name(index) + (selected ? title_scroll : 0));
  text_line[LIST_WIDTH - 1] = 0;
  if (selected)
    draw_cells(0, LIST_WIDTH, 3 + index, 1, 2, text_line);
  else
    draw_cells(0, LIST_WIDTH, 3 + index, entries[index].type == 1 ? 1 : 3, 0, text_line);
}

/* Under the list: page, picture mode, resume point, keys. */
static void draw_list_footer(int selected)
{
  char text_line[80];
  int i;
  text_line[0] = ' ';
  format(text_line + 1, _(page), (u32)page_no + 1, (u32)page_count);
  draw_cells(0, LIST_WIDTH, 17, 3, 0, text_line);
  format(text_line, " F1:%s", modes[mode].colours == 13 ? _(col16b) : modes[mode].colours == 16 ? _(col16) : _(col256));
  draw_cells(0, LIST_WIDTH, 18, 3, 0, text_line);
  {
    static const char half[2] = {'5', 0};
    char point[2];
    point[0] = _(decimal)[0];
    point[1] = 0;
    format(text_line, "   %s%s%s %s", modes[mode].fps == 2500 ? "25" : "12", modes[mode].fps == 2500 ? "" : point,
           modes[mode].fps == 2500 ? "" : half, _(fps));
    draw_cells(0, LIST_WIDTH, 19, 3, 0, text_line);
  }
  text_line[0] = 0;
  if (selected < entry_count && entries[selected].type == 1 && last_film[0]) {
    for (i = 0; last_film[i] && last_film[i] == entries[selected].id[i]; i++);
    if (!last_film[i] && !entries[selected].id[i]) {
      text_line[0] = ' ';
      format(text_line + 1, _(resume), last_film_time / 3600, last_film_time / 60 % 60, last_film_time % 60);
    }
  }
  draw_cells(0, LIST_WIDTH, 20, 1, 0, text_line);
  format(text_line, " %s", _(keys_list));
  draw_cells(0, LIST_WIDTH, 21, 1, 0, text_line);
  format(text_line, " %s", _(keys_letter));
  draw_cells(0, LIST_WIDTH, 22, 1, 0, text_line);
  format(text_line, " %s", _(keys_help));
  draw_cells(0, LIST_WIDTH, 23, 1, 0, text_line);
}

/* Address of the screen of the list. */
static u8 *list_screen(void) { return falcon_screen ? falcon_screen : (u8 *)Logbase(); }

/* Wipes the picture and the information at the right of the list. */
static void clear_card(void)
{
  int x, y;
  u32 *p;
  if (!card_shown) return;
  card_shown = 0;
  p = (u32 *)(list_screen() + 24 * 160 + 104);
  for (y = 0; y < 176; y++, p += 26)
    for (x = 0; x < 14; x++) *p++ = 0;
}

/* Small picture and short information about the film. Returns 0 while the server is still preparing them. */
static int show_card(int selected)
{
  static u16 palette[16];
  char lines[6][16];
  int i, x, height, first_line;
  s32 left, part;
  u16 *dst;
  const u16 *src;
  format(url, "http://%s/p/%s?c=%d&v=%d&t=1", server, entries[selected].id, (u32)(machine_id ? 16 : 8),
         (u32)(machine_id == TT || (machine_id == FALCON && is_vga)));
  if (!stream_open(url)) return 1;
  if (stream_read(sector, 512) != 512 || be32(sector + 4) != 0x46494348UL) {
    stream_close();
    return 1;
  }
  if (!be16(sector + 8)) {
    stream_close();
    return 0;
  }
  height = be16(sector + 10);
  if (height > 128) height = 128;
  memcpy(palette, menu_palette, 32);
  /* colours 5 to 14 belong to the picture */
  if (height) memcpy(palette + 5, sector + 12, 20);
  memcpy(lines, sector + 64, 96);
  card_shown = 1;
  Setpalette(palette);
  first_line = 3 + (height + 7) / 8;
  dst = (u16 *)(list_screen() + 24 * 160 + 104);
  x = 0;
  for (left = height * 56L; left > 0; left -= part) {
    part = left > 2048 ? 2048 : left;
    if (stream_read(sector, (part + 511) & ~511L) <= 0) break;
    for (src = (const u16 *)sector, i = (int)(part >> 1); i--;) {
      *dst++ = *src++;
      if (++x == 28) {
        x = 0;
        dst += 52;
      }
    }
  }
  stream_close();
  for (i = 0; i < 6; i++) {
    char text_line[16];
    lines[i][15] = 0;
    expand_words(text_line, lines[i], 15);
    draw_cells(26, 14, first_line + i + (height < 112), i ? 1 : 3, 0, text_line);
  }
  return 1;
}

/* Waits for a key. Meanwhile a long title scrolls and the card of the film appears. */
static int wait_in_list(int selected)
{
  u32 start, scroll_time;
  int finished = selected >= entry_count || entries[selected].type != 1 || card_shown, length = 0,
      visible = LIST_WIDTH - 2, delay = 100;
  if (selected < entry_count) {
    while (entry_name(selected)[length]) length++;
    if (entries[selected].type != 1) visible -= 2;
  } else
    length = 0;
  supexec(read_clock_200);
  start = scroll_time = clock_200;
  while (!Cconis()) {
    supexec(read_clock_200);
    if (length > visible &&
        clock_200 - scroll_time > (title_scroll == 0 || title_scroll >= length - visible ? 300 : 36)) {
      scroll_time = clock_200;
      if (title_scroll >= length - visible)
        title_scroll = 0;
      else
        title_scroll++;
      draw_entry(selected, 1);
    }
    if (!finished && clock_200 - start > delay) {
      finished = show_card(selected);
      supexec(read_clock_200);
      start = clock_200;
      delay = 160;
    }
  }
  return wait_key();
}

/* Draws the whole list page again. */
static void draw_list(int selected)
{
  int i;
  char text_line[60];
  title_scroll = 0;
  Setpalette(menu_palette);
  {
    char expanded[50];
    expand_words(expanded, folder_title, 39);
    format(text_line, " %s", expanded);
  }
  draw_line(0, 3, 4, " CIN\220TOS " VERSION);
  draw_line(1, 1, 4, text_line);
  draw_line(2, 1, 0, "");
  card_shown = 1;
  clear_card();
  draw_line(23, 3, 0, "");
  for (i = 3; i < 23; i++) draw_cells(LIST_WIDTH, 1, i, 1, 0, "");
  for (i = 0; i < 14; i++) draw_entry(i, i == selected);
  draw_line(24, 3, 0, "");
  draw_list_footer(selected);
}

static void message(const char *);

/* Same, from the language file. */
static void message_id(int text_id)
{
  char line[80];
  format(line, " %s", text[text_id]);
  message(line);
}

/* Help, in two pages: the one about the film comes first when called from a film. Any key: next page, Esc: done. */
static void show_help(int from_film)
{
  static const u8 list_keys[8] = {T_h_choose, T_h_page, T_h_letter, T_h_return, T_h_f1, T_h_f2, T_h_f10, T_h_quit},
                  film_keys[13] = {T_h_mouse, T_h_space, T_h_step,      T_h_jump, T_h_add,  T_h_go,  T_h_volume,
                                   T_h_sound, T_h_light, T_h_subtitles, T_h_info, T_h_help, T_h_back};
  int sheet, i;
  char line[80];
  Setpalette(menu_palette);
  for (sheet = 0; sheet < 2; sheet++) {
    draw_line(0, 3, 4, " CIN\220TOS " VERSION);
    for (i = 1; i < 25; i++) draw_line(i, 1, 0, "");
    draw_cells(36, 4, 0, 1, 4, sheet ? "2/2" : "1/2");
    if (sheet == from_film) {
      draw_text_id(2, 3, T_h_list);
      for (i = 0; i < 8; i++) draw_text_id(3 + i, 1, list_keys[i]);
      draw_line(12, 3, 0, " Cin\202TOS " VERSION ", " DATE);
      draw_line(13, 1, 0, " Copyright \275 2026-2027 atarinside.com");
      draw_text_id(14, 1, T_h_free);
      draw_text_id(16, 1, T_h_from);
      draw_line(17, 1, 0, " ST Vid\202o, David Ascenso");
      draw_line(18, 1, 0, " XNETFTP, Haltero / Abstract");
      draw_line(19, 1, 0, " Hatari, Paulo Simoes (YM2149)");
      format(line, " %s", language_name);
      draw_line(21, 3, 0, line);
      if (translator[0]) {
        line[0] = ' ';
        format(line + 1, _(h_translator), translator);
        draw_line(22, 1, 0, line);
      }
    } else {
      draw_text_id(2, 3, T_h_film);
      for (i = 0; i < 13; i++) draw_text_id(3 + i, 1, film_keys[i]);
      draw_text_id(17, 3, T_h_picture);
      draw_text_id(18, 1, T_h_set);
      draw_text_id(19, 1, T_h_reset);
      draw_line(22, 1, 0, " Copyright \275 2026-2027 atarinside.com");
    }
    draw_text_id(24, 3, T_key);
    if (wait_key() == 27) return;
  }
}

/* Message at the bottom of the screen, then waits for a key. */
static void message(const char *line)
{
  draw_line(23, 3, 0, line);
  draw_text_id(24, 1, T_key);
  wait_key();
  draw_line(23, 3, 0, "");
  draw_line(24, 1, 0, "");
}
