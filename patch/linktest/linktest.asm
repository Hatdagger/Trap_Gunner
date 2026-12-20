; Trap Gunner link-cable ping test: a standalone PS-X EXE for two consoles
; joined by a link cable (real PS1s, or MiSTer with a link-cable PSX core).
; Both consoles run the same program. Each frame it sends a sequence byte
; over SIO1 and reads whatever the other console sent, then shows the
; counters on screen. No BIOS calls, no interrupts, no SDK.
;
; Build: armips linktest.asm && python3 ../../tools/mkpsxexe.py linktest.bin LINKTEST.EXE

.psx
.create "linktest.bin", 0x80010000

.include "../sio1_defs.asm"

IO_HI    equ 0x1F80
I_STAT   equ 0x1070
I_MASK   equ 0x1074
GPU_GP0  equ 0x1810
GPU_GP1  equ 0x1814            ; write: GP1, read: GPUSTAT

COL_WHITE  equ 0xFFFFFF        ; colours are 0xBBGGRR
COL_GREY   equ 0x909090
COL_GREEN  equ 0x40FF40
COL_YELLOW equ 0x00FFFF
COL_RED    equ 0x4040FF
COL_BG     equ 0x401808

start:
    li    sp, 0x801FFF00
    lui   s7, IO_HI                 ; s7 = I/O base for the whole program
    mfc0  t0, $12                   ; interrupts off: we poll everything
    li    t1, 0xFFFFFFFE
    and   t0, t0, t1
    mtc0  t0, $12
    sw    zero, I_MASK(s7)

    li    t0, 0x00000000            ; GP1 reset
    sw    t0, GPU_GP1(s7)
    li    t0, 0x08000001            ; 320x240, NTSC, 15-bit
    sw    t0, GPU_GP1(s7)
    li    t0, 0x06C60260            ; horizontal display range
    sw    t0, GPU_GP1(s7)
    li    t0, 0x07040010            ; vertical display range
    sw    t0, GPU_GP1(s7)
    li    t0, 0x05000000            ; display from VRAM (0,0)
    sw    t0, GPU_GP1(s7)
    li    a0, 0xE1000400            ; draw mode: drawing to display area allowed
    jal   gp0w
    nop
    li    t0, 0x03000000            ; display on
    sw    t0, GPU_GP1(s7)

    li    a0, SIO_RELOAD_57600
    jal   sio_init
    nop

frame:
    jal   sio_frame
    nop
    jal   draw_screen
    nop
    jal   gp0w                      ; wait until the GPU has taken everything
    li    a0, 0                     ; GP0 NOP
    jal   wait_vblank
    nop
    lw    t0, v_back
    nop
    sll   t1, t0, 18                ; y = back * 256, at bit 10 of GP1(05)
    li    t2, 0x05000000
    or    t1, t1, t2
    sw    t1, GPU_GP1(s7)           ; show what we just drew
    xori  t0, t0, 1
    sw    t0, v_back
    j     frame
    nop

wait_vblank:
    lw    t0, I_STAT(s7)
    nop
    andi  t0, t0, 1
    beqz  t0, wait_vblank
    nop
    li    t0, 0xFFFFFFFE
    jr    ra
    sw    t0, I_STAT(s7)            ; acknowledge VBLANK

; gp0w(a0 = command word): waits for "ready for command", then writes GP0
gp0w:
    lw    t9, GPU_GP1(s7)
    nop
    srl   t9, t9, 26
    andi  t9, t9, 1
    beqz  t9, gp0w
    nop
    jr    ra
    sw    a0, GPU_GP0(s7)

; ---------------------------------------------------------------- link ----
sio_frame:
    addiu sp, sp, -8
    sw    ra, 4(sp)
    lw    t0, v_frame
    nop
    addiu t0, t0, 1
    sw    t0, v_frame
@@rx:
    jal   sio_try_recv
    nop
    bltz  v0, @@rxdone
    nop
    lw    t0, v_rx
    nop
    addiu t0, t0, 1
    sw    t0, v_rx
    lw    t1, v_frame
    nop
    sw    t1, v_lastrx_frame
    lw    t2, v_have
    lw    t3, v_last
    beqz  t2, @@keep
    addiu t3, t3, 1
    andi  t3, t3, 0xFF
    beq   t3, v0, @@keep
    nop
    lw    t4, v_lost                ; a byte went missing (or the other side restarted)
    nop
    addiu t4, t4, 1
    sw    t4, v_lost
@@keep:
    sw    v0, v_last
    li    t2, 1
    sw    t2, v_have
    b     @@rx
    nop
@@rxdone:
    jal   sio_take_errors
    nop
    beqz  v0, @@noerr
    nop
    lw    t0, v_errs
    nop
    addiu t0, t0, 1
    sw    t0, v_errs
