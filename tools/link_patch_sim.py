#!/usr/bin/env python3
"""Exercise the link patch's own code on two simulated consoles (unicorn).

Loads the patched EXE image into two CPUs joined by a simulated SIO1 cable
and calls the patch's entry points the way the game would: the VBLANK pad
reader in menus, battle setup, and one VSync per battle tick. The game's
own pad reader runs for real; nothing else of the game does (no GPU, CD,
or game loop), so this checks the link logic, not the whole game.

usage: tools/link_patch_sim.py SLUS_006.79.linked patch/game/link.sym
"""
import random, struct, sys
from unicorn import Uc, UC_ARCH_MIPS, UC_MODE_MIPS32, UC_MODE_LITTLE_ENDIAN, UC_HOOK_CODE
from unicorn.mips_const import UC_MIPS_REG_PC, UC_MIPS_REG_RA, UC_MIPS_REG_SP, UC_MIPS_REG_GP

SENTINEL = 0x80000100
RAW1, RAW2 = 0x80119A38, 0x80119A5A
BLK1, BLK2 = 0x80119A98, 0x80119AAC
GAME_MODE, RNG = 0x801093CC, 0x80108A8C


class Cpu:
    def __init__(self, exe, syms, root, name):
        self.name, self.syms, self.root = name, syms, root
        d = open(exe, 'rb').read()
        self.uc = uc = Uc(UC_ARCH_MIPS, UC_MODE_MIPS32 + UC_MODE_LITTLE_ENDIAN)
        uc.mem_map(0, 0x200000)
        uc.mem_write(0x10000, d[0x800:])
        uc.mem_write(SENTINEL & 0x1FFFFFFF, b'\0' * 16)
        # libpad installs its PadInfoMode handler (pointer 0x801089E0) at
        # run time; stand in with "return 0" at 0x80000200
        uc.mem_write(0x200, struct.pack('<II', 0x03E00008, 0x24020000))
        uc.mem_write(0x001089E0, struct.pack('<I', 0x80000200))
        uc.mmio_map(0x1F801000, 0x1000, self.rd, None, self.wr, None)
        uc.reg_write(UC_MIPS_REG_GP, 0x80108A74)
        # emu_start's "until" is not reliable after a delay slot: stop by hook
        uc.hook_add(UC_HOOK_CODE, lambda u, a, s_, d: u.emu_stop(), begin=SENTINEL, end=SENTINEL)
        self.ctrl = 0; self.rx = []; self.peer = None; self.overrun = False
        self.pc = None; self.irq_on = True

    # SIO1 cable model (as in linktest_sim.py)
    def cts(self): return self.peer.ctrl & 0x20 != 0
    def rd(self, uc, off, size, _):
        a = 0x1F801000 + off
        if a == 0x1F801050: return self.rx.pop(0) if self.rx else 0
        if a == 0x1F801054:
            return (5 if self.cts() and self.ctrl & 1 else 0) | (2 if self.rx else 0) | \
                   (0x10 if self.overrun else 0) | (0x100 if self.cts() else 0)
        if a == 0x1F801100: return self.root          # root counters
        if a == 0x1F801110: return (self.root * 7) & 0xFFFF
        return 0
    def wr(self, uc, off, size, val, _):
        a = 0x1F801000 + off
        if a == 0x1F801050 and self.cts() and self.ctrl & 1:
            p = self.peer
            if p.ctrl & 4:
                if len(p.rx) >= 8: p.rx[-1] = val & 0xFF; p.overrun = True
                else: p.rx.append(val & 0xFF)
        elif a == 0x1F80105A:
            if val & 0x40: self.ctrl = 0; self.rx = []; return
            if val & 0x10: self.overrun = False
            self.ctrl = val & ~0x50

    # memory helpers
    def r8(self, a): return self.uc.mem_read(a & 0x1FFFFFFF, 1)[0]
    def r16(self, a): return struct.unpack('<H', self.uc.mem_read(a & 0x1FFFFFFF, 2))[0]
    def r32(self, a): return struct.unpack('<I', self.uc.mem_read(a & 0x1FFFFFFF, 4))[0]
    def w8(self, a, v): self.uc.mem_write(a & 0x1FFFFFFF, bytes([v & 0xFF]))
    def w32(self, a, v): self.uc.mem_write(a & 0x1FFFFFFF, struct.pack('<I', v & 0xFFFFFFFF))
    def sym(self, n): return self.syms[n.lower()]

    def call(self, fn):
        self.uc.reg_write(UC_MIPS_REG_SP, 0x801FF000)
        self.uc.reg_write(UC_MIPS_REG_RA, SENTINEL)
        self.pc = fn
    def step(self, n=2000):
        """Run up to n instructions; True when the call has returned."""
        if self.pc is None: return True
        self.uc.emu_start(self.pc, SENTINEL, count=n)
        self.pc = self.uc.reg_read(UC_MIPS_REG_PC)
        if self.pc == SENTINEL: self.pc = None; return True
        return False
    def run(self, fn):
        self.call(fn)
        while not self.step(): pass

    def set_pad(self, held):
        """Physical pad on port 1: held buttons (active high) -> raw bytes."""
        raw = ~held & 0xFFFF
        self.w8(RAW1, 0); self.w8(RAW1 + 1, 0x41)
        self.w8(RAW1 + 2, raw >> 8); self.w8(RAW1 + 3, raw & 0xFF)
        self.w8(RAW2, 0xFF)          # nothing in port 2
    def held(self): return self.r16(BLK1), self.r16(BLK2)


