/*
 * tg_touch_pad.h — on-screen PlayStation pad for touch screens (Android).
 *
 * The pad is an SDL virtual gamepad, so the runtime sees an ordinary
 * controller and nothing in the framework changes. It exists only while no
 * physical controller is connected (plug one in and the touch pad steps
 * aside; unplug it and the touch pad comes back). It is drawn on top of each
 * game frame just before the swap (tg_touch_pad_swap_window, reached from the
 * renderer's one SDL_GL_SwapWindow call through tg_gles_compat.h).
 */
#ifndef TG_TOUCH_PAD_H
#define TG_TOUCH_PAD_H

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

void tg_touch_pad_init(void);
bool tg_touch_pad_swap_window(SDL_Window *window);

#ifdef __cplusplus
}
#endif

#endif
