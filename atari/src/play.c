/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   One film, from the request sent to the server to the return to the list. Protocol: docs/PROTOCOL.md. */

/* Plays one film from "seconds". Each turn of the big loop is one stream: a jump, another subtitle track or the help
   page end the stream, then a new one starts at the right place. */
static void play_film(const char *film_id, const char *name, u32 seconds)
{
  char query[140];
  s32 result;
  int state, i, attempts, info_shown;
  char line[400];
  const u8 *field;
  u32 ms = seconds * 1000;
  int rate = 0, slow = modes[mode].fps == 1250, want_256 = modes[mode].colours == 256;
  static const u8 inks_16[5] = {0, 1, 2, 3, 4}, inks_256[5] = {0, 255, 254, 253, 252};
  supexec(find_font);
  no_raster = machine_id == FALCON || want_256;
  memcpy(ink, want_256 ? inks_256 : inks_16, 5);
  bar_ready = 0;
  memset(seen_palette, 255, sizeof seen_palette);
  for (i = 0; i < 16; i++) bar_palette[i] = bar_colours[i];
  /* new film: back to the default subtitles (forced ones in the language of the TOS, or else in English) */
  for (i = 0; last_film[i] && last_film[i] == film_id[i]; i++);
  if (last_film[i] || film_id[i] || !i) subtitle_wanted = 99;
  subtitle_count = 0;
  start_paused = 0;
  frames_to_skip = 0;
  seek_mode = 0;
  bar_time = 0;
  bar_page = 0;
  bar_message[0] = 0;
  bar_painted = 0;
  /* one turn = one stream */
  for (;;) {
    draw_line(0, 3, 4, " CIN\220TOS " VERSION);
    for (state = 1; state < 25; state++) draw_line(state, 1, 0, "");
    for (i = 0; name[i]; i++);
    if (i > 38)
      for (i = 38; i > 20 && name[i] != ' '; i--);
    if (name[i] && name[i] != ' ') i = 38;
    line[0] = ' ';
    memcpy(line + 1, name, i);
    line[i + 1] = 0;
    draw_line(3, 1, 0, line);
    if (name[i]) {
      format(line, " %s", name + i + (name[i] == ' '));
      line[39] = 0;
      draw_line(4, 1, 0, line);
    }
    seconds = ms / 1000;
    line[0] = ' ';
    format(line + 1, _(prepare), seconds / 3600, seconds / 60 % 60, seconds % 60);
    draw_line(5, 3, 0, line);
    {
      static const u8 keys[8] = {T_h_mouse, T_h_space, T_h_jump, T_h_add, T_h_volume, T_h_picture, T_h_help, T_h_back};
      draw_text_id(15, 3, T_h_film);
      for (i = 0; i < 8; i++) draw_text_id(16 + i, 1, keys[i]);
    }
    /* --- the request --- */
    memcpy(stream_setting, setting, sizeof setting);
    if (use_network || want_256) {
      rate = choose_rate();
      if (!rate) {
        message_id(T_no_server);
        return;
      }
    }
    packed_rate = rate;
    format(query, "%s?c=%d&v=%d&f=%d&m=%d&l=%d&d=%s%d", film_id, (u32)(machine_id ? 16 : 8),
           (u32)(machine_id == TT || (machine_id == FALCON && is_vga) ? want_256 ? 2 : 1 : 0),
           (u32)(slow ? 1250 : 2500), ms, (u32)LIGHT, sound_delay < 0 ? "-" : "",
           (u32)(sound_delay < 0 ? -sound_delay : sound_delay));
    for (i = 0; query[i]; i++);
    if (modes[mode].colours != 16) {
      format(query + i, "&p=%d%s", (u32)modes[mode].colours, want_256 && machine_id == FALCON ? "&g=64" : "");
      while (query[i]) i++;
    }
    if (rate) {
      format(query + i, want_256 ? "&k=%d&z=3&w=%d" : "&k=%d", (u32)rate, (u32)(card_speed ? card_speed : 800));
      while (query[i]) i++;
    }
    format(query + i, "&s=%d&h=%d&u=%s&t=1", (u32)subtitle_wanted, (u32)tos_country, setting_letters());
    info_shown = 0;
    supexec(read_clock);
    prepare_start = clock_now;
    /* --- wait until the server has converted the beginning --- */
    for (attempts = 0;; attempts++) {
      format(url, "http://%s/i/%s", server, query);
      if (!fetch(url, 1024) || be32(sector + 4) != 0x45544154UL) {
        message_id(T_no_server);
        return;
      }
      state = (int)be32(sector + 8);
      film_seconds = be32(sector + 12);
      for (i = 0, field = sector + 128; i < 6; i++, field += 40) {
        expand_words(film_info[i], (const char *)field, 40);
        if (field[0] && (!info_shown || i == 5)) {
          line[0] = ' ';
          memcpy(line + 1, film_info[i], 40);
          draw_line(7 + i, i > 3 ? 3 : 1, 0, line);
        }
      }
      if (film_info[4][0]) info_shown = 1;
      if (state == 1) {
        subtitle_count = be16(sector + 512);
        if (subtitle_count > 15) subtitle_count = 15;
        subtitle_on = subtitle_choice = be16(sector + 514);
        subtitle_time = 0;
        for (i = 0; i < 15; i++) expand_words(subtitle_names[i], (const char *)sector + 516 + i * 30, 30);
        if (subtitle_on && subtitle_on <= subtitle_count) {
          line[0] = ' ';
          format(line + 1, _(subtitles), subtitle_names[subtitle_on - 1]);
          draw_line(13, 1, 0, line);
        }
        break;
      }
      /* the server refuses, with a message */
      if (state == 2) {
        line[0] = ' ';
        expand_words(line + 1, (char *)sector + 72, 60);
        message(line);
        return;
      }
      if (Cconis())
        if (wait_key() == 27) return;
      Vsync();
      Vsync();
      Vsync();
      supexec(read_clock);
      /* 45 seconds */
      if (clock_now - prepare_start > 9000UL) {
        message_id(T_too_long);
        return;
      }
    }
    format(url, "http://%s/f/%s", server, query);
    if (!stream_open(url)) {
      message_id(T_no_open);
      return;
    }
    /* --- play --- */
    start_ms = ms;
    frame_ms = slow ? 80 : 40;
    bar_on = 0;
    bar_painted = 0;
    was_paused = start_paused;
    button_over = -1;
    shown_second = ~0UL;
    if (start_paused || bar_message[0]) supexec(show_bar_at_start);
    apply_picture_settings();
    falcon_sound(1);
    supexec(mouse_on);
    result = play_url();
    supexec(mouse_off);
    falcon_sound(0);
    supexec(restore_lmc_volume);
    stream_close();
    Setpalette(menu_palette);
    console_print("\033w\033f\033E");
    if (result < 0) {
      message_id(T_no_memory);
      return;
    }
    /* too many cuts: ask for less next time */
    if (packed_rate && use_network && frames_shown > 50 && replays * 20 > frames_shown && card_speed > 80)
      card_speed -= card_speed / 6;
    ms = film_position();
    seconds = ms / 1000;
    memcpy(last_film, film_id, 12);
    last_film_time = seconds > 3 ? seconds - 3 : 0;
    /* 8: jump, 9: help, anything else: the film is over */
    if (result == 9)
      show_help(1);
    else if (result != 8)
      return;
    ms = target_ms;
  }
}
