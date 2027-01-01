| CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later
|
| Start of the program, and everything of the C part which has to be in assembly: TOS calls, fast copies, tiles in 256
| colours, transfers with the NetUSBee card, crash handler. 68000 code; the few 68030 instructions are written as words.

	.text
| Gives back the memory we do not need, sets our stack, runs main()
	.globl	_start
_start:
	move.l	4(%sp),%a5
	move.l	12(%a5),%d0
	add.l	20(%a5),%d0
	add.l	28(%a5),%d0
	add.l	#256,%d0
	lea	stack_top,%sp
	move.l	%d0,-(%sp)
	move.l	%a5,-(%sp)
	clr.w	-(%sp)
	move.w	#0x4A,-(%sp)
	trap	#1
	lea	12(%sp),%sp
	jsr	main
	clr.w	-(%sp)
	move.w	#0x4C,-(%sp)
	trap	#1
| s32 tos_call(int trap, const s16 *words, int count): puts the words on the stack, then trap #1, #13 or #14
	.globl	tos_call
tos_call:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	move.l	48(%sp),%d3
	move.l	52(%sp),%a3
	move.l	56(%sp),%d4
	move.l	%sp,%a6
	move.l	%d4,%d0
	add.l	%d0,%d0
	add.l	%d0,%a3
	bra.s	2f
1:	move.w	-(%a3),-(%sp)
2:	dbra	%d4,1b
	cmp.w	#1,%d3
	beq.s	3f
	cmp.w	#13,%d3
	beq.s	4f
	trap	#14
	bra.s	5f
3:	trap	#1
	bra.s	5f
4:	trap	#13
5:	move.l	%a6,%sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| void *system_fonts(void): Line-A call, address of the 8x8 system font
	.globl	system_fonts
system_fonts:			
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	.word	0xA000
	move.l	4(%a1),%d0
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	move.l	%d0,%a0
	rts

| copy_fast(destination, source, size): the size is a multiple of 32
	.globl	copy_fast
copy_fast:	
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	move.l	48(%sp),%a1
	move.l	52(%sp),%a0
	move.l	56(%sp),%d0
	move.l	%d0,-(%sp)
	divu	#240,%d0		| turns of 240 bytes, 48 at a time
	move.w	%d0,-(%sp)
	bra.s	2f
1:	movem.l	(%a0)+,%d0-%d7/%a2-%a5
	movem.l	%d0-%d7/%a2-%a5,(%a1)
	movem.l	(%a0)+,%d0-%d7/%a2-%a5
	movem.l	%d0-%d7/%a2-%a5,48(%a1)
	movem.l	(%a0)+,%d0-%d7/%a2-%a5
	movem.l	%d0-%d7/%a2-%a5,96(%a1)
	movem.l	(%a0)+,%d0-%d7/%a2-%a5
	movem.l	%d0-%d7/%a2-%a5,144(%a1)
	movem.l	(%a0)+,%d0-%d7/%a2-%a5
	movem.l	%d0-%d7/%a2-%a5,192(%a1)
	lea	240(%a1),%a1
2:	subq.w	#1,(%sp)
	bcc.s	1b
	addq.l	#2,%sp
	move.l	(%sp)+,%d0
	divu	#240,%d0
	swap	%d0
	lsr.w	#4,%d0
	bra.s	4f
3:	move.l	(%a0)+,(%a1)+
	move.l	(%a0)+,(%a1)+
	move.l	(%a0)+,(%a1)+
	move.l	(%a0)+,(%a1)+
4:	dbra	%d0,3b
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| copy_doubled(destination, source, lines): each line of 320 bytes is written twice (TT, 480 lines)
	.globl	copy_doubled
copy_doubled:	
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	move.l	48(%sp),%a1
	move.l	52(%sp),%a0
	move.l	56(%sp),%a5
	lea	320(%a1),%a2
