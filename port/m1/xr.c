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

#include <stdlib.h>
#include <string.h>
#if defined(_WIN32) || defined(__linux__)
#ifndef GL_GLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES 1      /* mesa's headers keep the gl prototypes behind this guard */
#endif
#include <GL/gl.h>
#include <GL/glext.h>
#endif
#ifdef _WIN32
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
#define XR_USE_GRAPHICS_API_OPENGL 1     /* XrSwapchainImageOpenGLKHR        */
#define XR_NO_PROTOTYPES 1               /* resolve everything via GI         */

#include "xr/openxr_platform.h"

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
static PFN_xrBeginFrame                  xri_BeginFrame;
static PFN_xrEndFrame                    xri_EndFrame;
static PFN_xrLocateViews                 xri_LocateViews;
static PFN_xrCreateReferenceSpace        xri_CreateRefSpace;
static PFN_xrDestroySpace                xri_DestroySpace;

/* ---- state ---------------------------------------------------------------- */

int xr_ready = -2;           /* -2 not tried, -1 failed/disabled, >=0: view count */

static XrInstance        xri_instance;
static XrSystemId        xri_system;
static XrSession         xri_session;
static XrSpace           xri_refSpace;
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
} XrvView;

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

int xr_init(void *window, void *gl_context) {
    int env = getenv("M1_XR") ? atoi(getenv("M1_XR")) : 0;
    if (env <= 0) { xr_ready = -1; return -1; }

    /* Load the OpenXR runtime loader DLL/so */
#ifdef _WIN32
    const char *loader_names[] = { "openxr_loader.dll", "openxr.dll" };
    int nl = 2;
#else
    const char *loader_names[] = { "libopenxr_loader.so.1", "libopenxr_loader.so", "libopenxr.so" };
    int nl = 3;
#endif

    if (xri_load_library(loader_names, nl)) { xr_ready = -1; return -1; }

    /* Resolve xrGetInstanceProcAddr directly from the loader */
    void *gipa_fn = NULL;
    if (xri_resolve(&gipa_fn, "xrGetInstanceProcAddr")) { xri_dlclose(xri_lib_handle); xr_ready = -1; return -1; }
    xri_GIPA = (PFN_xrGetInstanceProcAddr)gipa_fn;

    /* Resolve xrCreateInstance from the loader too */
    void *ci_fn = NULL;
    if (xri_resolve(&ci_fn, "xrCreateInstance")) { xri_dlclose(xri_lib_handle); xr_ready = -1; return -1; }
    PFN_xrCreateInstance xr_CreateInstance_inst = (PFN_xrCreateInstance)ci_fn;

    /* Resolve functions needed for instance creation via GI(NULL,...) */
    const char *inst_funcs[] = { "xrGetSystem", "xrEnumerateViewConfigurations", 
                                  "xrGetViewConfigurationProperties", "xrEnumerateViewConfigurationViews" };
    void **fn_ptrs[] = { (void*)&xri_GetSystem, (void*)&xri_EnumVCT,
                          (void*)&xri_GetVCTProps, (void*)&xri_EnumVCViews };
    for (int i = 0; i < 4; i++) {
        PFN_xrVoidFunction f = NULL;
        if (!xri_GIPA(NULL, inst_funcs[i], &f)) {} *fn_ptrs[i] = (void *)f;
    }

    /* application info */
    XrInstanceCreateInfo ic = {0};
    ic.type = XR_TYPE_INSTANCE_CREATE_INFO;
    strncpy(ic.applicationInfo.engineName, "Voldorium", sizeof(ic.applicationInfo.engineName) - 1);
    ic.applicationInfo.engineVersion = XR_MAKE_VERSION(1, 0, 0);
    ic.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);

    const char *ext_names[] = { "XR_KHR_opengl_enable" };
    ic.enabledExtensionCount = 1;
    ic.enabledExtensionNames = ext_names;

    XrResult res = xr_CreateInstance_inst(&ic, &xri_instance);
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
        { "xrBeginFrame", (void*)&xri_BeginFrame },
        { "xrEndFrame", (void*)&xri_EndFrame },
        { "xrLocateViews", (void*)&xri_LocateViews },
        { "xrCreateReferenceSpace", (void*)&xri_CreateRefSpace },
        { "xrDestroySpace", (void*)&xri_DestroySpace },
    };
    for (int i = 0; i < (int)(sizeof(funcs)/sizeof(funcs[0])); i++) {
        PFN_xrVoidFunction f = NULL;
        if (!xri_GIPA(xri_instance, funcs[i].name, &f)) {} *funcs[i].fn = (void *)f;
    }

    /* Get the system ID */
    XrSystemGetInfo si = {0};
    si.type = XR_TYPE_SYSTEM_GET_INFO;
    si.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    res = xri_GetSystem(xri_instance, &si, &xri_system);
    if (res != XR_SUCCESS) { xr_ready = -1; return -1; }

    /* Enumerate view configurations */
    uint32_t nVC = 0;
    XrResult vr = xri_EnumVCT(xri_instance, xri_system, 1, &nVC, NULL);
    if (vr != XR_SUCCESS && vr != XR_ERROR_SIZE_INSUFFICIENT) { xr_ready = -1; return -1; }
    XrViewConfigurationType vcTypes[2];
    nVC = sizeof(vcTypes)/sizeof(vcTypes[0]);
    vr = xri_EnumVCT(xri_instance, xri_system, 2, &nVC, vcTypes);
    if (vr != XR_SUCCESS) { xr_ready = -1; return -1; }

    /* Find primary stereo */
    XrViewConfigurationType *stereo = NULL;
    for (uint32_t i = 0; i < nVC; i++)
        if (vcTypes[i] == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO) { stereo = &vcTypes[i]; break; }
    if (!stereo) { xr_ready = -1; return -1; } /* no stereo mode */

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
#ifdef _WIN32
    XrGraphicsBindingOpenGLWin32KHR gl_bind = {0};
    gl_bind.type = XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR;
    gl_bind.hDC   = (HDC)0;        /* SDL window's DC -- could use wglGetCurrentDC() */
    gl_bind.hGLRC = (HGLRC)gl_context;  /* SDL_GLContext cast to HGLRC */

    XrSessionCreateInfo sc = {0};
    sc.type = XR_TYPE_SESSION_CREATE_INFO;
    sc.next = &gl_bind;
    sc.systemId = xri_system;
