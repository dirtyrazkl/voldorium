/* xr.c -- OpenXR backend for Voldorium.
 * M1_XR=1 enables it; xr_init is called from video_enabled() once the GL context exists,
 * xr_present every rendered frame through composition layer projection.
 * Loader: dlopen/LoadLibrary openxr_loader.dll at runtime; resolve all
 * functions via xrGetInstanceProcAddr. Works on Windows + Linux (Monado / SteamVR). */

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(M1_GLES)
#include "glport.h"
#elif defined(_WIN32) || defined(__linux__)
#ifndef GL_GLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES 1      /* mesa's headers keep the gl prototypes behind this guard */
#endif
#include <GL/gl.h>
#include <GL/glext.h>
#endif
#if defined(__ANDROID__)
/* Quest standalone: the OpenXR loader in the APK, EGL + OpenGL ES (android_main.c, sdl_android.c) */
#include <jni.h>
#include <unistd.h>
#include <EGL/egl.h>
#define XR_USE_PLATFORM_ANDROID 1
#define XR_USE_GRAPHICS_API_OPENGL_ES 1
extern JavaVM *m1_android_vm;
extern jobject m1_android_activity;
#elif defined(_WIN32)
#define XR_USE_PLATFORM_WIN32 1          /* XrGraphicsBindingOpenGLWin32KHR */
#else
/* Minimal forward declarations of the X11/GLX handle types openxr_platform.h uses for
   XrGraphicsBindingOpenGLXlibKHR: pointers, never dereferenced here (the runtime and SDL
   own them), so no X11/GLX headers are needed on Linux. */
typedef struct _XDisplay Display;      /* Xlib.h  -- opaque handle */
typedef char *GLXFBConfig;          /* glxext.h -- pointer handle */
typedef unsigned long GLXDrawable;     /* X.h       -- pointer-sized id */
typedef char *GLXContext;            /* glx.h     -- pointer handle */
#define XR_USE_PLATFORM_XLIB 1           /* XrGraphicsBindingOpenGLXlibKHR */
#endif

#if !defined(__ANDROID__)
#define XR_USE_GRAPHICS_API_OPENGL 1     /* XrSwapchainImageOpenGLKHR        */
#endif

/* ---- Xlib/GLX handles (Linux only) -----------------------------------------
   SDL owns the window and GL context; Monado (WiVRn) wants their real handles in the session
   binding, so resolve them from libGL/libX11 through dlsym. All symbols are one-to-one with
   the Xlib calls they wrap -- no X11/GLX headers needed, same as the handle types above. ---- */


#define XR_NO_PROTOTYPES 1               /* resolve everything via GI         */

#include "xr/openxr_platform.h"

#if defined(__linux__) && !defined(__ANDROID__)
typedef Display *(*xgld_glGetCurrentDisplayT)(void);
typedef unsigned long (*xgld_GLXGetCurrentDrawableT)(void);
static xgld_glGetCurrentDisplayT   gl_get_current_display;
static xgld_GLXGetCurrentDrawableT gl_get_current_drawable;

static int xri_sdl_x11_info(void *win, void **out_disp, unsigned long *out_win);

static int xri_glx_fill(XrGraphicsBindingOpenGLXlibKHR *gb, void *win)
{
    static void *xlib = NULL, *glh = NULL;
    if (!xlib) {
        xlib = dlopen("libX11.so.6", RTLD_LAZY);
        if (!xlib) xlib = dlopen("libX11.so", RTLD_LAZY);
        glh = dlopen("libGL.so.1", RTLD_LAZY);
        if (!glh) glh = dlopen("libGL.so", RTLD_LAZY);
    }
    *(void **)&gl_get_current_display  = dlsym(glh, "glXGetCurrentDisplay");
    *(void **)&gl_get_current_drawable = dlsym(glh, "glXGetCurrentDrawable");
    if (!gl_get_current_display || !gl_get_current_drawable) return -1;
    gb->xDisplay    = gl_get_current_display();
    gb->glxDrawable = gl_get_current_drawable();
    /* SDL2 on this driver creates its X11 context through EGL (libnvidia-egl-xlib is loaded
       into the process), so the GLX per-thread current state stays empty while the window and
       context exist: ask SDL for the X11 Display pointer instead, and let Monado bind with the
       drawable/visualid it can derive itself. */
    if (!gb->xDisplay && win) {
        void *disp; unsigned long wnd;
        if (xri_sdl_x11_info(win, &disp, &wnd) == 0 && disp) {
            gb->xDisplay = disp;
            gb->glxDrawable = wnd;
        }
    }
    /* Monado validates glxFBConfig/visualid are real (2026-12-14: session failed with
       "XrGraphicsBindingOpenGLXlibKHR::glxFBConfig is NULL"). glXChooseFBConfig rejects
       bare GLX_RGBA/DOUBLEBUFFER tokens on Xwayland, so scan glXGetFBConfigs and pick
       the first true-color config with depth 24, stencil >= 8, doublebuffered.
       GLX consts: DEPTH_SIZE=12, STENCIL_SIZE=13, DOUBLEBUFFER=5, X_VISUAL_TYPE=21,
       TrueColor=0. XVisualInfo: visualid at +8. */
    {
        typedef void *(*xgfbc_t)(void *, int, int *);
        typedef int (*xgc_t)(void *, void *, int, int *);
        typedef void *(*xgvfbc_t)(void *, void *);
        static xgfbc_t p_all = NULL;
        static xgc_t p_cfg = NULL;
        static xgvfbc_t p_visi = NULL;
        if (!p_all) {
            p_all  = (xgfbc_t)dlsym(glh, "glXGetFBConfigs");
            p_cfg  = (xgc_t)dlsym(glh, "glXGetConfig");
            p_visi = (xgvfbc_t)dlsym(glh, "glXGetVisualFromFBConfig");
        }
        if (p_all && p_cfg && p_visi && gb->xDisplay) {
            int n = 0;
            void **cfgs = p_all(gb->xDisplay, 0 /* single Xwayland screen */, &n);
            for (int i = 0; cfgs && i < n; i++) {
                int depth = 0, stencil = 0, dbl = 0, vt = -1;
                if (p_cfg(gb->xDisplay, cfgs[i], 12, &depth) ||
                    p_cfg(gb->xDisplay, cfgs[i], 13, &stencil) ||
                    p_cfg(gb->xDisplay, cfgs[i], 5, &dbl) ||
                    p_cfg(gb->xDisplay, cfgs[i], 21, &vt))
                    continue;
                if (depth == 24 && stencil >= 8 && dbl && vt == 0) {
                    void *vi = p_visi(gb->xDisplay, cfgs[i]);
                    gb->glxFBConfig = cfgs[i];
                    if (vi) gb->visualid = *(unsigned int *)((char *)vi + 8);
                    printf("xr: picked FBConfig %d of %d (depth %d stencil %d visualid %u)\nn", i, n, depth, stencil, gb->visualid);
                    break;
                }
            }
            if (!gb->glxFBConfig && cfgs && n > 0) {
                void *vi = p_visi(gb->xDisplay, cfgs[0]);
                gb->glxFBConfig = cfgs[0];
                if (vi) gb->visualid = *(unsigned int *)((char *)vi + 8);
                printf("xr: FBConfig fallback visualid %u\nn", gb->visualid);
            }
        }
    }
    return gb->xDisplay ? 0 : -1;   /* drawable may be 0 (EGL-created context) */
}

/* the window's X11 Display* and Window (drawable), via SDL_GetWindowWMInfo resolved from libSDL2
   through dlsym so xr.c stays headerless. Struct layout on 64-bit Linux:
     [0..2] version, [4..7] subsystem enum, union starts at offset 8:
       x11.display  (Display *)  at offset  8
       x11.window   (Window/XID) at offset 16 */
static int xri_sdl_x11_info(void *win, void **out_disp, unsigned long *out_win)
{
    static void *sdl = NULL;
    static int (*gwm)(void *, void *) = NULL;   /* SDL_GetWindowWMInfo(window, info) */
    if (!sdl) {
        sdl = dlopen("libSDL2-2.0.so.0", RTLD_LAZY | RTLD_GLOBAL);
        if (!sdl) sdl = dlopen("libSDL2.so.0", RTLD_LAZY | RTLD_GLOBAL);
        if (!sdl) sdl = dlopen("libSDL2.so", RTLD_LAZY | RTLD_GLOBAL);
        if (sdl)
            gwm = (int (*)(void *, void *))dlsym(sdl, "SDL_GetWindowWMInfo");
    }
    if (!gwm || !win) return -1;
    unsigned char info[64];   /* plenty of room for the union */
    memset(info, 0, sizeof(info));
    info[0] = 2;              /* SDL_MAJOR_VERSION: caller must set version before calling */
    info[1] = 32;             /* SDL_MINOR_VERSION */
    if (!gwm(win, info)) return -1;
    int subs = *(int *)(info + 4);   /* subsystem at offset 4 */
    if (subs != 2) {                 /* not X11 (e.g. Wayland=5) */
        printf("xr: WMInfo subsystem %d (not X11)\n", subs);
        return -1;
    }
    *out_disp = *(void **)(info + 8);              /* x11.display at offset 8 */
    *out_win  = *(unsigned long *)(info + 16);      /* x11.window  at offset 16 */
    printf("xr: SDL_GetWindowWMInfo -> display %p, window %lu\n", *out_disp, *out_win);
    return 0;
}
#endif

#if defined(__linux__) && !defined(__ANDROID__)
/* The window's wl_display* / wl_surface*, via SDL_GetWindowWMInfo dlsym'd from libSDL2.
   SDL_SysWMinfo layout on 64-bit Linux: version bytes at 0..1, subsystem int at +4,
   union at +8: wayland.display at +8, wayland.surface at +16 (SDL_SYSWM_WAYLAND = 6;
   the old "Wayland=5" note in xri_sdl_x11_info was wrong -- 5 is UIKit). Monado/WiVRn
   take XrGraphicsBindingOpenGLWaylandKHR for exactly these two handles. */
static int xri_sdl_wayland_info(void *win, void **out_disp, void **out_surf)
{
    static int (*gwm)(void *, void *) = NULL;
    if (!gwm) {
        void *sdl = dlopen("libSDL2-2.0.so.0", RTLD_LAZY | RTLD_GLOBAL);
        if (!sdl) sdl = dlopen("libSDL2.so.0", RTLD_LAZY | RTLD_GLOBAL);
        if (!sdl) sdl = dlopen("libSDL2.so", RTLD_LAZY | RTLD_GLOBAL);
        if (sdl) gwm = (int (*)(void *, void *))dlsym(sdl, "SDL_GetWindowWMInfo");
    }
    if (!gwm || !win) return -1;
    unsigned char info[64];
    memset(info, 0, sizeof(info));
    info[0] = 2;              /* SDL_MAJOR_VERSION */
    info[1] = 32;             /* SDL_MINOR_VERSION */
    if (!gwm(win, info)) return -1;
    int subs = *(int *)(info + 4);
    if (subs != 6) {
        printf("xr: WMInfo subsystem %d (not Wayland)\n", subs);
        return -1;
    }
    *out_disp = *(void **)(info + 8);
    *out_surf = *(void **)(info + 16);
    printf("xr: wayland display %p, surface %p\n", *out_disp, *out_surf);
    return 0;
}
#endif

/* ---- resolved function pointers ----------------------------------------- */

static PFN_xrGetInstanceProcAddr          xri_GIPA;
static PFN_xrGetSystem                    xri_GetSystem;
static PFN_xrEnumerateViewConfigurations  xri_EnumVCT;
static PFN_xrGetViewConfigurationProperties xri_GetVCTProps;
static PFN_xrEnumerateViewConfigurationViews xri_EnumVCViews;
static PFN_xrCreateSession               xri_CreateSession;
static PFN_xrDestroySession              xri_DestroySession;
static PFN_xrEnumerateSwapchainImages    xri_EnumSCImages;
static PFN_xrAcquireSwapchainImage       xri_Acquire;
static PFN_xrWaitSwapchainImage          xri_Wait;
static PFN_xrReleaseSwapchainImage       xri_Release;
static PFN_xrBeginFrame                  xri_BeginFrame;
static PFN_xrEndFrame                    xri_EndFrame;
static PFN_xrLocateViews                 xri_LocateViews;
static PFN_xrCreateReferenceSpace        xri_CreateRefSpace;
static PFN_xrLocateSpace                 xri_LocateSpace;
static PFN_xrDestroySpace                xri_DestroySpace;
static PFN_xrBeginSession                 xri_BeginSession;
static PFN_xrWaitFrame                     xri_WaitFrame;

/* ---- state ---------------------------------------------------------------- */

int xr_ready = -2;           /* -2 not tried, -1 failed/disabled, >=0: view count */

static XrInstance        xri_instance;
static XrSystemId        xri_system;
static XrSession         xri_session;
static XrSpace           xri_refSpace;
static XrSpace           xri_stageSpace;	/* STAGE (origin on the real floor), for VR ROOM; may be 0 */
static float             xri_floor_y = 0;	/* the floor's height in xri_refSpace (LOCAL) */
static int               xri_floor_ok;
static uint32_t          xri_viewCount;
static int               xri_swapReady;     /* images acquired and waiting */



typedef unsigned int GLuint;
int               xri_resolve_fbo;   /* set by render.c before xr_present */
#define XRI_MAX_VIEWS 4

typedef struct {
    int     w, h;               /* recommendedImageRectWidth/Height */
    XrSwapchain  handle;
    GLuint    tex;              /* GL texture id from XR_KHR_opengl_enumerate */
    GLuint    fbo;              /* FBO with tex as color attachment (for blit)   */
    uint32_t imgCount;          /* number of swapchain images enumerated */
    GLuint    imgs[8];          /* all enumerated GL texture ids, indexed by Acquire */
    GLuint    depth;            /* depth+stencil renderbuffer for the 3D eye pass (lazy) */
    GLuint    ms_fbo, ms_col, ms_ds;	/* anti-aliasing: multisampled eye buffer (xr_eye_msaa) */
    int       ms_n;             /* its samples (0: none made) */
    int       ms_dirty;         /* drawn into since the last resolve */
    GLuint    rt_fbo[8], rt_ds;	/* Quest anti-aliasing: one framebuffer per swapchain image, samples in tile memory */
    int       rt_n;             /* their samples (0: none made) */
    GLuint    cur_fbo;          /* the framebuffer the eye is drawn into this frame */
} XrvView;
static int xri_sc_format;	/* the swapchain's GL format (the multisampled buffer matches it) */

static XrvView   xri_views[4];  /* up to 4 views (dual is typical) */

static uint32_t          xri_acqIdx;        /* current swapchain image index */
static int64_t           xri_frame_count;   /* frame counter for display time */


static int64_t           xri_frame_inc;     /* ~60 fps display time increment */
/* ---- loader ---------------------------------------------------------------- */

#ifdef _WIN32
typedef HMODULE (*xld_fn)(const char *path);
static void *xri_lib_handle;
static int  xri_dlclose(void *h) { return CloseHandle((HANDLE)h) ? 0 : -1; }
#else
static void *xri_lib_handle;
#define xri_dlclose(h) dlclose(h)
#endif

static int xri_load_library(const char **names, int n) {
    for (int i = 0; i < n; i++) {
        void *h;
#ifdef _WIN32
        h = LoadLibraryA(names[i]);
#else
        h = dlopen(names[i], RTLD_LAZY);
#endif
        if (h) { xri_lib_handle = h; return 0; }
    }
    return -1; /* no loader found */
}

static int xri_getsym(void **fn, const char *name) {
#ifdef _WIN32
    FARPROC f = GetProcAddress((HMODULE)xri_lib_handle, name);
    if (!f) return -1;
    *fn = (void *)f;
#else
    void *f = dlsym(xri_lib_handle, name);
    if (!f) return -1;
    *fn = (void *)f;
#endif
    return 0; /* OK */
}

static int xri_resolve(void **fn, const char *name) {
    void *f = NULL;
    if (xri_getsym(&f, name)) return -1;
    *fn = f;
    return 0;
}

/* ---- xr_init -------------------------------------------------------------- */

/* Read a file into buf; 0 on success. Used for the XR_RUNTIME_JSON manifest. */
static int xri_read_file(const char *path, char *buf, int cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    int n = (int)fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = '\0';
    return n ? 0 : -1;
}

