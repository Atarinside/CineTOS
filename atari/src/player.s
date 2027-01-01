; CineTOS - film player for Atari ST, STE, Mega STE, TT and Falcon
;
; Derived from player.s of ST Video, (c) 2026 David Ascenso - https://github.com/DDRCREW-PROG/STVideo
; Modified by Atarinside.com from 29 December 2026 on. GNU GPL v2 or later.
;
; Main changes: stream instead of a file, DMA sound as the clock on STE, TT and Falcon, 50/60 Hz and VGA screens, ring sized
; to the memory, 256 colours, one palette per band of 16 lines, pause, frame by frame, control bar, picture settings.
;
; Motorola syntax; tools/conv.py turns it into GNU as syntax.
;
; A "slot" of the ring is one picture: screen, palettes, sound (sound_offset). The sound ready to play is in a second ring
; of 8192-byte blocks (aud_base); the length of each block is at offset 8188.
; What the C code uses
        xdef    play_url,frames_shown,replays,ring_info,min_ready,ring_count,ready,abort,pause
        xdef    pause_on,pause_off,step_forward,step_back,mouse_vector,mouse_dx,mouse_dy
        xdef    mouse_buttons,pal_due,cur_img,bar_image,bar_image_2,bar_ready,bar_on,ring_base
        xdef    sound_offset,bar_offset,bar_blocks,film_rez,is_256,ring_max,colours_direct
        xdef    bar_update,bar_palette,colour_table,ym_lut,start_paused,no_raster,shown_palette
        xdef    screen_lines,timer_b_lost_count,idle_vbls,film_running,old_ssp,rescue
        xdef    tt_banks,band_base
        xdef    screen_now,audio_dma_active

        section text

; int play_url(void): plays the stream opened by the C code. Returns abort, or -1 if the film could not start.
play_url:
        movem.l d2-d7/a2-a6,-(sp)
        move.l  sp,url_sp
        move.w  #4,-(sp)
        trap    #14
        addq.l  #2,sp
        move.w  d0,old_rez
        move.w  #2,-(sp)
        trap    #14
        addq.l  #2,sp
        move.l  d0,old_screen
        pea     detect_ste
        move.w  #38,-(sp)
        trap    #14
        addq.l  #6,sp
        move.w  d0,machine_ste

; Header of the film (32768 bytes). "STFVID4" is what the CineTOS server sends; 0 to 3 are older formats of ST Video.
play_file:
        jsr     film_begin              ; opens the buffers; on the Falcon, chooses the video mode
        tst.l   d0
        beq     close_fail
        lea     play_state_start,a0
clear_play_state:
        clr.b   (a0)+
        cmpa.l  #play_state_end,a0
        blo.s   clear_play_state
        move.l  #32768,read_size
        lea     header,a0
        bsr     read_block
        cmp.l   #32768,d0
        bne     close_fail
        cmp.l   #$53544656,header
        bne     close_fail
        move.w  #12,audio_stride
        move.l  #32768,slot_size
        cmp.l   #$49443400,header+4
        bne.s   old_format
        move.w  #1,native_pcm
        move.l  header+20,d0
        beq     close_fail
        move.l  d0,slot_size
        move.l  header+28,band_palettes_offset; 13 palettes of 16 words, or 0
        bra     format_ok
old_format:
        cmp.l   #$49443100,header+4
        beq.s   format_ok
        cmp.l   #$49443200,header+4
        beq.s   single_write_format
        cmp.l   #$49443300,header+4
        bne     close_fail
        move.w  #1,audio_continuous
        move.w  #12800,timer_period
single_write_format:
        move.w  #1,audio_stream_mode
        move.w  #4,audio_stride
format_ok:
        tst.w   audio_stream_mode
        bne.s   output_mode_ready
        move.w  machine_ste,audio_dma_active
output_mode_ready:
        move.w  #50,timer_divisor
        move.w  #2,frame_ticks
        cmp.l   #25,header+16
        beq.s   check_rate
        cmp.l   #1250,header+16
        bne     close_fail
        move.w  #75,timer_divisor
        move.w  #19200,timer_period
        move.w  #4,frame_ticks
        tst.w   native_pcm
        bne     check_native
        cmp.l   #8192,header+12
        bne     close_fail
        bra     header_ok
check_native:
        cmp.l   #25033,header+12
        bne     close_fail
        bra     header_ok
check_rate:
        tst.w   native_pcm
        bne     check_native
        cmp.l   #12288,header+12
        bne     close_fail
header_ok:
        move.l  header+8,remaining
        beq     close_fail
        lea     header+256,a0
        lea     ym_lut,a1
        move.w  #767,d0
copy_lut:
        move.l  (a0)+,(a1)+
        dbra    d0,copy_lut
        move.l  slot_size,read_size
        bsr     alloc_ring
        tst.w   io_error
        bne     close_fail
        move.l  ring_base,d0
        move.l  d0,load_ptr
        move.l  d0,first_ptr
        move.l  aud_base,load_audio
        bsr     load_frame
        tst.w   io_error
        bne     close_fail
        ; The TOS clears the new screen: the first picture is put aside.
        move.l  first_ptr,a0
        tst.w   is_256
        beq.s   save_16
        move.l  a0,-(sp)
        jsr     first_image_keep
        addq.l  #4,sp
        bra.s   save_non
save_16:
        lea     header,a1
        move.w  #7999,d0
save_first:
        move.l  (a0)+,(a1)+
        dbra    d0,save_first
save_non:
        cmp.w   #3,machine_ste
        bne.s   st_screen
        pea     falcon_sound_on
        move.w  #38,-(sp)
        trap    #14
        addq.l  #6,sp
        bra.s   st_screen_done
st_screen:
        move.w  film_rez,-(sp)
        move.l  first_ptr,-(sp)
        move.l  first_ptr,-(sp)
        move.w  #5,-(sp)
        trap    #14
        lea     12(sp),sp
st_screen_done:
        move.l  first_ptr,a1
        tst.w   is_256
        beq.s   restore_16
        move.l  a1,-(sp)
        jsr     first_image_back
        addq.l  #4,sp
        bra.s   restore_done
restore_16:
        lea     header,a0
        move.w  #7999,d0
restore_first:
        move.l  (a0)+,(a1)+
        dbra    d0,restore_first
restore_done:
        bsr     advance_load
        move.l  ring_base,d0
        add.l   slot_size,d0
        move.l  d0,rd_ptr
        move.l  aud_base,d0
        add.l   #8192,d0
        move.l  d0,rd_aud
        move.w  #$7fff,min_ready

; Fill part of the ring before starting. With only 3 pictures there is nothing to spare.
prefill:
        tst.l   remaining
        beq.s   prefill_done
        move.w  ring_count,d0
        sub.w   margin,d0
        cmp.w   ready,d0
        ble.s   prefill_done
        bsr     load_frame
        tst.w   io_error
        bne.s   prefill_done
        bsr     advance_load
        addq.w  #1,ready
        bra.s   prefill
prefill_done:
        clr.l   -(sp)
        move.w  #32,-(sp)
        trap    #1
        addq.l  #6,sp
        move.l  d0,old_ssp
        move.w  #1,film_running
        cmp.w   #3,machine_ste
        bne.s   timing_known
        move.w  #1,screen_now
timing_known:
        move.w  sr,old_sr
        ; Rate: add 2 x pictures/s at each VBL, threshold = 2 x refresh rate of the screen.
        move.w  #100,rate_limit
        cmp.w   #2,machine_ste
        beq.s   screen_60
        btst    #1,$ffff820a.w
        bne.s   screen_known
screen_60:
        move.w  #120,rate_limit
screen_known:
        move.w  #50,rate_step
        cmp.w   #4,frame_ticks
        bne.s   rate_known
        move.w  #25,rate_step
