#!/bin/sh
# Patch your own SLUS_006.79 with the link-cable code.
# usage: patch/game/build.sh path/to/SLUS_006.79   -> patch/game/TRAPLINK.EXE
set -e
cd "$(dirname "$0")"
cp "$1" SLUS_006.79
${ARMIPS:-armips} link.asm -sym link.sym
mv SLUS_006.79.linked TRAPLINK.EXE
rm SLUS_006.79
echo "TRAPLINK.EXE ready"
# Check the link logic on two simulated consoles:
#   python3 ../../tools/link_patch_sim.py TRAPLINK.EXE link.sym
