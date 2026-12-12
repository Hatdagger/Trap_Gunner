/*
 * tg_touch_pad.c — see tg_touch_pad.h.
 *
 * Layout (landscape, in units of the screen height H):
 *   left:  L2 / L1 shoulder bars at the top corner, D-pad circle below
 *   right: R2 / R1 shoulder bars at the top corner, face diamond below
 *   centre bottom: SELECT and START pills
 * Drawn translucent; a pressed control brightens.
 *
 * Threads: finger events arrive through an SDL event watch (SDL's event
 * thread); the swap hook runs on whichever thread presents. The shared state
 * is a handful of ints guarded by one SDL mutex.
 */
#include "tg_touch_pad.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_opengl.h>

/* ---- controls ------------------------------------------------------------- */
enum {
    C_DPAD, C_CROSS, C_CIRCLE, C_SQUARE, C_TRIANGLE,
    C_L1, C_L2, C_R1, C_R2, C_SELECT, C_START, C_COUNT
};
enum { SHAPE_CIRCLE = 0, SHAPE_PILL = 1 };

typedef struct {
    float cx, cy, rx, ry;   /* centre and half extents, in pixels */
    int   shape;
    const char *label;      /* drawn with the built-in mini font */
    int   glyph;            /* 1 cross 2 circle 3 square 4 triangle 5 dpad */
} tg_ctrl;

#define MAX_FINGERS 10
static struct {
    SDL_Mutex     *mu;
    SDL_JoystickID vjoy_id;
    SDL_Joystick  *vjoy;
    int            physical_pads;
    int            want_visible;      /* touch used at least once, or no pad */
    float          w, h;              /* layout size (pixels) */
    tg_ctrl        c[C_COUNT];
    SDL_FingerID   finger[MAX_FINGERS];
    int            finger_ctrl[MAX_FINGERS];   /* -1 none */
    int            dpad_dir[MAX_FINGERS];      /* bitmask U1 D2 L4 R8 */
    int            pressed[C_COUNT];
    int            dpad_mask;
} T;

static void layout(float w, float h) {
    if (w == T.w && h == T.h) return;
    T.w = w; T.h = h;
    const float u = h;                       /* unit: screen height */
    const float m = 0.035f * u;              /* margin */
    const float dr = 0.17f * u;              /* d-pad radius */
    const float br = 0.075f * u;             /* face button radius */
    const float fx = w - m - 0.20f * u, fy = h - m - 0.24f * u;   /* face centre */
    const float dx = m + 0.20f * u,     dy = h - m - 0.24f * u;   /* d-pad centre */
    const float sw = 0.13f * u, sh = 0.05f * u;                   /* shoulder half sizes */
    T.c[C_DPAD]     = (tg_ctrl){ dx, dy, dr, dr, SHAPE_CIRCLE, NULL, 5 };
    T.c[C_CROSS]    = (tg_ctrl){ fx, fy + 0.13f * u, br, br, SHAPE_CIRCLE, NULL, 1 };
    T.c[C_CIRCLE]   = (tg_ctrl){ fx + 0.13f * u, fy, br, br, SHAPE_CIRCLE, NULL, 2 };
    T.c[C_SQUARE]   = (tg_ctrl){ fx - 0.13f * u, fy, br, br, SHAPE_CIRCLE, NULL, 3 };
    T.c[C_TRIANGLE] = (tg_ctrl){ fx, fy - 0.13f * u, br, br, SHAPE_CIRCLE, NULL, 4 };
    T.c[C_L2]       = (tg_ctrl){ m + sw, m + sh, sw, sh, SHAPE_PILL, "L2", 0 };
    T.c[C_L1]       = (tg_ctrl){ m + sw, m + 3.4f * sh, sw, sh, SHAPE_PILL, "L1", 0 };
    T.c[C_R2]       = (tg_ctrl){ w - m - sw, m + sh, sw, sh, SHAPE_PILL, "R2", 0 };
    T.c[C_R1]       = (tg_ctrl){ w - m - sw, m + 3.4f * sh, sw, sh, SHAPE_PILL, "R1", 0 };
    T.c[C_SELECT]   = (tg_ctrl){ w * 0.5f - 0.13f * u, h - m - 0.04f * u, 0.10f * u, 0.04f * u, SHAPE_PILL, "SELECT", 0 };
    T.c[C_START]    = (tg_ctrl){ w * 0.5f + 0.13f * u, h - m - 0.04f * u, 0.10f * u, 0.04f * u, SHAPE_PILL, "START", 0 };
}

