/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   CINETOS.INF: reading and writing of the settings. And three small helpers. */

/* sound_delay in ms, positive when the sound comes later */
static int volume = 10, sound_delay = 30, settings_changed;
/* brightness 0-9, contrast 0-10, saturation 0-10, tint 0-10 */
static int setting[4] = {4, 5, 5, 5};

/* Reads CINETOS.INF: server address on the first line, then V=volume L=light D=sound delay M=picture mode B=forced
   rate in KB/s, U=three letters (contrast, saturation, tint, A to K, F = neutral), IP=fixed address. 0 if there is no
   usable server address. */
static int load_settings(void)
{
  static char file[200];
  s16 handle = Fopen("CINETOS.INF", 0);
  s32 length;
  int i, k = 0;
  if (handle < 0) return 0;
  length = Fread(handle, 199L, file);
  Fclose(handle);
  if (length < 0) return 0;
  file[length] = 0;
  for (i = 0; file[i] > ' ' && k < 60; i++) server[k++] = file[i];
  server[k] = 0;
  for (; file[i]; i++)
    if ((file[i] == 'V' || file[i] == 'L' || file[i] == 'D' || file[i] == 'M' || file[i] == 'B') &&
        file[i + 1] == '=') {
      int value = 0, negative = file[i + 2] == '-', j = i + 2 + negative;
      while (file[j] >= '0' && file[j] <= '9') value = value * 10 + file[j++] - '0';
      if (negative) value = -value;
      if (file[i] == 'V' && value <= 10) volume = value;
      if (file[i] == 'L' && value >= 1 && value <= 10) LIGHT = value - 1;
      if (file[i] == 'D' && value >= -500 && value <= 500) sound_delay = value;
      if (file[i] == 'M' && value < NMODES) mode = value;
      if (file[i] == 'B' && value >= 50 && value <= 1000) forced_rate = value;
    }
  for (i = 0; file[i]; i++)
    if (file[i] == 'U' && file[i + 1] == '=')
      for (k = 0; k < 3 && file[i + 2 + k] >= 'A' && file[i + 2 + k] <= 'K'; k++)
        setting[1 + k] = file[i + 2 + k] - 'A';
  for (i = 0; file[i]; i++)
    if (file[i] == 'I' && file[i + 1] == 'P' && file[i + 2] == '=') fixed_ip = parse_address(file + i + 3, 0);
  server_ip = parse_address(server, &server_port);
  return server[6] != 0;
}

/* Contrast, saturation and tint as three letters, for CINETOS.INF and for the server. */
static const char *setting_letters(void)
{
  static char u[4];
  int i;
  for (i = 0; i < 3; i++) u[i] = 'A' + setting[1 + i];
  return u;
}

/* Writes CINETOS.INF again, only if something changed. */
static void save_settings(void)
{
  char file[200];
  int length = 0;
  s16 handle;
  if (!settings_changed) return;
  format(file, "%s\r\nV=%d L=%d D=%s%d M=%d\r\n", server, (u32)volume, (u32)LIGHT + 1, sound_delay < 0 ? "-" : "",
         (u32)(sound_delay < 0 ? -sound_delay : sound_delay), (u32)mode);
  while (file[length]) length++;
  format(file + length, "U=%s\r\n", setting_letters());
  while (file[length]) length++;
  if (language_saved[0]) {
    format(file + length, "G=%s\r\n", language_saved);
    while (file[length]) length++;
  }
  if (forced_rate) {
    format(file + length, "B=%d\r\n", (u32)forced_rate);
    while (file[length]) length++;
  }
  if (fixed_ip) {
    format(file + length, "IP=%d.%d.%d.%d\r\n", fixed_ip >> 24, fixed_ip >> 16 & 255, fixed_ip >> 8 & 255,
           fixed_ip & 255);
    while (file[length]) length++;
  }
  handle = Fcreate("CINETOS.INF", 0);
  if (handle < 0) return;
  Fwrite(handle, (s32)length, file);
  Fclose(handle);
}

/* Big-endian values in the answers of the server; they may be at odd addresses. */
static u16 be16(const volatile u8 *p) { return p[0] << 8 | p[1]; }

static u32 be32(const volatile u8 *p) { return (u32)be16(p) << 16 | be16(p + 2); }

/* ASCII code of the next key, or 0x100 + scan code for the keys without one (arrows, F1...). */
static int wait_key(void)
{
  u32 key = Cnecin();
  int ascii = key & 0xFF;
  return ascii ? ascii : 0x100 | (int)(key >> 16 & 0xFF);
}