rate_known:
        move.w  #$2700,sr
        move.l  $70.w,old_vbl
        move.l  $134.w,old_timera
        move.l  $120.w,old_timerb
        move.b  $fffffa1b.w,old_tbcr
        move.b  $fffffa21.w,old_tbdr
        clr.b   $fffffa1b.w
        move.l  #timer_b,$120.w
        move.l  $114.w,old_timerc
        move.l  $118.w,old_acia
        tst.l   band_palettes_offset
        beq.s   no_bands
        move.l  #timer_c_gentle,$114.w
        move.l  #shown_bands,band_base
        move.l  #acia_gentle,$118.w
        move.w  #-1,timer_b_calib       ; lines already counted
        move.l  #timer_b_bands,$120.w   ; screen_lines was measured by the C code: 200, or 400 modulo 256
        cmp.w   #160,screen_lines
        bhs.s   no_bands
        move.l  #timer_b_bands_doubled,$120.w
no_bands:
        tst.w   tt_banks
        beq.s   no_banks
        move.l  #timer_b_banks,$120.w
no_banks:
        movem.l $ffff8240.w,d0-d7
        movem.l d0-d7,old_palette
        lea     old_mfp,a0
        move.b  $fffffa07.w,(a0)+
        move.b  $fffffa13.w,(a0)+
        move.b  $fffffa17.w,(a0)+
        move.b  $fffffa19.w,(a0)+
        move.b  $fffffa1f.w,(a0)+
        lea     old_ym,a0
        moveq   #7,d0
        moveq   #3,d1
save_ym:
        move.b  d0,$ffff8800.w
        move.b  $ffff8800.w,(a0)+
        addq.b  #1,d0
        dbra    d1,save_ym
        move.b  old_ym,d0
        or.b    #$3f,d0
        move.b  #7,$ffff8800.w
        move.b  d0,$ffff8802.w
        move.l  #$08000000,$ffff8800.w
        move.l  #$09000000,$ffff8800.w
        move.l  #$0a000000,$ffff8800.w
        tst.w   audio_dma_active
        beq.s   setup_timer
        bsr     dma_save
setup_timer:
        clr.b   $fffffa19.w
        bclr    #5,$fffffa0b.w
        bclr    #5,$fffffa0f.w
        move.l  #timer_a,$134.w
        tst.w   audio_stream_mode
        beq.s   audio_handler_ready
        move.l  #timer_a_single,$134.w
audio_handler_ready:
        tst.w   audio_continuous
        beq.s   flow_handler_ready
        move.l  #timer_a_flow,$134.w
flow_handler_ready:
        move.l  #vbl,$70.w
        tst.w   audio_dma_active
        bne.s   audio_setup_done
        bset    #5,$fffffa07.w
        bset    #5,$fffffa13.w
        move.b  timer_divisor+1,$fffffa1f.w
        move.b  #1,$fffffa19.w
audio_setup_done:
        jsr     prepare_ym_levels
        move.l  first_ptr,d0
        move.l  d0,pending
        move.l  d0,cur_img
        move.l  d0,base_img
        move.l  d0,shown_image
        move.l  aud_base,pending_audio
        move.l  aud_base,cur_aud
        move.w  #1,pending_valid
        tst.w   start_paused
        beq.s   start_ok
        clr.w   pending_valid
        move.l  d0,pal_due
        move.l  #1,frames_shown
        move.w  #1,pause
start_ok:
        move.w  frame_ticks,ticks
        move.w  #$2300,sr

; Main loop: keep the ring full. The interrupts show the pictures and play the sound.
stream:
        clr.w   idle_vbls
        tst.l   remaining
        beq     drain
        tst.w   io_error
        bne     drain
        bsr     check_controls
        tst.w   abort
        bne     restore
        move.w  ring_count,d0
        sub.w   margin,d0
        sub.w   hold,d0
        cmp.w   ready,d0
        bge.s   stream_load
        stop    #$2300
        bra.s   stream
stream_load:
        bsr     load_frame
        tst.w   io_error
        bne     drain
        bsr     advance_load
        addq.w  #1,ready
        bra.s   stream

; Everything is read: let the last pictures play.
drain:
        move.w  #1,draining
drain_ready:
        tst.w   ready
        beq.s   drain_empty
        stop    #$2300
        bsr     check_controls
        tst.w   abort
        bne     restore
        bra.s   drain_ready
drain_empty:
        tst.w   audio_dma_active
        beq.s   drain_ym
        move.l  vbl_count,d0
        add.l   #100,d0
drain_dma:
        stop    #$2300
        bsr     check_controls
        tst.w   abort
        bne     restore
        cmp.l   vbl_count,d0
        bls     restore
        tst.w   ready
        bne.s   drain_dma
        tst.l   next_snd
        bne.s   drain_dma
        btst    #0,$ffff8901.w
        bne.s   drain_dma
        bra     restore
drain_ym:
        move.l  vbl_count,d0
        moveq   #0,d1
        move.w  frame_ticks,d1
        add.l   d1,d1
        add.l   d1,d0
wait_end:
        stop    #$2300
        bsr     check_controls
        tst.w   abort
        bne.s   restore
        cmp.l   vbl_count,d0
        bhi.s   wait_end

; Give the machine back exactly as we found it.
restore:
        move.w  #$2700,sr
        clr.b   $fffffa19.w
        tst.w   audio_dma_active
        beq.s   restore_timer
        bsr     dma_restore
restore_timer:
        bclr    #5,$fffffa0b.w
        bclr    #5,$fffffa0f.w
        bsr     count_audio
        bsr     count_flow
        move.l  old_vbl,$70.w
        move.l  old_timera,$134.w
        clr.b   $fffffa1b.w
        move.l  old_timerb,$120.w
        move.l  old_timerc,$114.w
        move.l  old_acia,$118.w
        move.b  old_tbdr,$fffffa21.w
        move.b  old_tbcr,$fffffa1b.w
        lea     old_mfp,a0
        move.b  (a0)+,$fffffa07.w
        move.b  (a0)+,$fffffa13.w
        move.b  (a0)+,$fffffa17.w
        move.b  (a0)+,d0
        move.b  (a0)+,$fffffa1f.w
        move.b  d0,$fffffa19.w
        lea     old_ym,a0
        moveq   #7,d0
        moveq   #3,d1
restore_ym:
        move.b  d0,$ffff8800.w
        move.b  (a0)+,$ffff8802.w
        addq.b  #1,d0
        dbra    d1,restore_ym
        movem.l old_palette,d0-d7
        movem.l d0-d7,$ffff8240.w
        move.w  old_sr,sr
        clr.w   film_running
        move.l  old_ssp,-(sp)
        move.w  #32,-(sp)
        trap    #1
        addq.l  #6,sp
        cmp.w   #3,machine_ste
        bne.s   screen_end
        pea     falcon_sound_off
        move.w  #38,-(sp)
        trap    #14
        addq.l  #6,sp
        bra.s   screen_end_done
screen_end:
        move.w  old_rez,-(sp)
        move.l  old_screen,-(sp)
        move.l  old_screen,-(sp)
        move.w  #5,-(sp)
        trap    #14
        lea     12(sp),sp
screen_end_done:
        move.w  ring_count,ring_info
        bsr     free_ring
        jsr     film_end
        moveq   #0,d0
        move.w  abort,d0
        bra.s   url_return
close_fail:
        bsr     free_ring
        jsr     film_end
        moveq   #-1,d0
url_return:
        move.l  url_sp,sp
        movem.l (sp)+,d2-d7/a2-a6
        rts
        .globl  rescue

; Short version of "restore", called by the crash handler.
rescue:
        move.w  #$2700,sr
        movem.l d2-d7/a2-a6,-(sp)
        clr.b   $fffffa19.w
        clr.b   $fffffa1b.w
        tst.w   audio_dma_active
        beq.s   rescue_ym
        bsr     dma_restore