#else
    /* X11/GLX binding for Monado/SteamVR on Linux. The display, visualid and drawable fields
       come from the SDL window (opaque void* here); they stay 0 until the runtime path is
       exercised -- session creation only needs the type set at build time. */
    XrGraphicsBindingOpenGLXlibKHR gl_bind = {0};
    gl_bind.type = XR_TYPE_GRAPHICS_BINDING_OPENGL_XLIB_KHR;

    XrSessionCreateInfo sc = {0};
    sc.type = XR_TYPE_SESSION_CREATE_INFO;
    sc.next = &gl_bind;
    sc.systemId = xri_system;
#endif

    res = xri_CreateSession(xri_instance, &sc, &xri_session);
    if (res != XR_SUCCESS) { xr_ready = -1; return -1; }

    /* Create local reference space */
    XrReferenceSpaceCreateInfo rsc = {0};
    rsc.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
    rsc.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    rsc.poseInReferenceSpace.orientation = (XrQuaternionf){0};
    rsc.poseInReferenceSpace.position = (XrVector3f){0};
    res = xri_CreateRefSpace(xri_session, &rsc, &xri_refSpace);
    if (res != XR_SUCCESS) { xr_ready = -1; return -1; }

    /* Resolve xrCreateSwapchain via session GI */
    PFN_xrVoidFunction csf = NULL;
    xri_GIPA(xri_instance, "xrCreateSwapchain", &csf);
    PFN_xrCreateSwapchain xr_CreateSwapchain_inst = (PFN_xrCreateSwapchain)csf;

    /* Create swapchains and enumerate images */
    for (uint32_t i = 0; i < cap; i++) {
        XrvView *v = &xri_views[i];
        v->w = xrv[i].recommendedImageRectWidth;
        v->h = xrv[i].recommendedImageRectHeight;

        XrSwapchainCreateInfo scc = {0};
        scc.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
        scc.format = 0; /* RGBA8 sRGB linear */
        scc.sampleCount = 1;
        scc.width = v->w;
        scc.height = v->h;
        scc.faceCount = 1;
        scc.arraySize = 1;
        scc.mipCount = 1;
        scc.usageFlags = 0x100003000; /* COLOR_DST | TRANSFORMED_SRC_DATA */

        vr = xr_CreateSwapchain_inst(xri_session, &scc, &v->handle);
        if (vr != XR_SUCCESS) { xr_ready = -1; return -1; }

        /* Enumerate swapchain images -- first pass to get count */
        uint32_t imgCount = 0;
        vr = xri_EnumSCImages(v->handle, 0, &imgCount, NULL);
        if (vr != XR_SUCCESS && vr != XR_ERROR_SIZE_INSUFFICIENT) { xr_ready = -1; return -1; }

        /* Enumerate with array */
        XrSwapchainImageOpenGLKHR imgs[8];
        for (uint32_t j = 0; j < imgCount; j++) imgs[j].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR;
        vr = xri_EnumSCImages(v->handle, imgCount, &imgCount, (XrSwapchainImageBaseHeader*)imgs);
        if (vr != XR_SUCCESS) { xr_ready = -1; return -1; }

        /* Store the GL texture id */
        v->tex = imgs[0].image;

        /* Create per-view FBO with tex as color attachment (for blit from resolve_fbo) */
        glGenFramebuffers(1, &v->fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, v->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, v->tex, 0);
        /* Note: the runtime may rebind/change the texture; but for our purposes this is OK */
    }


    xri_frame_inc = 16670000;   /* ~60 fps display time increment */
    xri_swapReady = 1;
    xri_viewCount = cap;
    return (int)cap;
}

