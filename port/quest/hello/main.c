/* Hello headset: the smallest Quest 3 OpenXR app. A spinning coloured cube 1.5 m ahead of where
   the head starts, on a dark blue background. Proves the toolchain (NDK, OpenXR loader, EGL/GLES,
   APK signing, install) before the game is ported. Log: adb logcat -s hello_xr */
#include <android/log.h>
#include <android_native_app_glue.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <jni.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "hello_xr", __VA_ARGS__)
#define CHK(x) do { XrResult r_ = (x); if (XR_FAILED(r_)) { LOG("FAILED %s: %d", #x, (int)r_); return 0; } } while (0)

typedef struct
{
	XrSwapchain sc;
	int w, h, n;
	XrSwapchainImageOpenGLESKHR img[8];
	GLuint fbo, depth;
} Eye;

static struct
{
	struct android_app *app;
	int resumed, quit;
	EGLDisplay dpy;
	EGLConfig cfg;
	EGLContext ctx;
	EGLSurface surf;
	XrInstance inst;
	XrSystemId sys;
	XrSession sess;
	XrSpace space;
	XrSessionState state;
	int running;
	Eye eye[2];
	GLuint prog, vao, vbo;
	GLint u_mvp;
} g;

static void on_cmd(struct android_app *app, int32_t cmd)
{
	(void)app;
	if (cmd == APP_CMD_RESUME) g.resumed = 1;
	if (cmd == APP_CMD_PAUSE) g.resumed = 0;
	if (cmd == APP_CMD_DESTROY) g.quit = 1;
}

/* ---- small column-major matrix helpers ---- */
static void m_mul(float *o, const float *a, const float *b)
{
	float r[16];
	for (int c = 0; c < 4; c++)
		for (int i = 0; i < 4; i++)
			r[c * 4 + i] = a[i] * b[c * 4] + a[4 + i] * b[c * 4 + 1] + a[8 + i] * b[c * 4 + 2] + a[12 + i] * b[c * 4 + 3];
	memcpy(o, r, sizeof(r));
}
static void m_proj(float *m, XrFovf f, float n, float fa)
{
	const float l = tanf(f.angleLeft), r = tanf(f.angleRight), d = tanf(f.angleDown), u = tanf(f.angleUp);
	memset(m, 0, 64);
	m[0] = 2 / (r - l), m[8] = (r + l) / (r - l);
	m[5] = 2 / (u - d), m[9] = (u + d) / (u - d);
	m[10] = -(fa + n) / (fa - n), m[14] = -2 * fa * n / (fa - n), m[11] = -1;
}
static void m_rot(float *m, XrQuaternionf q)	/* rotation of a unit quaternion */
{
	const float x = q.x, y = q.y, z = q.z, w = q.w;
	memset(m, 0, 64);
	m[0] = 1 - 2 * (y * y + z * z), m[1] = 2 * (x * y + z * w), m[2] = 2 * (x * z - y * w);
	m[4] = 2 * (x * y - z * w), m[5] = 1 - 2 * (x * x + z * z), m[6] = 2 * (y * z + x * w);
	m[8] = 2 * (x * z + y * w), m[9] = 2 * (y * z - x * w), m[10] = 1 - 2 * (x * x + y * y);
	m[15] = 1;
}
static void m_view(float *m, XrPosef p)	/* inverse of the eye pose */
{
	float r[16];
	m_rot(r, p.orientation);
	memset(m, 0, 64);
	for (int i = 0; i < 3; i++)
		for (int j = 0; j < 3; j++)
			m[j * 4 + i] = r[i * 4 + j];	/* transpose */
	const float t[3] = { p.position.x, p.position.y, p.position.z };
	for (int i = 0; i < 3; i++)
		m[12 + i] = -(m[i] * t[0] + m[4 + i] * t[1] + m[8 + i] * t[2]);
	m[15] = 1;
}