rescue_ym:
        move.l  old_vbl,$70.w
        move.l  old_timera,$134.w
        move.l  old_timerb,$120.w
        move.l  old_timerc,$114.w
        move.l  old_acia,$118.w
        lea     old_mfp,a0
        move.b  (a0)+,$fffffa07.w
        move.b  (a0)+,$fffffa13.w
        movem.l old_palette,d0-d7
        movem.l d0-d7,$ffff8240.w
        movem.l (sp)+,d2-d7/a2-a6
        rts

; Keyboard, mouse and bar: C code, called at each turn of the main loop.
; While paused we stay here, still filling the ring when a picture has been stepped.
check_controls:
        movem.l d0-d7/a0-a6,-(sp)
controls:
        clr.w   idle_vbls
        jsr     film_controls
        tst.w   abort
        bne.s   controls_end
        tst.w   pause
        beq.s   controls_end
        tst.l   remaining
        beq.s   controls_wait
        tst.w   io_error
        bne.s   controls_wait
        tst.w   draining
        bne.s   controls_wait
        move.w  ring_count,d0
        sub.w   margin,d0
        cmp.w   ready,d0
        ble.s   controls_wait
        bsr     load_frame
        tst.w   io_error
        bne.s   controls
        bsr     advance_load
        addq.w  #1,ready
        bra.s   controls
controls_wait:
        stop    #$2300
        bra.s   controls
controls_end:
        movem.l (sp)+,d0-d7/a0-a6
        rts

; --- called from C ---
pause_on:
        movem.l d0-d2/a0-a1,-(sp)
        move.w  sr,-(sp)
        move.w  #$2700,sr
        tst.w   pause
        bne.s   pause_already
        move.w  #1,pause
        tst.w   audio_dma_active
        beq.s   pause_ym
        clr.b   $ffff8901.w
        tst.l   next_snd
        beq.s   pause_image
        move.l  next_img,rd_ptr         ; the next block goes back to the ring
        move.l  next_snd,rd_aud
        addq.w  #1,ready
        clr.l   next_snd
        bra.s   pause_image
pause_ym:
        move.l  audio_end,audio_cursor
pause_image:
        clr.w   hold
        clr.l   pal_due
        tst.w   pending_valid
        beq.s   pause_already
        clr.w   pending_valid
        addq.l  #1,frames_shown
        move.l  pending,pal_due
pause_already:
        move.w  (sp)+,sr
        movem.l (sp)+,d0-d2/a0-a1
        rts

pause_off:
        move.w  sr,-(sp)
        move.w  #$2700,sr
        tst.w   pause
        beq.s   resume_done
        clr.w   pause
        clr.l   last_pos
        clr.l   next_snd
        clr.w   dma_started
        clr.w   pending_valid
        clr.w   rate_acc
        cmp.w   #2,draining
        bne.s   resume_dma
        move.w  #1,draining
resume_dma:
        move.l  cur_img,pending
        move.l  cur_aud,pending_audio
resume_done:
        move.w  (sp)+,sr
        rts

; Next / previous picture while paused. D0 = 0 if there is none.
step_forward:
        move.w  sr,-(sp)
        move.w  #$2700,sr
        moveq   #0,d0
        tst.w   ready
        beq.s   step_forward_end
        move.l  rd_ptr,cur_img
        move.l  rd_aud,cur_aud
        bsr     advance_read
        addq.l  #1,frames_shown
        moveq   #1,d0
step_forward_end:
        move.w  (sp)+,sr
        rts

step_back:
        move.l  d2,-(sp)
        move.w  sr,-(sp)
        move.w  #$2700,sr
        moveq   #0,d0
        cmp.l   #2,frames_shown
        blo.s   step_back_end
        move.w  ring_count,d1
        sub.w   ready,d1
        subq.w  #1,d1
        ble.s   step_back_end
        move.l  cur_img,d1
        move.l  d1,rd_ptr
        move.l  cur_aud,d2
        move.l  d2,rd_aud
        addq.w  #1,ready
        cmp.l   ring_base,d1
        bne.s   step_back_ok
        move.l  ring_end,d1
        moveq   #0,d2
        move.w  ring_count,d2
        lsl.l   #8,d2
        lsl.l   #5,d2
        add.l   aud_base,d2
step_back_ok:
        sub.l   slot_size,d1
        move.l  d1,cur_img
        sub.l   #8192,d2
        move.l  d2,cur_aud
        subq.l  #1,frames_shown
        moveq   #1,d0
step_back_end:
        move.w  (sp)+,sr
        move.l  (sp)+,d2
        rts

; Mouse packet from the keyboard processor, in A0. Runs under interrupt.
mouse_vector:
        move.w  d0,-(sp)
        move.b  (a0),d0
        and.w   #3,d0
        move.w  d0,mouse_buttons
        move.b  1(a0),d0
        ext.w   d0
        add.w   d0,mouse_dx
        move.b  2(a0),d0
        ext.w   d0
        add.w   d0,mouse_dy
        move.w  (sp)+,d0
        rts

; With one palette per band, the Timer B must never wait: the other interrupts run at a lower level.
timer_c_gentle:
        move.w  #$2500,sr
        move.l  old_timerc,-(sp)
        rts
acia_gentle:
        move.w  #$2500,sr
        move.l  old_acia,-(sp)
        rts

; One palette per band of 16 lines. The interrupt comes one line early: the colours are made ready, then we wait
; for the end of the line and set them while the beam is in the border.
timer_b_bands:
        movem.l d0-d7/a0,-(sp)
        move.l  band_ptr,a0
        subq.w  #1,band_left
        cmp.w   #2,band_left            ; line 160: the control bar, if it is shown
        bne.s   bands_film
        tst.w   shown_bar
        beq.s   bands_film
        lea     bar_palette,a0
        clr.w   band_left
bands_film:
        movem.l (a0)+,d0-d7
        move.l  a0,band_ptr
        lea     $fffffa21.w,a0
        tst.b   $fffffa1b.w             ; counter stopped by the VBL at the same moment: waiting here would be forever
        beq     timer_b_lost
bands_wait:
        btst    #4,(a0)
        bne.s   bands_wait
        movem.l d0-d7,$ffff8240.w
bands_go:
        tst.w   band_left
        bgt.s   bands_more
        clr.b   $fffffa1b.w
bands_more:
        tst.w   timer_b_measured
        beq.s   bands_end
        cmp.w   #9,band_left
        bne.s   bands_end
        bsr     measure_screen
bands_end:
        bclr    #0,$fffffa0f.w
        movem.l (sp)+,d0-d7/a0
        rte

; TT: the palettes of all the bands are already in the 16 colour banks, changing the bank is enough.
timer_b_banks:
        movem.l d0-d7/a0,-(sp)
        subq.w  #1,band_left
        moveq   #12,d2
        sub.w   band_left,d2
        cmp.w   #2,band_left
        bne.s   banks_film
        tst.w   shown_bar
        beq.s   banks_film
        moveq   #13,d2
        clr.w   band_left
banks_film:
        lea     $fffffa21.w,a0
        tst.b   $fffffa1b.w             ; counter stopped by the VBL at the same moment: waiting here would be forever
        beq     timer_b_lost
banks_wait:
        btst    #4,(a0)
        bne.s   banks_wait
        move.b  $ffff8209.w,d4          ; (dummy read: the bank must change while the beam is in the border)
        move.b  d2,$ffff8263.w
        bra     bands_go

; Same as timer_b_bands when the screen doubles the lines.
timer_b_bands_doubled:
        movem.l d0-d7/a0,-(sp)
        move.l  band_ptr,a0
        subq.w  #1,band_left
        cmp.w   #2,band_left
        bne.s   doubled_film
        tst.w   shown_bar
        beq.s   doubled_film
        lea     bar_palette,a0
        clr.w   band_left