/* Value of "key" in a flat JSON object: copied into a static buffer and
   NUL-terminated at the closing quote (the old code returned a pointer into
   the manifest, so the "path" ran past the quote into the rest of the file and
   dlopen of it always failed -- WiVRn manifest, 2026-12-14). */
static char xri_json_val[1024];
static const char *xri_json_find(const char *json, const char *key) {
    /* walk the quoted strings; one that equals key and is followed by ':' gives
     * the value string (skipping whitespace) */
    size_t kl = strlen(key);
    const char *q = strstr(json, "\"");
    while (q) {
        /* a quoted string equal to key: q[0] is the opening quote.
         * q[kl+1] is the CLOSING quote of the key itself; the character after
         * it must be ':' -- comparing against '\"' never matched, so every
         * lookup failed. */
        if (!strncmp(q + 1, key, kl) && q[kl + 1] == '\"' && q[kl + 2] == ':') {
            const char *colon = strchr(q + kl + 2, ':');      /* value must follow ':' */
            const char *v = colon ? colon + 1 : NULL;
            while (v && (*v == ' ' || *v == '\t' || *v == '\n')) v++;
            if (v && *v == '\"') {
                const char *end = strchr(v + 1, '\"');
                if (end) {
                    size_t n = (size_t)(end - (v + 1));
                    if (n >= sizeof xri_json_val) n = sizeof xri_json_val - 1;
                    memcpy(xri_json_val, v + 1, n);
                    xri_json_val[n] = 0;
                    return xri_json_val;
                }
            }
        }
        q = strstr(q + 1, "\"");
    }
    return NULL;
}

/* dlopen/LoadLibrary by full path or name; system dirs resolve the latter. */
static void *xri_load_path(const char *path) {
#ifdef _WIN32
    return LoadLibraryA(path);
#else
    return dlopen(path, RTLD_LAZY);
#endif
}

/* ---- Cinema-screen renderer ----------------------------------------------
   The game draws one flat frame, so instead of blitting the same image over
   both eyes (screen glued to the face), we draw it onto a world-space quad:
   a TV-sized virtual screen ~2.4 m ahead of the player, HotD-VR-mod style.
   Per-eye parallax comes free from the poses xrLocateViews returns. If the
   shader init fails we keep the old straight-blit path as a fallback. */
#include <math.h>
double xr_now(void);
int xr_eye_msaa(void);
static void xr_timing(double waited, long long period_ns);

typedef struct { float m[16]; } xrm4;   /* column-major, GL order */

static void xrm_mul(xrm4 *o, const xrm4 *a, const xrm4 *b) {
    xrm4 t;
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++)
            t.m[c*4+r] = a->m[r]*b->m[c*4] + a->m[4+r]*b->m[c*4+1] + a->m[8+r]*b->m[c*4+2] + a->m[12+r]*b->m[c*4+3];
    *o = t;
}

/* view matrix = inverse of an XrPosef: (R^T | -R^T t) */
static void xrm_view_pose(xrm4 *o, const XrPosef *p) {
    float x = p->orientation.x, y = p->orientation.y, z = p->orientation.z, w = p->orientation.w;
    float r00 = 1-2*(y*y+z*z), r01 = 2*(x*y-w*z),   r02 = 2*(x*z+w*y);
    float r10 = 2*(x*y+w*z),   r11 = 1-2*(x*x+z*z), r12 = 2*(y*z-w*x);
    float r20 = 2*(x*z-w*y),   r21 = 2*(y*z+w*x),   r22 = 1-2*(x*x+y*y);
    float tx = p->position.x, ty = p->position.y, tz = p->position.z;
    o->m[0]=r00; o->m[1]=r01; o->m[2]=r02;  o->m[3]=0;
    o->m[4]=r10; o->m[5]=r11; o->m[6]=r12;  o->m[7]=0;
    o->m[8]=r20; o->m[9]=r21; o->m[10]=r22; o->m[11]=0;
    o->m[12]=-(r00*tx + r10*ty + r20*tz);
    o->m[13]=-(r01*tx + r11*ty + r21*tz);
    o->m[14]=-(r02*tx + r12*ty + r22*tz);
    o->m[15]=1;
}

/* perspective from an OpenXR per-eye FOV (radians; up/down positive magnitudes) */
static void xrm_persp_fov(xrm4 *o, const XrFovf *f, float n, float fa) {
    float tu = tanf(f->angleUp), td = tanf(f->angleDown), tl = tanf(f->angleLeft), tr = tanf(f->angleRight);
    memset(o, 0, sizeof(*o));
    o->m[0]  = 2/(tr-tl);
    o->m[5]  = 2/(tu-td);
    o->m[8]  = (tr+tl)/(tr-tl);
    o->m[9]  = (tu+td)/(tu-td);
    o->m[10] = -(fa+n)/(fa-n);
    o->m[11] = -1;
    o->m[14] = -2*fa*n/(fa-n);
}

/* translate * scale model matrix */
static void xrm_model(xrm4 *o, float cx, float cy, float cz, float sx, float sy) {
    memset(o, 0, sizeof(*o));
    o->m[0]=sx; o->m[5]=sy; o->m[10]=1; o->m[15]=1;
    o->m[12]=cx; o->m[13]=cy; o->m[14]=cz;
}

static GLuint xri_screen_prog = 0, xri_screen_vao = 0;
static GLint  xri_u_mvp = -1, xri_u_tex = -1, xri_u_solid = -1;
static int    xri_screen_ok = 0;
#if defined(__ANDROID__)
static void xri_mv_create(PFN_xrCreateSwapchain create, uint32_t nviews);	/* multiview (below) */
static int xri_mv_used;	/* this frame's eyes went to the multiview swapchain */
static XrSwapchain xri_mv_sc;
static int xri_mv_w, xri_mv_h;
#endif

/* MR passthrough (Meta runtimes only; WiVRn/Monado leave it off) */
static XrPassthroughFB      xri_pt;
static XrPassthroughLayerFB xri_ptlayer;
static int xri_want_floor = 0;
static int xri_pt_ok = 0, xri_want_pt = 0, xri_want_perf = 0, xri_want_thread = 0, xri_want_hz = 0;
static int xri_pt_running = 0;	/* the camera feed + its layer are running (only in MR / ROOM) */
static void xri_pt_set(int on);
static void xri_srgb_raw(void);
static int xr_msaa;
static int xri_has_alpha_blend = 0;	/* runtime offers XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND */
extern int xr3d_mr;	/* MR on (below) */

#if defined(__ANDROID__) || defined(M1_GLES)
#define XR_GLSL_VS \
    "#version 300 es\nprecision highp float;\n" \
    "in vec2 aPos; in vec2 aUV; out vec2 vUV; uniform mat4 uMVP;\n" \
    "void main(){ vUV = aUV; gl_Position = uMVP * vec4(aPos, 0.0, 1.0); }"
#define XR_GLSL_FS \
    "#version 300 es\nprecision highp float;\n" \
    "in vec2 vUV; out vec4 oCol; uniform sampler2D uTex; uniform float uSolid;\n" \
    "void main(){ vec4 t = texture(uTex, vUV); oCol = uSolid > 0.5 ? vec4(t.rgb, 1.0) : t; }"  /* solid: the game's alpha is not coverage (MR flicker); else premultiplied (HUD) */
#else
#define XR_GLSL_VS \
    "#version 150 core\n" \
    "in vec2 aPos; in vec2 aUV; out vec2 vUV; uniform mat4 uMVP;\n" \
    "void main(){ vUV = aUV; gl_Position = uMVP * vec4(aPos, 0.0, 1.0); }"
#define XR_GLSL_FS \
    "#version 150 core\n" \
    "in vec2 vUV; out vec4 oCol; uniform sampler2D uTex; uniform float uSolid;\n" \
    "void main(){ vec4 t = texture(uTex, vUV); oCol = uSolid > 0.5 ? vec4(t.rgb, 1.0) : t; }"  /* solid: the game's alpha is not coverage (MR flicker); else premultiplied (HUD) */
#endif

static GLuint xri_compile(uint32_t type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512]; glGetShaderInfoLog(s, 512, NULL, log);
        printf("xr: shader compile failed: %s\n", log);
        glDeleteShader(s); return 0;
    }
    return s;
}

static int xr_screen_init(void) {
    GLuint vs = xri_compile(GL_VERTEX_SHADER, XR_GLSL_VS);
    GLuint fs = xri_compile(GL_FRAGMENT_SHADER, XR_GLSL_FS);
    if (!vs || !fs) return 0;
    xri_screen_prog = glCreateProgram();
    glAttachShader(xri_screen_prog, vs);
    glAttachShader(xri_screen_prog, fs);
    glBindAttribLocation(xri_screen_prog, 0, "aPos");
    glBindAttribLocation(xri_screen_prog, 1, "aUV");
    glLinkProgram(xri_screen_prog);
    glDeleteShader(vs); glDeleteShader(fs);
    GLint ok = 0; glGetProgramiv(xri_screen_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512]; glGetProgramInfoLog(xri_screen_prog, 512, NULL, log);
        printf("xr: screen program link failed: %s\n", log);
        xri_screen_prog = 0; return 0;
    }
    xri_u_mvp = glGetUniformLocation(xri_screen_prog, "uMVP");
    xri_u_tex = glGetUniformLocation(xri_screen_prog, "uTex");
    xri_u_solid = glGetUniformLocation(xri_screen_prog, "uSolid");

    /* unit quad, triangle strip: pos.xy + uv */
    static const float quad[4][4] = {
        { -1, -1,  0, 0 },
        {  1, -1,  1, 0 },
        { -1,  1,  0, 1 },
        {  1,  1,  1, 1 },
    };
    glGenVertexArrays(1, &xri_screen_vao);
    glBindVertexArray(xri_screen_vao);
    GLuint vbo; glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (void*)8);
    glBindVertexArray(0);
    printf("xr: cinema screen renderer ok\n");
    return 1;
}

int xr_init(void *window, void *gl_context) {
    int env = getenv("M1_XR") ? atoi(getenv("M1_XR")) : 0;
    if (env <= 0) { xr_ready = -1; return -1; }

    /* XR_RUNTIME_JSON manifest: open the runtime it names directly, so a generic
     * loader never has to find the manifest itself. The ported machine's runtime
     * json (/usr/share/openxr/1/openxr_monado.json) carries library_path
     * "libopenxr_monado.so", which resolves through the system dirs. */
    char json_buf[8192];
    const char *json_path = getenv("XR_RUNTIME_JSON");
    int have_lib = 0;
    if (json_path && xri_read_file(json_path, json_buf, sizeof(json_buf)) == 0) {
        const char *lib = xri_json_find(json_buf, "lib_path");
        if (!lib || !*lib) lib = xri_json_find(json_buf, "library_path");
        if (lib && *lib) {
            void *h = xri_load_path(lib);
            if (h) { have_lib = 1; xri_lib_handle = h; }
        }
    }

#ifdef _WIN32
    const char *loader_names[] = { "openxr_loader.dll", "openxr.dll" };
    int nl = 2;
#elif defined(__ANDROID__)
    const char *loader_names[] = { "libopenxr_loader.so" };
    int nl = 1;
#else
    const char *loader_names[] = { "libopenxr_loader.so.1", "libopenxr_loader.so", "libopenxr.so" };
    int nl = 3;
#endif

    if (!have_lib) {
        /* no manifest (or none with a runtime lib): generic loader, as before */;
        printf("xr: no usable XR_RUNTIME_JSON manifest; generic loader\n");
        if (xri_load_library(loader_names, nl)) { printf("xr: no loader found\n"); xr_ready = -1; return -1; }
        printf("xr: loader loaded\n");
    } else {
        printf("xr: runtime from XR_RUNTIME_JSON manifest (%s)\n", json_path);
    }

    /* Resolve xrGetInstanceProcAddr from the open library. Runtimes built for the
       1.1 negotiation interface (system Monado, WiVRn) export only
       xrNegotiateLoaderRuntimeInterface -- for those, fall back to the generic
       loader, which reads XR_RUNTIME_JSON itself and negotiates (the path that
       produced a working session 2026-12-13). */
    void *gipa_fn = NULL;
    if (xri_resolve(&gipa_fn, "xrGetInstanceProcAddr")) {
        printf("xr: manifest lib exports no xrGetInstanceProcAddr; generic loader\n");
        xri_dlclose(xri_lib_handle);
        if (xri_load_library(loader_names, nl)) { printf("xr: no loader found\n"); xr_ready = -1; return -1; }
        printf("xr: loader loaded\n");
        /* and resolve GIPA from the loader we just opened (it exports it) */
        if (xri_resolve(&gipa_fn, "xrGetInstanceProcAddr")) { printf("xr: loader has no xrGetInstanceProcAddr\n"); xr_ready = -1; return -1; }
    }
    xri_GIPA = (PFN_xrGetInstanceProcAddr)gipa_fn;
#if defined(__ANDROID__)
    {
        /* the Android loader needs the Java VM and the activity before anything else */
        PFN_xrInitializeLoaderKHR li_fn = NULL;
        xri_GIPA(XR_NULL_HANDLE, "xrInitializeLoaderKHR", (PFN_xrVoidFunction *)&li_fn);
        if (li_fn) {
            XrLoaderInitInfoAndroidKHR li = { XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR };
            li.applicationVM = m1_android_vm;
            li.applicationContext = m1_android_activity;
            XrResult lr = li_fn((const XrLoaderInitInfoBaseHeaderKHR *)&li);
            printf("xr: loader init (Android) -> %d\n", (int)lr);
        }
    }
#endif

    /* Resolve xrCreateInstance from the same library */
    void *ci_fn = NULL;
    if (xri_resolve(&ci_fn, "xrCreateInstance")) { xri_dlclose(xri_lib_handle); xr_ready = -1; return -1; }
    PFN_xrCreateInstance xr_CreateInstance_inst = (PFN_xrCreateInstance)ci_fn;

    /* application info */
    XrInstanceCreateInfo ic = {0};
    ic.type = XR_TYPE_INSTANCE_CREATE_INFO;
    strncpy(ic.applicationInfo.engineName, "Voldorium", sizeof(ic.applicationInfo.engineName) - 1);
    strncpy(ic.applicationInfo.applicationName, "Voldorium", sizeof(ic.applicationInfo.applicationName) - 1);
    ic.applicationInfo.applicationVersion = XR_MAKE_VERSION(1, 0, 0);
    ic.applicationInfo.engineVersion = XR_MAKE_VERSION(1, 0, 0);
    ic.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);

#if defined(__ANDROID__)
    const char *ext_names[8] = { "XR_KHR_opengl_es_enable", "XR_KHR_android_create_instance" };
    const uint32_t ext_base = 2;
    XrInstanceCreateInfoAndroidKHR aci = { XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR };
    aci.applicationVM = m1_android_vm;
    aci.applicationActivity = m1_android_activity;
    ic.next = &aci;
    /* optional, enabled when the runtime lists them: passthrough (MR), CPU/GPU clock levels,
       the render thread hint (Meta on Quest) */
    static const char *const ext_opt[] = { "XR_FB_passthrough", "XR_EXT_performance_settings", "XR_KHR_android_thread_settings",
                                           "XR_FB_display_refresh_rate", "XR_EXT_local_floor" };
#else
    const char *ext_names[4] = { "XR_KHR_opengl_enable" };
    const uint32_t ext_base = 1;
    static const char *const ext_opt[] = { "XR_FB_passthrough", "XR_EXT_local_floor" };
