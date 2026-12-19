/* sdl_android.c -- Quest standalone: the few SDL2 functions the game uses, without SDL.
 * SDL's own Android port needs a Java activity (SDLActivity); this app is a NativeActivity
 * (android_main.c), so only the SDL headers are used (types, constants) and the functions are here:
 *   video  -> an EGL OpenGL ES 3.2 context on a small pbuffer (the headset gets its pictures from
 *             xr.c's swapchains; nothing is shown on a window)
 *   audio  -> SDL's queue model (SDL_QueueAudio / SDL_GetQueuedAudioSize) on an AAudio stream
 *   timers, threads, semaphores, atomics -> POSIX
 *   keyboard, mouse, game controllers -> none (the Quest controllers come through OpenXR, xr.c)
 * Only built for Android (__ANDROID__). */
#if defined(__ANDROID__)
#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define ALOG(...) __android_log_print(ANDROID_LOG_INFO, "voldorium", __VA_ARGS__)

extern volatile int m1_android_quit;	/* android_main.c: the activity is being destroyed */

static char err[256] = "";
const char *SDL_GetError(void) { return err; }
static int set_err(const char *e) { snprintf(err, sizeof(err), "%s", e); return -1; }

int SDL_Init(Uint32 flags) { (void)flags; return 0; }
int SDL_InitSubSystem(Uint32 flags) { (void)flags; return 0; }
SDL_bool SDL_SetHint(const char *name, const char *value) { (void)name, (void)value; return SDL_TRUE; }
int SDL_strcasecmp(const char *a, const char *b) { return strcasecmp(a, b); }

/* ---- time ---- */
Uint64 SDL_GetPerformanceCounter(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (Uint64)t.tv_sec * 1000000000ull + (Uint64)t.tv_nsec;
}
Uint64 SDL_GetPerformanceFrequency(void) { return 1000000000ull; }
Uint32 SDL_GetTicks(void)
{
	static Uint64 t0;
	const Uint64 t = SDL_GetPerformanceCounter();
	if (!t0)
		t0 = t;
	return (Uint32)((t - t0) / 1000000ull);
}

/* ---- threads, semaphores ---- */
struct SDL_Thread { pthread_t t; SDL_ThreadFunction fn; void *data; };
static void *thread_start(void *arg)
{
	SDL_Thread *th = (SDL_Thread *)arg;
	return (void *)(intptr_t)th->fn(th->data);
}
SDL_Thread *SDL_CreateThread(SDL_ThreadFunction fn, const char *name, void *data)
{
	(void)name;
	SDL_Thread *th = calloc(1, sizeof(*th));
	if (!th)
		return 0;
	th->fn = fn, th->data = data;
	pthread_attr_t a;
	pthread_attr_init(&a);
	pthread_attr_setstacksize(&a, 8u << 20);
	if (pthread_create(&th->t, &a, thread_start, th))
	{
		free(th);
		set_err("pthread_create failed");
		return 0;
	}
	return th;
}
struct SDL_semaphore { sem_t s; };
SDL_sem *SDL_CreateSemaphore(Uint32 v)
{
	SDL_sem *s = calloc(1, sizeof(*s));
	if (s)
		sem_init(&s->s, 0, v);
	return s;
}
int SDL_SemWait(SDL_sem *s)
{
	while (sem_wait(&s->s) && errno == EINTR) {}
	return 0;
}
int SDL_SemPost(SDL_sem *s) { return sem_post(&s->s); }
SDL_bool SDL_AtomicCAS(SDL_atomic_t *a, int oldval, int newval)
{
	return __atomic_compare_exchange_n(&a->value, &oldval, newval, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) ? SDL_TRUE : SDL_FALSE;
}
int SDL_AtomicSet(SDL_atomic_t *a, int v) { return __atomic_exchange_n(&a->value, v, __ATOMIC_SEQ_CST); }
int SDL_AtomicGet(SDL_atomic_t *a) { return __atomic_load_n(&a->value, __ATOMIC_SEQ_CST); }