/* Control under (x,y) pixels, with a generous touch slop. */
static int hit(float x, float y) {
    int best = -1;
    float best_d = 1e9f;
    for (int i = 0; i < C_COUNT; i++) {
        const tg_ctrl *c = &T.c[i];
        const float slop = (i == C_DPAD) ? 1.25f : 1.45f;
        float nx = (x - c->cx) / (c->rx * slop), ny = (y - c->cy) / (c->ry * slop);
        float d = (c->shape == SHAPE_PILL) ? fmaxf(fabsf(nx), fabsf(ny)) : sqrtf(nx * nx + ny * ny);
        if (d <= 1.0f && d < best_d) { best_d = d; best = i; }
    }
    return best;
}

static int dpad_dirs(float x, float y) {
    const tg_ctrl *c = &T.c[C_DPAD];
    float nx = (x - c->cx) / c->rx, ny = (y - c->cy) / c->ry;
    if (nx * nx + ny * ny < 0.18f * 0.18f) return 0;   /* dead centre */
    float a = atan2f(-ny, nx);                         /* 0 = right, ccw */
    int sector = (int)floorf((a + (float)M_PI / 8.0f) / ((float)M_PI / 4.0f));
    sector = (sector % 8 + 8) % 8;
    static const int map[8] = { 8, 8|1, 1, 1|4, 4, 4|2, 2, 2|8 };
    return map[sector];
}

/* ---- virtual gamepad -------------------------------------------------------- */
static void push_state_locked(void) {
    if (!T.vjoy) return;
    int down[C_COUNT] = {0};
    int dmask = 0;
    for (int f = 0; f < MAX_FINGERS; f++) {
        if (T.finger_ctrl[f] < 0) continue;
        down[T.finger_ctrl[f]] = 1;
        if (T.finger_ctrl[f] == C_DPAD) dmask |= T.dpad_dir[f];
    }
    memcpy(T.pressed, down, sizeof down);
    T.dpad_mask = dmask;
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_SOUTH, down[C_CROSS]);
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_EAST, down[C_CIRCLE]);
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_WEST, down[C_SQUARE]);
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_NORTH, down[C_TRIANGLE]);
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, down[C_L1]);
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, down[C_R1]);
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_BACK, down[C_SELECT]);
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_START, down[C_START]);
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_DPAD_UP, (dmask & 1) != 0);
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_DPAD_DOWN, (dmask & 2) != 0);
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_DPAD_LEFT, (dmask & 4) != 0);
    SDL_SetJoystickVirtualButton(T.vjoy, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, (dmask & 8) != 0);
    SDL_SetJoystickVirtualAxis(T.vjoy, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, down[C_L2] ? 32767 : -32768);
    SDL_SetJoystickVirtualAxis(T.vjoy, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, down[C_R2] ? 32767 : -32768);
}

static int count_physical_pads(void) {
    int n = 0, total = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&total);
    for (int i = 0; ids && i < total; i++)
        if (!SDL_IsJoystickVirtual(ids[i])) n++;
    SDL_free(ids);
    return n;
}

