/*
 * tg_gles_compat.c — see tg_gles_compat.h.
 *
 * This file is compiled WITHOUT the redirect macros, and reaches every GL
 * entry point through SDL_GL_GetProcAddress, so it links the same way on
 * Android (libGLESv3) and on a desktop GLES test build (GLVND + Mesa).
 */
#include "tg_gles_compat.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#define TG_GL_RED_INTEGER                    0x8D94
#define TG_GL_RGBA_INTEGER                   0x8D99
#define TG_GL_PIXEL_PACK_BUFFER_BINDING      0x88ED
#define TG_GL_PIXEL_UNPACK_BUFFER_BINDING    0x88EF
#define TG_GL_PACK_ROW_LENGTH                0x0D02
#define TG_GL_PACK_SKIP_ROWS                 0x0D03
#define TG_GL_PACK_SKIP_PIXELS               0x0D04
#define TG_GL_UNPACK_ROW_LENGTH              0x0CF2
#define TG_GL_UNPACK_SKIP_ROWS               0x0CF3
#define TG_GL_UNPACK_SKIP_PIXELS             0x0CF4
#define TG_GL_IMPLEMENTATION_COLOR_READ_TYPE   0x8B9A
#define TG_GL_IMPLEMENTATION_COLOR_READ_FORMAT 0x8B9B
#define TG_GL_READ_FRAMEBUFFER               0x8CA8
#define TG_GL_READ_FRAMEBUFFER_BINDING       0x8CAA
#define TG_GL_COLOR_ATTACHMENT0              0x8CE0
#define TG_GL_FRAMEBUFFER_SRGB               0x8DB9
#define TG_GL_TEXTURE_BINDING_2D             0x8069
#define TG_GL_VERTEX_SHADER                  0x8B31
#define TG_GL_FRAGMENT_SHADER                0x8B30
#define TG_GL_SHADER_TYPE                    0x8B4F
#define TG_GL_NUM_EXTENSIONS                 0x821D

#if defined(__ANDROID__)
#  include <android/log.h>
#  define TG_LOG(...) __android_log_print(ANDROID_LOG_INFO, "TrapGunner", __VA_ARGS__)
#else
#  define TG_LOG(...) do { fprintf(stderr, "tg_gles: " __VA_ARGS__); fputc('\n', stderr); } while (0)
#endif

/* ---- raw entry points ---------------------------------------------------- */
typedef void   (APIENTRY *tg_pfn_clear_depthf)(GLfloat);
typedef void   (APIENTRY *tg_pfn_read_pixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
typedef void   (APIENTRY *tg_pfn_tex_image_2d)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
typedef void   (APIENTRY *tg_pfn_tex_sub_image_2d)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);
typedef void   (APIENTRY *tg_pfn_get_integerv)(GLenum, GLint *);
typedef void   (APIENTRY *tg_pfn_pixel_storei)(GLenum, GLint);
typedef void   (APIENTRY *tg_pfn_enable)(GLenum);
typedef GLboolean (APIENTRY *tg_pfn_is_enabled)(GLenum);
typedef void   (APIENTRY *tg_pfn_get_tex_level_parameteriv)(GLenum, GLint, GLenum, GLint *);
typedef void   (APIENTRY *tg_pfn_gen_framebuffers)(GLsizei, GLuint *);
typedef void   (APIENTRY *tg_pfn_bind_framebuffer)(GLenum, GLuint);
typedef void   (APIENTRY *tg_pfn_framebuffer_texture_2d)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef void   (APIENTRY *tg_pfn_delete_framebuffers)(GLsizei, const GLuint *);
typedef void   (APIENTRY *tg_pfn_shader_source)(GLuint, GLsizei, const GLchar *const *, const GLint *);
typedef void   (APIENTRY *tg_pfn_get_shaderiv)(GLuint, GLenum, GLint *);
typedef const GLubyte *(APIENTRY *tg_pfn_get_string)(GLenum);
typedef const GLubyte *(APIENTRY *tg_pfn_get_stringi)(GLenum, GLuint);
typedef void   (APIENTRY *tg_pfn_bind_frag_data_location_indexed)(GLuint, GLuint, GLuint, const GLchar *);