def both(a, b, fa, fb, limit=4_000_000):
    a.call(fa); b.call(fb)
    n = 0
    while True:
        da, db = a.step(), b.step()
        if da and db: return
        n += 2000
        if n > limit: raise RuntimeError('deadlock: a at %s, b at %s' % (hex(a.pc or 0), hex(b.pc or 0)))


def main():
    exe, symf = sys.argv[1], sys.argv[2]
    syms = {}
    for l in open(symf):
        p = l.split()
        if len(p) == 2 and not p[1].startswith(('@', '.')): syms[p[1].lower()] = int(p[0], 16)
    A, B = Cpu(exe, syms, 0x1234, 'A'), Cpu(exe, syms, 0x0777, 'B')
    A.peer, B.peer = B, A
    ok = True
    def check(cond, msg):
        nonlocal ok
        print(('PASS ' if cond else 'FAIL ') + msg); ok &= bool(cond)

    # boot hook
    A.run(A.sym('link_boot')); B.run(B.sym('link_boot'))
    check(A.r32(A.sym('link_phase')) == 1 and B.r32(B.sym('link_phase')) == 1, 'boot: both in menu phase')

    # menus: VBLANK reader on each console, a few frames
    rng = random.Random(7)
    for f in range(12):
        pa, pb = rng.getrandbits(16), rng.getrandbits(16)
        A.set_pad(pa); B.set_pad(pb)
        A.run(0x8001546C); B.run(0x8001546C)
    roleA = A.r32(A.sym('link_nonce')) > A.r32(A.sym('peer_nonce'))
    host, guest = (A, B) if roleA else (B, A)
    print(f'  host is {host.name}, guest is {guest.name}')
    pa, pb = 0x0010, 0x4000            # host presses one button, guest another
    host.set_pad(pa); guest.set_pad(pb)
    for f in range(3):
        host.run(0x8001546C); guest.run(0x8001546C)
        host.set_pad(pa); guest.set_pad(pb)
    check(host.held() == (pa, pb), f'menus: host sees P1={host.held()[0]:04X} P2={host.held()[1]:04X}')
    check(guest.held() == (pa, pb), f'menus: guest sees P1={guest.held()[0]:04X} P2={guest.held()[1]:04X}')

    # battle setup barrier: different random states before, same after
    host.w32(RNG, 0x11111111); guest.w32(RNG, 0x22222222)
    both(A, B, A.sym('link_setup'), B.sym('link_setup'))
    check(host.r32(RNG) == guest.r32(RNG) == 0x11111111, f'setup: guest took the host random state ({guest.r32(RNG):08X})')
    check(A.r32(A.sym('link_phase')) == 2 == B.r32(B.sym('link_phase')), 'setup: both in battle phase')

    # VSyncs before the battle runs: neutral input
    for i in range(3): A.run(A.sym('link_tick'))
    for i in range(7): B.run(B.sym('link_tick'))
    check(A.held() == (0, 0) and B.held() == (0, 0), 'pre-battle: nothing pressed on both')

    # lockstep battle ticks, consoles drifting in timing
    A.w8(GAME_MODE, 9); B.w8(GAME_MODE, 9)
    bad = 0
    for t in range(200):
        ph, pg = rng.getrandbits(16), rng.getrandbits(16)
        host.set_pad(ph); guest.set_pad(pg)
        # one console runs ahead a variable amount before the other starts
        first, second = (A, B) if t % 3 else (B, A)
        first.call(first.sym('link_tick'))
        for _ in range(rng.randrange(1, 30)): first.step(500)
        second.call(second.sym('link_tick'))
        while not (first.step() & second.step()): pass
        if not (host.held() == guest.held() == (ph, pg)): bad += 1
        # game logic would now advance the random state identically
        for c in (A, B): c.w32(RNG, (c.r32(RNG) * 0x41C64E6D + 0x3039) & 0xFFFFFFFF)
    check(bad == 0, f'battle: 200 ticks, both consoles fed identical buttons every tick ({bad} bad)')
    check(A.r32(A.sym('link_desyncs')) == 0 and B.r32(B.sym('link_desyncs')) == 0, 'battle: no random-state mismatches')

    # a real desync is noticed
    guest.w32(RNG, guest.r32(RNG) ^ 0x00FF00)
    both(A, B, A.sym('link_tick'), B.sym('link_tick'))
    check(A.r32(A.sym('link_desyncs')) == 1, 'desync check: a different random state is counted')

    # battle ends: back to menus
    A.w8(GAME_MODE, 3); B.w8(GAME_MODE, 3)
    A.run(A.sym('link_tick')); B.run(B.sym('link_tick'))
    check(A.r32(A.sym('link_phase')) == 1 == B.r32(B.sym('link_phase')), 'battle end: both back in menu phase')

    # partner unplugged mid-battle: no hang
    A.w32(A.sym('link_phase'), 2); A.w32(A.sym('link_started'), 1); A.w8(GAME_MODE, 9)
    B.ctrl = 0
    A.run(A.sym('link_tick'))
    check(A.r32(A.sym('link_phase')) == 1, 'unplugged: gives up and returns to the menus')
    print('ALL PASS' if ok else 'SOME FAILED')
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
