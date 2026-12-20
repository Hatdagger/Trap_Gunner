#!/usr/bin/env python3
"""Static look at the boot EXE's code, rebuilt from generated/ (no disc needed).

The recompiled C carries every non-branch instruction word as a comment
("/* 0x8002CF44: 0x00003810 */") and every call as "jal link" + "jal -> X".
This rebuilds a partial disassembly and a direct call graph from them.
Branches, jumps and the data section are not in generated/: for those, use
the real SLUS_006.79 in Ghidra.

usage: tools/re/tg_static.py OUT_DIR      (capstone optional, for all.asm)
writes OUT_DIR/insns.txt, OUT_DIR/calls.txt, OUT_DIR/all.asm and prints
which battle draw / camera / HUD routines reach the game RNG.
"""
import bisect, collections, glob, os, re, sys

GEN = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'generated')
out = sys.argv[1] if len(sys.argv) > 1 else 're_out'
os.makedirs(out, exist_ok=True)
srcs = sorted(glob.glob(os.path.join(GEN, 'SLUS_006.79_full_*.c')))

ins = {}
word = re.compile(r'/\* 0x(800[0-9A-F]{5}): 0x([0-9A-F]{8}) \*/')
link = re.compile(r'gpr\[31\] = 0x([0-9A-F]{8})u;\s*/\* jalr? link')
tgt = re.compile(r'jal -> 0x([0-9A-F]{8})|func_([0-9A-F]{8})\(cpu|(CPS jalr)')
calls = []
for f in srcs:
    s = open(f).read()
    for m in word.finditer(s):
        ins[int(m.group(1), 16)] = int(m.group(2), 16)
    for m in link.finditer(s):
        t = tgt.search(s, m.end(), m.end() + 3000)
        dst = (t.group(1) or t.group(2)) if t and not t.group(3) else 'indirect'
        calls.append((int(m.group(1), 16) - 8, dst))

with open(os.path.join(out, 'insns.txt'), 'w') as o:
    for a in sorted(ins): o.write(f'{a:08x}: {ins[a]:08x}\n')
with open(os.path.join(out, 'calls.txt'), 'w') as o:
    for a, t in sorted(calls): o.write(f'{a:08x} {t}\n')

try:
    import capstone
    md = capstone.Cs(capstone.CS_ARCH_MIPS, capstone.CS_MODE_MIPS32 + capstone.CS_MODE_LITTLE_ENDIAN)
    with open(os.path.join(out, 'all.asm'), 'w') as o:
        prev = None
        for a in sorted(ins):
            if prev is not None and a != prev + 4: o.write('----\n')
            d = list(md.disasm(ins[a].to_bytes(4, 'little'), a))
            o.write(f'{a:08x}: {ins[a]:08x}  ' + (f'{d[0].mnemonic} {d[0].op_str}' if d else '.word') + '\n')
            prev = a
except ImportError:
    print('capstone not installed: skipped all.asm (pip install capstone)')

# Function starts = direct call targets + Ghidra seeds (the .ranges F list also
# holds split pieces of one function, which would cut its calls off).
seeds = os.path.join(GEN, '..', 'seeds', 'ghidra_funcs.txt')
F = sorted({int(t, 16) for _, t in calls if t != 'indirect'} |
           {int(l, 16) for l in open(seeds) if l.strip().startswith('0x')})
owner = lambda a: F[bisect.bisect_right(F, a) - 1]
g, indirect = collections.defaultdict(set), set()
for a, t in calls:
    if t == 'indirect': indirect.add(owner(a))
    else: g[owner(a)].add(int(t, 16))

def reach(root):
    seen, st = {root}, [root]
    while st:
        for t in g[st.pop()]:
            if t not in seen: seen.add(t); st.append(t)
    return seen

RAND = 0x80015070  # game rand(): state at gp+0x18 (0x80108A8C)
print(len(ins), 'instruction words,', len(calls), 'call sites')
for name, fn in [('draw per view', 0x8003C8B4), ('HUD panel', 0x8005CA7C), ('HUD next', 0x8005D0D4),
                 ('blink 6', 0x8003CCF0), ('blink 4', 0x8003CF58), ('camera follow', 0x8002BE20),
                 ('camera setter', 0x80031014), ('battle loop', 0x80014C04)]:
    s = reach(fn)
    print(f'{name:14s} {fn:08X}: {len(s):3d} funcs, rand={"YES" if any(RAND in g[x] for x in s) else "no"}'
          f'{", has indirect calls" if s & indirect else ""}')