static struct {
    int ready;
    int major, minor;
    int has_blend_func_extended;   /* GL_EXT_blend_func_extended */
    int has_noperspective;         /* GL_NV_shader_noperspective_interpolation */
    int has_bgra_texture;          /* GL_EXT_texture_format_BGRA8888 (logged only) */
    tg_pfn_clear_depthf      clear_depthf;
    tg_pfn_read_pixels       read_pixels;
    tg_pfn_tex_image_2d      tex_image_2d;
    tg_pfn_tex_sub_image_2d  tex_sub_image_2d;
    tg_pfn_get_integerv      get_integerv;
    tg_pfn_pixel_storei      pixel_storei;
    tg_pfn_enable            enable, disable;
    tg_pfn_is_enabled        is_enabled;
    tg_pfn_get_tex_level_parameteriv get_tex_level_parameteriv;
    tg_pfn_gen_framebuffers  gen_framebuffers;
    tg_pfn_bind_framebuffer  bind_framebuffer;
    tg_pfn_framebuffer_texture_2d framebuffer_texture_2d;
    tg_pfn_delete_framebuffers delete_framebuffers;
    tg_pfn_shader_source     shader_source;
    tg_pfn_get_shaderiv      get_shaderiv;
    tg_pfn_get_string        get_string;
    tg_pfn_get_stringi       get_stringi;
} G;

#define RAW(name) SDL_GL_GetProcAddress(name)

static int has_ext(const char *ext) {
    if (G.get_stringi && G.get_integerv) {
        GLint n = 0;
        G.get_integerv(TG_GL_NUM_EXTENSIONS, &n);
        for (GLint i = 0; i < n; i++) {
            const char *e = (const char *)G.get_stringi(GL_EXTENSIONS, (GLuint)i);
            if (e && strcmp(e, ext) == 0) return 1;
        }
        return 0;
    }
    const char *all = G.get_string ? (const char *)G.get_string(GL_EXTENSIONS) : NULL;
    if (!all) return 0;
    size_t n = strlen(ext);
    for (const char *p = all; (p = strstr(p, ext)) != NULL; p += n)
        if ((p == all || p[-1] == ' ') && (p[n] == ' ' || p[n] == 0)) return 1;
    return 0;
}

void tg_gles_context_ready(void) {
    if (G.ready || !SDL_GL_GetCurrentContext()) return;
    G.clear_depthf     = (tg_pfn_clear_depthf)RAW("glClearDepthf");
    G.read_pixels      = (tg_pfn_read_pixels)RAW("glReadPixels");
    G.tex_image_2d     = (tg_pfn_tex_image_2d)RAW("glTexImage2D");
    G.tex_sub_image_2d = (tg_pfn_tex_sub_image_2d)RAW("glTexSubImage2D");
    G.get_integerv     = (tg_pfn_get_integerv)RAW("glGetIntegerv");
    G.pixel_storei     = (tg_pfn_pixel_storei)RAW("glPixelStorei");
    G.enable           = (tg_pfn_enable)RAW("glEnable");
    G.disable          = (tg_pfn_enable)RAW("glDisable");
    G.is_enabled       = (tg_pfn_is_enabled)RAW("glIsEnabled");
    G.get_tex_level_parameteriv = (tg_pfn_get_tex_level_parameteriv)RAW("glGetTexLevelParameteriv");
    G.gen_framebuffers = (tg_pfn_gen_framebuffers)RAW("glGenFramebuffers");
    G.bind_framebuffer = (tg_pfn_bind_framebuffer)RAW("glBindFramebuffer");
    G.framebuffer_texture_2d = (tg_pfn_framebuffer_texture_2d)RAW("glFramebufferTexture2D");
    G.delete_framebuffers = (tg_pfn_delete_framebuffers)RAW("glDeleteFramebuffers");
    G.shader_source    = (tg_pfn_shader_source)RAW("glShaderSource");
    G.get_shaderiv     = (tg_pfn_get_shaderiv)RAW("glGetShaderiv");
    G.get_string       = (tg_pfn_get_string)RAW("glGetString");
    G.get_stringi      = (tg_pfn_get_stringi)RAW("glGetStringi");
    if (G.get_integerv) {
        G.get_integerv(0x821B /* MAJOR_VERSION */, &G.major);
        G.get_integerv(0x821C /* MINOR_VERSION */, &G.minor);
    }
    G.has_blend_func_extended = has_ext("GL_EXT_blend_func_extended");
    G.has_noperspective       = has_ext("GL_NV_shader_noperspective_interpolation");
    /* TG_GLES_EMULATE=1: take the paths Adreno/Mali take (testing on Mesa). */
    if (SDL_getenv("TG_GLES_EMULATE")) G.has_noperspective = 0;
    G.has_bgra_texture        = has_ext("GL_EXT_texture_format_BGRA8888");
    G.ready = 1;
    const char *ver = G.get_string ? (const char *)G.get_string(GL_VERSION) : "?";
    const char *ren = G.get_string ? (const char *)G.get_string(GL_RENDERER) : "?";
    TG_LOG("GLES context: %s | %s | ES %d.%d | blend_func_extended=%d noperspective=%d bgra=%d",
           ver ? ver : "?", ren ? ren : "?", G.major, G.minor,
           G.has_blend_func_extended, G.has_noperspective, G.has_bgra_texture);
    if (!G.has_blend_func_extended)
        TG_LOG("GL_EXT_blend_func_extended missing: PS1 semi-transparency in "
               "mixed batches will not blend correctly on this GPU");
}

