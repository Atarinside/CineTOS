/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   What is around us in the machine: cookies, CosmosEx Remote (our VNC server, paused during a film), STinG (it may
   already be using the network card), country of the TOS. */

/* Supervisor. Value of a cookie, or 0. */
static u32 cookie(u32 wanted)
{
  u32 *jar = *(u32 **)0x5A0;
  if (jar)
    for (; jar[0]; jar += 2)
      if (jar[0] == wanted) return jar[1];
  return 0;
}

/* Flag of CosmosEx Remote: writing 1 pauses it */
static volatile int *remote_flag;
static int remote_paused;

/* Supervisor. Looks for CosmosEx Remote (our VNC server): it must not use the ACSI port while a film is playing. Its
   flag is found through the vectors it has installed, by following the XBRA chain. */
static s32 find_remote(void)
{
  u32 handler = cookie(0x4345524DUL);
  int depth;
  remote_flag = 0;
  if (handler && !(handler & 1) && *(u32 *)handler == 0x4345524DUL) {
    /* TT version: the cookie points to its information block */
    remote_flag = *(volatile int **)(handler + 8);
    return 0;
  }
  /* 68000 version: follow the chain of VBL vectors (XBRA) */
  if (machine_id != TT)
    for (handler = *(volatile u32 *)0x70UL, depth = 0; depth < 30 && handler > 0x400 && !(handler & 1) &&
                                                       handler < 0x1000000UL && *(u32 *)(handler - 12) == 0x58425241UL;
         depth++, handler = *(u32 *)(handler - 4))
      if (*(u32 *)(handler - 8) == 0x4345524DUL) {
        u32 info = *(u32 *)(handler + 10);
        if (info && !(info & 1) && *(u32 *)info == 0x4345524DUL) remote_flag = *(volatile int **)(info + 12);
        return 0;
      }
  return 0;
}

static s32 remote_off(void)
{
  find_remote();
  if (remote_flag && !*remote_flag) {
    *remote_flag = 1;
    remote_paused = 1;
  }
  return 0;
}

static s32 remote_on(void)
{
  if (remote_flag && remote_paused) *remote_flag = 0;
  remote_paused = 0;
  return 0;
}

/* Pauses CosmosEx Remote before a film and wakes it up afterwards. Nothing to do on the Falcon. */
void pause_remote(int on)
{
  int i;
  if (machine_id == FALCON) return;
  if (on) {
    supexec(remote_off);
    if (remote_paused) /* let it finish what it was doing */
      for (i = 0; i < 12; i++) Vsync();
  } else
    supexec(remote_on);
}

static int sting_loaded;

/* Is STinG running? Two programs cannot share the network card. */
static s32 find_sting(void)
{
  sting_loaded = cookie(0x5354694BUL) != 0;
  return 0;
}

static int tos_country;

/* Supervisor. Country of the TOS: _AKP cookie, or else the TOS header. 127 means "all languages". */
static s32 read_country(void)
{
  u32 akp = cookie(0x5F414B50UL);
  if (akp)
    tos_country = (int)(akp >> 8 & 255);
  else {
    const u8 *sysbase = *(const u8 **)0x4F2;
    sysbase = *(const u8 **)(sysbase + 8);
    tos_country = (sysbase[28] << 8 | sysbase[29]) >> 1;
    if (tos_country == 127) tos_country = 0;
  }
  return 0;
}