1:	move.w	#9,%a4
2:	movem.l	(%a0)+,%d0-%d7
	movem.l	%d0-%d7,(%a1)
	movem.l	%d0-%d7,(%a2)
	lea	32(%a1),%a1
	lea	32(%a2),%a2
	subq.l	#1,%a4
	cmp.w	#-1,%a4
	bne.s	2b
	lea	320(%a1),%a1
	lea	320(%a2),%a2
	subq.l	#1,%a5
	cmp.w	#0,%a5
	bne.s	1b
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| draw_tiles_4(picture, map, data): 16 colours, writes the 16x8 tiles marked in the map
	.globl	draw_tiles_4
draw_tiles_4:	
	movem.l	%d2/%a2-%a3,-(%sp)
	move.l	16(%sp),%a0
	move.l	20(%sp),%a1
	move.l	24(%sp),%a2
	moveq	#24,%d2
1:	move.l	(%a1)+,%d0
	beq	4f
	move.l	%a0,%a3
2:	add.l	%d0,%d0
	bcc	3f
	.irp	offset,0,4,160,164,320,324,480,484,640,644,800,804,960,964,1120,1124
	move.l	(%a2)+,\offset(%a3)
	.endr
3:	lea	8(%a3),%a3
	tst.l	%d0
	bne	2b
4:	lea	1280(%a0),%a0
	dbra	%d2,1b
	movem.l	(%sp)+,%d2/%a2-%a3
	rts

| --- NetUSBee card. nic_read_bytes and nic_write_bytes come from ne_io.s of XNETFTP,
| (c) 2026 Haltero / Abstract, MIT licence: see licenses/XNETFTP-MIT.txt ---

| nic_read_bytes(destination, size): from the data register of the card
	.globl	nic_read_bytes
nic_read_bytes:	move.l	4(%sp),%a1
	move.l	8(%sp),%d0
	lea	0xFA2000,%a0
	move.l	%d0,%d1
	lsr.l	#4,%d1
	bra.s	2f
1:	.rept	16
	move.b	(%a0),(%a1)+
	.endr
2:	dbra	%d1,1b
	and.w	#15,%d0
	bra.s	4f
3:	move.b	(%a0),(%a1)+
4:	dbra	%d0,3b
	rts

| nic_write_bytes(source, size): the cartridge port is read-only, so the byte to write goes on the address bus
	.globl	nic_write_bytes
nic_write_bytes:
	move.l	4(%sp),%a1
	move.l	8(%sp),%d0
	lea	0xFB2000,%a0
	bra.s	2f
1:	moveq	#0,%d1
	move.b	(%a1)+,%d1
	add.w	%d1,%d1
	tst.b	0(%a0,%d1.w)
2:	dbra	%d0,1b
	rts

| nic_probe(): 0 if something answers at the address of the cartridge port, -1 after a bus error
	.globl	nic_probe
nic_probe:
	move.l	0x8.w,%a1
	move.l	%sp,%a0
	move.l	#8f,0x8.w
	moveq	#0,%d0
	tst.b	0xFA0000
	nop
	bra.s	9f
8:	move.l	%a0,%sp
	moveq	#-1,%d0
9:	move.l	%a1,0x8.w
	rts

| 68030: the registers of the card must not go through the data cache. Returns the old setting, for data_cache_back()
	.globl	data_cache_off
data_cache_off:
	moveq	#0,%d0
	cmp.l	#30,cpu_type
	blt.s	1f
	.word	0x4e7a,0x0002		| movec cacr,d0
	move.l	%d0,%d1
	and.l	#0xFFFFFEFF,%d1
	or.w	#0x0800,%d1
	.word	0x4e7b,0x1002		| movec d1,cacr
1:	rts
	.globl	data_cache_back
data_cache_back:
	cmp.l	#30,cpu_type
	blt.s	1f
	move.l	4(%sp),%d0
	or.w	#0x0800,%d0
	.word	0x4e7b,0x0002
1:	rts
| copy_bytes(destination, source, size): any address, 65535 bytes at most
	.globl	copy_bytes
copy_bytes:	move.l	4(%sp),%a1
	move.l	8(%sp),%a0
	move.l	12(%sp),%d0
	bra.s	2f
1:	move.b	(%a0)+,(%a1)+
2:	dbra	%d0,1b
	rts

| Empties both caches of the 68030, after a DMA transfer
	.globl	flush_cache_030