/* ---- video: EGL ---- */
struct SDL_Window { int w, h; };
static SDL_Window the_window;
static EGLDisplay dpy = EGL_NO_DISPLAY;
static EGLSurface surf = EGL_NO_SURFACE;
static EGLContext ctx = EGL_NO_CONTEXT;
static int want_depth = 24, want_stencil = 8;

int SDL_GL_SetAttribute(SDL_GLattr attr, int value)
{
	if (attr == SDL_GL_DEPTH_SIZE)
		want_depth = value;
	if (attr == SDL_GL_STENCIL_SIZE)
		want_stencil = value;
	return 0;
}
SDL_Window *SDL_CreateWindow(const char *title, int x, int y, int w, int h, Uint32 flags)
{
	(void)title, (void)x, (void)y, (void)flags;
	the_window.w = w > 0 ? w : 1280, the_window.h = h > 0 ? h : 720;
	return &the_window;
}
SDL_GLContext SDL_GL_CreateContext(SDL_Window *win)
{
	dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	if (!eglInitialize(dpy, 0, 0))
		return set_err("eglInitialize failed"), (SDL_GLContext)0;
	const EGLint attr[] = { EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
							EGL_DEPTH_SIZE, want_depth, EGL_STENCIL_SIZE, want_stencil,
							EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE };
	EGLConfig cfg;
	EGLint n = 0;
	if (!eglChooseConfig(dpy, attr, &cfg, 1, &n) || n < 1)
		return set_err("no EGL config"), (SDL_GLContext)0;
	const EGLint cattr[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE };
	ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, cattr);
	if (ctx == EGL_NO_CONTEXT)
		return set_err("eglCreateContext (ES 3.2) failed"), (SDL_GLContext)0;
	const EGLint pattr[] = { EGL_WIDTH, win ? win->w : 1280, EGL_HEIGHT, win ? win->h : 720, EGL_NONE };
	surf = eglCreatePbufferSurface(dpy, cfg, pattr);
	if (!eglMakeCurrent(dpy, surf, surf, ctx))
		return set_err("eglMakeCurrent failed"), (SDL_GLContext)0;
	ALOG("EGL: OpenGL ES 3.2 context on a %dx%d pbuffer", win ? win->w : 1280, win ? win->h : 720);
	return (SDL_GLContext)ctx;
}
void *SDL_GL_GetProcAddress(const char *proc) { return (void *)eglGetProcAddress(proc); }
int SDL_GL_SetSwapInterval(int interval) { return interval == 0 ? 0 : set_err("no vsync: the headset sets the pace"); }
void SDL_GL_SwapWindow(SDL_Window *win) { (void)win; }	/* nothing on screen: the headset shows xr.c's layers */
void SDL_GL_GetDrawableSize(SDL_Window *win, int *w, int *h)
{
	if (w)
		*w = win ? win->w : 1280;
	if (h)
		*h = win ? win->h : 720;
}
static void fill_mode(SDL_DisplayMode *m)
{
	memset(m, 0, sizeof(*m));
	m->format = SDL_PIXELFORMAT_RGBA8888, m->w = 1920, m->h = 1080, m->refresh_rate = 0;
}
int SDL_GetWindowDisplayIndex(SDL_Window *win) { (void)win; return 0; }
int SDL_GetDesktopDisplayMode(int i, SDL_DisplayMode *m) { (void)i; fill_mode(m); return 0; }
int SDL_GetCurrentDisplayMode(int i, SDL_DisplayMode *m) { (void)i; fill_mode(m); return 0; }
int SDL_GetWindowDisplayMode(SDL_Window *win, SDL_DisplayMode *m) { (void)win; fill_mode(m); return 0; }
int SDL_GetDisplayUsableBounds(int i, SDL_Rect *r) { (void)i; r->x = r->y = 0, r->w = 1920, r->h = 1080; return 0; }
void SDL_SetWindowSize(SDL_Window *win, int w, int h) { (void)win, (void)w, (void)h; }
void SDL_SetWindowPosition(SDL_Window *win, int x, int y) { (void)win, (void)x, (void)y; }
void SDL_SetWindowTitle(SDL_Window *win, const char *t) { (void)win, (void)t; }
int SDL_SetWindowFullscreen(SDL_Window *win, Uint32 f) { (void)win, (void)f; return 0; }
void SDL_MinimizeWindow(SDL_Window *win) { (void)win; }
Uint32 SDL_GetWindowFlags(SDL_Window *win) { (void)win; return SDL_WINDOW_OPENGL; }
int SDL_ShowCursor(int toggle) { (void)toggle; return 0; }
int SDL_OpenURL(const char *url) { (void)url; return -1; }