void tg_gles_set_context_attributes(void) {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);   /* EGL hands out the newest 3.x */
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
}

/* ---- shader rewriting ---------------------------------------------------- */

typedef struct { char *p; size_t n, cap; } tg_buf;

static void buf_put(tg_buf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 4096;
        while (cap < b->n + n + 1) cap *= 2;
        char *np = (char *)realloc(b->p, cap);
        if (!np) abort();
        b->p = np; b->cap = cap;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}
static void buf_puts(tg_buf *b, const char *s) { buf_put(b, s, strlen(s)); }

#define TG_MAX_NP 32
typedef struct { char type[32]; char name[64]; } tg_np_var;

static int is_ident(char c) { return isalnum((unsigned char)c) || c == '_'; }

/* Matching close brace for the '{' at s[open]; skips comments. -1 if none. */
static long match_brace(const char *s, long open) {
    int depth = 0;
    for (long i = open; s[i]; i++) {
        if (s[i] == '/' && s[i + 1] == '/') { while (s[i] && s[i] != '\n') i++; if (!s[i]) break; continue; }
        if (s[i] == '/' && s[i + 1] == '*') { const char *e = strstr(s + i + 2, "*/"); if (!e) return -1; i = (long)(e - s) + 1; continue; }
        if (s[i] == '{') depth++;
        else if (s[i] == '}' && --depth == 0) return i;
    }
    return -1;
}

/* Offset of the '{' that opens void main(), or -1. */
static long find_main_open(const char *s) {
    const char *p = s;
    while ((p = strstr(p, "main")) != NULL) {
        if (p > s && is_ident(p[-1])) { p += 4; continue; }
        const char *q = p + 4;
        if (is_ident(*q)) { p = q; continue; }
        while (isspace((unsigned char)*q)) q++;
        if (*q != '(') { p += 4; continue; }
        q++;
        while (isspace((unsigned char)*q)) q++;
        if (strncmp(q, "void", 4) == 0) { q += 4; while (isspace((unsigned char)*q)) q++; }
        if (*q != ')') { p += 4; continue; }
        q++;
        while (isspace((unsigned char)*q)) q++;
        if (*q == '{') return (long)(q - s);
        p += 4;
    }
    return -1;
}

/* Strip `noperspective <in|out> <type> <name>;` declarations (with any
 * leading interpolation already consumed) into `vars`, writing the
 * replacement text into out. Returns the number captured. */