@@noerr:
    lw    a0, v_seq
    jal   sio_try_send
    nop
    beqz  v0, @@nosend
    nop
    lw    t0, v_seq
    nop
    addiu t0, t0, 1
    andi  t0, t0, 0xFF
    sw    t0, v_seq
    lw    t0, v_tx
    nop
    addiu t0, t0, 1
    sw    t0, v_tx
@@nosend:
    jal   sio_status
    nop
    sw    v0, v_stat
    lw    ra, 4(sp)
    addiu sp, sp, 8
    jr    ra
    nop

; -------------------------------------------------------------- screen ----
draw_screen:
    addiu sp, sp, -16
    sw    ra, 12(sp)
    sw    s0, 8(sp)
    lw    s0, v_back
    nop
    sll   s0, s0, 8                 ; s0 = y of the back buffer (0 or 256)
    sll   t0, s0, 10
    li    a0, 0xE3000000            ; draw area top-left
    jal   gp0w
    or    a0, a0, t0
    addiu t0, s0, 239
    sll   t0, t0, 10
    li    a0, 0xE4000000 | 319      ; draw area bottom-right
    jal   gp0w
    or    a0, a0, t0
    sll   t0, s0, 11
    li    a0, 0xE5000000            ; draw offset
    jal   gp0w
    or    a0, a0, t0
    li    a0, 0x02000000 | COL_BG   ; clear the back buffer
    jal   gp0w
    nop
    sll   t0, s0, 16
    sw    t0, GPU_GP0(s7)
    li    t0, (240 << 16) | 320
    sw    t0, GPU_GP0(s7)

    la    a0, s_title
    li    a1, 16
    li    a2, 14
    li    a3, COL_WHITE
    jal   draw_text
    nop

    ; link state line
    lw    t0, v_stat
    nop
    andi  t0, t0, SIO_ST_CTS
    bnez  t0, @@cts
    nop
    la    a0, s_nocts
    li    a3, COL_RED
    b     @@state
    nop
@@cts:
    lw    t0, v_rx
    lw    t1, v_frame
    lw    t2, v_lastrx_frame
    beqz  t0, @@wait
    subu  t1, t1, t2
    sltiu t1, t1, 31
    beqz  t1, @@wait
    nop
    la    a0, s_ok
    li    a3, COL_GREEN
    b     @@state
    nop
@@wait:
    la    a0, s_wait
    li    a3, COL_YELLOW
@@state:
    li    a1, 16
    jal   draw_text
    li    a2, 40

    ; CTS / DSR levels
    la    a0, s_cts
    li    a1, 16
    li    a2, 70
    li    a3, COL_GREY
    jal   draw_text
    nop
    lw    a0, v_stat
    li    a1, 64
    li    a2, 70
    srl   a0, a0, 8
    li    a3, COL_WHITE
    jal   draw_bit
    nop
    la    a0, s_dsr
    li    a1, 112
    li    a2, 70
    li    a3, COL_GREY
    jal   draw_text
    nop
    lw    a0, v_stat
    li    a1, 160
    li    a2, 70
    srl   a0, a0, 7
    li    a3, COL_WHITE
    jal   draw_bit
    nop

    la    a0, s_sent
    lw    a1, v_tx
    jal   draw_row
    li    a2, 96
    la    a0, s_recv
    lw    a1, v_rx
    jal   draw_row
    li    a2, 116
    la    a0, s_lost
    lw    a1, v_lost
    jal   draw_row
    li    a2, 136
    la    a0, s_errs
    lw    a1, v_errs
    jal   draw_row
    li    a2, 156
    la    a0, s_last
    lw    a1, v_last
    jal   draw_row
    li    a2, 176

    la    a0, s_baud
    li    a1, 16
    li    a2, 204
    li    a3, COL_GREY
    jal   draw_text
    nop

    ; heartbeat: a block that walks along the bottom every frame
    li    a0, 0x60000000 | COL_WHITE
    jal   gp0w
    nop
    lw    t0, v_frame
    nop
    andi  t0, t0, 0xFF
    addiu t0, t0, 16
    li    t1, 226 << 16
    or    t0, t0, t1
    sw    t0, GPU_GP0(s7)
    li    t0, (6 << 16) | 16
    sw    t0, GPU_GP0(s7)

    lw    s0, 8(sp)
    lw    ra, 12(sp)
    addiu sp, sp, 16
    jr    ra
    nop