/* ---- GL ---- */
static GLuint shader(GLenum type, const char *src)
{
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, 0);
	glCompileShader(s);
	GLint ok;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok)
	{
		char b[512];
		glGetShaderInfoLog(s, sizeof(b), 0, b);
		LOG("shader: %s", b);
	}
	return s;
}
static void gl_init(void)
{
	const char *vs = "#version 300 es\nlayout(location=0) in vec3 p; layout(location=1) in vec3 c; uniform mat4 mvp; out vec3 vc;\n"
					 "void main(){ vc = c; gl_Position = mvp * vec4(p, 1.0); }\n";
	const char *fs = "#version 300 es\nprecision mediump float; in vec3 vc; out vec4 o; void main(){ o = vec4(vc, 1.0); }\n";
	g.prog = glCreateProgram();
	glAttachShader(g.prog, shader(GL_VERTEX_SHADER, vs));
	glAttachShader(g.prog, shader(GL_FRAGMENT_SHADER, fs));
	glLinkProgram(g.prog);
	g.u_mvp = glGetUniformLocation(g.prog, "mvp");
	/* a 30 cm cube, one colour per face */
	static const float face_col[6][3] = { { 1, .2f, .2f }, { .2f, 1, .2f }, { .2f, .4f, 1 }, { 1, 1, .2f }, { 1, .2f, 1 }, { .2f, 1, 1 } };
	float v[36 * 6];
	int k = 0;
	for (int f = 0; f < 6; f++)
	{
		const int ax = f / 2, s = f % 2 ? 1 : -1, a1 = (ax + 1) % 3, a2 = (ax + 2) % 3;
		static const int tri[6][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };
		for (int t = 0; t < 6; t++)
		{
			float p[3];
			p[ax] = 0.15f * s, p[a1] = 0.15f * tri[t][0], p[a2] = 0.15f * tri[t][1];
			for (int j = 0; j < 3; j++) v[k++] = p[j];
			for (int j = 0; j < 3; j++) v[k++] = face_col[f][j];
		}
	}
	glGenVertexArrays(1, &g.vao);
	glBindVertexArray(g.vao);
	glGenBuffers(1, &g.vbo);
	glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, (void *)0);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 24, (void *)12);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
}

