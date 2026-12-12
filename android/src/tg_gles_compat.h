/*
 * tg_gles_compat.h — run the framework's desktop-GL 3.3 renderer on OpenGL ES 3.
 *
 * Force-included (cmake/tg_android.cmake) into the GL translation units when
 * TG_GLES is defined: always on Android, and on a desktop build configured
 * with -DTG_GLES_DESKTOP_TEST=ON so the same path can be exercised against
 * Mesa's GLES driver.
 *
 * The framework source is never edited for this. Every difference is
 * absorbed here:
 *   - entry points looked up by name (SDL_GL_GetProcAddress) are mapped to
 *     their ES names or EXT spellings, or to stubs where ES has nothing;
 *   - shader source is rewritten from GLSL 330 to GLSL ES 3.00 at the one
 *     glShaderSource call (tg_gles_shader_source);
 *   - the handful of desktop-only calls the renderer makes directly
 *     (glClearDepth, glGetTexImage, BGRA uploads/readbacks, 16-bit integer
 *     readbacks, the sRGB framebuffer switch) go through shims.
 */
#ifndef TG_GLES_COMPAT_H
#define TG_GLES_COMPAT_H

#ifdef TG_GLES

/* Inside the framework's renderer, SDL must come through psx_sdl.h (it sets
 * SDL3's old-name compatibility before the first SDL include). */
#if defined(TG_GLES_REDIRECT) && defined(PSX_SDL3)
#  include "psx_sdl.h"
#else
#  include <SDL3/SDL.h>
#endif
#include <SDL3/SDL_opengl.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Name-mapping lookup used in place of SDL_GL_GetProcAddress. */
SDL_FunctionPointer tg_gles_get_proc(const char *name);

/* One-time context setup: logs the ES version/extensions, records what the
 * shader rewriter may rely on. Called lazily from tg_gles_get_proc. */
void tg_gles_context_ready(void);

/* SDL GL attributes for an ES 3 context (3.2 preferred, 3.0 accepted). */
void tg_gles_set_context_attributes(void);

void      tg_gles_clear_depth(double d);
void      tg_gles_read_pixels(GLint x, GLint y, GLsizei w, GLsizei h,
                              GLenum format, GLenum type, void *pixels);
void      tg_gles_get_tex_image(GLenum target, GLint level, GLenum format,
                                GLenum type, void *pixels);
void      tg_gles_tex_image_2d(GLenum target, GLint level, GLint internal,
                               GLsizei w, GLsizei h, GLint border,
                               GLenum format, GLenum type, const void *pixels);
void      tg_gles_tex_sub_image_2d(GLenum target, GLint level, GLint x, GLint y,
                                   GLsizei w, GLsizei h, GLenum format,
                                   GLenum type, const void *pixels);
void      tg_gles_get_tex_level_parameteriv(GLenum target, GLint level,
                                            GLenum pname, GLint *out);
void      tg_gles_enable(GLenum cap);
void      tg_gles_disable(GLenum cap);
GLboolean tg_gles_is_enabled(GLenum cap);

/* Shader rewriting, exposed for the offline validator (tests/). Returns a
 * malloc'd ES source (caller frees), or NULL when src needs no change. */
char *tg_gles_rewrite_shader(GLenum type, const char *src);

#ifdef __cplusplus
}
#endif

/* Only the translation units that opt in get the call redirections. */
#ifdef TG_GLES_REDIRECT
#  define SDL_GL_GetProcAddress     tg_gles_get_proc
#  define glClearDepth              tg_gles_clear_depth
#  define glReadPixels              tg_gles_read_pixels
#  define glGetTexImage             tg_gles_get_tex_image
#  define glTexImage2D              tg_gles_tex_image_2d
#  define glTexSubImage2D           tg_gles_tex_sub_image_2d
#  define glGetTexLevelParameteriv  tg_gles_get_tex_level_parameteriv
#  define glEnable                  tg_gles_enable
#  define glDisable                 tg_gles_disable
#  define glIsEnabled               tg_gles_is_enabled
   /* The renderer's one swap: draw the touch pad over the frame first. */
#  include "tg_touch_pad.h"
#  define SDL_GL_SwapWindow         tg_touch_pad_swap_window
#endif

#endif /* TG_GLES */
#endif /* TG_GLES_COMPAT_H */