#endif
    ic.enabledExtensionCount = ext_base;
    ic.enabledExtensionNames = ext_names;

    /* Probe for the optional extensions: enable only what the runtime lists, else
       CreateInstance fails. */
    {
        PFN_xrVoidFunction ef = NULL;
        xri_GIPA(NULL, "xrEnumerateInstanceExtensionProperties", &ef);
        PFN_xrEnumerateInstanceExtensionProperties e = (PFN_xrEnumerateInstanceExtensionProperties)ef;
        if (e) {
            uint32_t cnt = 0;
            XrResult pr = e(NULL, 0, &cnt, NULL);   /* capacity query */
            if ((pr == XR_SUCCESS || pr == XR_ERROR_SIZE_INSUFFICIENT) && cnt > 0) {
                XrExtensionProperties *probe = calloc(cnt, sizeof(*probe));
                for (uint32_t k = 0; k < cnt; k++) probe[k].type = XR_TYPE_EXTENSION_PROPERTIES;
                pr = probe ? e(NULL, cnt, &cnt, probe) : XR_ERROR_OUT_OF_MEMORY;
                for (uint32_t k = 0; pr == XR_SUCCESS && k < cnt; k++)
                    for (size_t o = 0; o < sizeof(ext_opt) / sizeof(ext_opt[0]); o++)
                        if (!strcmp(probe[k].extensionName, ext_opt[o])) {
                            ext_names[ic.enabledExtensionCount++] = ext_opt[o];
                            const char *nm = ext_opt[o];
                            if (!strcmp(nm, "XR_FB_passthrough")) xri_want_pt = 1;
                            if (!strcmp(nm, "XR_EXT_performance_settings")) xri_want_perf = 1;
                            if (!strcmp(nm, "XR_KHR_android_thread_settings")) xri_want_thread = 1;
                            if (!strcmp(nm, "XR_FB_display_refresh_rate")) xri_want_hz = 1;
                            if (!strcmp(nm, "XR_EXT_local_floor")) xri_want_floor = 1;
                            printf("xr: runtime lists %s\n", ext_opt[o]);
                        }
                free(probe);
            }
        }
    }

    printf("xr: calling CreateInstance...\n");
    XrResult res = xr_CreateInstance_inst(&ic, &xri_instance);
    printf("xr: CreateInstance -> %d\n", res);
    if (res != XR_SUCCESS) { xri_dlclose(xri_lib_handle); xr_ready = -1; return -1; }

    /* Resolve instance-level and session-level functions via GI with instance */
    struct { const char *name; void **fn; } funcs[] = {
        { "xrGetSystem", (void*)&xri_GetSystem },
        { "xrEnumerateViewConfigurations", (void*)&xri_EnumVCT },
        { "xrGetViewConfigurationProperties", (void*)&xri_GetVCTProps },
        { "xrEnumerateViewConfigurationViews", (void*)&xri_EnumVCViews },
        { "xrCreateSession", (void*)&xri_CreateSession },
        { "xrDestroySession", (void*)&xri_DestroySession },
        { "xrEnumerateSwapchainImages", (void*)&xri_EnumSCImages },
        { "xrAcquireSwapchainImage", (void*)&xri_Acquire },
        { "xrWaitSwapchainImage", (void*)&xri_Wait },
        { "xrReleaseSwapchainImage", (void*)&xri_Release },
        { "xrBeginFrame", (void*)&xri_BeginFrame },
        { "xrEndFrame", (void*)&xri_EndFrame },
        { "xrLocateViews", (void*)&xri_LocateViews },
        { "xrCreateReferenceSpace", (void*)&xri_CreateRefSpace },
        { "xrLocateSpace", (void*)&xri_LocateSpace },
        { "xrDestroySpace", (void*)&xri_DestroySpace },
        { "xrBeginSession", (void*)&xri_BeginSession },
        { "xrWaitFrame", (void*)&xri_WaitFrame },
    };
    for (int i = 0; i < (int)(sizeof(funcs)/sizeof(funcs[0])); i++) {
        PFN_xrVoidFunction f = NULL;
        if (!xri_GIPA(xri_instance, funcs[i].name, &f)) {} *funcs[i].fn = (void *)f;
    }

    /* Get the system ID */
    XrSystemGetInfo si = {0};
    si.type = XR_TYPE_SYSTEM_GET_INFO;
    si.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    printf("xr: calling GetSystem...\n");
    res = xri_GetSystem(xri_instance, &si, &xri_system);
    printf("xr: GetSystem -> %d\n", res);
    if (res != XR_SUCCESS) { xr_ready = -1; return -1; }

    /* Enumerate view configurations.
     * NOTE: single shot with an array. libopenxr_wivrn.so segfaults on the usual
     * two-step pattern (capacity>0 with viewConfigurationTypes=NULL count query) --
     * bisected with a standalone probe on WiVRn/WayVR, 2026-12-13. */
    uint32_t nVC = 4;
    XrViewConfigurationType vcTypes[4];
    printf("xr: calling EnumVCT...\n");
    XrResult vr = xri_EnumVCT(xri_instance, xri_system, 4, &nVC, vcTypes);
    printf("xr: EnumVCT -> %d (nVC=%u)\n", vr, nVC);
    if (vr != XR_SUCCESS && vr != XR_ERROR_SIZE_INSUFFICIENT) { xr_ready = -1; return -1; }
    if (vr == XR_ERROR_SIZE_INSUFFICIENT) {
        /* more configurations than 4: ask for a roomy list instead of zeroing nVC */
        XrViewConfigurationType big[24];
        uint32_t nb = 24;
        vr = xri_EnumVCT(xri_instance, xri_system, 24, &nb, big);
        if (vr != XR_SUCCESS) { xr_ready = -1; return -1; }
        for (uint32_t i = 0; i < nb && i < 4; i++) vcTypes[i] = big[i];
        nVC = nb > 4 ? 4 : nb;
    }

    /* Find primary stereo */
    XrViewConfigurationType *stereo = NULL;
    for (uint32_t i = 0; i < nVC; i++)
        if (vcTypes[i] == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO) { stereo = &vcTypes[i]; break; }
    printf("xr: found stereo=%s\n", stereo ? "yes" : "no");
    if (!stereo) { printf("xr: NO STEREO MODE\n"); xr_ready = -1; return -1; }

    /* Which environment blend modes the runtime offers: ALPHA_BLEND (or ADDITIVE) means the
       headset can show the real room behind transparent pixels (MR passthrough). */
    {
        PFN_xrVoidFunction ebf = NULL;
        xri_GIPA(xri_instance, "xrEnumerateEnvironmentBlendModes", &ebf);
        if (ebf) {
            XrEnvironmentBlendMode bm[8]; uint32_t nb = 0;
            if (((PFN_xrEnumerateEnvironmentBlendModes)ebf)(xri_instance, xri_system, *stereo, 8, &nb, bm) == XR_SUCCESS) {
                printf("xr: blend modes:");
                for (uint32_t k = 0; k < nb; k++) {
                    printf(" %s", bm[k] == XR_ENVIRONMENT_BLEND_MODE_OPAQUE ? "opaque" :
                                  bm[k] == XR_ENVIRONMENT_BLEND_MODE_ADDITIVE ? "additive" :
                                  bm[k] == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND ? "alpha_blend" : "?");
                    if (bm[k] == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND) xri_has_alpha_blend = 1;
                }
                printf("\n");
            }
        }
    }

    /* View configuration properties */
    XrViewConfigurationProperties vcp = {0};
    vcp.type = XR_TYPE_VIEW_CONFIGURATION_PROPERTIES;
    vr = xri_GetVCTProps(xri_instance, xri_system, *stereo, &vcp);
    if (vr != XR_SUCCESS) { xr_ready = -1; return -1; }

    /* Enumerate view configuration views */
    uint32_t nViews = 0;
    vr = xri_EnumVCViews(xri_instance, xri_system, *stereo, 0, &nViews, NULL);
    if (vr != XR_SUCCESS && vr != XR_ERROR_SIZE_INSUFFICIENT) { xr_ready = -1; return -1; }

    uint32_t cap = nViews > XRI_MAX_VIEWS ? XRI_MAX_VIEWS : nViews;
    if (cap == 0) { xr_ready = -1; return -1; }

    XrViewConfigurationView xrv[XRI_MAX_VIEWS];
    for (int i = 0; i < (int)cap; i++) xrv[i].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
    vr = xri_EnumVCViews(xri_instance, xri_system, *stereo, cap, &cap, xrv);
    if (vr != XR_SUCCESS) { xr_ready = -1; return -1; }

    /* Create the session */
#if defined(__ANDROID__)
    /* EGL context of sdl_android.c (current on this thread) */
    {
        PFN_xrVoidFunction grf = NULL;
        if (!xri_GIPA(xri_instance, "xrGetOpenGLESGraphicsRequirementsKHR", &grf) && grf) {
            XrGraphicsRequirementsOpenGLESKHR glreq = { XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR };
            ((PFN_xrGetOpenGLESGraphicsRequirementsKHR)grf)(xri_instance, xri_system, &glreq);
        }
    }
    (void)window, (void)gl_context;
    XrGraphicsBindingOpenGLESAndroidKHR gl_bind = { XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR };
    gl_bind.display = eglGetCurrentDisplay();
    gl_bind.context = eglGetCurrentContext();
    {
        EGLint cid = 0, n = 0;
        eglQueryContext(gl_bind.display, gl_bind.context, EGL_CONFIG_ID, &cid);
        const EGLint ca[] = { EGL_CONFIG_ID, cid, EGL_NONE };
        eglChooseConfig(gl_bind.display, ca, &gl_bind.config, 1, &n);
    }
    printf("xr: EGL binding (display %p, context %p, config %p)\n", (void *)gl_bind.display, (void *)gl_bind.context, (void *)gl_bind.config);
    XrSessionCreateInfo sc = {0};
    sc.type = XR_TYPE_SESSION_CREATE_INFO;
    sc.next = &gl_bind;
    sc.systemId = xri_system;
#elif defined(_WIN32)
    XrGraphicsBindingOpenGLWin32KHR gl_bind = {0};
    gl_bind.type = XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR;
    gl_bind.hDC   = (HDC)0;        /* SDL window's DC -- could use wglGetCurrentDC() */
    gl_bind.hGLRC = (HGLRC)gl_context;  /* SDL_GLContext cast to HGLRC */

    XrSessionCreateInfo sc = {0};
    sc.type = XR_TYPE_SESSION_CREATE_INFO;
    sc.next = &gl_bind;
    sc.systemId = xri_system;
#else
    /* X11/GLX binding for Monado/SteamVR/WiVRn on Linux: the live display and drawable come from
       GLX, the context from SDL. (glxFBConfig/visualid stay 0 -- Monado's verify only needs the
       Xlib handles; SDL picked its own FBConfig when creating the context.) */
    /* Binding choice: this desktop session is Wayland (SDL subsystem 6), and the
       runtimes here (system Monado, WiVRn) accept XrGraphicsBindingOpenGLWaylandKHR
       (type 1000023003: wl_display + wl_surface). Xlib/GLX stays as the fallback for
       X11 windows. `bind` wins over &gl_bind at xrCreateSession below. */
    void *bind = 0;
#if defined(__linux__) && !defined(__ANDROID__)
    {
        void *wd = 0, *ws = 0;
        if (xri_sdl_wayland_info(window, &wd, &ws) == 0 && wd && ws) {
            static struct { XrStructureType type; const void *next; void *display; void *surface; } wl_bind;
            wl_bind.type = (XrStructureType)1000023003;
            wl_bind.next = 0;
            wl_bind.display = wd;
            wl_bind.surface = ws;
            bind = &wl_bind;
            printf("xr: Wayland GL binding ready\n");
        }
    }
#endif
    XrGraphicsBindingOpenGLXlibKHR gl_bind = {0};
    gl_bind.type = XR_TYPE_GRAPHICS_BINDING_OPENGL_XLIB_KHR;
#if defined(__linux__) && !defined(__ANDROID__)
    const int gxfr = bind ? 0 : xri_glx_fill(&gl_bind, window);
    gl_bind.glxContext = (GLXContext)gl_context;
    printf("xr: Xlib binding %s (display %p, drawable %lu)\n", gxfr ? "fill FAILED" : "filled",
           gl_bind.xDisplay, gl_bind.glxDrawable);
#endif

    /* WiVRn/Monado reject xrCreateSession with XR_ERROR_GRAPHICS_REQUIREMENTS_CALL_MISSING unless
       the app first asks for OpenGL graphics requirements -- query them (values ignored; we only
       need the runtime to register the call). */
    {
        PFN_xrVoidFunction grf = NULL;
        if (!xri_GIPA(xri_instance, "xrGetOpenGLGraphicsRequirementsKHR", &grf) && grf) {
            XrGraphicsRequirementsOpenGLKHR glreq = {0};
            glreq.type = XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR;
            ((PFN_xrGetOpenGLGraphicsRequirementsKHR)grf)(xri_instance, xri_system, &glreq);
        }
    }

    XrSessionCreateInfo sc = {0};
    sc.type = XR_TYPE_SESSION_CREATE_INFO;
    sc.next = bind ? bind : (void *)&gl_bind;
    sc.systemId = xri_system;
#endif

    res = xri_CreateSession(xri_instance, &sc, &xri_session);
    if (res != XR_SUCCESS) {
        printf("xr: CreateSession failed (%d)\n", res);
        xr_ready = -1; return -1;
    }

#if defined(__ANDROID__)
    /* the Meta runtime begins a session only once it is READY (the headset worn and awake) */
    {
        PFN_xrPollEvent pe = NULL;
        xri_GIPA(xri_instance, "xrPollEvent", (PFN_xrVoidFunction *)&pe);
        int ready = 0, waited = 0;
        printf("xr: waiting for the session to become ready (put the headset on)\n");
        while (pe && !ready) {
            XrEventDataBuffer ev = { XR_TYPE_EVENT_DATA_BUFFER };
            if (pe(xri_instance, &ev) == XR_SUCCESS) {
                if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                    const XrSessionState st = ((const XrEventDataSessionStateChanged *)&ev)->state;
                    printf("xr: session state %d\n", (int)st);
                    ready = st == XR_SESSION_STATE_READY;
                }
                continue;
            }
            usleep(10000);
            if (++waited % 1000 == 0) printf("xr: still waiting for READY (%d s)\n", waited / 100);
        }
    }
