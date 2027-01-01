/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Film player for Atari ST, STE, Mega STE, TT and Falcon. The films are converted live by the CineTOS server.

   One compilation unit: the files below are included in this order. It lets gcc inline small functions and keeps the
   program small. net.c, support.S and player.s are separate.

     main()  ->  film list (list.c)  ->  play_protected() (crash.c)  ->  play_film() (play.c)
                                           ->  play_url() (player.s), which calls back:
                                                 film_begin(), read_image(), film_end()      (unpack.c)
                                                 film_controls()                             (controls.c) */

#define VERSION "2.1"
#define DATE "01/01/2027"

#include <stdarg.h>

#include "common.h"
#include "player.h"
#include "icons.h"
#include "tos.h"
#include "text.c"
#include "screen.c"
#include "system.c"
#include "lang.c"
#include "machine.c"
#include "cosmosex.c"
#include "stream.c"
#include "unpack.c"
#include "settings.c"
#include "list.c"
#include "bar.c"
#include "picture.c"
#include "controls.c"
#include "play.c"
#include "crash.c"

/* Message for a machine we cannot run on, before the screen is opened. */
static void refuse(int text_id)
{
  char line[160];
  format(line, "Cin\202TOS : %s\r\n%s", text[text_id], _(key));
  console_print(line);
}

/* Finds the machine, the connection and the server, then runs the film list. */
void main(void)
{
  int selected = 0, key, before;
  sector = (u8 *)(((u32)sector_storage + 255) & ~255UL);
  supexec(read_machine);
  supexec(read_country);
  start_language();
  supexec(key_click_off);
  if (machine_id > FALCON) {
    refuse(T_bad_machine);
    wait_key();
    supexec(key_click_restore);
    return;
  }
  if (machine_id == FALCON ? !VgetMonitor() : Getrez() == 2) {
    refuse(T_need_colour);
    wait_key();
    supexec(key_click_restore);
    return;
  }
  if (!machine_id)
    sound_delay = 0;
  else if (machine_id == TT)
    sound_delay = 20;
  else if (machine_id == FALCON)
    sound_delay = 0;
  screen_open();
  draw_line(0, 3, 4, " CIN\220TOS " VERSION);
  if (!load_settings()) {
    draw_text_id(3, 1, T_inf1);
    draw_text_id(4, 1, T_inf2);
    draw_text_id(5, 1, T_inf3);
    draw_line(7, 3, 0, " 192.168.1.10:8321");
    message("");
    goto leave;
  }

  draw_text_id(3, 1, T_search);
  if (machine_id >= FALCON || !find_cosmosex()) {
    u32 ip;
    int error;
    supexec(find_sting);
    if (sting_loaded) {
      message_id(T_sting);
      goto leave;
    }
    draw_text_id(3, 1, T_net_wait);
    supexec(do_net_start);
    error = (int)net_req.result;
    if (error) {
      message_id(error == 1 ? machine_id >= FALCON ? T_no_netusbee : T_no_card : T_no_dhcp);
      goto leave;
    }
    use_network = 1;
    ip = net_ip;
    {
      char line[80];
      line[0] = ' ';
      format(line + 1, _(net_addr), ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
      draw_line(3, 1, 0, line);
    }
  }
  if (mode < 0 || !mode_allowed(mode)) mode = first_mode();
  if (!load_page()) {
    char line[130];
    line[0] = ' ';
    format(line + 1, _(no_answer), server);
    message(line);
    goto leave;
  }
  draw_list(selected);
  for (;;) {
    key = wait_in_list(selected);
    before = selected;
    if (key == 27) break;
    if (key == KEY(SCAN_UP)) {
      if (selected)
        selected--;
      else if (page_no) {
        page_no--;
        key = 1000;
        selected = 13;
      }
    } else if (key == KEY(SCAN_DOWN)) {
      if (selected < entry_count - 1)
        selected++;
      else if (page_no < page_count - 1) {
        page_no++;
        key = 1000;
        selected = 0;
      }
    } else if (key == KEY(SCAN_RIGHT) && page_no < page_count - 1) {
      page_no++;
      key = 1000;
      selected = 0;
    } else if (key == KEY(SCAN_LEFT) && page_no) {
      page_no--;
      key = 1000;
      selected = 0;
    } else if (key == KEY(SCAN_F1)) {
      do mode = (mode + 1) % NMODES;
      while (!mode_allowed(mode));
      settings_changed = 1;
      draw_list_footer(selected);
      continue;
    } else if (key == KEY(SCAN_HELP)) {
      show_help(0);
      draw_list(selected);
      continue;
    } else if (key == KEY(SCAN_F10)) {
      if (language_count) {
        next_language();
        settings_changed = 1;
        draw_list(selected);
      }
      continue;
    } else if (key == 13 || key == KEY(SCAN_F2)) {
      if (!entry_count) continue;
      if (entries[selected].type != 1) {
        if (key != 13) continue;
        memcpy(folder, entries[selected].id, 12);
        page_no = 0;
        selected = 0;
        key = 1000;
      } else {
        int line = 0;
        while (last_film[line] && last_film[line] == entries[selected].id[line]) line++;
        play_protected(entries[selected].id, entries[selected].name,
                       key != 13 && last_film[0] && !last_film[line] && !entries[selected].id[line] ? last_film_time
                                                                                                    : 0);
        draw_list(selected);
        continue;
      }
    } else if ((key >= 'a' && key <= 'z') || (key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) {
      jump_letter = key;
      key = 1001;
    }
    if (key >= 1000) {
      if (!load_page()) {
        message_id(T_no_server);
      }
      if (key == 1001) selected = jump_line;
      if (selected >= entry_count) selected = entry_count ? entry_count - 1 : 0;
      draw_list(selected);
      continue;
    }
    if (before != selected) {
      title_scroll = 0;
      draw_entry(before, 0);
      draw_entry(selected, 1);
      clear_card();
      draw_list_footer(selected);
    }
  }
leave:
  if (use_network) supexec(do_net_stop);
  save_settings();
  screen_close();
  supexec(key_click_restore);
}