static int rewrite_noperspective(const char *src, int is_vs, tg_buf *out, tg_np_var *vars) {
    int nv = 0;
    const char *p = src;
    for (;;) {
        const char *hit = strstr(p, "noperspective");
        if (!hit) { buf_puts(out, p); break; }
        if ((hit > src && is_ident(hit[-1])) || is_ident(hit[13])) {
            buf_put(out, p, (size_t)(hit + 13 - p)); p = hit + 13; continue;
        }
        buf_put(out, p, (size_t)(hit - p));
        const char *q = hit + 13;
        while (isspace((unsigned char)*q)) q++;
        const char *dir = q;
        int dir_in = strncmp(dir, "in", 2) == 0 && isspace((unsigned char)dir[2]);
        int dir_out = strncmp(dir, "out", 3) == 0 && isspace((unsigned char)dir[3]);
        if (!dir_in && !dir_out) { buf_puts(out, "smooth"); p = hit + 13; continue; }
        q += dir_in ? 2 : 3;
        while (isspace((unsigned char)*q)) q++;
        const char *ty = q; while (is_ident(*q)) q++;
        size_t tyn = (size_t)(q - ty);
        while (isspace((unsigned char)*q)) q++;
        const char *nm = q; while (is_ident(*q)) q++;
        size_t nmn = (size_t)(q - nm);
        while (isspace((unsigned char)*q)) q++;
        if (*q != ';' || tyn == 0 || nmn == 0 || tyn >= 32 || nmn >= 60 || nv >= TG_MAX_NP) {
            buf_puts(out, "smooth"); p = hit + 13; continue;   /* unknown shape: degrade */
        }
        memcpy(vars[nv].type, ty, tyn); vars[nv].type[tyn] = 0;
        memcpy(vars[nv].name, nm, nmn); vars[nv].name[nmn] = 0;
        char line[256];
        if (is_vs)
            snprintf(line, sizeof line, "smooth out %s tg_np_%s; %s %s;",
                     vars[nv].type, vars[nv].name, vars[nv].type, vars[nv].name);
        else
            snprintf(line, sizeof line, "smooth in %s tg_np_%s; %s %s;",
                     vars[nv].type, vars[nv].name, vars[nv].type, vars[nv].name);
        buf_puts(out, line);
        nv++;
        p = q + 1;
    }
    return nv;
}

char *tg_gles_rewrite_shader(GLenum type, const char *src) {
    if (!src) return NULL;
    const char *v = src;
    while (isspace((unsigned char)*v)) v++;
    if (strncmp(v, "#version", 8) != 0) return NULL;
    const char *vl = v + 8;
    while (*vl == ' ' || *vl == '\t') vl++;
    int ver = atoi(vl);
    if (strstr(vl, " es") && (size_t)(strstr(vl, " es") - vl) < 8) return NULL;   /* already ES */
    if (ver < 130) return NULL;               /* GLSL 1.x (ImGui's ES2 shaders) */
    const char *body = strchr(v, '\n');
    body = body ? body + 1 : v + strlen(v);
    const int is_vs = (type == TG_GL_VERTEX_SHADER);

    /* 1. noperspective, unless the driver has it natively. */
    tg_buf stage = {0};
    tg_np_var vars[TG_MAX_NP];
    int nv = 0;
    if (!G.has_noperspective) nv = rewrite_noperspective(body, is_vs, &stage, vars);
    else buf_puts(&stage, body);

    /* 2. Dual-source outputs: explicit index layouts (EXT_blend_func_extended). */
    const int dual = !is_vs && strstr(stage.p, "blend_factor") != NULL &&
                     strstr(stage.p, "out vec4 frag;") != NULL;
    tg_buf mid = {0};
    if (dual && G.has_blend_func_extended) {
        const char *a = strstr(stage.p, "out vec4 frag;");
        const char *b = strstr(stage.p, "out vec4 blend_factor;");
        if (a && b && b > a) {
            buf_put(&mid, stage.p, (size_t)(a - stage.p));
            buf_puts(&mid, "layout(location = 0, index = 0) out vec4 frag;");
            const char *ae = a + strlen("out vec4 frag;");
            buf_put(&mid, ae, (size_t)(b - ae));
            buf_puts(&mid, "layout(location = 0, index = 1) out vec4 blend_factor;");
            buf_puts(&mid, b + strlen("out vec4 blend_factor;"));
        } else buf_puts(&mid, stage.p);
    } else if (dual) {
        /* No dual-source blending: keep the source factor output only. The
         * second output becomes a plain global so the shader still compiles. */
        const char *b = strstr(stage.p, "out vec4 blend_factor;");
        if (b) {
            buf_put(&mid, stage.p, (size_t)(b - stage.p));
            buf_puts(&mid, "vec4 blend_factor;");
            buf_puts(&mid, b + strlen("out vec4 blend_factor;"));
        } else buf_puts(&mid, stage.p);
    } else buf_puts(&mid, stage.p);
    free(stage.p);

    /* 3. Affine interpolation: carry w, multiply in the VS, divide in the FS. */
    tg_buf fin = {0};
    buf_puts(&fin, "#version 300 es\n");
    if (dual && G.has_blend_func_extended)
        buf_puts(&fin, "#extension GL_EXT_blend_func_extended : require\n");
    if (G.has_noperspective)
        buf_puts(&fin, "#extension GL_NV_shader_noperspective_interpolation : require\n");
    buf_puts(&fin,
        "precision highp float;\nprecision highp int;\n"
        "precision highp sampler2D;\nprecision highp usampler2D;\n"
        "precision highp isampler2D;\nprecision highp sampler3D;\n");
    if (nv > 0) buf_puts(&fin, is_vs ? "smooth out float tg_npw;\n" : "smooth in float tg_npw;\n");
    /* Desktop GLSL line numbers stay aligned with the original for logs. */
    buf_puts(&fin, "#line 2\n");

    if (nv > 0) {
        long mo = find_main_open(mid.p);
        long mc = mo >= 0 ? match_brace(mid.p, mo) : -1;
        if (mo < 0 || mc < 0) {
            TG_LOG("shader rewrite: no main() found; noperspective dropped");
            buf_puts(&fin, mid.p);
        } else if (is_vs) {
            buf_put(&fin, mid.p, (size_t)mc);
            buf_puts(&fin, "\n  tg_npw = gl_Position.w;");
            for (int i = 0; i < nv; i++) {
                char line[160];
                snprintf(line, sizeof line, " tg_np_%s = %s * gl_Position.w;", vars[i].name, vars[i].name);
                buf_puts(&fin, line);
            }
            buf_puts(&fin, "\n");
            buf_puts(&fin, mid.p + mc);
        } else {
            buf_put(&fin, mid.p, (size_t)mo + 1);
            /* w == 1 (no PGXP perspective): the plain interpolant is already
             * affine; dividing by an interpolated 0.99999994 could move a
             * floor()ed texel coordinate, so leave it exact. */
            buf_puts(&fin, "\n  float tg_inv_w = abs(tg_npw - 1.0) < 1e-5 ? 1.0 : 1.0 / tg_npw;");
            for (int i = 0; i < nv; i++) {
                char line[200];
                snprintf(line, sizeof line, " %s = tg_np_%s * tg_inv_w;", vars[i].name, vars[i].name);
                buf_puts(&fin, line);
            }
            buf_puts(&fin, "\n");
            buf_puts(&fin, mid.p + mo + 1);
        }
    } else {
        buf_puts(&fin, mid.p);
    }
    free(mid.p);
    return fin.p;
}

