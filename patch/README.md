# Link-cable patch work

Assembly for the Trap Gunner link-cable versus patch. Plan and findings:
`docs/LINK_CABLE_NOTES.md`.

| File | What |
|---|---|
| `sio1_defs.asm` | SIO1 (link port) register names and settings |
| `sio1.asm` | Polled SIO1 driver: `sio_init`, `sio_try_send`, `sio_try_recv`, `sio_take_errors`, `sio_status`. MIPS ABI, only t0-t1 / v0 / a0, so the game patch can call it |
| `linktest/` | Standalone ping test (PS-X EXE + bootable bin/cue), no SDK or BIOS calls |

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
