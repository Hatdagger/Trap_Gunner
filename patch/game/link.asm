; Trap Gunner (USA, SLUS-00679) link-cable versus, version 1.
;
; Two consoles joined by a link cable run the same game in step:
;  - Menus: each console sends its controller to the other every VBLANK.
;    The "host" console's pad is player 1 on both, the "guest" console's
;    pad is player 2 on both. Who is host is settled automatically.
;  - Battle setup: the host sends its random number state, the guest
;    copies it, so both battles start from the same random numbers.
;  - Battle: lockstep. At every VSync call each console sends its buttons
;    with a tick number, waits for the other's, then both feed the same
;    pair of buttons to the game. Each tick also compares a checksum of the
;    random state (mismatches are counted at link_desyncs).
;  Both consoles still draw the stock split screen in this version.
;
; Without a cable (no CTS) or without a partner the game behaves as stock.
; See docs/LINK_CABLE_NOTES.md. Build: patch/game/build.sh
;
; armips rule used throughout: nothing that expands to two instructions
; (li of a 32-bit value, la, lw/sw of a label) ever sits in a delay slot.

.psx
.open "SLUS_006.79", "SLUS_006.79.linked", 0x8000F800

.include "../sio1_defs.asm"

; ---- game addresses (see docs/LINK_CABLE_NOTES.md) ----
PAD_RAW1      equ 0x80119A38       ; libpad receive buffer, port 1 (0x22 bytes)
PAD_RAW2      equ 0x80119A5A       ; port 2
GAME_MODE     equ 0x801093CC       ; 9 = VS battle running
RNG_STATE     equ 0x80108A8C       ; game rand() state, gp+0x18
LIBC_SEED     equ 0x80136B20       ; libc rand() state

PADINIT_FN    equ 0x800156AC       ; hook H1: once at boot
PADREAD_FN    equ 0x8001546C       ; hook H2: VBLANK pad reader
VSYNC_FN      equ 0x800BD578       ; hook H3: game VSync, once per tick
SETUP_FN      equ 0x80028100       ; hook H4: battle setup, state 0

CAVE_A        equ 0x800922E0       ; never-called routine, 0x800 bytes
CAVE_A_END    equ 0x80092AE0
CAVE_B        equ 0x80083DD0       ; never-called routine, 0x6E4 bytes
CAVE_B_END    equ 0x800844B4

PHASE_OFF     equ 0                ; SIO not set up yet
PHASE_MENU    equ 1                ; VBLANK mirroring
PHASE_BATTLE  equ 2                ; main thread owns the port (barrier, lockstep)

ROLE_HOST     equ 1
ROLE_GUEST    equ 2

LINK_TIMEOUT  equ 120              ; VBLANKs without a packet before "not linked"
RESEND_LOOPS  equ 3000             ; poll loops between resends while waiting
GIVEUP_SENDS  equ 400              ; resends before abandoning a wait (~10 s)

PKT_SYNC      equ 0xA5
T_PAD         equ 0x50             ; 'P' b2 b3 nonce
T_SEED        equ 0x53             ; 'S' rng[4] libc[4]
T_ACK         equ 0x4B             ; 'K' 0
T_TICK        equ 0x54             ; 'T' b2 b3 tick check

; =========================================================== hook sites ====
.org PADINIT_FN
    j     h1_padinit
    nop
.org PADREAD_FN
    j     h2_padread
    nop
.org VSYNC_FN
    j     h3_vsync
    nop
.org SETUP_FN
    j     h4_setup
    nop

; ============================================================ cave A ======
.org CAVE_A

; H1: boot, before the game starts the pads. Set up the port and a nonce.
h1_padinit:
    addiu sp, sp, -8
    sw    ra, 4(sp)
    jal   link_boot
    nop
    lw    ra, 4(sp)
    addiu sp, sp, 8
    addiu sp, sp, -0x18            ; relocated: addiu sp, sp, -0x18
    lui   a0, 0x8012               ; relocated: lui a0, 0x8012
    j     PADINIT_FN + 8
    nop