#endif
    /* Transition session IDLE -> READY so Monado composites frames */
    XrSessionBeginInfo bi = {0};
    bi.type = XR_TYPE_SESSION_BEGIN_INFO;
    bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    res = xri_BeginSession(xri_session, &bi);
    if (res != XR_SUCCESS) {
        printf("xr: BeginSession failed (%d)\n", res);
        xr_ready = -1; return -1;
    }

    /* Create local reference space */
    XrReferenceSpaceCreateInfo rsc = {0};
    rsc.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
    rsc.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    /* Identity quaternion: w=1. Monado rejects an all-zero quat as POSE_INVALID
       (WiVRn/WayVR, 2026-12-13 -- found via XR_RUNTIME_JSON launch of the port). */
    rsc.poseInReferenceSpace.orientation = (XrQuaternionf){ .x = 0, .y = 0, .z = 0, .w = 1 };
    rsc.poseInReferenceSpace.position = (XrVector3f){0};
    res = xri_CreateRefSpace(xri_session, &rsc, &xri_refSpace);
    if (res != XR_SUCCESS) { xr_ready = -1; return -1; }
    /* the STAGE space too: its origin lies on the real floor (the Quest's boundary), so VR ROOM
       can stand the fighters on it */
    /* better: LOCAL_FLOOR (XR_EXT_local_floor), the runtime's own floor under the head, also without
       a boundary */
    xri_stageSpace = XR_NULL_HANDLE;
    if (xri_want_floor) {
        rsc.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR;
        if (xri_CreateRefSpace(xri_session, &rsc, &xri_stageSpace) == XR_SUCCESS) printf("xr: floor from LOCAL_FLOOR\n");
        else xri_stageSpace = XR_NULL_HANDLE;
    }
    if (!xri_stageSpace) {
        rsc.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
        if (xri_CreateRefSpace(xri_session, &rsc, &xri_stageSpace) != XR_SUCCESS)
            xri_stageSpace = XR_NULL_HANDLE, printf("xr: no STAGE space (VR ROOM: floor 1.6 m below the head)\n");
        else printf("xr: floor from STAGE\n");
    }

    /* Resolve xrCreateSwapchain via session GI */
    PFN_xrVoidFunction csf = NULL;
    xri_GIPA(xri_instance, "xrCreateSwapchain", &csf);
    PFN_xrCreateSwapchain xr_CreateSwapchain_inst = (PFN_xrCreateSwapchain)csf;

    /* Enumerate the instance's swapchain formats once. This header declares it as a
       session-level function; call it with the session, fall back to the instance on
       failure (spec says instance-level in openxr.h upstream). */
    int64_t sc_formats[256];	/* the Quest offers more than 64 */
    uint32_t nfmt = 0;
    {
        PFN_xrVoidFunction fnsf = NULL;
        xri_GIPA(xri_instance, "xrEnumerateSwapchainFormats", &fnsf);
        PFN_xrEnumerateSwapchainFormats e = (PFN_xrEnumerateSwapchainFormats)fnsf;
        uint32_t cnt = 0;
        XrResult fr = -9; /* never-success sentinel */
        if (e) {
            fr = e(xri_session, 0, &cnt, NULL);          /* capacity query */
            if ((fr == XR_SUCCESS || fr == XR_ERROR_SIZE_INSUFFICIENT) && cnt > 256)
                cnt = 256;
            if (cnt == 0) {
                /* some runtimes want the instance handle (upstream spec signature) */
                cnt = 0; fr = e(xri_instance, 0, &cnt, NULL);
                if ((fr == XR_SUCCESS || fr == XR_ERROR_SIZE_INSUFFICIENT) && cnt > 256)
                    cnt = 256;
            }
        }
        if (e && cnt > 0) {
            const uint32_t capf = cnt;
            if (e(xri_session, capf, &cnt, sc_formats) != XR_SUCCESS)	/* more than fit: keep what came */
                cnt = 0;
            nfmt = cnt > capf ? capf : cnt;
        }
        /* the game's colours are sRGB values and are written as they are (no GL_FRAMEBUFFER_SRGB):
           an sRGB swapchain (GL_SRGB8_ALPHA8 0x8C43) shows them right; a linear one (GL_RGBA8)
           would look washed out. Try it first. M1_XR_LINEAR=1: keep the runtime's order */
        printf("xr: swapchain formats offered:");
        for (uint32_t k = 0; k < nfmt; k++) printf(" 0x%llx", (unsigned long long)sc_formats[k]);
        printf("\n");
        if (!getenv("M1_XR_LINEAR"))
            for (uint32_t k = 1; k < nfmt; k++)
                if (sc_formats[k] == 0x8C43) {
                    const int64_t t = sc_formats[0];
                    sc_formats[0] = sc_formats[k], sc_formats[k] = t;
                    break;
                }
    }

    /* Create swapchains and enumerate images */
    for (uint32_t i = 0; i < cap; i++) {
        XrvView *v = &xri_views[i];
        v->w = xrv[i].recommendedImageRectWidth;
        v->h = xrv[i].recommendedImageRectHeight;
        {
            /* eye picture size: M1_XR_EYESCALE (fraction of the runtime's suggestion, default 1) */
            float es = 1.0f;	/* (0.75 on the Quest looked clearly blurry: user 2026-12-17) */
            if (getenv("M1_XR_EYESCALE")) es = (float)atof(getenv("M1_XR_EYESCALE"));
            if (es < 0.3f) es = 0.3f;
            if (es > 2.0f) es = 2.0f;
            v->w = ((int)(v->w * es) + 7) & ~7;
            v->h = ((int)(v->h * es) + 7) & ~7;
            if (v->w > (int)xrv[i].maxImageRectWidth) v->w = xrv[i].maxImageRectWidth;
            if (v->h > (int)xrv[i].maxImageRectHeight) v->h = xrv[i].maxImageRectHeight;
            if (i == 0) printf("xr: eye pictures %dx%d (%.2f of %ux%u)\n", v->w, v->h, es,
                               xrv[i].recommendedImageRectWidth, xrv[i].recommendedImageRectHeight);
        }

        XrSwapchainCreateInfo scc = {0};
        scc.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
        scc.sampleCount = 1;
        scc.width = v->w;
        scc.height = v->h;
        scc.faceCount = 1;
        scc.arraySize = 1;
        scc.mipCount = 1;
        scc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT   /* 0x01: we write into it */
                       | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;           /* 0x20: runtime reads it back for compositing */

        /* WiVRn rejects format 0 with SWAPCHAIN_FORMAT_UNSUPPORTED: enumerate
           the instance's supported swapchain formats (int64_t VkFormat codes) and
           create with each until one is accepted. WayVR/Monado accept B8G8R8A8_SRGB */
        vr = -10001; /* XR_ERROR_HANDLE_SPACE: always-unless sentinel */
        for (uint32_t fi = 0; fi < nfmt && vr != XR_SUCCESS; fi++) {
            scc.format = sc_formats[fi];
            vr = xr_CreateSwapchain_inst(xri_session, &scc, &v->handle);
        }
        if (vr == XR_SUCCESS && i == 0) printf("xr: swapchain format 0x%llx\n", (unsigned long long)scc.format);
        if (vr == XR_SUCCESS) xri_sc_format = (int)scc.format;
        if (vr != XR_SUCCESS) {
            printf("xr: CreateSwapchain failed for all %u formats (%d)\n", nfmt, vr);
            xr_ready = -1; return -1;
        }

        /* Enumerate swapchain images -- first pass to get count */
        uint32_t imgCount = 0;
        vr = xri_EnumSCImages(v->handle, 0, &imgCount, NULL);
        if (vr != XR_SUCCESS && vr != XR_ERROR_SIZE_INSUFFICIENT) { xr_ready = -1; return -1; }

        /* Enumerate with array */
        if (imgCount > 8) imgCount = 8;
#if defined(__ANDROID__)
        XrSwapchainImageOpenGLESKHR imgs[8];
        for (uint32_t j = 0; j < imgCount; j++) imgs[j].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
#else
        XrSwapchainImageOpenGLKHR imgs[8];
        for (uint32_t j = 0; j < imgCount; j++) imgs[j].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR;
#endif
        vr = xri_EnumSCImages(v->handle, imgCount, &imgCount, (XrSwapchainImageBaseHeader*)imgs);
        if (vr != XR_SUCCESS) { xr_ready = -1; return -1; }

        printf("xr[%u]: %d swapchain images\n", i, imgCount);

        /* Store all swapchain image textures */
        v->imgCount = imgCount;
        for (uint32_t j = 0; j < imgCount && j < 8; j++)
            v->imgs[j] = imgs[j].image;
        v->tex = imgs[0].image;

        /* Create per-view FBO with tex as color attachment (for blit from resolve_fbo) */
        glGenFramebuffers(1, &v->fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, v->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, v->tex, 0);
    }
#if defined(__ANDROID__)
    xri_mv_create(xr_CreateSwapchain_inst, cap);
#endif


    /* MR passthrough: create + start the camera feed and its layer, but only
       when the runtime listed XR_FB_passthrough (Meta on Quest; not WiVRn). */
    if (xri_want_pt) {
        PFN_xrVoidFunction f1 = NULL, f2 = NULL, f3 = NULL;
        xri_GIPA(xri_instance, "xrCreatePassthroughFB", &f1);
        xri_GIPA(xri_instance, "xrPassthroughStartFB", &f2);
        xri_GIPA(xri_instance, "xrCreatePassthroughLayerFB", &f3);
        if (f1 && f2 && f3) {
            XrPassthroughCreateInfoFB pci = {.type = XR_TYPE_PASSTHROUGH_CREATE_INFO_FB};
            XrResult pr = ((PFN_xrCreatePassthroughFB)f1)(xri_session, &pci, &xri_pt);
            if (pr == XR_SUCCESS) {
                /* not started here: the camera feed costs the headset time, so it runs only
                   while MR / ROOM is on (xri_pt_set) */
                XrPassthroughLayerCreateInfoFB lci = {0};
                lci.type = XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB;
                lci.passthrough = xri_pt;
                lci.purpose = XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB;	/* the whole room (PROJECTED shows it only on app-given meshes: nothing) */
                pr = ((PFN_xrCreatePassthroughLayerFB)f3)(xri_session, &lci, &xri_ptlayer);
                if (pr == XR_SUCCESS) { xri_pt_ok = 1; printf("xr: MR passthrough ON\n"); }
                else printf("xr: passthrough layer failed (%d)\n", (int)pr);
            } else printf("xr: passthrough create failed (%d)\n", (int)pr);
        }
    }

#if defined(__ANDROID__)
    /* Quest: ask for the high sustained CPU / GPU clock levels (apps get low ones otherwise) and
       name this thread (game + drawing) the render thread, so it gets a big core and priority.
       M1_XR_PERF=0: leave the levels to the runtime. */
    if (xri_want_perf && !(getenv("M1_XR_PERF") && !atoi(getenv("M1_XR_PERF")))) {
        PFN_xrPerfSettingsSetPerformanceLevelEXT ps = NULL;
        xri_GIPA(xri_instance, "xrPerfSettingsSetPerformanceLevelEXT", (PFN_xrVoidFunction *)&ps);
        if (ps) {
            const XrResult a = ps(xri_session, XR_PERF_SETTINGS_DOMAIN_CPU_EXT, XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT);
            const XrResult b = ps(xri_session, XR_PERF_SETTINGS_DOMAIN_GPU_EXT, XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT);
            printf("xr: CPU / GPU levels sustained high (%d %d)\n", (int)a, (int)b);
        }
    }
    /* display rate: 120 Hz by default, so the game's 60 frames fall on every second refresh and a
       slow frame costs 8 ms, not a whole 72 Hz period (M1_XR_HZ=72/80/90/120) */
    if (xri_want_hz) {
        PFN_xrEnumerateDisplayRefreshRatesFB en = NULL;
        PFN_xrRequestDisplayRefreshRateFB rq = NULL;
        xri_GIPA(xri_instance, "xrEnumerateDisplayRefreshRatesFB", (PFN_xrVoidFunction *)&en);
        xri_GIPA(xri_instance, "xrRequestDisplayRefreshRateFB", (PFN_xrVoidFunction *)&rq);
        float rates[16]; uint32_t nr = 0;
        const float want = getenv("M1_XR_HZ") ? (float)atof(getenv("M1_XR_HZ")) : 120.0f;
        if (en && rq && en(xri_session, 16, &nr, rates) == XR_SUCCESS) {
            float pick = 0;
            printf("xr: display rates");
            for (uint32_t k = 0; k < nr; k++) {
                printf(" %.0f", rates[k]);
                if (fabsf(rates[k] - want) < 0.5f) pick = rates[k];
            }
            printf("\n");
            if (pick > 0) printf("xr: display rate %.0f Hz requested (%d)\n", pick, (int)rq(xri_session, pick));
        }
    }
    if (xri_want_thread) {
        PFN_xrSetAndroidApplicationThreadKHR th = NULL;
        xri_GIPA(xri_instance, "xrSetAndroidApplicationThreadKHR", (PFN_xrVoidFunction *)&th);
        if (th) printf("xr: render thread hint %d\n", (int)th(xri_session, XR_ANDROID_THREAD_TYPE_RENDERER_MAIN_KHR, gettid()));
    }
#endif

    /* cinema-screen renderer (the GL context is current here) */
    xri_screen_ok = xr_screen_init();

    xri_frame_inc = 16670000;   /* ~60 fps display time increment */
    xri_swapReady = 1;
    xri_viewCount = cap;
    return (int)cap;
}

/* ---- XR input: OpenXR actions -> /dev/shm/vold-pad ----------------------
   maple.c merges this feed page into every controller response: btn bits are OR'd
   in, the stick bytes replace the 0x80-centred analogue values. Layout follows the
   game's own gamepad mapping (render.c pad_bits):
     (user's layout, 2026-12-16: the four attack buttons on the right hand)
     right A -> A (0x4)    right B -> B (0x2)    right trigger -> X (0x400)   right grip -> Y (0x200)
     left trigger -> R (0x2000)   left grip -> L (0x1000)   left X / Y buttons -> X / Y as well
     left menu or either thumbstick click -> Start (0x8)  (WiVRn may keep the menu button)
     left stick -> D-pad bits and the analogue stick
   Right stick is not sent to the game: it is kept for VR controls (xr_in_rstick).
   Spec order: create set + actions, suggest bindings for a named interaction
   profile, THEN attach the set to the session. */

#include <sys/mman.h>
#include <unistd.h>
#include <fcntl.h>

struct xrv_feed { uint32_t magic; uint16_t btn[2]; int8_t ax[2], ay[2]; uint32_t seq; };
#define XRIN_FEED (getenv("M1_PAD_FEED") ? getenv("M1_PAD_FEED") : "/dev/shm/vold-pad")	/* Quest: the app folder */
#define XRIN_MAGIC 0x564f5044u /* same as maple.c's PAD_FEED_MAGIC */

enum { XA_A, XA_B, XA_X, XA_Y, XA_MENU, XA_LCLICK, XA_RCLICK,	/* boolean */
       XA_TRIG_L, XA_TRIG_R, XA_GRIP_L, XA_GRIP_R,	/* float */
       XA_STICK_L, XA_STICK_R,			/* vector2 */
       XA_N };

static const struct { const char *name; XrActionType type; const char *path; } xrin_def[XA_N] = {
    [XA_A]       = { "btn_a",   XR_ACTION_TYPE_BOOLEAN_INPUT,  "/user/hand/right/input/a/click" },
    [XA_B]       = { "btn_b",   XR_ACTION_TYPE_BOOLEAN_INPUT,  "/user/hand/right/input/b/click" },
    [XA_X]       = { "btn_x",   XR_ACTION_TYPE_BOOLEAN_INPUT,  "/user/hand/left/input/x/click" },
    [XA_Y]       = { "btn_y",   XR_ACTION_TYPE_BOOLEAN_INPUT,  "/user/hand/left/input/y/click" },
    [XA_MENU]    = { "btn_menu",XR_ACTION_TYPE_BOOLEAN_INPUT,  "/user/hand/left/input/menu/click" },
    [XA_LCLICK]  = { "lstick_click", XR_ACTION_TYPE_BOOLEAN_INPUT, "/user/hand/left/input/thumbstick/click" },
    [XA_RCLICK]  = { "rstick_click", XR_ACTION_TYPE_BOOLEAN_INPUT, "/user/hand/right/input/thumbstick/click" },
    [XA_TRIG_L]  = { "trig_l",  XR_ACTION_TYPE_FLOAT_INPUT,    "/user/hand/left/input/trigger/value" },
    [XA_TRIG_R]  = { "trig_r",  XR_ACTION_TYPE_FLOAT_INPUT,    "/user/hand/right/input/trigger/value" },
    [XA_GRIP_L]  = { "grip_l",  XR_ACTION_TYPE_FLOAT_INPUT,    "/user/hand/left/input/squeeze/value" },
    [XA_GRIP_R]  = { "grip_r",  XR_ACTION_TYPE_FLOAT_INPUT,    "/user/hand/right/input/squeeze/value" },
    [XA_STICK_L] = { "stick_l", XR_ACTION_TYPE_VECTOR2F_INPUT, "/user/hand/left/input/thumbstick" },
    [XA_STICK_R] = { "stick_r", XR_ACTION_TYPE_VECTOR2F_INPUT, "/user/hand/right/input/thumbstick" },
};

static XrActionSet xri_set;
static XrAction    xri_act[XA_N];
static int         xri_in_state;	/* 0 not tried, 1 ready, -1 failed/disabled */
static struct xrv_feed *xri_feed;
static int         xri_focused = -1;	/* session FOCUSED (input flows only then); -1 no state event seen yet */

static PFN_xrSyncActions             xri_Sync;
static PFN_xrGetActionStateBoolean   xri_GetBool;
static PFN_xrGetActionStateFloat     xri_GetFloat;
static PFN_xrGetActionStateVector2f  xri_GetVec2;

/* right stick and buttons for VR-side controls (world placement etc.) */
float xr_in_rstick[2];
unsigned xr_in_buttons;

static PFN_xrVoidFunction xrin_f(const char *name)
{
    PFN_xrVoidFunction f = NULL;
    xri_GIPA(xri_instance, name, &f);
    return f;
}