static void APIENTRY tg_shader_source(GLuint shader, GLsizei count,
                                      const GLchar *const *strings, const GLint *lengths) {
    tg_gles_context_ready();
    /* Join the pieces (the renderer passes one; ImGui may pass several). */
    tg_buf all = {0};
    for (GLsizei i = 0; i < count; i++) {
        if (!strings[i]) continue;
        size_t n = (lengths && lengths[i] >= 0) ? (size_t)lengths[i] : strlen(strings[i]);
        buf_put(&all, strings[i], n);
    }
    GLint type = 0;
    if (G.get_shaderiv) G.get_shaderiv(shader, TG_GL_SHADER_TYPE, &type);
    char *es = all.p ? tg_gles_rewrite_shader((GLenum)type, all.p) : NULL;
    const GLchar *one = es ? es : (all.p ? all.p : "");
    G.shader_source(shader, 1, &one, NULL);
    if (es && SDL_getenv("TG_GLES_DUMP_SHADERS")) {
        static int seq = 0;
        char path[512];
        snprintf(path, sizeof path, "%s/tg_shader_%03d.%s", SDL_getenv("TG_GLES_DUMP_SHADERS"),
                 seq++, type == TG_GL_VERTEX_SHADER ? "vert" : "frag");
        FILE *f = fopen(path, "wb");
        if (f) { fputs(es, f); fclose(f); }
    }
    free(es);
    free(all.p);
}

static void APIENTRY tg_bind_frag_data_location_indexed_stub(GLuint p, GLuint c, GLuint i, const GLchar *n) {
    (void)p; (void)c; (void)i; (void)n;   /* the rewritten shader carries layout(index=) */
}