flush_cache_030:
	.word	0x4e7a,0x0002
	or.w	#0x0808,%d0
	.word	0x4e7b,0x0002
	rts

| Signed division and remainders for gcc: the ones of its library contain a 68020 instruction (bsr.l)
	.globl	__divsi3
__divsi3:
	move.l	%d2,-(%sp)
	moveq	#0,%d2
	move.l	12(%sp),%d1
	bpl.s	1f
	neg.l	%d1
	addq.w	#1,%d2
1:	move.l	8(%sp),%d0
	bpl.s	2f
	neg.l	%d0
	addq.w	#1,%d2
2:	move.l	%d1,-(%sp)
	move.l	%d0,-(%sp)
	jsr	__udivsi3
	addq.l	#8,%sp
	btst	#0,%d2
	beq.s	3f
	neg.l	%d0
3:	move.l	(%sp)+,%d2
	rts

	.globl	__modsi3
__modsi3:
	move.l	8(%sp),-(%sp)
	move.l	8(%sp),-(%sp)
	jsr	__divsi3
	addq.l	#8,%sp
	move.l	8(%sp),-(%sp)
	move.l	%d0,-(%sp)
	jsr	__mulsi3
	addq.l	#8,%sp
	move.l	4(%sp),%d1
	sub.l	%d0,%d1
	move.l	%d1,%d0
	rts

	.globl	__umodsi3
__umodsi3:
	move.l	8(%sp),-(%sp)
	move.l	8(%sp),-(%sp)
	jsr	__udivsi3
	addq.l	#8,%sp
	move.l	8(%sp),-(%sp)
	move.l	%d0,-(%sp)
	jsr	__mulsi3
	addq.l	#8,%sp
	move.l	4(%sp),%d1
	sub.l	%d0,%d1
	move.l	%d1,%d0
	rts

| --- Tiles of 16x8 pixels in 256 colours, written straight into the picture ---
| routine(picture, map, rows, data) -> data which follows
	.bss
	.even
	.globl	family_ptr
family_ptr:	.space 4
	.text
	.even
| Upper 4 planes of a tile, for each of the 16 families of colours
family_planes:
	.long	0x00000000,0x00000000
	.long	0xFFFF0000,0x00000000
	.long	0x0000FFFF,0x00000000
	.long	0xFFFFFFFF,0x00000000
	.long	0x00000000,0xFFFF0000
	.long	0xFFFF0000,0xFFFF0000
	.long	0x0000FFFF,0xFFFF0000
	.long	0xFFFFFFFF,0xFFFF0000
	.long	0x00000000,0x0000FFFF
	.long	0xFFFF0000,0x0000FFFF
	.long	0x0000FFFF,0x0000FFFF
	.long	0xFFFFFFFF,0x0000FFFF
	.long	0x00000000,0xFFFFFFFF
	.long	0xFFFF0000,0xFFFFFFFF
	.long	0x0000FFFF,0xFFFFFFFF
	.long	0xFFFFFFFF,0xFFFFFFFF
| One long word of a tile goes to 1, 2 or 4 lines of the picture, 320 bytes apart.
	.macro	PUT_LONG source, offset, lines
	.if	\lines == 1
	move.l	\source,\offset(%a3)
	.else
	move.l	\source,%d1
	PUT_COPIES %d1,\offset,\lines
	.endif
	.endm
	.macro	PUT_COPIES register, offset, lines
	move.l	\register,\offset(%a3)
	.if	\lines > 1
	move.l	\register,\offset+320(%a3)
	.endif
	.if	\lines > 2
	move.l	\register,\offset+640(%a3)
	move.l	\register,\offset+960(%a3)
	.endif
	.endm

| One tile routine.
|   rows    lines of 16 pixels in the data of a tile: 8, or 4 for a half tile
|   lines   lines of the picture made from each of them
|   source  8: 8 planes in the data; 4: 4 planes, the other 4 come from the family number; 0: copy from another picture
	.macro	TILE_ROUTINE name, rows, lines, source
	.globl	\name