static void xr_feed_map(void)
{
    if (xri_feed) return;
    const int fd = open(XRIN_FEED, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) { printf("xr input: cannot open %s\n", XRIN_FEED); return; }
    if (ftruncate(fd, sizeof(struct xrv_feed)) != 0) {}
    void *m = mmap(NULL, sizeof(struct xrv_feed), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return;
    xri_feed = (struct xrv_feed *)m;
    memset(xri_feed, 0, sizeof *xri_feed);	/* no stale buttons from an earlier run */
    xri_feed->magic = XRIN_MAGIC;
}

static void xr_input_setup(void)
{
    if (xri_in_state) return;
    xri_in_state = -1;
    if (getenv("M1_NO_XRIN")) { printf("xr input: disabled (M1_NO_XRIN)\n"); return; }

    PFN_xrStringToPath str2p = (PFN_xrStringToPath)xrin_f("xrStringToPath");
    PFN_xrCreateActionSet cas = (PFN_xrCreateActionSet)xrin_f("xrCreateActionSet");
    PFN_xrCreateAction ca = (PFN_xrCreateAction)xrin_f("xrCreateAction");
    PFN_xrSuggestInteractionProfileBindings sug =
        (PFN_xrSuggestInteractionProfileBindings)xrin_f("xrSuggestInteractionProfileBindings");
    PFN_xrAttachSessionActionSets att = (PFN_xrAttachSessionActionSets)xrin_f("xrAttachSessionActionSets");
    xri_Sync     = (PFN_xrSyncActions)xrin_f("xrSyncActions");
    xri_GetBool  = (PFN_xrGetActionStateBoolean)xrin_f("xrGetActionStateBoolean");
    xri_GetFloat = (PFN_xrGetActionStateFloat)xrin_f("xrGetActionStateFloat");
    xri_GetVec2  = (PFN_xrGetActionStateVector2f)xrin_f("xrGetActionStateVector2f");
    if (!str2p || !cas || !ca || !sug || !att || !xri_Sync || !xri_GetBool || !xri_GetFloat || !xri_GetVec2) {
        printf("xr input: action API missing\n");
        return;
    }

    XrActionSetCreateInfo sc = { XR_TYPE_ACTION_SET_CREATE_INFO };
    strcpy(sc.actionSetName, "gameplay");
    strcpy(sc.localizedActionSetName, "Gameplay");
    XrResult r = cas(xri_instance, &sc, &xri_set);
    if (r != XR_SUCCESS) { printf("xr input: CreateActionSet %d\n", (int)r); return; }

    XrActionSuggestedBinding sb[XA_N];
    uint32_t nsb = 0;
    for (int i = 0; i < XA_N; i++) {
        XrActionCreateInfo ac = { XR_TYPE_ACTION_CREATE_INFO };
        ac.actionType = xrin_def[i].type;
        strcpy(ac.actionName, xrin_def[i].name);
        strcpy(ac.localizedActionName, xrin_def[i].name);
        r = ca(xri_set, &ac, &xri_act[i]);
        if (r != XR_SUCCESS) { printf("xr input: CreateAction %s %d\n", xrin_def[i].name, (int)r); return; }
        XrPath p;
        if (str2p(xri_instance, xrin_def[i].path, &p) != XR_SUCCESS) continue;
        sb[nsb].action = xri_act[i];
        sb[nsb].binding = p;
        nsb++;
    }

    /* Touch controllers. The core oculus profile is accepted by every runtime
       (WiVRn, Monado, SteamVR, Meta) and maps Quest 3 controllers onto it. */
    XrInteractionProfileSuggestedBinding is = { XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
    str2p(xri_instance, "/interaction_profiles/oculus/touch_controller", &is.interactionProfile);
    is.countSuggestedBindings = nsb;
    is.suggestedBindings = sb;
    r = sug(xri_instance, &is);
    printf("xr input: suggest %u bindings (oculus/touch_controller) -> %d\n", nsb, (int)r);

    XrSessionActionSetsAttachInfo ai = { XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
    ai.countActionSets = 1;
    ai.actionSets = &xri_set;
    r = att(xri_session, &ai);
    printf("xr input: attach -> %d\n", (int)r);
    if (r != XR_SUCCESS) return;

    xr_feed_map();
    xri_in_state = xri_feed ? 1 : -1;
    printf("xr input: %s\n", xri_in_state > 0 ? "ready" : "no pad feed");
}

static int xrin_bool(int a)
{
    XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO };
    gi.action = xri_act[a];
    XrActionStateBoolean st = { XR_TYPE_ACTION_STATE_BOOLEAN };
    return xri_GetBool(xri_session, &gi, &st) == XR_SUCCESS && st.isActive && st.currentState;
}

static float xrin_float(int a)
{
    XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO };
    gi.action = xri_act[a];
    XrActionStateFloat st = { XR_TYPE_ACTION_STATE_FLOAT };
    return xri_GetFloat(xri_session, &gi, &st) == XR_SUCCESS && st.isActive ? st.currentState : 0.0f;
}

static XrVector2f xrin_vec2(int a)
{
    XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO };
    gi.action = xri_act[a];
    XrActionStateVector2f st = { XR_TYPE_ACTION_STATE_VECTOR2F };
    XrVector2f z = { 0, 0 };
    return xri_GetVec2(xri_session, &gi, &st) == XR_SUCCESS && st.isActive ? st.currentState : z;
}

static void xr_input_release(void)	/* every button up, the sticks centred */
{
    struct xrv_feed *f = xri_feed;
    if (f && (f->btn[0] || f->ax[0] || f->ay[0])) { f->btn[0] = 0; f->ax[0] = f->ay[0] = 0; f->seq++; }
    xr_in_buttons = 0; xr_in_rstick[0] = xr_in_rstick[1] = 0;
}
static void xr_input_poll(void)
{
    xr_input_setup();
    if (xri_in_state <= 0) return;

    struct xrv_feed *f = xri_feed;
    if (xri_focused == 0) {		/* menu open / headset off */
        xr_input_release();
        return;
    }

    XrActiveActionSet aas = { xri_set, XR_NULL_PATH };
    XrActionsSyncInfo si = { XR_TYPE_ACTIONS_SYNC_INFO };
    si.countActiveActionSets = 1;
    si.activeActionSets = &aas;
    if (xri_Sync(xri_session, &si) != XR_SUCCESS) return;

    unsigned bits = 0;
    if (xrin_bool(XA_A))    bits |= 0x0004;
    if (xrin_bool(XA_B))    bits |= 0x0002;
    if (xrin_bool(XA_X))    bits |= 0x0400;
    if (xrin_bool(XA_Y))    bits |= 0x0200;
    if (xrin_bool(XA_MENU) || xrin_bool(XA_LCLICK) || xrin_bool(XA_RCLICK)) bits |= 0x0008;
    if (xrin_float(XA_TRIG_R) > .3f) bits |= 0x0400;	/* right trigger: X */
    if (xrin_float(XA_GRIP_R) > .5f) bits |= 0x0200;	/* right grip: Y */
    if (xrin_float(XA_GRIP_L) > .5f) bits |= 0x1000;	/* left grip: L */
    if (xrin_float(XA_TRIG_L) > .3f) bits |= 0x2000;	/* left trigger: R */

    const XrVector2f ls = xrin_vec2(XA_STICK_L);	/* +y is up */
    if (ls.x >  .45f) bits |= 0x0080; else if (ls.x < -.45f) bits |= 0x0040;
    if (ls.y >  .45f) bits |= 0x0010; else if (ls.y < -.45f) bits |= 0x0020;

    /* VR ROOM: the game reads directions as its TV camera sees them; when that camera is on the
       other side of the fight, swap them (render.c xr3d_room_flip). A change waits until no
       direction is held (at most half a second), so a held move does not turn round */
    extern int xr3d_room_flip;
    int xr_room_active(void);
    static int flip, flip_wait;
    {
        const int want = xr_room_active() ? xr3d_room_flip : 0;
        if (want != flip && (!(bits & 0xf0) || ++flip_wait > 30))
            flip = want, flip_wait = 0;
        else if (want == flip)
            flip_wait = 0;
    }
    if (flip & 1) bits = (bits & ~0xc0u) | ((bits & 0x40) << 1) | ((bits & 0x80) >> 1);
    if (flip & 2) bits = (bits & ~0x30u) | ((bits & 0x10) << 1) | ((bits & 0x20) >> 1);

    const XrVector2f rs = xrin_vec2(XA_STICK_R);
    {   /* diag: report stick movement now and then (proves the vector2 actions are live) */
        static int nlog; static float plx, ply, prx, pry;
        const float d = fabsf(ls.x - plx) + fabsf(ls.y - ply) + fabsf(rs.x - prx) + fabsf(rs.y - pry);
        if (d > .5f && nlog < 40) {
            nlog++; plx = ls.x; ply = ls.y; prx = rs.x; pry = rs.y;
            printf("xr input: sticks L %+.2f,%+.2f  R %+.2f,%+.2f\n", ls.x, ls.y, rs.x, rs.y);
        }
    }
    xr_in_rstick[0] = rs.x; xr_in_rstick[1] = rs.y;
    xr_in_buttons = bits;

#define XRV_AXIS(v) ((v) >= .12f || (v) <= -.12f ? (int8_t)((v) > 1 ? 127 : (v) < -1 ? -127 : (v) * 127) : 0)
    const int8_t ax = XRV_AXIS(flip & 1 ? -ls.x : ls.x), ay = XRV_AXIS(flip & 2 ? ls.y : -ls.y);	/* Dreamcast analogue Y grows downward */
    if (f->btn[0] != bits || f->ax[0] != ax || f->ay[0] != ay) {
        f->btn[0] = (uint16_t)bits; f->ax[0] = ax; f->ay[0] = ay;
        f->seq++;
    }
}

/* ---- session events --------------------------------------------------------
   Drains the runtime's event queue every frame. The runtime moves the session
   through READY/SYNCHRONIZED/VISIBLE/FOCUSED; controller input is only active
   while FOCUSED. */
static void xr3_recenter(void);
/* The headset goes to sleep or is taken off: the runtime sends STOPPING and waits for xrEndSession;
   only then does it offer the session again (READY) on waking up. Without that answer the game had
   no controls and no picture after a sleep. On the Quest the game stands still in between (sound
   too); on the PC it goes on in its window. */
static int xri_begun = 1;	/* between xrBeginSession and xrEndSession */
static void xr_session_begin_end(int begin)
{
    if (begin == xri_begun) return;
    XrResult r;
    if (begin) {
        XrSessionBeginInfo bi = { XR_TYPE_SESSION_BEGIN_INFO };
        bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        r = xri_BeginSession(xri_session, &bi);
    } else {
        static PFN_xrEndSession es;
        if (!es) es = (PFN_xrEndSession)xrin_f("xrEndSession");
        if (!es) return;
        r = es(xri_session);
    }
    printf("xr: session %s (%d)\n", begin ? "begun again" : "ended", (int)r);
    if (r == XR_SUCCESS) xri_begun = begin;
}
static void xr_drain_events(void);
static void xr_poll_events(void)
{
    xr_drain_events();
#if defined(__ANDROID__)
    extern volatile int m1_android_quit;
    void m1_android_audio(int on);
    if (!xri_begun) {
        xr_input_release();
        m1_android_audio(0);
        printf("xr: paused until the headset is back\n");
        while (!xri_begun && !m1_android_quit) {
            usleep(20000);
            xr_drain_events();
        }
        m1_android_audio(1);
        printf("xr: going on\n");
    }
#endif
}
static void xr_drain_events(void)
{
    static PFN_xrPollEvent pe;
    if (!pe) pe = (PFN_xrPollEvent)xrin_f("xrPollEvent");
    if (!pe) return;
    for (int n = 0; n < 32; n++) {
        XrEventDataBuffer ev = { XR_TYPE_EVENT_DATA_BUFFER };
        if (pe(xri_instance, &ev) != XR_SUCCESS) break;	/* XR_EVENT_UNAVAILABLE: queue empty */
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            const XrEventDataSessionStateChanged *sc = (const XrEventDataSessionStateChanged *)&ev;
            static const char *names[] = { "unknown", "idle", "ready", "synchronized", "visible",
                                           "focused", "stopping", "loss_pending", "exiting" };
            const int s = (int)sc->state;
            printf("xr: session %s\n", s >= 0 && s <= 8 ? names[s] : "?");
            xri_focused = sc->state == XR_SESSION_STATE_FOCUSED;
            if (sc->state == XR_SESSION_STATE_STOPPING) xr_session_begin_end(0);
            else if (sc->state == XR_SESSION_STATE_READY) xr_session_begin_end(1);
        } else if (ev.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
            printf("xr: recentred by the headset\n");
            xr3_recenter();
        } else if (ev.type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED) {
            printf("xr: controllers changed\n");
        } else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
            printf("xr: runtime is going away\n");
        }
    }
}

/* ---- xr_present --------------------------------------------------------- */

#include "xr.h"

static void xr_present_inner(unsigned tex, int rw, int rh);

/* The game's renderer (render.c) binds its shader and vertex array once and expects them to
   stay bound, so every bit of GL state touched here is saved and put back afterwards.
   (Leaving the screen shader bound made the game draw its own frame with the head's MVP:
   a coloured box that followed the head.) */
void xr_present(unsigned tex, int rw, int rh) {
    if (!xri_session || !xri_swapReady) return;
    xri_srgb_raw();
    GLint prog, vao, active, tex0, dfb, rfb, vp[4];
    GLfloat cc[4];
    glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex0);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dfb);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfb);
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
    const GLboolean depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND),
                    stencil = glIsEnabled(GL_STENCIL_TEST), cull = glIsEnabled(GL_CULL_FACE),
                    scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST);

    xr_present_inner(tex, rw, rh);

    if (depth) glEnable(GL_DEPTH_TEST);
    if (blend) glEnable(GL_BLEND);
    if (stencil) glEnable(GL_STENCIL_TEST);
    if (cull) glEnable(GL_CULL_FACE);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    glClearColor(cc[0], cc[1], cc[2], cc[3]);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)dfb);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)rfb);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)tex0);
    glActiveTexture((GLenum)active);
    glBindVertexArray((GLuint)vao);
    glUseProgram((GLuint)prog);
}