/* ---- name mapping -------------------------------------------------------- */
SDL_FunctionPointer tg_gles_get_proc(const char *name) {
    tg_gles_context_ready();
    if (!name) return NULL;
    if (strcmp(name, "glShaderSource") == 0) {
        if (!G.shader_source) G.shader_source = (tg_pfn_shader_source)RAW("glShaderSource");
        return G.shader_source ? (SDL_FunctionPointer)tg_shader_source : NULL;
    }
    if (strcmp(name, "glBindFragDataLocationIndexed") == 0)
        return (SDL_FunctionPointer)tg_bind_frag_data_location_indexed_stub;
    if (strcmp(name, "glQueryCounter") == 0)          return RAW("glQueryCounterEXT");
    if (strcmp(name, "glGetQueryObjectui64v") == 0)   return RAW("glGetQueryObjectui64vEXT");
    if (strcmp(name, "glGetQueryObjectiv") == 0)      return RAW("glGetQueryObjectivEXT");
    /* Only the debug presented-image ring maps buffers; it stays off. */
    if (strcmp(name, "glMapBuffer") == 0)             return NULL;
    SDL_FunctionPointer f = RAW(name);
    if (!f) {
        char ext[128];
        snprintf(ext, sizeof ext, "%sEXT", name);
        f = RAW(ext);
        if (!f) { snprintf(ext, sizeof ext, "%sOES", name); f = RAW(ext); }
    }
    return f;
}

/* ---- call shims ---------------------------------------------------------- */
void tg_gles_clear_depth(double d) {
    tg_gles_context_ready();
    if (G.clear_depthf) G.clear_depthf((GLfloat)d);
}

static GLint geti(GLenum e) { GLint v = 0; if (G.get_integerv) G.get_integerv(e, &v); return v; }

/* Bytes per destination row under the current pack/unpack state. */
static size_t row_stride(GLint row_len, GLsizei w, int bpp, GLint align) {
    size_t px = (size_t)(row_len > 0 ? row_len : w);
    size_t s = px * (size_t)bpp;
    if (align > 1) s = (s + (size_t)align - 1) / (size_t)align * (size_t)align;
    return s;
}

void tg_gles_read_pixels(GLint x, GLint y, GLsizei w, GLsizei h,
                         GLenum format, GLenum type, void *pixels) {
    tg_gles_context_ready();
    if (!G.read_pixels || w <= 0 || h <= 0) return;
    const int native =
        (format == GL_RGBA && type == GL_UNSIGNED_BYTE) ||
        (format == TG_GL_RGBA_INTEGER && type == GL_UNSIGNED_INT);
    if (native) { G.read_pixels(x, y, w, h, format, type, pixels); return; }

    /* The implementation's own second format, when it is exactly the ask. */
    if (geti(TG_GL_IMPLEMENTATION_COLOR_READ_FORMAT) == (GLint)format &&
        geti(TG_GL_IMPLEMENTATION_COLOR_READ_TYPE) == (GLint)type) {
        G.read_pixels(x, y, w, h, format, type, pixels);
        return;
    }
    if (geti(TG_GL_PIXEL_PACK_BUFFER_BINDING) != 0) {
        /* Into a buffer object: no CPU pass possible. Read RGBA as is. */
        if (format == GL_BGRA) G.read_pixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        return;
    }
    const GLint row_len = geti(TG_GL_PACK_ROW_LENGTH);
    const GLint skip_r  = geti(TG_GL_PACK_SKIP_ROWS);
    const GLint skip_p  = geti(TG_GL_PACK_SKIP_PIXELS);
    const GLint align   = geti(GL_PACK_ALIGNMENT);
    const int integer = (format == TG_GL_RED_INTEGER);
    const int src_bpp = integer ? 16 : 4;
    uint8_t *tmp = (uint8_t *)malloc((size_t)w * (size_t)h * (size_t)src_bpp);
    if (!tmp) return;
    G.pixel_storei(TG_GL_PACK_ROW_LENGTH, 0);
    G.pixel_storei(TG_GL_PACK_SKIP_ROWS, 0);
    G.pixel_storei(TG_GL_PACK_SKIP_PIXELS, 0);
    G.pixel_storei(GL_PACK_ALIGNMENT, 4);
    if (integer) G.read_pixels(x, y, w, h, TG_GL_RGBA_INTEGER, GL_UNSIGNED_INT, tmp);
    else         G.read_pixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
    G.pixel_storei(TG_GL_PACK_ROW_LENGTH, row_len);
    G.pixel_storei(TG_GL_PACK_SKIP_ROWS, skip_r);
    G.pixel_storei(TG_GL_PACK_SKIP_PIXELS, skip_p);
    G.pixel_storei(GL_PACK_ALIGNMENT, align);

    int dst_bpp;
    if (integer)                 dst_bpp = (type == GL_UNSIGNED_SHORT) ? 2 : 4;
    else if (format == GL_RGB)   dst_bpp = 3;
    else                         dst_bpp = 4;   /* GL_BGRA / other 4-byte */
    const size_t stride = row_stride(row_len, w, dst_bpp, align);
    uint8_t *base = (uint8_t *)pixels + (size_t)skip_r * stride + (size_t)skip_p * (size_t)dst_bpp;
    for (GLsizei r = 0; r < h; r++) {
        uint8_t *d = base + (size_t)r * stride;
        const uint8_t *s = tmp + (size_t)r * (size_t)w * (size_t)src_bpp;
        if (integer) {
            const uint32_t *s32 = (const uint32_t *)s;
            if (dst_bpp == 2) { uint16_t *d16 = (uint16_t *)d; for (GLsizei i = 0; i < w; i++) d16[i] = (uint16_t)s32[i * 4]; }
            else              { uint32_t *d32 = (uint32_t *)d; for (GLsizei i = 0; i < w; i++) d32[i] = s32[i * 4]; }
        } else if (format == GL_RGB) {
            for (GLsizei i = 0; i < w; i++) { d[i*3] = s[i*4]; d[i*3+1] = s[i*4+1]; d[i*3+2] = s[i*4+2]; }
        } else if (format == GL_BGRA) {
            for (GLsizei i = 0; i < w; i++) { d[i*4] = s[i*4+2]; d[i*4+1] = s[i*4+1]; d[i*4+2] = s[i*4]; d[i*4+3] = s[i*4+3]; }
        } else {
            memcpy(d, s, (size_t)w * 4);
        }
    }
    free(tmp);
}