doubled_film:
        movem.l (a0)+,d0-d7
        move.l  a0,band_ptr
        lea     $fffffa21.w,a0
        tst.b   $fffffa1b.w             ; counter stopped by the VBL at the same moment: waiting here would be forever
        beq     timer_b_lost
doubled_wait:
        btst    #5,(a0)
        bne.s   doubled_wait
        movem.l d0-d7,$ffff8240.w
        bra.s   bands_go

; The counter was stopped before we could wait for the line: skip this change.
timer_b_lost:
        addq.w  #1,timer_b_lost_count
        bclr    #0,$fffffa0f.w
        movem.l (sp)+,d0-d7/a0
        rte

; 16 colours for the whole picture: only the palette of the bar changes, from line 160 (twice 160 if the lines are doubled).
timer_b:
        tst.w   timer_b_measured
        bne.s   timer_b_measure
        move.b  #200,$fffffa21.w        ; value for the next turn
        subq.w  #1,timer_b_stage
        bne.s   timer_b_end
        movem.l d0-d7,-(sp)
        move.w  #$2500,sr               ; the sound (timer A) may come in, the mouse may not
        move.b  timer_b_left,d0         ; we were called a few lines early: wait for the right one
        move.w  #2000,d1
timer_b_wait:
        cmp.b   $fffffa21.w,d0
        dbhs    d1,timer_b_wait
        clr.b   $fffffa1b.w
        tst.w   shown_bar               ; no bar in this picture: keep the colours of the film
        beq.s   timer_b_none
        movem.l bar_palette,d0-d7
        movem.l d0-d7,$ffff8240.w
timer_b_none:
        movem.l (sp)+,d0-d7
timer_b_end:
        bclr    #0,$fffffa0f.w
        rte

; Is a screen address written during the VBL used at once (screen_now = 1) or at the next VBL (2)?
; It depends on the machine. We look where the beam reads, shortly after the change.
timer_b_measure:
        clr.b   $fffffa1b.w
        bsr.s   measure_screen
        bclr    #0,$fffffa0f.w
        rte
measure_screen:
        clr.w   timer_b_measured
        movem.l d0-d1,-(sp)
        moveq   #0,d0
        move.b  $ffff8205.w,d0
        swap    d0
        move.b  $ffff8207.w,d0
        lsl.w   #8,d0
        move.b  $ffff8209.w,d0
        sub.l   base_img,d0
        moveq   #2,d1                   ; 2 = measured: next VBL
        cmp.l   #32256,d0
        bhs.s   measure_skip
        moveq   #1,d1
measure_skip:
        cmp.w   #3,machine_ste          ; Falcon: always at once, checked on the real machine
        bne.s   measure_store
        moveq   #1,d1
measure_store:
        move.w  d1,screen_now
        movem.l (sp)+,d0-d1
        rts

; A0 = picture which is now on screen: set its colours, corrected by the picture settings. Keeps A0.
image_visible:
        movem.l d0-d2/a0-a3,-(sp)
        move.l  a0,shown_image
        tst.w   is_256
        beq.s   image_16
        move.l  a0,-(sp)
        jsr     show_palette_256
        addq.l  #4,sp
        bra     image_end
image_16:
        lea     32000(a0),a1
        lea     colour_table,a2
        lea     shown_palette,a3
        moveq   #15,d1
image_set_palette:
        move.w  (a1)+,d0
        and.w   #$fff,d0
        add.w   d0,d0
        move.w  (a2,d0.w),(a3)+
        dbra    d1,image_set_palette
        movem.l shown_palette,d0-d2/a0-a3
        movem.l d0-d2/a0-a3,$ffff8240.w
        move.l  shown_palette+28,$ffff825c.w
        move.l  band_palettes_offset,d0
        beq.s   image_end
        move.l  shown_image,a1
        lea     32(a1,d0.l),a1          ; bands 1 to 12
        move.l  a1,band_base
        tst.w   colours_direct          ; the server already applied the settings: nothing to correct
        bne.s   image_end
        move.l  #shown_bands,band_base
        lea     colour_table,a2
        lea     shown_bands,a3
        moveq   #95,d1
image_bands:
        move.w  (a1)+,d0
        and.w   #$fff,d0
        add.w   d0,d0
        move.w  (a2,d0.w),(a3)+
        move.w  (a1)+,d0
        and.w   #$fff,d0
        add.w   d0,d0
        move.w  (a2,d0.w),(a3)+
        dbra    d1,image_bands
image_end:
        clr.w   shown_bar
        tst.l   band_palettes_offset    ; bands already started in this VBL: they must take the new colours
        beq.s   image_end_2
        cmp.w   #12,band_left
        bne.s   image_end_2
        move.l  band_base,band_ptr
        tst.w   tt_banks
        beq.s   image_end_2
        bsr     fill_banks
image_end_2:
        move.w  bar_on,bar_update
        movem.l (sp)+,d0-d2/a0-a3
        rts

; At each VBL: measures first (number of lines, screen address), then the colours of a new picture, then the bar,
; copied into the picture on screen.
bar_vbl:
        tst.w   timer_b_calib
        beq.s   calib_start
        bmi.s   calib_done
        moveq   #0,d0
        sub.b   $fffffa21.w,d0          ; lines counted during one VBL, modulo 256
        clr.b   $fffffa1b.w
        move.w  d0,screen_lines
        move.w  #-1,timer_b_calib
        bra.s   calib_done
calib_start:
        cmp.l   #4,vbl_count            ; the first VBLs may be served late
        blo     calib_later
        clr.b   $fffffa1b.w
        clr.b   $fffffa21.w
        move.b  #8,$fffffa1b.w
        move.w  #1,timer_b_calib
calib_later:
        rts
calib_done:
        tst.w   screen_now
        bne.s   measure_done
        tst.w   new_base
        beq.s   measure_done
        move.w  #1,timer_b_measured
        clr.w   new_base
        tst.l   band_palettes_offset    ; with bands: measured on the way, without an interrupt of its own
        bne     measure_done
        clr.b   $fffffa1b.w
        move.b  #60,$fffffa21.w
        bclr    #0,$fffffa0f.w
        bclr    #0,$fffffa0b.w
        bset    #0,$fffffa07.w
        bset    #0,$fffffa13.w
        move.b  #8,$fffffa1b.w
        clr.w   new_base
        rts
measure_done:
        clr.w   new_base
        cmp.w   #1,screen_now
        bne.s   palette_wait
        tst.w   pause
        bne.s   palette_pause
        tst.w   pending_valid
        beq.s   palette_wait
        tst.w   audio_dma_active        ; the YM starts its block when the picture is noted: no change there
        beq.s   palette_wait
        clr.w   pending_valid
        addq.l  #1,frames_shown
        move.l  a0,-(sp)
        move.l  pending,a0
        bsr     image_visible
        move.l  (sp)+,a0
        bra.s   palette_wait
palette_pause:
        move.l  pal_due,d0
        beq.s   palette_wait
        clr.l   pal_due
        move.l  a0,-(sp)
        move.l  d0,a0
        bsr     image_visible
        move.l  (sp)+,a0
palette_wait:
        tst.w   bar_update
        beq.s   bar_copied
        clr.w   bar_update
        tst.w   bar_on
        beq.s   bar_copied
        move.w  #1,shown_bar
        movem.l d0-d7/a0-a6,-(sp)
        move.l  bar_ready,a0
        move.l  shown_image,a1
        add.l   bar_offset,a1
        move.w  bar_blocks,-(sp)        ; blocks of 32 bytes
