# Trap Gunner on Android

An arm64 APK of the same recompiled game the PC builds ship, with the
launcher menu, netplay (online and LAN), the 60 fps mod and the other bundled
mods. Built by `.github/workflows/android.yml`.

## Installing

1. Download `TrapGunner-<version>-arm64.apk` from the workflow run (Actions >
   Android APK > the run > Artifacts) or from the `android-preview`
   pre-release when one is published, and install it (allow installs from
   your browser/file manager when Android asks).
2. Open **Trap Gunner**. The first time, it asks for your disc image: pick the
   `.cue` **together with all of its `.bin` track files** in one go (multi-track
   Redump dumps are what the project needs), or a single `.chd`. The files are
   copied into the app's private storage.
3. The game's own system menu opens, exactly as on PC.

To switch to another dump later, long-press the app icon and choose
**Change disc**.

Every APK is signed with the same key, so a newer build installs over the old
one and keeps the imported disc, memory cards and settings.

## Controls

Any controller Android sees (USB, Bluetooth, DualShock/DualSense, Xbox) is
player 1. With no controller connected an on-screen PlayStation pad appears;
it disappears when a controller is plugged in and comes back when it is
removed. The Back button acts as Escape (the system menu).

## How the port is put together

The psxrecomp and recomp-ui submodules are not modified; every change is
made at configure time by `cmake/tg_android.cmake`, like the PC overlays in
`cmake/tg_framework_overlay.cmake`.

| Piece | Where | What |
|---|---|---|
| Build | `cmake/tg_android.cmake` | Patched copy of `runtime.cmake`: the game is `libmain.so` (SDL's activity loads it), SDL3 is `libSDL3.so`, GLES 3 + EGL replace desktop GL. No Vulkan/OpenXR. |
| Fibers | `android/src/psx_fiber_aarch64.c` | Android's libc has no `ucontext`; a small AArch64 context switch replaces `psx_fiber.c`. |
| Renderer | `android/src/tg_gles_compat.{h,c}` | Force-included into `gpu_gl_renderer.c`. Rewrites the GLSL 330 shaders to GLSL ES 3.00 at `glShaderSource` (affine `noperspective` varyings emulated exactly; dual-source blending through `GL_EXT_blend_func_extended`), and shims the few desktop-only calls (BGRA, 16-bit integer readbacks, `glGetTexImage`, `glClearDepth`, sRGB toggle). |
| Entry | `android/src/tg_android_main.c` | Points the runtime at the app's files folder (its "exe folder"), sends its log to logcat and `runtime.log`, maps Back to Escape. |
| Touch | `android/src/tg_touch_pad.{h,c}` | On-screen pad as an SDL virtual gamepad, drawn over each frame at the renderer's swap. |
| App | `android/app` | `SetupActivity` (unpacks `payload.zip`, imports the disc) and `GameActivity` (SDL). |

Code the PC builds compile from the player's disc at run time (overlays) runs
on the runtime's interpreter on Android, which has no compiler on the device.

### Testing the GLES path on a PC

`-DTG_GLES_DESKTOP_TEST=ON` builds the desktop runtime through the same GLES
path, on Mesa's GLES driver. Useful variables:

- `TG_GLES_EMULATE=1` takes the code paths phone GPUs take (affine
  interpolation emulated even where the driver has the extension);
- `TG_GLES_DUMP_SHADERS=<dir>` writes every rewritten shader there;
- `TG_TOUCH_FORCE=1` draws the touch pad even with a controller connected.

### Logs

`runtime.log` (and `runtime.prev.log`) in the app's files folder, and logcat
under the tag `TrapGunner`.
