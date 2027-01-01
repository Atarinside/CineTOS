/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Keyboard, mouse and control bar during a film. */

/* Ends the current stream and restarts at "ms". */
static void jump_to(u32 ms, int paused, int skip)
{
  target_ms = ms;
  start_paused = paused;
  frames_to_skip = skip;
  seek_mode = 0;
  abort = 8;
}

/* Not too close to the end of the film. */
static u32 clamp_ms(u32 ms)
{
  return film_seconds && ms >= film_seconds * 1000 ? film_seconds > 10 ? (film_seconds - 10) * 1000 : 0 : ms;
}

/* The prepared jump starts. A subtitle choice still waiting goes with it. */
static void start_seek(void)
{
  u32 here = film_position();
  if (subtitle_time) {
    subtitle_time = 0;
    subtitle_wanted = subtitle_choice;
  } else if ((seek_ms > here ? seek_ms - here : here - seek_ms) < 1000) {
    /* less than one second: nothing to do */
    seek_mode = 0;
    return;
  }
  jump_to(seek_ms, pause, 0);
}

/* A button of the bar, or its key. */
static void do_action(int what)
{
  char line[80];
  u32 here = film_position();
  s32 step = 0;
  switch (what) {
  case BACK_10: step = -600000L; break;
  case BACK_1: step = -60000L; break;
  case AHEAD_1: step = 60000L; break;
  case AHEAD_10: step = 600000L; break;
  case PLAY_PAUSE:
    if (pause)
      pause_off();
    else
      pause_on();
    break;
  /* frame by frame; going back further than the ring needs a new stream */
  case FRAME_BACK:
  case FRAME_NEXT:
    seek_mode = 0;
    if (!pause) pause_on();
    if (what == FRAME_NEXT)
      step_forward();
    else if (!step_back() && here >= frame_ms) {
      u32 frame_no = here / frame_ms - 1;
      int back = frame_no > 10 ? 10 : (int)frame_no;
      jump_to((frame_no - back) * frame_ms, 1, back);
    }
    break;
  case VOLUME_DOWN:
  case VOLUME_UP:
    volume += what == VOLUME_UP ? 1 : -1;
    if (volume < 0) volume = 0;
    if (volume > 10) volume = 10;
    settings_changed = 1;
    apply_volume();
    format(line, _(volume), (u32)volume);
    bar_say(line);
    break;
  /* closing the panel restarts the film at the same place, with a picture made by the server */
  case PICTURE:
    if (bar_page != 3) {
      bar_page = 3;
      bar_message[0] = 0;
      break;
    }
    bar_page = 0;
    if (!settings_neutral) jump_to(seek_mode ? seek_ms : here, pause, 0);
    break;
  case LIGHT_DOWN:
  case LIGHT_UP:
    LIGHT += what == LIGHT_UP ? 1 : -1;
    if (LIGHT < 0) LIGHT = 0;
    if (LIGHT > 9) LIGHT = 9;
    settings_changed = 1;
    apply_picture_settings();
    format(line, _(bright), (u32)LIGHT + 1);
    bar_say(line);
    break;
  case INFO:
    bar_page = bar_page == 3 ? 1 : (bar_page + 1) % 3;
    bar_message[0] = 0;
    break;
  case QUIT: abort = 1; break;
  case HELP:
    jump_to(seek_mode ? seek_ms : here, pause, 0);
    abort = 9;
    break;
  }
  /* jumps add up until the film really moves */
  if (step) {
    u32 from = seek_mode ? seek_ms : here;
    seek_ms = clamp_ms(step < 0 && from < (u32)-step ? 0 : from + step);
    if (step > 0 && seek_ms < from) seek_ms = from;
    seek_mode = 1;
    seek_time = HZ_200;
    bar_page = 0;
    bar_message[0] = 0;
  }
}

/* Changes one picture setting, or resets them all when "which" is negative. */
static void change_setting(int which, int value)
{
  int i;
  settings_changed = 1;
  if (which < 0) {
    for (i = 0; i < 4; i++) setting[i] = i ? 5 : 4;
  } else {
    if (value < 0) value = 0;
    if (value > (which ? 10 : 9)) value = which ? 10 : 9;
    if (value == setting[which]) return;
    setting[which] = value;
  }
  apply_picture_settings();
}

/* Keyboard, mouse and control bar during a film. Called by the player at each turn of its main loop, in supervisor
   mode: it must stay short, or the film stutters. */
