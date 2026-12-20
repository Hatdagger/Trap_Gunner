#!/usr/bin/env python3
"""Find code in the boot EXE that nothing references (patch-space candidates).

usage: tools/re/tg_caves.py path/to/SLUS_006.79   (your own dump; never commit it)

A function counts as referenced if any jal/j/branch targets it, any lui+addiu/
ori/load pair builds its address, or any aligned word of the EXE equals it
(jump tables, callback pointers). Functions are cut at `jr ra` + delay slot.
Code reached only from files loaded later (none known for this game) or by a
computed address would be missed: confirm a cave in an emulator by filling it
with `break` instructions and playing menus, VS and story before using it.
"""
import struct, sys

d = open(sys.argv[1], 'rb').read()
assert d[:8] == b'PS-X EXE'
B = struct.unpack_from('<I', d, 0x18)[0]
img = d[0x800:]
E = B + len(img)
CODE_END = 0x800FFC10  # code then data; data starts here in SLUS-00679
W = lambda a: struct.unpack_from('<I', img, a - B)[0]
s16 = lambda v: v - 0x10000 if v & 0x8000 else v

refs, lui = set(), {}
for a in range(B, CODE_END, 4):
    w = W(a); op = w >> 26; rs = (w >> 21) & 31
    if op in (2, 3): refs.add((a & 0xF0000000) | ((w & 0x3FFFFFF) << 2))
    if op in (1, 4, 5, 6, 7): refs.add(a + 4 + s16(w & 0xFFFF) * 4)
    if op == 0xF: lui[(w >> 16) & 31] = (w & 0xFFFF) << 16
    elif op == 0xD and rs in lui: refs.add(lui[rs] | (w & 0xFFFF))
    elif op in (9, 0x20, 0x21, 0x23, 0x24, 0x25, 0x28, 0x29, 0x2B) and rs in lui:
        refs.add((lui[rs] + s16(w & 0xFFFF)) & 0xFFFFFFFF)
    if op == 0 and (w & 0x3F) == 8: lui = {}
for a in range(B, E, 4): refs.add(W(a))

JR_RA = 0x03E00008
cuts = [a for a in range(B + 8, CODE_END, 4) if W(a - 8) == JR_RA]
runs = []
for i, s in enumerate(cuts):
    e = cuts[i + 1] if i + 1 < len(cuts) else CODE_END
    r = s
    while r < e and W(r) == 0: r += 4
    if r < e and not any(x in refs for x in range(s, r + 4, 4)):
        if runs and runs[-1][1] >= r - 0x10: runs[-1][1] = e
        else: runs.append([r, e])
runs.sort(key=lambda x: x[0] - x[1])
print(f'{sum(e - s for s, e in runs):#x} bytes unreferenced in {len(runs)} runs; largest:')
for s, e in runs[:12]: print(f'  {s:08X}..{e:08X}  {e - s:#6x}')
