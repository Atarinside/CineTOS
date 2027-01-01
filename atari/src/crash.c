/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   If something goes wrong during a film (exception, or main loop stuck for a minute), the interrupts and the video mode
   are ours: the desktop would not survive. So we catch the error, put everything back, and write what happened to
   CINETOS.LOG. */

extern void rescue(void), crash_vectors(void), back_to_user(void);
extern u32 old_ssp;
static u32 saved_vectors[10];

/* What the exception handler noted. kind: exception number, or 100 when the main loop was stuck */
static struct {
  u32 pc, sr, kind, sp, stack[24], program;
} crash;

static u16 crash_reported;

/* Supervisor. Bus, address, illegal instruction and privilege errors come to us during a film; the others are used by
   the TOS. */
static s32 catch_crashes(void)
{
  int i;
  for (i = 0; i < 7; i++)
    if (i < 3 || i == 6) {
      saved_vectors[i] = ((volatile u32 *)8)[i];
      ((volatile u32 *)8)[i] = (u32)crash_vectors + i * 6;
    }
  return 0;
}

static s32 release_crashes(void)
{
  int i;
  for (i = 0; i < 7; i++)
    if (i < 3 || i == 6) ((volatile u32 *)8)[i] = saved_vectors[i];
  return 0;
}

extern u16 film_running;

/* Called by the exception handler. "frame" points to SR then PC; on a 68000, errors 2 and 3 have 8 more bytes in
   front. */
void crash_entry(u16 *frame, int kind)
{
  int i;
  extern u8 _start[];
  if (kind < 4 && cpu_type < 10) frame += 4;
  crash.sr = frame[0];
  crash.pc = (u32)frame[1] << 16 | frame[2];
  crash.kind = kind;
  crash.sp = (u32)frame;
  crash.program = (u32)_start;
  for (i = 0; i < 24; i++) crash.stack[i] = ((u32 *)(frame + 3))[i];
  release_crashes();
  if (film_running) rescue();
  back_to_user();
}

/* After a crash or a stuck film, back in user mode: puts everything back, writes CINETOS.LOG, tells the user, leaves.
 */
void crash_report(void)
{
  char line[400];
  s16 handle;
  int length;
  s32 n;
  film_running = 0;
  pause_remote(0);
  film_end();
  stream_close();
  supexec(restore_lmc_volume);
  if (use_network) supexec(do_net_stop);
  format(line, "CineTOS " VERSION ": %s %d, PC %x, program at %x, offset %x, SR %x, SP %x\r\nStack",
         crash.kind == 100 ? "stuck" : "exception", crash.kind, crash.pc, crash.program, crash.pc - crash.program,
         crash.sr, crash.sp);
  for (length = 0; line[length]; length++);
  handle = Fopen("CINETOS.LOG", 1);
  if (handle < 0)
    handle = Fcreate("CINETOS.LOG", 0);
  else
    Fseek(0L, handle, 2);
  if (handle >= 0) {
    Fwrite(handle, (s32)length, line);
    for (n = 0; n < 24; n++) {
      format(line, " %x", crash.stack[n]);
      for (length = 0; line[length]; length++);
      Fwrite(handle, (s32)length, line);
    }
    Fwrite(handle, 2L, "\r\n");
    Fclose(handle);
  }
  /* not twice, if the report itself crashes */
  if (!crash_reported++) {
    screen_open();
    draw_text_id(3, 2, crash.kind == 100 ? T_stuck : T_crashed);
    line[0] = ' ';
    format(line + 1, _(crash_no), crash.kind, crash.pc - crash.program, crash.sr);
    draw_line(5, 1, 0, line);
    draw_text_id(7, 1, T_crash_log);
    draw_text_id(9, 3, T_crash_end);
    wait_key();
    screen_close();
  }
  Pterm(1);
}

/* Plays a film with the crash handler installed and CosmosEx Remote paused. */
static void play_protected(const char *film_id, const char *name, u32 seconds)
{
  supexec(catch_crashes);
  pause_remote(1);
  play_film(film_id, name, seconds);
  pause_remote(0);
  supexec(release_crashes);
}