static void xr_present_inner(unsigned tex, int rw, int rh) {
    XrResult vr;

    xr_poll_events();
    if (!xri_begun) return;

    /* WaitFrame */
    XrFrameWaitInfo fwi = {.type = XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState fs = {.type = XR_TYPE_FRAME_STATE};
    const double tw = xr_now();
    vr = xri_WaitFrame(xri_session, &fwi, &fs);
    xr_timing(xr_now() - tw, (long long)fs.predictedDisplayPeriod);
    if (vr != XR_SUCCESS) { printf("xr: WaitFrame %d\n", vr); return; }

    /* Begin frame */
    XrFrameBeginInfo bi = {.type = XR_TYPE_FRAME_BEGIN_INFO};
    vr = xri_BeginFrame(xri_session, &bi);
    if (vr != XR_SUCCESS) { printf("xr: BeginFrame %d\n", vr); return; }

    xr_input_poll();

    /* Locate views first -- the screen renderer needs each eye's pose/fov.
       (The loader/runtime validate each view's type field, so the array must
       be initialized, not just sized: 0x37 garbage once caused
       VALIDATION_FAILURE here.) */
    XrView xrv_out[XRI_MAX_VIEWS];
    for (int i = 0; i < XRI_MAX_VIEWS; ++i) {
        xrv_out[i].type = XR_TYPE_VIEW;
        xrv_out[i].next = NULL;
    }
    XrViewLocateInfo vli = {.type = XR_TYPE_VIEW_LOCATE_INFO};
    vli.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    vli.displayTime = fs.predictedDisplayTime;
    vli.space = xri_refSpace;

    XrViewState vs = {.type = XR_TYPE_VIEW_STATE};
    uint32_t nViewsOut = xri_viewCount;
    vr = xri_LocateViews(xri_session, &vli, &vs, nViewsOut, &nViewsOut, xrv_out);
    if (vr != XR_SUCCESS && vr != XR_ERROR_SIZE_INSUFFICIENT) { printf("xr: LocateViews %d\n", vr); return; }

    /* cinema-screen metrics: TV-sized quad 2.4 m ahead, centered slightly
       below eye level (LOCAL space origin sits at the head at session start) */
    float aspect = rh > 0 ? (float)rw / (float)rh : 1.3333f;
    float sw = 2.7f, sh = sw / aspect;
    if (sh > 1.55f) { sh = 1.55f; sw = sh * aspect; }

    /* For each view */
    uint32_t viewIdx[XRI_MAX_VIEWS]; /* which swapchain image holds the frame for each view */
    for (uint32_t i = 0; i < xri_viewCount; i++) {
        XrvView *v = &xri_views[i];

        uint32_t idx = 0;
        XrSwapchainImageAcquireInfo ai = {.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        vr = xri_Acquire(v->handle, &ai, &idx);
        if (vr != XR_SUCCESS) { viewIdx[i] = 0; continue; }
        viewIdx[i] = idx;
        static int dbg_frame = 0;
        if (dbg_frame < 3) { printf("xr_present frame %d: view %u idx %u\n", dbg_frame, i, idx); dbg_frame++; }

        XrSwapchainImageWaitInfo wi = {.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wi.timeout = 1000000000;
        vr = xri_Wait(v->handle, &wi);
        if (vr != XR_SUCCESS) { printf("xr[%u]: Wait %d\n", i, vr); continue; }

        /* Attach the acquired swapchain image to our FBO. */
        if (idx < v->imgCount && idx < 8) {
            glBindFramebuffer(GL_FRAMEBUFFER, v->fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                   GL_TEXTURE_2D, v->imgs[idx], 0);
        }

        if (xri_screen_ok && i < XRI_MAX_VIEWS) {
            /* Draw the game frame onto the world-space screen quad from this
               eye's viewpoint -- real parallax, comfortable size/position. */
            glViewport(0, 0, (GLint)v->w, (GLint)v->h);
            if (xri_pt_ok && xr3d_mr) glClearColor(0.0f, 0.0f, 0.0f, 0.0f);  /* transparent: camera shows through */
            else           glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);

            xrm4 P, V, M, T1, MVP;
            xrm_persp_fov(&P, &xrv_out[i].fov, 0.1f, 100.0f);
            xrm_view_pose(&V, &xrv_out[i].pose);
            xrm_model(&M, 0.0f, -0.15f, -2.4f, sw * 0.5f, sh * 0.5f);
            xrm_mul(&T1, &P, &V);
            xrm_mul(&MVP, &T1, &M);

            glUseProgram(xri_screen_prog);
            glUniform1f(xri_u_solid, 1.0f);
            glUniformMatrix4fv(xri_u_mvp, 1, GL_FALSE, MVP.m);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glUniform1i(xri_u_tex, 0);
            glBindVertexArray(xri_screen_vao);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            glBindVertexArray(0);
        } else {
            /* Fallback (no shader): straight blit of the resolved frame. */
            glBindFramebuffer(GL_READ_FRAMEBUFFER, xri_resolve_fbo);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, v->fbo);
            glViewport(0, 0, (GLint)v->w, (GLint)v->h);
            glBlitFramebuffer(0, 0, rw, rh,
                              0, 0, v->w, v->h,
                              GL_COLOR_BUFFER_BIT, GL_NEAREST);
        }

        /* Release */
        XrSwapchainImageReleaseInfo ri = {.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xri_Release(v->handle, &ri);
    }

    /* Build composition layer (views already located above) */
    XrCompositionLayerProjectionView clpv[XRI_MAX_VIEWS];
    for (int i = 0; i < (int)nViewsOut; i++) {
        clpv[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        clpv[i].pose = xrv_out[i].pose;
        clpv[i].fov = xrv_out[i].fov;

        XrSwapchainSubImage si = {.swapchain = xri_views[i].handle};
        si.imageArrayIndex = 0;            /* array layer index — stays 0 (monado rejected idx 1) */
        si.imageRect.offset.x = 0;
        si.imageRect.offset.y = 0;
        si.imageRect.extent.width = xri_views[i].w;
        si.imageRect.extent.height = xri_views[i].h;
        clpv[i].subImage = si;
    }

    XrCompositionLayerProjection proj = {.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    proj.space = xri_refSpace;
    proj.viewCount = nViewsOut;
    proj.views = clpv;

    /* Projection layer, plus the passthrough layer last when MR is on (Meta
       composites it over the projection; WiVRn/Monado never reach here). */
    /* Meta (XR_FB_passthrough): the camera layer goes UNDER the projection, which blends by its
       alpha; the blend mode stays OPAQUE. Runtimes with ALPHA_BLEND (WiVRn) use that instead. */
    XrCompositionLayerPassthroughFB ptly = {0};
    const XrCompositionLayerBaseHeader *layers[2];
    int nl = 0;
    xri_pt_set(xri_pt_ok && xr3d_mr);
    const int pt_on = xri_pt_ok && xr3d_mr;
    if (pt_on) {
        ptly.type = XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB;
        ptly.next = NULL;
        ptly.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        ptly.space = XR_NULL_HANDLE;
        ptly.layerHandle = xri_ptlayer;
        layers[nl++] = (XrCompositionLayerBaseHeader*)&ptly;
        proj.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    }
    layers[nl++] = (XrCompositionLayerBaseHeader*)&proj;

    /* End frame */
    XrFrameEndInfo ei = {.type = XR_TYPE_FRAME_END_INFO};
    ei.displayTime = fs.predictedDisplayTime;
    ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = nl;
    ei.layers = layers;

    vr = xri_EndFrame(xri_session, &ei);
    if (vr != XR_SUCCESS) { printf("xr: EndFrame %d\n", vr); return; }
    static int ef_dbg = 0;
    if (ef_dbg < 3) { printf("xr: EndFrame ok #%d\n", ef_dbg++); }
}



/* ---- 3D eye pass (M1_XR3D=1) -------------------------------------------------
   render.c draws the game's own polygons once per eye, rebuilt in 3D from their
   screen position and 1/w. Per game frame:
       if (xr_frame_begin()) {
           for each eye i: if (xr_eye_begin(i, mvp, &w, &h)) { draw; xr_eye_panel(i, tex, rw, rh); xr_eye_end(i); }
           xr_frame_end();
       }
   mvp maps the game's camera space (GL handed, game units) to the eye's clip space:
   P_eye * V_eye * place, place = the game camera at the head's start position, scaled by
   xr3d_scale metres per game unit (right stick up/down changes it). */

static struct {
    int active;                       /* between xr_frame_begin and xr_frame_end */
    int render;                       /* the runtime wants pixels this frame */
    XrFrameState fs;
    XrView views[XRI_MAX_VIEWS];
    uint32_t nviews;
} xr3;

float xr3d_scale = 1.0f;              /* metres per game unit: the game works in metres (M1_XR_SCALE overrides) */
static float xr3_room_lift;	/* VR ROOM: fighters raised by the player (m, right stick) */
static float xr3_yaw, xr3_pos[3];     /* where the game camera sits in the room: head position and facing */
static int   xr3_centered, xr3_wait;  /* 0: take them from the head after 45 focused frames */

static void xr3_recenter(void) { xr3_centered = 0; }

/* place = T(head position) * Ry(yaw) * (local), column-major */
static void xr3_place(xrm4 *o, float scale)
{
    const float c = cosf(xr3_yaw), s = sinf(xr3_yaw);
    memset(o, 0, sizeof(*o));
    o->m[0] = c * scale;  o->m[2] = -s * scale;
    o->m[5] = scale;
    o->m[8] = s * scale;  o->m[10] = c * scale;
    o->m[12] = xr3_pos[0]; o->m[13] = xr3_pos[1]; o->m[14] = xr3_pos[2];
    o->m[15] = 1;
}
int   xr3d_mr;                        /* MR: transparent background over the real room */

int xr_mr_active(void) { return xr3d_mr; }

/* the view mode, switchable in the GRAPHICS menu: 0 flat screen, 1 3D, 2 MR (3D over the room),
   3 ROOM (only the fighters and weapons, life size, standing on the real floor).
   Starts from M1_XR3D / M1_XR_MR / M1_XR_ROOM (launch_vr.sh). MR and ROOM are skipped without
   an alpha blend mode. */
static int xr_view = -1;
const char *config_get(const char *section, const char *key);
void config_set(const char *section, const char *key, const char *value);
void config_save(void);
static const char *const xr_view_names[4] = { "flat", "3d", "mr", "room" };
/* timing (sound choppiness): every ~10 s, the headset's frame period, the game's frames per
   second, the time spent blocked in xrWaitFrame and the sound queue's underruns / dropped samples */
#include <time.h>
unsigned long long aica_underruns(void), aica_dropped(void);
double xr_t_eyes;	/* render.c: time spent in the eye pass */
double xr_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static void xr_timing(double waited, long long period_ns)
{
    static double t0, wsum, wmax, e0;
    static int n;
    static unsigned long long u0, d0;
    const double now = xr_now();
    if (!t0) { t0 = now; u0 = aica_underruns(); d0 = aica_dropped(); }
    n++, wsum += waited;
    if (waited > wmax) wmax = waited;
    if (now - t0 >= 10) {
        const double busy = (now - t0 - wsum) / n * 1e3, eyes = xr_t_eyes - e0 > 0 ? (xr_t_eyes - e0 - wsum) / n * 1e3 : 0;	/* the eye pass holds the wait */
        printf("xr: timing headset %.1f Hz, game %.1f frames/s, WaitFrame mean %.1f max %.1f ms, sound underruns %llu dropped %llu; "
               "per frame: eyes %.1f ms, game + rest %.1f ms\n",
               period_ns > 0 ? 1e9 / period_ns : 0, n / (now - t0), wsum / n * 1e3, wmax * 1e3,
               aica_underruns() - u0, aica_dropped() - d0, eyes, busy - eyes);
        t0 = now, n = 0, wsum = wmax = 0, u0 = aica_underruns(), d0 = aica_dropped(), e0 = xr_t_eyes;
    }
}

int xr_view_mode(void)
{
    if (xr_view < 0) {
        xr_view = !(getenv("M1_XR3D") && atoi(getenv("M1_XR3D"))) ? 0
                : getenv("M1_XR_ROOM") && atoi(getenv("M1_XR_ROOM")) ? 3
                : getenv("M1_XR_MR") && atoi(getenv("M1_XR_MR")) ? 2 : 1;
        /* launch_vr.sh without a mode word: the mode last chosen ([vr] view in voldorium.ini) */
        const char *v = getenv("M1_XR_VIEW_SAVED") ? config_get("vr", "view") : 0;
        for (int k = 0; v && k < 4; k++)
            if (!strcmp(v, xr_view_names[k])) {
                xr_view = k;
                xr3d_mr = k >= 2;	/* MR / ROOM need alpha blend: checked at the first frame */
                printf("xr: view mode %s (saved)\n", v);
            }
    }
    return xr_view;
}
int xr_room_active(void) { return xr3d_mr && xr_view_mode() == 3; }
void xr_view_next(void)
{
    int m = (xr_view_mode() + 1) % 4;
    if (m >= 2 && !(xri_has_alpha_blend || xri_pt_ok))
        m = 0;
    xr_view = m;
    xr3d_mr = m >= 2;
    printf("xr: view mode %s\n", m == 0 ? "flat" : m == 1 ? "3D" : m == 2 ? "MR" : "ROOM");
    config_set("vr", "view", xr_view_names[m]);
    config_save();
}

int xr_frame_begin(void)
{
    if (!xri_session || !xri_swapReady) return 0;
    static int once;
    if (!once) {
        once = 1;
        if (getenv("M1_XR_SCALE")) xr3d_scale = (float)atof(getenv("M1_XR_SCALE"));
        if (xr_view_mode() >= 2) {
            if (xri_has_alpha_blend || xri_pt_ok) xr3d_mr = 1;
            else printf("xr3d: MR asked for, but the runtime has no alpha blend mode\n");
        }
        printf("xr3d: 3D eye pass on, scale %.4f m per game unit, MR %s\n", xr3d_scale, xr3d_mr ? "on" : "off");
    }
    xr_poll_events();
    if (!xri_begun) return 0;
    XrFrameWaitInfo fwi = {.type = XR_TYPE_FRAME_WAIT_INFO};
    xr3.fs = (XrFrameState){.type = XR_TYPE_FRAME_STATE};
    const double tw = xr_now();
    XrResult vr = xri_WaitFrame(xri_session, &fwi, &xr3.fs);
    xr_timing(xr_now() - tw, (long long)xr3.fs.predictedDisplayPeriod);
    if (vr != XR_SUCCESS) { printf("xr: WaitFrame %d\n", vr); return 0; }
    XrFrameBeginInfo bi = {.type = XR_TYPE_FRAME_BEGIN_INFO};
    vr = xri_BeginFrame(xri_session, &bi);
    if (vr != XR_SUCCESS) { printf("xr: BeginFrame %d\n", vr); return 0; }
    xr3.active = 1;
    xr_input_poll();
    {
        /* speed test (M1_XR_BENCH=1): every 8 s one setting changes, logged with the time, so the
           runtime's GPU time per frame (logcat VrApi "App=") shows what each one costs */
        static int bench = -1, cur = -1;
        static double t0;
        extern int xr3d_shadows, xr3d_aniso;
        if (bench < 0) bench = getenv("M1_XR_BENCH") && atoi(getenv("M1_XR_BENCH"));
        if (bench) {
            static const struct { int msaa, shadows, aniso; const char *name; } cf[] = {
                { 4, 1, 8, "normal (MSAA 4, shadows, aniso 8)" }, { 0, 1, 8, "MSAA off" }, { 2, 1, 8, "MSAA 2" },
                { 4, 0, 8, "shadows off" }, { 4, 1, 1, "aniso off" }, { 0, 0, 1, "all three off" } };
            const double now = xr_now();
            if (!t0) t0 = now;
            const int k = (int)((now - t0) / 8) % 6;
            if (k != cur) {
                cur = k;
                xr_msaa = cf[k].msaa, xr3d_shadows = cf[k].shadows, xr3d_aniso = cf[k].aniso;
                printf("bench: %s\n", cf[k].name);
            }
        }
    }

    /* right stick left/right: turn the world (about 90 degrees a second at full tilt) */
    {
        const float x = xr_in_rstick[0];
        if (fabsf(x) > 0.3f) xr3_yaw += x * 0.026f;	/* stick right: the stage turns right (user asked) */
    }
    /* VR ROOM: right stick up/down raises / lowers the fighters onto the real floor (a fine
       adjustment, about 25 cm a second; saved as [vr] room_lift) */
    if (xr_room_active()) {
        static int loaded, moving;
        if (!loaded) {
            loaded = 1;
            const char *v = getenv("M1_XR_ROOM_LIFT") ? getenv("M1_XR_ROOM_LIFT") : config_get("vr", "room_lift");
            if (v) xr3_room_lift = (float)atof(v);
        }
        const float y = xr_in_rstick[1];
        if (fabsf(y) > 0.3f) {
            xr3_room_lift += y * 0.0042f;
            if (xr3_room_lift > 1.5f) xr3_room_lift = 1.5f;
            if (xr3_room_lift < -1.5f) xr3_room_lift = -1.5f;
            moving = 1;
        } else if (moving) {
            moving = 0;
            char b[16];
            snprintf(b, sizeof(b), "%.3f", xr3_room_lift);
            config_set("vr", "room_lift", b);
            config_save();
            printf("xr3d: fighters raised %.2f m (saved)\n", xr3_room_lift);
        }
    }
    /* right stick up/down: world scale, about 2x per second at full tilt */
    if (!xr_room_active()) {
        const float y = xr_in_rstick[1];
        if (fabsf(y) > 0.3f) {
            xr3d_scale *= expf(y * 0.0115f);
            if (xr3d_scale < 0.01f) xr3d_scale = 0.01f;
            if (xr3d_scale > 5.0f) xr3d_scale = 5.0f;
            static int n;
            if ((n++ % 30) == 0) printf("xr3d: scale %.4f m per game unit\n", xr3d_scale);
        }
    }

    for (int i = 0; i < XRI_MAX_VIEWS; ++i) { xr3.views[i].type = XR_TYPE_VIEW; xr3.views[i].next = NULL; }
    XrViewLocateInfo vli = {.type = XR_TYPE_VIEW_LOCATE_INFO};
    vli.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    vli.displayTime = xr3.fs.predictedDisplayTime;
    vli.space = xri_refSpace;
    XrViewState vs = {.type = XR_TYPE_VIEW_STATE};
    xr3.nviews = xri_viewCount;
    vr = xri_LocateViews(xri_session, &vli, &vs, xr3.nviews, &xr3.nviews, xr3.views);
    xr3.render = xr3.fs.shouldRender && vr == XR_SUCCESS && xr3.nviews > 0;
    if (!xr3.render) { xr_frame_end(); return 0; }
    /* recenter: the game camera at the head (between the eyes), facing where the head faces.
       Done on the first frames the session is focused (the head pose is real by then). */
    if (!xr3_centered && xri_focused == 1 && (vs.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT)
        && (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT)) {
        if (++xr3_wait > 45) {
            const XrPosef *a = &xr3.views[0].pose, *b = &xr3.views[xr3.nviews > 1 ? 1 : 0].pose;
            xr3_pos[0] = (a->position.x + b->position.x) * 0.5f;
            xr3_pos[1] = (a->position.y + b->position.y) * 0.5f;
            xr3_pos[2] = (a->position.z + b->position.z) * 0.5f;
            const float qx = a->orientation.x, qy = a->orientation.y, qz = a->orientation.z, qw = a->orientation.w;
            const float r02 = 2 * (qx * qz + qw * qy), r22 = 1 - 2 * (qx * qx + qy * qy);
            xr3_yaw = atan2f(r02, r22);
            xr3_centered = 1; xr3_wait = 0;
            if (xri_stageSpace) {	/* the floor: the STAGE origin's height in LOCAL */
                XrSpaceLocation sl = {.type = XR_TYPE_SPACE_LOCATION};
                if (xri_LocateSpace && xri_LocateSpace(xri_stageSpace, xri_refSpace, xr3.fs.predictedDisplayTime, &sl) == XR_SUCCESS
                    && (sl.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
                    xri_floor_y = sl.pose.position.y, xri_floor_ok = 1;
                    printf("xr3d: floor %.2f m below the head\n", xr3_pos[1] - xri_floor_y);
                }
            }
            printf("xr3d: centred on the head at %.2f %.2f %.2f, facing %.0f deg\n",
                   xr3_pos[0], xr3_pos[1], xr3_pos[2], xr3_yaw * 57.29578f);
        }
    }
    /* VR ROOM: the floor measured every frame (the runtime refines it; recentring moves LOCAL) */
    if (xr3_centered && xri_stageSpace && xri_LocateSpace && xr_room_active()) {
        XrSpaceLocation sl = {.type = XR_TYPE_SPACE_LOCATION};
        if (xri_LocateSpace(xri_stageSpace, xri_refSpace, xr3.fs.predictedDisplayTime, &sl) == XR_SUCCESS
            && (sl.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
            xri_floor_y = sl.pose.position.y, xri_floor_ok = 1;
            static double tl;
            if (xr_now() - tl > 10) {
                tl = xr_now();
                printf("xr3d: room floor %.2f m below the centred head, fighters raised %.2f m (right stick up/down)\n",
                       xr3_pos[1] - xri_floor_y, xr3_room_lift);
            }
        }
    }
    return 1;
}

/* world lock: the stage's origin on the floor, xr3_dist metres ahead of where the head was
   when centred, xr3_height metres below it (M1_XR_DIST, M1_XR_HEIGHT) */
static float xr3_dist = 2.0f, xr3_height = 1.6f;
static void xr3_place_world(xrm4 *o, float scale)
{
    xr3_place(o, scale);
    const float c = cosf(xr3_yaw), s = sinf(xr3_yaw);
    /* (0, -height, -dist) turned by yaw */
    o->m[12] += -s * xr3_dist;
    o->m[13] += -xr3_height;
    o->m[14] += -c * xr3_dist;
}

/* OpenGL ES writes into an sRGB swapchain ALWAYS convert linear -> sRGB, unless
   EXT_sRGB_write_control turns it off; the game's colours are already sRGB (washed-out look) */
static void xri_srgb_raw(void)
{
#if defined(__ANDROID__) || defined(M1_GLES)
    static int ok = -1;
    if (ok < 0) {
        const char *e = (const char *)glGetString(GL_EXTENSIONS);
        ok = e && strstr(e, "GL_EXT_sRGB_write_control") != NULL;
        printf("xr: sRGB write control %s\n", ok ? "yes (colours written as they are)" : "MISSING");
    }
    if (ok) glDisable(GL_FRAMEBUFFER_SRGB_EXT);
#endif
}

/* eye i's matrix: game camera space -> clip space (also for the multiview pass) */
static void xri_eye_mvp(int i, const float model[16], int world, float mvp[16])
{
    xrm4 P, V, S, T1, MVP;
    xrm_persp_fov(&P, &xr3.views[i].fov, 0.05f, 10000.0f);
    xrm_view_pose(&V, &xr3.views[i].pose);
    static int once;
    if (!once) {
        once = 1;
        if (getenv("M1_XR_DIST")) xr3_dist = (float)atof(getenv("M1_XR_DIST"));
        if (getenv("M1_XR_HEIGHT")) xr3_height = (float)atof(getenv("M1_XR_HEIGHT"));
    }
    if (world && xr_room_active()) {	/* ROOM: life size, the stage's y = 0 on the real floor */
        const float h = (xri_floor_ok ? xr3_pos[1] - xri_floor_y : 1.6f) - xr3_room_lift, keep = xr3_height;
        xr3_height = h;
        xr3_place_world(&S, 1.0f);
        xr3_height = keep;
    }
    else if (world) xr3_place_world(&S, xr3d_scale);
    else       xr3_place(&S, xr3d_scale);
    xrm_mul(&T1, &P, &V);
    xrm_mul(&MVP, &T1, &S);
    xrm4 Mo;
    memcpy(Mo.m, model, sizeof(Mo.m));
    xrm_mul(&MVP, &MVP, &Mo);
    memcpy(mvp, MVP.m, sizeof(MVP.m));
}

int xr_eye_begin(int i, const float model[16], int world, float mvp[16], int *w, int *h)
{
    if (!xr3.active || i >= (int)xr3.nviews) return 0;
    XrvView *v = &xri_views[i];
    uint32_t idx = 0;
    XrSwapchainImageAcquireInfo ai = {.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (xri_Acquire(v->handle, &ai, &idx) != XR_SUCCESS) return 0;
    XrSwapchainImageWaitInfo wi = {.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = 1000000000;
    if (xri_Wait(v->handle, &wi) != XR_SUCCESS) {
        XrSwapchainImageReleaseInfo ri = {.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xri_Release(v->handle, &ri);
        return 0;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, v->fbo);
    if (!v->depth) {
        glGenRenderbuffers(1, &v->depth);
        glBindRenderbuffer(GL_RENDERBUFFER, v->depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, v->w, v->h);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, v->depth);
    }
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           v->imgs[idx < v->imgCount && idx < 8 ? idx : 0], 0);
    static int checked;
    if (!checked) {
        checked = 1;
        GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        printf("xr3d: eye framebuffer %ux%u status %s\n", v->w, v->h, st == GL_FRAMEBUFFER_COMPLETE ? "complete" : "INCOMPLETE");
    }
    v->cur_fbo = v->fbo;
    /* anti-aliasing: draw into a multisampled buffer, resolved into the swapchain image at
       xr_eye_resolve / xr_eye_end */
    int ns = xr_eye_msaa();
#if defined(__ANDROID__)
    /* Quest (tiled GPU): GL_EXT_multisampled_render_to_texture keeps the samples in the GPU's tile
       memory and writes only the resolved picture: no full-size multisampled buffer, no copy.
       M1_XR_MRTT=0: the plain multisampled buffer + blit below. */
    {
        static int mrtt = -1;
        static PFNGLFRAMEBUFFERTEXTURE2DMULTISAMPLEEXTPROC ftm;
        static PFNGLRENDERBUFFERSTORAGEMULTISAMPLEEXTPROC rsm;
        if (mrtt < 0) {
            const char *ext = (const char *)glGetString(GL_EXTENSIONS);
            ftm = (PFNGLFRAMEBUFFERTEXTURE2DMULTISAMPLEEXTPROC)eglGetProcAddress("glFramebufferTexture2DMultisampleEXT");
            rsm = (PFNGLRENDERBUFFERSTORAGEMULTISAMPLEEXTPROC)eglGetProcAddress("glRenderbufferStorageMultisampleEXT");
            mrtt = ext && strstr(ext, "GL_EXT_multisampled_render_to_texture") && ftm && rsm
                   && !(getenv("M1_XR_MRTT") && !atoi(getenv("M1_XR_MRTT")));
        }
        if (mrtt && ns > 1) {
            if (v->rt_n != ns) {
                if (v->rt_n) {
                    glDeleteFramebuffers(8, v->rt_fbo), glDeleteRenderbuffers(1, &v->rt_ds);
                    memset(v->rt_fbo, 0, sizeof(v->rt_fbo)), v->rt_ds = 0;
                }
                glGenRenderbuffers(1, &v->rt_ds);
                glBindRenderbuffer(GL_RENDERBUFFER, v->rt_ds);
                rsm(GL_RENDERBUFFER, ns, GL_DEPTH24_STENCIL8, v->w, v->h);
                glBindRenderbuffer(GL_RENDERBUFFER, 0);
                GLenum st = GL_FRAMEBUFFER_COMPLETE;
                for (uint32_t k = 0; k < v->imgCount && k < 8; k++) {
                    glGenFramebuffers(1, &v->rt_fbo[k]);
                    glBindFramebuffer(GL_FRAMEBUFFER, v->rt_fbo[k]);
                    ftm(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, v->imgs[k], 0, ns);
                    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, v->rt_ds);
                    const GLenum s1 = glCheckFramebufferStatus(GL_FRAMEBUFFER);
                    if (s1 != GL_FRAMEBUFFER_COMPLETE) st = s1;
                }
                v->rt_n = ns;
                printf("xr3d: eye anti-aliasing %dx in tile memory %s\n", ns, st == GL_FRAMEBUFFER_COMPLETE ? "on" : "FAILED (plain buffer)");
                if (st != GL_FRAMEBUFFER_COMPLETE) mrtt = 0;
            }
            if (mrtt) {
                v->cur_fbo = v->rt_fbo[idx < v->imgCount && idx < 8 ? idx : 0];
                glBindFramebuffer(GL_FRAMEBUFFER, v->cur_fbo);
                ns = 0;	/* no separate multisampled buffer */
                v->ms_n = 0;	/* (none made: skip the message below) */
                if (v->ms_fbo) {
                    glDeleteFramebuffers(1, &v->ms_fbo), glDeleteRenderbuffers(1, &v->ms_col), glDeleteRenderbuffers(1, &v->ms_ds);
                    v->ms_fbo = v->ms_col = v->ms_ds = 0;
                }
            }
        }
    }
#endif
    if (ns != v->ms_n) {
        if (v->ms_fbo) {
            glDeleteFramebuffers(1, &v->ms_fbo), glDeleteRenderbuffers(1, &v->ms_col), glDeleteRenderbuffers(1, &v->ms_ds);
            v->ms_fbo = v->ms_col = v->ms_ds = 0;
        }
        v->ms_n = ns;
        if (ns > 1) {
            glGenRenderbuffers(1, &v->ms_col);
            glBindRenderbuffer(GL_RENDERBUFFER, v->ms_col);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, ns, xri_sc_format ? xri_sc_format : GL_RGBA8, v->w, v->h);
            glGenRenderbuffers(1, &v->ms_ds);
            glBindRenderbuffer(GL_RENDERBUFFER, v->ms_ds);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, ns, GL_DEPTH24_STENCIL8, v->w, v->h);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
            glGenFramebuffers(1, &v->ms_fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, v->ms_fbo);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, v->ms_col);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, v->ms_ds);
            const GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            printf("xr3d: eye anti-aliasing %dx %s\n", ns, st == GL_FRAMEBUFFER_COMPLETE ? "on" : "FAILED (off)");
            if (st != GL_FRAMEBUFFER_COMPLETE) {
                glDeleteFramebuffers(1, &v->ms_fbo), glDeleteRenderbuffers(1, &v->ms_col), glDeleteRenderbuffers(1, &v->ms_ds);
                v->ms_fbo = v->ms_col = v->ms_ds = 0;
            }
        } else
            printf("xr3d: eye anti-aliasing off\n");
    }
    if (v->ms_fbo) {
        glBindFramebuffer(GL_FRAMEBUFFER, v->ms_fbo);
        v->ms_dirty = 1;
        v->cur_fbo = v->ms_fbo;
    }
    xri_srgb_raw();
    glViewport(0, 0, v->w, v->h);
    glDisable(GL_SCISSOR_TEST);

    xri_eye_mvp(i, model, world, mvp);
    *w = v->w; *h = v->h;
    return 1;
}

/* the flat game picture (menus, HUD) as a panel up and behind the arena; M1_XR_PANEL=0 hides it */
static void xr_panel_draw(int i, unsigned tex, int rw, int rh, int big, int hud);
void xr_eye_panel(int i, unsigned tex, int rw, int rh, int big)
{
    static int show = -1;
    if (show < 0) show = getenv("M1_XR_PANEL") ? atoi(getenv("M1_XR_PANEL")) : 1;
    if (!show || !xri_screen_ok || !xr3.active || i >= (int)xr3.nviews) return;
    xr_panel_draw(i, tex, rw, rh, big, 0);
}
/* fights: only the game's 2D layer (health bars, timer, texts) with a clear background
   (render.c draws it into its own picture, premultiplied), floating where the panel was */
void xr_eye_hud(int i, unsigned tex, int rw, int rh)
{
    if (!xri_screen_ok || !xr3.active || i >= (int)xr3.nviews) return;
    xr_panel_draw(i, tex, rw, rh, 0, 1);
}
static void xri_panel_mvp(int i, int rw, int rh, int big, int hud, xrm4 *out)
{
    float aspect = rh > 0 ? (float)rw / (float)rh : 1.3333f;
    static float hud_y = -100, hud_z, hud_w;
    if (hud_y < -99) {	/* M1_XR_HUD_POS="y,z,width": the HUD's height over the head, distance, width (m) */
        hud_y = 0.22f, hud_z = -2.6f, hud_w = 1.9f;	/* health bars ~17 deg up, all of it in view (was 0.6, -3, 2.2) */
        if (getenv("M1_XR_HUD_POS")) sscanf(getenv("M1_XR_HUD_POS"), "%f,%f,%f", &hud_y, &hud_z, &hud_w);
    }
    float sw = big ? 2.7f : hud ? hud_w : 1.6f, sh = sw / aspect;
    xrm4 P, V, L, W, M, T1, MVP;
    xrm_persp_fov(&P, &xr3.views[i].fov, 0.05f, 10000.0f);
    xrm_view_pose(&V, &xr3.views[i].pose);
    if (big) xrm_model(&L, 0.0f, -0.1f, -2.4f, sw * 0.5f, sh * 0.5f);	/* no 3D (menus): a big screen ahead */
    else if (hud) xrm_model(&L, 0.0f, hud_y, hud_z, sw * 0.5f, sh * 0.5f);
    else     xrm_model(&L, 0.0f, 0.75f, -3.5f, sw * 0.5f, sh * 0.5f);	/* ahead, a little above the head */
    xr3_place(&W, 1.0f);
    xrm_mul(&M, &W, &L);
    xrm_mul(&T1, &P, &V);
    xrm_mul(&MVP, &T1, &M);
    *out = MVP;
}
static void xr_panel_state(int hud)
{
    glDisable(GL_DEPTH_TEST); glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST);
    if (hud) { glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); }
    else glDisable(GL_BLEND);
}
static void xr_panel_tex(unsigned tex)
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    /* the picture has no mipmaps: the default minifying filter would sample it as black */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}
static void xr_panel_draw(int i, unsigned tex, int rw, int rh, int big, int hud)
{
    xrm4 MVP;
    xri_panel_mvp(i, rw, rh, big, hud, &MVP);
    xr_panel_state(hud);
    glUseProgram(xri_screen_prog);
    glUniform1f(xri_u_solid, hud ? 0.0f : 1.0f);
    glUniformMatrix4fv(xri_u_mvp, 1, GL_FALSE, MVP.m);
    xr_panel_tex(tex);
    glUniform1i(xri_u_tex, 0);
    glBindVertexArray(xri_screen_vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}

/* the multisampled eye picture -> the swapchain image (left bound for reading: snapshots) */
void xr_eye_resolve(int i)
{
    XrvView *v = &xri_views[i];
    if (!v->ms_fbo || !v->ms_dirty) return;
    v->ms_dirty = 0;
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, v->ms_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, v->fbo);
    glBlitFramebuffer(0, 0, v->w, v->h, 0, 0, v->w, v->h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, v->fbo);
}