/* ---- events, keyboard, game controllers: none ---- */
int SDL_PollEvent(SDL_Event *e)
{
	static int quit_sent;
	if (m1_android_quit && !quit_sent)
	{
		quit_sent = 1;
		memset(e, 0, sizeof(*e));
		e->type = SDL_QUIT;
		return 1;
	}
	return 0;
}
void SDL_PumpEvents(void) {}
const Uint8 *SDL_GetKeyboardState(int *numkeys)
{
	static Uint8 keys[SDL_NUM_SCANCODES];
	if (numkeys)
		*numkeys = SDL_NUM_SCANCODES;
	return keys;
}
SDL_Keymod SDL_GetModState(void) { return KMOD_NONE; }
SDL_Scancode SDL_GetScancodeFromName(const char *name) { (void)name; return SDL_SCANCODE_UNKNOWN; }
int SDL_NumJoysticks(void) { return 0; }
SDL_bool SDL_IsGameController(int i) { (void)i; return SDL_FALSE; }
SDL_JoystickID SDL_JoystickGetDeviceInstanceID(int i) { (void)i; return -1; }
SDL_GameController *SDL_GameControllerOpen(int i) { (void)i; return 0; }
void SDL_GameControllerClose(SDL_GameController *g) { (void)g; }
SDL_Joystick *SDL_GameControllerGetJoystick(SDL_GameController *g) { (void)g; return 0; }
SDL_JoystickID SDL_JoystickInstanceID(SDL_Joystick *j) { (void)j; return -1; }
Sint16 SDL_GameControllerGetAxis(SDL_GameController *g, SDL_GameControllerAxis a) { (void)g, (void)a; return 0; }
Uint8 SDL_GameControllerGetButton(SDL_GameController *g, SDL_GameControllerButton b) { (void)g, (void)b; return 0; }

/* ---- message boxes: the log only ---- */
int SDL_ShowSimpleMessageBox(Uint32 flags, const char *title, const char *msg, SDL_Window *w)
{
	(void)flags, (void)w;
	ALOG("message: %s: %s", title, msg);
	return 0;
}
int SDL_ShowMessageBox(const SDL_MessageBoxData *d, int *button)
{
	ALOG("message: %s: %s", d->title, d->message);
	if (button)
		*button = -1;
	return 0;
}

/* ---- audio: SDL's queue on AAudio ----
   The game pushes stereo S16 blocks with SDL_QueueAudio; AAudio's callback takes them from a ring
   (about 3 s). Paused: the callback plays silence and keeps the queue. */
#define RING_BYTES (1u << 19)	/* about 3 s; a power of two, so the counters may wrap */
static unsigned char ring[RING_BYTES];
static volatile Uint32 r_head, r_tail;	/* bytes written / read (wrap with the size) */
static volatile int a_paused = 1;
static AAudioStream *astream;
static int a_frame_bytes = 4;

