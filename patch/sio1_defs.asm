; PlayStation SIO1 (serial / link cable port) register definitions.
; Include before use; sio1.asm holds the driver code.
; armips, .psx. Reusable from the game patch: functions follow the MIPS ABI
; and touch only t0-t2, v0, a0.
;
; Link cable: TX<->RX, RTS<->CTS, DTR<->DSR are crossed. The hardware sends
; only while CTS is high, so each side raises RTS to let the other send.
; Registers: psx-spx "Serial Port (SIO)".

SIO_IO     equ 0x1F80
SIO_DATA   equ 0x1050          ; R: rx byte, W: tx byte
SIO_STAT   equ 0x1054
SIO_MODE   equ 0x1058
SIO_CTRL   equ 0x105A
SIO_BAUD   equ 0x105E

SIO_ST_TXRDY  equ 0x0001       ; can write DATA (needs CTS)
SIO_ST_RXRDY  equ 0x0002       ; RX FIFO not empty (8 bytes deep)
SIO_ST_ERRS   equ 0x0038       ; parity, overrun, bad stop bit (sticky)
SIO_ST_DSR    equ 0x0080
SIO_ST_CTS    equ 0x0100

; CTRL: TXEN | DTR | RXEN | RTS
SIO_CTRL_ON   equ 0x0027
SIO_CTRL_ACK  equ 0x0010
SIO_CTRL_RST  equ 0x0040

; 8N1, reload factor x16. Bit rate = 33868800 / (16 * reload).
SIO_MODE_8N1  equ 0x004E
SIO_RELOAD_57600 equ 37        ; 57211 bps, plenty for a few bytes a frame