/* Attach the touch pad when no physical pad is connected, detach otherwise. */
static void reconcile_locked(void) {
    if (!SDL_WasInit(SDL_INIT_GAMEPAD)) {
        /* Subsystem shut down: SDL already freed the virtual pad. */
        T.vjoy = NULL; T.vjoy_id = 0;
        return;
    }
    if (T.vjoy && !SDL_GetJoystickFromID(T.vjoy_id)) { T.vjoy = NULL; T.vjoy_id = 0; }
    T.physical_pads = count_physical_pads();
    if (T.physical_pads > 0 && T.vjoy) {
        SDL_CloseJoystick(T.vjoy);
        SDL_DetachVirtualJoystick(T.vjoy_id);
        T.vjoy = NULL; T.vjoy_id = 0;
        for (int f = 0; f < MAX_FINGERS; f++) T.finger_ctrl[f] = -1;
    } else if (T.physical_pads == 0 && !T.vjoy) {
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.naxes = SDL_GAMEPAD_AXIS_COUNT;
        d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        d.name = "Trap Gunner Touch Pad";
        T.vjoy_id = SDL_AttachVirtualJoystick(&d);
        if (T.vjoy_id) T.vjoy = SDL_OpenJoystick(T.vjoy_id);
        if (T.vjoy) {
            SDL_SetJoystickVirtualAxis(T.vjoy, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
            SDL_SetJoystickVirtualAxis(T.vjoy, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
        }
    }
}

static int finger_slot(SDL_FingerID id, int create) {
    for (int f = 0; f < MAX_FINGERS; f++) if (T.finger_ctrl[f] >= 0 && T.finger[f] == id) return f;
    if (!create) return -1;
    for (int f = 0; f < MAX_FINGERS; f++) if (T.finger_ctrl[f] < 0) { T.finger[f] = id; return f; }
    return -1;
}

static bool SDLCALL on_event(void *userdata, SDL_Event *e) {
    (void)userdata;
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_ADDED: case SDL_EVENT_GAMEPAD_REMOVED:
    case SDL_EVENT_JOYSTICK_ADDED: case SDL_EVENT_JOYSTICK_REMOVED:
        SDL_LockMutex(T.mu); reconcile_locked(); SDL_UnlockMutex(T.mu);
        break;
    case SDL_EVENT_FINGER_DOWN: case SDL_EVENT_FINGER_MOTION: case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED: {
        SDL_LockMutex(T.mu);
        if (T.vjoy && T.w > 0) {
            const float x = e->tfinger.x * T.w, y = e->tfinger.y * T.h;
            const int up = e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED;
            int f = finger_slot(e->tfinger.fingerID, e->type == SDL_EVENT_FINGER_DOWN);
            if (f >= 0) {
                if (up) {
                    T.finger_ctrl[f] = -1;
                } else {
                    int c = hit(x, y);
                    /* A finger that slides off the d-pad keeps steering it. */
                    if (T.finger_ctrl[f] == C_DPAD && c != C_DPAD) c = C_DPAD;
                    if (e->type == SDL_EVENT_FINGER_DOWN && c < 0) c = -1;
                    T.finger_ctrl[f] = c;
                    T.dpad_dir[f] = (c == C_DPAD) ? dpad_dirs(x, y) : 0;
                    if (c >= 0) T.want_visible = 1;
                }
                push_state_locked();
            }
        }
        SDL_UnlockMutex(T.mu);
        break;
    }
    default:
        break;
    }
    return true;
}

/* Back button: Escape for the game (its system menu). */
static bool SDLCALL back_as_escape(void *userdata, SDL_Event *e) {
    (void)userdata;
    if ((e->type == SDL_EVENT_KEY_DOWN || e->type == SDL_EVENT_KEY_UP) &&
        e->key.scancode == SDL_SCANCODE_AC_BACK) {
        e->key.scancode = SDL_SCANCODE_ESCAPE;
        e->key.key = SDLK_ESCAPE;
    }
    return true;
}

/* (Re)install the event watches. An SDL_Quit between the launcher and the
 * game clears every watch, so this runs again whenever a new window shows. */
static void arm_watches(void) {
    SDL_RemoveEventWatch(on_event, NULL);
    SDL_RemoveEventWatch(back_as_escape, NULL);
    SDL_AddEventWatch(back_as_escape, NULL);
    SDL_AddEventWatch(on_event, NULL);
}

void tg_touch_pad_init(void) {
    memset(&T, 0, sizeof T);
    for (int f = 0; f < MAX_FINGERS; f++) T.finger_ctrl[f] = -1;
    T.mu = SDL_CreateMutex();
    T.want_visible = 1;
    arm_watches();
}

/* ---- drawing -------------------------------------------------------------- */
/* 5x7 font for the few labels we draw: L R 1 2 S E C T A. */
static const char  *k_font_chars = "LR12SECTA";
static const unsigned char k_font[9][7] = {
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* L */
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* R */
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, /* 2 */
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* S */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* E */
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* C */
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* T */
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* A */
};

typedef void   (APIENTRY *pfn_v_u)(GLuint);
typedef GLuint (APIENTRY *pfn_create_shader)(GLenum);
typedef void   (APIENTRY *pfn_shader_source)(GLuint, GLsizei, const GLchar *const *, const GLint *);
typedef void   (APIENTRY *pfn_attach)(GLuint, GLuint);
typedef GLint  (APIENTRY *pfn_uniform_loc)(GLuint, const GLchar *);
typedef void   (APIENTRY *pfn_u4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void   (APIENTRY *pfn_u2f)(GLint, GLfloat, GLfloat);
typedef void   (APIENTRY *pfn_u1i)(GLint, GLint);
typedef void   (APIENTRY *pfn_u1f)(GLint, GLfloat);
typedef void   (APIENTRY *pfn_gen)(GLsizei, GLuint *);
typedef void   (APIENTRY *pfn_bind_fb)(GLenum, GLuint);
typedef void   (APIENTRY *pfn_blend_sep)(GLenum, GLenum, GLenum, GLenum);
typedef void   (APIENTRY *pfn_blend_eq)(GLenum);
typedef void   (APIENTRY *pfn_active_tex)(GLenum);
typedef void   (APIENTRY *pfn_get_iv)(GLuint, GLenum, GLint *);

static struct {
    int loaded;
    pfn_create_shader create_shader; pfn_shader_source shader_source; pfn_v_u compile_shader;
    pfn_get_iv get_shaderiv;
    GLuint (APIENTRY *create_program)(void); pfn_attach attach_shader; pfn_v_u link_program;
    pfn_v_u use_program; pfn_uniform_loc uniform_loc; pfn_u4f u4f; pfn_u2f u2f; pfn_u1i u1i; pfn_u1f u1f;
    pfn_gen gen_vertex_arrays; pfn_v_u bind_vertex_array; pfn_bind_fb bind_framebuffer;
    pfn_blend_sep blend_func_separate; pfn_blend_eq blend_equation; pfn_active_tex active_texture;
    void (APIENTRY *bind_buffer)(GLenum, GLuint);
    void (APIENTRY *get_integerv)(GLenum, GLint *);
    void (APIENTRY *enable)(GLenum); void (APIENTRY *disable)(GLenum);
    GLboolean (APIENTRY *is_enabled)(GLenum);
    void (APIENTRY *viewport)(GLint, GLint, GLsizei, GLsizei);
    void (APIENTRY *color_mask)(GLboolean, GLboolean, GLboolean, GLboolean);
    void (APIENTRY *draw_arrays)(GLenum, GLint, GLsizei);
    void (APIENTRY *gen_textures)(GLsizei, GLuint *);
    void (APIENTRY *bind_texture)(GLenum, GLuint);
    void (APIENTRY *tex_image_2d)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
    void (APIENTRY *tex_parameteri)(GLenum, GLenum, GLint);
    void (APIENTRY *pixel_storei)(GLenum, GLint);
} GLF;

#define CTX_SLOTS 4
static struct { SDL_GLContext ctx; GLuint prog, vao, font; GLint u_rect, u_px, u_col, u_kind, u_glyph, u_font, u_on; } S[CTX_SLOTS];

static void load_gl(void) {
    if (GLF.loaded) return;
#define L(f, n) *(void **)(&GLF.f) = (void *)SDL_GL_GetProcAddress(n)
    L(create_shader, "glCreateShader"); L(shader_source, "glShaderSource"); L(compile_shader, "glCompileShader");
    L(get_shaderiv, "glGetShaderiv");
    L(create_program, "glCreateProgram"); L(attach_shader, "glAttachShader"); L(link_program, "glLinkProgram");
    L(use_program, "glUseProgram"); L(uniform_loc, "glGetUniformLocation"); L(u4f, "glUniform4f");
    L(u2f, "glUniform2f"); L(u1i, "glUniform1i"); L(u1f, "glUniform1f");
    L(gen_vertex_arrays, "glGenVertexArrays"); L(bind_vertex_array, "glBindVertexArray");
    L(bind_framebuffer, "glBindFramebuffer"); L(blend_func_separate, "glBlendFuncSeparate");
    L(blend_equation, "glBlendEquation"); L(active_texture, "glActiveTexture"); L(bind_buffer, "glBindBuffer");
    L(get_integerv, "glGetIntegerv"); L(enable, "glEnable"); L(disable, "glDisable"); L(is_enabled, "glIsEnabled");
    L(viewport, "glViewport"); L(color_mask, "glColorMask"); L(draw_arrays, "glDrawArrays");
    L(gen_textures, "glGenTextures"); L(bind_texture, "glBindTexture"); L(tex_image_2d, "glTexImage2D");
    L(tex_parameteri, "glTexParameteri"); L(pixel_storei, "glPixelStorei");
#undef L
    GLF.loaded = GLF.create_shader && GLF.draw_arrays && GLF.gen_vertex_arrays;
}

static const char *k_vs =
    "#version 300 es\n"
    "uniform vec4 u_rect;   /* centre xy, half extents zw (pixels) */\n"
    "uniform vec2 u_px;     /* viewport size */\n"
    "out vec2 v_p;          /* -1..1 across the control */\n"
    "void main(){ vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1)) * 2.0 - 1.0;\n"
    "  v_p = c; vec2 px = u_rect.xy + c * u_rect.zw * 1.08;\n"
    "  gl_Position = vec4(px / u_px * 2.0 - 1.0, 0.0, 1.0); gl_Position.y = -gl_Position.y; }\n";
static const char *k_fs =
    "#version 300 es\n"
    "precision highp float;\n"
    "in vec2 v_p; out vec4 o;\n"
    "uniform vec4 u_col; uniform int u_kind; uniform int u_glyph; uniform float u_on;\n"
    "uniform vec4 u_rect; uniform sampler2D u_font;\n"
    "float seg(vec2 p, vec2 a, vec2 b){ vec2 pa=p-a, ba=b-a; float h=clamp(dot(pa,ba)/dot(ba,ba),0.0,1.0); return length(pa-ba*h); }\n"
    "void main(){\n"
    "  float aa = 2.0 / min(u_rect.z, u_rect.w);\n"
    "  float d;  /* signed distance to the control's edge (<0 inside), in -1..1 units */\n"
    "  if (u_kind == 1) { vec2 q = abs(v_p) - vec2(1.0 - u_rect.w / u_rect.z, 0.0);\n"
    "    q.x *= u_rect.z / u_rect.w; d = length(max(q, 0.0)) - 1.0; }\n"
    "  else d = length(v_p) - 1.0;\n"
    "  if (d > aa) discard;\n"
    "  float fill = smoothstep(aa, -aa, d);\n"
    "  float ring = smoothstep(aa, -aa, d) * smoothstep(-0.10 - aa, -0.10 + aa, d);\n"
    "  float g = 0.0; vec2 p = v_p; float lw = 0.09;\n"
    "  if (u_glyph == 1) g = min(seg(p,vec2(-.42,-.42),vec2(.42,.42)), seg(p,vec2(-.42,.42),vec2(.42,-.42)));\n"
    "  else if (u_glyph == 2) g = abs(length(p) - 0.42);\n"
    "  else if (u_glyph == 3) { vec2 q = abs(p) - vec2(0.38); g = abs(max(q.x, q.y)); }\n"
    "  else if (u_glyph == 4) { vec2 a=vec2(0.,-.46), b=vec2(.42,.30), c=vec2(-.42,.30); g = min(seg(p,a,b), min(seg(p,b,c), seg(p,c,a))); }\n"
    "  else if (u_glyph == 5) { vec2 q = abs(p); float arm = max(min(q.x,q.y) - 0.26, max(q.x,q.y) - 0.86); g = abs(arm); lw = 0.05;\n"
    "  }\n"
    "  float sym = (u_glyph > 0) ? smoothstep(lw + aa, lw - aa, g) : 0.0;\n"
    "  vec3 base = vec3(0.08); float a_fill = mix(0.28, 0.55, u_on);\n"
    "  vec3 rgb = mix(base, u_col.rgb, 0.25 + 0.5 * u_on);\n"
    "  vec4 col = vec4(rgb, fill * a_fill);\n"
    "  col = mix(col, vec4(vec3(0.92), 0.75), ring);\n"
    "  col = mix(col, vec4(u_col.rgb, 0.95), sym);\n"
    "  o = col; }\n";

/* Text pass: one quad per character sampling the 9-glyph atlas. */
static const char *k_text_fs =
    "#version 300 es\n"
    "precision highp float;\n"
    "in vec2 v_p; out vec4 o;\n"
    "uniform sampler2D u_font; uniform int u_glyph; uniform float u_on;\n"
    "void main(){ vec2 uv = v_p * 0.5 + 0.5;   /* row 0 = glyph top */\n"
    "  float a = texture(u_font, vec2((float(u_glyph) + uv.x) / 9.0, uv.y)).r;\n"
    "  if (a < 0.5) discard; o = vec4(vec3(0.95), 0.85 + 0.15 * u_on); }\n";

static GLuint compile(GLenum type, const char *src) {
    GLuint s = GLF.create_shader(type);
    GLF.shader_source(s, 1, &src, NULL);
    GLF.compile_shader(s);
    GLint ok = 0; GLF.get_shaderiv(s, 0x8B81 /* COMPILE_STATUS */, &ok);
    if (!ok) fprintf(stderr, "tg_touch_pad: shader compile failed\n");
    return s;
}
static GLuint program(const char *fs) {
    GLuint p = GLF.create_program();
    GLF.attach_shader(p, compile(0x8B31, k_vs));
    GLF.attach_shader(p, compile(0x8B30, fs));
    GLF.link_program(p);
    return p;
}

static GLuint s_text_prog[CTX_SLOTS];

static int ctx_slot(void) {
    SDL_GLContext ctx = SDL_GL_GetCurrentContext();
    if (!ctx) return -1;
    for (int i = 0; i < CTX_SLOTS; i++) if (S[i].ctx == ctx) return i;
    for (int i = 0; i < CTX_SLOTS; i++) if (!S[i].ctx) {
        load_gl();
        if (!GLF.loaded) return -1;
        S[i].ctx = ctx;
        S[i].prog = program(k_fs);
        s_text_prog[i] = program(k_text_fs);
        GLF.gen_vertex_arrays(1, &S[i].vao);
        S[i].u_rect = GLF.uniform_loc(S[i].prog, "u_rect");
        S[i].u_px = GLF.uniform_loc(S[i].prog, "u_px");
        S[i].u_col = GLF.uniform_loc(S[i].prog, "u_col");
        S[i].u_kind = GLF.uniform_loc(S[i].prog, "u_kind");
        S[i].u_glyph = GLF.uniform_loc(S[i].prog, "u_glyph");
        S[i].u_on = GLF.uniform_loc(S[i].prog, "u_on");
        /* Font atlas: 9 glyphs of 5x7 side by side, R8. */
        unsigned char px[7][45];
        for (int g = 0; g < 9; g++)
            for (int r = 0; r < 7; r++)
                for (int b = 0; b < 5; b++)
                    px[r][g * 5 + b] = (k_font[g][r] >> (4 - b)) & 1 ? 255 : 0;
        GLint align = 4; GLF.get_integerv(GL_UNPACK_ALIGNMENT, &align);
        GLF.pixel_storei(GL_UNPACK_ALIGNMENT, 1);
        GLF.gen_textures(1, &S[i].font);
        GLF.bind_texture(GL_TEXTURE_2D, S[i].font);
        GLF.tex_image_2d(GL_TEXTURE_2D, 0, 0x8229 /* R8 */, 45, 7, 0, 0x1903 /* RED */, GL_UNSIGNED_BYTE, px);
        GLF.tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        GLF.tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        GLF.tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812F /* CLAMP_TO_EDGE */);
        GLF.tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812F);
        GLF.pixel_storei(GL_UNPACK_ALIGNMENT, align);
        return i;
    }
    return -1;
}

