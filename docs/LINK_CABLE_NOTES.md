# Trap Gunner (USA, SLUS-00679): real-PS1 link-cable versus, RE notes

Goal: a disc patch for the original game so two PS1s joined by a link cable
play VS with each console drawing its own player's full-screen WIDE view
(the recomp's online versus, see SPLITSCREEN_NOTES.md). Target: real
hardware first; MiSTer later.

Sources: the code in `generated/` (`tools/re/tg_static.py` rebuilds the
instruction words and direct call graph from it) and the user's own dump of
SLUS_006.79 (sha256 matches disc_probe.json; never commit it), scanned with
`tools/re/tg_caves.py`.
Items marked **verify** need a debugger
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
| 0x80108A8C (gp+0x18) | Its state. Starts at 1 (EXE data). The only store in the EXE is inside rand itself: never reseeded |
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

EXE layout (header + crt0 at 0x8009E1BC): one 0xF9800-byte image at
0x80010000. Code to 0x800FFC10, then data; bss 0x801093A0..0x8013C2F8 is
zeroed by crt0 (it overlaps the last 0x460 bytes of the image). Heap from
0x8013C2FC to 0x801F8000, stack reserve 0x8000 under 0x801FFFF0. The game
keeps fixed buffers up to at least 0x801F1000 (table at 0x80108C10), so the
top of RAM is not safely free. The image has no filler runs; every file the
EXE names is data (PAK/MOT/SND/STR/XA), so there are no code overlays.

`tools/re/tg_caves.py` finds 0x5BE0 bytes of code that nothing references
(no jal/j/branch, no built address, no pointer word anywhere in the EXE),
in 91 runs. The two largest:

| Range | Size | What it is |
|---|---|---|
| **0x800922E0..0x80092AE0** | 0x800 | Object routine (a0, a1 with a1+0x110, table 0x800D10FC). Its siblings (0x80076E7C, 0x8008358C, 0x80091B3C, 0x80096114) are each called once by their owner; this one has no caller |
| **0x80083DD0..0x800844B4** | 0x6E4 | Same family, also never called |

Together 0xEE4 bytes (about 3.8 KB), more than the ~1.5 KB the patch needs:
driver + exchange in the first, hooks in the second. Before relying on
them: fill both ranges with `break` instructions, play menus, story, VS
and options in PCSX-Redux, and confirm nothing traps.

## Hooks reused from the recomp (addresses in the original EXE)

| Hook | Address | Link-mode action |
|---|---|---|
| HUD TIM load from battle setup | 0x800151E0, ra 0x80028EB8 / 0x800282C4 | layout byte gp+0xA = 0, load WIDE TIM 0x800F541C |
| View-player bytes | 0x80108A9C / 0x80108A9D | (local, remote) around draw tasks 6, 10-14 only |
| HUD player mask | gp+0x8 (0x80108A7C) | local bit only during 0x8005CA7C / 0x8005D0D4 |
| Camera state setter | 0x80031014 | states 3, 4 -> 2 in a linked 2-human battle |
| Game mode | 0x801093CC | 9 = VS battle running; used for barriers |

## Next steps

1. PCSX-Redux: run the `break`-fill test on the two caves above.
2. PCSX-Redux: break on 0x8001546C and 0x800BD578 to confirm the 60 Hz
   callback vs. 30 fps tick, and watch gp+0x18 across menus.
3. Write the SIO1 driver and a ping test patch into 0x800922E0 (armips over
   the EXE, rebuild the disc with mkpsxiso), and test on two PS1s.