; H2: VBLANK pad reader. Menus: mirror pads first. Battle: the tick hook
; runs the reader itself, once per tick, so skip it here.
h2_padread:
    la    t0, link_phase
    lw    t0, 0(t0)
    li    t1, PHASE_BATTLE
    beq   t0, t1, @@skip
    li    t1, PHASE_MENU
    bne   t0, t1, padread_orig
    nop
    addiu sp, sp, -8
    sw    ra, 4(sp)
    jal   link_mirror
    nop
    lw    ra, 4(sp)
    addiu sp, sp, 8
    b     padread_orig
    nop
@@skip:
    jr    ra
    nop
padread_orig:                      ; the original reader, callable directly
    addiu sp, sp, -0x30            ; relocated
    sw    s2, 0x18(sp)             ; relocated
    j     PADREAD_FN + 8
    nop

; H3: game VSync. In battle phase, run one lockstep tick first.
h3_vsync:
    la    t0, link_phase
    lw    t0, 0(t0)
    li    t1, PHASE_BATTLE
    bne   t0, t1, @@orig
    nop
    addiu sp, sp, -16
    sw    ra, 12(sp)
    sw    a0, 8(sp)
    jal   link_tick
    nop
    lw    a0, 8(sp)
    lw    ra, 12(sp)
    addiu sp, sp, 16
@@orig:
    lui   v0, 0x8010               ; relocated
    lw    v0, 0x7024(v0)           ; relocated
    j     VSYNC_FN + 8
    nop

; H4: battle setup. Agree on random numbers, then switch to battle phase.
h4_setup:
    addiu sp, sp, -16
    sw    ra, 12(sp)
    sw    a0, 8(sp)
    jal   link_setup
    nop
    lw    a0, 8(sp)
    lw    ra, 12(sp)
    addiu sp, sp, 16
    addiu sp, sp, -0x18            ; relocated
    lui   v1, 0x8011               ; relocated
    j     SETUP_FN + 8
    nop

; ------------------------------------------------------------------ boot --
link_boot:
    addiu sp, sp, -8
    sw    ra, 4(sp)
    li    a0, SIO_RELOAD_57600
    jal   sio_init
    nop
    jal   new_nonce
    nop
    li    t0, PHASE_MENU
    la    t1, link_phase
    sw    t0, 0(t1)
    li    t0, LINK_TIMEOUT
    la    t1, link_quiet
    sw    t0, 0(t1)
    lw    ra, 4(sp)
    addiu sp, sp, 8
    jr    ra
    nop

; nonce = 1..255 from the root counters (time since power-on differs per console)
new_nonce:
    lui   t0, 0x1F80
    lhu   t1, 0x1100(t0)           ; root counter 0
    lhu   t2, 0x1110(t0)           ; root counter 1 (hblank)
    nop
    xor   t1, t1, t2
    srl   t2, t1, 8
    xor   t1, t1, t2
    andi  t1, t1, 0xFF
    bnez  t1, @@ok
    nop
    li    t1, 0x5D
@@ok:
    la    t0, link_nonce
    jr    ra
    sw    t1, 0(t0)

; --------------------------------------------------------------- menus ----
; Called from the VBLANK pad reader (interrupt context, registers saved by
; the BIOS). Sends our pad, reads the partner's, and writes both libpad
; buffers so the game sees host = player 1, guest = player 2.
link_mirror:
    addiu sp, sp, -8
    sw    ra, 4(sp)
    la    t0, link_quiet           ; VBLANKs since the last good packet
    lw    t1, 0(t0)
    nop
    sltiu t2, t1, 1000
    beqz  t2, @@q
    addiu t1, t1, 1
    sw    t1, 0(t0)