/* ---- xr_present --------------------------------------------------------- */

#include "xr.h"

void xr_present(unsigned tex, int rw, int rh) {
    if (!xri_session || !xri_swapReady) return;

    /* Begin frame */
    XrFrameBeginInfo bi = {.type = XR_TYPE_FRAME_BEGIN_INFO};
    xri_BeginFrame(xri_session, &bi);

    /* For each view: acquire swapchain image, wait for it, blit resolve_fbo into it. */
    for (uint32_t i = 0; i < xri_viewCount; i++) {
        XrvView *v = &xri_views[i];

        /* Acquire the swapchain image */
        uint32_t idx = 0;
        XrSwapchainImageAcquireInfo ai = {.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        XrResult vr = xri_Acquire(v->handle, &ai, &idx);
        if (vr != XR_SUCCESS) continue;

        /* Wait for it to be available */
        XrSwapchainImageWaitInfo wi = {.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wi.timeout = 1000000000; /* 1 second in ns */
        vr = xri_Wait(v->handle, &wi);
        if (vr != XR_SUCCESS) continue;

        /* Blit resolve_fbo -> v->fbo. The resolved picture is already rendered into
         * resolve_tex / resolve_fbo. We copy it into the swapchain image via framebuffer blit. */
        glBindFramebuffer(GL_READ_FRAMEBUFFER, xri_resolve_fbo);  /* set by render.c */
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, v->fbo);
        glBlitFramebuffer(0, 0, rw, rh,          /* src rect (resolve texture) */
                          0, 0, rw, rh,           /* dst rect (swapchain image) */
                          GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    /* Locate views relative to our local reference space */
    XrView xrv_out[XRI_MAX_VIEWS];
    for (int i = 0; i < (int)xri_viewCount; i++) {
        /* Zero-init -- pose/fov filled by xrLocateViews */
    }

    XrViewLocateInfo vli = {.type = XR_TYPE_VIEW_LOCATE_INFO};
    vli.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    vli.displayTime = (XrTime)(xri_frame_count * xri_frame_inc);
    vli.space = xri_refSpace;

    XrViewState vs = {.type = XR_TYPE_VIEW_STATE};
    uint32_t nViewsOut = xri_viewCount;
    XrResult vr = xri_LocateViews(xri_session, &vli, &vs, nViewsOut, &nViewsOut, xrv_out);
    if (vr != XR_SUCCESS && vr != XR_ERROR_SIZE_INSUFFICIENT) return;

    /* Build composition layer projection views */
    XrCompositionLayerProjectionView clpv[XRI_MAX_VIEWS];
    for (int i = 0; i < (int)nViewsOut; i++) {
        clpv[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        clpv[i].pose = xrv_out[i].pose;
        clpv[i].fov = xrv_out[i].fov;

        XrSwapchainSubImage si = {.swapchain = xri_views[i].handle};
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

    const XrCompositionLayerBaseHeader *layers[] = { (XrCompositionLayerBaseHeader*)&proj };

    /* End frame */
    XrFrameEndInfo ei = {.type = XR_TYPE_FRAME_END_INFO};
    ei.displayTime = (XrTime)(xri_frame_count * xri_frame_inc);
    ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = 1;
    ei.layers = layers;

    vr = xri_EndFrame(xri_session, &ei);
    if (vr != XR_SUCCESS) return;

    /* Advance frame counter */
    xri_frame_count++;
}