bar_copy:
        movem.l (a0)+,d0-d7
        movem.l d0-d7,(a1)
        lea     32(a1),a1
        subq.w  #1,(sp)
        bne.s   bar_copy
        addq.l  #2,sp
        movem.l (sp)+,d0-d7/a0-a6
bar_copied:
        rts

; Reads the next picture and prepares its sound.
load_frame:
        move.l  load_ptr,a0
        bsr     read_block
        cmp.l   slot_size,d0
        beq.s   read_ok
        move.w  #1,io_error
read_ok:
        tst.w   io_error
        bne     no_expand
        move.l  load_ptr,a0
        tst.w   native_pcm
        bne     load_native
        move.w  32760(a0),d2
        beq.s   invalid_audio
        cmp.w   #656,d2
        bhi.s   invalid_audio
        move.l  load_audio,a1
        tst.w   audio_dma_active
        bne     expand_dma
        move.w  d2,8188(a1)
        lea     32032(a0),a0
        lea     ym_lut,a2
        subq.w  #1,d2
        tst.w   audio_stream_mode
        bne.s   expand_single
expand_audio:
        moveq   #0,d0
        move.b  (a0)+,d0
        move.w  d0,d1
        add.w   d0,d0
        add.w   d1,d0
        lsl.w   #2,d0
        lea     (a2,d0.w),a3
        move.l  (a3)+,(a1)+
        move.l  (a3)+,(a1)+
        move.l  (a3)+,(a1)+
        dbra    d2,expand_audio
        bra     no_expand
expand_single:
        moveq   #0,d0
        move.b  (a0)+,d0
        cmp.b   #48,d0
        bhs.s   invalid_audio
        move.w  d0,d1
        add.w   d0,d0
        add.w   d1,d0
        lsl.w   #2,d0
        move.l  (a2,d0.w),(a1)+
        dbra    d2,expand_single
        bra     no_expand
invalid_audio:
        move.w  #1,io_error
        bra     no_expand

; Older formats on a DMA machine: the sound is converted to 12517 Hz with linear interpolation.
expand_dma:
        move.w  #500,d6
        move.w  #17,d0
        cmp.w   #4,frame_ticks
        bne.s   dma_length
        move.w  #1000,d6
        moveq   #34,d0
dma_length:
        add.w   d0,dma_fraction
        cmp.w   #50,dma_fraction
        blo.s   dma_length_ready
        sub.w   #50,dma_fraction
        addq.w  #2,d6
dma_length_ready:
        move.w  d6,8188(a1)
        lea     32032(a0),a0
        moveq   #0,d5
        move.w  d2,d5
        subq.w  #1,d5
        swap    d5
        move.w  d6,d4
        subq.w  #1,d4
        divu    d4,d5
        and.l   #$ffff,d5
        moveq   #0,d3
        move.w  d6,d7
        subq.w  #1,d7
dma_resample:
        move.l  d3,d0
        swap    d0
        moveq   #0,d1
        move.b  (a0,d0.w),d1
        moveq   #0,d4
        move.b  1(a0,d0.w),d4
        sub.w   d1,d4
        move.w  d3,d0
        lsr.w   #1,d0
        muls    d0,d4
        asr.l   #8,d4
        asr.l   #7,d4
        add.w   d4,d1
        eor.b   #$80,d1
        move.b  d1,(a1)+
        add.l   d5,d3
        dbra    d7,dma_resample
no_expand:
        subq.l  #1,remaining
        rts

; STFVID4: number of sound bytes, then signed 25033 Hz samples. Ready for the DMA.
load_native:
        move.l  load_audio,a1
        add.l   sound_offset,a0
        moveq   #0,d2
        move.w  (a0)+,d2
        beq     invalid_audio
        cmp.w   #2008,d2
        bhi     invalid_audio
        tst.w   audio_dma_active
        beq.s   native_ym
        move.w  d2,8188(a1)
        addq.w  #3,d2
        lsr.w   #2,d2
        subq.w  #1,d2
native_copy:
        move.l  (a0)+,(a1)+
        dbra    d2,native_copy
        bra     no_expand

; No DMA sound: one sample out of two or three, played by the YM2149 through the table sent by the server.
native_ym:
        move.w  #491,d6
        move.w  #52,d0
        cmp.w   #4,frame_ticks
        bne.s   native_length
        move.w  #655,d6
        moveq   #36,d0
native_length:
        add.w   d0,ym_fraction
        cmp.w   #100,ym_fraction
        blo.s   native_length_ok
        sub.w   #100,ym_fraction
        addq.w  #1,d6
native_length_ok:
        move.w  d6,8188(a1)
        move.l  d2,d5
        divu    d6,d5
        move.l  d5,d4                   ; remainder in the high word
        clr.w   d4
        divu    d6,d4
        swap    d5
        move.w  d4,d5                   ; 16.16 step
        moveq   #0,d3
        lea     ym_lut,a2
        subq.w  #1,d6
native_expand:
        move.l  d3,d0
        swap    d0
        moveq   #0,d1
        move.b  (a0,d0.w),d1
        eor.b   #$80,d1
        move.w  d1,d0
        add.w   d1,d1
        add.w   d0,d1
        lsl.w   #2,d1
        lea     (a2,d1.w),a3
        move.l  (a3)+,(a1)+
        move.l  (a3)+,(a1)+
        move.l  (a3)+,(a1)+
        add.l   d5,d3
        dbra    d6,native_expand
        bra     no_expand
advance_load:
        move.l  load_ptr,d0
        add.l   slot_size,d0
        add.l   #8192,load_audio
        cmp.l   ring_end,d0
        blo.s   advance_load_ok
        move.l  ring_base,d0
        move.l  aud_base,load_audio
advance_load_ok:
        move.l  d0,load_ptr
        rts

; Called by the VBL: changes only D0.
advance_read:
        move.l  rd_ptr,d0
        add.l   slot_size,d0
        add.l   #8192,rd_aud
        cmp.l   ring_end,d0
        blo.s   advance_read_ok
        move.l  ring_base,d0
        move.l  aud_base,rd_aud
advance_read_ok:
        move.l  d0,rd_ptr
        subq.w  #1,ready
        tst.w   draining
        bne.s   advance_read_done
        move.w  ready,d0
        cmp.w   min_ready,d0
        bge.s   advance_read_done
        move.w  d0,min_ready
advance_read_done:
        rts

; Ring of pictures: all the free ST-RAM minus 64 KB, 40 pictures at most.
; If there is no room, the 3 pictures inside the program are used.
alloc_ring:
        move.w  #3,ring_count
        lea     buffers+255,a0
        move.l  a0,d0
        and.l   #$ffffff00,d0
        move.l  d0,ring_base
        move.l  #audio_buffers,aud_base
        move.l  #-1,-(sp)
        move.w  #$48,-(sp)
        trap    #1
        addq.l  #6,sp
        move.l  slot_size,d4
        add.l   #8192,d4
        lsr.l   #8,d4                   ; in blocks of 256
        sub.l   #65792,d0
        ble     ring_fixed
        cmp.l   #8000000,d0
        bls.s   ring_divide
        move.l  #8000000,d0
ring_divide:
        lsr.l   #8,d0
        divu    d4,d0
        and.l   #$ffff,d0
        cmp.w   #4,d0
        blo     ring_fixed
        cmp.w   ring_max,d0
        bls.s   ring_size
        move.w  ring_max,d0
ring_size:
        move.w  d0,d3
        mulu    d4,d0
        lsl.l   #8,d0
        add.l   #256,d0
        move.l  d0,-(sp)
        move.w  #$48,-(sp)
        trap    #1
        addq.l  #6,sp
        tst.l   d0
        ble.s   ring_fixed
        move.l  d0,alloc_ptr
        add.l   #255,d0
        and.l   #$ffffff00,d0
        move.l  d0,aud_base
        move.w  d3,ring_count
        moveq   #0,d1
        move.w  d3,d1
        moveq   #13,d2
        lsl.l   d2,d1
        add.l   d1,d0
        move.l  d0,ring_base
        bra.s   ring_ready
