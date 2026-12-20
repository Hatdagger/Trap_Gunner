#!/usr/bin/env python3
"""Run two copies of a PS-X EXE linked by a simulated SIO1 cable (unicorn).

Models only what the link test uses: RAM, I_STAT/I_MASK VBLANK, GPU GP0
fill (02h) / monochrome rectangle (60h) / draw area and offset, GP1 display
start, and SIO1 with crossed TX/RX and RTS/CTS, an 8-byte RX FIFO and
overrun. Writes a screenshot of each console.

usage: tools/linktest_sim.py LINKTEST.EXE out_prefix [frames] [--no-peer] [--late N]
"""
import struct, sys
import numpy as np
from PIL import Image
from unicorn import Uc, UC_ARCH_MIPS, UC_MODE_MIPS32, UC_MODE_LITTLE_ENDIAN
from unicorn.mips_const import UC_MIPS_REG_PC

CYCLES_PER_FRAME = 33868800 // 60 // 2      # ~2 cycles an instruction


class Console:
    def __init__(self, exe, name):
        self.name = name
        d = open(exe, 'rb').read()
        pc, _, load, size = struct.unpack_from('<IIII', d, 0x10)
        sp = struct.unpack_from('<I', d, 0x30)[0]
        self.uc = uc = Uc(UC_ARCH_MIPS, UC_MODE_MIPS32 + UC_MODE_LITTLE_ENDIAN)
        uc.mem_map(0, 0x200000)                 # kseg0 0x80000000 -> physical 0
        uc.mem_write(load & 0x1FFFFFFF, d[0x800:0x800 + size])
        uc.mmio_map(0x1F801000, 0x1000, self.io_read, None, self.io_write, None)
        self.pc = pc
        self.istat = 0
        self.vram = np.zeros((512, 1024, 3), np.uint8)
        self.gp0 = []
        self.area = (0, 0, 1023, 511); self.off = (0, 0); self.disp = (0, 0)
        self.ctrl = 0; self.rx = []; self.overrun = False; self.peer = None
        self.sent = 0

    # ---- SIO1
    def rts(self): return bool(self.ctrl & 0x20)
    def cts(self): return self.peer is not None and self.peer.running and self.peer.rts()
    def stat(self):
        s = 0
        if self.cts() and self.ctrl & 1: s |= 0x5
        if self.rx: s |= 0x2
        if self.overrun: s |= 0x10
        if self.cts(): s |= 0x100
        if self.peer is not None and self.peer.running and self.peer.ctrl & 2: s |= 0x80
        return s

    def io_read(self, uc, off, size, _):
        a = 0x1F801000 + off
        if a == 0x1F801050:
            return self.rx.pop(0) if self.rx else 0
        if a == 0x1F801054: return self.stat()
        if a == 0x1F801070: return self.istat
        if a == 0x1F801814: return 0x1C000000
        return 0

    def io_write(self, uc, off, size, val, _):
        a = 0x1F801000 + off
        if a == 0x1F801050:
            if self.cts() and self.ctrl & 1:
                self.sent += 1
                p = self.peer
                if p.ctrl & 4:
                    if len(p.rx) >= 8: p.rx[-1] = val & 0xFF; p.overrun = True
                    else: p.rx.append(val & 0xFF)
        elif a == 0x1F80105A:
            if val & 0x40: self.ctrl = 0; self.rx = []; self.overrun = False; return
            if val & 0x10: self.overrun = False
            self.ctrl = val & ~0x50
            if not self.ctrl & 4: self.rx = []
        elif a == 0x1F801070: self.istat &= val
        elif a == 0x1F801810: self.gp0_word(val)
        elif a == 0x1F801814:
            if val >> 24 == 5: self.disp = (val & 0x3FF, (val >> 10) & 0x1FF)

    # ---- GPU (just enough)
    def gp0_word(self, w):
        self.gp0.append(w)
        c = self.gp0[0] >> 24
        need = {0x02: 3, 0x60: 3}.get(c, 1)
        if len(self.gp0) < need: return
        p, self.gp0 = self.gp0, []
        col = np.array([p[0] & 0xFF, (p[0] >> 8) & 0xFF, (p[0] >> 16) & 0xFF], np.uint8)
        if c == 0x02:
            x, y = p[1] & 0x3F0, (p[1] >> 16) & 0x1FF
            w_, h = ((p[2] & 0x3FF) + 15) & ~15, (p[2] >> 16) & 0x1FF
            self.vram[y:y + h, x:x + w_] = col
        elif c == 0x60:
            x = (p[1] & 0x7FF) + self.off[0]; y = ((p[1] >> 16) & 0x7FF) + self.off[1]
            w_, h = p[2] & 0x3FF, (p[2] >> 16) & 0x1FF
            x0, y0, x1, y1 = self.area
            xa, ya, xb, yb = max(x, x0), max(y, y0), min(x + w_ - 1, x1), min(y + h - 1, y1)
            if xa <= xb and ya <= yb: self.vram[ya:yb + 1, xa:xb + 1] = col
        elif c == 0xE3: self.area = (p[0] & 0x3FF, (p[0] >> 10) & 0x1FF) + self.area[2:]
        elif c == 0xE4: self.area = self.area[:2] + (p[0] & 0x3FF, (p[0] >> 10) & 0x1FF)
        elif c == 0xE5:
            sx = lambda v, b: v - (1 << b) if v & (1 << (b - 1)) else v
            self.off = (sx(p[0] & 0x7FF, 11), sx((p[0] >> 11) & 0x7FF, 11))

    running = False

    def run_frame(self):
        self.running = True
        self.uc.emu_start(self.pc, 0, count=CYCLES_PER_FRAME)
        self.pc = self.uc.reg_read(UC_MIPS_REG_PC)
        self.istat |= 1

    def shot(self, path):
        x, y = self.disp
        Image.fromarray(self.vram[y:y + 240, x:x + 320]).resize((640, 480), Image.NEAREST).save(path)

    def word(self, label_addr):
        return struct.unpack("<I", self.uc.mem_read(label_addr & 0x1FFFFFFF, 4))[0]


def main():
    exe, out = sys.argv[1], sys.argv[2]
    frames = int(sys.argv[3]) if len(sys.argv) > 3 and sys.argv[3].isdigit() else 180
    no_peer = '--no-peer' in sys.argv
    late = int(sys.argv[sys.argv.index('--late') + 1]) if '--late' in sys.argv else 0
    a, b = Console(exe, 'A'), Console(exe, 'B')
    a.peer, b.peer = b, a
    for f in range(frames):
        a.run_frame()
        if not no_peer and f >= late: b.run_frame()
    a.shot(out + '_A.png')
    if not no_peer: b.shot(out + '_B.png')
    print(f'A sent {a.sent}, B sent {b.sent}, frames {frames}')


if __name__ == '__main__':
    main()