/* eye anti-aliasing samples: [vr] msaa in voldorium.ini, M1_XR_MSAA, GRAPHICS menu; default 4 */
static int xr_msaa = -1;	/* (declared above for the speed test) */
int xr_eye_msaa(void)
{
    if (xr_msaa < 0) {
        const char *s = getenv("M1_XR_MSAA") ? getenv("M1_XR_MSAA") : config_get("vr", "msaa");
#if defined(__ANDROID__)
        xr_msaa = s ? atoi(s) : 0;	/* Quest: 4x cost the GPU ~11 ms a frame, 2x ~6 ms (speed test 2026-12-17) */
#else
        xr_msaa = s ? atoi(s) : 4;
#endif
        GLint mx = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &mx);
        if (mx > 0 && xr_msaa > mx) xr_msaa = mx;
        if (xr_msaa < 2) xr_msaa = 0;
    }
    return xr_msaa;
}
void xr_eye_msaa_next(void)
{
    const int n = xr_eye_msaa();
    xr_msaa = n == 0 ? 2 : n == 2 ? 4 : n == 4 ? 8 : 0;
    GLint mx = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &mx);
    if (mx > 0 && xr_msaa > mx) xr_msaa = 0;
    char b[8];
    snprintf(b, sizeof(b), "%d", xr_msaa);
    config_set("vr", "msaa", b);
    config_save();
}

