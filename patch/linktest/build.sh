#!/bin/sh
# Builds LINKTEST.EXE and a bootable LINKTEST.bin/.cue.
# Needs armips and mkpsxiso on PATH (or ARMIPS / MKPSXISO set).
set -e
cd "$(dirname "$0")"
${ARMIPS:-armips} linktest.asm
python3 ../../tools/mkpsxexe.py linktest.bin LINKTEST.EXE
printf 'BOOT = cdrom:\\LINKTEST.EXE;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFF00\r\n' > SYSTEM.CNF
${MKPSXISO:-mkpsxiso} -y linktest_disc.xml
