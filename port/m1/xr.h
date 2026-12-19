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

/* 3D eye pass (M1_XR3D=1, see the end of xr.c) */
int  xr_frame_begin(void);                          /* 1: draw the eyes, then xr_frame_end */
int  xr_eye_begin(int i, const float model[16], int world, float mvp[16], int *w, int *h);
     /* binds eye i's framebuffer; mvp = eye * placement * model (model: game camera space -> game world, or identity);
        world: 1 the stage on the floor ahead, 0 the game camera at the head */
void xr_eye_resolve(int i);	/* anti-aliased eye -> swapchain image (before reading it back) */
int xr_eye_msaa(void);
void xr_eye_msaa_next(void);
void xr_eye_hud(int i, unsigned tex, int rw, int rh);    /* fights: the 2D layer alone, see-through */
void xr_eye_panel(int i, unsigned tex, int rw, int rh, int big); /* the flat picture as a panel (big: no 3D on screen) */
/* multiview (Quest): both eyes in one pass. xr_mv_on: available; xr_mv_begin binds the 2-layer
   picture and gives both eyes' matrices (mvp[0..15] left, [16..31] right) */
int  xr_mv_on(void);
int  xr_mv_begin(const float model[16], int world, float mvp[32], int *w, int *h);
void xr_mv_panel(unsigned tex, int rw, int rh, int big, int hud);
void xr_mv_end(void);
void xr_eye_end(int i);
void xr_frame_end(void);
int  xr_mr_active(void);
int  xr_room_active(void);                         /* VR ROOM: fighters + weapons only, life size, on the floor */
int  xr_view_mode(void);                          /* 0 flat, 1 3D, 2 MR, 3 ROOM (GRAPHICS menu) */
void xr_view_next(void);                            /* MR: clear to transparent */

#endif
