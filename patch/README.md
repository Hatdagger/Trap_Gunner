# Link-cable patch work

Assembly for the Trap Gunner link-cable versus patch. Plan and findings:
`docs/LINK_CABLE_NOTES.md`.

| File | What |
|---|---|
| `sio1_defs.asm` | SIO1 (link port) register names and settings |
| `sio1.asm` | Polled SIO1 driver: `sio_init`, `sio_try_send`, `sio_try_recv`, `sio_take_errors`, `sio_status`. MIPS ABI, only t0-t1 / v0 / a0, so the game patch can call it |
| `linktest/` | Standalone ping test (PS-X EXE + bootable bin/cue), no SDK or BIOS calls |
| `game/link.asm` | The game patch, version 1 (below). `game/build.sh your/SLUS_006.79` makes `TRAPLINK.EXE` |

## Link test

Both consoles run the same program. Every frame each one sends a counting
byte over the link port and reads what the other sent. On screen:

| Line | Meaning |
|---|---|
| LINK OK (green) | Bytes from the other console arrived in the last half second |
| WAITING FOR DATA (yellow) | The other side is holding the line ready (CTS), but nothing arrives |
| NO LINK: CHECK CABLE (red) | No CTS: cable missing, wrong wiring, or the other console is not running the test |
| CTS / DSR | The other console's RTS / DTR as seen here (1 = connected and running) |
| SENT / RECEIVED | Bytes sent and received, hex. On a good link RECEIVED tracks the other screen's SENT |
| LOST | Gaps in the other side's sequence (expect one if the other console restarts) |
| ERRORS | Parity / overrun / framing errors from the port |
| LAST BYTE | Last sequence byte received |

The block at the bottom moves every frame, so a frozen screen is easy to spot.

### Running it

- **MiSTer (link-cable PSX core):** copy `LINKTEST.EXE` to both units, set
  the core's Link Cable option (Type A on one, Type B on the other, or
  Custom on both for a dedicated cable), then OSD > Load Exe on both.
- **Real PS1 or anything that boots discs:** burn or load `LINKTEST.cue`.
  The image has no license data, so it needs a modded console or an ODE.

### Building

`linktest/build.sh` (needs armips and mkpsxiso). `tools/linktest_sim.py
LINKTEST.EXE out` runs two copies linked by a simulated cable (Python +
unicorn, numpy, Pillow) and saves a screenshot of each; `--no-peer` and
`--late N` test a missing or late second console. The simulation models
only the hardware this test touches, so it checks the logic, not real
cable timing.

## Game patch, version 1

What it does, on two consoles joined by a cable, both running the patched game:

- **Menus:** each console sends its pad to the other every frame. The
  console picked as host (automatic) is player 1 on both screens, the
  other is player 2. Both players drive the same menus from their own
  console.
- **Battle setup:** the host sends its random number state; the guest
  copies it.
- **Battle:** lockstep. Every game tick both consoles swap buttons and feed
  the game the same pair; nobody runs ahead. Each tick also compares a
  checksum of the random state (`link_desyncs` counts mismatches).
- Both consoles still show the stock split screen. That is deliberate for
  this version: **the two screens should look identical** all match long.
  Any difference means the games drifted apart.
- No cable or no partner: the game plays as stock.

Hooks (all in the original EXE): boot pad init 0x800156AC, VBLANK pad
reader 0x8001546C, game VSync 0x800BD578, battle setup 0x80028100. Code
and data live in the two never-called routines at 0x800922E0 and
0x80083DD0.

`tools/link_patch_sim.py TRAPLINK.EXE link.sym` runs the patch's own code
on two simulated consoles (menus, setup, 200 lockstep ticks with timing
drift, a forced desync, battle end, unplugged cable). It does not run the
rest of the game.

### Testing on two SuperStations (no discs needed)

1. On both: the link-cable PSX core, Link Cable set as for the link test.
2. Run `LINKTEST.EXE` first and get LINK OK on both screens.
3. On both: load the original Trap Gunner disc image (Load CD), then
   OSD > Load Exe > `TRAPLINK.EXE`. The core runs the patched program
   while the game disc stays mounted for its data.
4. On each console use only its own controller in port 1. Go to VS mode,
   2P (VS MAN), pick characters and a stage together, and play.
5. Watch both screens side by side: they should match exactly. Note
   anything that differs and when.

Burn discs for real PS1s only after this passes.
