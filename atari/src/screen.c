/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Our own screen: ST low resolution and 16 colours on every machine. What was there before is saved, then restored. */

static const u16 menu_palette[16] = {0x002, 0x777, 0x700, 0x770, 0x027, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x777};
static s16 saved_rez;
static u16 saved_palette[16];
static int is_vga, saved_mode, saved_left, saved_right, saved_adder, falcon_muted;
static u32 saved_logbase, saved_physbase;
static u32 saved_falcon_palette[256];
static u8 *hidden_screen;

/* Supervisor. A desktop clock may keep writing to the screen under interrupt: let it do so in a hidden block. */
static s32 divert_desktop(void)
{
  *(volatile u32 *)0x44EUL = (u32)hidden_screen;
  return 0;
}

static int menu_mode;

/* Goes to ST low resolution with our colours and remembers everything to restore. */
static void screen_open(void)
{
  if (machine_id == FALCON) {
    /* Falcon: ST low resolution compatible mode, STE palette, in a screen of our own */
    int monitor = VgetMonitor();
    is_vga = monitor == 2;
    saved_mode = VsetMode(-1);
    saved_physbase = Physbase();
    saved_logbase = Logbase();
    VgetRGB(0, 256, saved_falcon_palette);
    falcon_screen = (u8 *)Malloc(32512L);
    if ((s32)falcon_screen <= 0) {
      falcon_screen = 0;
      return;
    }
    falcon_screen = (u8 *)(((u32)falcon_screen + 255) & ~255UL);
    Vsync();
    menu_mode = (is_vga ? 0x192 : 0x82) | (saved_mode & 0x20);
    VsetScreen(falcon_screen, falcon_screen, menu_mode);
    Vsync();
    Vsync();
    {
      u8 *real_screen = (u8 *)Physbase();
      /* TOS 4.04 may choose the screen itself: that is where we draw */
      if (real_screen != falcon_screen) {
        hidden_screen = falcon_screen;
        falcon_screen = real_screen;
        supexec(divert_desktop);
      }
    }
    Setpalette(menu_palette);
    console_print("\033w\033f\033E");
    return;
  }
  int i;
  /* ST to TT */
  saved_rez = Getrez();
  for (i = 0; i < 16; i++) saved_palette[i] = Setcolor(i, -1);
  Setrez(0);
  Setpalette(menu_palette);
  console_print("\033w\033f\033E");
}

/* Puts back the screen, the mode and the colours found at start. */
static void screen_close(void)
{
  if (machine_id == FALCON) {
    if (!falcon_screen) return;
    falcon_screen = 0;
    Vsync();
    VsetScreen(saved_logbase, saved_physbase, saved_mode);
    VsetRGB(0, 256, saved_falcon_palette);
    Vsync();
    Vsync();
    console_print("\033E");
    return;
  }
  console_print("\033b\077\033c\060\033E");
  Setrez((int)saved_rez);
  Setpalette(saved_palette);
  Vsync();
  console_print("\033E");
}