ring_fixed:                             ; not enough memory: 3 fixed pictures, impossible in 256 colours
        tst.w   is_256
        beq.s   ring_ready
        move.w  #1,io_error
ring_ready:
        move.w  #3,margin
        move.w  ring_count,d1
        cmp.w   #12,d1
        blo.s   margin_ok
        move.w  #6,margin
        cmp.w   #30,d1
        blo.s   margin_ok
        move.w  #14,margin
margin_ok:
        move.l  slot_size,d0
        lsr.l   #8,d0
        mulu    d1,d0
        lsl.l   #8,d0
        add.l   ring_base,d0
        move.l  d0,ring_end
        rts
free_ring:
        move.l  alloc_ptr,d0
        beq.s   free_done
        clr.l   alloc_ptr
        move.l  d0,-(sp)
        move.w  #$49,-(sp)
        trap    #1
        addq.l  #6,sp
free_done:
        rts
read_block:
        move.l  read_size,-(sp)
        move.l  a0,-(sp)
        jsr     read_image
        addq.l  #8,sp
        rts

; Vertical blank: palettes of this picture, then which picture comes next.
vbl:
        movem.l d0-d7/a0,-(sp)
        addq.w  #1,idle_vbls            ; the main loop clears it; too high: the program is stuck
        cmp.w   #3000,idle_vbls
        bhs     vbl_stuck
        tst.w   pending_valid           ; the picture set at the previous VBL is now on screen: its colours first
        beq.s   vbl_colours_ok
        tst.w   pause
        bne.s   vbl_colours_ok
        tst.w   audio_dma_active
        beq.s   vbl_colours_ok
        cmp.w   #1,screen_now           ; address used at once: the palette is set with it, below
        beq.s   vbl_colours_ok
        clr.w   band_left
        move.l  pending,a0
        bsr     image_visible
        clr.w   pending_valid
        addq.l  #1,frames_shown
vbl_colours_ok:
        tst.w   no_raster
        bne.s   bar_armed
        tst.l   band_palettes_offset
        beq.s   vbl_no_bands
        clr.b   $fffffa1b.w
        move.l  band_base,band_ptr
        move.w  #12,band_left
        moveq   #15,d0
        moveq   #16,d1
        cmp.w   #160,screen_lines
        bhs.s   vbl_bands
        moveq   #31,d0
        moveq   #32,d1
vbl_bands:
        move.b  d0,$fffffa21.w
        bclr    #0,$fffffa0f.w
        bclr    #0,$fffffa0b.w
        bset    #0,$fffffa07.w
        bset    #0,$fffffa13.w
        move.b  #8,$fffffa1b.w
        move.b  d1,$fffffa21.w
        tst.w   tt_banks
        beq.s   vbl_band_palette
        clr.b   $ffff8263.w             ; bank 0: the first band
vbl_band_palette:
        movem.l shown_palette,d0-d7
        movem.l d0-d7,$ffff8240.w
        tst.w   tt_banks
        beq     bar_armed
        bsr.s   fill_banks
        bra     bar_armed

; One minute without the main loop: note where, then leave cleanly.
vbl_stuck:
        clr.w   idle_vbls
        lea     36(sp),a0               ; SR and PC of the interrupted program
        move.l  #100,-(sp)
        move.l  a0,-(sp)
        jsr     crash_entry

; Bands 1 to 12 in banks 1 to 12, bar in bank 13. TT colours have their bits in natural order, STE ones have the lowest bit first.
fill_banks:
        move.l  a1,-(sp)
        move.l  band_base,a0
        lea     $ffff8420.w,a1
        moveq   #95,d2
        bsr.s   fill_words
        lea     bar_palette,a0
        moveq   #7,d2
        bsr.s   fill_words
        move.l  (sp)+,a1
        rts
fill_words:
        move.l  (a0)+,d0
        move.l  d0,d1
        and.l   #$07770777,d0
        add.l   d0,d0
        lsr.l   #3,d1
        and.l   #$01110111,d1
        or.l    d1,d0
        move.l  d0,(a1)+
        dbra    d2,fill_words
        rts
vbl_no_bands:
        tst.w   timer_b_calib
        bpl.s   bar_armed               ; measures of the beginning of the film: they use the counter
        tst.w   timer_b_measured
        bne.s   bar_armed
        clr.b   $fffffa1b.w
        move.w  bar_on,d0
        or.w    shown_bar,d0
        beq.s   bar_armed
        move.w  #1,timer_b_stage
        move.b  #192,timer_b_left       ; 152 + 8 = line 160
        moveq   #-104,d1                ; 152
        cmp.w   #160,screen_lines       ; 200 lines: 200. 400 lines: 400-256 = 144
        bhs.s   bar_arm
        move.w  #2,timer_b_stage
        move.b  #184,timer_b_left       ; 160 + 144 + 16 = line 320 (160 doubled)
        move.b  #160,d1
bar_arm:
        move.b  d1,$fffffa21.w
        bclr    #0,$fffffa0f.w
        bclr    #0,$fffffa0b.w
        bset    #0,$fffffa07.w
        bset    #0,$fffffa13.w
        move.b  #8,$fffffa1b.w
        move.b  #200,$fffffa21.w        ; next turn: one stage, counted from 200
        cmp.w   #2,timer_b_stage
        bne.s   bar_armed
        move.b  #144,$fffffa21.w
bar_armed:
        addq.l  #1,$466.w
        addq.l  #1,vbl_count
        tst.w   shown_bar               ; top of the picture: colours of the film
        beq.s   vbl_top
        tst.w   is_256
        bne.s   vbl_top
        movem.l shown_palette,d0-d7
        movem.l d0-d7,$ffff8240.w
vbl_top:
        tst.w   pause
        beq.s   vbl_playing
        move.l  pal_due,d0
        beq.s   vbl_pause_screen
        clr.l   pal_due
        move.l  d0,a0
        bsr     image_visible
vbl_pause_screen:
        move.l  cur_img,d0
        cmp.l   base_img,d0
        beq     no_commit
        move.l  d0,base_img
        move.l  d0,pal_due
        swap    d0
        move.b  d0,$ffff8201.w
        swap    d0
        lsr.w   #8,d0
        move.b  d0,$ffff8203.w
        bra     no_commit
vbl_playing:
        tst.w   audio_dma_active
        bne     vbl_dma
        tst.w   pending_valid
        beq     no_latch
        move.l  pending,a0
        bsr     image_visible
        move.w  #$2700,sr
        bsr     count_audio
        tst.w   audio_dma_active
        beq.s   latch_ym
        move.l  pending_audio,a0
        moveq   #0,d0
        move.w  8188(a0),d0
        add.l   d0,samples_played
        tst.w   dma_started
        bne.s   dma_latch_done
        bsr     dma_set_next
        move.b  #3,$ffff8901.w
        move.w  #1,dma_started
dma_latch_done:
        move.w  #$2400,sr
        bra     latch_complete
latch_ym:
        tst.w   audio_continuous
        beq.s   latch_ym_reset
        tst.w   audio_started
        bne     flow_phase
        move.w  #1,audio_started
latch_ym_reset:
        tst.w   audio_stream_mode
        beq.s   audio_frame_ready
        move.l  32744(a0),$ffff8800.w
        move.l  32748(a0),$ffff8800.w
        move.l  32752(a0),$ffff8800.w
audio_frame_ready:
        move.l  pending_audio,a0
        move.l  a0,audio_cursor
        move.l  a0,audio_start
        moveq   #0,d0
        move.w  8188(a0),d0
        mulu    audio_stride,d0
        add.l   a0,d0
        move.l  d0,audio_end
        move.w  #$2400,sr
        bra.s   latch_complete

