/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   What the C code uses from the assembly files: player.s (the film player itself: ring of pictures, sound,
   interrupts) and support.S (fast copies, tile routines, crash handler). */

extern s32 tos_call(int, const s16 *, int);
extern void flush_cache_030(void);
/* Plays the stream already opened by stream_open(). Returns the value of "abort", or -1 if the film cannot start */
extern s32 play_url(void);
extern void *system_fonts(void);
/* copies: (destination, source, size); copy_doubled: number of source lines, each one written twice */
extern void copy_fast(u8 *, const u8 *, u32), copy_doubled(u8 *, const u8 *, int),
    draw_tiles_4(u8 *, const u8 *, const u8 *), pause_remote(int);
extern u32 sound_offset, bar_offset;
extern u16 bar_blocks, film_rez, is_256, ring_max, colours_direct;
extern void pause_on(void), pause_off(void), mouse_vector(void);
extern s32 step_forward(void), step_back(void);
/* Shared with the interrupts. ready: pictures waiting in the ring; abort: why the film must stop (1 quit, 8 jump, 9
   help) */
extern volatile u16 ready, ring_count, abort, pause, bar_on, bar_update, start_paused, mouse_buttons;
extern volatile s16 mouse_dx, mouse_dy;
extern u8 *volatile pal_due, *volatile cur_img;
extern u8 bar_image[], bar_image_2[], *volatile bar_ready, ym_lut[];
/* colour_table: 12-bit colour -> corrected colour. screen_lines: 200, or 144 if lines are doubled. screen_now: see
   player.s */
extern u16 shown_palette[16], no_raster, bar_palette[16], colour_table[4096], screen_lines, audio_dma_active,
    screen_now;
/* replays: times a picture stayed too long because the next one was not there ("cuts") */
extern u32 frames_shown, replays;
extern u16 ring_info, min_ready;