\name:
	movem.l	%d2-%d5/%a2-%a5,-(%sp)
	move.l	36(%sp),%a0		| picture
	move.l	40(%sp),%a1		| map: one long word per row of tiles
	move.l	44(%sp),%d2		| rows of tiles
	move.l	48(%sp),%a2		| data
	.if	\source == 4
	move.l	family_ptr,%a4
	lea	family_planes,%a5
	.endif
	subq.w	#1,%d2
1:	move.l	(%a1)+,%d0		| next row; nothing to do if it is empty
	beq	4f
	move.l	%a0,%a3
	.if	\source == 0
	move.l	%a2,%a4
	.endif
2:	add.l	%d0,%d0			| one bit per tile, from left to right
	bcc	3f
	.if	\source == 4
	moveq	#0,%d1
	move.b	(%a4)+,%d1
	lsl.w	#3,%d1
	movem.l	0(%a5,%d1.w),%d3-%d4
	.endif
	.set	line,0
	.rept	\rows
	.if	\source == 4
	PUT_LONG (%a2)+,line*320,\lines
	PUT_LONG (%a2)+,line*320+4,\lines
	PUT_COPIES %d3,line*320+8,\lines
	PUT_COPIES %d4,line*320+12,\lines
	.elseif	\source == 8
	PUT_LONG (%a2)+,line*320,\lines
	PUT_LONG (%a2)+,line*320+4,\lines
	PUT_LONG (%a2)+,line*320+8,\lines
	PUT_LONG (%a2)+,line*320+12,\lines
	.else
	.irp	column,0,4,8,12
	move.l	line*320+\column(%a4),%d1
	PUT_COPIES %d1,line*320+\column,\lines
	.endr
	.endif
	.set	line,line+\lines
	.endr
3:	lea	16(%a3),%a3
	.if	\source == 0
	lea	16(%a4),%a4
	.endif
	tst.l	%d0
	bne	2b
4:	lea	\rows*\lines*320(%a0),%a0
	.if	\source == 0
	lea	\rows*\lines*320(%a2),%a2
	.endif
	dbra	%d2,1b
	.if	\source == 4
	move.l	%a4,family_ptr
	.endif
	move.l	%a2,%d0			| returned both ways: gcc expects a pointer in a0
	move.l	%a2,%a0
	movem.l	(%sp)+,%d2-%d5/%a2-%a5
	rts
	.endm

	TILE_ROUTINE tiles_full_8, 8, 1, 8
	TILE_ROUTINE tiles_full_8_twice, 8, 2, 8
	TILE_ROUTINE tiles_half_8, 4, 2, 8
	TILE_ROUTINE tiles_half_8_twice, 4, 4, 8
	TILE_ROUTINE tiles_full_4, 8, 1, 4
	TILE_ROUTINE tiles_full_4_twice, 8, 2, 4
	TILE_ROUTINE tiles_half_4, 4, 2, 4
	TILE_ROUTINE tiles_half_4_twice, 4, 4, 4
	TILE_ROUTINE tiles_copy, 8, 1, 0
	TILE_ROUTINE tiles_copy_twice, 8, 2, 0

| Exceptions 2 to 11: the vectors point to these entries of 6 bytes, the address pushed by bsr tells which one it was.
| Then crash_entry(frame, number), and back to user mode on an empty stack, in crash_report().
	.globl	crash_vectors, back_to_user
crash_vectors:	
	.rept	10
	bsr.w	9f
	.word	0
	.endr
9:	move.w	#0x2700,%sr
	move.l	(%sp)+,%d0
	sub.l	#crash_vectors,%d0
	divu	#6,%d0
	addq.w	#2,%d0
	ext.l	%d0
	move.l	%sp,%a0
	move.l	%d0,-(%sp)
	move.l	%a0,-(%sp)
	jsr	crash_entry
back_to_user:	move.w	#0x2700,%sr
	tst.w	film_running
	beq.s	1f
	move.l	old_ssp,%sp
1:	lea	stack_top,%a0
	move.l	%a0,%usp
	move.w	#0x0300,%sr
	jsr	crash_report
	.bss
	.ds.b	8192
stack_top: .ds.l 1
