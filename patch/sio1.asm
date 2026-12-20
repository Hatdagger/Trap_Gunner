; PlayStation SIO1 (link cable port) driver, polled, no interrupts.
; armips, .psx. Needs sio1_defs.asm included first. Functions follow the
; MIPS ABI and touch only t0-t1, v0, a0, so the game patch can reuse them.

; sio_init(a0 = baud reload)
sio_init:
    lui   t0, SIO_IO
    li    t1, SIO_CTRL_RST
    sh    t1, SIO_CTRL(t0)
    li    t1, SIO_MODE_8N1
    sh    t1, SIO_MODE(t0)
    sh    a0, SIO_BAUD(t0)
    li    t1, SIO_CTRL_ON | SIO_CTRL_ACK
    jr    ra
    sh    t1, SIO_CTRL(t0)

; v0 = SIO_STAT
sio_status:
    lui   t0, SIO_IO
    lw    v0, SIO_STAT(t0)
    jr    ra
    nop

; sio_try_send(a0 = byte) -> v0 = 1 if queued, 0 if not ready / no CTS
sio_try_send:
    lui   t0, SIO_IO
    lw    t1, SIO_STAT(t0)
    nop
    andi  t1, t1, SIO_ST_TXRDY
    beqz  t1, @@busy
    move  v0, zero
    sb    a0, SIO_DATA(t0)
    li    v0, 1
@@busy:
    jr    ra
    nop

; sio_try_recv() -> v0 = byte (0..255), or -1 when the FIFO is empty
sio_try_recv:
    lui   t0, SIO_IO
    lw    t1, SIO_STAT(t0)
    nop
    andi  t1, t1, SIO_ST_RXRDY
    beqz  t1, @@empty
    li    v0, -1
    lbu   v0, SIO_DATA(t0)
@@empty:
    jr    ra
    nop

; sio_take_errors() -> v0 = sticky error bits (0 if none), and clears them
sio_take_errors:
    lui   t0, SIO_IO
    lw    v0, SIO_STAT(t0)
    nop
    andi  v0, v0, SIO_ST_ERRS
    beqz  v0, @@none
    li    t1, SIO_CTRL_ON | SIO_CTRL_ACK
    sh    t1, SIO_CTRL(t0)
@@none:
    jr    ra
    nop