; Keep every command. Small clock corrections keep the continuous sound within a few samples of the pictures,
; instead of dropping its end at each picture.
flow_phase:
        moveq   #0,d0
        move.w  timer_divisor,d0
        lsl.l   #8,d0
        move.l  audio_start,d1
        cmp.l   pending_audio,d1
        bne.s   flow_behind
        move.l  audio_cursor,d1
        sub.l   audio_start,d1
        add.l   d1,d0
        bra.s   flow_rate
flow_behind:
        tst.l   d1
        beq.s   flow_rate
        move.l  audio_end,d1
        sub.l   audio_cursor,d1
        sub.l   d1,d0
flow_rate:
        moveq   #0,d1
        move.w  timer_divisor,d1
        lsl.l   #8,d1
        add.l   #256,d1
        cmp.l   d1,d0
        ble.s   flow_min_rate
        move.l  d1,d0
flow_min_rate:
        sub.l   #512,d1
        cmp.l   d1,d0
        bge.s   flow_set_rate
        move.l  d1,d0
flow_set_rate:
        move.w  d0,timer_period
        move.w  #$2400,sr
latch_complete:
        clr.w   pending_valid
        addq.l  #1,frames_shown
no_latch:
        move.w  rate_step,d0
        add.w   d0,rate_acc
        move.w  rate_limit,d0
        cmp.w   rate_acc,d0
        bhi     no_commit
        tst.w   ready
        bne.s   commit_now
        move.w  d0,rate_acc             ; data late: try again at the next VBL
        tst.w   draining
        bne     no_commit
        addq.l  #1,replays
        bra     no_commit
commit_now:
        sub.w   d0,rate_acc
        move.l  rd_ptr,d0
        move.l  d0,pending
        move.l  d0,cur_img
        move.l  d0,base_img
        move.l  rd_aud,pending_audio
        move.l  rd_aud,cur_aud
        tst.w   audio_continuous
        beq.s   commit_screen
        move.l  pending_audio,audio_next
commit_screen:
        swap    d0
        move.b  d0,$ffff8201.w
        swap    d0
        lsr.w   #8,d0
        move.b  d0,$ffff8203.w
        move.w  #1,pending_valid
        bsr     advance_read
        bra.s   no_commit

; The DMA sound is the clock. Picture N is shown when its block of sound really starts: no drift and no jump,
; whatever the refresh rate of the screen.
vbl_dma:
        clr.w   hold
        tst.w   pending_valid
        beq.s   vd_shown
        move.l  pending,a0
        bsr     image_visible
        clr.w   pending_valid
        addq.l  #1,frames_shown
vd_shown:
        tst.w   dma_started
        bne.s   vd_run
        move.l  pending_audio,a0
        bsr     dma_set_next
        move.b  #3,$ffff8901.w
        move.w  #1,dma_started
        moveq   #0,d0
        move.w  8188(a0),d0
        add.l   d0,samples_played
        bra.s   no_commit
vd_run:
        tst.l   next_snd
        beq.s   vd_feed
vd_read:
        bsr     dma_position
        move.l  d0,d1
        bsr     dma_position
        cmp.l   d0,d1
        bne.s   vd_read
        sub.l   next_snd,d0
        bcs.s   no_commit
        cmp.l   #8192,d0
        bhs.s   no_commit
        move.l  next_snd,a0
        move.l  a0,next_snd_save
        move.l  d0,-(sp)
        moveq   #0,d0
        move.w  8188(a0),d0
        add.l   d0,samples_played
        move.l  (sp)+,d0
        clr.l   next_snd
        move.l  d0,-(sp)
        move.l  next_snd_save,d0
        add.l   d0,(sp)
        move.l  (sp)+,last_pos
        move.l  next_img,d0
        move.l  d0,pending
        move.l  d0,cur_img
        move.l  d0,base_img
        move.w  #1,new_base
        move.l  next_snd_save,cur_aud
        swap    d0
        move.b  d0,$ffff8201.w
        swap    d0
        lsr.w   #8,d0
        move.b  d0,$ffff8203.w
        move.w  #1,pending_valid
        ; The old picture stays on screen until the next VBL: its memory goes back to the
        ; loader only then (hold).
        move.w  #1,hold
vd_feed:
        bsr     dma_position
        move.l  d0,d1
        bsr     dma_position
        cmp.l   d0,d1
        bne.s   vd_feed
        cmp.l   last_pos,d0
        bcc.s   vd_no_replay
        tst.w   draining
        bne.s   vd_no_replay
        addq.l  #1,replays              ; the sound block started again from its beginning
vd_no_replay:
        move.l  d0,last_pos
        tst.w   ready
        beq.s   vd_last
        move.l  rd_aud,a0
        bsr     dma_set_next
        move.l  a0,next_snd
        move.l  rd_ptr,next_img
        bsr     advance_read
        bra     no_commit
vd_last:
        cmp.w   #1,draining
        bne.s   no_commit
        move.w  #2,draining
        move.b  #1,$ffff8901.w          ; last block: no more loop
no_commit:
        bsr     bar_vbl
        movem.l (sp)+,d0-d7/a0
        rte

; YM2149 sound: one sample = three volume registers.
timer_a:
        move.l  a0,-(sp)
        move.l  audio_cursor,a0
        cmpa.l  audio_end,a0
        bhs.s   audio_ack
        move.l  (a0)+,$ffff8800.w
        move.l  (a0)+,$ffff8800.w
        move.l  (a0)+,$ffff8800.w
        move.l  a0,audio_cursor
        bra.s   audio_ack

; STFVID2: one register per sample, which avoids the intermediate levels of three writes.
timer_a_single:
        move.l  a0,-(sp)
        move.l  audio_cursor,a0
        cmpa.l  audio_end,a0
        bhs.s   audio_ack
        move.l  (a0)+,$ffff8800.w
        move.l  a0,audio_cursor
audio_ack:
        bclr    #5,$fffffa0f.w
        move.l  (sp)+,a0
        rte

; STFVID3: changes buffer at the sample boundary. The encoder guarantees that a picture starts with the state the
; previous one ended with.
timer_a_flow:
        movem.l d0/a0,-(sp)
        move.l  audio_cursor,a0
        cmpa.l  audio_end,a0
        blo.s   flow_write
        bsr.s   count_flow
        move.l  audio_next,a0
        move.l  a0,d0
        beq.s   flow_ack
        clr.l   audio_next
        move.l  a0,audio_start
        moveq   #0,d0
        move.w  8188(a0),d0
        lsl.l   #2,d0
        add.l   a0,d0
        move.l  d0,audio_end
flow_write:
        move.l  (a0)+,$ffff8800.w
        move.l  a0,audio_cursor
        ; The fraction spreads tiny corrections over the samples, instead of
        ; alternating whole pictures with visibly different pitches.
        move.w  timer_period,d0
        add.b   d0,timer_fraction
        bcc.s   flow_reload
        add.w   #256,d0
flow_reload:
        lsr.w   #8,d0
        move.b  d0,$fffffa1f.w
flow_ack:
        bclr    #5,$fffffa0f.w
        movem.l (sp)+,d0/a0
        rte
count_flow:
        tst.w   audio_continuous
        beq.s   count_flow_done
        tst.l   audio_start
        beq.s   count_flow_done
        move.l  audio_cursor,d0
        sub.l   audio_start,d0
        lsr.l   #2,d0
        add.l   d0,samples_played
        clr.l   audio_start
count_flow_done:
        rts
