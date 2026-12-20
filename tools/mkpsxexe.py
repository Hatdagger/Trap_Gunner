#!/usr/bin/env python3
"""Wrap a raw MIPS binary (loaded at 0x80010000) in a PS-X EXE header.

usage: tools/mkpsxexe.py in.bin OUT.EXE [load_addr] [entry] [stack]
"""
import struct, sys

src, dst = sys.argv[1], sys.argv[2]
load = int(sys.argv[3], 0) if len(sys.argv) > 3 else 0x80010000
entry = int(sys.argv[4], 0) if len(sys.argv) > 4 else load
stack = int(sys.argv[5], 0) if len(sys.argv) > 5 else 0x801FFF00
body = open(src, 'rb').read()
body += b'\0' * (-len(body) % 2048)
hdr = bytearray(2048)
hdr[0:8] = b'PS-X EXE'
struct.pack_into('<IIII', hdr, 0x10, entry, 0, load, len(body))
struct.pack_into('<II', hdr, 0x30, stack, 0)
hdr[0x4C:0x4C + 55] = b'Sony Computer Entertainment Inc. for North America area'
open(dst, 'wb').write(bytes(hdr) + body)
print(f'{dst}: {len(body):#x} bytes at {load:#010x}, entry {entry:#010x}')