@@q:
    jal   link_poll
    nop
    ; send P(b2, b3, nonce) when the partner holds CTS
    la    t0, PAD_RAW1
    lbu   t1, 2(t0)
    lbu   t2, 3(t0)
    la    t3, tx_payload
    sb    t1, 0(t3)
    sb    t2, 1(t3)
    la    t0, link_nonce
    lw    t1, 0(t0)
    nop
    sb    t1, 2(t3)
    la    a2, tx_payload
    li    a0, T_PAD
    jal   link_send
    li    a1, 3
    ; apply the partner's pad if linked
    jal   link_role
    nop
    beqz  v0, @@out
    nop
    move  a0, v0
    la    t0, rx_pad
    lbu   a1, 0(t0)
    jal   write_pads
    lbu   a2, 1(t0)
@@out:
    lw    ra, 4(sp)
    addiu sp, sp, 8
    jr    ra
    nop

; v0 = role (ROLE_HOST / ROLE_GUEST) if linked, else 0
link_role:
    la    t0, link_quiet
    lw    t0, 0(t0)
    nop
    sltiu t0, t0, LINK_TIMEOUT
    beqz  t0, @@none
    nop
    la    t0, link_nonce
    lw    t0, 0(t0)
    la    t1, peer_nonce
    lw    t1, 0(t1)
    nop
    beqz  t1, @@none
    nop
    beq   t0, t1, @@none           ; tie: link_poll picks a new nonce
    sltu  t2, t1, t0               ; peer < me -> host
    beqz  t2, @@guest
    nop
    jr    ra
    li    v0, ROLE_HOST
@@guest:
    jr    ra
    li    v0, ROLE_GUEST
@@none:
    jr    ra
    move  v0, zero