static aaudio_data_callback_result_t audio_cb(AAudioStream *s, void *user, void *data, int32_t frames)
{
	(void)s, (void)user;
	Uint32 want = (Uint32)frames * (Uint32)a_frame_bytes;
	unsigned char *out = (unsigned char *)data;
	Uint32 have = __atomic_load_n(&r_head, __ATOMIC_ACQUIRE) - r_tail;
	if (a_paused)
		have = 0;
	const Uint32 n = have < want ? have : want;
	for (Uint32 i = 0; i < n; i++)
		out[i] = ring[(r_tail + i) % RING_BYTES];
	__atomic_store_n(&r_tail, r_tail + n, __ATOMIC_RELEASE);
	if (n < want)
		memset(out + n, 0, want - n);
	return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static int a_channels = 2, a_freq = 44100;
static aaudio_result_t audio_open(void)
{
	AAudioStreamBuilder *b;
	aaudio_result_t r = AAudio_createStreamBuilder(&b);
	if (r != AAUDIO_OK)
		return r;
	AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
	AAudioStreamBuilder_setChannelCount(b, a_channels);
	AAudioStreamBuilder_setSampleRate(b, a_freq);
	AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
	AAudioStreamBuilder_setDataCallback(b, audio_cb, 0);
	r = AAudioStreamBuilder_openStream(b, &astream);
	AAudioStreamBuilder_delete(b);
	return r;
}
/* the headset sleeps (xr.c): the stream stops, and is made anew afterwards (the system may have
   taken the old one away meanwhile) */
void m1_android_audio(int on)
{
	if (!astream && !on)
		return;
	if (!on)
	{
		AAudioStream_requestStop(astream);
		AAudioStream_close(astream);
		astream = 0;
		return;
	}
	const aaudio_result_t r = audio_open();
	if (r != AAUDIO_OK)
	{
		astream = 0;
		ALOG("AAudio: not opened again: %s", AAudio_convertResultToText(r));
		return;
	}
	AAudioStream_requestStart(astream);
}
SDL_AudioDeviceID SDL_OpenAudioDevice(const char *device, int iscapture, const SDL_AudioSpec *want, SDL_AudioSpec *have, int allowed)
{
	(void)device, (void)iscapture, (void)allowed;
	if (want->channels)
		a_channels = want->channels;
	if (want->freq)
		a_freq = want->freq;
	const aaudio_result_t r = audio_open();
	if (r != AAUDIO_OK)
		return set_err(AAudio_convertResultToText(r)), 0;
	a_frame_bytes = 2 * AAudioStream_getChannelCount(astream);
	if (have)
	{
		*have = *want;
		have->freq = AAudioStream_getSampleRate(astream);
		have->channels = (Uint8)AAudioStream_getChannelCount(astream);
		have->format = AUDIO_S16SYS;
	}
	AAudioStream_requestStart(astream);
	ALOG("AAudio: %d Hz, %d channels, burst %d frames", AAudioStream_getSampleRate(astream),
		 AAudioStream_getChannelCount(astream), AAudioStream_getFramesPerBurst(astream));
	return 1;
}
const char *SDL_GetCurrentAudioDriver(void) { return "aaudio"; }
void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause) { (void)dev; a_paused = pause; }
Uint32 SDL_GetQueuedAudioSize(SDL_AudioDeviceID dev)
{
	(void)dev;
	return __atomic_load_n(&r_head, __ATOMIC_ACQUIRE) - __atomic_load_n(&r_tail, __ATOMIC_ACQUIRE);
}
int SDL_QueueAudio(SDL_AudioDeviceID dev, const void *data, Uint32 len)
{
	(void)dev;
	const unsigned char *p = (const unsigned char *)data;
	const Uint32 room = RING_BYTES - SDL_GetQueuedAudioSize(1);
	if (len > room)
		len = room - room % 4;	/* full: the rest is dropped */
	for (Uint32 i = 0; i < len; i++)
		ring[(r_head + i) % RING_BYTES] = p[i];
	__atomic_store_n(&r_head, r_head + len, __ATOMIC_RELEASE);
	return 0;
}
#endif