static void draw_label(int slot, const tg_ctrl *c, float on, float vw, float vh) {
    const char *s = c->label;
    const int n = (int)strlen(s);
    const float ch = c->ry * 0.62f, cw = ch * 5.0f / 7.0f, gap = cw * 0.35f;
    const float total = n * cw + (n - 1) * gap;
    float x = c->cx - total * 0.5f + cw * 0.5f;
    GLuint p = s_text_prog[slot];
    GLF.use_program(p);
    GLF.u2f(GLF.uniform_loc(p, "u_px"), vw, vh);
    GLF.u1i(GLF.uniform_loc(p, "u_font"), 0);
    GLF.u1f(GLF.uniform_loc(p, "u_on"), on);
    const GLint u_rect = GLF.uniform_loc(p, "u_rect"), u_glyph = GLF.uniform_loc(p, "u_glyph");
    for (int k = 0; k < n; k++, x += cw + gap) {
        const char *g = strchr(k_font_chars, s[k]);
        if (!g) continue;
        GLF.u1i(u_glyph, (int)(g - k_font_chars));
        GLF.u4f(u_rect, x, c->cy, cw * 0.5f / 1.08f, ch * 0.5f / 1.08f);
        GLF.draw_arrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

static void draw_pad(SDL_Window *win) {
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(win, &pw, &ph);
    if (pw <= 0 || ph <= 0) return;
    int slot = ctx_slot();
    if (slot < 0) return;

    int pressed[C_COUNT], dmask;
    if (!T.mu) T.mu = SDL_CreateMutex();
    SDL_LockMutex(T.mu);
    layout((float)pw, (float)ph);
    memcpy(pressed, T.pressed, sizeof pressed);
    dmask = T.dpad_mask;
    tg_ctrl c[C_COUNT];
    memcpy(c, T.c, sizeof c);
    SDL_UnlockMutex(T.mu);

    /* Save the state the renderer relies on. */
    GLint prog = 0, vao = 0, fb = 0, abuf = 0, tex = 0, unit = 0, vp[4];
    GLF.get_integerv(0x8B8D /* CURRENT_PROGRAM */, &prog);
    GLF.get_integerv(0x85B5 /* VERTEX_ARRAY_BINDING */, &vao);
    GLF.get_integerv(0x8CA6 /* DRAW_FRAMEBUFFER_BINDING */, &fb);
    GLF.get_integerv(0x8894 /* ARRAY_BUFFER_BINDING */, &abuf);
    GLF.get_integerv(0x84E0 /* ACTIVE_TEXTURE */, &unit);
    GLF.active_texture(0x84C0 /* TEXTURE0 */);
    GLF.get_integerv(0x8069 /* TEXTURE_BINDING_2D */, &tex);
    GLF.get_integerv(GL_VIEWPORT, vp);
    GLint bsrc_rgb, bdst_rgb, bsrc_a, bdst_a, beq_rgb, beq_a;
    GLF.get_integerv(0x80C9, &bsrc_rgb); GLF.get_integerv(0x80C8, &bdst_rgb);
    GLF.get_integerv(0x80CB, &bsrc_a);   GLF.get_integerv(0x80CA, &bdst_a);
    GLF.get_integerv(0x8009, &beq_rgb);  GLF.get_integerv(0x883D, &beq_a);
    const GLboolean blend = GLF.is_enabled(GL_BLEND), scissor = GLF.is_enabled(GL_SCISSOR_TEST),
                    depth = GLF.is_enabled(GL_DEPTH_TEST), stencil = GLF.is_enabled(GL_STENCIL_TEST),
                    cull = GLF.is_enabled(GL_CULL_FACE);
    GLboolean cmask[4]; glGetBooleanv(GL_COLOR_WRITEMASK, cmask);

    GLF.bind_framebuffer(0x8CA9 /* DRAW_FRAMEBUFFER */, 0);
    GLF.viewport(0, 0, pw, ph);
    GLF.disable(GL_SCISSOR_TEST); GLF.disable(GL_DEPTH_TEST);
    GLF.disable(GL_STENCIL_TEST); GLF.disable(GL_CULL_FACE);
    GLF.color_mask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    GLF.enable(GL_BLEND);
    GLF.blend_equation(0x8006 /* FUNC_ADD */);
    GLF.blend_func_separate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    GLF.bind_vertex_array(S[slot].vao);
    GLF.bind_buffer(0x8892 /* ARRAY_BUFFER */, 0);
    GLF.bind_texture(GL_TEXTURE_2D, S[slot].font);

    static const float k_col[C_COUNT][3] = {
        {0.85f,0.85f,0.85f}, {0.55f,0.70f,1.00f}, {1.00f,0.45f,0.45f}, {0.95f,0.55f,0.85f},
        {0.35f,0.90f,0.70f}, {0.85f,0.85f,0.85f}, {0.85f,0.85f,0.85f}, {0.85f,0.85f,0.85f},
        {0.85f,0.85f,0.85f}, {0.85f,0.85f,0.85f}, {0.85f,0.85f,0.85f} };
    GLF.use_program(S[slot].prog);
    GLF.u2f(S[slot].u_px, (float)pw, (float)ph);
    for (int i = 0; i < C_COUNT; i++) {
        const float on = (float)pressed[i];
        GLF.u4f(S[slot].u_rect, c[i].cx, c[i].cy, c[i].rx / 1.08f, c[i].ry / 1.08f);
        GLF.u4f(S[slot].u_col, k_col[i][0], k_col[i][1], k_col[i][2], 1.0f);
        GLF.u1i(S[slot].u_kind, c[i].shape);
        GLF.u1i(S[slot].u_glyph, c[i].glyph);
        GLF.u1f(S[slot].u_on, on);
        GLF.draw_arrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    /* D-pad: brighten the held directions as small discs. */
    if (dmask) {
        const tg_ctrl *d = &c[C_DPAD];
        const float r = d->rx * 0.26f;
        const float off = d->rx * 0.58f;
        const float dirs[4][2] = { {0,-1}, {0,1}, {-1,0}, {1,0} };
        for (int k = 0; k < 4; k++) {
            if (!(dmask & (1 << k))) continue;
            GLF.u4f(S[slot].u_rect, d->cx + dirs[k][0] * off, d->cy + dirs[k][1] * off, r / 1.08f, r / 1.08f);
            GLF.u4f(S[slot].u_col, 1.0f, 1.0f, 1.0f, 1.0f);
            GLF.u1i(S[slot].u_kind, SHAPE_CIRCLE);
            GLF.u1i(S[slot].u_glyph, 0);
            GLF.u1f(S[slot].u_on, 1.0f);
            GLF.draw_arrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }
    for (int i = 0; i < C_COUNT; i++)
        if (c[i].label) draw_label(slot, &c[i], (float)pressed[i], (float)pw, (float)ph);

    /* Restore. */
    GLF.use_program((GLuint)prog);
    GLF.bind_vertex_array((GLuint)vao);
    GLF.bind_buffer(0x8892, (GLuint)abuf);
    GLF.bind_texture(GL_TEXTURE_2D, (GLuint)tex);
    GLF.active_texture((GLenum)unit);
    GLF.bind_framebuffer(0x8CA9, (GLuint)fb);
    GLF.viewport(vp[0], vp[1], vp[2], vp[3]);
    GLF.blend_equation((GLenum)beq_rgb);
    (void)beq_a;
    GLF.blend_func_separate((GLenum)bsrc_rgb, (GLenum)bdst_rgb, (GLenum)bsrc_a, (GLenum)bdst_a);
    if (blend) GLF.enable(GL_BLEND); else GLF.disable(GL_BLEND);
    if (scissor) GLF.enable(GL_SCISSOR_TEST);
    if (depth) GLF.enable(GL_DEPTH_TEST);
    if (stencil) GLF.enable(GL_STENCIL_TEST);
    if (cull) GLF.enable(GL_CULL_FACE);
    GLF.color_mask(cmask[0], cmask[1], cmask[2], cmask[3]);
}

bool tg_touch_pad_swap_window(SDL_Window *window) {
    static SDL_Window *s_last_window = NULL;
    int show = 0;
    if (T.mu && window != s_last_window) {   /* launcher -> game, or a re-created window */
        s_last_window = window;
        arm_watches();
    }
    if (T.mu) {
        SDL_LockMutex(T.mu);
        reconcile_locked();
        show = T.vjoy != NULL && T.want_visible;
        SDL_UnlockMutex(T.mu);
    }
    /* TG_TOUCH_FORCE=1 draws the pad regardless (desktop screenshots). */
    if (!show && SDL_getenv("TG_TOUCH_FORCE")) show = 1;
    if (show) draw_pad(window);
    return SDL_GL_SwapWindow(window);
}