static int egl_init(void)
{
	g.dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	eglInitialize(g.dpy, 0, 0);
	const EGLint attr[] = { EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 0,
							EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE };
	EGLint n = 0;
	if (!eglChooseConfig(g.dpy, attr, &g.cfg, 1, &n) || n < 1)
	{
		LOG("no EGL config");
		return 0;
	}
	const EGLint cattr[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
	g.ctx = eglCreateContext(g.dpy, g.cfg, EGL_NO_CONTEXT, cattr);
	const EGLint pattr[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
	g.surf = eglCreatePbufferSurface(g.dpy, g.cfg, pattr);
	if (!eglMakeCurrent(g.dpy, g.surf, g.surf, g.ctx))
	{
		LOG("eglMakeCurrent failed");
		return 0;
	}
	LOG("GL: %s / %s", glGetString(GL_RENDERER), glGetString(GL_VERSION));
	return 1;
}

static int xr_init(void)
{
	PFN_xrInitializeLoaderKHR init = 0;
	xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", (PFN_xrVoidFunction *)&init);
	if (init)
	{
		XrLoaderInitInfoAndroidKHR li = { XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR };
		li.applicationVM = g.app->activity->vm, li.applicationContext = g.app->activity->clazz;
		CHK(init((XrLoaderInitInfoBaseHeaderKHR *)&li));
	}
	const char *ext[] = { XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME };
	XrInstanceCreateInfoAndroidKHR ai = { XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR };
	ai.applicationVM = g.app->activity->vm, ai.applicationActivity = g.app->activity->clazz;
	XrInstanceCreateInfo ci = { XR_TYPE_INSTANCE_CREATE_INFO };
	ci.next = &ai;
	strcpy(ci.applicationInfo.applicationName, "SC Hello Headset");
	ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 34);
	ci.enabledExtensionCount = 2, ci.enabledExtensionNames = ext;
	CHK(xrCreateInstance(&ci, &g.inst));
	XrInstanceProperties ip = { XR_TYPE_INSTANCE_PROPERTIES };
	xrGetInstanceProperties(g.inst, &ip);
	LOG("runtime: %s %u.%u.%u", ip.runtimeName, XR_VERSION_MAJOR(ip.runtimeVersion), XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion));
	XrSystemGetInfo si = { XR_TYPE_SYSTEM_GET_INFO };
	si.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
	CHK(xrGetSystem(g.inst, &si, &g.sys));
	PFN_xrGetOpenGLESGraphicsRequirementsKHR req = 0;
	xrGetInstanceProcAddr(g.inst, "xrGetOpenGLESGraphicsRequirementsKHR", (PFN_xrVoidFunction *)&req);
	XrGraphicsRequirementsOpenGLESKHR gr = { XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR };
	CHK(req(g.inst, g.sys, &gr));
	if (!egl_init())
		return 0;
	XrGraphicsBindingOpenGLESAndroidKHR gb = { XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR };
	gb.display = g.dpy, gb.config = g.cfg, gb.context = g.ctx;
	XrSessionCreateInfo sc = { XR_TYPE_SESSION_CREATE_INFO };
	sc.next = &gb, sc.systemId = g.sys;
	CHK(xrCreateSession(g.inst, &sc, &g.sess));
	XrReferenceSpaceCreateInfo rs = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
	rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL, rs.poseInReferenceSpace.orientation.w = 1;
	CHK(xrCreateReferenceSpace(g.sess, &rs, &g.space));
	/* swapchains: one per eye, sRGB if offered */
	XrViewConfigurationView vv[2] = { { XR_TYPE_VIEW_CONFIGURATION_VIEW }, { XR_TYPE_VIEW_CONFIGURATION_VIEW } };
	uint32_t nv = 0;
	CHK(xrEnumerateViewConfigurationViews(g.inst, g.sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &nv, vv));
	int64_t fmt = GL_RGBA8;
	uint32_t nf = 0;
	CHK(xrEnumerateSwapchainFormats(g.sess, 0, &nf, 0));	/* count first, then the list */
	int64_t *fmts = calloc(nf, sizeof(int64_t));
	CHK(xrEnumerateSwapchainFormats(g.sess, nf, &nf, fmts));
	for (uint32_t i = 0; i < nf; i++)
		if (fmts[i] == GL_SRGB8_ALPHA8)
			fmt = GL_SRGB8_ALPHA8;
	free(fmts);
	for (int e = 0; e < 2; e++)
	{
		Eye *E = &g.eye[e];
		XrSwapchainCreateInfo ci2 = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
		ci2.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
		ci2.format = fmt, ci2.sampleCount = 1, ci2.faceCount = 1, ci2.arraySize = 1, ci2.mipCount = 1;
		ci2.width = E->w = (int)vv[e].recommendedImageRectWidth, ci2.height = E->h = (int)vv[e].recommendedImageRectHeight;
		CHK(xrCreateSwapchain(g.sess, &ci2, &E->sc));
		uint32_t ni = 0;
		for (int i = 0; i < 8; i++)
			E->img[i].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
		CHK(xrEnumerateSwapchainImages(E->sc, 8, &ni, (XrSwapchainImageBaseHeader *)E->img));
		E->n = (int)ni;
		glGenFramebuffers(1, &E->fbo);
		glGenRenderbuffers(1, &E->depth);
		glBindRenderbuffer(GL_RENDERBUFFER, E->depth);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, E->w, E->h);
	}
	LOG("eyes %dx%d, format 0x%llx, %d images", g.eye[0].w, g.eye[0].h, (long long)fmt, g.eye[0].n);
	gl_init();
	return 1;
}

static void poll_events(void)
{
	XrEventDataBuffer ev = { XR_TYPE_EVENT_DATA_BUFFER };
	while (xrPollEvent(g.inst, &ev) == XR_SUCCESS)
	{
		if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
		{
			const XrEventDataSessionStateChanged *s = (const XrEventDataSessionStateChanged *)&ev;
			g.state = s->state;
			LOG("session state %d", (int)g.state);
			if (g.state == XR_SESSION_STATE_READY)
			{
				XrSessionBeginInfo bi = { XR_TYPE_SESSION_BEGIN_INFO };
				bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
				g.running = XR_SUCCEEDED(xrBeginSession(g.sess, &bi));
			}
			else if (g.state == XR_SESSION_STATE_STOPPING)
				xrEndSession(g.sess), g.running = 0;
			else if (g.state == XR_SESSION_STATE_EXITING || g.state == XR_SESSION_STATE_LOSS_PENDING)
				g.quit = 1;
		}
		else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
			g.quit = 1;
		ev.type = XR_TYPE_EVENT_DATA_BUFFER;
	}
}