; draw_row(a0 = label, a1 = value, a2 = y): label in grey, value as 4 hex digits
draw_row:
    addiu sp, sp, -16
    sw    ra, 12(sp)
    sw    a1, 8(sp)
    sw    a2, 4(sp)
    li    a1, 16
    li    a3, COL_GREY
    jal   draw_text
    nop
    lw    a0, 8(sp)
    lw    a2, 4(sp)
    li    a1, 136
    li    a3, COL_WHITE
    jal   draw_hex
    nop
    lw    ra, 12(sp)
    addiu sp, sp, 16
    jr    ra
    nop

; draw_bit(a0 = value, bit 0 shown as "1" or "0")
draw_bit:
    andi  a0, a0, 1
    addiu a0, a0, '0'
    la    t0, numbuf
    sb    a0, 0(t0)
    sb    zero, 1(t0)
    j     draw_text
    move  a0, t0

; draw_hex(a0 = value, a1 = x, a2 = y, a3 = colour): 4 hex digits
draw_hex:
    la    t0, numbuf
    li    t1, 12
@@digit:
    srlv  t2, a0, t1
    andi  t2, t2, 0xF
    sltiu t3, t2, 10
    bnez  t3, @@num
    addiu t2, t2, '0'
    addiu t2, t2, 'A' - '0' - 10
@@num:
    sb    t2, 0(t0)
    addiu t0, t0, 1
    bnez  t1, @@digit
    addiu t1, t1, -4
    sb    zero, 0(t0)
    la    a0, numbuf
    ; fall through into draw_text

; draw_text(a0 = string, a1 = x, a2 = y, a3 = colour), 3x5 font at 3x scale
draw_text:
    addiu sp, sp, -32
    sw    ra, 28(sp)
    sw    s0, 0(sp)
    sw    s1, 4(sp)
    sw    s2, 8(sp)
    sw    s3, 12(sp)
    sw    s4, 16(sp)
    sw    s5, 20(sp)
    sw    s6, 24(sp)
    move  s0, a0
    move  s1, a1
    move  s2, a2
    lui   s3, 0x6000                ; GP0(60h) monochrome rectangle
    or    s3, s3, a3
@@char:
    lbu   t0, 0(s0)
    nop
    beqz  t0, @@done
    addiu s0, s0, 1
    addiu t0, t0, -32
    sll   t0, t0, 1
    la    t1, font3x5
    addu  t1, t1, t0
    lhu   s4, 0(t1)
    li    s5, 14                    ; bit of the current pixel
    li    s6, 0                     ; row
@@row:
    li    t5, 0                     ; column
@@col:
    srlv  t6, s4, s5
    andi  t6, t6, 1
    beqz  t6, @@skip
    nop
    jal   gp0w
    move  a0, s3
    sll   t7, t5, 1
    addu  t7, t7, t5
    addu  t7, t7, s1                ; x = left + 3 * column
    sll   t8, s6, 1
    addu  t8, t8, s6
    addu  t8, t8, s2                ; y = top + 3 * row
    sll   t8, t8, 16
    or    t8, t8, t7
    sw    t8, GPU_GP0(s7)
    li    t7, 0x00030003            ; 3x3 pixels
    sw    t7, GPU_GP0(s7)
@@skip:
    addiu s5, s5, -1
    addiu t5, t5, 1
    slti  t6, t5, 3
    bnez  t6, @@col
    nop
    addiu s6, s6, 1
    slti  t6, s6, 5
    bnez  t6, @@row
    nop
    b     @@char
    addiu s1, s1, 12
@@done:
    lw    s0, 0(sp)
    lw    s1, 4(sp)
    lw    s2, 8(sp)
    lw    s3, 12(sp)
    lw    s4, 16(sp)
    lw    s5, 20(sp)
    lw    s6, 24(sp)
    lw    ra, 28(sp)
    addiu sp, sp, 32
    jr    ra
    nop

.include "../sio1.asm"
.include "font.asm"

s_title: .asciiz "TRAP GUNNER LINK TEST"
s_ok:    .asciiz "LINK OK"
s_wait:  .asciiz "WAITING FOR DATA"
s_nocts: .asciiz "NO LINK: CHECK CABLE"
s_cts:   .asciiz "CTS"
s_dsr:   .asciiz "DSR"
s_sent:  .asciiz "SENT"
s_recv:  .asciiz "RECEIVED"
s_lost:  .asciiz "LOST"
s_errs:  .asciiz "ERRORS"
s_last:  .asciiz "LAST BYTE"
s_baud:  .asciiz "57600 BPS 8N1"

.align 4
v_frame:        .word 0
v_back:         .word 0
v_seq:          .word 0
v_tx:           .word 0
v_rx:           .word 0
v_lost:         .word 0
v_errs:         .word 0
v_last:         .word 0
v_have:         .word 0
v_lastrx_frame: .word 0
v_stat:         .word 0
numbuf:         .fill 8, 0

.close
