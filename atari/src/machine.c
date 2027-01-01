/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Small things to set at start and to restore at the end, and detection of the machine. */

static u8 saved_conterm;

/* Supervisor. Key click and bell would be heard in the film: off until we leave. */
static s32 key_click_off(void)
{
  volatile u8 *p = (volatile u8 *)0x484;
  saved_conterm = *p;
  *p &= ~5;
  return 0;
}

static s32 key_click_restore(void)
{
  volatile u8 *p = (volatile u8 *)0x484;
  *p = (*p & ~5) | (saved_conterm & 5);
  return 0;
}

/* Supervisor. Master volume of the LMC1992 back to its maximum (STE, Mega STE, TT). */
static s32 restore_lmc_volume(void)
{
  int i;
  if (machine_id != STE && machine_id != TT) return 0;
  for (i = 0; i < 200 && *(volatile u16 *)0xFFFF8924UL != 0x7FF; i++);
  *(volatile u16 *)0xFFFF8924UL = 0x7FF;
  *(volatile u16 *)0xFFFF8922UL = 0x4C0 | 40;
  return 0;
}

/* Supervisor. Processor (0, 10, 20, 30...) and machine, from the cookies. */
static s32 read_machine(void)
{
  cpu_type = (int)(cookie(0x5F435055UL) & 0xFFFF);
  machine_id = (int)(cookie(0x5F4D4348UL) >> 16);
  return 0;
}
