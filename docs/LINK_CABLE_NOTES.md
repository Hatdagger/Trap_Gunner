# Trap Gunner (USA, SLUS-00679): real-PS1 link-cable versus, RE notes

Goal: a disc patch for the original game so two PS1s joined by a link cable
play VS with each console drawing its own player's full-screen WIDE view
(the recomp's online versus, see SPLITSCREEN_NOTES.md). Target: real
hardware first; MiSTer later.

Everything below comes from static analysis of the code in `generated/`
(no disc, no data section, no overlays). `tools/re/tg_static.py` rebuilds
the instruction words, a disassembly and the direct call graph from it.
Items marked **verify** need the real EXE in Ghidra or a debugger
(PCSX-Redux / no$psx).

## Controllers

| Address | What |
|---|---|
| 0x800156AC | Pad init, called once from boot (0x80014BC4) |
| 0x800C9AB8 | `PadInitDirect`-style init (libpad): raw buffers 0x80119A38 (port 1) and 0x80119A5A (port 2), 0x22 bytes each. **verify** name |
| 0x800C7E18 | Called twice: (0x00, 0x80119AA9, 2) and (0x10, 0x80119ABD, 2): actuator (vibration) setup per port, `PadSetAct`-like |
| 0x800C79D8 | Pad start (`PadStartCom`-like) |
| 0x800BD838 | Called with 0x8001546C: installs the pad reader as an interrupt callback, most likely VSync. **verify** |
| 0x8001546C | **Pad reader**, runs from that callback (60 Hz, not once per 30 fps tick) |

Raw buffer (per port, 0x22 bytes): +0 status (0 = OK), +1 type (0x41 digital,
0x73 analog), +2 / +3 button bytes, active low.

The reader turns them into per-player blocks at **0x80119A98 + 0x14 * port**:

| Offset | Size | Meaning |
|---|---|---|
| +0x00 | u16 | Buttons held now, active high: `~((raw[2] << 8) | raw[3])` |
| +0x02, +0x04 | u16 | Previous two samples (history shifts every call) |
| +0x0F | u8 | Controller present / kind |
| +0x10 | u8 | Counter |
| +0x11 | u8[2] | Actuator values (port 1 0x80119AA9, port 2 0x80119ABD) |

Then 0x80119AC0 (block + 0x28) = OR of both players' held words and
0x80119ACF = OR of the presence bytes (menus accept either pad).

Game logic reads these blocks all over (0x8001C5D8, 0x8002AA34..0x8002B394
battle input, etc.). It never touches the raw buffers.

**Consequence for lockstep.** Input is sampled in an interrupt at 60 Hz, and
the edge history (+2, +4) moves at 60 Hz too, while battle logic runs at
30 fps. Two consoles will therefore not see the same history even with
the same buttons. The patch must:

1. Stop the callback from writing the player blocks while linked (patch
   0x8001546C to return early, or skip its block writes).
2. Once per logic tick, at the return of the game's VSync (0x800BD578, the
   same hook the recomp uses), exchange the local held word over SIO1 and
   run the block update itself with the agreed words: host = (local,
   remote), guest = (remote, local). Port 1 is always the local pad.

## Random numbers

| Address | What |
|---|---|
| 0x80015070 | Game `rand()`: LCG `s = s * 0x41C64E6D + 0x3039`, returns `(s >> 16) & 0x7FFF` |
| 0x80108A8C (gp+0x18) | Its state. The only store in main-EXE code is inside rand itself: never reseeded there. Initial value from the data section. **verify** in overlays |
| 0x8009E2B8 / 0x8009E2E8 | libc `rand` / `srand`, state 0x80136B20. libc rand has one caller (0x80075258) |

The game RNG is called from 359 sites in 145 functions. Because it is never
reseeded, its state at battle start depends on everything that ran before
(attract mode, menus), so the two consoles will differ. Fix: at the battle
start barrier the host sends its gp+0x18 (and the libc seed) and both write
them before the battle tasks are created.

Per-view code does **not** call rand directly: the per-view draw
0x8003C8B4, HUD routines 0x8005CA7C / 0x8005D0D4, blink helpers
0x8003CCF0 / 0x8003CF58, camera follow 0x8002BE20 and camera setter
0x80031014. That is what lets each console draw a different view without
the logic drifting apart. 0x8003C8B4 does make indirect calls, and the task
state handlers are reached through jump tables held in data, so this is
direct calls only. **verify** with a debugger breakpoint on 0x80015070
while only drawing.

## Free space for patch code

Not settled from here: the data section (0x800FFC10..0x80109800) and the
overlays are not in `generated/`. Unreached-code scans are unreliable
because battle setup and task handlers are reached through pointers.
Candidates to check with the real EXE and a RAM watch over a full match:

- 0x800CADFC..0x800CB560 (0x764 bytes): a hole in the recompiled code with
  no instruction words. Could be data or dead code. **verify**
- Between the battle packet buffers' end (0x801EC000 per
  SPLITSCREEN_NOTES) and the stack (0x801FFFF0). **verify** stack depth
- Debug / unused library functions found in Ghidra with no xrefs at all.

Budget: about 1.5 KB code (SIO1 driver, exchange, barrier, block update,
view-byte and HUD-mask hooks) plus about 64 bytes of data.

## Hooks reused from the recomp (addresses in the original EXE)

| Hook | Address | Link-mode action |
|---|---|---|
| HUD TIM load from battle setup | 0x800151E0, ra 0x80028EB8 / 0x800282C4 | layout byte gp+0xA = 0, load WIDE TIM 0x800F541C |
| View-player bytes | 0x80108A9C / 0x80108A9D | (local, remote) around draw tasks 6, 10-14 only |
| HUD player mask | gp+0x8 (0x80108A7C) | local bit only during 0x8005CA7C / 0x8005D0D4 |
| Camera state setter | 0x80031014 | states 3, 4 -> 2 in a linked 2-human battle |
| Game mode | 0x801093CC | 9 = VS battle running; used for barriers |

## Next steps

1. Load SLUS_006.79 into Ghidra (ghidra_psx_ldr) and check every **verify**.
2. In PCSX-Redux: break on 0x8001546C and 0x800BD578 to confirm the 60 Hz
   callback vs. 30 fps tick, and watch gp+0x18 across menus.
3. Pick the code cave, then write the SIO1 driver and a ping test patch
   (armips over the EXE, rebuild with mkpsxiso).
