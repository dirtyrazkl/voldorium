/* xr.h -- the OpenXR backend (see xr.c): present the resolved frame into a headset.
   M1_XR=1 enables it; xr_init is called from video_enabled once the GL context exists,
   xr_present every rendered frame. */
#ifndef XR_H
#define XR_H

int xr_backend(void);              /* M1_XR=1: 1, else 0 (also when no loader is found) */
extern int xr_ready;                /* -2 not tried, -1 failed or disabled, >=0: view count */
extern int xri_resolve_fbo;         /* set by render.c before xr_present call */
int xr_init(void *window, void *gl_context);   /* SDL_Window* / (HGLRC|SDL_GLContext) */
void xr_present(unsigned tex, int rw, int rh); /* resolve_tex id; picture size for letterboxing */

#endif