; write_pads(a0 = role, a1/a2 = partner's button bytes)
; Reads our own buttons from port 1 first, then fills both buffers as
; digital pads: host -> port1 = us, port2 = partner; guest -> the reverse.
write_pads:
    la    t0, PAD_RAW1
    la    t1, PAD_RAW2
    lbu   t2, 2(t0)                ; our buttons
    lbu   t3, 3(t0)
    li    t4, ROLE_HOST
    beq   a0, t4, @@host
    nop
    move  t4, t2                   ; guest: swap so port1 = partner
    move  t5, t3
    move  t2, a1
    move  t3, a2
    move  a1, t4
    move  a2, t5
@@host:
    li    t4, 0x41
    sb    zero, 0(t0)
    sb    t4, 1(t0)
    sb    t2, 2(t0)
    sb    t3, 3(t0)
    sb    zero, 0(t1)
    sb    t4, 1(t1)
    sb    a1, 2(t1)
    jr    ra
    sb    a2, 3(t1)

; ---------------------------------------------------------- battle setup --
link_setup:
    addiu sp, sp, -16
    sw    ra, 12(sp)
    sw    s0, 8(sp)
    sw    s1, 4(sp)
    jal   link_role
    nop
    beqz  v0, @@out                ; not linked: stock game
    move  s0, v0
    la    t0, link_phase           ; from here the main thread owns the port
    li    t1, PHASE_BATTLE
    sw    t1, 0(t0)
    la    t0, link_started
    sw    zero, 0(t0)
    la    t0, link_role_now
    sw    s0, 0(t0)
    li    t1, ROLE_HOST
    bne   s0, t1, @@guest
    nop
    ; host: send S(rng, libc) until the guest acknowledges
    la    t0, got_ack
    sw    zero, 0(t0)
    la    t0, RNG_STATE
    lw    t1, 0(t0)
    la    t0, LIBC_SEED
    lw    t2, 0(t0)
    la    t3, tx_payload
    sw    t1, 0(t3)                ; tx_payload is word aligned
    sw    t2, 4(t3)
    li    s1, GIVEUP_SENDS
@@hsend:
    la    a2, tx_payload
    li    a0, T_SEED
    jal   link_send
    li    a1, 8
    la    a0, got_ack
    jal   wait_flag
    nop
    bnez  v0, @@out
    nop
    addiu s1, s1, -1
    bnez  s1, @@hsend
    nop
    b     @@abort
    nop
@@guest:
    ; guest: wait for S (it may already have arrived in the menus), copy it
    li    s1, GIVEUP_SENDS
@@gwait:
    la    a0, got_seed
    jal   wait_flag
    nop
    bnez  v0, @@gotseed
    nop
    addiu s1, s1, -1
    bnez  s1, @@gwait
    nop
    b     @@abort
    nop
@@gotseed:
    la    t0, rx_seed
    lw    t1, 0(t0)
    lw    t2, 4(t0)
    la    t0, RNG_STATE
    sw    t1, 0(t0)
    la    t0, LIBC_SEED
    sw    t2, 0(t0)
    la    t0, got_seed
    sw    zero, 0(t0)
    la    a2, tx_payload
    li    a0, T_ACK
    jal   link_send
    li    a1, 0
    la    t0, guest_seeded
    li    t1, 1
    sw    t1, 0(t0)
    b     @@out
    nop
@@abort:
    jal   link_abort
    nop
@@out:
    lw    s1, 4(sp)
    lw    s0, 8(sp)
    lw    ra, 12(sp)
    addiu sp, sp, 16
    jr    ra
    nop

; parse_byte(a0): state 0 sync, 1 type, 2 payload, 3 check
parse_byte:
    la    t0, ps_state
    lw    t1, 0(t0)
    li    t2, 1
    beqz  t1, @@st0
    nop
    beq   t1, t2, @@st1
    li    t2, 2
    beq   t1, t2, @@st2
    nop
    ; state 3: check byte
    sw    zero, 0(t0)
    la    t1, ps_chk
    lw    t1, 0(t1)
    nop
    bne   a0, t1, @@ret
    nop
    j     dispatch
    nop
@@st0:
    li    t2, PKT_SYNC
    bne   a0, t2, @@ret
    li    t2, 1
    jr    ra
    sw    t2, 0(t0)
@@st1:
    la    t1, ps_type
    sw    a0, 0(t1)
    xori  t2, a0, 0x5A
    la    t1, ps_chk
    sw    t2, 0(t1)
    la    t1, ps_idx
    sw    zero, 0(t1)
    li    t2, T_PAD                ; payload length by type (set in the
    beq   a0, t2, @@len            ; delay slot of the branch it belongs to)
    li    t3, 3
    li    t2, T_SEED
    beq   a0, t2, @@len
    li    t3, 8
    li    t2, T_ACK
    beq   a0, t2, @@len
    li    t3, 0
    li    t2, T_TICK
    beq   a0, t2, @@len
    li    t3, 4
    jr    ra                       ; unknown type: resync
    sw    zero, 0(t0)
@@len:
    la    t1, ps_len
    sw    t3, 0(t1)
    li    t2, 2
    bnez  t3, @@setst
    nop
    li    t2, 3
@@setst:
    jr    ra
    sw    t2, 0(t0)
@@st2:
    la    t1, ps_idx
    lw    t2, 0(t1)
    la    t3, ps_buf
    addu  t3, t3, t2
    sb    a0, 0(t3)
    addiu t2, t2, 1
    sw    t2, 0(t1)
    la    t1, ps_chk
    lw    t3, 0(t1)
    nop
    xor   t3, t3, a0
    sw    t3, 0(t1)
    la    t1, ps_len
    lw    t1, 0(t1)
    nop
    bne   t2, t1, @@ret
    li    t2, 3
    sw    t2, 0(t0)
@@ret:
    jr    ra
    nop

; dispatch: a whole packet is in ps_type / ps_buf
dispatch:
    la    t0, link_quiet           ; any good packet: partner is there
    sw    zero, 0(t0)
    la    t0, ps_type
    lw    t0, 0(t0)
    la    t1, ps_buf
    li    t2, T_PAD
    beq   t0, t2, @@pad
    li    t2, T_SEED
    beq   t0, t2, @@seed
    li    t2, T_ACK
    beq   t0, t2, @@ack
    li    t2, T_TICK
    beq   t0, t2, @@tick
    nop
    jr    ra
    nop
@@pad:
    lbu   t2, 0(t1)
    lbu   t3, 1(t1)
    la    t4, rx_pad
    sb    t2, 0(t4)
    sb    t3, 1(t4)
    lbu   t2, 2(t1)
    la    t4, peer_nonce
    sw    t2, 0(t4)
    la    t4, link_nonce
    lw    t3, 0(t4)
    nop
    bne   t2, t3, @@ret
    nop
    j     new_nonce                ; tie: pick again (tail call)
    nop
@@seed:
    la    t2, guest_seeded         ; already seeded this battle: just re-ack
    lw    t2, 0(t2)
    nop
    bnez  t2, @@reack
    nop
    lw    t2, 0(t1)                ; ps_buf is word aligned
    lw    t3, 4(t1)
    la    t4, rx_seed
    sw    t2, 0(t4)
    sw    t3, 4(t4)
    la    t4, got_seed
    li    t2, 1
    jr    ra
    sw    t2, 0(t4)
@@reack:
    la    a2, tx_payload
    li    a0, T_ACK
    j     link_send                ; tail call
    li    a1, 0
@@ack:
    la    t4, got_ack
    li    t2, 1
    jr    ra
    sw    t2, 0(t4)
@@tick:
    la    t4, link_tick_no
    lw    t4, 0(t4)
    lbu   t2, 2(t1)                ; partner's tick number
    andi  t3, t4, 0xFF
    beq   t2, t3, @@now
    addiu t3, t4, 1
    andi  t3, t3, 0xFF
    beq   t2, t3, @@next
    addiu t3, t4, -1
    andi  t3, t3, 0xFF
    beq   t2, t3, @@again
    nop
    jr    ra
    nop
@@now:
    lw    t2, 0(t1)
    la    t4, rx_tick
    sw    t2, 0(t4)
    la    t4, got_tick
    li    t2, 1
    jr    ra
    sw    t2, 0(t4)
@@next:
    lw    t2, 0(t1)
    la    t4, rx_next
    sw    t2, 0(t4)
    la    t4, got_next
    li    t2, 1
    jr    ra
    sw    t2, 0(t4)
@@again:                           ; partner missed our last tick: resend it
    la    a2, prev_tick_pkt
    li    a0, T_TICK
    j     link_send
    li    a1, 4
@@ret:
    jr    ra
    nop

.if org() > CAVE_A_END
    .error "cave A overflow"
.endif

; ============================================================ cave B ======
.org CAVE_B

; wait_flag(a0 = address of a flag word): polls the port for RESEND_LOOPS
; loops; v0 = 1 as soon as the flag is non-zero (the flag is cleared).
wait_flag:
    addiu sp, sp, -16
    sw    ra, 12(sp)
    sw    s0, 8(sp)
    sw    s1, 4(sp)
    move  s0, a0
    li    s1, RESEND_LOOPS
@@loop:
    jal   link_poll
    nop
    lw    t0, 0(s0)
    nop
    bnez  t0, @@yes
    addiu s1, s1, -1
    bnez  s1, @@loop
    nop
    b     @@out
    move  v0, zero
@@yes:
    sw    zero, 0(s0)
    li    v0, 1
@@out:
    lw    s1, 4(sp)
    lw    s0, 8(sp)
    lw    ra, 12(sp)
    addiu sp, sp, 16
    jr    ra
    nop

; Give up on the link (partner gone): back to menu mirroring.
link_abort:
    la    t1, got_seed
    sw    zero, 0(t1)
    la    t1, guest_seeded
    sw    zero, 0(t1)
    la    t1, got_next
    sw    zero, 0(t1)
    li    t0, PHASE_MENU
    la    t1, link_phase
    sw    t0, 0(t1)
    li    t0, LINK_TIMEOUT
    la    t1, link_quiet
    jr    ra
    sw    t0, 0(t1)

; ------------------------------------------------------------- lockstep ---
; One tick, from the game's VSync (main thread, battle phase).
link_tick:
    addiu sp, sp, -16
    sw    ra, 12(sp)
    sw    s0, 8(sp)
    sw    s1, 4(sp)
    la    t0, GAME_MODE
    lb    t0, 0(t0)
    la    t1, link_started
    lw    t1, 0(t1)
    li    t2, 9
    bnez  t1, @@running
    nop
    bne   t0, t2, @@neutral        ; battle not running yet
    nop
    la    t1, link_started         ; first battle tick: start counting
    li    t2, 1
    sw    t2, 0(t1)
    la    t1, link_tick_no
    sw    zero, 0(t1)
    b     @@exchange
    nop
@@running:
    beq   t0, t2, @@exchange
    nop
    jal   link_abort               ; battle over: back to the menus
    nop
    b     @@out
    nop
@@neutral:
    ; same input on both consoles until the battle starts: nothing pressed
    li    a0, ROLE_HOST
    li    a1, 0xFF
    la    t0, PAD_RAW1
    li    t1, 0xFF
    sb    t1, 2(t0)
    sb    t1, 3(t0)
    jal   feed_pads
    li    a2, 0xFF
    b     @@out
    nop
@@exchange:
    ; T(b2, b3, tick, rng check)
    la    t0, PAD_RAW1
    lbu   t1, 2(t0)
    lbu   t2, 3(t0)
    la    t3, tx_payload
    sb    t1, 0(t3)
    sb    t2, 1(t3)
    la    t0, link_tick_no
    lw    t1, 0(t0)
    nop
    sb    t1, 2(t3)
    jal   rng_check
    nop
    la    t3, tx_payload
    sb    v0, 3(t3)
    la    t0, got_tick
    sw    zero, 0(t0)
    la    t0, got_next             ; partner's packet for this tick came early
    lw    t1, 0(t0)
    nop
    beqz  t1, @@nonext
    nop
    sw    zero, 0(t0)
    la    t0, rx_next
    lw    t1, 0(t0)
    la    t0, rx_tick
    sw    t1, 0(t0)
    la    t0, got_tick
    li    t1, 1
    sw    t1, 0(t0)
@@nonext:
    li    s1, GIVEUP_SENDS
@@send:
    la    a2, tx_payload
    li    a0, T_TICK
    jal   link_send
    li    a1, 4
    la    a0, got_tick
    jal   wait_flag
    nop
    bnez  v0, @@got
    nop
    addiu s1, s1, -1
    bnez  s1, @@send
    nop
    jal   link_abort
    nop
    b     @@out
    nop
@@got:
    la    t0, tx_payload           ; remember this tick's packet for resends
    lw    t1, 0(t0)
    la    t0, prev_tick_pkt
    sw    t1, 0(t0)
    la    t0, rx_tick
    lbu   t1, 3(t0)                ; partner's rng check
    la    t2, tx_payload
    lbu   t2, 3(t2)
    nop
    beq   t1, t2, @@same
    nop
    la    t3, link_desyncs
    lw    t4, 0(t3)
    nop
    addiu t4, t4, 1
    sw    t4, 0(t3)
@@same:
    la    t0, link_tick_no
    lw    t1, 0(t0)
    nop
    addiu t1, t1, 1
    sw    t1, 0(t0)
    la    t0, link_role_now
    lw    a0, 0(t0)
    la    t0, rx_tick
    lbu   a1, 0(t0)
    jal   feed_pads
    lbu   a2, 1(t0)
@@out:
    lw    s1, 4(sp)
    lw    s0, 8(sp)
    lw    ra, 12(sp)
    addiu sp, sp, 16
    jr    ra
    nop

; feed_pads(a0 = role, a1/a2 = partner bytes): write both buffers and run
; the game's pad reader once, with interrupts off so libpad cannot refresh
; the buffers in between.
feed_pads:
    addiu sp, sp, -16
    sw    ra, 12(sp)
    sw    s0, 8(sp)
    mfc0  s0, $12
    li    t0, 0xFFFFFFFE
    and   t0, s0, t0
    mtc0  t0, $12
    nop
    jal   write_pads
    nop
    jal   padread_orig
    nop
    mtc0  s0, $12
    nop
    lw    s0, 8(sp)
    lw    ra, 12(sp)
    addiu sp, sp, 16
    jr    ra
    nop

; v0 = one byte summarising the game's random state
rng_check:
    la    t0, RNG_STATE
    lw    t0, 0(t0)
    nop
    srl   t1, t0, 8
    xor   t0, t0, t1
    srl   t1, t0, 16
    xor   t0, t0, t1
    jr    ra
    andi  v0, t0, 0xFF

; ------------------------------------------------------------- packets ----
; link_send(a0 = type, a1 = payload length, a2 = payload address)
; Frame: A5 type payload... check, check = 5A ^ type ^ payload bytes.
; Skips the whole packet when the partner does not hold CTS.
link_send:
    addiu sp, sp, -24
    sw    ra, 20(sp)
    sw    s0, 16(sp)
    sw    s1, 12(sp)
    sw    s2, 8(sp)
    move  s0, a0
    move  s1, a1
    sw    a2, 4(sp)
    jal   sio_status
    nop
    andi  v0, v0, SIO_ST_CTS
    beqz  v0, @@out
    nop
    jal   send_byte
    li    a0, PKT_SYNC
    jal   send_byte
    move  a0, s0
    xori  s2, s0, 0x5A
@@body:
    beqz  s1, @@tail
    nop
    lw    t0, 4(sp)
    nop
    lbu   a0, 0(t0)
    addiu t0, t0, 1
    sw    t0, 4(sp)
    xor   s2, s2, a0
    jal   send_byte
    addiu s1, s1, -1
    b     @@body
    nop
@@tail:
    jal   send_byte
    andi  a0, s2, 0xFF
@@out:
    lw    s2, 8(sp)
    lw    s1, 12(sp)
    lw    s0, 16(sp)
    lw    ra, 20(sp)
    addiu sp, sp, 24
    jr    ra
    nop

; send_byte(a0): waits (bounded) for TX ready, then queues the byte
send_byte:
    addiu sp, sp, -16
    sw    ra, 12(sp)
    sw    s0, 8(sp)
    sw    a0, 4(sp)
    li    s0, 20000
@@try:
    lw    a0, 4(sp)
    jal   sio_try_send
    nop
    bnez  v0, @@out
    addiu s0, s0, -1
    bnez  s0, @@try
    nop
@@out:
    lw    s0, 8(sp)
    lw    ra, 12(sp)
    addiu sp, sp, 16
    jr    ra
    nop

; link_poll(): drain the RX FIFO through the packet parser
link_poll:
    addiu sp, sp, -8
    sw    ra, 4(sp)
@@loop:
    jal   sio_try_recv
    nop
    bltz  v0, @@done
    nop
    jal   parse_byte
    move  a0, v0
    b     @@loop
    nop
@@done:
    jal   sio_take_errors          ; a bad byte just fails a packet's check
    nop
    lw    ra, 4(sp)
    addiu sp, sp, 8
    jr    ra
    nop

.include "../sio1.asm"

.if org() > CAVE_B_END - 0xC0
    .error "cave B code overflow"
.endif

; ------------------------------------------------------------- variables --
.org CAVE_B_END - 0xC0
link_phase:     .word 0
link_quiet:     .word 0
link_nonce:     .word 0
peer_nonce:     .word 0
link_role_now:  .word 0
link_started:   .word 0
link_tick_no:   .word 0
link_desyncs:   .word 0            ; ticks whose random-state check differed
got_seed:       .word 0
guest_seeded:   .word 0
got_ack:        .word 0
got_tick:       .word 0
got_next:       .word 0
rx_pad:         .word 0
rx_seed:        .word 0, 0
rx_tick:        .word 0
rx_next:        .word 0
prev_tick_pkt:  .word 0
tx_payload:     .word 0, 0
ps_state:       .word 0
ps_type:        .word 0
ps_len:         .word 0
ps_idx:         .word 0
ps_chk:         .word 0
ps_buf:         .word 0, 0
.if org() > CAVE_B_END
    .error "cave B data overflow"
.endif

.close

