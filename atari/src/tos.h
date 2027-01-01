/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   TOS calls (GEMDOS, BIOS, XBIOS). The program uses no C library: every call is a macro around tos(), which puts
   16-bit words on the stack and executes the trap. The names are the official Atari ones. */

/* Calls the TOS: trap number, number of 16-bit words, then the words. Use the macros of tos.h rather than this. */
static s32 tos(int trap, int words, ...)
{
  s16 stack_words[10];
  int i;
  va_list args;
  va_start(args, words);
  for (i = 0; i < words; i++) stack_words[i] = (s16)va_arg(args, int);
  va_end(args);
  return tos_call(trap, stack_words, words);
}

#define LONG_ARG(x) ((int)((u32)(x) >> 16)), ((int)((u32)(x) & 0xFFFF))
#define supexec(f) tos(14, 3, 38, LONG_ARG(f))
/* 200 Hz counter of the TOS, in supervisor mode only */
#define HZ_200 (*(volatile u32 *)0x4BAUL)
/* DMA chip, shared by the floppy and the ACSI port; FLOCK tells the TOS to leave it alone */
#define FLOCK (*(volatile s16 *)0x43EUL)
#define DMA_DATA (*(volatile u16 *)0xFFFF8604UL)
#define DMA_MODE (*(volatile u16 *)0xFFFF8606UL)

#define Cnecin() tos(1, 1, 8)
#define Cconws(s) tos(1, 3, 9, LONG_ARG(s))
#define Cconis() tos(1, 1, 11)
#define Fsetdta(dta) tos(1, 3, 0x1A, LONG_ARG(dta))
#define Fcreate(name, attributes) tos(1, 4, 0x3C, LONG_ARG(name), attributes)
#define Fopen(name, how) tos(1, 4, 0x3D, LONG_ARG(name), how)
#define Fclose(handle) tos(1, 2, 0x3E, (int)handle)
#define Fread(handle, size, buffer) tos(1, 6, 0x3F, (int)handle, LONG_ARG(size), LONG_ARG(buffer))
#define Fwrite(handle, size, buffer) tos(1, 6, 0x40, (int)handle, LONG_ARG(size), LONG_ARG(buffer))
#define Fseek(offset, handle, from) tos(1, 5, 0x42, LONG_ARG(offset), (int)handle, from)
#define Malloc(size) tos(1, 3, 72, LONG_ARG(size))
#define Mfree(block) tos(1, 3, 73, LONG_ARG(block))
#define Pterm(code) tos(1, 2, 0x4C, code)
#define Fsfirst(pattern, attributes) tos(1, 4, 0x4E, LONG_ARG(pattern), attributes)
#define Fsnext() tos(1, 1, 0x4F)

#define Bconstat(device) tos(13, 2, 1, device)
#define Bconin(device) tos(13, 2, 2, device)

#define Physbase() tos(14, 1, 2)
#define Logbase() tos(14, 1, 3)
#define Getrez() tos(14, 1, 4)
#define Setrez(rez) tos(14, 6, 5, -1, -1, -1, -1, rez)
#define VsetScreen(logical, physical, mode) tos(14, 7, 5, LONG_ARG(logical), LONG_ARG(physical), 3, mode)
#define Setpalette(palette) tos(14, 3, 6, LONG_ARG(palette))
#define Setcolor(index, colour) tos(14, 3, 7, index, colour)
#define Kbdvbase() tos(14, 1, 34)
#define Vsync() tos(14, 1, 37)
#define VsetMode(mode) tos(14, 2, 88, mode)
#define VgetMonitor() tos(14, 1, 89)
#define VsetRGB(first, count, colours) tos(14, 5, 93, first, count, LONG_ARG(colours))
#define VgetRGB(first, count, colours) tos(14, 5, 94, first, count, LONG_ARG(colours))
#define Locksnd() tos(14, 1, 128)
#define Unlocksnd() tos(14, 1, 129)
#define Soundcmd(command, value) tos(14, 3, 130, command, value)
#define Setsndmode(mode) tos(14, 2, 132, mode)
#define Settracks(play, record) tos(14, 3, 133, play, record)
#define Devconnect(source, target, clock, divider, protocol) tos(14, 6, 139, source, target, clock, divider, protocol)