count_audio:
        tst.w   audio_continuous
        bne.s   count_audio_done
        tst.w   audio_dma_active
        bne.s   count_audio_done
        move.l  audio_end,d0
        sub.l   audio_cursor,d0
        divu    audio_stride,d0
        and.l   #$ffff,d0
        add.l   d0,empty_ticks
        move.l  audio_cursor,d0
        sub.l   audio_start,d0
        divu    audio_stride,d0
        and.l   #$ffff,d0
        add.l   d0,samples_played
count_audio_done:
        rts

; Value of the _MCH cookie if the machine has DMA sound, else 0. Never touches STE registers on an ST.
detect_ste:
        moveq   #0,d0
        move.l  $5a0.w,a0
        move.l  a0,d1
        beq.s   detect_done
detect_cookie:
        move.l  (a0)+,d1
        beq.s   detect_done
        cmp.l   #$5f4d4348,d1
        beq.s   detect_machine
        addq.l  #4,a0
        bra.s   detect_cookie
detect_machine:
        move.l  (a0),d1
        swap    d1
        cmp.w   #1,d1                   ; 1 = STE and Mega STE, 2 = TT, 3 = Falcon: same DMA sound
        beq.s   detect_dma
        cmp.w   #2,d1
        beq.s   detect_dma
        cmp.w   #3,d1
        bne.s   detect_done
detect_dma:
        move.w  d1,d0
detect_done:
        rts

; Falcon: screen address of the first picture, or of the desktop.
falcon_sound_on:
        move.l  first_ptr,d0
        bra.s   falcon_sound_address
falcon_sound_off:
        move.l  old_screen,d0
falcon_sound_address:
        move.l  d0,d1
        swap    d1
        move.b  d1,$ffff8201.w
        move.l  d0,d1
        lsr.w   #8,d1
        move.b  d1,$ffff8203.w
        move.b  d0,$ffff820d.w
        rts

; Address being played by the DMA sound.
dma_position:
        moveq   #0,d0
        move.b  $ffff8909.w,d0
        swap    d0
        move.b  $ffff890b.w,d0
        lsl.w   #8,d0
        move.b  $ffff890d.w,d0
        rts
dma_save:
        lea     saved_dma,a0
        move.b  $ffff8901.w,(a0)+
        move.b  $ffff8903.w,(a0)+
        move.b  $ffff8905.w,(a0)+
        move.b  $ffff8907.w,(a0)+
        move.b  $ffff890f.w,(a0)+
        move.b  $ffff8911.w,(a0)+
        move.b  $ffff8913.w,(a0)+
        move.b  $ffff8921.w,(a0)+
        clr.b   $ffff8901.w
        move.b  #$81,$ffff8921.w
        tst.w   native_pcm
        beq.s   dma_saved
        move.b  #$82,$ffff8921.w
dma_saved:
        rts
dma_restore:
        clr.b   $ffff8901.w
        lea     saved_dma,a0
        move.b  (a0)+,d0
        move.b  (a0)+,$ffff8903.w
        move.b  (a0)+,$ffff8905.w
        move.b  (a0)+,$ffff8907.w
        move.b  (a0)+,$ffff890f.w
        move.b  (a0)+,$ffff8911.w
        move.b  (a0)+,$ffff8913.w
        move.b  (a0)+,$ffff8921.w
        move.b  d0,$ffff8901.w
        rts

; The DMA reads these registers when the current block ends: we only write the next block, and never stop it.
; A0 = sound block.
dma_set_next:
        move.l  a0,d0
        move.l  d0,d1
        swap    d1
        move.b  d1,$ffff8903.w
        move.l  d0,d1
        lsr.w   #8,d1
        move.b  d1,$ffff8905.w
        move.b  d0,$ffff8907.w
        moveq   #0,d1
        move.w  8188(a0),d1
        add.l   d1,d0
        move.l  d0,d1
        swap    d1
        move.b  d1,$ffff890f.w
        move.l  d0,d1
        lsr.w   #8,d1
        move.b  d1,$ffff8911.w
        move.b  d0,$ffff8913.w
        rts
        section data
        section bss
old_ssp: ds.l 1
old_sr: ds.w 1
old_rez: ds.w 1
old_screen: ds.l 1
old_vbl: ds.l 1
old_timera: ds.l 1
old_palette: ds.l 8
old_mfp: ds.b 5
old_ym: ds.b 4
        even
handle: ds.w 1
machine_ste: ds.w 1
saved_dma: ds.b 8
play_state_start:
remaining: ds.l 1
load_ptr: ds.l 1
first_ptr: ds.l 1
queued: ds.l 1
pending: ds.l 1
load_audio: ds.l 1
queued_audio: ds.l 1
pending_audio: ds.l 1
ready: ds.w 1
pending_valid: ds.w 1
ticks: ds.w 1
frame_ticks: ds.w 1
timer_divisor: ds.w 1
abort: ds.w 1
io_error: ds.w 1
audio_cursor: ds.l 1
audio_start: ds.l 1
audio_end: ds.l 1
audio_stride: ds.w 1
audio_stream_mode: ds.w 1
audio_continuous: ds.w 1
audio_started: ds.w 1
audio_next: ds.l 1
timer_period: ds.w 1
timer_fraction: ds.w 1
dma_started: ds.w 1
rate_step: ds.w 1
rate_acc: ds.w 1
rate_limit: ds.w 1
draining: ds.w 1
next_snd: ds.l 1
next_img: ds.l 1
next_snd_save: ds.l 1
last_pos: ds.l 1
read_size: ds.l 1
slot_size: ds.l 1
ring_base: ds.l 1
ring_end: ds.l 1
aud_base: ds.l 1
alloc_ptr: ds.l 1
rd_ptr: ds.l 1
rd_aud: ds.l 1
ring_count: ds.w 1
native_pcm: ds.w 1
pause: ds.w 1
cur_img: ds.l 1
cur_aud: ds.l 1
base_img: ds.l 1
pal_due: ds.l 1
shown_image: ds.l 1
shown_bar: ds.w 1
bar_update: ds.w 1
bar_on: ds.w 1
timer_b_stage: ds.w 1
ym_fraction: ds.w 1
hold: ds.w 1
dma_fraction: ds.w 1
stats:
frames_shown: ds.l 1
vbl_count: ds.l 1
samples_played: ds.l 1
empty_ticks: ds.l 1
        ds.w 1
audio_dma_active: ds.w 1
replays: ds.l 1
ring_info: ds.w 1
min_ready: ds.w 1
play_state_end:
url_sp: ds.l 1
margin: ds.w 1
no_raster: ds.w 1
start_paused: ds.w 1
old_timerb: ds.l 1
old_tbcr: ds.b 1
old_tbdr: ds.b 1
timer_b_calib: ds.w 1
timer_b_measured: ds.w 1
screen_now: ds.w 1
new_base: ds.w 1
screen_lines: ds.w 1
timer_b_lost_count: ds.w 1
tt_banks: ds.w 1
mouse_dx: ds.w 1
mouse_dy: ds.w 1
mouse_buttons: ds.w 1
shown_palette: ds.w 16
bar_palette: ds.w 16
colour_table: ds.w 4096
bar_image: ds.b 6432
bar_image_2: ds.b 6432
bar_ready: ds.l 1
timer_b_left: ds.w 1
old_timerc: ds.l 1
old_acia: ds.l 1
band_palettes_offset: ds.l 1
band_ptr: ds.l 1
band_left: ds.w 1
shown_bands: ds.w 192
sound_offset: ds.l 1
bar_offset: ds.l 1
bar_blocks: ds.w 1
film_rez: ds.w 1
is_256: ds.w 1
ring_max: ds.w 1
band_base: ds.l 1
idle_vbls: ds.w 1
film_running: ds.w 1
colours_direct: ds.w 1
ym_lut: ds.b 3072
header: ds.b 32768
buffers: ds.b 104960
audio_buffers: ds.b 24576