void xr_eye_end(int i)
{
    xr_eye_resolve(i);
#if defined(__ANDROID__) || defined(M1_GLES)
    /* tiled GPU: depth / stencil (and the multisampled colour once resolved) are not needed after
       the eye, so they are not written back to memory */
    {
        XrvView *v = &xri_views[i];
        static const GLenum ds[2] = { GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT }, all[3] = { GL_COLOR_ATTACHMENT0, GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT };
        if (v->ms_fbo) {
            glBindFramebuffer(GL_FRAMEBUFFER, v->ms_fbo);
            glInvalidateFramebuffer(GL_FRAMEBUFFER, 3, all);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, v->cur_fbo && v->cur_fbo != v->ms_fbo ? v->cur_fbo : v->fbo);
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, ds);
    }
#endif
    XrSwapchainImageReleaseInfo ri = {.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    xri_Release(xri_views[i].handle, &ri);
}

/* the camera feed (Meta) runs only while it is shown: started / paused with its layer */
static void xri_pt_set(int on)
{
    if (!xri_pt_ok || on == xri_pt_running) return;
    static PFN_xrPassthroughStartFB start; static PFN_xrPassthroughPauseFB pause;
    static PFN_xrPassthroughLayerResumeFB lresume; static PFN_xrPassthroughLayerPauseFB lpause;
    if (!start) {
        xri_GIPA(xri_instance, "xrPassthroughStartFB", (PFN_xrVoidFunction *)&start);
        xri_GIPA(xri_instance, "xrPassthroughPauseFB", (PFN_xrVoidFunction *)&pause);
        xri_GIPA(xri_instance, "xrPassthroughLayerResumeFB", (PFN_xrVoidFunction *)&lresume);
        xri_GIPA(xri_instance, "xrPassthroughLayerPauseFB", (PFN_xrVoidFunction *)&lpause);
        if (!start || !pause || !lresume || !lpause) { xri_pt_ok = 0; printf("xr: passthrough functions missing\n"); return; }
    }
    XrResult a, b;
    if (on) a = start(xri_pt), b = lresume(xri_ptlayer);
    else    b = lpause(xri_ptlayer), a = pause(xri_pt);
    xri_pt_running = on;
    printf("xr: passthrough %s (%d %d)\n", on ? "started" : "paused", (int)a, (int)b);
}

void xr_frame_end(void)
{
    if (!xr3.active) return;
    xr3.active = 0;
    XrCompositionLayerProjectionView clpv[XRI_MAX_VIEWS];
    XrCompositionLayerProjection proj = {.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    const XrCompositionLayerBaseHeader *layers[2];
    int nl = 0;
    XrCompositionLayerPassthroughFB ptly = {0};
    xri_pt_set(xri_pt_ok && xr3d_mr);
    const int pt_on = xri_pt_ok && xr3d_mr;	/* Meta: camera layer under the projection */
    if (pt_on) {
        ptly.type = XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB;
        ptly.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        ptly.layerHandle = xri_ptlayer;
        layers[nl++] = (const XrCompositionLayerBaseHeader *)&ptly;
    }
    if (xr3.render) {
        for (uint32_t i = 0; i < xr3.nviews; i++) {
            clpv[i] = (XrCompositionLayerProjectionView){.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
            clpv[i].pose = xr3.views[i].pose;
            clpv[i].fov = xr3.views[i].fov;
            clpv[i].subImage.swapchain = xri_views[i].handle;
            clpv[i].subImage.imageRect.extent.width = xri_views[i].w;
            clpv[i].subImage.imageRect.extent.height = xri_views[i].h;
#if defined(__ANDROID__)
            if (xri_mv_used) {	/* both eyes in one picture: layer i */
                clpv[i].subImage.swapchain = xri_mv_sc;
                clpv[i].subImage.imageArrayIndex = i;
                clpv[i].subImage.imageRect.extent.width = xri_mv_w;
                clpv[i].subImage.imageRect.extent.height = xri_mv_h;
            }
#endif
        }
#if defined(__ANDROID__)
        xri_mv_used = 0;
#endif
        proj.space = xri_refSpace;
        proj.viewCount = xr3.nviews;
        proj.views = clpv;
        if (xr3d_mr) proj.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        layers[nl++] = (const XrCompositionLayerBaseHeader *)&proj;
    }
    XrFrameEndInfo ei = {.type = XR_TYPE_FRAME_END_INFO};
    ei.displayTime = xr3.fs.predictedDisplayTime;
    ei.environmentBlendMode = xr3d_mr && !pt_on && xri_has_alpha_blend ? XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND : XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = nl;
    ei.layers = nl ? layers : NULL;
    XrResult vr = xri_EndFrame(xri_session, &ei);
    if (vr != XR_SUCCESS) printf("xr3d: EndFrame %d\n", vr);
    static int n;
    if (n < 3) printf("xr3d: EndFrame ok #%d\n", n++);
}

#if defined(__ANDROID__)
/* ---- multiview (Quest): both eyes drawn in ONE pass -------------------------------------------
   GL_OVR_multiview2: one swapchain of 2-layer pictures; the game's polygons are sent once and the
   vertex shader picks the eye's matrix with gl_ViewID_OVR. Halves the drawing work on the CPU
   (driver, draw_lists). Eye anti-aliasing in tile memory with
   GL_OVR_multiview_multisampled_render_to_texture. M1_XR_MULTIVIEW=0: the eyes one after another. */
static int xri_mv;
static GLuint xri_mv_img[8], xri_mv_fbo[8], xri_mv_ds;
static uint32_t xri_mv_n, xri_mv_idx;
static int xri_mv_fbo_ns = -1;
static PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC mv_ft;
static PFNGLFRAMEBUFFERTEXTUREMULTISAMPLEMULTIVIEWOVRPROC mv_ftms;
static GLuint xri_mv_prog;
static GLint xri_mv_u_mvp = -1, xri_mv_u_tex = -1, xri_mv_u_solid = -1;

static void xri_mv_create(PFN_xrCreateSwapchain create, uint32_t nviews)
{
    if (getenv("M1_XR_MULTIVIEW") && !atoi(getenv("M1_XR_MULTIVIEW"))) { printf("xr3d: multiview off (M1_XR_MULTIVIEW=0)\n"); return; }
    const char *ext = (const char *)glGetString(GL_EXTENSIONS);
    mv_ft = (PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC)eglGetProcAddress("glFramebufferTextureMultiviewOVR");
    mv_ftms = (PFNGLFRAMEBUFFERTEXTUREMULTISAMPLEMULTIVIEWOVRPROC)eglGetProcAddress("glFramebufferTextureMultisampleMultiviewOVR");
    if (!ext || !strstr(ext, "GL_OVR_multiview2") || !mv_ft || nviews != 2
        || xri_views[0].w != xri_views[1].w || xri_views[0].h != xri_views[1].h) {
        printf("xr3d: multiview not available\n");
        return;
    }
    if (!strstr(ext, "GL_OVR_multiview_multisampled_render_to_texture")) mv_ftms = NULL;
    XrSwapchainCreateInfo scc = {.type = XR_TYPE_SWAPCHAIN_CREATE_INFO};
    scc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    scc.format = xri_sc_format;
    scc.sampleCount = 1;
    scc.width = xri_mv_w = xri_views[0].w;
    scc.height = xri_mv_h = xri_views[0].h;
    scc.faceCount = 1;
    scc.arraySize = 2;
    scc.mipCount = 1;
    XrResult r = create(xri_session, &scc, &xri_mv_sc);
    if (r != XR_SUCCESS) { printf("xr3d: multiview swapchain failed (%d)\n", (int)r); return; }
    uint32_t n = 0;
    xri_EnumSCImages(xri_mv_sc, 0, &n, NULL);
    if (n > 8) n = 8;
    XrSwapchainImageOpenGLESKHR imgs[8];
    for (uint32_t j = 0; j < n; j++) imgs[j] = (XrSwapchainImageOpenGLESKHR){.type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR};
    if (xri_EnumSCImages(xri_mv_sc, n, &n, (XrSwapchainImageBaseHeader *)imgs) != XR_SUCCESS) { printf("xr3d: multiview images failed\n"); return; }
    xri_mv_n = n;
    for (uint32_t j = 0; j < n; j++) xri_mv_img[j] = imgs[j].image;
    /* the panel / HUD shader, both eyes */
    static const char *vs =
        "#version 300 es\n#extension GL_OVR_multiview2 : require\nlayout(num_views = 2) in;\nprecision highp float;\n"
        "in vec2 aPos; in vec2 aUV; out vec2 vUV; uniform mat4 uMVP[2];\n"
        "void main(){ vUV = aUV; gl_Position = uMVP[gl_ViewID_OVR] * vec4(aPos, 0.0, 1.0); }";
    GLuint v = xri_compile(GL_VERTEX_SHADER, vs), f = xri_compile(GL_FRAGMENT_SHADER, XR_GLSL_FS);
    if (!v || !f) return;
    xri_mv_prog = glCreateProgram();
    glAttachShader(xri_mv_prog, v);
    glAttachShader(xri_mv_prog, f);
    glBindAttribLocation(xri_mv_prog, 0, "aPos");
    glBindAttribLocation(xri_mv_prog, 1, "aUV");
    glLinkProgram(xri_mv_prog);
    glDeleteShader(v), glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(xri_mv_prog, GL_LINK_STATUS, &ok);
    if (!ok) { printf("xr3d: multiview panel program failed\n"); return; }
    xri_mv_u_mvp = glGetUniformLocation(xri_mv_prog, "uMVP");
    xri_mv_u_tex = glGetUniformLocation(xri_mv_prog, "uTex");
    xri_mv_u_solid = glGetUniformLocation(xri_mv_prog, "uSolid");
    xri_mv = 1;
    printf("xr3d: multiview ready (both eyes in one pass, %u pictures %dx%d x2, anti-aliasing %s)\n",
           n, xri_mv_w, xri_mv_h, mv_ftms ? "in tile memory" : "not available");
}

int xr_mv_on(void) { return xri_mv; }

/* the frame's 2-layer picture bound for drawing; mvp[0..15] left eye, [16..31] right eye */
int xr_mv_begin(const float model[16], int world, float mvp[32], int *w, int *h)
{
    if (!xri_mv || !xr3.active || xr3.nviews != 2 || !xr3.render) return 0;
    uint32_t idx = 0;
    XrSwapchainImageAcquireInfo ai = {.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (xri_Acquire(xri_mv_sc, &ai, &idx) != XR_SUCCESS) return 0;
    XrSwapchainImageWaitInfo wi = {.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = 1000000000;
    XrSwapchainImageReleaseInfo ri = {.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    if (xri_Wait(xri_mv_sc, &wi) != XR_SUCCESS) { xri_Release(xri_mv_sc, &ri); return 0; }
    if (idx >= xri_mv_n) idx = 0;
    xri_mv_idx = idx;
    int ns = xr_eye_msaa();
    if (ns > 1 && !mv_ftms) ns = 0;
    if (ns < 2) ns = 0;
    if (ns != xri_mv_fbo_ns) {
        if (xri_mv_fbo_ns >= 0) {
            glDeleteFramebuffers((GLsizei)xri_mv_n, xri_mv_fbo);
            glDeleteTextures(1, &xri_mv_ds);
        }
        glGenTextures(1, &xri_mv_ds);
        glBindTexture(GL_TEXTURE_2D_ARRAY, xri_mv_ds);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_DEPTH24_STENCIL8, xri_mv_w, xri_mv_h, 2);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        GLenum st = GL_FRAMEBUFFER_COMPLETE;
        glGenFramebuffers((GLsizei)xri_mv_n, xri_mv_fbo);
        for (uint32_t k = 0; k < xri_mv_n; k++) {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, xri_mv_fbo[k]);
            if (ns) {
                mv_ftms(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, xri_mv_img[k], 0, ns, 0, 2);
                mv_ftms(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, xri_mv_ds, 0, ns, 0, 2);
            } else {
                mv_ft(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, xri_mv_img[k], 0, 0, 2);
                mv_ft(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, xri_mv_ds, 0, 0, 2);
            }
            const GLenum s1 = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
            if (s1 != GL_FRAMEBUFFER_COMPLETE) st = s1;
        }
        xri_mv_fbo_ns = ns;
        printf("xr3d: multiview framebuffers %s, anti-aliasing %dx\n", st == GL_FRAMEBUFFER_COMPLETE ? "complete" : "INCOMPLETE (multiview off)", ns);
        if (st != GL_FRAMEBUFFER_COMPLETE) {
            xri_mv = 0;
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            xri_Release(xri_mv_sc, &ri);
            return 0;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, xri_mv_fbo[idx]);
    xri_srgb_raw();
    glViewport(0, 0, xri_mv_w, xri_mv_h);
    glDisable(GL_SCISSOR_TEST);
    xri_eye_mvp(0, model, world, mvp);
    xri_eye_mvp(1, model, world, mvp + 16);
    *w = xri_mv_w, *h = xri_mv_h;
    return 1;
}

/* the HUD (hud) or the flat picture as a panel, both eyes */
void xr_mv_panel(unsigned tex, int rw, int rh, int big, int hud)
{
    static int show = -1;
    if (show < 0) show = getenv("M1_XR_PANEL") ? atoi(getenv("M1_XR_PANEL")) : 1;
    if ((!hud && !show) || !xri_mv_prog) return;
    xrm4 m[2];
    xri_panel_mvp(0, rw, rh, big, hud, &m[0]);
    xri_panel_mvp(1, rw, rh, big, hud, &m[1]);
    xr_panel_state(hud);
    glUseProgram(xri_mv_prog);
    glUniform1f(xri_mv_u_solid, hud ? 0.0f : 1.0f);
    glUniformMatrix4fv(xri_mv_u_mvp, 2, GL_FALSE, m[0].m);
    xr_panel_tex(tex);
    glUniform1i(xri_mv_u_tex, 0);
    glBindVertexArray(xri_screen_vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}

void xr_mv_end(void)
{
    static const GLenum ds[2] = { GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT };
    glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, ds);	/* depth / stencil not written back */
    XrSwapchainImageReleaseInfo ri = {.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    xri_Release(xri_mv_sc, &ri);
    xri_mv_used = 1;
}
#else
int xr_mv_on(void) { return 0; }
int xr_mv_begin(const float model[16], int world, float mvp[32], int *w, int *h) { (void)model, (void)world, (void)mvp, (void)w, (void)h; return 0; }
void xr_mv_panel(unsigned tex, int rw, int rh, int big, int hud) { (void)tex, (void)rw, (void)rh, (void)big, (void)hud; }
void xr_mv_end(void) {}
#endif