void tg_gles_get_tex_image(GLenum target, GLint level, GLenum format, GLenum type, void *pixels) {
    tg_gles_context_ready();
    if (target != GL_TEXTURE_2D || !G.gen_framebuffers) return;
    GLint tex = geti(TG_GL_TEXTURE_BINDING_2D);
    GLint w = 0, h = 0;
    tg_gles_get_tex_level_parameteriv(target, level, GL_TEXTURE_WIDTH, &w);
    tg_gles_get_tex_level_parameteriv(target, level, GL_TEXTURE_HEIGHT, &h);
    if (!tex || w <= 0 || h <= 0) return;
    GLint prev = geti(TG_GL_READ_FRAMEBUFFER_BINDING);
    GLuint fbo = 0;
    G.gen_framebuffers(1, &fbo);
    G.bind_framebuffer(TG_GL_READ_FRAMEBUFFER, fbo);
    G.framebuffer_texture_2d(TG_GL_READ_FRAMEBUFFER, TG_GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, (GLuint)tex, level);
    tg_gles_read_pixels(0, 0, w, h, format, type, pixels);
    G.bind_framebuffer(TG_GL_READ_FRAMEBUFFER, (GLuint)prev);
    G.delete_framebuffers(1, &fbo);
}

void tg_gles_get_tex_level_parameteriv(GLenum target, GLint level, GLenum pname, GLint *out) {
    tg_gles_context_ready();
    if (!out) return;
    *out = 0;
    if (G.get_tex_level_parameteriv) G.get_tex_level_parameteriv(target, level, pname, out);
}

/* BGRA client data -> tightly packed RGBA. Returns NULL when not needed. */
static uint8_t *bgra_to_rgba(GLsizei w, GLsizei h, const void *pixels) {
    if (!pixels || w <= 0 || h <= 0) return NULL;
    const GLint row_len = geti(TG_GL_UNPACK_ROW_LENGTH);
    const GLint skip_r  = geti(TG_GL_UNPACK_SKIP_ROWS);
    const GLint skip_p  = geti(TG_GL_UNPACK_SKIP_PIXELS);
    const GLint align   = geti(GL_UNPACK_ALIGNMENT);
    const size_t stride = row_stride(row_len, w, 4, align);
    uint8_t *out = (uint8_t *)malloc((size_t)w * (size_t)h * 4);
    if (!out) return NULL;
    const uint8_t *base = (const uint8_t *)pixels + (size_t)skip_r * stride + (size_t)skip_p * 4;
    for (GLsizei r = 0; r < h; r++) {
        const uint8_t *s = base + (size_t)r * stride;
        uint8_t *d = out + (size_t)r * (size_t)w * 4;
        for (GLsizei i = 0; i < w; i++) { d[i*4] = s[i*4+2]; d[i*4+1] = s[i*4+1]; d[i*4+2] = s[i*4]; d[i*4+3] = s[i*4+3]; }
    }
    return out;
}