static void frame(void)
{
	XrFrameState fs = { XR_TYPE_FRAME_STATE };
	if (XR_FAILED(xrWaitFrame(g.sess, 0, &fs)))
		return;
	xrBeginFrame(g.sess, 0);
	XrCompositionLayerProjectionView pv[2] = { { XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW }, { XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW } };
	XrCompositionLayerProjection layer = { XR_TYPE_COMPOSITION_LAYER_PROJECTION };
	const XrCompositionLayerBaseHeader *layers[1] = { (XrCompositionLayerBaseHeader *)&layer };
	uint32_t nl = 0;
	if (fs.shouldRender)
	{
		XrView views[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
		XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO };
		li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, li.displayTime = fs.predictedDisplayTime, li.space = g.space;
		XrViewState vs = { XR_TYPE_VIEW_STATE };
		uint32_t n = 0;
		xrLocateViews(g.sess, &li, &vs, 2, &n, views);
		const float t = (float)(fs.predictedDisplayTime % 100000000000LL) * 1e-9f;
		float model[16], ry[16], rx[16];
		const XrQuaternionf qy = { 0, sinf(t * 0.5f), 0, cosf(t * 0.5f) }, qx = { sinf(t * 0.3f), 0, 0, cosf(t * 0.3f) };
		m_rot(ry, qy), m_rot(rx, qx);
		m_mul(model, ry, rx);
		model[12] = 0, model[13] = 0, model[14] = -1.5f;	/* 1.5 m ahead of the start position */
		for (int e = 0; e < 2 && n == 2; e++)
		{
			Eye *E = &g.eye[e];
			uint32_t idx;
			XrSwapchainImageAcquireInfo ai = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
			xrAcquireSwapchainImage(E->sc, &ai, &idx);
			XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
			wi.timeout = XR_INFINITE_DURATION;
			xrWaitSwapchainImage(E->sc, &wi);
			glBindFramebuffer(GL_FRAMEBUFFER, E->fbo);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, E->img[idx].image, 0);
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, E->depth);
			glViewport(0, 0, E->w, E->h);
			glClearColor(0.02f, 0.03f, 0.12f, 1);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glEnable(GL_DEPTH_TEST);
			float P[16], V[16], M[16];
			m_proj(P, views[e].fov, 0.05f, 100);
			m_view(V, views[e].pose);
			m_mul(M, V, model);
			m_mul(M, P, M);
			glUseProgram(g.prog);
			glUniformMatrix4fv(g.u_mvp, 1, GL_FALSE, M);
			glBindVertexArray(g.vao);
			glDrawArrays(GL_TRIANGLES, 0, 36);
			glBindFramebuffer(GL_FRAMEBUFFER, 0);
			XrSwapchainImageReleaseInfo ri = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
			xrReleaseSwapchainImage(E->sc, &ri);
			pv[e].pose = views[e].pose, pv[e].fov = views[e].fov;
			pv[e].subImage.swapchain = E->sc;
			pv[e].subImage.imageRect.extent.width = E->w, pv[e].subImage.imageRect.extent.height = E->h;
		}
		layer.space = g.space, layer.viewCount = 2, layer.views = pv;
		nl = n == 2;
	}
	XrFrameEndInfo ei = { XR_TYPE_FRAME_END_INFO };
	ei.displayTime = fs.predictedDisplayTime, ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
	ei.layerCount = nl, ei.layers = layers;
	xrEndFrame(g.sess, &ei);
}

void android_main(struct android_app *app)
{
	memset(&g, 0, sizeof(g));
	g.app = app;
	app->onAppCmd = on_cmd;
	LOG("start");
	if (!xr_init())
	{
		LOG("init failed");
		ANativeActivity_finish(app->activity);
	}
	static int frames;
	while (!app->destroyRequested)
	{
		int events;
		struct android_poll_source *src;
		/* block only while nothing runs */
		while (ALooper_pollOnce(!g.quit && (g.running || g.resumed) ? 0 : -1, 0, &events, (void **)&src) >= 0)
			if (src)
				src->process(app, src);
		if (g.quit || !g.inst)
		{
			if (!app->destroyRequested)
				ANativeActivity_finish(app->activity);
			if (app->destroyRequested)
				break;
			continue;
		}
		poll_events();
		if (g.running)
		{
			frame();
			if (++frames % 600 == 0)
				LOG("%d frames", frames);
		}
	}
	LOG("exit");
	if (g.sess) xrDestroySession(g.sess);
	if (g.inst) xrDestroyInstance(g.inst);
}