void film_controls(void)
{
  int dx, dy, buttons, full = 0, moved = 0, was_over, seek_moved = 0, page_before = bar_page,
                       had_message = bar_message[0];
  u32 now = HZ_200, second;
  /* frames to drop after a step back */
  while (frames_to_skip) {
    frames_to_skip--;
    step_forward();
    full = 1;
  }
  if (pause != was_paused) {
    was_paused = pause;
    full = 1;
    bar_time = now;
  }
  {
    /* --- keyboard --- */
    u32 key = read_key();
    if (key) {
      int scan = key >> 16 & 0xFF, c = key & 0xFF, what = -1;
      char line[80];
      if (scan == SCAN_HELP || c == 'h' || c == 'H')
        what = HELP;
      else if (bar_page == 3 && c != ' ') {
        if (scan == SCAN_UP)
          panel_row = (panel_row + 3) & 3;
        else if (scan == SCAN_DOWN)
          panel_row = (panel_row + 1) & 3;
        else if (scan == SCAN_RIGHT)
          change_setting(panel_row, setting[panel_row] + 1);
        else if (scan == SCAN_LEFT)
          change_setting(panel_row, setting[panel_row] - 1);
        else if (scan == SCAN_F5)
          change_setting(0, LIGHT - 1);
        else if (scan == SCAN_F6)
          change_setting(0, LIGHT + 1);
        else if (c == 'z' || c == 'Z' || c == '0' || scan == SCAN_BACKSPACE || scan == SCAN_DELETE)
          change_setting(-1, 0);
        else if (scan == SCAN_ESC || c == 13 || c == 'r' || c == 'R')
          what = PICTURE;
      } else if (seek_mode && scan == SCAN_ESC)
        seek_mode = 0;
      else if (seek_mode == 1 && c == 13)
        start_seek();
      else if (scan == SCAN_ESC)
        what = QUIT;
      else if (c == ' ')
        what = PLAY_PAUSE;
      else if (scan == SCAN_RIGHT)
        what = pause ? FRAME_NEXT : AHEAD_1;
      else if (scan == SCAN_LEFT)
        what = pause ? FRAME_BACK : BACK_1;
      else if (scan == SCAN_UP)
        what = AHEAD_10;
      else if (scan == SCAN_DOWN)
        what = BACK_10;
      else if (c == '+')
        what = VOLUME_UP;
      else if (c == '-')
        what = VOLUME_DOWN;
      else if (scan == SCAN_F5)
        what = LIGHT_DOWN;
      else if (scan == SCAN_F6)
        what = LIGHT_UP;
      else if (c == 'i' || c == 'I')
        what = INFO;
      else if (c == 'r' || c == 'R')
        what = PICTURE;
      else if (c == 's' || c == 'S')
        next_subtitle(now);
      else if (scan == SCAN_F3 || scan == SCAN_F4) {
        sound_delay += scan == SCAN_F4 ? 20 : -20;
        if (sound_delay > 500) sound_delay = 500;
        if (sound_delay < -500) sound_delay = -500;
        settings_changed = 1;
        format(line, _(delay), sound_delay < 0 ? "-" : "+", (u32)(sound_delay < 0 ? -sound_delay : sound_delay));
        bar_say(line);
        if (!pause) jump_to(seek_mode ? seek_ms : film_position(), 0, 0);
      }
      if (what >= 0) do_action(what);
      if ((what == BACK_1 || what == BACK_10 || what == AHEAD_1 || what == AHEAD_10) && !page_before && !had_message)
        seek_moved = 1;
      else if (bar_page != 3 || what >= 0)
        full = 1;
      else if (!full)
        full = 2;
      bar_time = now;
    }
  }
  /* --- mouse --- */
  dx = mouse_dx;
  mouse_dx -= dx;
  dy = mouse_dy;
  mouse_dy -= dy;
  buttons = mouse_buttons;
  if (dx || dy) {
    moved = 1;
    mouse_x += dx;
    mouse_y += dy;
    if (mouse_x < 0) mouse_x = 0;
    if (mouse_x > 319) mouse_x = 319;
    if (mouse_y < 0) mouse_y = 0;
    if (mouse_y > 30) mouse_y = 30;
  }
  was_over = button_over;
  button_over =
      bar_on && !bar_page && seek_mode != 2 && mouse_y >= BUTTON_Y - 1 && mouse_x < BUTTONS * 24 ? mouse_x / 24 : -1;
  if (buttons && !mouse_was_down) {
    moved = 1;
    if (bar_page == 3) {
      int column = mouse_x >> 3, row = mouse_y >> 3;
      if (!full) full = 2;
      if (column >= 33) {
        if (mouse_y < 16)
          change_setting(-1, 0);
        else {
          do_action(PICTURE);
          full = 1;
        }
      } else if (column >= 11) {
        panel_row = row;
        change_setting(row, column < 15   ? setting[row] - 1
                            : column > 26 ? setting[row] + 1
                            : row         ? (mouse_x - 124) >> 3
                                          : (mouse_x - 128) >> 3);
      } else
        panel_row = row;
    } else if (bar_page) {
      bar_page = buttons & 1 ? 0 : (bar_page + 1) % 3;
      full = 1;
    } else if (!bar_on)
      ;
    else if (button_over >= 0) {
      do_action(button_over);
      if ((button_over == BACK_1 || button_over == BACK_10 || button_over == AHEAD_1 || button_over == AHEAD_10) &&
          !had_message)
        seek_moved = 1;
      else
        full = 1;
    } else if (mouse_y < BUTTON_Y - 1 && mouse_x >= GAUGE_COL * 8 - 4 && mouse_x < GAUGE_COL * 8 + GAUGE_DOTS + 4 &&
               film_seconds) {
      seek_mode = 2;
      seek_ms = 0xFFFFFFFFUL;
      if (bar_message[0]) {
        bar_message[0] = 0;
        full = 1;
      }
    } else if (mouse_y < BUTTON_Y - 1 && mouse_x >= 288) {
      next_subtitle(now);
      full = 1;
    }
  }
  /* slider held: the film only moves when it is released */
  if (seek_mode == 2) {
    if (buttons) {
      int x = mouse_x - GAUGE_COL * 8;
      u32 c;
      if (x < 0) x = 0;
      if (x > GAUGE_DOTS) x = GAUGE_DOTS;
      c = clamp_ms((u32)x * film_seconds / GAUGE_DOTS * 1000);
      if (c != seek_ms) {
        seek_ms = c;
        seek_moved = 1;
      }
    } else
      start_seek();
  } else if (seek_mode == 1 && (s32)(now - seek_time) > 300)
    start_seek();
  if (seek_mode) bar_time = now;
  mouse_was_down = buttons;
  if (moved) bar_time = now;
  /* some time to choose the subtitle track */
  /* the track chosen with S is applied 1.5 s after the last press */
  if (subtitle_time && !seek_mode && (s32)(now - subtitle_time) > 300) {
    subtitle_time = 0;
    if (subtitle_choice != subtitle_on) {
      subtitle_wanted = subtitle_choice;
      jump_to(film_position(), pause, 0);
    }
  }
  if (bar_message[0] && (s32)(now - message_time) > 300) {
    bar_message[0] = 0;
    full = 1;
  }
  /* --- drawing --- */
  if (abort) return;
  /* nothing for 4 seconds: the bar goes away */
  if (!pause && !bar_page && now - bar_time > 800) {
    if (bar_on) {
      bar_on = 0;
      bar_painted = 0;
    }
    return;
  }
  if (!bar_time) return;
  if (!bar_painted) {
    full = 1;
    bar_painted = 1;
  }
  if (machine_id == FALCON && !is_256 && choose_inks()) full = 1;
  second = film_position() / 1000;
  if (bar_page == 2 && second != shown_second) full = 1;
  if (full == 2 && bar_page == 3) {
    draw_panel(0);
    moved = 1;
  } else if (full)
    paint_bar(1);
  else {
    if (button_over != was_over) {
      if (was_over >= 0) draw_button(was_over);
      if (button_over >= 0) draw_button(button_over);
      moved = 1;
    }
    if (second != shown_second || seek_moved || seek_mode != shown_seek) {
      paint_bar(0);
      moved = 1;
    }
  }
  shown_second = second;
  shown_seek = seek_mode;
  if (full || moved) show_bar();
}

static void *saved_mouse_vector;

/* Supervisor. The mouse packets of the keyboard processor come to us. */
static s32 mouse_on(void)
{
  void **vectors = (void **)Kbdvbase();
  saved_mouse_vector = vectors[4];
  vectors[4] = mouse_vector;
  return 0;
}

/* Supervisor. A film which restarts paused, or with a message: the bar is there from the first picture. */
static s32 show_bar_at_start(void)
{
  bar_time = HZ_200;
  return 0;
}

static s32 mouse_off(void)
{
  ((void **)Kbdvbase())[4] = saved_mouse_vector;
  return 0;
}

/* Supervisor, called by the player: keeps the full YM table, then applies the volume. */
s32 prepare_ym_levels(void)
{
  {
    int i;
    for (i = 0; i < 768; i++) ((u32 *)ym_levels_full)[i] = ((u32 *)ym_lut)[i];
  }
  apply_volume();
  return 0;
}