/* Upload state reset around a tightly packed staging buffer. */
typedef struct { GLint row_len, skip_r, skip_p, align; } tg_unpack;
static tg_unpack unpack_tight(void) {
    tg_unpack u = { geti(TG_GL_UNPACK_ROW_LENGTH), geti(TG_GL_UNPACK_SKIP_ROWS),
                    geti(TG_GL_UNPACK_SKIP_PIXELS), geti(GL_UNPACK_ALIGNMENT) };
    G.pixel_storei(TG_GL_UNPACK_ROW_LENGTH, 0);
    G.pixel_storei(TG_GL_UNPACK_SKIP_ROWS, 0);
    G.pixel_storei(TG_GL_UNPACK_SKIP_PIXELS, 0);
    G.pixel_storei(GL_UNPACK_ALIGNMENT, 4);
    return u;
}
static void unpack_restore(tg_unpack u) {
    G.pixel_storei(TG_GL_UNPACK_ROW_LENGTH, u.row_len);
    G.pixel_storei(TG_GL_UNPACK_SKIP_ROWS, u.skip_r);
    G.pixel_storei(TG_GL_UNPACK_SKIP_PIXELS, u.skip_p);
    G.pixel_storei(GL_UNPACK_ALIGNMENT, u.align);
}

void tg_gles_tex_image_2d(GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h,
                          GLint border, GLenum format, GLenum type, const void *pixels) {
    tg_gles_context_ready();
    if (format == GL_BGRA) {
        if (internal == GL_RGBA || internal == GL_BGRA) internal = 0x8058 /* RGBA8 */;
        if (pixels && geti(TG_GL_PIXEL_UNPACK_BUFFER_BINDING) == 0) {
            uint8_t *rgba = bgra_to_rgba(w, h, pixels);
            tg_unpack u = unpack_tight();
            G.tex_image_2d(target, level, internal, w, h, border, GL_RGBA, type, rgba);
            unpack_restore(u);
            free(rgba);
            return;
        }
        format = GL_RGBA;
    }
    G.tex_image_2d(target, level, internal, w, h, border, format, type, pixels);
}

void tg_gles_tex_sub_image_2d(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h,
                              GLenum format, GLenum type, const void *pixels) {
    tg_gles_context_ready();
    if (format == GL_BGRA) {
        if (pixels && geti(TG_GL_PIXEL_UNPACK_BUFFER_BINDING) == 0) {
            uint8_t *rgba = bgra_to_rgba(w, h, pixels);
            tg_unpack u = unpack_tight();
            G.tex_sub_image_2d(target, level, x, y, w, h, GL_RGBA, type, rgba);
            unpack_restore(u);
            free(rgba);
            return;
        }
        format = GL_RGBA;
    }
    G.tex_sub_image_2d(target, level, x, y, w, h, format, type, pixels);
}

void tg_gles_enable(GLenum cap) {
    tg_gles_context_ready();
    if (cap == TG_GL_FRAMEBUFFER_SRGB) return;
    G.enable(cap);
}
void tg_gles_disable(GLenum cap) {
    tg_gles_context_ready();
    if (cap == TG_GL_FRAMEBUFFER_SRGB) return;
    G.disable(cap);
}
GLboolean tg_gles_is_enabled(GLenum cap) {
    tg_gles_context_ready();
    if (cap == TG_GL_FRAMEBUFFER_SRGB) return GL_FALSE;
    return G.is_enabled(cap);
}

/* Offline validation hook (tests only): pretend the context has these. */
void tg_gles_test_set_caps(int blend_func_extended, int noperspective) {
    G.has_blend_func_extended = blend_func_extended;
    G.has_noperspective = noperspective;
    G.ready = 1;
}
