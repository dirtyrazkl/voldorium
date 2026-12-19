/* Window, input and drawing of the TA display lists (SDL2 + OpenGL 3.3).
 *
 * Each STARTRENDER draws one TA context: background colour, then the opaque list,
 * punch-through (alpha test against PT_ALPHA_REF) and translucent lists in that order.
 * Vertices are in screen space (640x480) with z = 1/w. Like the PowerVR they are rasterized
 * in screen space (gl_Position.w = 1): 1/w and attribute/w are interpolated linearly and
 * divided per pixel, and depth = 1/(1 + 1/w) keeps "larger 1/w is nearer", so PowerVR depth
 * compare modes map to the inverse GL ones. This matters for vertices behind the camera,
 * which the game's projector (0x8C03A9CC) sends as (X * 1e30, Y * 1e30, 1/w = 1e30): the
 * PowerVR draws those polygons out to the screen edge, homogeneous GL clipping would not.
 * ISP word: 31-29 depth compare, 26 Z write disable. TSP word: 31-29 / 28-26 source and
 * destination blend, 20 use vertex alpha, 19 ignore texture alpha, 18/17 flip U/V,
 * 16/15 clamp U/V, 14-13 filter, 7-6 texture instruction (decal, modulate, decal alpha,
 * modulate alpha). Modifier volumes and fog are not drawn yet; translucent polygons are
 * drawn in submission order (no per-pixel sort).
 *
 * M1_HEADLESS=1: no window. M1_SHOTS="n,n,...": save render n as build/m1/shot_n.ppm.
 * Keys: arrows = D-pad, Z = A, X = B, A = X, S = Y, Enter = Start; a game controller works too.
 */
#include "m1.h"
#include "ta.h"
#include <SDL2/SDL.h>
#include "xr.h"
#ifdef _WIN32
/* Windows' opengl32 exports GL 1.1 only: the newer functions are loaded after the context is
   created (gl_load) and reached through these pointers */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#define GL_FUNCS(X) \
	X(PFNGLACTIVETEXTUREPROC, glActiveTexture) \
	X(PFNGLATTACHSHADERPROC, glAttachShader) \
	X(PFNGLBINDBUFFERPROC, glBindBuffer) \
	X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
	X(PFNGLBINDRENDERBUFFERPROC, glBindRenderbuffer) \
	X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray) \
	X(PFNGLBUFFERDATAPROC, glBufferData) \
	X(PFNGLCOMPILESHADERPROC, glCompileShader) \
	X(PFNGLCREATEPROGRAMPROC, glCreateProgram) \
	X(PFNGLCREATESHADERPROC, glCreateShader) \
	X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
	X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, glFramebufferRenderbuffer) \
	X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) \
	X(PFNGLGENBUFFERSPROC, glGenBuffers) \
	X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) \
	X(PFNGLGENERATEMIPMAPPROC, glGenerateMipmap) \
	X(PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC, glRenderbufferStorageMultisample) \
	X(PFNGLBLITFRAMEBUFFERPROC, glBlitFramebuffer) \
	X(PFNGLGENRENDERBUFFERSPROC, glGenRenderbuffers) \
	X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays) \
	X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) \
	X(PFNGLGETSHADERIVPROC, glGetShaderiv) \
	X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) \
	X(PFNGLLINKPROGRAMPROC, glLinkProgram) \
	X(PFNGLRENDERBUFFERSTORAGEPROC, glRenderbufferStorage) \
	X(PFNGLSHADERSOURCEPROC, glShaderSource) \
	X(PFNGLUNIFORM1FPROC, glUniform1f) \
	X(PFNGLUNIFORM1IPROC, glUniform1i) \
	X(PFNGLUNIFORM2IPROC, glUniform2i) \
	X(PFNGLUNIFORM2FPROC, glUniform2f) \
	X(PFNGLUNIFORM3FPROC, glUniform3f) \
	X(PFNGLBUFFERSUBDATAPROC, glBufferSubData) \
	X(PFNGLUNIFORM4FPROC, glUniform4f) \
	X(PFNGLUSEPROGRAMPROC, glUseProgram) \
	X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer)
#define X(T, n) static T p_##n;
GL_FUNCS(X)
#undef X
#define glActiveTexture p_glActiveTexture
#define glAttachShader p_glAttachShader
#define glBindBuffer p_glBindBuffer
#define glBindFramebuffer p_glBindFramebuffer
#define glBindRenderbuffer p_glBindRenderbuffer
#define glBindVertexArray p_glBindVertexArray
#define glBufferData p_glBufferData
#define glCompileShader p_glCompileShader
#define glCreateProgram p_glCreateProgram
#define glCreateShader p_glCreateShader
#define glEnableVertexAttribArray p_glEnableVertexAttribArray
#define glFramebufferRenderbuffer p_glFramebufferRenderbuffer
#define glFramebufferTexture2D p_glFramebufferTexture2D
#define glGenBuffers p_glGenBuffers
#define glGenFramebuffers p_glGenFramebuffers
#define glGenRenderbuffers p_glGenRenderbuffers
#define glGenVertexArrays p_glGenVertexArrays
#define glGetShaderInfoLog p_glGetShaderInfoLog
#define glGetShaderiv p_glGetShaderiv
#define glGetUniformLocation p_glGetUniformLocation
#define glLinkProgram p_glLinkProgram
#define glRenderbufferStorage p_glRenderbufferStorage
#define glShaderSource p_glShaderSource
#define glUniform1f p_glUniform1f
#define glUniform1i p_glUniform1i
#define glUniform2i p_glUniform2i
#define glUniform2f p_glUniform2f
#define glUniform3f p_glUniform3f
#define glUniform4f p_glUniform4f
#define glBufferSubData p_glBufferSubData
#define glUseProgram p_glUseProgram
#define glVertexAttribPointer p_glVertexAttribPointer
#define glGenerateMipmap p_glGenerateMipmap
#define glRenderbufferStorageMultisample p_glRenderbufferStorageMultisample
#define glBlitFramebuffer p_glBlitFramebuffer
static int gl_load(void)
{
#define X(T, n) if (!(p_##n = (T)SDL_GL_GetProcAddress(#n))) { fprintf(stderr, "GL: no %s\n", #n); return 0; }
	GL_FUNCS(X)
#undef X
	return 1;
}
#else
#include <stdlib.h>
#include "glport.h"
static int gl_load(void) { return 1; }
#endif
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <spawn.h>
extern char **environ;
#endif

u32 hw_reg(u32 addr);
unsigned tex_get(u32 tcw, u32 tsp);
unsigned tex_get_rep(u32 tcw, u32 tsp, const float *uv);
static const TaVert *sf_v;	/* the vertices of the polygons state_for is given, 0: unknown */
static const TaCtx *sf_ctx;	/* their frame (VR backdrop layers) */
struct TaCtx;
static int xr3d_water_wall(const TaCtx *c, const TaPoly *p);
static int xr3d_bc40_world(const TaCtx *c, const TaPoly *p);
unsigned tex_get_hi(u32 tcw, u32 tsp, int *scale, int *edge, int text, int pictures);
void tex_hi_reset(void);

static SDL_Window *win;
static SDL_GLContext glc;
static SDL_GameController *pads[2];	/* player 1 (with the keyboard), player 2 */
static int enabled = -1;
static GLuint prog, vao, vbo;
/* the main program's uniform locations; the multiview eye pass (Quest) swaps in its own program and
   locations (prog, UL) for the pass */
typedef struct
{
	GLint tex, mode, flags, alpha_ref, target, xmap, umap, xoff, fog, fog_col, ymap, xzoom;
	GLint fog_col_ram, fog_density, fog_tab;
	GLint xr3d, xr_mvp, xr_proj;	/* VR eye pass (xr3d_pass) */
} ULocs;
static ULocs UL;
#define u_tex UL.tex
#define u_mode UL.mode
#define u_flags UL.flags
#define u_alpha_ref UL.alpha_ref
#define u_target UL.target
#define u_xmap UL.xmap
#define u_umap UL.umap
#define u_xoff UL.xoff
#define u_fog UL.fog
#define u_fog_col UL.fog_col
#define u_ymap UL.ymap
#define u_xzoom UL.xzoom
#define u_fog_col_ram UL.fog_col_ram
#define u_fog_density UL.fog_density
#define u_fog_tab UL.fog_tab
#define u_xr3d UL.xr3d
#define u_xr_mvp UL.xr_mvp
#define u_xr_proj UL.xr_proj
static int xr3d_on;
static int xr3d_hide_stage;
static int xr3d_room;	/* VR ROOM (xr.c xr_room_active): fighters and weapons only */
static int xr3d_hud;	/* drawing the HUD picture: the game's 2D layer only (xr3d_hud_draw) */
#define XR3D_ROOMFLOOR_OWNER 0x00f1004fu
#define XR3D_ROOMSTAGE_OWNER 0x00f10057u	/* VR ROOM: the arena's floor shown (xr3d_room_stage_add) */
static float xr3d_surf_h;	/* the lava/water fill's height (stage y), set by xr3d_fill_add */
static u32 xr3d_surf_stage = ~0u;	/* its stage, ~0 = none */
static void xr3d_to_stage(const TaVert *t, float o[3]);
#define XR3D_FILL_OWNER 0x00f111edu	/* the lava/water hole fill (xr3d_fill_add) */	/* VR ROOM: the invisible floor the shadows fall on */
static int xr3d_only_drawer = -1;	/* preview: draw only polygons of this stage drawer (0 = not stage) */
static u32 xr3d_only_owner = ~0u;	/* preview: draw only polygons of this owner (TaPoly.owner) */	/* MR: leave out what the stage renderer drew (fighters stay) */	/* draw_lists is drawing an eye: 3D polygons only, no screen-space extras */
static GLuint fog_tex;
/* the picture's shape (width / height, 4:3 to 16:9) and its zoom: the game is simulated and drawn for
   16:9 (Hor+, the same for every player, also online); a narrower picture shows its middle */
static float view_aspect = 16.0f / 9, view_zoom = 1;
static int player_shot;	/* F12 pressed: a screenshot after the next frame (player_screenshot) */
/* viewport of the current target, for user tile clip scissors */
static int vp_x, vp_y, vp_w, vp_h, tgt_w = 640, tgt_h = 480;
static u32 buttons, buttons_b;	/* window input: player 1 (keyboard, first controller), player 2 */
static u64 rendered;
static u32 shots[64];
static int nshots;

static const char *vs_src =
	M1_GLSL_VERSION
	"layout(location = 0) in vec3 pos;\n"
	"layout(location = 1) in vec2 uv;\n"
	"layout(location = 2) in vec4 col_in;\n"
	"layout(location = 3) in vec4 ofs_in;\n"
	"#define col (col_in" M1_COL_SWIZZLE ")\n"
	"#define ofs (ofs_in" M1_COL_SWIZZLE ")\n"
	"noperspective out vec3 v_uvw; noperspective out vec4 v_col; noperspective out vec4 v_ofs;\n"
	"noperspective out float v_bad; // > 0 inside a triangle with a non-finite vertex\n"
	"noperspective out float v_giw; // the game's 1/w (times the interpolation 1/w, as v_uvw)\n"
	"// VR eye pass: plain attributes, interpolated by GL with perspective, so a triangle that\n"
	"// reaches behind the eye is clipped by GL instead of dropped (holes around the player)\n"
	"out vec2 s_uv; out vec4 s_col; out vec4 s_ofs; out float s_giw;\n"
	"uniform int xr3d;     // 1: VR eye pass, the vertex rebuilt in 3D (xr.c, M1_XR3D)\n"
	"uniform mat4 xr_mvp;  // game camera space (GL handed, game units) -> eye clip space\n"
	"uniform vec4 xr_proj; // the game's projection: centre x, y, focal x, y (pixels)\n"
	"uniform vec2 target;  // render target size: 640x480 screen, or a texture\n"
	"uniform vec2 xmap;    // widescreen: x' = xmap.x + (x - xmap.x) * xmap.y\n"
	"uniform vec2 umap;    // texture u' = umap.x + (u - umap.x) * umap.y\n"
	"uniform float xoff;   // added after the x mapping (copies of tiled layers)\n"
	"uniform vec2 ymap;	// y' = ymap.x + (y - ymap.x) * ymap.y (blur fill only)\n"
	"uniform float xzoom;  // the picture's shape: 16:9 is 1, narrower shapes show less of the sides\n"
	"void main() {\n"
	"  v_bad = any(isinf(pos)) || any(isnan(pos)) ? 1.0 : 0.0;\n"
	"  float iw = clamp(pos.z, 1e-7, 1e30);\n"
	"  if (xr3d == 0 && (pos.z < 0.0 || 1.0 / pos.z < 0.0)) v_bad = 1.0;  // behind the game camera (VR only): not in the flat picture\n"
	"  vec2 p = clamp(pos.xy, vec2(-1e30), vec2(1e30));\n"
	"  float x = xmap.x + (p.x - xmap.x) * xmap.y + xoff;\n"
	"  x = target.x * 0.5 + (x - target.x * 0.5) * xzoom;\n"
	"  float y = ymap.x + (p.y - ymap.x) * ymap.y;\n"
	"  gl_Position = vec4(x * 2.0 / target.x - 1.0, 1.0 - y * 2.0 / target.y, 0.0, 1.0);\n"
	"  float e = iw;  // the 1/w the attributes are interpolated with\n"
	"  if (xr3d != 0) {\n"
	"    // screen x, y and 1/w back to the camera's 3D space: Z = w, X = (x - cx) * Z / fx\n"
	"    if (abs(pos.z) <= 1e-7 || abs(pos.z) >= 1e20) v_bad = 1.0;\n"
	"    float Z = 1.0 / pos.z;  // negative: behind the game camera (m1.c vr_mesh_behind)\n"
	"    vec3 V = vec3((p.x - xr_proj.x) * Z / xr_proj.z, -(p.y - xr_proj.y) * Z / xr_proj.w, -Z);\n"
	"    gl_Position = xr_mvp * vec4(V, 1.0);\n"
	"    e = 1.0 / max(gl_Position.w, 1e-4);\n"
	"  }\n"
	"  v_uvw = vec3(vec2(umap.x + (uv.x - umap.x) * umap.y, uv.y) * e, e);\n"
	"  v_col = col * e; v_ofs = ofs * e; v_giw = (xr3d != 0 ? abs(pos.z) : iw) * e;  // fog: distance on either side of the game camera\n"
	"  s_uv = vec2(umap.x + (uv.x - umap.x) * umap.y, uv.y); s_col = col; s_ofs = ofs; s_giw = 1.0 / max(abs(pos.z), 1e-20);  // the game depth (linear in 3D, so GL interpolates it right)\n"
	"}\n";

static const char *fs_src =
	M1_GLSL_VERSION
	"noperspective in vec3 v_uvw; noperspective in vec4 v_col; noperspective in vec4 v_ofs;\n"
	"noperspective in float v_bad;\n"
	"noperspective in float v_giw;\n"
	"in vec2 s_uv; in vec4 s_col; in vec4 s_ofs; in float s_giw;\n"
	"uniform int xr3d;\n"
	"uniform sampler2D tex;\n"
	"uniform int mode;      // texture instruction, -1 = no texture\n"
	"uniform int flags;     // 1 use alpha, 2 ignore texture alpha, 4 offset colour, 8 cut-out edge,\n"
	"                       // 16 the edge as coverage (punch-through with MSAA)\n"
	"uniform float alpha_ref; // PT_ALPHA_REF (0-255), < 0: no alpha test\n"
	"uniform int fog;       // TSP fog mode: 1 = per vertex (offset alpha)\n"
	"uniform vec3 fog_col;  // FOG_COL_VERT\n"
	"uniform vec3 fog_col_ram; // FOG_COL_RAM (table fog)\n"
	"uniform float fog_density; // FOG_DENSITY as a number\n"
	"uniform sampler2D fog_tab; // FOG_TABLE: 128 x 2 (row 0 the low bytes, row 1 the high bytes)\n"
	"// table fog (as the PowerVR, and Flycast): the index is a log scale of 1/w * FOG_DENSITY,\n"
	"// 16 entries per power of two, interpolated between an entry's high and low byte\n"
	"float fog_table(float iw) {\n"
	"  float z = clamp(iw * fog_density, 1.0, 255.9999);\n"
	"  float e = floor(log2(z));\n"
	"  float m = z * 16.0 / exp2(e) - 16.0;\n"
	"  float i = floor(m) + e * 16.0 + 0.5;\n"
	"  return texture(fog_tab, vec2(i / 128.0, 0.75 - (m - floor(m)) / 2.0)).r;\n"
	"}\n"
	"out vec4 frag;\n"
	"void main() {\n"
	"  if (v_bad > 0.0) discard;  // the PowerVR cannot set such a triangle up and drops it\n"
	"  float w = 1.0 / v_uvw.z;\n"
	"  float giw = v_giw * w;  // the game's 1/w here (fog)\n"
	"  vec2 v_uv = v_uvw.xy * w;\n"
	"  vec4 ofs = v_ofs * w;\n"
	"  gl_FragDepth = 1.0 / (1.0 + v_uvw.z);\n"
	"  vec4 c = v_col * w;\n"
	"  if (xr3d != 0) { giw = 1.0 / max(s_giw, 1e-20); v_uv = s_uv; ofs = s_ofs; c = s_col; gl_FragDepth = gl_FragCoord.z; }\n"
	"  if ((flags & 1) == 0) c.a = 1.0;\n"
	"  float edge = 1.0;\n"
	"  if (mode >= 0) {\n"
	"    vec4 t = texture(tex, v_uv);\n"
	"    if ((flags & 2) != 0) t.a = 1.0;\n"
	"    // an enlarged cut-out (tex.c hi_edge): the edge where its smooth alpha crosses one half,\n"
	"    // one screen pixel wide; punch-through tests the rest and keeps the edge apart\n"
	"    if ((flags & 8) != 0) {\n"
	"      edge = clamp((t.a - 0.5) / max(fwidth(t.a), 1.0 / 255.0) + 0.5, 0.0, 1.0);\n"
	"      t.a = alpha_ref >= 0.0 ? 1.0 : edge;\n"
	"    }\n"
	"    if (mode == 0) c = vec4(t.rgb, t.a);\n"
	"    else if (mode == 1) c = vec4(t.rgb * c.rgb, t.a);\n"
	"    else if (mode == 2) c = vec4(mix(c.rgb, t.rgb, t.a), c.a);\n"
	"    else c = t * c;\n"
	"    if ((flags & 4) != 0) c.rgb += ofs.rgb;\n"
	"  }\n"
	"  if (fog == 1) c.rgb = mix(c.rgb, fog_col, ofs.a);\n"
	"  else if (fog == 0) c.rgb = mix(c.rgb, fog_col_ram, fog_table(giw));\n"
	"  else if (fog == 3) c = vec4(fog_col_ram, fog_table(giw));\n"
	"  // the PowerVR compares 8-bit alphas: alpha 1.0 interpolated across a polygon comes out a\n"
	"  // hair below 1.0 in floats and would fail PT_ALPHA_REF 255\n"
	"  if (alpha_ref >= 0.0 && floor(c.a * 255.0 + 0.5) < alpha_ref) discard;\n"
	"  if (alpha_ref >= 0.0 && (flags & 8) != 0) {\n"
	"    if ((flags & 16) != 0) { if (edge <= 0.0) discard; c.a = edge; }  // alpha to coverage\n"
	"    else if (edge < 0.5) discard;\n"
	"  }\n"
	"  frag = clamp(c, 0.0, 1.0);\n"
	"}\n";

static GLuint shader(GLenum type, const char *src)
{
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, 0);
	glCompileShader(s);
	GLint ok;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok)
	{
		char log[1024];
		glGetShaderInfoLog(s, sizeof(log), 0, log);
		m1_fatal("The graphics driver rejected the game's shader:\n%s", log);
	}
	return s;
}

static void parse_shots(void)
{
	const char *s = getenv("M1_SHOTS");
	while (s && *s && nshots < 64)
	{
		char *end;
		shots[nshots++] = strtoul(s, &end, 10);
		s = *end ? end + 1 : end;
	}
}

/* ---- frame buffer, resolution, anti-aliasing, full screen --------------------------------
 * Each frame is drawn into frame_fbo at the chosen resolution (res_w x res_h, always 16:9; 0 =
 * native: the window's 16:9 area) with msaa samples (0 = off), resolved into resolve_fbo (the
 * screenshots read there) and scaled into the window. Settings: M1_RESOLUTION ("native" or
 * WxH), M1_MSAA, M1_FULLSCREEN, M1_WINDOW (window size), from [video] in voldorium.ini; the in-game
 * GRAPHICS menu (online.c) changes them through video_toggle_fullscreen, video_next_resolution
 * and video_next_msaa, which also save them. */
static GLuint frame_fbo, frame_color, frame_depth, resolve_fbo, resolve_tex;
static int frame_w, frame_h, frame_samples = -1;
static int res_w, res_h, msaa, max_samples = 8;
static int res_pct;	/* resolution = 77% ... 50%: that share of native, upscaled with FSR (0: native or WxH) */
static const int fsr_pcts[] = { 77, 67, 59, 50 };	/* FSR 1's ultra quality, quality, balanced, performance */

void config_set(const char *section, const char *key, const char *value);
void config_save(void);
int video_text_sharp(void);
int video_text_mode(void);
int video_portraits(void);
static int a4k_ready(void);	/* Anime4K picture enlargement (below) */
static void auto_quality(void);	/* first start: HI-RES PICTURES and TEXT for the graphics card (below) */

static void video_settings_load(void)
{
	const char *r = getenv("M1_RESOLUTION");
	if (r && sscanf(r, "%dx%d", &res_w, &res_h) != 2)
		res_w = res_h = 0;
	res_pct = r && strchr(r, '%') ? atoi(r) : 0;
	if (res_pct < 25 || res_pct >= 100)
		res_pct = 0;
	msaa = getenv("M1_MSAA") ? atoi(getenv("M1_MSAA")) : 0;
}

static void frame_target(int w, int h)
{
	const int samples = msaa > max_samples ? max_samples : msaa < 2 ? 0 : msaa;
	if (w == frame_w && h == frame_h && samples == frame_samples)
		return;
	frame_w = w, frame_h = h, frame_samples = samples;
	if (!frame_fbo)
	{
		glGenFramebuffers(1, &frame_fbo);
		glGenRenderbuffers(1, &frame_color);
		glGenRenderbuffers(1, &frame_depth);
		glGenFramebuffers(1, &resolve_fbo);
		glGenTextures(1, &resolve_tex);
	}
	glBindRenderbuffer(GL_RENDERBUFFER, frame_color);
	glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
	glBindRenderbuffer(GL_RENDERBUFFER, frame_depth);
	glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, w, h);
	glBindFramebuffer(GL_FRAMEBUFFER, frame_fbo);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, frame_color);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, frame_depth);
	glBindTexture(GL_TEXTURE_2D, resolve_tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
	glBindFramebuffer(GL_FRAMEBUFFER, resolve_fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, resolve_tex, 0);
	printf("video: drawing at %dx%d, %s\n", w, h, samples ? (samples == 2 ? "2x MSAA" : samples == 4 ? "4x MSAA" : "8x MSAA") : "no MSAA");
}

/* ---- FSR 1 upscaling ---------------------------------------------------------------------
 * A picture drawn smaller than its area in the window (resolution 77% to 50% of native, or a
 * fixed size below it) is upscaled with AMD FidelityFX Super Resolution 1: EASU (edge-adaptive
 * upscale, 12 texels per pixel) into fsr_tex at the window's size, then RCAS (contrast-adaptive
 * sharpening) into the window. Ported to GLSL 330 from AMD's ffx_fsr1.h (FSR 1.0, MIT licence:
 * Copyright (c) 2021 Advanced Micro Devices, Inc.), the 32-bit float paths, without RCAS's
 * optional noise removal. [video] upscale = linear (M1_UPSCALE) keeps plain bilinear scaling.
 *
 * FSR 1 licence: Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software
 * and associated documentation files (the "Software"), to deal in the Software without
 * restriction, including without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions: The above copyright
 * notice and this permission notice shall be included in all copies or substantial portions of
 * the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
 * PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE
 * LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE. */
static const char *fsr_vs =
	M1_GLSL_VERSION
	"layout(location = 0) in vec2 p;\n"
	"void main() { gl_Position = vec4(p, 0.0, 1.0); }\n";
static const char *easu_fs =
	M1_GLSL_VERSION
	"out vec4 o;\n"
	"uniform sampler2D src; uniform vec2 origin, scale; uniform ivec2 isize;\n"
	"vec3 T(ivec2 p) { return texelFetch(src, clamp(p, ivec2(0), isize - 1), 0).rgb; }\n"
	"float L(vec3 c) { return c.b * 0.5 + (c.r * 0.5 + c.g); }\n"
	"void Set(inout vec2 dir, inout float len, float w, float a, float b, float c, float d, float e) {\n"
	"  float dc = d - c, cb = c - b;\n"
	"  float lx = 1.0 / max(max(abs(dc), abs(cb)), 1e-8);\n"
	"  float dx = d - b; dir.x += dx * w; lx = clamp(abs(dx) * lx, 0.0, 1.0); len += lx * lx * w;\n"
	"  float ec = e - c, ca = c - a;\n"
	"  float ly = 1.0 / max(max(abs(ec), abs(ca)), 1e-8);\n"
	"  float dy = e - a; dir.y += dy * w; ly = clamp(abs(dy) * ly, 0.0, 1.0); len += ly * ly * w;\n"
	"}\n"
	"void Tap(inout vec3 ac, inout float aw, vec2 off, vec2 dir, vec2 len2, float lob, float clp, vec3 c) {\n"
	"  vec2 v = vec2(off.x * dir.x + off.y * dir.y, off.x * -dir.y + off.y * dir.x) * len2;\n"
	"  float d2 = min(dot(v, v), clp);\n"
	"  float wB = 0.4 * d2 - 1.0, wA = lob * d2 - 1.0;\n"
	"  wB *= wB; wA *= wA; wB = 1.5625 * wB - 0.5625;\n"
	"  float w = wB * wA; ac += c * w; aw += w;\n"
	"}\n"
	"void main() {\n"
	"  vec2 pp = (gl_FragCoord.xy - origin) * scale - 0.5;\n"
	"  vec2 fp = floor(pp); pp -= fp; ivec2 q = ivec2(fp);\n"
	"  vec3 b = T(q + ivec2(0, -1)), c = T(q + ivec2(1, -1));\n"
	"  vec3 e = T(q + ivec2(-1, 0)), f = T(q), g = T(q + ivec2(1, 0)), h = T(q + ivec2(2, 0));\n"
	"  vec3 i = T(q + ivec2(-1, 1)), j = T(q + ivec2(0, 1)), k = T(q + ivec2(1, 1)), l = T(q + ivec2(2, 1));\n"
	"  vec3 n = T(q + ivec2(0, 2)), m = T(q + ivec2(1, 2));\n"
	"  float bL = L(b), cL = L(c), eL = L(e), fL = L(f), gL = L(g), hL = L(h);\n"
	"  float iL = L(i), jL = L(j), kL = L(k), lL = L(l), nL = L(n), mL = L(m);\n"
	"  vec2 dir = vec2(0.0); float len = 0.0;\n"
	"  Set(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);\n"
	"  Set(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);\n"
	"  Set(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);\n"
	"  Set(dir, len, pp.x * pp.y, gL, jL, kL, lL, mL);\n"
	"  float dirR = dot(dir, dir); bool zro = dirR < 1.0 / 32768.0;\n"
	"  dirR = zro ? 1.0 : inversesqrt(dirR); dir.x = zro ? 1.0 : dir.x; dir *= dirR;\n"
	"  len = len * 0.5; len *= len;\n"
	"  float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));\n"
	"  vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);\n"
	"  float lob = 0.5 + (0.25 - 0.04 - 0.5) * len, clp = 1.0 / lob;\n"
	"  vec3 mn = min(min(f, g), min(j, k)), mx = max(max(f, g), max(j, k));\n"
	"  vec3 ac = vec3(0.0); float aw = 0.0;\n"
	"  Tap(ac, aw, vec2(0.0, -1.0) - pp, dir, len2, lob, clp, b);\n"
	"  Tap(ac, aw, vec2(1.0, -1.0) - pp, dir, len2, lob, clp, c);\n"
	"  Tap(ac, aw, vec2(-1.0, 1.0) - pp, dir, len2, lob, clp, i);\n"
	"  Tap(ac, aw, vec2(0.0, 1.0) - pp, dir, len2, lob, clp, j);\n"
	"  Tap(ac, aw, vec2(0.0, 0.0) - pp, dir, len2, lob, clp, f);\n"
	"  Tap(ac, aw, vec2(-1.0, 0.0) - pp, dir, len2, lob, clp, e);\n"
	"  Tap(ac, aw, vec2(1.0, 1.0) - pp, dir, len2, lob, clp, k);\n"
	"  Tap(ac, aw, vec2(2.0, 1.0) - pp, dir, len2, lob, clp, l);\n"
	"  Tap(ac, aw, vec2(2.0, 0.0) - pp, dir, len2, lob, clp, h);\n"
	"  Tap(ac, aw, vec2(1.0, 0.0) - pp, dir, len2, lob, clp, g);\n"
	"  Tap(ac, aw, vec2(1.0, 2.0) - pp, dir, len2, lob, clp, m);\n"
	"  Tap(ac, aw, vec2(0.0, 2.0) - pp, dir, len2, lob, clp, n);\n"
	"  o = vec4(min(mx, max(mn, ac / aw)), 1.0);\n"
	"}\n";
static const char *rcas_fs =
	M1_GLSL_VERSION
	"out vec4 o;\n"
	"uniform sampler2D src; uniform vec2 origin; uniform ivec2 isize; uniform float sharp;\n"
	"vec3 T(ivec2 p) { return texelFetch(src, clamp(p, ivec2(0), isize - 1), 0).rgb; }\n"
	"void main() {\n"
	"  ivec2 q = ivec2(gl_FragCoord.xy - origin);\n"
	"  vec3 b = T(q + ivec2(0, -1)), d = T(q + ivec2(-1, 0)), e = T(q), f = T(q + ivec2(1, 0)), h = T(q + ivec2(0, 1));\n"
	"  vec3 mn4 = min(min(b, d), min(f, h)), mx4 = max(max(b, d), max(f, h));\n"
	"  vec3 hitMin = min(mn4, e) / max(4.0 * mx4, vec3(1e-5));\n"
	"  vec3 hitMax = (1.0 - max(mx4, e)) / min(4.0 * mn4 - 4.0, vec3(-1e-5));\n"
	"  vec3 lobeC = max(-hitMin, hitMax);\n"
	"  float lobe = max(-0.1875, min(max(lobeC.r, max(lobeC.g, lobeC.b)), 0.0)) * sharp;\n"
	"  o = vec4(clamp((lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0), 0.0, 1.0), 1.0);\n"
	"}\n";

static GLuint fsr_easu, fsr_rcas, fsr_vao, fsr_vbo, fsr_fbo, fsr_tex;
static GLint u_e_src, u_e_origin, u_e_scale, u_e_isize, u_r_src, u_r_origin, u_r_isize, u_r_sharp;
static int fsr_w, fsr_h, fsr_state;	/* fsr_state: 0 not tried, 1 ready, -1 off (linear, or a shader failed) */

static GLuint fsr_shader(GLenum type, const char *src)
{
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, 0);
	glCompileShader(s);
	GLint ok;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok)
	{
		char log[1024];
		glGetShaderInfoLog(s, sizeof(log), 0, log);
		printf("video: FSR shader rejected, upscaling bilinear instead:\n%s\n", log);
		return 0;
	}
	return s;
}

static int fsr_ready(void)
{
	if (fsr_state)
		return fsr_state > 0;
	fsr_state = -1;
	const char *u = getenv("M1_UPSCALE");
	if (u && !strcmp(u, "linear"))
		return 0;
	const GLuint vs = fsr_shader(GL_VERTEX_SHADER, fsr_vs), es = fsr_shader(GL_FRAGMENT_SHADER, easu_fs),
				 rs = fsr_shader(GL_FRAGMENT_SHADER, rcas_fs);
	if (!vs || !es || !rs)
		return 0;
	fsr_easu = glCreateProgram();
	glAttachShader(fsr_easu, vs);
	glAttachShader(fsr_easu, es);
	glLinkProgram(fsr_easu);
	fsr_rcas = glCreateProgram();
	glAttachShader(fsr_rcas, vs);
	glAttachShader(fsr_rcas, rs);
	glLinkProgram(fsr_rcas);
	u_e_src = glGetUniformLocation(fsr_easu, "src");
	u_e_origin = glGetUniformLocation(fsr_easu, "origin");
	u_e_scale = glGetUniformLocation(fsr_easu, "scale");
	u_e_isize = glGetUniformLocation(fsr_easu, "isize");
	u_r_src = glGetUniformLocation(fsr_rcas, "src");
	u_r_origin = glGetUniformLocation(fsr_rcas, "origin");
	u_r_isize = glGetUniformLocation(fsr_rcas, "isize");
	u_r_sharp = glGetUniformLocation(fsr_rcas, "sharp");
	static const float tri[6] = { -1, -1, 3, -1, -1, 3 };	/* one triangle covers the viewport */
	glGenVertexArrays(1, &fsr_vao);
	glBindVertexArray(fsr_vao);
	glGenBuffers(1, &fsr_vbo);
	glBindBuffer(GL_ARRAY_BUFFER, fsr_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(tri), tri, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, (void *)0);
	glEnableVertexAttribArray(0);
	glGenFramebuffers(1, &fsr_fbo);
	glGenTextures(1, &fsr_tex);
	fsr_state = 1;
	printf("video: FSR 1 upscaling ready\n");
	return 1;
}

/* resolve_tex (rw x rh) into the window's area x0, y0, vw x vh; 0: not done (bilinear instead) */
static int fsr_present(int rw, int rh, int x0, int y0, int vw, int vh)
{
	if (!fsr_ready())
		return 0;
	GLint active, tex0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	glActiveTexture(GL_TEXTURE0);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex0);
	const GLboolean depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND), stencil = glIsEnabled(GL_STENCIL_TEST),
					cull = glIsEnabled(GL_CULL_FACE), scissor = glIsEnabled(GL_SCISSOR_TEST);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	glDisable(GL_STENCIL_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_SCISSOR_TEST);
	if (vw != fsr_w || vh != fsr_h)
	{
		fsr_w = vw, fsr_h = vh;
		glBindTexture(GL_TEXTURE_2D, fsr_tex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, vw, vh, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glBindFramebuffer(GL_FRAMEBUFFER, fsr_fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fsr_tex, 0);
	}
	glBindVertexArray(fsr_vao);
	/* EASU: the drawn picture, enlarged into fsr_tex */
	glBindFramebuffer(GL_FRAMEBUFFER, fsr_fbo);
	glViewport(0, 0, vw, vh);
	glUseProgram(fsr_easu);
	glBindTexture(GL_TEXTURE_2D, resolve_tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);	/* no mipmaps: complete for texelFetch */
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glUniform1i(u_e_src, 0);
	glUniform2f(u_e_origin, 0, 0);
	glUniform2f(u_e_scale, (float)rw / (float)vw, (float)rh / (float)vh);
	glUniform2i(u_e_isize, rw, rh);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	/* RCAS: sharpened into the window (sharpness 0.2 stops, AMD's default: 2^-0.2) */
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glViewport(x0, y0, vw, vh);
	glUseProgram(fsr_rcas);
	glBindTexture(GL_TEXTURE_2D, fsr_tex);
	glUniform1i(u_r_src, 0);
	glUniform2f(u_r_origin, (float)x0, (float)y0);
	glUniform2i(u_r_isize, vw, vh);
	glUniform1f(u_r_sharp, 0.87055f);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	/* the frame's own state again */
	glUseProgram(prog);
	glBindVertexArray(vao);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBindTexture(GL_TEXTURE_2D, (GLuint)tex0);
	glActiveTexture((GLenum)active);
	if (depth) glEnable(GL_DEPTH_TEST);
	if (blend) glEnable(GL_BLEND);
	if (stencil) glEnable(GL_STENCIL_TEST);
	if (cull) glEnable(GL_CULL_FACE);
	if (scissor) glEnable(GL_SCISSOR_TEST);
	return 1;
}

/* the monitor's size (the desktop mode of the window's display) */
static void display_size(int *w, int *h)
{
	SDL_DisplayMode m;
	if (!win || SDL_GetDesktopDisplayMode(SDL_GetWindowDisplayIndex(win), &m))
		*w = 1920, *h = 1080;
	else
		*w = m.w, *h = m.h;
}

/* a picture's shape (width / height) for a w x h area: 4:3 to 16:9 (wider screens get bars at
   the sides, narrower ones at the top and bottom) */
static float picture_aspect(int w, int h)
{
	const float a = h > 0 ? (float)w / (float)h : 16.0f / 9;
	return a > 16.0f / 9 ? 16.0f / 9 : a < 4.0f / 3 ? 4.0f / 3 : a;
}

/* a window: the chosen resolution's size (native: M1_WINDOW or 1280x720), shrunk to fit the
   screen's usable area */
static void window_fit(void)
{
	int w = 1280, h = 720;
	if (res_w)
		w = res_w, h = res_h;
	else if (getenv("M1_WINDOW"))
		sscanf(getenv("M1_WINDOW"), "%dx%d", &w, &h);
	SDL_Rect u;
	if (!SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(win), &u) && (w > u.w * 9 / 10 || h > u.h * 9 / 10))
	{
		const float a = picture_aspect(w, h);
		h = u.h * 9 / 10;
		w = (int)(h * a + 0.5f);
		if (w > u.w * 9 / 10)
			w = u.w * 9 / 10, h = (int)(w / a + 0.5f);
	}
	SDL_SetWindowSize(win, w, h);
	SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
}

int video_is_fullscreen(void) { return win && (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0; }

/* GRAPHICS' UPDATE line (online.c): the release page in the browser; a full screen game is
   minimized first, so the browser is not hidden behind it */
void video_open_url(const char *url)
{
	if (win && video_is_fullscreen())
		SDL_MinimizeWindow(win);
#ifdef _WIN32
	const int ok = SDL_OpenURL(url) == 0;
#else
	/* xdg-open, not SDL_OpenURL: the player's SDL2 may be older than 2.0.14 */
	pid_t pid;
	char *argv[] = { "xdg-open", (char *)url, 0 };
	const int ok = posix_spawnp(&pid, "xdg-open", 0, 0, argv, environ) == 0;
#endif
	printf("open %s: %s\n", url, ok ? "ok" : "failed");
}

/* a GRAPHICS change also goes into this process's environment: a restart into or out of an
   online match (online.c relaunch) inherits it, and the settings file is only read where the
   environment has nothing */
static void vsync_apply(void);
static void setting_env(const char *name, const char *value)
{
#ifdef _WIN32
	_putenv_s(name, value);
#else
	setenv(name, value, 1);
#endif
}

void video_toggle_fullscreen(void)
{
	if (!win)
		return;
	const int full = !video_is_fullscreen();
	SDL_SetWindowFullscreen(win, full ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
	if (!full)
		window_fit();
	vsync_apply();	/* the display's refresh rate may differ in the other mode */
	config_set("video", "fullscreen", full ? "1" : "0");
	config_save();
	setting_env("M1_FULLSCREEN", full ? "1" : "0");
}

/* the resolutions offered: native (the screen's shape, 4:3 to 16:9), then the usual 16:9, 16:10
   and 4:3 sizes up to the monitor's, by height */
static const int sizes[][2] = { { 1280, 720 }, { 1024, 768 }, { 1280, 800 }, { 1600, 900 }, { 1680, 1050 }, { 1920, 1080 },
								{ 1440, 1080 }, { 1920, 1200 }, { 1600, 1200 }, { 2560, 1440 }, { 1920, 1440 }, { 2560, 1600 },
								{ 3200, 1800 }, { 3840, 2160 }, { 2880, 2160 }, { 3840, 2400 }, { 5120, 2880 }, { 7680, 4320 } };

void video_resolution_label(char *buf, size_t n)
{
	int w, h;
	display_size(&w, &h);
	if (win && !video_is_fullscreen())
		SDL_GL_GetDrawableSize(win, &w, &h);	/* in a window, native is the window's size */
	if (res_w)
		snprintf(buf, n, "%d X %d", res_w, res_h);
	else
	{
		/* the screen's (or window's) size in the picture's shape */
		const float a = picture_aspect(w, h);
		const int pw = (int)(h * a + 0.5f) > w ? w : (int)(h * a + 0.5f), ph = (int)(pw / a + 0.5f) > h ? h : (int)(pw / a + 0.5f);
		if (res_pct)
			snprintf(buf, n, "FSR %s", res_pct >= 77 ? "ULTRA QUALITY" : res_pct >= 67 ? "QUALITY" : res_pct >= 59 ? "BALANCED" : "PERFORMANCE");
		else
			snprintf(buf, n, "NATIVE %d X %d", pw, ph);
	}
}

/* the resolution line's help: with FSR, the size the game is drawn at */
void video_resolution_help(char *buf, size_t n)
{
	if (res_w || !res_pct)
	{
		snprintf(buf, n, "Resolution the game draws at. Select to change.");
		return;
	}
	int w, h;
	display_size(&w, &h);
	if (win && !video_is_fullscreen())
		SDL_GL_GetDrawableSize(win, &w, &h);
	const float a = picture_aspect(w, h);
	const int pw = (int)(h * a + 0.5f) > w ? w : (int)(h * a + 0.5f), ph = (int)(pw / a + 0.5f) > h ? h : (int)(pw / a + 0.5f);
	snprintf(buf, n, "Drawn at %d x %d and sharpened up to your screen.", pw * res_pct / 100, ph * res_pct / 100);
}

/* native, FSR 77%, 67%, 59%, 50% (of native), then the sizes up to the monitor's, then native */
void video_next_resolution(void)
{
	int dw, dh;
	display_size(&dw, &dh);
	const int n = (int)(sizeof(sizes) / sizeof(sizes[0])), np = (int)(sizeof(fsr_pcts) / sizeof(fsr_pcts[0]));
	char v[32] = "native";
	if (!res_w)
	{
		int p = -1;
		for (int i = 0; i < np; i++)
			if (fsr_pcts[i] == res_pct)
				p = i;
		if (p + 1 < np)
		{
			res_pct = fsr_pcts[p + 1];
			snprintf(v, sizeof(v), "%d%%", res_pct);
			if (win && !video_is_fullscreen())
				window_fit();
			config_set("video", "resolution", v);
			config_save();
			setting_env("M1_RESOLUTION", v);
			return;
		}
		res_pct = 0;	/* after 50%: the first fixed size */
	}
	int cur = -1;
	for (int i = 0; i < n; i++)
		if (sizes[i][0] == res_w && sizes[i][1] == res_h)
			cur = i;
	int next = -1;
	for (int i = cur + 1; i < n; i++)
		if (sizes[i][0] <= dw && sizes[i][1] <= dh)
		{
			next = i;
			break;
		}
	if (next < 0)
		res_w = res_h = 0;	/* after the largest: back to native */
	else
	{
		res_w = sizes[next][0], res_h = sizes[next][1];
		snprintf(v, sizeof(v), "%dx%d", res_w, res_h);
	}
	if (win && !video_is_fullscreen())
		window_fit();
	config_set("video", "resolution", v);
	config_save();
	setting_env("M1_RESOLUTION", v);
}

int video_msaa(void) { return msaa < 2 ? 0 : msaa > max_samples ? max_samples : msaa; }

/* VSync ([video] vsync, M1_VSYNC; on by default). Frames are paced by the 60 Hz clock (hw.c
   pace_frame, netplay.c wait_next_frame); with VSync each swap also waits for the display's
   refresh, so a frame is never shown half drawn. On a display of about 60 Hz the two clocks
   would drift apart and drop a frame every few seconds, so there the clock runs a little fast
   (video_pace_hz 62) and the display's refresh sets the pace; on faster displays (120 Hz and
   up) the clock keeps 60 and the swap waits at most one short refresh, and G-Sync / FreeSync in
   full screen show each frame when it is ready. Unpaced runs (M1_FAST) never wait. */
static int vsync_want = -1, vsync_on, vsync_adaptive, display_hz;
static void vsync_apply(void)
{
	if (vsync_want < 0)
		vsync_want = !getenv("M1_VSYNC") || atoi(getenv("M1_VSYNC"));
	const int fast = getenv("M1_FAST") != 0;
	/* online (M1_NET) adaptive where the driver has it (-1, EXT_swap_control_tear): a frame that
	   is late shows at once instead of waiting a whole refresh, which in a rollback match
	   (re-simulated frames) would slow the game down. Offline plain VSync: a late frame tore with
	   adaptive, which VSYNC ON must never do (issue #31). */
	const int online = getenv("M1_NET") != 0;
	vsync_adaptive = 0;
	vsync_on = 0;
	char why[160] = "";
	if (vsync_want && !fast)
	{
		vsync_adaptive = online && SDL_GL_SetSwapInterval(-1) == 0;
		vsync_on = vsync_adaptive || SDL_GL_SetSwapInterval(1) == 0;
		if (!vsync_on)
			snprintf(why, sizeof(why), ", the driver refused it: %s", SDL_GetError());
	}
	else
		snprintf(why, sizeof(why), fast ? ", unpaced run" : ", VSYNC OFF in the settings");
	if (!vsync_on)
		SDL_GL_SetSwapInterval(0);
	SDL_DisplayMode m;
	display_hz = win && SDL_GetWindowDisplayMode(win, &m) == 0 ? m.refresh_rate : 0;
	if (win && SDL_GetCurrentDisplayMode(SDL_GetWindowDisplayIndex(win), &m) == 0 && m.refresh_rate)
		display_hz = m.refresh_rate;
	printf("video: vsync %s (display %d Hz%s)\n", vsync_on ? (vsync_adaptive ? "adaptive" : "on") : "off", display_hz, why);
}
int video_vsync(void) { return vsync_want < 0 ? 1 : vsync_want; }
/* the rate the frame clock runs at: 62 when a VSync'd display of about 60 Hz sets the pace */
double video_pace_hz(void)
{
	return vsync_on && display_hz >= 58 && display_hz <= 62 ? 62.0 : 60.0;
}
void video_next_vsync(void)
{
	vsync_want = !video_vsync();
	if (win)
		vsync_apply();
	config_set("video", "vsync", vsync_want ? "1" : "0");
	config_save();
	setting_env("M1_VSYNC", vsync_want ? "1" : "0");
}

void video_next_msaa(void)
{
	msaa = video_msaa() == 0 ? 2 : video_msaa() * 2;
	if (msaa > max_samples || msaa > 8)
		msaa = 0;
	char v[8];
	snprintf(v, sizeof(v), "%d", msaa);
	config_set("video", "msaa", v);
	config_save();
	setting_env("M1_MSAA", v);
}

/* No window: development runs go on headless; the player form says why and stops (running on
   invisibly looks like the game never started) */
static int video_fail(const char *what)
{
	if (!m1_verbose)
		m1_fatal("This PC could not start the game's graphics (%s: %s).\n\n"
				 "The port needs OpenGL 3.3: update the graphics driver. Remote Desktop sessions and some "
				 "virtual machines do not provide it.", what, SDL_GetError());
	fprintf(stderr, "%s: %s (running headless)\n", what, SDL_GetError());
	return enabled = 0;
}

/* game controllers: the first one plays with the keyboard as player 1, the second is player 2
   (port B, present while it is connected) */
static void pad_added(int index)
{
	if (!SDL_IsGameController(index))
		return;
	const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(index);
	for (int k = 0; k < 2; k++)
		if (pads[k] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[k])) == id)
			return;	/* already open */
	for (int k = 0; k < 2; k++)
		if (!pads[k])
		{
			pads[k] = SDL_GameControllerOpen(index);
			return;
		}
}
static void pad_removed(SDL_JoystickID id)
{
	for (int k = 0; k < 2; k++)
		if (pads[k] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[k])) == id)
		{
			SDL_GameControllerClose(pads[k]);
			pads[k] = 0;
		}
}
/* what the shoulder buttons and triggers press ([pad] lb rb lt rt in voldorium.ini): Dreamcast
   buttons joined with +, e.g. "a+b" (the game's Button Config then maps them to moves). The
   default is the Dreamcast's L (lb, lt) and R (rb, rt). A combination is one input to netplay,
   like any button. */
const char *config_get(const char *section, const char *key);
static u32 pad_combo_bits(const char *s, u32 def)
{
	if (!s || !*s)
		return def;
	static const struct { const char *name; u32 bit; } names[] = {
		{ "a", 0x0004 }, { "b", 0x0002 }, { "x", 0x0400 }, { "y", 0x0200 }, { "l", 0x1000 }, { "r", 0x2000 },
		{ "start", 0x0008 },
	};
	u32 b = 0;
	char buf[64];
	snprintf(buf, sizeof(buf), "%s", s);
	for (char *t = strtok(buf, "+ \t"); t; t = strtok(0, "+ \t"))
	{
		u32 bit = 0;
		for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
			if (!SDL_strcasecmp(t, names[i].name))
				bit = names[i].bit;
		if (!bit)
		{
			printf("voldorium.ini [pad]: unknown button \"%s\" in \"%s\" (a b x y l r start)\n", t, s);
			return def;
		}
		b |= bit;
	}
	return b;
}
static u32 pad_combo[4];	/* lb, rb, lt, rt */
static void pad_combos_load(void)
{
	static const char *const keys[4] = { "lb", "rb", "lt", "rt" };
	static const u32 defs[4] = { 0x1000, 0x2000, 0x1000, 0x2000 };
	for (int i = 0; i < 4; i++)
	{
		char env[16];
		snprintf(env, sizeof(env), "M1_PAD_%c%c", keys[i][0] - 32, keys[i][1] - 32);	/* M1_PAD_LT (tests) */
		const char *v = getenv(env);
		pad_combo[i] = pad_combo_bits(v ? v : config_get("pad", keys[i]), defs[i]);
	}
	printf("pad: lb %04x rb %04x lt %04x rt %04x (Dreamcast button bits)\n", pad_combo[0], pad_combo[1], pad_combo[2], pad_combo[3]);
}

static u32 pad_bits(SDL_GameController *pad)
{
	if (!pad)
		return 0;
	if (!pad_combo[0])
		pad_combos_load();
	u32 b = 0;
	/* left stick as the D-pad */
	const int dz = 16000;
	const int ax = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX), ay = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
	if (ax < -dz) b |= 0x0040;
	if (ax > dz) b |= 0x0080;
	if (ay < -dz) b |= 0x0010;
	if (ay > dz) b |= 0x0020;
	/* triggers and shoulder buttons: [pad] lt rt lb rb */
	if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > dz) b |= pad_combo[2];
	if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > dz) b |= pad_combo[3];
	if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) b |= pad_combo[0];
	if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) b |= pad_combo[1];
	static const struct { int btn; u32 bit; } map[] = {
		{ SDL_CONTROLLER_BUTTON_A, 0x0004 }, { SDL_CONTROLLER_BUTTON_B, 0x0002 },
		{ SDL_CONTROLLER_BUTTON_X, 0x0400 }, { SDL_CONTROLLER_BUTTON_Y, 0x0200 },
		{ SDL_CONTROLLER_BUTTON_START, 0x0008 }, { SDL_CONTROLLER_BUTTON_DPAD_UP, 0x0010 },
		{ SDL_CONTROLLER_BUTTON_DPAD_DOWN, 0x0020 }, { SDL_CONTROLLER_BUTTON_DPAD_LEFT, 0x0040 },
		{ SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 0x0080 },
	};
	for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		if (SDL_GameControllerGetButton(pad, map[i].btn))
			b |= map[i].bit;
	return b;
}

int video_enabled(void)
{
	if (enabled >= 0)
		return enabled;
	enabled = getenv("M1_HEADLESS") == 0;
	parse_shots();
	if (!enabled)
		return 0;
	SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");	/* the window shows the executable's icon (m1/voldorium.rc) */
	SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");
	/* the screen's real pixels: without this, Windows display scaling (125%, 150%...) shrinks
	   the desktop the game sees (1920x1080 at 150% looks like 1280x720) and stretches the
	   smaller picture back up */
	SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#ifdef __linux__
	/* Force X11 (XWayland) so OpenXR gets real Display* + Window handles for the
	   GL binding -- under a pure-Wayland compositor, glXGetCurrentDisplay() returns NULL
	   and WMInfo reports subsystem=6 (wayland) with no X11 pointers. */
	SDL_SetHint("SDL_VIDEO_DRIVER", "x11");
#endif
	int sdl_rc = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER);
#ifdef __linux__
	if (sdl_rc != 0) {   /* nothing to force x11 onto (no XWayland): retry with the default driver */
		SDL_SetHint("SDL_VIDEO_DRIVER", "");
		sdl_rc = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER);
	}
#endif
	if (sdl_rc != 0)
		return video_fail("SDL");
#if defined(M1_GLES)
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#endif
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
	SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);	/* modifier volumes (shadows) */
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	/* the picture is drawn into a frame buffer of its own (resolution and anti-aliasing,
	   see "frame buffer" below); the window only shows it */
	video_settings_load();
	pad_combos_load();
	int win_w = 1280, win_h = 720;
	if (getenv("M1_WINDOW"))
		sscanf(getenv("M1_WINDOW"), "%dx%d", &win_w, &win_h);
	const int full = getenv("M1_FULLSCREEN") && atoi(getenv("M1_FULLSCREEN"));
	const Uint32 win_flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (full ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
	win = SDL_CreateWindow("Voldorium ver. " VOLDORIUM_VERSION, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h, win_flags);
	if (win)
	{
		if (!full)
			window_fit();
		glc = SDL_GL_CreateContext(win);
	}
	if (!win)
		return video_fail("window");
	if (!glc)
		return video_fail("OpenGL 3.3 context");
	if (!gl_load())
		return video_fail("OpenGL functions");
	vsync_apply();	/* frames are paced by the emulated V Blank; VSync only times the swap */
	printf("video: %s / %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
	{
		int dw, dh;
		display_size(&dw, &dh);
#ifdef _WIN32
		printf("video: display %dx%d, %s\n", dw, dh, IsProcessDPIAware() ? "DPI aware" : "scaled by Windows");
#else
		printf("video: display %dx%d\n", dw, dh);
#endif
	}
	glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
	prog = glCreateProgram();
	glAttachShader(prog, shader(GL_VERTEX_SHADER, vs_src));
	glAttachShader(prog, shader(GL_FRAGMENT_SHADER, fs_src));
	glLinkProgram(prog);
	glUseProgram(prog);
	u_tex = glGetUniformLocation(prog, "tex");
	u_mode = glGetUniformLocation(prog, "mode");
	u_flags = glGetUniformLocation(prog, "flags");
	u_alpha_ref = glGetUniformLocation(prog, "alpha_ref");
	u_fog = glGetUniformLocation(prog, "fog");
	u_fog_col = glGetUniformLocation(prog, "fog_col");
	u_fog_col_ram = glGetUniformLocation(prog, "fog_col_ram");
	u_fog_density = glGetUniformLocation(prog, "fog_density");
	u_fog_tab = glGetUniformLocation(prog, "fog_tab");
	glUniform1i(u_fog_tab, 1);	/* texture unit 1 */
	u_target = glGetUniformLocation(prog, "target");
	u_ymap = glGetUniformLocation(prog, "ymap");
	glUniform2f(u_ymap, 0, 1);
	u_xmap = glGetUniformLocation(prog, "xmap");
	u_umap = glGetUniformLocation(prog, "umap");
	u_xoff = glGetUniformLocation(prog, "xoff");
	u_xzoom = glGetUniformLocation(prog, "xzoom");
	u_xr3d = glGetUniformLocation(prog, "xr3d");
	u_xr_mvp = glGetUniformLocation(prog, "xr_mvp");
	u_xr_proj = glGetUniformLocation(prog, "xr_proj");
	glUniform1f(u_xzoom, 1);
	glUniform1i(u_tex, 0);
	glGenVertexArrays(1, &vao);
	glBindVertexArray(vao);
	glGenBuffers(1, &vbo);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(TaVert), (void *)0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(TaVert), (void *)12);
	/* colours are ARGB words (TaVert): bytes B, G, R, A, so the BGRA layout gives the shader RGBA */
	glVertexAttribPointer(2, M1_COL_SIZE, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(TaVert), (void *)20);
	glVertexAttribPointer(3, M1_COL_SIZE, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(TaVert), (void *)24);
	for (int i = 0; i < 4; i++)
		glEnableVertexAttribArray(i);
	auto_quality();	/* first start: HI-RES PICTURES and TEXT for this graphics card */
	if (getenv("M1_XR")) {
		extern int xr_ready;
		int nv = xr_init(win, glc);
		printf(nv >= 0 ? "video: OpenXR (%d views)\n" : "video: OpenXR failed\n", nv);
	}
	/* Anime4K's shaders are compiled now, not at the first picture (half a second) */
	if ((video_portraits() || video_text_mode() == 0) && a4k_ready())
	{
		glUseProgram(prog);
		glBindVertexArray(vao);
		glBindBuffer(GL_ARRAY_BUFFER, vbo);
	}
	for (int i = 0; i < SDL_NumJoysticks(); i++)
		pad_added(i);
	return enabled;
}

/* a texture's pixels; returns its texture name. A texture re-uploaded (animated textures, palette
   cycling: five a frame in Inferno's defeat, issue #11) gets a new texture and the old one is
   deleted, which the driver frees once the GPU is done with it. Writing into the old one
   (glTexSubImage2D) made Mesa wait for the GPU to finish every draw already sent with it: five
   waits a frame, 43 to 62 ms of drawing per frame on a Steam Deck (issue #19). Polygons waiting
   in the draw batch are drawn first (state_invalidate): one of them may use the old contents, and
   a new texture can get the old one's name back. */
static void state_invalidate(void);
static u64 gp_upload[2];	/* M1_GPUPROF=2: CPU time in texture uploads (other phases, translucent) */
static u32 gp_uploads[2];
static int gp_level(void);
static u32 gp_phase;
static u8 tex_mip_bits[65536 / 8];	/* GL texture ids that have their smaller levels */
static int tex_has_mips(unsigned id) { return id < 65536 && (tex_mip_bits[id >> 3] >> (id & 7) & 1); }
static int xr3d_mips_on(void)
{
	static int on = -1;
	if (on < 0)
		on = getenv("M1_XR") && (!getenv("M1_XR_MIPS") || atoi(getenv("M1_XR_MIPS")));
	if (getenv("M1_XR3D_PREVIEW") && on < 1)	/* desktop preview tests */
		on = !getenv("M1_XR_MIPS") || atoi(getenv("M1_XR_MIPS"));
	return on;
}
unsigned gl_upload_texture(unsigned id, u32 w, u32 h, const u32 *rgba)
{
	const u64 t0 = gp_level() >= 2 ? SDL_GetPerformanceCounter() : 0;
	state_invalidate();
	if (id)
		glDeleteTextures(1, &id);
	glGenTextures(1, &id);
	glBindTexture(GL_TEXTURE_2D, id);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	/* the smaller levels too, for the VR eyes (far, low-angle surfaces: the lava lake, floors);
	   the flat picture keeps plain bilinear (tex_has_mips, state_for). M1_XR_MIPS=0: none */
	if (xr3d_mips_on() && id < 65536)
	{
		glGenerateMipmap(GL_TEXTURE_2D);
		tex_mip_bits[id >> 3] |= (u8)(1u << (id & 7));
	}
	else if (id < 65536)
		tex_mip_bits[id >> 3] &= (u8)~(1u << (id & 7));
	if (t0)
		gp_upload[gp_phase == 3] += SDL_GetPerformanceCounter() - t0, gp_uploads[gp_phase == 3]++;
	return id;
}

/* ---- Anime4K: 2D pictures enlarged by a small neural network ----------------------------------
 * Opaque 2D pictures drawn above 640x480 (the character select portraits) are enlarged when they
 * are loaded (tex.c tex_get_hi) by Anime4K's Upscale CNN x2 (VL), an mpv user shader (MIT
 * licence, a4k_shaders.h made by tools/a4k_shaders.py), run on the GPU once per picture: each
 * run doubles the size, two runs give the 4 times tex.c asks for. The passes' GLSL is kept as is;
 * this adds what mpv gives a shader around it (NAME_tex, _pos, _pt, _size, _texOff for each bound
 * texture) and runs the passes into half-float textures. The colour comes from the network, the
 * picture is opaque. [video] portraits = 0 (M1_A4K=0, GRAPHICS menu HI-RES PICTURES OFF): off,
 * the cubic enlargement instead (or the original pixels with [video] text = sharp). */
#include "a4k_shaders.h"
#define A4K_PASSES (int)(sizeof(a4k_passes) / sizeof(a4k_passes[0]))
static GLuint a4k_prog[A4K_PASSES], a4k_out_prog, a4k_vao, a4k_vbo, a4k_fbo;
static int a4k_state;	/* 0 not tried, 1 ready, -1 off (M1_A4K=0, or a shader failed) */

static GLuint a4k_shader(GLenum type, const char *src, const char *what)
{
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, 0);
	glCompileShader(s);
	GLint ok;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok)
	{
		char log[1024];
		glGetShaderInfoLog(s, sizeof(log), 0, log);
		printf("video: Anime4K pass %s rejected, pictures enlarged plainly instead:\n%s\n", what, log);
		return 0;
	}
	return s;
}

static GLuint a4k_link(GLuint vs, GLuint fs, int nbind, const char *const *bind)
{
	const GLuint p = glCreateProgram();
	glAttachShader(p, vs);
	glAttachShader(p, fs);
	glLinkProgram(p);
	glUseProgram(p);
	for (int i = 0; i < nbind; i++)
	{
		char name[64];
		snprintf(name, sizeof(name), "%s_raw", bind[i]);
		glUniform1i(glGetUniformLocation(p, name), i);	/* texture unit i */
	}
	return p;
}

static int a4k_ready(void)
{
	if (a4k_state)
		return a4k_state > 0;
	a4k_state = -1;	/* [video] portraits = 0 (M1_A4K=0) never calls it (video_portraits) */
	const clock_t t0 = clock();
	static const char *vs_src =
		M1_GLSL_VERSION
		"layout(location = 0) in vec2 p;\n"
		"out vec2 v_pos;\n"
		"void main() { v_pos = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }\n";
	const GLuint vs = a4k_shader(GL_VERTEX_SHADER, vs_src, "vertex");
	if (!vs)
		return 0;
	static char src[64 * 1024];
	for (int i = 0; i < A4K_PASSES; i++)
	{
		const A4kPass *ps = &a4k_passes[i];
		int n = snprintf(src, sizeof(src), M1_GLSL_VERSION "in vec2 v_pos;\nout vec4 o_col;\n");
		for (int b = 0; b < ps->nbind; b++)
		{
			const char *t = ps->bind[b];
			n += snprintf(src + n, sizeof(src) - n,
						  "uniform sampler2D %s_raw;\n#define %s_pos v_pos\n#define %s_size vec2(textureSize(%s_raw, 0))\n"
						  "#define %s_pt (1.0 / %s_size)\n#define %s_tex(p) texture(%s_raw, p)\n"
						  "#define %s_texOff(off) %s_tex(%s_pos + %s_pt * (off))\n",
						  t, t, t, t, t, t, t, t, t, t, t, t);
		}
		n += snprintf(src + n, sizeof(src) - n, "%s\nvoid main() { o_col = hook(); }\n", ps->body);
		if (n >= (int)sizeof(src))
			return 0;
		const GLuint fs = a4k_shader(GL_FRAGMENT_SHADER, src, ps->desc);
		if (!fs)
			return 0;
		a4k_prog[i] = a4k_link(vs, fs, ps->nbind, ps->bind);
	}
	/* the colour clamped, opaque; a cut-out (tex.c): the alpha from ALPHA (smoothed), and where
	   it falls to nothing, the colour of the original texel (ORIG): blending by colour (dst *
	   (1 - src colour), the menus' dark titles) must see the clear texels as they were */
	static const char *out_src =
		M1_GLSL_VERSION "in vec2 v_pos;\nout vec4 o_col;\nuniform sampler2D MAIN_raw, ALPHA_raw, ORIG_raw;\nuniform int has_alpha;\n"
		"void main() {\n"
		"  vec3 c = clamp(texture(MAIN_raw, v_pos).rgb, 0.0, 1.0);\n"
		"  if (has_alpha == 0) { o_col = vec4(c, 1.0); return; }\n"
		"  float a = texture(ALPHA_raw, v_pos).r;\n"
		"  o_col = vec4(mix(texture(ORIG_raw, v_pos).rgb, c, clamp(a * 2.0, 0.0, 1.0)), a);\n"
		"}\n";
	const GLuint ofs = a4k_shader(GL_FRAGMENT_SHADER, out_src, "output");
	if (!ofs)
		return 0;
	static const char *const main_name[3] = { "MAIN", "ALPHA", "ORIG" };
	a4k_out_prog = a4k_link(vs, ofs, 3, main_name);
	static const float tri[6] = { -1, -1, 3, -1, -1, 3 };	/* one triangle covers the viewport */
	glGenVertexArrays(1, &a4k_vao);
	glBindVertexArray(a4k_vao);
	glGenBuffers(1, &a4k_vbo);
	glBindBuffer(GL_ARRAY_BUFFER, a4k_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(tri), tri, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, (void *)0);
	glEnableVertexAttribArray(0);
	glGenFramebuffers(1, &a4k_fbo);
	a4k_state = 1;
	printf("video: Anime4K picture enlargement ready (%d passes, %.0f ms)\n", A4K_PASSES,
		   (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC);
	return 1;
}

static GLuint a4k_texture(int w, int h, GLenum fmt, GLint filter, const void *rgba)
{
	GLuint t;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	glTexImage2D(GL_TEXTURE_2D, 0, (GLint)fmt, w, h, 0, GL_RGBA, fmt == GL_RGBA16F ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, rgba);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return t;
}

/* the picture rgba (w x h, its colour; alpha not used) enlarged 2^runs times into texture id
   (replaced; 0: a new one), RGBA8; its alpha from alpha (the enlarged size, one byte a texel) or
   opaque when 0; with alpha, orig (w x h) gives the colour where alpha is nothing. Returns 0
   when Anime4K failed (id is then left alone) */
unsigned gl_a4k_upscale(unsigned id, u32 w, u32 h, const u32 *rgba, int runs, const u8 *alpha, const u32 *orig)
{
	if (runs < 1 || !a4k_ready())
		return 0;
	state_invalidate();
	/* the frame's state, put back at the end */
	GLint draw_fb, read_fb, viewport[4], active, unit_tex[16];
	GLboolean mask[4];
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fb);
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fb);
	glGetIntegerv(GL_VIEWPORT, viewport);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
	glGetBooleanv(GL_COLOR_WRITEMASK, mask);
	for (int i = 0; i < 16; i++)
	{
		glActiveTexture(GL_TEXTURE0 + i);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &unit_tex[i]);
	}
	const GLboolean depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND), stencil = glIsEnabled(GL_STENCIL_TEST),
					cull = glIsEnabled(GL_CULL_FACE), scissor = glIsEnabled(GL_SCISSOR_TEST);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	glDisable(GL_STENCIL_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_SCISSOR_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glBindVertexArray(a4k_vao);
	glBindFramebuffer(GL_FRAMEBUFFER, a4k_fbo);

	/* the textures by name: MAIN and what the passes save */
	enum { MAXTEX = 40 };
	const char *name[MAXTEX];
	GLuint tex[MAXTEX];
	int ntex = 1, mw = (int)w, mh = (int)h;
	name[0] = "MAIN";
	tex[0] = a4k_texture(mw, mh, GL_RGBA8, GL_LINEAR, rgba);
	for (int r = 0; r < runs; r++)
		for (int i = 0; i < A4K_PASSES; i++)
		{
			const A4kPass *ps = &a4k_passes[i];
			const int ow = ps->x2 ? mw * 2 : mw, oh = ps->x2 ? mh * 2 : mh;
			const GLuint out = a4k_texture(ow, oh, GL_RGBA16F, ps->x2 ? GL_LINEAR : GL_NEAREST, 0);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out, 0);
			glViewport(0, 0, ow, oh);
			glUseProgram(a4k_prog[i]);
			for (int b = 0; b < ps->nbind; b++)
			{
				GLuint t = 0;
				for (int k = 0; k < ntex; k++)
					if (!strcmp(name[k], ps->bind[b]))
						t = tex[k];
				glActiveTexture(GL_TEXTURE0 + b);
				glBindTexture(GL_TEXTURE_2D, t);
			}
			glDrawArrays(GL_TRIANGLES, 0, 3);
			int k = 0;	/* saved under its name, in place of the earlier one */
			while (k < ntex && strcmp(name[k], ps->save))
				k++;
			if (k < ntex)
				glDeleteTextures(1, &tex[k]);
			else if (ntex < MAXTEX)
				ntex++;
			name[k] = ps->save;
			tex[k] = out;
			if (ps->x2)
				mw = ow, mh = oh;
		}
	/* MAIN into the picture's texture: colour clamped, opaque */
	const GLuint old = id;
	if (id)
		glDeleteTextures(1, &id);
	id = a4k_texture(mw, mh, GL_RGBA8, GL_LINEAR, 0);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, id, 0);
	glViewport(0, 0, mw, mh);
	glUseProgram(a4k_out_prog);
	GLuint atex = 0, otex = 0;
	if (alpha)
	{
		otex = a4k_texture((int)w, (int)h, GL_RGBA8, GL_NEAREST, orig);
		glActiveTexture(GL_TEXTURE2);
		glBindTexture(GL_TEXTURE_2D, otex);
		glGenTextures(1, &atex);
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, atex);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, mw, mh, 0, GL_RED, GL_UNSIGNED_BYTE, alpha);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	}
	glUniform1i(glGetUniformLocation(a4k_out_prog, "has_alpha"), alpha != 0);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, tex[0]);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	if (atex)
		glDeleteTextures(1, &atex);
	if (otex)
		glDeleteTextures(1, &otex);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
	for (int k = 0; k < ntex; k++)
		glDeleteTextures(1, &tex[k]);

	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw_fb);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read_fb);
	glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
	glColorMask(mask[0], mask[1], mask[2], mask[3]);
	for (int i = 0; i < 16; i++)
	{
		glActiveTexture(GL_TEXTURE0 + i);
		glBindTexture(GL_TEXTURE_2D, old && (GLuint)unit_tex[i] == old ? 0 : (GLuint)unit_tex[i]);	/* not a deleted name */
	}
	glActiveTexture((GLenum)active);
	glUseProgram(prog);
	glBindVertexArray(vao);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	if (depth) glEnable(GL_DEPTH_TEST);
	if (blend) glEnable(GL_BLEND);
	if (stencil) glEnable(GL_STENCIL_TEST);
	if (cull) glEnable(GL_CULL_FACE);
	if (scissor) glEnable(GL_SCISSOR_TEST);
	return id;
}

/* ---- input ------------------------------------------------------------------------------ */
/* keyboard map: Dreamcast button bits and their keys; M1_KEYS="up=Up,a=Z,..." (SDL key names,
   from [keys] in voldorium.ini) replaces any of the defaults */
static struct { const char *name; u32 bit; SDL_Scancode key; } keymap[] = {
	{ "up", 0x0010, SDL_SCANCODE_UP }, { "down", 0x0020, SDL_SCANCODE_DOWN },
	{ "left", 0x0040, SDL_SCANCODE_LEFT }, { "right", 0x0080, SDL_SCANCODE_RIGHT },
	{ "a", 0x0004, SDL_SCANCODE_Z }, { "b", 0x0002, SDL_SCANCODE_X },
	{ "x", 0x0400, SDL_SCANCODE_A }, { "y", 0x0200, SDL_SCANCODE_S },
	{ "start", 0x0008, SDL_SCANCODE_RETURN },
	{ "l", 0x1000, SDL_SCANCODE_Q }, { "r", 0x2000, SDL_SCANCODE_W },	/* triggers (maple.c) */
};

static void load_keymap(void)
{
	const char *e = getenv("M1_KEYS");
	while (e && *e)
	{
		char name[16], key[48];
		const char *comma = strchr(e, ',');
		const size_t len = comma ? (size_t)(comma - e) : strlen(e);
		char item[80];
		snprintf(item, sizeof(item), "%.*s", (int)(len < 79 ? len : 79), e);
		if (sscanf(item, "%15[^=]=%47[^,]", name, key) == 2)
			for (unsigned i = 0; i < sizeof(keymap) / sizeof(keymap[0]); i++)
				if (!strcmp(keymap[i].name, name))
				{
					const SDL_Scancode sc = SDL_GetScancodeFromName(key);
					if (sc != SDL_SCANCODE_UNKNOWN)
						keymap[i].key = sc;
					else
						printf("keys: unknown key name \"%s\" for %s\n", key, name);
				}
		e = comma ? comma + 1 : 0;
	}
}

void config_set(const char *section, const char *key, const char *value);
void config_save(void);
int video_text_sharp(void);

static int esc_confirmed(void);

void video_poll(void)
{
	if (!video_enabled())
		return;
	static int keys_loaded;
	if (!keys_loaded)
	{
		load_keymap();
		keys_loaded = 1;
	}
	/* the mouse cursor hides after 2 s without moving, in a window and full screen (issue #21);
	   the game has no use for it */
	static Uint32 moved;
	static int shown = 1;
	SDL_Event e;
	while (SDL_PollEvent(&e))
	{
		if (e.type == SDL_QUIT)
			m1_stop("window closed");
		if (e.type == SDL_MOUSEMOTION)
		{
			moved = SDL_GetTicks();
			if (!shown)
				SDL_ShowCursor(SDL_ENABLE), shown = 1;
		}
		if (e.type == SDL_KEYDOWN && !e.key.repeat)
		{
			const SDL_Keycode k = e.key.keysym.sym;
			if (k == SDLK_F11 || (k == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT)))
			{
				video_toggle_fullscreen();	/* remembered in voldorium.ini */
			}
			else if (k == SDLK_F12)
				player_shot = 1;	/* saved after the next frame (player_screenshot) */
			else if (k == SDLK_ESCAPE && !esc_confirmed())
				;	/* the first press only shows "Press Esc again to quit" (issue #16) */
			else if (k == SDLK_ESCAPE && !getenv("M1_XR"))
			{ /* in headset mode a stray Esc must never kill the session */
				if (getenv("M1_NET_PRELUDE"))
				{
					void online_return(const char *why);
					online_return("");	/* a lobby match: Esc leaves it, back to the game */
				}
				m1_stop("quit (Esc)");
			}
		}
		if (e.type == SDL_CONTROLLERDEVICEADDED)
			pad_added(e.cdevice.which);
		if (e.type == SDL_CONTROLLERDEVICEREMOVED)
			pad_removed(e.cdevice.which);
	}
	if (shown && SDL_GetTicks() - moved > 2000)
		SDL_ShowCursor(SDL_DISABLE), shown = 0;
	const u8 *k = SDL_GetKeyboardState(0);
	u32 b = 0;
	for (unsigned i = 0; i < sizeof(keymap) / sizeof(keymap[0]); i++)
		if (k[keymap[i].key] && !(keymap[i].bit == 0x0008 && (SDL_GetModState() & KMOD_ALT)))
			b |= keymap[i].bit;
	b |= pad_bits(pads[0]);
	buttons_b = pad_bits(pads[1]);
	buttons = b;
}

u32 video_buttons(void) { return buttons; }
u32 video_buttons_b(void) { return buttons_b; }
int video_port_b(void) { static int forced = -1; if (forced < 0) forced = getenv("M1_PORT_B") != 0; return pads[1] != 0 || forced; }	/* M1_PORT_B: tests, an idle player 2 */

/* netplay status in the window title (netplay.c); also pumps events while waiting */
void video_title(const char *status)
{
	if (!video_enabled())
		return;
	char t[256];
	snprintf(t, sizeof(t), "Voldorium ver. " VOLDORIUM_VERSION "%s%s", status && status[0] ? " - " : "", status ? status : "");
	SDL_SetWindowTitle(win, t);
	SDL_PumpEvents();
}

/* ---- drawing ---------------------------------------------------------------------------- */
static const GLenum blend_src[8] = { GL_ZERO, GL_ONE, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR,
									 GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA };
static const GLenum blend_dst[8] = { GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR,
									 GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA };
/* PowerVR compares 1/w (greater = nearer); GL depth here grows with distance */
static const GLenum depth_func[8] = { GL_NEVER, GL_GREATER, GL_EQUAL, GL_GEQUAL, GL_LESS, GL_NOTEQUAL, GL_LEQUAL, GL_ALWAYS };

/* a vertex the PowerVR cannot set a triangle up from: not finite, or the game's "behind the
   camera" value 1e30 (the character select's light streaks have both). Such triangles reach
   far off screen, and how the GPU clips them depends on its precision: some drew them as black
   streaks across the picture. The PowerVR draws nothing for them */
static float xr3d_clip_iw = 1.0f / 1.5f;	/* M1_XR_CLIPCUT=m: corners nearer than m metres (default 1.5) */
static int xr3d_clipcut;	/* draw_lists: this polygon is lava/water whose game code cuts it near its camera */
static int vert_bad(const TaVert *t)
{
	/* VR eye, lava/water: the corners the game made by cutting at its camera's near plane (1/w
	   fixed near 3.8) land in the wrong place in 3D (streaks over the platform): their
	   triangles are left out, the rest of the polygon stays */
	if (xr3d_clipcut && t->z > xr3d_clip_iw)
		return 1;
	/* a negative 1/w: a vertex behind the game camera rebuilt for VR (m1.c vr_mesh_behind); the
	   flat picture drops it as it did the projector's infinities, the eyes keep it */
	return !(fabsf(t->x) < 1e20f && fabsf(t->y) < 1e20f && fabsf(t->z) < 1e20f) || (signbit(t->z) && !xr3d_on);
}

/* a polygon's strip, without the triangles that have a bad vertex */
static void draw_strip(const TaCtx *c, const TaPoly *p)
{
	int bad = 0;
	for (u32 k = 0; k < p->count && !bad; k++)
		bad = vert_bad(&c->v[p->first + k]);
	if (!bad)
	{
		glDrawArrays(GL_TRIANGLE_STRIP, (GLint)p->first, (GLsizei)p->count);
		return;
	}
	for (u32 k = 0; k + 2 < p->count; k++)
	{
		const TaVert *t = &c->v[p->first + k];
		if (vert_bad(t) || vert_bad(t + 1) || vert_bad(t + 2))
			continue;
		glFrontFace(k & 1 ? GL_CW : GL_CCW);	/* every other triangle of a strip is wound the other way */
		glDrawArrays(GL_TRIANGLE_STRIP, (GLint)(p->first + k), 3);
	}
	glFrontFace(GL_CCW);
}

/* Drawing state, as a value: each polygon's state is worked out first (state_for), then only
   what differs from the state in force is sent to OpenGL (state_apply). The same draws in the
   same order, without the ~20 state calls per polygon that cost the Steam Deck about 4 ms per
   fight frame (issue #19: frames over 17.5 ms went from 34% to 3%). Draws wait in a batch until
   the state changes; one glMultiDrawArrays per batch made no difference on the Deck and was
   slower on NVIDIA's Windows driver, so a batch is separate glDrawArrays. */
int xr3d_aniso = 8;	/* VR eyes: texture anisotropy (xr.c speed test M1_XR_BENCH lowers it) */
typedef struct
{
	GLenum depth_func;
	int depth_mask;
	int cull;				/* 0 off, else GL_FRONT / GL_BACK */
	int blend;
	GLenum bsrc, bdst;
	int flags, fog, mode;	/* mode -1: untextured */
	float alpha_ref, fog_col[3];
	int stencil, stencil_ref;
	int nocolor;			/* VR ROOM's invisible floor: depth and stencil only */
	int holeonly;			/* VR depth layer: 0 flat (whole range), 1 real geometry, 2 the lava/water fill
							   (only over the backdrop or nothing), 3 the sky/water backdrop (xr3d_depth_range) */
	unsigned tex;			/* textured: the texture and its sampling */
	GLint filt, wrap_s, wrap_t;
	GLint minf, aniso;		/* minifying filter (VR eyes: with the smaller levels) and anisotropy */
	float xmap[2], umap[2];
	int scissor, sc[4];
} PolyState;
static PolyState st_cur;
static int st_valid;		/* st_cur is what OpenGL has (0 after anything else touched it) */
static GLint *b_first;
static GLsizei *b_count;
static u32 b_n, b_cap;

static u32 gp_flush[6];
/* M1_GPUPROF=2: each batch timed on the GPU (gp_batch_begin/end, below the profiler) */
static void gp_batch_begin(void);
static void gp_batch_end(void);
static void batch_flush(void)
{
	gp_flush[0]++;
	if (b_n)
		gp_batch_begin();
	for (u32 i = 0; i < b_n; i++)
		glDrawArrays(GL_TRIANGLE_STRIP, b_first[i], b_count[i]);
	if (b_n)
		gp_batch_end();
	b_n = 0;
}
static u32 gp_batch_tcw, gp_batch_tsp, gp_batch_isp, gp_batch_list;	/* the first polygon's, for M1_GPUPROF=2 */
static void batch_add(u32 first, u32 count)
{
	if (b_n == b_cap)
	{
		b_cap = b_cap ? b_cap * 2 : 1024;
		b_first = realloc(b_first, b_cap * sizeof(*b_first));
		b_count = realloc(b_count, b_cap * sizeof(*b_count));
	}
	b_first[b_n] = (GLint)first;
	b_count[b_n++] = (GLsizei)count;
}
/* drawn polygons wait in the batch: anything that changes OpenGL state or a texture's
   contents sends them first and makes the state cache start over */
static void state_invalidate(void)
{
	batch_flush();
	glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);	/* only the polygons' own state turns it on */
	st_valid = 0;
}

/* this frame's hi-res background pieces (hibg_update): the texture for polygon i of hb_base */
u64 tex_content_id(u32 tcw, u32 tsp);
u64 render_count(void);
static const TaPoly *hb_base;
static u32 hb_n;
static GLuint *hb_poly;
#define HB_WAIT (~(GLuint)0)	/* hb_poly: a piece whose picture is not made yet */
#define HB_PIC (~(GLuint)1)		/* hb_poly: a flat picture drawn by code with no 2D class, in front of
								   the layer (the VS loading screen's portraits): enlarged like 2D */
static u8 *bg_layer;	/* this frame's 4:3 background layer (side_fill) */

static int xr3d_skyhi(void)
{
	static int on = -1;
	if (on < 0)
		on = getenv("M1_XR_SKYHI") ? atoi(getenv("M1_XR_SKYHI")) : 1;
	return on;
}
/* VR eyes: depth layers, front to back: real geometry, then the lava/water fill (a flat sheet
   that only shows where nothing real was drawn), then the sky/water backdrop. The backdrop writes
   depth inside its own layer again, so its panorama hides the water bowl's walls behind it (teal
   blocks on Proving Grounds) without ever covering the floor or the fill.
   M1_XR_SKYLAYER=0: the backdrop without depth writes (old). The backdrop is pinned to one depth
   (its own depths are too close together at 2-3 km to sort) and drawn in the game's order */
static int xr3d_skylayer(void)
{
	static int on = -1;
	if (on < 0)
		on = getenv("M1_XR_SKYLAYER") ? atoi(getenv("M1_XR_SKYLAYER")) : 1;
	return on;
}
static int skydepth_old(void) { return !xr3d_skylayer(); }
static void xr3d_depth_range(int layer)
{
	if (layer == 1)
		glDepthRange(0.0, 0.998);
	else if (layer == 2)
		glDepthRange(0.999, 0.999);
	else if (layer == 3)
		glDepthRange(0.9995, 0.9995);	/* the backdrop, flat at one depth: drawn in the game's order */
	else if (layer == 4)
		glDepthRange(0.9998, 0.9998);	/* its water walls: only in the panorama's gaps */
	else
		glDepthRange(0.0, 1.0);
}
static void state_for(const TaPoly *p, int list, PolyState *s)
{
	memset(s, 0, sizeof(*s));
	const u32 isp = p->isp, tsp = p->tsp;
	const int textured = (isp >> 25) & 1;
	s->depth_func = depth_func[(isp >> 29) & 7];
	s->depth_mask = ((isp >> 26) & 1) ? 0 : 1;
	s->nocolor = p->owner == XR3D_ROOMFLOOR_OWNER;
	/* the lava/water fill is a flat sheet; the game's surface rolls (waves), so at its real
	   height the sheet poked through the real lava over large areas (smooth streaky orange
	   instead of the lava's ripples). It only fills holes now: drawn at the far end of the depth
	   range, where the depth is still the cleared 1.0, without writing depth. M1_XR_FILLBACK=0:
	   at its real depth (old) */
	static int fillback = -1;
	if (fillback < 0)
		fillback = getenv("M1_XR_FILLBACK") ? atoi(getenv("M1_XR_FILLBACK")) : 1;
	const int bc40_world = xr3d_on && p->owner == 0x8c03bc40u && sf_ctx && xr3d_bc40_world(sf_ctx, p);
	s->holeonly = !xr3d_on ? 0 : fillback && p->owner == XR3D_FILL_OWNER ? 2 : p->owner == 0x8c03bc40u && !bc40_world && xr3d_skylayer() ? (sf_ctx && xr3d_water_wall(sf_ctx, p) ? 4 : 3) : 1;
	if (s->holeonly == 2 || s->holeonly == 4)
		s->depth_func = GL_LEQUAL, s->depth_mask = 0;
	else if (s->holeonly == 3)
		s->depth_func = GL_LEQUAL, s->depth_mask = 1;
	/* VR eyes: the sky/water backdrop faces the camera and is not in the world; writing depth,
	   its water part hid the lava/water fill and the floor near it (grey slabs). It only goes
	   behind real geometry, as in the flat picture. M1_XR_SKYDEPTH=1: as the game set it */
	static int skydepth = -1;
	if (skydepth < 0)
		skydepth = getenv("M1_XR_SKYDEPTH") ? atoi(getenv("M1_XR_SKYDEPTH")) : 0;
	if (xr3d_on && !skydepth && p->owner == 0x8c03bc40u && !bc40_world)
		s->depth_mask = 0;	/* (the sky layer below sets its own) */
	/* ISP culling mode (28-27): 2 and 3 cull one winding (the game relies on it for polygons
	   with vertices behind the camera); 1 (cull if small) is not modelled */
	const int cull = (isp >> 27) & 3;
	if (cull >= 2 && !p->sprite)
		s->cull = cull == 2 ? GL_FRONT : GL_BACK;
	if (list == 2)
	{
		s->blend = 1;
		s->bsrc = blend_src[(tsp >> 29) & 7];
		s->bdst = blend_dst[(tsp >> 26) & 7];
	}
	s->flags = ((tsp >> 20) & 1) | (((tsp >> 19) & 1) << 1) | (((isp >> 24) & 1) << 2);
	s->alpha_ref = list == 4 ? (float)(hw_reg(0x005f811c) & 255) : -1.0f;
	s->fog = (int)((tsp >> 22) & 3);
	{
		const u32 fc = hw_reg(0x005f80b4);	/* FOG_COL_VERT */
		s->fog_col[0] = ((fc >> 16) & 255) / 255.0f;
		s->fog_col[1] = ((fc >> 8) & 255) / 255.0f;
		s->fog_col[2] = (fc & 255) / 255.0f;
	}
	/* opaque and punch-through polygons mark whether modifier volumes shade them (stencil
	   bit 7, from PCW bit 7) */
	if (list != 2)
	{
		s->stencil = 1;
		s->stencil_ref = p->shadow ? 0x80 : 0;
	}
	if (!textured)
	{
		s->mode = -1;
		return;
	}
	s->mode = (tsp >> 6) & 3;
	GLint filt = ((tsp >> 13) & 3) ? GL_LINEAR : GL_NEAREST;
	/* text and other point-sampled 2D drawn above 640x480 would show each texel as a block: it
	   gets the texture upscaled by Scale2x (tex.c tex_get_hi) and bilinear filtering, so the
	   shapes stay the same size with smooth edges; punch-through then keeps texels at least half
	   opaque, as the filtered edges fall between the two. M1_SMOOTH2D=0 ([video] text = sharp):
	   off. */
	const int tm = video_text_mode(), smooth = tm < 2 ? 2 - tm : 0, pictures = video_portraits();	/* smooth: 2 HI-RES, 1 SMOOTH; pictures: [video] portraits (tex.c) */
	int hi = 1, hb = 0;
	unsigned rep;
	float uv[4] = { 1e30f, 1e30f, -1e30f, -1e30f };	/* the polygon's texture coordinates: u0 v0 u1 v1 */
	if (sf_v)
		for (u32 k = 0; k < p->count; k++)
		{
			const TaVert *v = &sf_v[p->first + k];
			uv[0] = v->u < uv[0] ? v->u : uv[0], uv[1] = v->v < uv[1] ? v->v : uv[1];
			uv[2] = v->u > uv[2] ? v->u : uv[2], uv[3] = v->v > uv[3] ? v->v : uv[3];
		}
	if ((rep = tex_get_rep(p->tcw, tsp, sf_v && p->count ? uv : 0)))
	{
		s->tex = rep;	/* replacement art (tex.c) */
		filt = GL_LINEAR;
	}
	else if (hb_n && p >= hb_base && p < hb_base + hb_n && hb_poly[p - hb_base] == HB_WAIT)
		s->tex = tex_get(p->tcw, tsp);
	else if (hb_n && p >= hb_base && p < hb_base + hb_n && hb_poly[p - hb_base] && hb_poly[p - hb_base] != HB_PIC)
	{
		s->tex = hb_poly[p - hb_base];	/* a piece of the hi-res background (hibg_update) */
		filt = GL_LINEAR;
		hb = 1;
	}
	else if ((smooth || pictures) && tgt_w == 640 && vp_h > 600 &&
			 ((p->cls >= M1_2D_HUD && p->cls <= M1_2D_SCREEN) ||
			  (hb_n && p >= hb_base && p < hb_base + hb_n && (bg_layer[p - hb_base] || hb_poly[p - hb_base] == HB_PIC))))
		/* 2D, or a picture of a 4:3 background layer drawn by other code (the loading screens'
		   portraits) */
	{
		int edge = 0;
		s->tex = tex_get_hi(p->tcw, tsp, &hi, &edge, smooth, pictures);
		if (hi > 1)
		{
			filt = GL_LINEAR;
			/* an enlarged cut-out (text): its edge drawn one screen pixel wide, as coverage
			   under MSAA (decal mode uses the texture's alpha as colour, so not there) */
			if (edge && s->mode != 2 && !(s->flags & 2))
				s->flags |= list == 4 && frame_samples > 0 ? 8 | 16 : 8;
			if (list == 4 && (hw_reg(0x005f811c) & 255) > 128)
				s->alpha_ref = 128.0f;
		}
	}
	else if (xr3d_on && pictures && p->cls == 0 && xr3d_skyhi() &&
			 (p->owner == 0x8c03bc40u || p->owner == 0x8c03bd7eu || p->owner == 0x8c03be92u))	/* sky, scenery */
	{
		/* VR eyes: the sky backdrop and the scenery (cliffs, buildings) fill the view there, so
		   their low-res textures are enlarged
		   (Anime4K x4 / x2 for opaque textures, cached; tex.c tex_get_hi). HI-RES PICTURES OFF
		   or M1_XR_SKYHI=0: plain */
		int edge = 0;
		s->tex = tex_get_hi(p->tcw, tsp, &hi, &edge, 0, 1);
		if (hi > 1)
			filt = GL_LINEAR;
	}
	else
		s->tex = tex_get(p->tcw, tsp);
	s->filt = filt;
	s->minf = filt, s->aniso = 1;
	if (xr3d_on && filt == GL_LINEAR && tex_has_mips(s->tex))
		s->minf = GL_LINEAR_MIPMAP_LINEAR, s->aniso = xr3d_aniso;
	s->wrap_s = ((tsp >> 16) & 1) ? GL_CLAMP_TO_EDGE : ((tsp >> 18) & 1) ? GL_MIRRORED_REPEAT : GL_REPEAT;
	s->wrap_t = ((tsp >> 15) & 1) ? GL_CLAMP_TO_EDGE : ((tsp >> 17) & 1) ? GL_MIRRORED_REPEAT : GL_REPEAT;
	if (hb)
		s->wrap_s = s->wrap_t = GL_CLAMP_TO_EDGE;	/* its edges continue in the next piece, not around */
}

/* make OpenGL's state s, sending only what differs from st_cur (everything when !st_valid);
   the batch must be empty; view: also the x / u mapping and the scissor box */
static void state_apply(const PolyState *s, int view)
{
	const PolyState *c = &st_cur;
	const int all = !st_valid;
	if (all || s->depth_func != c->depth_func)
		glDepthFunc(s->depth_func);
	if (all || s->depth_mask != c->depth_mask)
		glDepthMask(s->depth_mask ? GL_TRUE : GL_FALSE);
	if (all || s->holeonly != c->holeonly)
		xr3d_depth_range(s->holeonly);
	if (all || s->nocolor != c->nocolor)
		glColorMask(!s->nocolor, !s->nocolor, !s->nocolor, !s->nocolor);
	if (all || s->cull != c->cull)
	{
		if (s->cull)
		{
			glEnable(GL_CULL_FACE);
			glCullFace((GLenum)s->cull);
		}
		else
			glDisable(GL_CULL_FACE);
	}
	if (all || s->blend != c->blend || s->bsrc != c->bsrc || s->bdst != c->bdst)
	{
		if (s->blend)
		{
			glEnable(GL_BLEND);
			/* VR eyes: the alpha is coverage for the passthrough (MR / ROOM): a translucent
			   effect only adds to it, it never makes what is behind it see-through (flicker) */
			if (xr3d_on || xr3d_hud)
				glBlendFuncSeparate(s->bsrc, s->bdst, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
			else
				glBlendFunc(s->bsrc, s->bdst);
		}
		else
			glDisable(GL_BLEND);
	}
	if (all || s->flags != c->flags)
		glUniform1i(u_flags, s->flags);
	if (all || (s->flags & 16) != (c->flags & 16))
	{
		if (s->flags & 16)
			glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
		else
			glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
	}
	if (all || s->alpha_ref != c->alpha_ref)
		glUniform1f(u_alpha_ref, s->alpha_ref);
	if (all || s->fog != c->fog)
		glUniform1i(u_fog, s->fog);
	if (all || memcmp(s->fog_col, c->fog_col, sizeof(s->fog_col)))
		glUniform3f(u_fog_col, s->fog_col[0], s->fog_col[1], s->fog_col[2]);
	if (all || s->stencil != c->stencil || s->stencil_ref != c->stencil_ref)
	{
		if (s->stencil)
		{
			glEnable(GL_STENCIL_TEST);
			glStencilMask(0x80);
			glStencilFunc(GL_ALWAYS, s->stencil_ref, 0xff);
			glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
		}
		else
			glDisable(GL_STENCIL_TEST);
	}
	if (all || s->mode != c->mode)
		glUniform1i(u_mode, s->mode);
	/* a texture keeps its own sampling settings: all of them when the texture changes */
	if (s->tex && (all || s->tex != c->tex))
	{
		glBindTexture(GL_TEXTURE_2D, s->tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, s->minf);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, s->filt);
		glTexParameterf(GL_TEXTURE_2D, 0x84FE /* MAX_ANISOTROPY */, (float)s->aniso);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, s->wrap_s);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, s->wrap_t);
	}
	else if (s->tex)
	{
		if (s->filt != c->filt || s->minf != c->minf)
		{
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, s->minf);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, s->filt);
		}
		if (s->aniso != c->aniso)
			glTexParameterf(GL_TEXTURE_2D, 0x84FE, (float)s->aniso);
		if (s->wrap_s != c->wrap_s)
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, s->wrap_s);
		if (s->wrap_t != c->wrap_t)
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, s->wrap_t);
	}
	if (view && (all || memcmp(s->xmap, c->xmap, sizeof(s->xmap))))
		glUniform2f(u_xmap, s->xmap[0], s->xmap[1]);
	if (view && (all || memcmp(s->umap, c->umap, sizeof(s->umap))))
		glUniform2f(u_umap, s->umap[0], s->umap[1]);
	if (view && (all || s->scissor != c->scissor || memcmp(s->sc, c->sc, sizeof(s->sc))))
	{
		if (s->scissor)
		{
			glEnable(GL_SCISSOR_TEST);
			glScissor(s->sc[0], s->sc[1], s->sc[2], s->sc[3]);
		}
		else
			glDisable(GL_SCISSOR_TEST);
	}
	/* an untextured polygon leaves the bound texture and its settings as they were */
	const PolyState prev = st_cur;
	st_cur = *s;
	if (!s->tex && !all)
		st_cur.tex = prev.tex, st_cur.filt = prev.filt, st_cur.wrap_s = prev.wrap_s, st_cur.wrap_t = prev.wrap_t;
	st_valid = 1;
}

/* one polygon's state, all of it, outside the batched drawing (side_fill) */
static void set_state(const TaPoly *p, int list)
{
	PolyState s;
	state_for(p, list, &s);
	st_valid = 0;
	state_apply(&s, 0);
	st_valid = 0;
}

/* background plane colour: ISP_BACKGND_T (005F808C) points into the parameter buffer at
   PARAM_BASE: ISP, TSP, TCW, then 3 vertices of 3 + skip words; colour of the first vertex */
static u32 background_colour(void)
{
	const u32 bg = hw_reg(0x005f808c), base = hw_reg(0x005f8020) & 0x7fffff;
	const u32 addr = base + ((bg >> 3) & 0x1fffff) * 4;
	const u32 isp = vram_rd32_map32(addr);
	const u32 colword = 3 + 3 + (((isp >> 25) & 1) ? 2 : 0);
	return vram_rd32_map32(addr + colword * 4);
}

/* F12: the next finished picture (at the drawing resolution, without the window's bars) as
   screenshots/Voldorium <date> <time>.png next to the executable. Xbox Game Bar captures nothing
   from this OpenGL window, so the game takes its own (issue #10). */
static void player_screenshot(int w, int h)
{
	u8 *px = malloc((size_t)w * h * 3), *top = malloc((size_t)w * h * 3);
	if (!px || !top)
	{
		free(px), free(top);
		return;
	}
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	m1_read_rgb(0, 0, w, h, px);
	for (int y = 0; y < h; y++)
		memcpy(top + (size_t)y * w * 3, px + (size_t)(h - 1 - y) * w * 3, (size_t)w * 3);
	const char *config_exe_dir(void);
	int png_write_rgb(const char *path, const u8 *rgb, u32 w, u32 h);
	char dir[1100], path[1200];
	snprintf(dir, sizeof(dir), "%s/screenshots", config_exe_dir());
#ifdef _WIN32
	CreateDirectoryA(dir, 0);
#else
	mkdir(dir, 0755);
#endif
	const time_t now = time(0);
	char stamp[32];
	strftime(stamp, sizeof(stamp), "%Y-%m-%d %H-%M-%S", localtime(&now));
	snprintf(path, sizeof(path), "%s/Voldorium %s.png", dir, stamp);
	for (int k = 2; k < 100; k++)
	{
		FILE *f = fopen(path, "rb");	/* two in one second: "... (2).png" */
		if (!f)
			break;
		fclose(f);
		snprintf(path, sizeof(path), "%s/Voldorium %s (%d).png", dir, stamp, k);
	}
	const int ok = png_write_rgb(path, top, (u32)w, (u32)h);
	printf("screenshot %s (%dx%d): %s\n", path, w, h, ok ? "saved" : "could not be written");
	free(px), free(top);
}

static void screenshot(u64 n, int w, int h)
{
	static u8 *px;
	px = realloc(px, (size_t)w * h * 3);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	m1_read_rgb(0, 0, w, h, px);
	char name[64];
	snprintf(name, sizeof(name), "shot_%llu.ppm", (unsigned long long)n);
	FILE *f = fopen(name, "wb");
	fprintf(f, "P6\n%d %d\n255\n", w, h);
	for (int y = h - 1; y >= 0; y--)
		fwrite(px + (size_t)y * w * 3, 1, (size_t)w * 3, f);
	fclose(f);
	printf("saved %s (%dx%d)\n", name, w, h);
}

/* ---- widescreen (sc/docs/phase3-widescreen.md; 2D is never stretched) --------------------
 * The port is 16:9 only: the 640x480 virtual screen is shown across a 16:9 picture. 3D gets its
 * proportions from the game's g_aspect_scale_x = 0.75 (hw.c), so it is drawn full width
 * (Hor+). Flat (constant-depth) polygons drawn by known 2D code are compressed by 0.75 about
 * an anchor: in a fight the HUD and battle text by their position (centre x below 280 -> 0,
 * above 360 -> 640, else centre 320; [video] hud = middle / 4:3 move the sides in, side_anchor;
 * text by the extent of its whole run of glyphs, so one string
 * is never split between anchors; pieces inside a window, such as the practice menus, take the
 * window's anchor); on all other screens about the centre (pillarbox). Untextured full-width
 * fills stretch. Tiled layers (menu_bg_scroll_draw: the menu wallpaper, which wraps every 1024
 * virtual pixels, and the options menu's logos, which repeat every 256) are compressed like
 * other 2D and repeated one or more periods to either side, so they fill the width without
 * distortion. */
/* text runs of the frame being drawn: consecutive 2D primitives of one group on one line with
   no gap wider than a few characters (one call can draw a whole HUD line, e.g. "STAGE 1",
   the elapsed time and "INSERT COIN") */
static u32 *run_of, run_cap, nruns;
static float *run_x0, *run_x1;

static void text_runs(const TaCtx *c)
{
	if (c->np > run_cap)
	{
		run_cap = c->np;
		run_of = realloc(run_of, run_cap * sizeof(*run_of));
		run_x0 = realloc(run_x0, run_cap * sizeof(*run_x0));
		run_x1 = realloc(run_x1, run_cap * sizeof(*run_x1));
	}
	nruns = 0;
	u16 grp = 0;
	float cy = 0;
	for (u32 i = 0; i < c->np; i++)
	{
		const TaPoly *p = &c->p[i];
		run_of[i] = ~0u;
		if (p->cls != M1_2D_PRIM || p->count == 0)
			continue;
		float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
		for (u32 k = 0; k < p->count; k++)
		{
			const TaVert *t = &c->v[p->first + k];
			x0 = t->x < x0 ? t->x : x0;
			x1 = t->x > x1 ? t->x : x1;
			y0 = t->y < y0 ? t->y : y0;
			y1 = t->y > y1 ? t->y : y1;
		}
		const float y = (y0 + y1) / 2;
		const u32 r = nruns - 1;
		if (nruns && grp == p->grp && fabsf(y - cy) < 8 && x0 < run_x1[r] + 24 && x1 > run_x0[r] - 24)
		{
			run_x0[r] = x0 < run_x0[r] ? x0 : run_x0[r];
			run_x1[r] = x1 > run_x1[r] ? x1 : run_x1[r];
		}
		else
		{
			run_x0[nruns] = x0, run_x1[nruns] = x1, nruns++;
			grp = p->grp, cy = y;
		}
		run_of[i] = nruns - 1;
	}
}

/* fight overlays: flat polygons at a 2D depth. 2D is drawn at 1/w in the thousands (the HUD,
   menus, the practice panels); flat 3D sprites (particles) stay below 1. Some overlay pieces come
   from code that is not a known 2D function (class 0: the practice pause menu's window, the
   corners of the attack data panel), so the depth says what is 2D */
#define OVERLAY_Z 100.0f
static int is_overlay(float z0, float z1)
{
	return isfinite(z1) && z1 - z0 <= 1e-6f * (z1 > 1 ? z1 : 1) && z0 >= OVERLAY_Z;
}

/* fight windows (the practice pause menu, command list, attack data): overlay panels at least
   96x40 and not full width. Everything drawn over one takes that panel's anchor, so a window is
   placed as a whole instead of its pieces going to different anchors */
static u32 npanels, panel_cap;
static float (*panel)[4];	/* x0 x1 y0 y1 */

static void fight_panels(const TaCtx *c)
{
	npanels = 0;
	if (tgt_w != 640 || rd32(0x8c24a584) != 1)
		return;
	for (u32 i = 0; i < c->np; i++)
	{
		const TaPoly *p = &c->p[i];
		if (p->count == 0)
			continue;
		float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
		for (u32 k = 0; k < p->count; k++)
		{
			const TaVert *t = &c->v[p->first + k];
			x0 = t->x < x0 ? t->x : x0;
			x1 = t->x > x1 ? t->x : x1;
			y0 = t->y < y0 ? t->y : y0;
			y1 = t->y > y1 ? t->y : y1;
			z0 = t->z < z0 ? t->z : z0;
			z1 = t->z > z1 ? t->z : z1;
		}
		/* a window across the centre counts from 24 high: the mission battle's objective box is
		   52 high for two lines but about 30 for one, and below 40 its pieces went to the centre
		   and both sides in EDGES and MIDDLE (issue #21) */
		const int centred = x0 < 280 && x1 > 360;
		if (!is_overlay(z0, z1) || x1 - x0 < 96 || y1 - y0 < (centred ? 24 : 40) || (x0 <= 1 && x1 >= 639))
			continue;
		if (npanels == panel_cap)
		{
			panel_cap = panel_cap ? panel_cap * 2 : 16;
			panel = realloc(panel, panel_cap * sizeof(*panel));
		}
		panel[npanels][0] = x0, panel[npanels][1] = x1, panel[npanels][2] = y0, panel[npanels][3] = y1;
		npanels++;
	}
}

/* where fight HUD pieces left or right of centre go ([video] hud, M1_HUD, GRAPHICS menu): 4:3
   (where the original 4:3 picture has them, about the centre; the default, also for a
   voldorium.ini without the setting), middle (halfway) or edges (to the screen's sides).
   Drawing only: each player chooses their own, online too */
static int hud_mode = -1;	/* 0 edges, 1 middle, 2 4:3 */
int video_hud(void)
{
	if (hud_mode < 0)
	{
		const char *e = getenv("M1_HUD");
		hud_mode = e && !strcmp(e, "middle") ? 1 : e && !strcmp(e, "edges") ? 0 : 2;	/* default 4:3 */
	}
	return hud_mode;
}
void video_next_hud(void)
{
	static const char *const names[3] = { "edges", "middle", "4:3" };
	hud_mode = (video_hud() + 1) % 3;
	config_set("video", "hud", names[hud_mode]);
	config_save();
	setting_env("M1_HUD", names[hud_mode]);
}
/* [video] backgrounds (M1_BGMODE): 0 blur, 1 replace, 2 stretch (default), 3 black; see side_fill */
static int bg_mode = -1;
int video_backgrounds(void)
{
	if (bg_mode < 0)
	{
		const char *m = getenv("M1_BGMODE");
		bg_mode = m && !strcmp(m, "replace") ? 1 : m && !strcmp(m, "blur") ? 0 : m && !strcmp(m, "black") ? 3 : 2;
	}
	return bg_mode;
}

void video_next_backgrounds(void)
{
	static const int next[4] = { 3, 2, 0, 1 };	/* stretch, blur, black, replace, stretch... */
	static const char *const names[4] = { "blur", "replace", "stretch", "black" };
	bg_mode = next[video_backgrounds()];
	config_set("video", "backgrounds", names[bg_mode]);
	config_save();
	setting_env("M1_BGMODE", names[bg_mode]);
}

/* 2D text, the GRAPHICS menu's TEXT line: 0 HI-RES (enlarged with curved outlines and Anime4K
   colour, tex.c cut-outs), 1 ORIGINAL (the smooth text before 1.2.2, the cubic enlargement
   alone: lighter, for slower graphics), 2 SHARP (the original pixels). [video] text = smooth
   with fonts = 1 (default) or 0, or text = sharp; M1_SMOOTH2D=0: sharp, M1_HIFONTS=0: smooth */
static int text_mode = -1;
int video_text_mode(void)
{
	if (text_mode < 0)
		text_mode = getenv("M1_SMOOTH2D") && !atoi(getenv("M1_SMOOTH2D")) ? 2
				  : getenv("M1_HIFONTS") && !atoi(getenv("M1_HIFONTS")) ? 1 : 0;
	return text_mode;
}
int video_text_sharp(void) { return video_text_mode() == 2; }

void video_next_text(void)
{
	text_mode = (video_text_mode() + 1) % 3;
	config_set("video", "text", text_mode == 2 ? "sharp" : "smooth");
	if (text_mode < 2)
		config_set("video", "fonts", text_mode ? "0" : "1");
	config_save();
	setting_env("M1_SMOOTH2D", text_mode == 2 ? "0" : "1");
	setting_env("M1_HIFONTS", text_mode == 1 ? "0" : "1");
	tex_hi_reset();
}

/* [video] portraits (M1_A4K=0: off): opaque 2D pictures, the character select portraits,
   enlarged by Anime4K (a4k_upscale) instead of the cubic enlargement or the original pixels */
static int portraits = -1;
int video_portraits(void)
{
	if (portraits < 0)
		portraits = !getenv("M1_A4K") || atoi(getenv("M1_A4K")) != 0;
	return portraits;
}

void video_next_portraits(void)
{
	portraits = !video_portraits();
	config_set("video", "portraits", portraits ? "1" : "0");
	config_save();
	setting_env("M1_A4K", portraits ? "1" : "0");
	tex_hi_reset();
}

/* ---- first start: HI-RES PICTURES and TEXT HI-RES for the graphics card ----------------------
 * Both are made for a dedicated graphics card: each picture or font is enlarged once, when it
 * appears, which on integrated graphics (laptops, the Steam Deck) means a pause at each menu or
 * loading screen. When voldorium.ini does not say ([video] portraits, fonts; also not set in the
 * environment), they are chosen here once and written there, so the GRAPHICS menu shows them
 * and the player's own choice is never changed:
 *   off on the Steam Deck (its GPU, VANGOGH; Valve's board on Linux), integrated graphics by
 *   name (Intel apart from Arc A and B cards, AMD's "Radeon Graphics" and Vega APUs, software
 *   drivers), and when Anime4K takes over 40 ms on a 256x256 picture enlarged 4 times (10 ms
 *   on an RTX 4060: a card a quarter as fast still pauses only about 0.2 s per background);
 *   else on. M1_AUTOHW=deck|igpu|slow|fast (tests): that result. */
static int has(const char *s, const char *what) { return s && strstr(s, what) != 0; }

static const char *weak_by_name(const char *r)
{
	if (getenv("SteamDeck") && atoi(getenv("SteamDeck")))
		return "Steam Deck";
	if (has(r, "VANGOGH") || has(r, "Custom GPU 0405") || has(r, "Custom GPU 0932"))
		return "Steam Deck";
#ifndef _WIN32
	{
		char vendor[64] = "";
		FILE *f = fopen("/sys/devices/virtual/dmi/id/board_vendor", "r");
		if (f)
		{
			if (!fgets(vendor, sizeof(vendor), f))
				vendor[0] = 0;
			fclose(f);
		}
		if (!strncmp(vendor, "Valve", 5))
			return "Steam Deck";
	}
#endif
	if (has(r, "llvmpipe") || has(r, "softpipe") || has(r, "SwiftShader") || has(r, "Basic Render") || has(r, "GDI Generic"))
		return "software drawing";
	if ((has(r, "Intel") || has(r, "INTEL")) && !has(r, "Arc(TM) A") && !has(r, "Arc(TM) B") && !has(r, "Arc A") && !has(r, "Arc B"))
		return "integrated graphics";
	static const char *const apu[] = { "Radeon(TM) Graphics", "Radeon Graphics", "Vega", "RENOIR", "CEZANNE", "LUCIENNE",
									   "BARCELO", "REMBRANDT", "PHOENIX", "RAVEN", "PICASSO", "MENDOCINO", "RAPHAEL",
									   "STONEY", "CARRIZO", "GFX1103", "GFX1150", "780M", "760M", "740M", "680M", "660M",
									   "880M", "890M", "860M", "610M" };
	for (unsigned i = 0; i < sizeof(apu) / sizeof(apu[0]); i++)
		if (has(r, apu[i]) && !has(r, " RX "))
			return "integrated graphics";
	return 0;
}

/* Anime4K's time on a 256x256 picture enlarged 4 times, in ms (the second of two runs: the
   first can include the driver's own preparation) */
static double a4k_bench(void)
{
	unsigned gl_a4k_upscale(unsigned id, u32 w, u32 h, const u32 *rgba, int runs, const u8 *alpha, const u32 *orig);
	if (!a4k_ready())
		return 1e9;
	static u32 pic[256 * 256];
	for (u32 y = 0; y < 256; y++)
		for (u32 x = 0; x < 256; x++)
			pic[y * 256 + x] = 0xff000000u | ((x ^ y) & 255) | (((x * 3 + y) & 255) << 8) | (((y * 5) & 255) << 16);
	double ms = 1e9;
	for (int run = 0; run < 2; run++)
	{
		glFinish();
		const Uint64 t0 = SDL_GetPerformanceCounter();
		const unsigned id = gl_a4k_upscale(0, 256, 256, pic, 2, 0, 0);
		glFinish();
		ms = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
		if (!id)
			return 1e9;
		GLuint t = id;
		glDeleteTextures(1, &t);
	}
	return ms;
}

static void auto_quality(void)
{
	const int pick_pictures = !config_get("video", "portraits") && !getenv("M1_A4K");
	const int pick_fonts = !config_get("video", "fonts") && !getenv("M1_HIFONTS") && video_text_mode() != 2;
	if (!pick_pictures && !pick_fonts)
		return;
	const char *r = (const char *)glGetString(GL_RENDERER);
	const char *test = getenv("M1_AUTOHW");
	const char *why = test ? (!strcmp(test, "deck") ? "Steam Deck" : !strcmp(test, "igpu") ? "integrated graphics" : 0) : weak_by_name(r);
	char because[96];
	if (why)
		snprintf(because, sizeof(because), "%s", why);
	else
	{
		const double ms = test && !strcmp(test, "slow") ? 99 : test && !strcmp(test, "fast") ? 1 : a4k_bench();
		snprintf(because, sizeof(because), "Anime4K %.0f ms on a test picture", ms);
		if (ms > 40)
			why = because;
	}
	const int on = !why;
	if (pick_pictures)
	{
		portraits = on;
		config_set("video", "portraits", on ? "1" : "0");
		setting_env("M1_A4K", on ? "1" : "0");
	}
	if (pick_fonts)
	{
		text_mode = on ? 0 : 1;
		config_set("video", "fonts", on ? "1" : "0");
		setting_env("M1_HIFONTS", on ? "1" : "0");
	}
	config_save();
	printf("video: first start on %s (%s): %s%s%s, change them in GRAPHICS, MORE SETTINGS\n", r ? r : "?", because,
		   pick_pictures ? (on ? "HI-RES PICTURES ON" : "HI-RES PICTURES OFF") : "", pick_pictures && pick_fonts ? ", " : "",
		   pick_fonts ? (on ? "TEXT HI-RES" : "TEXT ORIGINAL") : "");
}

static float side_anchor(float cx)
{
	/* the 4:3 screen's left edge (x 0, squeezed by 0.75 about the anchor) lands on the picture's
	   left edge (EDGES), halfway between it and where 4:3 shows it (MIDDLE), or there (4:3, x 80);
	   the right edge likewise. A picture narrower than 16:9 has its edge at 320 - 320 / view_zoom.
	   An anchor a puts x 0 at a * (1 - 0.75), so a = 4 * that place: 0, 160, 320 in 16:9 */
	const float edge = 320 - 320 / view_zoom;
	const float place[3] = { edge, (edge + 80) / 2, 80 };
	const float a = 4 * place[video_hud()];
	return cx < 280 ? a : cx > 360 ? 640 - a : 320;
}

/* the anchor of the largest panel around (x, y) (a margin takes in the panels' corner pieces),
   or -1 */
static float panel_anchor(float x, float y)
{
	float best = 0, a = -1;
	for (u32 i = 0; i < npanels; i++)
	{
		const float *r = panel[i];
		if (x < r[0] - 12 || x > r[1] + 12 || y < r[2] - 12 || y > r[3] + 12)
			continue;
		const float area = (r[1] - r[0]) * (r[3] - r[2]);
		if (area > best)
		{
			const float cx = (r[0] + r[1]) / 2;
			best = area, a = side_anchor(cx);
		}
	}
	return a;
}

static void wide_map(const TaCtx *c, const TaPoly *p, float *xa, float *xk, float *ua, float *uk)
{
	*xa = 0, *xk = 1, *ua = 0, *uk = 1;
	if (tgt_w != 640)
		return;	/* render targets: no mapping */
	float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f, z0 = 1e30f, z1 = -1e30f, us = 0;
	for (u32 k = 0; k < p->count; k++)
	{
		const TaVert *t = &c->v[p->first + k];
		x0 = t->x < x0 ? t->x : x0;
		x1 = t->x > x1 ? t->x : x1;
		y0 = t->y < y0 ? t->y : y0;
		y1 = t->y > y1 ? t->y : y1;
		z0 = t->z < z0 ? t->z : z0;
		z1 = t->z > z1 ? t->z : z1;
		us += t->u;
	}
	/* a vertex behind the camera can be infinite, and inf - x <= inf would pass for flat: such a
	   3D strip was squeezed like 2D while its neighbours were not, opening lines between them
	   (the character select's light streaks) */
	const int flat = isfinite(z0) && isfinite(z1) && z1 - z0 <= 1e-6f * (z1 > 1 ? z1 : 1);
	const int battle = rd32(0x8c24a584) == 1;	/* game mode 1 = fight */
	/* the menus' 3D pieces (0x8c0ef6c0: the stage select's stage tiles and the chosen stage's
	   plate, issue #11) are laid out in the 4:3 screen without the game's widescreen projection:
	   like 2D, they are compressed about the centre with the panels around them */
	const int menu_3d = !battle && p->caller == 0x8c0ef6c0u && isfinite(z0) && isfinite(z1);
	if (!flat && !menu_3d)
		return;	/* 3D */
	const int textured = (p->isp >> 25) & 1;
	(void)us;
	if (!battle && textured && !(p->cls == 0 && z1 < 0.01f && x0 <= 1 && x1 >= 639))
	{
		void art_note(const TaPoly *p, float x0, float x1, float z);
		art_note(p, x0, x1, z1);	/* M1_ARTDUMP: 4:3 artwork that leaves bars (artdump.c) */
	}
	if (p->cls == M1_2D_TILED)
	{
		/* undistorted like other 2D; the caller adds copies one wrap period either side */
		*xa = 320;
		*xk = 0.75f;
		return;
	}
	if (p->cls == 0 && battle && !is_overlay(z0, z1))
		return;	/* 3D sprites (particles, effects) */
	if (p->cls == 0 && z1 < 0.01f && x0 <= 1 && x1 >= 639)
		return;	/* far full-width backdrops of 3D scenes (the intro's skies, 1/w about 0.001)
				   span 16:9; centred pictures at that depth (the intro's framed scenes) and
				   menu pieces not drawn by known 2D code (1/w 0.6 and up) stay undistorted */
	if (x0 <= 1 && x1 >= 639 && !textured)
		return;	/* full-width flat fill */
	*xk = 0.75f;
	*xa = 320;
	if (battle)
	{
		float cx = (x0 + x1) / 2;
		const u32 i = (u32)(p - c->p);
		if (p->cls == M1_2D_PRIM && i < run_cap && run_of[i] != ~0u)
			cx = (run_x0[run_of[i]] + run_x1[run_of[i]]) / 2;
		*xa = side_anchor(cx);
		const float pa = panel_anchor(cx, (y0 + y1) / 2);
		if (pa >= 0)
			*xa = pa;	/* part of a window: the window's anchor */
	}
}

/* M1_DUMPLIST=n: print render n's polygons (list, ISP, TSP, TCW, first vertex) to list_dump.txt;
   M1_DUMPLIST=n,n,...: several renders, list_dump_<n>.txt */
static void dump_list(TaCtx *c)
{
	static long want[16];
	static int nwant = -1, several;
	if (nwant < 0)
	{
		nwant = 0;
		const char *s = getenv("M1_DUMPLIST");
		several = s && strchr(s, ',');
		while (s && *s && nwant < 16)
		{
			want[nwant++] = atol(s);
			s = strchr(s, ',');
			s = s ? s + 1 : 0;
		}
	}
	int hit = 0;
	for (int k = 0; k < nwant; k++)
		hit |= (long)rendered == want[k];
	if (!hit || !c)
		return;
	char name[64] = "list_dump.txt";
	if (several)
		snprintf(name, sizeof(name), "list_dump_%lu.txt", (unsigned long)rendered);
	FILE *f = fopen(name, "w");
	for (u32 i = 0; i < c->np; i++)
	{
		const TaPoly *p = &c->p[i];
		const TaVert *v = &c->v[p->first];
		float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
		for (u32 k = 0; k < p->count; k++)
		{
			const TaVert *t = &c->v[p->first + k];
			if (t->x < x0) x0 = t->x;
			if (t->x > x1) x1 = t->x;
			if (t->y < y0) y0 = t->y;
			if (t->y > y1) y1 = t->y;
			if (t->z < z0) z0 = t->z;
			if (t->z > z1) z1 = t->z;
		}
		fprintf(f, "%s %08x c%u ", p->via_sq ? "SQ " : "DMA", p->caller, p->cls);
		fprintf(f, "%4u list %u%s isp %08x tsp %08x tcw %08x n %3u  v0 %7.1f %7.1f z %.4g uv %.3f %.3f col %08x ofs %08x  x %.1f..%.1f y %.1f..%.1f z %.4g..%.4g\n",
				i, p->list, p->sprite ? " spr" : "", p->isp, p->tsp, p->tcw, p->count, v->x, v->y, v->z, v->u, v->v, v->col, v->ofs,
				x0, x1, y0, y1, z0, z1);
		if (p->clip)
			fprintf(f, "      clip %u rect %u %u %u %u%c", p->clip, p->clip_rect[0], p->clip_rect[1], p->clip_rect[2], p->clip_rect[3], 10);
		if (p->sprite || getenv("M1_DUMPVERTS"))	/* M1_DUMPVERTS=1: every polygon's vertices */
			for (u32 k = 0; k < p->count; k++)
			{
				const TaVert *t = &c->v[p->first + k];
				fprintf(f, "      v%u %7.2f %7.2f z %.4g uv %.4f %.4f col %08x%c", k, t->x, t->y, t->z, t->u, t->v, t->col, 10);
			}
	}
	{
		u32 shadowed = 0;
		for (u32 i = 0; i < c->np; i++)
			shadowed += c->p[i].shadow;
		fprintf(f, "modifier volume triangles %u (ends with mode 1: %u, 2: %u), polygons with the shadow bit %u, FPU_SHAD_SCALE %08x%c",
				c->nmv, 0u, 0u, shadowed, hw_reg(0x005f8074), 10);
		u32 m1 = 0, m2 = 0;
		for (u32 i = 0; i < c->nmv; i++)
			m1 += c->mvmode[i] == 1, m2 += c->mvmode[i] == 2;
		fprintf(f, "  volume ends: %u inside, %u outside%c", m1, m2, 10);
		for (u32 i = 0; i < c->nmv && i < 40; i++)
		{
			const float *t = &c->mv[i * 9];
			fprintf(f, "  mv %3u flags %02x  (%.1f %.1f %.5f) (%.1f %.1f %.5f) (%.1f %.1f %.5f)%c", i, c->mvmode[i], t[0], t[1], t[2], t[3],
					t[4], t[5], t[6], t[7], t[8], 10);
		}
	}
	if (getenv("M1_TEXDUMP"))
	{
		/* M1_TEXDUMP=tcw: that texture as decoded now (tex.c), tex_dump.ppm;
		   M1_TEXDUMP=all: every texture of the render, tex_<tcw>.ppm and tex_<tcw>_alpha.pgm */
		const int all = !strcmp(getenv("M1_TEXDUMP"), "all");
		const u32 want_tcw = (u32)strtoul(getenv("M1_TEXDUMP"), 0, 16);
		for (u32 i = 0; i < c->np; i++)
			if (all ? c->p[i].tcw != 0 : c->p[i].tcw == want_tcw)
			{
				u32 tw, th;
				static u32 px[1024 * 1024];
				u32 tex_decode_rgba(u32 tcw, u32 tsp, u32 *out, u32 *w, u32 *h);
				tex_decode_rgba(c->p[i].tcw, c->p[i].tsp, px, &tw, &th);
				char tn[64], an[64];
				snprintf(tn, sizeof(tn), all ? "tex_%08x.ppm" : "tex_dump.ppm", c->p[i].tcw);
				snprintf(an, sizeof(an), all ? "tex_%08x_alpha.pgm" : "tex_alpha.pgm", c->p[i].tcw);
				FILE *tf = fopen(tn, "wb");
				fprintf(tf, "P6\n%u %u\n255\n", tw, th);
				for (u32 k = 0; k < tw * th; k++)
				{
					const u32 a = px[k] >> 24;
					const u8 rgb[3] = { (u8)((px[k] & 255) * a / 255), (u8)((px[k] >> 8 & 255) * a / 255), (u8)((px[k] >> 16 & 255) * a / 255) };
					fwrite(rgb, 1, 3, tf);
				}
				fclose(tf);
				tf = fopen(an, "wb");
				fprintf(tf, "P5\n%u %u\n255\n", tw, th);
				for (u32 k = 0; k < tw * th; k++)
					fputc((int)(px[k] >> 24), tf);
				fclose(tf);
				printf("texdump: PT_ALPHA_REF %08x PAL_RAM_CTRL %08x\n", hw_reg(0x005f811c), hw_reg(0x005f8108));
				if (!all)
					break;
			}
	}
	{
		/* the palette RAM (1024 words) and PAL_RAM_CTRL */
		FILE *pf = fopen("pal_dump.txt", "w");
		fprintf(pf, "PAL_RAM_CTRL %08x%c", hw_reg(0x005f8108), 10);
		for (u32 i = 0; i < 1024; i++)
			fprintf(pf, "%08x%c", hw_reg(0x005f9000u + 4 * i), i % 16 == 15 ? 10 : ' ');
		fclose(pf);
	}
	fclose(f);
	f = fopen("vram_dump.bin", "wb");
	fwrite(hw_vram(), 1, VRAM_SIZE, f);
	fclose(f);
	printf("dumped render %ld display list (%u polygons) to list_dump.txt, VRAM to vram_dump.bin\n", want, c->np);
}


/* ---- modifier volumes ("cheap shadow", FPU_SHAD_SCALE bit 8) --------------------------------
 * The opaque list's modifier volumes are closed meshes; a pixel is inside a volume when an odd
 * number of its triangles lie in front of the visible surface. Opaque and punch-through
 * polygons with PCW bit 7 set (stencil bit 7) are darkened inside, by FPU_SHAD_SCALE / 256.
 * Per volume: its triangles toggle stencil bit 0 where they pass the depth test; at the
 * triangle that ends the volume (ISP 31-29 = 1 inside, 2 outside) the volume's footprint sets
 * bit 1 where bit 0 says inside (or outside) and clears bit 0. A full-screen quad then darkens
 * pixels with bits 7 and 1. The mode with two parameter sets (bit 8 clear) is not modelled. */
static u32 mv_base;	/* first vertex of the volume triangles in the buffer */

static void upload_volumes(TaCtx *c)
{
	static TaVert *tmp;
	static u32 cap;
	const u32 need = 3 * c->nmv + 4;
	if (need > cap)
	{
		cap = need;
		tmp = realloc(tmp, cap * sizeof(TaVert));
	}
	for (u32 i = 0; i < 3 * c->nmv; i++)
	{
		memset(&tmp[i], 0, sizeof(TaVert));
		tmp[i].x = c->mv[i * 3];
		tmp[i].y = c->mv[i * 3 + 1];
		tmp[i].z = c->mv[i * 3 + 2];
		tmp[i].col = 0xff0000ffu;
	}
	const u32 sh = hw_reg(0x005f8074) & 255, g = sh;	/* FPU_SHAD_SCALE: shade factor / 256 */
	static const float qx[4] = { -10000, 10000, -10000, 10000 }, qy[4] = { -10000, -10000, 10000, 10000 };
	for (int i = 0; i < 4; i++)
	{
		TaVert *t = &tmp[3 * c->nmv + (u32)i];
		memset(t, 0, sizeof(*t));
		t->x = qx[i];
		t->y = qy[i];
		t->z = 1.0f;
		t->col = 0xff000000u | g << 16 | g << 8 | g;
	}
	mv_base = c->nv;
	glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)(c->nv * sizeof(TaVert)), (GLsizeiptr)(need * sizeof(TaVert)), tmp);
}

/* VR eyes: the game's shadows (modifier volumes) too; M1_XR_SHADOWS=0 or the GRAPHICS menu
   turns them off (they cost two more passes over the volumes per eye) */
int xr3d_shadows = -1;
int xr3d_shadows_on(void)
{
	if (xr3d_shadows < 0)
	{
		const char *v = getenv("M1_XR_SHADOWS") ? getenv("M1_XR_SHADOWS") : config_get("vr", "shadows");	/* voldorium.ini [vr] */
		xr3d_shadows = v ? atoi(v) != 0 : 1;
	}
	return xr3d_shadows;
}

static void shadow_pass(TaCtx *c)
{
	static int off = -1;	/* M1_NOSHADOW=1: no modifier volumes */
	if (off < 0)
		off = getenv("M1_NOSHADOW") != 0;
	if (off || !c->nmv || !(hw_reg(0x005f8074) & 0x100))
		return;
	glUniform1i(u_mode, -1);
	glUniform1i(u_flags, 1);
	glUniform1f(u_alpha_ref, -1.0f);
	glUniform1i(u_fog, 2);
	glUniform2f(u_xmap, 0, 1);
	glUniform2f(u_umap, 0, 1);
	glUniform1f(u_xoff, 0);
	glDisable(GL_CULL_FACE);
	glDisable(GL_BLEND);
	glDisable(GL_SCISSOR_TEST);
	glEnable(GL_STENCIL_TEST);
	if (getenv("M1_SHADOWDEBUG") && atoi(getenv("M1_SHADOWDEBUG")) == 3)
	{
		/* debug: the volume triangles in solid colour */
		glDisable(GL_STENCIL_TEST);
		glDisable(GL_DEPTH_TEST);
		glDrawArrays(GL_TRIANGLES, (GLint)mv_base, (GLsizei)(3 * c->nmv));
		glEnable(GL_DEPTH_TEST);
		return;
	}
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
	glDepthMask(GL_FALSE);
	if (xr3d_on)
		xr3d_depth_range(1), st_valid = 0;	/* the volumes against the real geometry's depths */
	/* triangles come in groups, one per global parameter (bit 7 starts one); a group whose mode
	   is 1 or 2 ends a volume that began after the previous such group (as Flycast draws them) */
	u32 vol_start = 0;
	for (u32 s = 0; s < c->nmv;)
	{
		u32 e = s + 1;
		while (e < c->nmv && !(c->mvmode[e] & 0x80))
			e++;
		const u32 mode = c->mvmode[s] & 7, last = (c->mvmode[s] >> 3) & 1;
		/* faces in front of the scene: XOR the parity bit (closed volume), or set it for an
		   open volume (mode set, not the last) */
		glEnable(GL_DEPTH_TEST);
		glDepthFunc(getenv("M1_MVNODEPTH") ? GL_ALWAYS : getenv("M1_MVSTRICT") ? GL_LESS : GL_LEQUAL);
		glStencilMask(0x01);
		if (!last && mode > 0)
		{
			glStencilFunc(GL_ALWAYS, 0x01, 0x01);
			glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
		}
		else
		{
			glStencilFunc(GL_ALWAYS, 0, 0);
			glStencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
		}
		glDrawArrays(GL_TRIANGLES, (GLint)(mv_base + 3 * s), (GLsizei)(3 * (e - s)));
		if (getenv("M1_SHADOWDEBUG") && atoi(getenv("M1_SHADOWDEBUG")) == 5 && s == 0)
		{
			/* debug: stencil histogram after the first group's faces */
			static u8 st[2048 * 2048];
			glReadPixels(vp_x, vp_y, vp_w, vp_h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, st);
			u32 n0 = 0, n1 = 0, n7 = 0;
			for (int i = 0; i < vp_w * vp_h; i++)
				n0 += st[i] & 1, n1 += (st[i] >> 1) & 1, n7 += st[i] >> 7;
			printf("stencil after group 0 (%u triangles, mode %u, last %u): bit0 %u, bit1 %u, bit7 %u pixels%c", e - s, mode, last, n0, n1, n7, 10);
		}
		if (mode == 1 || mode == 2)
		{
			/* resolve over the volume's footprint: bit 1 where inside (or outside), then
			   clear bit 0 */
			glDisable(GL_DEPTH_TEST);
			glStencilMask(0x02);
			glStencilFunc(GL_EQUAL, mode == 2 ? 0x02 : 0x03, 0x01);
			glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
			glDrawArrays(GL_TRIANGLES, (GLint)(mv_base + 3 * vol_start), (GLsizei)(3 * (e - vol_start)));
			if (getenv("M1_SHADOWDEBUG") && atoi(getenv("M1_SHADOWDEBUG")) == 5 && s == 0)
			{
				static u8 st[2048 * 2048];
				glReadPixels(vp_x, vp_y, vp_w, vp_h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, st);
				u32 n0 = 0, n1 = 0;
				for (int i = 0; i < vp_w * vp_h; i++)
					n0 += st[i] & 1, n1 += (st[i] >> 1) & 1;
				printf("stencil after the resolve: bit0 %u, bit1 %u%c", n0, n1, 10);
			}
			glStencilMask(0x01);
			glStencilFunc(GL_ALWAYS, 0, 0);
			glStencilOp(GL_KEEP, GL_KEEP, GL_ZERO);
			glDrawArrays(GL_TRIANGLES, (GLint)(mv_base + 3 * vol_start), (GLsizei)(3 * (e - vol_start)));
			vol_start = e;
		}
		s = e;
	}
	/* darken shadow-enabled pixels inside a volume */
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glStencilMask(0);
	static int dbg = -1;	/* M1_SHADOWDEBUG=1: darken all shadow-flagged pixels, 2: all pixels inside volumes */
	if (dbg < 0)
		dbg = getenv("M1_SHADOWDEBUG") ? atoi(getenv("M1_SHADOWDEBUG")) : 0;
	const int m = dbg == 1 ? 0x80 : dbg == 2 ? 0x02 : 0x82;
	glStencilFunc(GL_EQUAL, m, m);
	glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
	glEnable(GL_BLEND);
	/* the eyes: the darkening quad is a flat screen-filling one (not rebuilt in 3D), with no
	   depth test, and it keeps the alpha (passthrough coverage) */
	if (xr3d_on && xr3d_room)
	{
		/* VR ROOM: the shadow on the invisible floor darkens the real room: alpha (opacity
		   over the passthrough) = 1 - shade; the colour there stays black */
		const float shade = (hw_reg(0x005f8074) & 255) / 256.0f;
		glBlendColor(0, 0, 0, 1 - shade);
		glUniform1i(u_xr3d, 0), glDisable(GL_DEPTH_TEST);
		glBlendFuncSeparate(GL_ZERO, GL_SRC_COLOR, GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
	}
	else if (xr3d_on)
		glUniform1i(u_xr3d, 0), glDisable(GL_DEPTH_TEST), glBlendFuncSeparate(GL_ZERO, GL_SRC_COLOR, GL_ZERO, GL_ONE);
	else
		glBlendFunc(GL_ZERO, GL_SRC_COLOR);
	glDrawArrays(GL_TRIANGLE_STRIP, (GLint)(mv_base + 3 * c->nmv), 4);
	if (xr3d_on)
		glUniform1i(u_xr3d, 1);
	glDisable(GL_BLEND);
	glDisable(GL_STENCIL_TEST);
	glDepthMask(GL_TRUE);
	glEnable(GL_DEPTH_TEST);
}

/* ---- blur fill (16:9 sides of 4:3 pictures) ---------------------------------------------
 * A screen whose 2D background is a 4:3 picture (it reaches the left or right edge of the
 * 640x480 screen) would have bars beside it. Its background layer (the same rule as
 * artdump.c: flat textured pieces outside fights at the depth of the edge pieces or farther
 * back; not scrolling wallpapers, which already span 16:9) is drawn again, enlarged evenly to
 * cover 16:9 (cropping top and bottom), into a small texture, blurred and darkened, and laid
 * under the frame. The picture itself stays undistorted in the middle. M1_BLURFILL=0: off. */
#define BLUR_W 192
#define BLUR_H 108
static GLuint blur_prog, blur_vao, blur_vbo, blur_fbo[2], blur_tex[2];
static GLint u_b_src, u_b_dir, u_b_gain;

static const char *blur_vs =
	M1_GLSL_VERSION
	"layout(location = 0) in vec2 p;\n"
	"out vec2 uv;\n"
	"void main() { uv = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }\n";
static const char *blur_fs =
	M1_GLSL_VERSION
	"in vec2 uv; out vec4 o;\n"
	"uniform sampler2D src; uniform vec2 dir; uniform float gain;\n"
	"void main() {\n"
	"  vec3 s = texture(src, uv).rgb * 0.227027;\n"
	"  s += (texture(src, uv + dir * 1.384615).rgb + texture(src, uv - dir * 1.384615).rgb) * 0.316216;\n"
	"  s += (texture(src, uv + dir * 3.230769).rgb + texture(src, uv - dir * 3.230769).rgb) * 0.070270;\n"
	"  o = vec4(s * gain, 1.0);\n"
	"}\n";

static void blur_init(void)
{
	blur_prog = glCreateProgram();
	glAttachShader(blur_prog, shader(GL_VERTEX_SHADER, blur_vs));
	glAttachShader(blur_prog, shader(GL_FRAGMENT_SHADER, blur_fs));
	glLinkProgram(blur_prog);
	u_b_src = glGetUniformLocation(blur_prog, "src");
	u_b_dir = glGetUniformLocation(blur_prog, "dir");
	u_b_gain = glGetUniformLocation(blur_prog, "gain");
	static const float tri[6] = { -1, -1, 3, -1, -1, 3 };	/* one triangle covers the target */
	glGenVertexArrays(1, &blur_vao);
	glBindVertexArray(blur_vao);
	glGenBuffers(1, &blur_vbo);
	glBindBuffer(GL_ARRAY_BUFFER, blur_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(tri), tri, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, (void *)0);
	glEnableVertexAttribArray(0);
	glGenFramebuffers(2, blur_fbo);
	glGenTextures(2, blur_tex);
	for (int i = 0; i < 2; i++)
	{
		glBindTexture(GL_TEXTURE_2D, blur_tex[i]);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, BLUR_W, BLUR_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glBindFramebuffer(GL_FRAMEBUFFER, blur_fbo[i]);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, blur_tex[i], 0);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, frame_fbo);
}

/* tiled layers (menu_bg_scroll_draw): the wallpaper spans -192..832 and repeats every 1024. Others
   cover just the 4:3 screen, like the options menu's grid of logos (-29..611, two 64-wide halves
   per logo, repeating every 256): their period is the smallest x step between two tiles with the
   same texture on the same row. tiled_x0/x1: the layer's extent; tiled_row: each row's own (the
   rows are staggered, so where one ends another may not). Cached per render */
static float tiled_period, tiled_x0, tiled_x1;
static struct { float y0, x0, x1; } tiled_row[64];
static u32 tiled_rows;

static int tiled_row_of(float y0)
{
	for (u32 r = 0; r < tiled_rows; r++)
		if (fabsf(tiled_row[r].y0 - y0) < 0.5f)
			return (int)r;
	return -1;
}

static void tiled_layer(const TaCtx *c)
{
	static u64 done = ~0ull;
	if (done == rendered)
		return;
	done = rendered;
	tiled_period = 0, tiled_x0 = 1e30f, tiled_x1 = -1e30f, tiled_rows = 0;
	static struct { float x0, y0; u32 tcw; } *t;
	static u32 cap;
	u32 n = 0;
	for (u32 i = 0; i < c->np; i++)
	{
		const TaPoly *p = &c->p[i];
		if (p->cls != M1_2D_TILED || p->count == 0)
			continue;
		float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f;
		for (u32 k = 0; k < p->count; k++)
		{
			const TaVert *v = &c->v[p->first + k];
			x0 = fminf(x0, v->x), x1 = fmaxf(x1, v->x), y0 = fminf(y0, v->y);
		}
		if (!isfinite(x0) || !isfinite(x1))
			continue;
		tiled_x0 = fminf(tiled_x0, x0), tiled_x1 = fmaxf(tiled_x1, x1);
		int r = tiled_row_of(y0);
		if (r < 0 && tiled_rows < 64)
		{
			r = (int)tiled_rows++;
			tiled_row[r].y0 = y0, tiled_row[r].x0 = x0, tiled_row[r].x1 = x1;
		}
		if (r >= 0)
			tiled_row[r].x0 = fminf(tiled_row[r].x0, x0), tiled_row[r].x1 = fmaxf(tiled_row[r].x1, x1);
		if (n == cap)
			t = realloc(t, (cap = cap ? cap * 2 : 256) * sizeof(*t));
		t[n].x0 = x0, t[n].y0 = y0, t[n].tcw = p->tcw, n++;
	}
	if (!n)
		return;
	if (tiled_x1 - tiled_x0 >= 1000)
	{
		tiled_period = 1024;	/* the wallpaper */
		return;
	}
	float best = 1e30f;
	for (u32 i = 0; i < n; i++)
		for (u32 j = i + 1; j < n; j++)
		{
			const float d = fabsf(t[i].x0 - t[j].x0);
			if (t[i].tcw == t[j].tcw && fabsf(t[i].y0 - t[j].y0) < 0.5f && d > 8 && d < best)
				best = d;
		}
	tiled_period = best < 1e30f ? best : 0;
}

static int bg_tiled_picture;	/* the background is the mission battle map (bg_mask) */
static int bg_gallery_picture;	/* the Art Gallery's picture viewer is showing (bg_mask) */

/* marks the polygons of the frame's 4:3 background layer; returns how many */
static u32 bg_mask(const TaCtx *c, u8 *mask)
{
	const u32 mode = rd32(0x8c24a584);
	const int battle = mode == 1 || mode == 23 || mode == 45;	/* fight, demo fight, demo replay */
	memset(mask, 0, c->np);
	bg_tiled_picture = 0;
	/* the Art Gallery (game mode 61): its menus' tiled background is darkened and point sampled,
	   the picture viewer's tiles are filtered (TSP filter mode, bits 13-14), with or without a
	   caption over them and through the fades between pictures */
	bg_gallery_picture = 0;
	if (mode == 61)
		for (u32 i = 0; i < c->np && !bg_gallery_picture; i++)
			bg_gallery_picture = c->p[i].cls == M1_2D_TILED && ((c->p[i].tsp >> 13) & 3);
	if (battle)
		return 0;
	float zmax = -1, tx0 = 1e30f, tx1 = -1e30f;
	static float *pz, *px0, *px1;
	static u32 cap;
	if (c->np > cap)
	{
		cap = c->np;
		pz = realloc(pz, cap * sizeof(float));
		px0 = realloc(px0, cap * sizeof(float));
		px1 = realloc(px1, cap * sizeof(float));
	}
	for (u32 i = 0; i < c->np; i++)
	{
		const TaPoly *p = &c->p[i];
		pz[i] = -1;
		if (!((p->isp >> 25) & 1) || p->count < 3)
			continue;	/* untextured */
		float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
		for (u32 k = 0; k < p->count; k++)
		{
			const TaVert *t = &c->v[p->first + k];
			x0 = fminf(x0, t->x), x1 = fmaxf(x1, t->x), z0 = fminf(z0, t->z), z1 = fmaxf(z1, t->z);
		}
		if (!isfinite(x0) || !isfinite(x1) || !isfinite(z1) || z1 - z0 > 1e-6f * (z1 > 1 ? z1 : 1))
			continue;	/* 3D */
		if (p->cls == 0 && z1 < 0.01f && x0 <= 1 && x1 >= 639)
			continue;	/* far backdrop of a 3D scene: already 16:9 */
		if (p->cls == M1_2D_SCREEN)
			continue;	/* character select: its backdrop is the 3D light streaks; the two big
						   portraits of a two-player pick reach both screen edges and would
						   otherwise be taken for a 4:3 picture and stretched */
		pz[i] = z1, px0[i] = x0, px1[i] = x1;
		if (p->cls == M1_2D_TILED)
			tx0 = fminf(tx0, x0), tx1 = fmaxf(tx1, x1);
	}
	/* a repeating tiled layer is no part of a 4:3 picture: its pieces at the screen edges would
	   otherwise make the whole layer switch between background and not as it scrolls */
	tiled_layer(c);
	/* the mission battle map once it can scroll (a save with more than one region) draws a margin
	   of up to a tile (64) beyond the 4:3 screen on either side: still the map, not a wallpaper
	   (issue #17); the draw loop keeps that margin out of the sides */
	const int map_margin = (mode == 62 || mode == 63) && tx0 <= 1 && tx1 >= 639 && tx0 >= -130 && tx1 <= 770;
	const int wallpaper = !map_margin && (tx0 < -32 || tx1 > 672 || tiled_period > 0);
	/* the mission battle map (game modes 62/63, a tiled picture of exactly the screen, scrolled
	   through its texture) is the background by itself: other pieces at the edges (the map's
	   flying comet) would move the depth limit, and the map's markers with it, between frames.
	   Other menus and loading screens are tiled pictures of the screen too, with nothing placed
	   on them: they keep the usual rule (and the stretch) */
	bg_tiled_picture = (mode == 62 || mode == 63) && !wallpaper && tx0 <= 1 && tx1 >= 639;
	for (u32 i = 0; i < c->np; i++)
		if (pz[i] >= 0 && (px0[i] <= 1 || px1[i] >= 639) && !(wallpaper && c->p[i].cls == M1_2D_TILED) &&
			(!bg_tiled_picture || c->p[i].cls == M1_2D_TILED))
			zmax = fmaxf(zmax, pz[i]);
	if (zmax < 0)
		return 0;
	u32 n = 0;
	for (u32 i = 0; i < c->np; i++)
		if (pz[i] >= 0 && pz[i] <= zmax * 1.0001f + 1e-7f && !(wallpaper && c->p[i].cls == M1_2D_TILED))
			mask[i] = 1, n++;
	return n;
}

/* a 16:9 replacement picture (artswap.c) over the whole picture area, behind everything */
static void draw_replacement(int id, const u8 *rgba, u32 w, u32 h)
{
	static GLuint tex[256];
	if (id < 0 || id >= 256)
		return;
	if (!tex[id])
	{
		glGenTextures(1, &tex[id]);
		glBindTexture(GL_TEXTURE_2D, tex[id]);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
		glGenerateMipmap(GL_TEXTURE_2D);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	}
	glUseProgram(blur_prog);
	glBindVertexArray(blur_vao);
	glDisable(GL_BLEND);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_STENCIL_TEST);
	glViewport(vp_x, vp_y, vp_w, vp_h);
	glBindTexture(GL_TEXTURE_2D, tex[id]);
	glUniform1i(u_b_src, 0);
	glUniform2f(u_b_dir, 0, 0);
	glUniform1f(u_b_gain, 1);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	glUseProgram(prog);
	glBindVertexArray(vao);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glEnable(GL_DEPTH_TEST);
}

/* the 16:9 sides of a 4:3 background, by M1_BGMODE ([video] backgrounds):
	 stretch  the background layer is drawn at full width (stretched by 4/3; menus, logos and
			  text in front stay undistorted). Returns 2: see the draw loop. Not for a tiled
			  picture of the screen (the mission battle map): its markers would leave their
			  places, so it gets the blur fill; nor for the Art Gallery's pictures (blur fill)
	 replace  its 16:9 replacement picture if there is one (returns 1: the layer's own
			  polygons are then not drawn, see bg_layer), else the blur fill
	 blur	 the blur fill only
	 black	 nothing: black sides, as on a 16:9 TV (issue #15)
   M1_BLURFILL=0 turns the blur fill off. */

/* ---- hi-res backgrounds ----------------------------------------------------------------------
 * A 4:3 background (the layer side_fill finds: the main menu's is 70 tiles of 64x64) is
 * enlarged by Anime4K as one picture, so the tiles meet without seams, and each tile is then
 * drawn from its own piece of the result (state_for, hb_poly): the game still draws the tiles,
 * with its tints, fades and the 16:9 modes. Pieces are flat rectangles showing a whole opaque
 * texture; others are drawn as they are. The picture is made again when the layer changes
 * (textures, contents, places: not colours), once it has stayed the same for 3 frames, so
 * nothing is enlarged while it moves. [video] portraits (HI-RES PICTURES) turns it on. */
typedef struct { u32 tcw, tsp; float r[6]; GLuint tex; } HbTile;	/* r: x0 y0 x1 y1, the texture's u v shown */
enum { HB_MAX = 512 };
static HbTile hb_tiles[HB_MAX];
static u32 hb_ntiles, hb_stable, hb_cap;
static u64 hb_sig, hb_built_sig;
static int hb_runs;
static GLuint hb_fbo[2];

/* the screen rectangle of a flat textured quad showing its texture the right way round, from
   its top left corner to u, v (r[4], r[5]: the whole texture or part of it, as the loading
   screens' half-height bottom row) */
static int hb_rect(const TaCtx *c, const TaPoly *p, float r[6])
{
	if (!((p->isp >> 25) & 1) || p->count != 4 || (p->list != 0 && p->list != 4))
		return 0;
	const TaVert *v = &c->v[p->first];
	float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
	for (int k = 0; k < 4; k++)
		x0 = fminf(x0, v[k].x), x1 = fmaxf(x1, v[k].x), y0 = fminf(y0, v[k].y), y1 = fmaxf(y1, v[k].y);
	if (x1 - x0 < 4 || y1 - y0 < 4 || x0 < -0.5f || y0 < -0.5f || x1 > 640.5f || y1 > 480.5f)
		return 0;
	float ue = -1, ve = -1;
	for (int k = 0; k < 4; k++)
		if (fabsf(v[k].x - x1) < 0.01f && fabsf(v[k].y - y1) < 0.01f)
			ue = v[k].u, ve = v[k].v;
	if (ue < 0.05f || ue > 1.001f || ve < 0.05f || ve > 1.001f)
		return 0;
	for (int k = 0; k < 4; k++)
	{
		const int left = fabsf(v[k].x - x0) < 0.01f, right = fabsf(v[k].x - x1) < 0.01f;
		const int top = fabsf(v[k].y - y0) < 0.01f, bottom = fabsf(v[k].y - y1) < 0.01f;
		if (!(left || right) || !(top || bottom) || fabsf(v[k].u - (right ? ue : 0)) > 0.002f || fabsf(v[k].v - (bottom ? ve : 0)) > 0.002f)
			return 0;
	}
	r[0] = x0, r[1] = y0, r[2] = x1, r[3] = y1, r[4] = fminf(ue, 1), r[5] = fminf(ve, 1);
	return 1;
}

static void hibg_build(const TaCtx *c, const u8 *mask, int runs)
{
	u32 tex_decode_rgba(u32 tcw, u32 tsp, u32 *out, u32 *w, u32 *h);
	unsigned gl_a4k_upscale(unsigned id, u32 w, u32 h, const u32 *rgba, int runs, const u8 *alpha, const u32 *orig);
	static int log = -1;
	if (log < 0)
		log = getenv("M1_HILOG") != 0;
	const clock_t t0 = clock();
	state_invalidate();
	for (u32 i = 0; i < hb_ntiles; i++)
		if (hb_tiles[i].tex)
			glDeleteTextures(1, &hb_tiles[i].tex);
	hb_ntiles = 0;
	static u32 *canvas, *px;
	if (!canvas)
		canvas = malloc(640 * 480 * 4), px = malloc(1024 * 1024 * 4);
	for (u32 i = 0; i < 640 * 480; i++)
		canvas[i] = 0xff000000u;
	/* the pieces, untinted, into one 640x480 picture (bilinear: exact for 1:1 tiles) */
	for (u32 i = 0; i < c->np && hb_ntiles < HB_MAX; i++)
	{
		const TaPoly *p = &c->p[i];
		float r[6];
		if (!mask[i] || !hb_rect(c, p, r))
			continue;
		int dup = 0;
		for (u32 k = 0; k < hb_ntiles && !dup; k++)
			dup = hb_tiles[k].tcw == p->tcw && hb_tiles[k].tsp == p->tsp && !memcmp(hb_tiles[k].r, r, sizeof(r));
		if (dup)
			continue;
		u32 w, h, opaque = 1;
		tex_decode_rgba(p->tcw, p->tsp, px, &w, &h);
		for (u32 k = 0; k < w * h && opaque; k++)
			opaque = px[k] >> 24 == 255;
		if (!opaque)
			continue;
		HbTile *t = &hb_tiles[hb_ntiles++];
		t->tcw = p->tcw, t->tsp = p->tsp, t->tex = 0;
		memcpy(t->r, r, sizeof(r));
		const int ya = (int)fmaxf(0, floorf(r[1])), yb = (int)fminf(480, ceilf(r[3]));
		const int xa = (int)fmaxf(0, floorf(r[0])), xb = (int)fminf(640, ceilf(r[2]));
		for (int y = ya; y < yb; y++)
			for (int x = xa; x < xb; x++)
			{
				const float cx = x + 0.5f, cy = y + 0.5f;
				if (cx < r[0] || cx >= r[2] || cy < r[1] || cy >= r[3])
					continue;
				const float uw = r[4] * w, vh = r[5] * h;	/* the texels shown */
				float fu = (cx - r[0]) / (r[2] - r[0]) * uw - 0.5f, fv = (cy - r[1]) / (r[3] - r[1]) * vh - 0.5f;
				fu = fminf(fmaxf(fu, 0), fmaxf(uw - 1.001f, 0)), fv = fminf(fmaxf(fv, 0), fmaxf(vh - 1.001f, 0));
				const u32 u0 = (u32)fu, v0 = (u32)fv;
				const float a = fu - u0, b = fv - v0;
				const u32 *q = &px[v0 * w + u0];
				u32 out = 0xff000000u;
				for (int ch = 0; ch < 24; ch += 8)
				{
					const float top = ((q[0] >> ch) & 255) * (1 - a) + ((q[1] >> ch) & 255) * a;
					const float bot = ((q[w] >> ch) & 255) * (1 - a) + ((q[w + 1] >> ch) & 255) * a;
					out |= (u32)(top * (1 - b) + bot * b + 0.5f) << ch;
				}
				canvas[y * 640 + x] = out;
			}
	}
	const GLuint big = hb_ntiles ? gl_a4k_upscale(0, 640, 480, canvas, runs, 0, 0) : 0;
	if (big)
	{
		/* each piece cut out of the enlarged picture into its own texture */
		const float k = (float)(1 << runs);
		GLint draw_fb, read_fb;
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fb);
		glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fb);
		const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
		glDisable(GL_SCISSOR_TEST);
		if (!hb_fbo[0])
			glGenFramebuffers(2, hb_fbo);
		glBindFramebuffer(GL_READ_FRAMEBUFFER, hb_fbo[0]);
		glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, big, 0);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, hb_fbo[1]);
		for (u32 i = 0; i < hb_ntiles; i++)
		{
			HbTile *t = &hb_tiles[i];
			const int sx0 = (int)lroundf(t->r[0] * k), sy0 = (int)lroundf(t->r[1] * k);
			const int sx1 = (int)lroundf(t->r[2] * k), sy1 = (int)lroundf(t->r[3] * k);
			/* the whole texture's size; the part not shown repeats the shown part's last texels,
			   so filtering at its edge stays in the picture */
			const int cw = sx1 - sx0, ch = sy1 - sy0;
			const int tw = (int)lroundf(cw / t->r[4]), th = (int)lroundf(ch / t->r[5]);
			glGenTextures(1, &t->tex);
			glBindTexture(GL_TEXTURE_2D, t->tex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
			glBlitFramebuffer(sx0, sy0, sx1, sy1, 0, 0, cw, ch, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			if (th > ch)
				glBlitFramebuffer(sx0, sy1 - 1, sx1, sy1, 0, ch, cw, th, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			if (tw > cw)
				glBlitFramebuffer(sx1 - 1, sy0, sx1, sy1, cw, 0, tw, ch, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			if (tw > cw && th > ch)
				glBlitFramebuffer(sx1 - 1, sy1 - 1, sx1, sy1, cw, ch, tw, th, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		}
		glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
		glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw_fb);
		glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read_fb);
		if (scissor)
			glEnable(GL_SCISSOR_TEST);
		glDeleteTextures(1, &big);
		st_valid = 0;
	}
	if (log)
		printf("hibg: render %llu, %u pieces, x%d, %.1f ms\n", (unsigned long long)render_count(), hb_ntiles, 1 << runs,
			   (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC);
}

/* the hi-res pieces for this frame's background layer (mask) */
static void hibg_update(const TaCtx *c, const u8 *mask)
{
	if (!video_portraits() || vp_h <= 600)
		return;
	{
		/* M1_HILOG=1: each new layer's pieces (list, size, texture, uv), for new kinds of layers */
		static int log = -1;
		static u64 last;
		if (log < 0)
			log = getenv("M1_HILOG") != 0;
		u64 all = 0xcbf29ce484222325ull;
		for (u32 i = 0; i < c->np; i++)
			if (mask[i])
				all = (all ^ c->p[i].tcw ^ ((u64)c->p[i].tsp << 32)) * 0x100000001b3ull;
		if (log && all != last)
		{
			last = all;
			u32 m = 0;
			for (u32 i = 0; i < c->np; i++)
				m += mask[i];
			printf("hibg: render %llu layer of %u polygons\n", (unsigned long long)render_count(), m);
			for (u32 i = 0, shown = 0; i < c->np && shown < 12; i++)
				if (mask[i])
				{
					const TaPoly *p = &c->p[i];
					const TaVert *v = &c->v[p->first];
					float r[6];
					printf("  list %u n %u tcw %08x tsp %08x v0 %.1f,%.1f uv %.3f,%.3f v%u %.1f,%.1f uv %.3f,%.3f%s\n", p->list, p->count,
						   p->tcw, p->tsp, v[0].x, v[0].y, v[0].u, v[0].v, p->count - 1, v[p->count - 1].x, v[p->count - 1].y,
						   v[p->count - 1].u, v[p->count - 1].v, hb_rect(c, p, r) ? " piece" : "");
					shown++;
				}
		}
	}
	/* every polygon of the layer may have its picture enlarged (state_for); pieces below */
	if (c->np > hb_cap)
		hb_poly = realloc(hb_poly, (hb_cap = c->np) * sizeof(GLuint));
	memset(hb_poly, 0, c->np * sizeof(GLuint));
	hb_base = c->p, hb_n = c->np;
	for (u32 i = 0; i < c->np; i++)
	{
		const TaPoly *p = &c->p[i];
		if (mask[i] || p->cls || !((p->isp >> 25) & 1) || p->list == 1 || p->list == 3 || p->count < 3)
			continue;
		const TaVert *v = &c->v[p->first];
		int flat = 1;
		for (u32 k = 1; k < p->count && flat; k++)
			flat = v[k].z == v[0].z;
		if (flat)
			hb_poly[i] = HB_PIC;
	}
	u64 sig = 0xcbf29ce484222325ull;
	u32 n = 0;
	for (u32 i = 0; i < c->np; i++)
	{
		float r[6];
		if (!mask[i] || !hb_rect(c, &c->p[i], r))
			continue;
		hb_poly[i] = HB_WAIT;	/* a piece: plain until the enlarged picture is ready */
		const u64 content = tex_content_id(c->p[i].tcw, c->p[i].tsp);
		u32 words[8] = { c->p[i].tcw, c->p[i].tsp, (u32)content, (u32)(content >> 32) };
		memcpy(&words[4], r, 4 * sizeof(float));
		for (int k = 0; k < 8; k++)
			sig = (sig ^ words[k]) * 0x100000001b3ull;
		n++;
	}
	if (!n)
		return;
	if (sig != hb_sig)
		hb_sig = sig, hb_stable = 0;
	else if (hb_stable < 1000)
		hb_stable++;
	const int runs = vp_h > 1200 ? 2 : 1;	/* 4 times the 640x480 picture above 1200 lines, else 2 */
	if (sig != hb_built_sig || runs != hb_runs)
	{
		if (hb_stable < 3)
			return;	/* drawn as it is while it changes */
		hibg_build(c, mask, runs);
		hb_built_sig = sig, hb_runs = runs;
	}
	for (u32 i = 0; i < c->np; i++)
	{
		float r[6];
		if (!mask[i] || !hb_rect(c, &c->p[i], r))
			continue;
		for (u32 k = 0; k < hb_ntiles; k++)
			if (hb_tiles[k].tcw == c->p[i].tcw && hb_tiles[k].tsp == c->p[i].tsp && !memcmp(hb_tiles[k].r, r, sizeof(r)))
			{
				hb_poly[i] = hb_tiles[k].tex;
				break;
			}
	}
}

static int side_fill(TaCtx *c, const u32 *order, u32 n)
{
	hb_n = 0;	/* no hi-res background pieces unless this frame has the layer (hibg_update) */
	static int on = -1;
	if (on < 0)
		on = !getenv("M1_BLURFILL") || atoi(getenv("M1_BLURFILL"));
	const int mode = video_backgrounds();
	static u32 cap;
	if (tgt_w != 640)
		return 0;
	if (c->np > cap)
		bg_layer = realloc(bg_layer, cap = c->np);
	if (!bg_mask(c, bg_layer))
		return 0;
	{
		/* a 4:3 picture covers the 4:3 screen: the layer must cover nearly all of a 32 x 24
		   grid of it. The ending's credits shrink the picture into a frame between full-width
		   strips; enlarged into the sides, those made dark bars there (issue #11): such a
		   layout keeps black sides, as its own surroundings */
		static u8 grid[24][32];
		memset(grid, 0, sizeof(grid));
		for (u32 i = 0; i < c->np; i++)
		{
			if (!bg_layer[i])
				continue;
			const TaPoly *p = &c->p[i];
			float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
			for (u32 k = 0; k < p->count; k++)
			{
				const TaVert *t = &c->v[p->first + k];
				x0 = fminf(x0, t->x), x1 = fmaxf(x1, t->x), y0 = fminf(y0, t->y), y1 = fmaxf(y1, t->y);
			}
			const int gx0 = (int)fmaxf(0, floorf(x0 / 20 + 0.25f)), gx1 = (int)fminf(32, ceilf(x1 / 20 - 0.25f));
			const int gy0 = (int)fmaxf(0, floorf(y0 / 20 + 0.25f)), gy1 = (int)fminf(24, ceilf(y1 / 20 - 0.25f));
			for (int gy = gy0; gy < gy1; gy++)
				for (int gx = gx0; gx < gx1; gx++)
					grid[gy][gx] = 1;
		}
		u32 covered = 0;
		for (int gy = 0; gy < 24; gy++)
			for (int gx = 0; gx < 32; gx++)
				covered += grid[gy][gx];
		if (covered < 32 * 24 * 85 / 100)
		{
			memset(bg_layer, 0, c->np);
			return 0;
		}
	}
	hibg_update(c, bg_layer);	/* hi-res pieces, whatever fills the sides */
	if (mode == 3)
		return 0;	/* black sides */
	if (mode == 2 && !bg_tiled_picture && !bg_gallery_picture)
		return 2;	/* stretch; the mission battle map gets the blur fill instead (markers are placed
					   on it), and so do the Art Gallery's pictures (artwork, never distorted) */
	if (!blur_prog)
	{
		blur_init();
		glUseProgram(prog);
		glBindVertexArray(vao);
		glBindBuffer(GL_ARRAY_BUFFER, vbo);
	}
	if (mode == 1)
	{
		const u8 *artswap_find(const TaCtx *c, const u8 *mask, u32 *w, u32 *h, int *id);
		u32 w, h;
		int id;
		const u8 *rgba = artswap_find(c, bg_layer, &w, &h, &id);
		if (rgba)
		{
			draw_replacement(id, rgba, w, h);
			return 1;
		}
	}
	if (!on)
		return 0;
	u8 *mask = bg_layer;
	/* the background layer, enlarged by 4/3 about the centre: covers 16:9 without distortion */
	glBindFramebuffer(GL_FRAMEBUFFER, blur_fbo[0]);
	glViewport(0, 0, BLUR_W, BLUR_H);
	glDisable(GL_SCISSOR_TEST);
	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	glUniform2f(u_xmap, 320, 1);
	glUniform2f(u_umap, 0, 1);
	glUniform2f(u_ymap, 240, 4.0f / 3);
	glUniform1f(u_xoff, 0);
	for (u32 j = 0; j < n; j++)
		if (mask[order[j]])
		{
			const TaPoly *p = &c->p[order[j]];
			set_state(p, p->list);
			glDisable(GL_DEPTH_TEST);
			glDisable(GL_STENCIL_TEST);
			draw_strip(c, p);
		}
	glUniform2f(u_ymap, 0, 1);
	glDisable(GL_BLEND);
	/* blur: horizontal and vertical passes, twice */
	glUseProgram(blur_prog);
	glBindVertexArray(blur_vao);
	glUniform1i(u_b_src, 0);
	glUniform1f(u_b_gain, 1);
	for (int it = 0; it < 2; it++)
		for (int d = 0; d < 2; d++)
		{
			glBindFramebuffer(GL_FRAMEBUFFER, blur_fbo[1 - d]);
			glBindTexture(GL_TEXTURE_2D, blur_tex[d]);
			glUniform2f(u_b_dir, d ? 0 : 1.0f / BLUR_W, d ? 1.0f / BLUR_H : 0);
			glDrawArrays(GL_TRIANGLES, 0, 3);
		}
	/* under the frame, darkened so the picture in the middle stands out */
	glBindFramebuffer(GL_FRAMEBUFFER, frame_fbo);
	glViewport(vp_x, vp_y, vp_w, vp_h);
	glBindTexture(GL_TEXTURE_2D, blur_tex[0]);
	glUniform2f(u_b_dir, 0, 0);
	glUniform1f(u_b_gain, 0.6f);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	glUseProgram(prog);
	glBindVertexArray(vao);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glEnable(GL_DEPTH_TEST);
	return 0;
}

/* the fog table (FOG_TABLE, 005F8200: 128 entries of 16 bits), FOG_COL_RAM and FOG_DENSITY (a
   mantissa 1.7 in bits 15-8 and a signed exponent in bits 7-0) for table fog (TSP fog modes 0 and
   3; the character select's light tunnel fades into its band with it, issue #11) */
static void fog_table_update(void)
{
	static u16 last[128];
	static int have;
	u8 tab[256];
	u16 cur[128];
	for (int i = 0; i < 128; i++)
	{
		cur[i] = (u16)hw_reg(0x005f8200u + 4u * (u32)i);
		tab[i] = (u8)(cur[i] & 255);		/* row 0: the end of the step */
		tab[128 + i] = (u8)(cur[i] >> 8);	/* row 1: its start */
	}
	glActiveTexture(GL_TEXTURE1);
	if (!fog_tex)
	{
		glGenTextures(1, &fog_tex);
		glBindTexture(GL_TEXTURE_2D, fog_tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	}
	else
		glBindTexture(GL_TEXTURE_2D, fog_tex);
	if (!have || memcmp(cur, last, sizeof(cur)))
	{
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 128, 2, 0, GL_RED, GL_UNSIGNED_BYTE, tab);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
		memcpy(last, cur, sizeof(cur));
		have = 1;
	}
	glActiveTexture(GL_TEXTURE0);
	const u32 fc = hw_reg(0x005f80b0), fd = hw_reg(0x005f80b8);
	glUniform3f(u_fog_col_ram, ((fc >> 16) & 255) / 255.0f, ((fc >> 8) & 255) / 255.0f, (fc & 255) / 255.0f);
	glUniform1f(u_fog_density, (float)((fd >> 8) & 255) / 128.0f * ldexpf(1.0f, (int)(s8)(fd & 255)));
}

/* M1_GPUPROF=1 (diagnosis, issue #19): each frame drawn in over 4 ms, split into phases timed
   with glFinish (the GPU's work included): setup (vertex upload), opaque and punch-through (with
   texture decodes and uploads), shadows (modifier volumes), translucent, rest (the picture to the
   window, overlays, swap). The glFinish calls slow drawing down: for measuring only. */
static int gp_on = -1;
static double gp_ms[6];
static u64 gp_t;
static void gp_mark(u32 next)
{
	if (gp_on < 0)
		gp_on = getenv("M1_GPUPROF") != 0;
	if (!gp_on)
		return;
	glFinish();
	const u64 t = SDL_GetPerformanceCounter();
	if (gp_t)
		gp_ms[gp_phase] += (double)(t - gp_t) * 1000.0 / (double)SDL_GetPerformanceFrequency();
	gp_t = t, gp_phase = next;
}
/* M1_GPUPROF=2 (issue #19): every batch of polygons drawn with one state is also timed on the GPU
   with a timer query; a slow frame then lists its 12 costliest translucent batches: GPU time,
   polygons, screen area covered (in screens, so overdraw shows), blending, texture, shader
   flags, depth test, and the share of the translucent phase the batches account for (the rest is
   state changes, uploads and the driver) */
typedef struct
{
	u32 phase, n, tcw, tsp, isp, list;
	float area;
	PolyState s;
	GLuint q;
} GpBatch;
enum { GP_MAXB = 8192 };
static GpBatch gp_b[GP_MAXB];
static u32 gp_nb;
static GLuint gp_q[GP_MAXB];
static const TaCtx *gp_ctx;
static u64 gp_cpu[2];	/* CPU time in state_for (texture lookups, decodes, uploads): other phases, translucent */
static PFNGLGENQUERIESPROC q_GenQueries;
static PFNGLBEGINQUERYPROC q_BeginQuery;
static PFNGLENDQUERYPROC q_EndQuery;
static PFNGLGETQUERYOBJECTUI64VPROC q_GetQueryObjectui64v;
static int gp_level(void)
{
	static int lv = -1;
	if (lv < 0)
	{
		lv = getenv("M1_GPUPROF") ? atoi(getenv("M1_GPUPROF")) : 0;
		if (lv >= 2)
		{
			q_GenQueries = (PFNGLGENQUERIESPROC)SDL_GL_GetProcAddress("glGenQueries");
			q_BeginQuery = (PFNGLBEGINQUERYPROC)SDL_GL_GetProcAddress("glBeginQuery");
			q_EndQuery = (PFNGLENDQUERYPROC)SDL_GL_GetProcAddress("glEndQuery");
			q_GetQueryObjectui64v = (PFNGLGETQUERYOBJECTUI64VPROC)SDL_GL_GetProcAddress("glGetQueryObjectui64v");
			if (!q_GenQueries || !q_BeginQuery || !q_EndQuery || !q_GetQueryObjectui64v)
				lv = 1;
			else
				q_GenQueries(GP_MAXB, gp_q);
		}
	}
	return lv;
}
static void gp_batch_begin(void)
{
	if (gp_level() < 2 || gp_nb >= GP_MAXB || !gp_ctx)
		return;
	GpBatch *g = &gp_b[gp_nb];
	g->phase = gp_phase, g->n = b_n, g->tcw = gp_batch_tcw, g->tsp = gp_batch_tsp, g->isp = gp_batch_isp, g->list = gp_batch_list;
	g->s = st_cur, g->q = gp_q[gp_nb];
	float area = 0;
	for (u32 i = 0; i < b_n; i++)
		for (GLsizei k = 0; k + 2 < b_count[i]; k++)
		{
			const u32 j = (u32)b_first[i] + (u32)k;
			if (j + 2 >= gp_ctx->nv)
				break;
			const TaVert *a = &gp_ctx->v[j], *b = &gp_ctx->v[j + 1], *d = &gp_ctx->v[j + 2];
			area += fabsf((b->x - a->x) * (d->y - a->y) - (b->y - a->y) * (d->x - a->x)) * 0.5f;
		}
	g->area = area / (640.0f * 480.0f);
	q_BeginQuery(GL_TIME_ELAPSED, g->q);
}
static void gp_batch_end(void)
{
	if (gp_level() < 2 || gp_nb >= GP_MAXB || !gp_ctx)
		return;
	q_EndQuery(GL_TIME_ELAPSED);
	gp_nb++;
}
static int gp_cmp(const void *a, const void *b)
{
	const double x = ((const GpBatch *)a)->area, y = ((const GpBatch *)b)->area;	/* area holds the ms when sorting */
	return x < y ? 1 : x > y ? -1 : 0;
}
static void gp_batch_report(double translucent_ms)
{
	if (gp_level() < 2)
		return;
	static GpBatch top[GP_MAXB];
	u32 n = 0;
	double sum = 0, cover = 0;
	for (u32 i = 0; i < gp_nb; i++)
	{
		GLuint64 ns = 0;
		q_GetQueryObjectui64v(gp_b[i].q, GL_QUERY_RESULT, &ns);
		if (gp_b[i].phase != 3)
			continue;
		top[n] = gp_b[i];
		cover += gp_b[i].area;
		top[n].area = (float)(ns / 1e6);	/* ms from here on */
		top[n].s.alpha_ref = gp_b[i].area;	/* the screens covered, kept for the print */
		sum += ns / 1e6;
		n++;
	}
	qsort(top, n, sizeof(top[0]), gp_cmp);
	const double f = 1000.0 / (double)SDL_GetPerformanceFrequency();
	printf("  translucent: %u batches %.2f ms of %.2f (%.0f%%), covering %.1f screens; state_for %.2f ms (other phases %.2f), of it %u uploads %.2f ms (other phases %u, %.2f)\n", n, sum,
		   translucent_ms, translucent_ms > 0 ? 100 * sum / translucent_ms : 0.0, cover, gp_cpu[1] * f, gp_cpu[0] * f, gp_uploads[1], gp_upload[1] * f,
		   gp_uploads[0], gp_upload[0] * f);
	gp_cpu[0] = gp_cpu[1] = 0, gp_upload[0] = gp_upload[1] = 0, gp_uploads[0] = gp_uploads[1] = 0;
	static const char *const bf[] = { "0", "1", "Cs", "1-Cs", "As", "1-As", "Ad", "1-Ad" };
	for (u32 i = 0; i < n && i < 12; i++)
	{
		const GpBatch *g = &top[i];
		const u32 src = (g->tsp >> 29) & 7, dst = (g->tsp >> 26) & 7;
		const u32 tw = 8u << ((g->tsp >> 3) & 7), th = (g->tcw >> 31) ? tw : 8u << (g->tsp & 7);
		printf("    %.2f ms: %u polys, %.2f screens, blend %s/%s, %s tex %08x %ux%u filter %u mode %d, flags %d, depth func %u write %d, fog %d\n",
			   (double)g->area, g->n, (double)g->s.alpha_ref, bf[src], bf[dst], (g->isp >> 25) & 1 ? "" : "no", g->tcw, tw, th,
			   (g->tsp >> 13) & 3, g->s.mode, g->s.flags, (g->isp >> 29) & 7, g->s.depth_mask, g->s.fog);
	}
}

/* VR eye pass: a polygon at one depth close to the camera is screen 2D the game drew as 3D
   (menu layers, fades): in the eyes it would be a sheet in front of the face */
static int flat_near(const TaCtx *c, const TaPoly *p)
{
	const float z = c->v[p->first].z;
	float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
	for (u32 k = 0; k < p->count; k++)
	{
		const TaVert *t = &c->v[p->first + k];
		if (t->z != z)
			return 0;
		x0 = t->x < x0 ? t->x : x0, x1 = t->x > x1 ? t->x : x1;
		y0 = t->y < y0 ? t->y : y0, y1 = t->y > y1 ? t->y : y1;
	}
	/* a screen-wide sheet (weather, tints, flashes) at any depth; else in fights only what is nearer
	   than 0.3 m (flames, sparks and other camera-facing cards are 3D), elsewhere nearer than 50
	   (menu sheets) */
	const int fight = rd32(0x8c24a584) == 1;
	return z > (fight ? 1.0f / 0.3f : 1.0f / 50) || x1 - x0 >= 320 || y1 - y0 >= 240;
}

/* VR world placement for this frame (xr3d_pass): model (camera space -> room-aligned stage),
   the game's projection, and the point the scene is centred on */
static float xr3d_model[16], xr3d_pr[4], xr3d_focus[2];
static u64 xr3d_seq_until;	/* M1_XR_SEQ=auto: preview pictures every frame until this render */
static float xr3d_mr_radius = -1;	/* MR: scenery farther than this from the focus is left out (m) */

/* a vertex to the room-aligned stage: un-project, then xr3d_model */
static void xr3d_to_stage(const TaVert *t, float o[3])
{
	const float Z = 1 / t->z;
	const float v[3] = { (t->x - xr3d_pr[0]) * Z / xr3d_pr[2], -(t->y - xr3d_pr[1]) * Z / xr3d_pr[3], -Z };
	const float *m = xr3d_model;
	for (int i = 0; i < 3; i++)
		o[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2] + m[12 + i];
}

/* MR: scenery with no vertex within the radius of the focus (far buildings, mountains) */
/* MR: a backdrop (0x8C03BC40) polygon that is water: lying flat (within 25 degrees) and wholly
   below the game camera. The sky panorama of the same part is not */
static int xr3d_water_poly(const TaCtx *c, const TaPoly *p)
{
	float a[3], b[3], d[3];
	const TaVert *v = &c->v[p->first];
	for (u32 k = 0; k < p->count; k++)
		if (!(fabsf(v[k].z) > 1e-7f && fabsf(v[k].z) < 1e20f))
			return 0;
	xr3d_to_stage(&v[0], a), xr3d_to_stage(&v[1], b), xr3d_to_stage(&v[2], d);
	const float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, w[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
	const float n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
	const float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (!(len > 0) || fabsf(n[1]) < 0.906f * len)
		return 0;
	const float cam_y = xr3d_model[13];
	for (u32 k = 0; k < p->count; k++)
	{
		float q[3];
		xr3d_to_stage(&v[k], q);
		if (q[1] > cam_y)
			return 0;
	}
	return 1;
}

/* VR eyes: a backdrop (0x8C03BC40) polygon that is real architecture, not the panorama: every
   corner within 300 m of the game camera (the panorama sits 1-3 km out) and not the flat water
   below the camera. Some stages draw buildings through the backdrop drawer (stage 8: the arches
   overhead, 8-12 m up); pinned behind everything as sky, the walls behind them showed through.
   Such polygons are drawn as ordinary geometry. M1_XR_BC40WORLD=0: all backdrop is sky (old) */
static int xr3d_bc40_world(const TaCtx *c, const TaPoly *p)
{
	static int on = -1;
	if (on < 0)
		on = getenv("M1_XR_BC40WORLD") ? atoi(getenv("M1_XR_BC40WORLD")) : 1;
	if (!on || p->count < 3)
		return 0;
	for (u32 k = 0; k < p->count; k++)
	{
		const float iw = fabsf(c->v[p->first + k].z);
		if (!(iw > 1.0f / 300 && iw < 1e20f))
			return 0;
	}
	return !xr3d_water_poly(c, p);
}

static int xr3d_mr_far(const TaCtx *c, const TaPoly *p)
{
	if (xr3d_mr_radius < 0)
		xr3d_mr_radius = getenv("M1_XR_MR_RADIUS") ? (float)atof(getenv("M1_XR_MR_RADIUS")) : 400;	/* 40 hid the temples / lava hall */
	for (u32 k = 0; k < p->count; k++)
	{
		const TaVert *t = &c->v[p->first + k];
		if (!(fabsf(t->z) > 1e-7f && fabsf(t->z) < 1e20f))
			continue;	/* (negative 1/w: behind the game camera, rebuilt by m1.c; counts too) */
		float w[3];
		xr3d_to_stage(t, w);
		const float dx = w[0] - xr3d_focus[0], dz = w[2] - xr3d_focus[1];
		if (dx * dx + dz * dz <= xr3d_mr_radius * xr3d_mr_radius)
			return 0;	/* a part of it is near: keep the whole polygon (walls, big floors) */
	}
	return 1;
}

/* Which polygons the eyes show, by the part of render_scene that drew them (TaPoly.owner,
   found with M1_XR_OWNERS=1 pictures): 0x8C03CF60 fighters, 0x8C03D720 weapons, 0x8C03B4E0
   arena floor, 0x8C03BD7E and 0x8C03BE92 stage scenery, 0x8C03BC40 sky/water backdrop,
   0 (drawn outside render_scene) small effects/lights.
   Anything else (sky, cloud and weather layers on some stages) is unknown.
   MR: fighters, weapons and floor; scenery and effects within the radius; nothing unknown.
   VR: everything, except unknown parts nearer than 100 m (camera-attached sheets: fog, rain). */
/* the backdrop's water bowl: steep polygons with the texture of its flat water. Its walls stand
   behind the game camera at the panorama's distance and rise above the horizon; the TV view never
   looks there. In 3D they showed as teal blocks over the mountains (Proving Grounds) */
static int xr3d_poly_normal_y(const TaCtx *c, const TaPoly *p, float *ny)
{
	const TaVert *v = &c->v[p->first];
	if (p->count < 3)
		return 0;
	for (u32 k = 0; k < 3; k++)
		if (!(fabsf(v[k].z) > 1e-7f && fabsf(v[k].z) < 1e20f))
			return 0;
	float a[3], b[3], d[3];
	xr3d_to_stage(&v[0], a), xr3d_to_stage(&v[1], b), xr3d_to_stage(&v[2], d);
	const float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, w[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
	const float n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
	const float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (!(len > 0))
		return 0;
	*ny = fabsf(n[1]) / len;
	return 1;
}
static int xr3d_water_wall(const TaCtx *c, const TaPoly *p)
{
	static int keep = -1;
	if (keep < 0)
		keep = getenv("M1_XR_WATERWALLS") ? atoi(getenv("M1_XR_WATERWALLS")) : 0;
	if (keep)
		return 0;
	/* this frame's water textures: those of flat backdrop polygons */
	static const TaCtx *seen_c;
	static u32 seen_np, seen_v0, ntex, tex[16];
	if (seen_c != c || seen_np != c->np || seen_v0 != c->p[0].first + c->p[0].count * 7u + c->p[0].tcw)
	{
		seen_c = c, seen_np = c->np, seen_v0 = c->p[0].first + c->p[0].count * 7u + c->p[0].tcw, ntex = 0;
		for (u32 i = 0; i < c->np; i++)
		{
			const TaPoly *q = &c->p[i];
			if (q->owner != 0x8c03bc40u || !xr3d_water_poly(c, q))
				continue;
			u32 k;
			for (k = 0; k < ntex && tex[k] != (q->tcw & 0x1fffffu); k++)
				;
			if (k == ntex && ntex < 16)
				tex[ntex++] = q->tcw & 0x1fffffu;
		}
	}
	float ny;
	if (!xr3d_poly_normal_y(c, p, &ny) || ny > 0.5f)
		return 0;
	for (u32 k = 0; k < ntex; k++)
		if (tex[k] == (p->tcw & 0x1fffffu))
			return 1;
	return 0;
}

static int xr3d_owner_skip(const TaCtx *c, const TaPoly *p)
{
	const u32 o = p->owner;
	static u32 hide_tcw = 1;	/* tests: M1_XR_HIDETCW=hex leaves out that texture's polygons */
	if (hide_tcw == 1)
		hide_tcw = getenv("M1_XR_HIDETCW") ? (u32)strtoul(getenv("M1_XR_HIDETCW"), 0, 16) : 0;
	if (hide_tcw && (p->tcw & 0x1fffffu) == (hide_tcw & 0x1fffffu))
		return 1;
	if (xr3d_room)	/* VR ROOM: the fighters and their weapons, nothing else (+ the shadow floor) */
		return o != 0x8c03cf60u && o != 0x8c03d720u && o != XR3D_ROOMFLOOR_OWNER && o != XR3D_ROOMSTAGE_OWNER;
	if (o == 0x8c03cf60u || o == 0x8c03d720u || o == 0x00f111edu)	/* + the lava/water hole fill */
		return 0;
	/* stage polygons the game cut at its camera's near plane: the cut corners (within 1 m of
	   the game camera) only make sense from there and turn into stretched fans in 3D (the lava
	   surface). The game camera is behind the player, so nothing visible is lost */
	if (o == 0x8c03b4e0u || o == 0x8c03b700u)	/* B700: Chaos (stage 14) floor */
		return 0;	/* the floor: its big polygons reach back to the camera, but are flat and fine */
	/* the lava stage (stage id 10 at 0x8C25B8BC): its backdrop part is only a plain orange cone
	   under the lava (48 polygons, one flat texture). On a TV the lava surface always covers it;
	   in 3D the lava has holes near the game camera (its own code drops what is behind that
	   camera) and the cone showed through as orange slabs. M1_XR_CONE=1 keeps it */
	if (o == 0x8c03bc40u && rd32(0x8c25b8bcu) == 10 && getenv("M1_XR_CONE") == 0)
		return 1;
	/* scenery wholly under the lava / water surface (the statues' submerged coils, full glow):
	   the hole fill does not cover what is drawn, so it showed as flat orange shards */
	if ((o == 0x8c03bd7eu || o == 0x8c03be92u) && xr3d_surf_stage == rd32(0x8c25b8bcu) && p->count >= 3)
	{
		const TaVert *v = &c->v[p->first];
		u32 k;
		for (k = 0; k < p->count; k++)
		{
			if (!(fabsf(v[k].z) > 1e-7f && fabsf(v[k].z) < 1e20f))
				break;
			float q[3];
			xr3d_to_stage(&v[k], q);
			if (q[1] >= xr3d_surf_h - 0.05f)
				break;
		}
		if (k == p->count)
			return 1;
	}
	/* lava / water surfaces and the sky/water backdrop: not drawn through the mesh projector
	   (m1.c vr_mesh_behind), so the game cuts them at its camera's near plane and the cut
	   corners stretch into slabs in 3D. Floors and walls go through the projector: kept whole */
	static int nearcut = -1;	/* M1_XR_NEARCUT=1: the old rule (the "fans" were really the lava cone) */
	if (nearcut < 0)
		nearcut = getenv("M1_XR_NEARCUT") ? atoi(getenv("M1_XR_NEARCUT")) : 0;
	if (nearcut && (o == 0x8c03ae6eu || o == 0x8c03bc40u))
		for (u32 k = 0; k < p->count; k++)
			if (c->v[p->first + k].z > 1.0f / 1.5f)
				return 1;
	/* scenery, water (0x8C03AE6E, guessed from its shape: under the camera out to 300 m),
	   sky/water backdrop, effects */
	const int known = o == 0x8c03bd7eu || o == 0x8c03be92u || o == 0x8c03ae6eu || o == 0x8c03bc40u || o == 0;
	if (xr3d_hide_stage)
	{
		/* MR: all lava / water (the fight stands in a lake or lava pool in the room); scenery
		   and effects near the fight; no sky */
		if (o == 0x8c03ae6eu)
			return 0;
		if (o == 0x8c03bc40u)
			return !xr3d_water_poly(c, p);
		return known ? xr3d_mr_far(c, p) : 1;
	}
	if (known)
		return 0;
	for (u32 k = 0; k < p->count; k++)
	{
		const float iw = c->v[p->first + k].z;
		if (iw > 1.0f / 100)
			return 1;
	}
	return 0;
}

static void draw_lists(TaCtx *c)
{
	gp_ctx = c, gp_nb = 0;
	gp_mark(0);
	fog_table_update();
	glEnable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glBindVertexArray(vao);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((c->nv + 3 * c->nmv + 4) * sizeof(TaVert)), 0, GL_STREAM_DRAW);
	glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)(c->nv * sizeof(TaVert)), c->v);
	upload_volumes(c);
	text_runs(c);
	fight_panels(c);
	tiled_layer(c);
	/* drawing order: opaque, punch-through, then translucent. Unless ISP_FEED_CFG bit 0
	   (presort) is set, the PowerVR sorts translucent polygons by depth itself: here per strip,
	   back to front by the strip's mean 1/w (smaller = farther) */
	static u32 *idx;
	static float *key;
	static u32 cap;
	if (c->np > cap)
	{
		cap = c->np;
		idx = realloc(idx, cap * sizeof(u32));
		key = realloc(key, cap * sizeof(float));
	}
	u32 n = 0, ntr = 0;
	static const int order[2] = { 0, 4 };
	for (int pass = 0; pass < 2; pass++)
		for (u32 i = 0; i < c->np; i++)
			if (c->p[i].list == order[pass])
				idx[n++] = i;
	const u32 first_tr = n;
	for (u32 i = 0; i < c->np; i++)
		if (c->p[i].list == 2)
		{
			float sum = 0;
			for (u32 k = 0; k < c->p[i].count; k++)
				sum += c->v[c->p[i].first + k].z;
			key[i] = c->p[i].count ? sum / c->p[i].count : 0;
			idx[n++] = i;
			ntr++;
		}
	if (!(hw_reg(0x005f8098) & 1))
	{
		/* stable insertion sort keeps submission order for equal depths */
		for (u32 a = first_tr + 1; a < n; a++)
		{
			const u32 v = idx[a];
			u32 b = a;
			while (b > first_tr && key[idx[b - 1]] > key[v])
			{
				idx[b] = idx[b - 1];
				b--;
			}
			idx[b] = v;
		}
	}
	(void)ntr;
	const int replaced = xr3d_on ? 0 : side_fill(c, idx, n);	/* 16:9 sides of a 4:3 background */
	int shaded = 0;
	/* polygons with the same state as the one before join its batch (state_apply, batch_flush) */
	glUniform1f(u_xoff, 0);
	st_valid = 0;
	for (u32 j = 0; j < n; j++)
		{
			if (j == 0)
				batch_flush(), gp_mark(1);
			if (j == first_tr && !shaded && !xr3d_hud && (!xr3d_on || xr3d_shadows_on()))
			{
				state_invalidate();
				batch_flush(), gp_mark(2);
				shadow_pass(c);
				shaded = 1;
				gp_mark(3);
			}
			const TaPoly *p = &c->p[idx[j]];
			if (p->count < 3 || (replaced == 1 && bg_layer[idx[j]]))
				continue;	/* a replaced background's own pieces */
			if (xr3d_hud && (p->cls == 0 || p->cls == M1_2D_SCREEN))
				continue;	/* the HUD picture: HUD, texts, tiles; not 3D, not full-screen pictures */
			static int skiplog = -1;
			if (skiplog < 0)
				skiplog = getenv("M1_XR_SKIPLOG") ? atoi(getenv("M1_XR_SKIPLOG")) : 0;
			if (xr3d_on && skiplog && p->owner && rd32(0x8c24a584) == 1)
			{	/* tests: 3D-owned polygons the eyes leave out, by reason (2D class, flat card, owner rule) */
				static u32 own[32], why[32][3], n_own;
				static u64 next_log;
				const int r = p->cls != 0 ? 0 : flat_near(c, p) ? 1 : xr3d_owner_skip(c, p) ? 2 : -1;
				if (r >= 0)
				{
					u32 k;
					for (k = 0; k < n_own && own[k] != p->owner; k++)
						;
					if (k == n_own && n_own < 32)
						own[n_own++] = p->owner;
					if (k < 32)
						why[k][r]++;
					if (r == 1 && skiplog == 2)
						printf("skip flat owner %08x cls %u count %u 1/w %.4f (%.2f m) x %.0f y %.0f\n", p->owner, p->cls, p->count, c->v[p->first].z, 1 / c->v[p->first].z, c->v[p->first].x, c->v[p->first].y);
				}
				if (rendered >= next_log && n_own)
				{
					next_log = rendered + 600;
					printf("xr3d: eyes leave out (2D class / flat card / owner rule):");
					for (u32 k = 0; k < n_own; k++)
						printf(" %08x %u/%u/%u", own[k], why[k][0], why[k][1], why[k][2]);
					printf("\n");
					memset(why, 0, sizeof(why)), n_own = 0;
				}
			}
			if (xr3d_on && (p->cls != 0 || flat_near(c, p) || xr3d_owner_skip(c, p) || (xr3d_only_drawer >= 0 && p->stage != xr3d_only_drawer) || (xr3d_only_owner != ~0u && p->owner != xr3d_only_owner)))
				continue;	/* VR eye: 2D (HUD, menus) is on the flat panel instead */
			xr3d_clipcut = xr3d_on && (p->owner == 0x8c03ae6eu || p->owner == 0x8c03bc40u);
			if (xr3d_clipcut && getenv("M1_XR_CLIPCUT"))
				xr3d_clip_iw = 1.0f / (float)atof(getenv("M1_XR_CLIPCUT"));
			static int skip_list = -2;	/* M1_SKIPLIST=n (debugging): leave out display list n */
			if (skip_list == -2)
				skip_list = getenv("M1_SKIPLIST") ? atoi(getenv("M1_SKIPLIST")) : -1;
			if ((int)p->list == skip_list)
				continue;
			static int skip_a = -2, skip_b = -1;	/* M1_SKIPPOLY=a[:b] (debugging): leave out polygons a..b */
			if (skip_a == -2)
			{
				skip_a = -1;
				if (getenv("M1_SKIPPOLY") && sscanf(getenv("M1_SKIPPOLY"), "%d:%d", &skip_a, &skip_b) == 1)
					skip_b = skip_a;
			}
			if ((int)idx[j] >= skip_a && (int)idx[j] <= skip_b)
				continue;
			static int only = -2;	/* M1_ONLYPOLY=n (debugging): draw polygon n alone */
			if (only == -2)
				only = getenv("M1_ONLYPOLY") ? atoi(getenv("M1_ONLYPOLY")) : -1;
			if (only >= 0 && (int)idx[j] != only)
				continue;
			PolyState s;
			static double slow_state = -1;	/* M1_SLOWSTATE=us (debugging): each polygon whose state_for takes longer */
			if (slow_state < 0)
				slow_state = getenv("M1_SLOWSTATE") ? atof(getenv("M1_SLOWSTATE")) : 0;
			const u64 gp_s0 = gp_level() >= 2 || slow_state > 0 ? SDL_GetPerformanceCounter() : 0;
			sf_v = c->v, sf_ctx = c;
			state_for(p, p->list, &s);
			sf_v = 0, sf_ctx = 0;
			if (gp_s0)
			{
				const u64 dt = SDL_GetPerformanceCounter() - gp_s0;
				gp_cpu[gp_phase == 3] += dt;
				const double us = (double)dt * 1e6 / (double)SDL_GetPerformanceFrequency();
				if (slow_state > 0 && us > slow_state)
					printf("slowstate: render %llu poly %u list %u cls %u tcw %08x tsp %08x tex %u filt %d: %.0f us\n",
						   (unsigned long long)rendered, idx[j], p->list, p->cls, p->tcw, p->tsp, s.tex, s.filt, us);
			}
			{
				/* M1_FLATPOLY=a:b (debugging): polygons a..b without their texture */
				static int fa = -2, fb = -1;
				if (fa == -2)
				{
					fa = -1;
					if (getenv("M1_FLATPOLY"))
						sscanf(getenv("M1_FLATPOLY"), "%d:%d", &fa, &fb);
				}
				if ((int)idx[j] >= fa && (int)idx[j] <= fb)
				{
					if (!getenv("M1_FLATKEEPTEX"))
						s.mode = -1;
					s.alpha_ref = -1.0f;
				}
			}
			float xa, xk, ua, uk;
			wide_map(c, p, &xa, &xk, &ua, &uk);
			if (replaced == 2 && bg_layer[idx[j]])
				xa = 320, xk = 1 / view_zoom, ua = 0, uk = 1;	/* stretched background: the picture's full width */
			s.xmap[0] = xa, s.xmap[1] = xk;
			s.umap[0] = ua, s.umap[1] = uk;
			if (p->clip == 2)
			{
				const float cx0 = 320 + (xa + (p->clip_rect[0] - xa) * xk - 320) * view_zoom,
							cx1 = 320 + (xa + (p->clip_rect[2] - xa) * xk - 320) * view_zoom;
				const int x0 = vp_x + (int)(cx0 * vp_w / tgt_w), x1 = vp_x + (int)(cx1 * vp_w / tgt_w);
				const int y0 = vp_y + vp_h - p->clip_rect[3] * vp_h / tgt_h, y1 = vp_y + vp_h - p->clip_rect[1] * vp_h / tgt_h;
				s.scissor = 1;
				s.sc[0] = x0, s.sc[1] = y0, s.sc[2] = x1 - x0, s.sc[3] = y1 - y0;
			}
			else if (bg_tiled_picture && replaced != 2 && p->cls == M1_2D_TILED)
			{
				/* the mission battle map: its scroll margin beyond the 4:3 screen (issue #17) is
				   left out, so the sides show the background setting (blur, black, ...) */
				const float cx0 = 320 + (xa + (0 - xa) * xk - 320) * view_zoom,
							cx1 = 320 + (xa + (640 - xa) * xk - 320) * view_zoom;
				const int x0 = vp_x + (int)(cx0 * vp_w / tgt_w), x1 = vp_x + (int)(cx1 * vp_w / tgt_w);
				s.scissor = 1;
				s.sc[0] = x0, s.sc[1] = vp_y, s.sc[2] = x1 - x0, s.sc[3] = vp_h;
			}
			if (xr3d_on)
				s.scissor = 0;	/* tile clips are screen rectangles: not in the eyes */
			/* state_for may have decoded a texture: gl_upload_texture sent the batch first */
			if (!st_valid || memcmp(&s, &st_cur, sizeof(s)))
			{
				batch_flush();
				state_apply(&s, 1);
			}
			int bad = 0;
			for (u32 k = 0; k < p->count && !bad; k++)
				bad = vert_bad(&c->v[p->first + k]);
			if (!bad)
			{
				if (!b_n)
					gp_batch_tcw = p->tcw, gp_batch_tsp = p->tsp, gp_batch_isp = p->isp, gp_batch_list = p->list;
				batch_add(p->first, p->count);
			}
			else
			{
				batch_flush();
				draw_strip(c, p);	/* without the triangles that have a bad vertex */
			}
			if (p->cls == M1_2D_TILED && xk != 1 && tiled_period > 0 && !bg_tiled_picture && !(replaced == 2 && bg_layer[idx[j]]))
			{
				/* copies one period or more to either side fill 16:9 (virtual x -249..889); a 4:3
				   layer's copies only where the layer itself draws nothing, so nothing is drawn twice */
				batch_flush();
				float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f;
				for (u32 k = 0; k < p->count; k++)
				{
					const TaVert *v = &c->v[p->first + k];
					x0 = fminf(x0, v->x), x1 = fmaxf(x1, v->x), y0 = fminf(y0, v->y);
				}
				const int r = tiled_row_of(y0);
				const float rx0 = r >= 0 ? tiled_row[r].x0 : tiled_x0, rx1 = r >= 0 ? tiled_row[r].x1 : tiled_x1;
				int moved = 0;
				for (int m = -4; m <= 4; m++)
				{
					const float d = m * tiled_period;
					if (m == 0 || x1 + d < -250 || x0 + d > 890 || (x1 + d > rx0 + 1 && x0 + d < rx1 - 1))
						continue;
					glUniform1f(u_xoff, d * xk);
					moved = 1;
					draw_strip(c, p);
				}
				if (moved)
					glUniform1f(u_xoff, 0);
			}
		}
	batch_flush();
	if (!shaded && !xr3d_hud && (!xr3d_on || xr3d_shadows_on()))
		gp_mark(2), shadow_pass(c);
	gp_mark(4);
	glDisable(GL_BLEND);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_STENCIL_TEST);
}

/* Render to texture: FB_W_SOF1 bit 24 set (as Flycast decides). The picture goes to VRAM
   (64-bit layout) at FB_W_SOF1, FB_X_CLIP/FB_Y_CLIP wide/high, FB_W_LINESTRIDE * 8 bytes per
   line, in the FB_W_CTRL pack mode (0 0555, 1 565, 2 4444, 3 1555 with alpha threshold,
   4-6 32-bit). */
void hw_vram_touch(u32 offset, u32 len);
static double perf_rtt[3];	/* M1_PERF: render to texture draw, read back, to VRAM */
static u64 perf_now(void) { return SDL_GetPerformanceCounter(); }
static GLuint rtt_fbo, rtt_color, rtt_depth;
static u64 rtt_count;

static void render_to_texture(TaCtx *c)
{
	const u32 sof = hw_reg(0x005f8060) & (VRAM_SIZE - 1);
	const u32 xc = hw_reg(0x005f8068), yc = hw_reg(0x005f806c);
	const u32 w = ((xc >> 16) & 0x7ff) + 1, h = ((yc >> 16) & 0x3ff) + 1;
	const u32 ctrl = hw_reg(0x005f8048), pack = ctrl & 7, bpp = pack >= 4 ? 4 : 2;
	u32 stride = (hw_reg(0x005f804c) & 0x1ff) * 8;
	if (!stride)
		stride = w * bpp;
	if (w > 1024 || h > 1024)
		return;
	if (!rtt_fbo)
	{
		glGenFramebuffers(1, &rtt_fbo);
		glGenTextures(1, &rtt_color);
		glGenRenderbuffers(1, &rtt_depth);
		glBindTexture(GL_TEXTURE_2D, rtt_color);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1024, 1024, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
		glBindRenderbuffer(GL_RENDERBUFFER, rtt_depth);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, 1024, 1024);
		glBindFramebuffer(GL_FRAMEBUFFER, rtt_fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rtt_color, 0);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rtt_depth);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, rtt_fbo);
	glViewport(0, 0, (GLsizei)w, (GLsizei)h);
	glUniform2f(u_target, (float)w, (float)h);
	glUniform1f(u_xzoom, 1);
	vp_x = vp_y = 0; vp_w = tgt_w = (int)w; vp_h = tgt_h = (int)h;
	const u32 bg = background_colour();
	glClearColor(((bg >> 16) & 255) / 255.0f, ((bg >> 8) & 255) / 255.0f, (bg & 255) / 255.0f, (bg >> 24) / 255.0f);
	glClearDepth(1.0);
	glDepthMask(GL_TRUE);
	glStencilMask(0xff);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
	const u64 t0 = perf_now();
	draw_lists(c);	/* tgt_w != 640 here: no widescreen mapping inside render targets */
	const u64 t1 = perf_now();
	static u8 px[1024 * 1024 * 4];
	glReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, px);
	const u64 t2 = perf_now();
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	u8 *vram = hw_vram();
	const u32 threshold = (ctrl >> 16) & 255;
	for (u32 y = 0; y < h; y++)
	{
		const u8 *src = px + (h - 1 - y) * w * 4;	/* GL rows are bottom-up */
		const u32 line = sof + y * stride;
		for (u32 x = 0; x < w; x++, src += 4)
		{
			const u32 r = src[0], g = src[1], b = src[2], a = src[3];
			u32 v;
			switch (pack)
			{
			case 0: v = (r >> 3) << 10 | (g >> 3) << 5 | b >> 3 | (ctrl & 0x8000); break;
			case 1: v = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3; break;
			case 2: v = (a >> 4) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | b >> 4; break;
			case 3: v = (a >= threshold ? 0x8000u : 0) | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3; break;
			default: v = a << 24 | r << 16 | g << 8 | b; break;
			}
			memcpy(vram + ((line + x * bpp) & (VRAM_SIZE - 1)), &v, bpp);
		}
		hw_vram_touch(line, w * bpp);
	}
	const double f = 1000.0 / (double)SDL_GetPerformanceFrequency();
	perf_rtt[0] += (double)(t1 - t0) * f, perf_rtt[1] += (double)(t2 - t1) * f, perf_rtt[2] += (double)(perf_now() - t2) * f;
	rtt_count++;
}

u64 render_rtt_count(void) { return rtt_count; }
u64 render_count(void) { return rendered; }
double video_ms(void) { return (double)SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency(); }	/* wall clock (tex.c) */

/* M1_RECORD=out.mp4 (footage): every V Blank, the last finished frame (at the drawing resolution,
   M1_RESOLUTION) goes to ffmpeg (M1_FFMPEG, default "ffmpeg") at exactly 60 frames a second, so
   it lines up with M1_WAV, which is made from the same virtual clock; a frame is repeated while
   the game draws nothing (loading). Runs at any speed (M1_FAST): nothing depends on real time.
   M1_RECORD_FROM=n: start at V Blank n. */
/* an output name not taken yet: a lobby match restarts the program, and the new process must
   not overwrite its parent's recording (name.mp4, then name-1.mp4, ...); also for M1_WAV */
const char *record_name(const char *path)
{
	static char buf[4][1024];
	static int k;
	char *b = buf[k++ & 3];
	snprintf(b, 1024, "%s", path);
	const char *dot = strrchr(path, '.');
	const int stem = dot ? (int)(dot - path) : (int)strlen(path);
	for (int n = 1; n < 100; n++)
	{
		FILE *f = fopen(b, "rb");
		if (!f)
			break;
		fclose(f);
		snprintf(b, 1024, "%.*s-%d%s", stem, path, n, dot ? dot : "");
	}
	return b;
}
static FILE *rec_pipe;
static u8 *rec_px;
static int rec_w, rec_h;
static u64 rec_vblank, rec_frames;
static void rec_close(void)
{
	if (rec_pipe)
	{
#ifdef _WIN32
		_pclose(rec_pipe);
#else
		pclose(rec_pipe);
#endif
		rec_pipe = 0;
		printf("record: %llu frames\n", (unsigned long long)rec_frames);
	}
}
void video_record_vblank(void)
{
	static int on = -1;
	static u64 from;
	if (on < 0)
	{
		on = getenv("M1_RECORD") != 0 && video_enabled();
		from = getenv("M1_RECORD_FROM") ? strtoull(getenv("M1_RECORD_FROM"), 0, 10) : 0;
	}
	const u64 vb = rec_vblank++;
	if (!on || vb < from)
		return;
	if (!rec_pipe)
	{
		/* the size comes from M1_RESOLUTION: the first V Blanks come before the first frame and
		   are recorded black, so the video starts with the audio (M1_WAV) */
		if (!res_w)
		{
			printf("record: set M1_RESOLUTION (for example 3840x2160)\n");
			on = 0;
			return;
		}
		rec_w = res_w, rec_h = res_h;
		char cmd[2048];
		const char *ff = getenv("M1_FFMPEG") ? getenv("M1_FFMPEG") : "ffmpeg";
		const char *out = record_name(getenv("M1_RECORD"));
		snprintf(cmd, sizeof(cmd), "\"\"%s\" -loglevel error -y -f rawvideo -pix_fmt rgb24 -s %dx%d -r 60 -i - -vf vflip "
				 "-c:v libx264 -preset fast -crf 12 -pix_fmt yuv420p \"%s\"\"", ff, rec_w, rec_h, out);
#ifdef _WIN32
		rec_pipe = _popen(cmd, "wb");
#else
		rec_pipe = popen(cmd, "w");
#endif
		if (!rec_pipe)
		{
			printf("record: cannot start %s\n", ff);
			on = 0;
			return;
		}
		rec_px = malloc((size_t)rec_w * rec_h * 3);
		atexit(rec_close);
		printf("record: %dx%d at 60 fps from V Blank %llu to %s\n", rec_w, rec_h, (unsigned long long)vb, getenv("M1_RECORD"));
	}
	if (!resolve_fbo || frame_w != rec_w || frame_h != rec_h)
		memset(rec_px, 0, (size_t)rec_w * rec_h * 3);	/* nothing drawn yet: black */
	else
	{
		glBindFramebuffer(GL_READ_FRAMEBUFFER, resolve_fbo);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		m1_read_rgb(0, 0, rec_w, rec_h, rec_px);
		glBindFramebuffer(GL_FRAMEBUFFER, frame_fbo);
	}
	fwrite(rec_px, 1, (size_t)rec_w * rec_h * 3, rec_pipe);
	rec_frames++;
}

static void render_frame_draw(TaCtx *c);

/* VR (M1_XR3D=1): the frame's 3D polygons drawn again for each eye, rebuilt in 3D from screen
   x, y and 1/w with the game's projection (g_proj_focal 0x8C266C20, aspect scales 0x8C266C28/2C,
   screen centre 0x8C266C18/1C), then the flat picture as a panel for menus and HUD. */
static float ram_float(u32 a)
{
	const u32 u = rd32(a);
	float f;
	memcpy(&f, &u, 4);
	return f;
}

/* the game's projection from RAM: centre x, y and focal x, y in pixels */
static void xr3d_projection(float pr[4])
{
	float f = ram_float(0x8c266c20), ax = ram_float(0x8c266c28), ay = ram_float(0x8c266c2c);
	float cx = ram_float(0x8c266c18), cy = ram_float(0x8c266c1c);
	if (!(f > 50 && f < 5000)) f = 614.6f;	/* 320 / tan(27.5 deg) */
	if (!(ax > 0.1f && ax < 4)) ax = 1;
	if (!(ay > 0.1f && ay < 4)) ay = 1;
	if (!(cx > 0 && cx < 2000)) cx = 320;
	if (!(cy > 0 && cy < 2000)) cy = 240;
	pr[0] = cx, pr[1] = cy, pr[2] = f * ax, pr[3] = f * ay;
}

/* once in a while: how far the 3D is (game units), to set the scale */
static void xr3d_stats(const TaCtx *c, const float pr[4])
{
	static u64 next;
	if (rendered < next)
		return;
	next = rendered + 300;
	float zmin = 1e30f, zmax = 0;
	double zsum = 0;
	u32 nz = 0, nflat = 0, npoly = 0, nstage = 0;
	for (u32 i = 0; i < c->np; i++)
		if (c->p[i].cls == 0 && c->p[i].count >= 3)
		{
			if (flat_near(c, &c->p[i]))
			{
				nflat++;
				continue;
			}
			npoly++;
			nstage += c->p[i].stage != 0;
			for (u32 k = 0; k < c->p[i].count; k++)
			{
				const float iw = c->v[c->p[i].first + k].z;
				if (iw > 1e-7f && iw < 1e20f)
				{
					const float z = 1 / iw;
					zmin = z < zmin ? z : zmin, zmax = z > zmax ? z : zmax, zsum += z, nz++;
				}
			}
		}
	{
		/* per owner (render_scene's child that drew it): polygons and depth range */
		static u32 ow[16], on[16], otr[16];
		static float oxy[16];	/* farthest a vertex lands from the screen centre (px): clamping shows as a round number */
		static float omin[16], omax[16];
		int no = 0;
		for (u32 i = 0; i < c->np; i++)
		{
			const TaPoly *p = &c->p[i];
			if (p->cls || p->count < 3 || flat_near(c, p))
				continue;
			int k;
			for (k = 0; k < no && ow[k] != p->owner; k++)
				;
			if (k == no)
			{
				if (no == 16)
					continue;
				ow[k] = p->owner, on[k] = 0, otr[k] = 0, oxy[k] = 0, omin[k] = 1e30f, omax[k] = 0, no++;
			}
			on[k]++;
			otr[k] += p->list == 2;
			for (u32 j = 0; j < p->count; j++)
			{
				const float iw = c->v[p->first + j].z;
				const float vx = fabsf(c->v[p->first + j].x - 320), vy = fabsf(c->v[p->first + j].y - 240);
				if (vx < 1e20f && vy < 1e20f)
					oxy[k] = fmaxf(oxy[k], fmaxf(vx, vy));
				if (iw > 1e-7f && iw < 1e20f)
				{
					const float z = 1 / iw;
					omin[k] = z < omin[k] ? z : omin[k], omax[k] = z > omax[k] ? z : omax[k];
				}
			}
		}
		{
			/* the flat (constant-depth) polygons left out as screen sheets, by owner: count,
			   translucent, depth, and how wide (pixels) the widest is */
			u32 fo[8] = { 0 }, fn[8] = { 0 }, ft[8] = { 0 };
			float fz0[8], fz1[8], fw[8] = { 0 };
			int nf = 0;
			for (u32 i = 0; i < c->np; i++)
			{
				const TaPoly *p = &c->p[i];
				if (p->cls || p->count < 3 || !flat_near(c, p))
					continue;
				int k;
				for (k = 0; k < nf && fo[k] != p->owner; k++)
					;
				if (k == nf)
				{
					if (nf == 8)
						continue;
					fo[k] = p->owner, fz0[k] = 1e30f, fz1[k] = 0, nf++;
				}
				fn[k]++, ft[k] += p->list == 2;
				const float z = 1 / c->v[p->first].z;
				fz0[k] = z < fz0[k] ? z : fz0[k], fz1[k] = z > fz1[k] ? z : fz1[k];
				float x0 = 1e30f, x1 = -1e30f;
				for (u32 j = 0; j < p->count; j++)
					x0 = fminf(x0, c->v[p->first + j].x), x1 = fmaxf(x1, c->v[p->first + j].x);
				fw[k] = fmaxf(fw[k], x1 - x0);
			}
			printf("xr3d: flat sheets left out by owner (polys/translucent, depth, widest px):");
			for (int k = 0; k < nf; k++)
				printf(" %08x %u/%u %.1f-%.1f %.0f |", fo[k], fn[k], ft[k], fz0[k], fz1[k], fw[k]);
			printf("\n");
		}
		{
			/* M1_XR_DUMPOWNER=hex (tests): that owner's polygons, every vertex, to xr3d_owner_dump_N.txt */
			const char *dn = getenv("M1_XR_DUMPOWNER");
			if (dn)
			{
				const u32 want = (u32)strtoul(dn, 0, 16);
				char name[64];
				snprintf(name, sizeof(name), "xr3d_owner_dump_%lu.txt", (unsigned long)rendered);
				FILE *f = fopen(name, "w");
				for (u32 i = 0; f && i < c->np; i++)
				{
					const TaPoly *p = &c->p[i];
					if (p->owner != want)
						continue;
					fprintf(f, "poly %u list %d cls %d count %u isp %08x tsp %08x tcw %08x\n", i, p->list, p->cls, p->count, p->isp, p->tsp, p->tcw);
					for (u32 j = 0; j < p->count; j++)
					{
						const TaVert *t = &c->v[p->first + j];
						float q[3];
						xr3d_to_stage(t, q);
						fprintf(f, "  %g %g %g  stage %.2f %.2f %.2f  uv %g %g  col %08x ofs %08x\n", t->x, t->y, t->z, q[0], q[1], q[2], t->u, t->v, t->col, t->ofs);
					}
				}
				if (f)
					fclose(f);
			}
		}
		printf("xr3d: stage ids %u %u %u\n", rd32(0x8c25b8bcu), rd32(0x8c25b8c0u), rd32(0x8c25bc88u));
		printf("xr3d: by owner (polys/translucent, depth):");
		for (int k = 0; k < no; k++)
			printf(" %08x %u/%u %.1f-%.1f %.0fpx |", ow[k], on[k], otr[k], omin[k], omax[k], oxy[k]);
		printf("\n");
	}
	printf("xr3d: render %llu mode %u: proj %.0f,%.0f f %.1f/%.1f; %u 3D polys (%u stage), depth min %.1f mean %.1f max %.1f; %u near flat polys left out\n",
		   (unsigned long long)rendered, rd32(0x8c24a584), pr[0], pr[1], pr[2], pr[3], npoly, nstage, nz ? zmin : 0, nz ? zsum / nz : 0, zmax, nflat);
}

/* one eye (or preview view): clear, then the 3D polygons with mvp */
/* Lava / water hole fill (VR eyes, fights). The game never draws its lava and water behind its
   own camera, and the player stands in front of that camera, so the surface had holes. Each
   frame: the largest flat, well-placed lava/water triangle (owner 0x8C03AE6E) gives the surface's
   height, texture and how the texture lies on it; a grid of quads of that surface, 3 cm lower,
   is added to the frame for the eyes only. Where the game drew its surface, that covers the
   grid; in the holes the grid shows. Kept from the last good frame while the stage is the same.
   M1_XR_FILL=0: off */
static struct
{
	int ok;
	u32 stage;
	TaPoly tmpl;
	float A[2][3];	/* texture map: u = A[0][0]*(x-ox) + A[0][1]*(z-oz) + A[0][2], v likewise */
	float ox, oz, rms;
	float fa, fb;	/* per-corner fog: offset alpha = fa + fb * (distance from the game camera) */
	int vfog;	/* 0 none, 1 the distance fit, 2 the nearest game corner's (the lava's glow) */
	u32 fitstage;	/* stage+1 whose last good distance fit fa, fb hold (0: none) */
	float nx[512], nz[512];	/* game corners (stage x, z) with their colours: each fill corner */
	u32 ncol[512], nofs[512];	/* blends its 3 nearest (the lava's shading and glow) */
	int nn;
	int nfit;
	u32 col, ofs;
	float h;	/* the surface height (stage space), smoothed */
	int rings;	/* the surface's texture is clamped in v (lava): ring layout */
} xr3d_fill;

static void m3_inverse(const float *m, float o[9])	/* the 3x3 part of a column-major 4x4 */
{
	const float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
	const float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
	const float det = a * A + b * B + c * C;
	const float r = det != 0 ? 1 / det : 0;
	o[0] = A * r, o[1] = -(b * i - c * h) * r, o[2] = (b * f - c * e) * r;
	o[3] = B * r, o[4] = (a * i - c * g) * r, o[5] = -(a * f - c * d) * r;
	o[6] = C * r, o[7] = -(a * h - b * g) * r, o[8] = (a * e - b * d) * r;
}

static float xr3d_iso_s;	/* lava/water texels per metre, held per stage (0 = none) */
/* adds the fill to c; returns 1 if it did (the caller puts nv/np back after the eyes) */
static int xr3d_fill_add(TaCtx *c)
{
	static int on = -1;
	if (on < 0)
		on = getenv("M1_XR_FILL") ? atoi(getenv("M1_XR_FILL")) : 1;
	if (!on)
		return 0;
	const u32 stage = rd32(0x8c25b8bcu);
	if (xr3d_fill.ok && xr3d_fill.stage != stage)
		xr3d_fill.ok = 0;
	/* the surface: every lava/water vertex 1.5 m to 200 m ahead of the game camera and within
	   80 m of it (the game's clipped corners nearer than that carry wrong texture coordinates).
	   Height = median of their heights (the lava has deeper pools); the texture map = least-squares
	   fit of their (u, v) over stage x, z, using those within 0.3 m of the median */
	enum { MAXC = 4096 };
	static float cx_[MAXC], cy_[MAXC], cz_[MAXC], cu_[MAXC], cv_[MAXC], sh[MAXC];
	static u32 cp_[MAXC], cvx[MAXC];
	double fs[5] = { 0 }, faa = 0;	/* fog fit: n, sum r, sum r^2, sum a, sum r*a; sum a^2 */
	static float fgx[MAXC], fgz[MAXC];
	static u32 fgc[MAXC], fgo[MAXC];
	int nf = 0;
	int nc = 0;
	const float camx = xr3d_model[12], camz = xr3d_model[14];
	/* the fighters' feet (their lowest corner): the surface must be lower than that (stage 3 has
	   water at other heights, and a fill above the arena covers it) */
	float feet = 1e30f;
	for (u32 i = 0; i < c->np; i++)
		if (c->p[i].owner == 0x8c03cf60u && c->p[i].cls == 0)
			for (u32 k = 0; k < c->p[i].count; k++)
			{
				const TaVert *t = &c->v[c->p[i].first + k];
				if (t->z > 1e-4f && t->z < 1e4f)
				{
					float q[3];
					xr3d_to_stage(t, q);
					feet = q[1] < feet ? q[1] : feet;
				}
			}
	int above = 0;
	for (u32 i = 0; i < c->np && nc < MAXC; i++)
	{
		const TaPoly *p = &c->p[i];
		if (p->owner != 0x8c03ae6eu || p->list != 0 || p->cls || p->count < 3)
			continue;
		for (u32 k = 0; k < p->count && nc < MAXC; k++)
		{
			const TaVert *t = &c->v[p->first + k];
			if (!(t->z > 1.0f / 200 && t->z < 1.0f / 1.5f && fabsf(t->x) < 1e6f && fabsf(t->y) < 1e6f))
				continue;
			float q[3];
			xr3d_to_stage(t, q);
			const float mx = q[0] - camx, mz = q[2] - camz;
			if (mx * mx + mz * mz > 80 * 80)
				continue;
			if (q[1] > feet - 0.1f)
			{
				above++;
				continue;
			}
			cx_[nc] = q[0], cy_[nc] = q[1], cz_[nc] = q[2], cu_[nc] = t->u, cv_[nc] = t->v, cp_[nc] = i, cvx[nc] = p->first + k, nc++;
			if (((p->tsp >> 22) & 3) == 1)
			{
				const double r = sqrt((double)mx * mx + (double)mz * mz), al = (t->ofs >> 24) / 255.0;
				fs[0] += 1, fs[1] += r, fs[2] += r * r, fs[3] += al, fs[4] += r * al, faa += al * al;
			}
			fgx[nf] = q[0], fgz[nf] = q[2], fgc[nf] = t->col, fgo[nf] = t->ofs, nf++;
		}
	}
	if (nc >= 3)
	{
		memcpy(sh, cy_, nc * sizeof(float));
		for (int x = 1; x < nc; x++)	/* insertion sort: the median */
			for (int y = x; y > 0 && sh[y - 1] > sh[y]; y--)
			{
				const float tmp = sh[y];
				sh[y] = sh[y - 1], sh[y - 1] = tmp;
			}
		const float med = sh[nc * 3 / 4];	/* the upper quarter: the main surface, not a deep pool */
		/* the texture map: the game lays its texture out per polygon (no one map over the
		   whole surface), so it comes from one triangle with every corner good and at the median
		   height: the nearest one with a real area */
		double M[3][3] = { { 0 } }, R[2][3] = { { 0 } };
		int n = 0, best = -1;
		float bestd = 1e30f, bestdg = 0, curdg = 0;
		u32 bvx = 0;
		for (u32 i = 0; i < c->np; i++)
		{
			const TaPoly *p = &c->p[i];
			if (p->owner != 0x8c03ae6eu || p->list != 0 || p->cls || p->count < 3)
				continue;
			for (u32 k = 0; k + 2 < p->count; k++)
			{
				const TaVert *t = &c->v[p->first + k];
				float q[3][3];
				int good = 1;
				for (int j = 0; j < 3 && good; j++)
				{
					good = t[j].z > 1.0f / 200 && t[j].z < 1.0f / 1.5f && fabsf(t[j].x) < 1e6f && fabsf(t[j].y) < 1e6f;
					if (good)
						xr3d_to_stage(&t[j], q[j]), good = fabsf(q[j][1] - med) <= 0.3f;
				}
				if (!good)
					continue;
				const float area = fabsf((q[1][0] - q[0][0]) * (q[2][2] - q[0][2]) - (q[1][2] - q[0][2]) * (q[2][0] - q[0][0]));
				const float mx = (q[0][0] + q[1][0] + q[2][0]) / 3 - camx, mz = (q[0][2] + q[1][2] + q[2][2]) / 3 - camz;
				const float d = mx * mx + mz * mz;
				if (area < 2 || d > 150 * 150 || d >= bestd)
					continue;
				/* how stretched the texture is on it: the ratio of the two singular values of
				   d(u,v)/d(x,z); the nearest lava triangle is often a long strip (streaks) */
				{
					const float ax = q[1][0] - q[0][0], az = q[1][2] - q[0][2], bx = q[2][0] - q[0][0], bz = q[2][2] - q[0][2];
					const float det = ax * bz - az * bx;
					const float du1 = t[1].u - t[0].u, du2 = t[2].u - t[0].u, dv1 = t[1].v - t[0].v, dv2 = t[2].v - t[0].v;
					/* G = [du1 du2; dv1 dv2] * inverse([ax bx; az bz]) */
					const float g00 = (du1 * bz - du2 * az) / det, g01 = (-du1 * bx + du2 * ax) / det;
					const float g10 = (dv1 * bz - dv2 * az) / det, g11 = (-dv1 * bx + dv2 * ax) / det;
					const float fro = g00 * g00 + g01 * g01 + g10 * g10 + g11 * g11, dg = fabsf(g00 * g11 - g01 * g10);
					/* s1^2 + s2^2 = fro, s1 s2 = dg: ratio r with r + 1/r = fro / dg */
					if (!(dg > 1e-9f) || fro / dg > 3 + 1.0f / 3)
						continue;
					curdg = dg;
				}
				bestd = d, bvx = p->first + k, best = 0, bestdg = curdg;
				memset(M, 0, sizeof(M)), memset(R, 0, sizeof(R));
				for (int j = 0; j < 3; j++)
				{
					const double f[3] = { q[j][0] - camx, q[j][2] - camz, 1 };
					for (int r = 0; r < 3; r++)
					{
						for (int w = 0; w < 3; w++)
							M[r][w] += f[r] * f[w];
						R[0][r] += f[r] * t[j].u, R[1][r] += f[r] * t[j].v;
					}
				}
				n = 3;
				cp_[0] = i;
			}
		}
		if (best >= 0)
			cvx[0] = bvx;
		best = best >= 0 ? 0 : -1;
		const double D = M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
						 M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
		if (best >= 0 && fabs(D) > 1e-9)
		{
			float A[2][3];
			for (int w = 0; w < 2; w++)	/* Cramer's rule */
				for (int col = 0; col < 3; col++)
				{
					double T[3][3];
					memcpy(T, M, sizeof(T));
					for (int r = 0; r < 3; r++)
						T[r][col] = R[w][r];
					A[w][col] = (float)((T[0][0] * (T[1][1] * T[2][2] - T[1][2] * T[2][1]) - T[0][1] * (T[1][0] * T[2][2] - T[1][2] * T[2][0]) +
										 T[0][2] * (T[1][0] * T[2][1] - T[1][1] * T[2][0])) / D);
				}
			const double e = (double)bestd * 3;	/* logged as 'error': the triangle's distance (m) */
			if (!xr3d_fill.ok)
				xr3d_fill.h = med;
			const TaPoly *p = &c->p[cp_[best]];
			xr3d_fill.ok = 1, xr3d_fill.stage = stage, xr3d_fill.tmpl = *p;
			/* the lava clamps v (crust 0 .. glow 1 per triangle): the fill makes rings of it;
			   water repeats: the plain even map */
			xr3d_fill.rings = (xr3d_fill.tmpl.tsp >> 15) & 1;
			xr3d_fill.tmpl.tsp &= ~(3u << 15);	/* repeat the texture (the game clamps it on its own strips) */
			if (xr3d_fill.rings && (!getenv("M1_XR_FILLRINGS") || atoi(getenv("M1_XR_FILLRINGS"))))
				xr3d_fill.tmpl.tsp |= 1u << 17;	/* rings: v mirrored (crust, glow, crust ...) */
			xr3d_fill.tmpl.isp &= ~(3u << 27);	/* no culling: the grid's winding is not the game's */
			xr3d_fill.tmpl.isp &= ~(1u << 26);	/* writes depth: what lies under the surface (the sky's
								   lower cone) stays hidden, though drawn later */
			/* per-corner fog (the water on stage 3): a straight-line fit of the game's corners' fog
			   over their distance from the game camera, so each fill corner gets its own */
			xr3d_fill.vfog = ((xr3d_fill.tmpl.tsp >> 22) & 3) == 1 && fs[0] >= 2 ? 2 : 0;
			if (xr3d_fill.vfog)
			{
				const double den = fs[0] * fs[2] - fs[1] * fs[1], da = fs[0] * faa - fs[3] * fs[3];
				const double b = fabs(den) > 1e-9 ? (fs[0] * fs[4] - fs[1] * fs[3]) / den : 0;
				const double cv = fs[0] * fs[4] - fs[1] * fs[3];
				const double r2 = den > 1e-9 && da > 1e-9 ? cv * cv / (den * da) : 0;
				const double a = (fs[3] - b * fs[1]) / fs[0];
				/* a believable distance fog (stage 3 water): rising, little at the camera; a
				   frame with few corners can fit nonsense: the stage's last good fit is kept */
				if (b > 0 && b < 0.1 && a > -0.5 && a < 0.6 && r2 > 0.8)
					xr3d_fill.fb = (float)b, xr3d_fill.fa = (float)a, xr3d_fill.fitstage = stage + 1;
				if (xr3d_fill.fitstage == stage + 1)
					xr3d_fill.vfog = 1;
				/* else something else (the lava's glow): the blended corners' own */
			}
			else if (((xr3d_fill.tmpl.tsp >> 22) & 3) == 1)
				xr3d_fill.tmpl.tsp &= ~(3u << 22);	/* no fit: the fog table by distance */
			{
				const int stp = nf / 512 + 1;
				xr3d_fill.nn = 0;
				for (int x = 0; x < nf && xr3d_fill.nn < 512; x += stp)
				{
					const int k = xr3d_fill.nn++;
					xr3d_fill.nx[k] = fgx[x], xr3d_fill.nz[k] = fgz[x], xr3d_fill.ncol[k] = fgc[x], xr3d_fill.nofs[k] = fgo[x];
				}
			}
			/* the game lays the lava texture out per triangle, each its own way; one triangle's
			   map stretched over the whole fill gave long stripes. Keep only its size: the same
			   texels per metre in every direction (M1_XR_FILLISO=0: the triangle's own map) */
			{
				static int iso = -1;
				if (iso < 0)
					iso = getenv("M1_XR_FILLISO") ? atoi(getenv("M1_XR_FILLISO")) : 1;
				static u32 iso_stage = ~0u, iso_n;
				static double iso_acc;
				if (iso_stage != stage)
					iso_stage = stage, iso_n = 0, iso_acc = 0, xr3d_iso_s = 0;
				if (iso && bestdg > 0 && iso_n < 120)	/* the size: the mean of the first 120 frames, then held */
					iso_acc += log(sqrt((double)bestdg)), iso_n++, xr3d_iso_s = (float)exp(iso_acc / iso_n);
				if (iso && xr3d_iso_s > 0)
				{	/* u = s * stage x, v = s * stage z (fx, fz are relative to the game camera) */
					const float s = xr3d_iso_s;
					A[0][0] = s, A[0][1] = 0, A[0][2] = s * camx, A[1][0] = 0, A[1][1] = s, A[1][2] = s * camz;
				}
			}
			memcpy(xr3d_fill.A, A, sizeof(A));
			xr3d_fill.ox = camx, xr3d_fill.oz = camz, xr3d_fill.rms = (float)sqrt(e / n), xr3d_fill.nfit = n;
			xr3d_fill.col = c->v[cvx[best]].col, xr3d_fill.ofs = c->v[cvx[best]].ofs;
			xr3d_fill.h += (med - xr3d_fill.h) * 0.1f;	/* smoothed */
			if (xr3d_fill.h > feet - 0.1f || fabsf(med - xr3d_fill.h) > 1)
				xr3d_fill.h = med;	/* never over the fighters' feet; jumps (new placement) at once */
		}
	}
	if (!xr3d_fill.ok)
		return 0;
	xr3d_surf_h = xr3d_fill.h, xr3d_surf_stage = xr3d_fill.stage;
	const float h = xr3d_fill.h - 0.03f;
	if (rendered % 300 == 0)
	{
		float fy = 0;	/* the floor's mean height, for comparison */
		int fn = 0;
		for (u32 i = 0; i < c->np; i++)
			if (c->p[i].owner == 0x8c03b4e0u)
				for (u32 k = 0; k < c->p[i].count; k++)
				{
					const TaVert *t = &c->v[c->p[i].first + k];
					if (t->z > 1e-6f && t->z < 1e6f)
					{
						float q[3];
						xr3d_to_stage(t, q);
						fy += q[1], fn++;
					}
				}
		printf("xr3d: fill h %.2f (feet %.2f, %d water corners above them left out) floor %.2f cam %.2f, texture from %d corners: u %.3f %.3f v %.3f %.3f per m, triangle %.0f m away, fog %s %.3f + %.4f/m, tsp %08x tcw %08x\n", h, feet, above, fn ? fy / fn : 0,
			xr3d_model[13], xr3d_fill.nfit, xr3d_fill.A[0][0], xr3d_fill.A[0][1], xr3d_fill.A[1][0], xr3d_fill.A[1][1], xr3d_fill.rms, xr3d_fill.vfog == 2 ? "nearest corner" : xr3d_fill.vfog ? "distance fit" : "table", xr3d_fill.fa, xr3d_fill.fb, xr3d_fill.tmpl.tsp, xr3d_fill.tmpl.tcw);
	}
	const float *m = xr3d_model;
	float inv[9];
	m3_inverse(m, inv);
	enum { N = 40 };
	const float cell = 8.0f, cx = m[12], cz = m[14];	/* centred on the game camera, 320 m */
	static int rings = -1;	/* M1_XR_FILLRINGS=0: the plain texture map (stripes on the lava) */
	if (rings < 0)
		rings = getenv("M1_XR_FILLRINGS") ? atoi(getenv("M1_XR_FILLRINGS")) : 1;
	const int ring = rings && xr3d_fill.rings;
	/* ring mode (lava): one glow for the whole fill, the median of the game's lava corners
	   (smoothed): copying the nearest corner gave large plain patches from the far ones */
	static float ring_glow = -1;
	static u32 ring_stage = ~0u;
	if (ring && xr3d_fill.nn > 0)
	{
		u32 hist[256] = { 0 }, acc = 0, med;
		for (int x = 0; x < xr3d_fill.nn; x++)
			hist[xr3d_fill.nofs[x] >> 24]++;
		for (med = 0; med < 255 && (acc += hist[med]) < (u32)xr3d_fill.nn / 2; med++)
			;
		if (ring_glow < 0 || ring_stage != stage)
			ring_glow = (float)med, ring_stage = stage;
		ring_glow += ((float)med - ring_glow) * 0.03f;
	}
	if (c->nv + (N + 1) * (N + 1) + 4 * N * N >= TA_MAXV || c->np + N * N >= TA_MAXP)
		return 0;
	const u32 v0 = c->nv;
	for (int gz = 0; gz <= N; gz++)
		for (int gx = 0; gx <= N; gx++)
		{
			float S[3] = { cx + (gx - N / 2) * cell, h, cz + (gz - N / 2) * cell };
			if (ring)
			{	/* a web: ring gz at 2 m * 1.13^gz (to ~270 m), spoke gx every 9 degrees */
				const float rr = 2.0f * powf(1.13f, (float)gz), an = gx * (6.2831853f / N);
				S[0] = cx + rr * cosf(an), S[2] = cz + rr * sinf(an);
			}
			const float r[3] = { S[0] - m[12], S[1] - m[13], S[2] - m[14] };
			const float X = inv[0] * r[0] + inv[1] * r[1] + inv[2] * r[2];	/* inv is row-major */
			const float Y = inv[3] * r[0] + inv[4] * r[1] + inv[5] * r[2];
			const float Zc = inv[6] * r[0] + inv[7] * r[1] + inv[8] * r[2];
			float d = -Zc;	/* depth in front of the game camera; negative behind it */
			if (fabsf(d) < 0.02f)
				d = d < 0 ? -0.02f : 0.02f;
			TaVert *t = &c->v[c->nv++];
			t->x = X / d * xr3d_pr[2] + xr3d_pr[0];
			t->y = -Y / d * xr3d_pr[3] + xr3d_pr[1];
			t->z = 1 / d;
			const float fx = S[0] - xr3d_fill.ox, fz = S[2] - xr3d_fill.oz;
			t->u = xr3d_fill.A[0][0] * fx + xr3d_fill.A[0][1] * fz + xr3d_fill.A[0][2];
			t->v = xr3d_fill.A[1][0] * fx + xr3d_fill.A[1][1] * fz + xr3d_fill.A[1][2];
			if (ring)
			{	/* the lava texture runs from crust (v 0) to glow (v 1), one wave per game triangle
				   (~15 m): rings around the game camera, v mirrored; u = 24 repeats around */
				const float rx = S[0] - m[12], rz = S[2] - m[14];
				t->v = sqrtf(rx * rx + rz * rz) / 15.0f;
				t->u = gx * (24.0f / N);	/* spoke gx = N is spoke 0 again, 24 repeats on */
			}
			t->col = xr3d_fill.col, t->ofs = xr3d_fill.ofs;
			if (xr3d_fill.nn > 0)	/* colours: the 3 nearest game corners, by inverse distance */
			{
				float bd[3] = { 1e30f, 1e30f, 1e30f };
				int bi[3] = { -1, -1, -1 };
				for (int x = 0; x < xr3d_fill.nn; x++)
				{
					const float ex = S[0] - xr3d_fill.nx[x], ez = S[2] - xr3d_fill.nz[x], dd = ex * ex + ez * ez;
					for (int j = 0; j < 3; j++)
						if (dd < bd[j])
						{
							for (int l = 2; l > j; l--)
								bd[l] = bd[l - 1], bi[l] = bi[l - 1];
							bd[j] = dd, bi[j] = x;
							break;
						}
				}
				float ac[2][4] = { { 0 } }, wsum = 0;
				for (int j = 0; j < 3; j++)
					if (bi[j] >= 0)
					{
						const float wgt = 1.0f / (sqrtf(bd[j]) + 1.0f);
						const u32 cc[2] = { xr3d_fill.ncol[bi[j]], xr3d_fill.nofs[bi[j]] };
						for (int l = 0; l < 2; l++)
							for (int ch = 0; ch < 4; ch++)
								ac[l][ch] += wgt * ((cc[l] >> (ch * 8)) & 255);
						wsum += wgt;
					}
				u32 out[2] = { 0, 0 };
				for (int l = 0; l < 2; l++)
					for (int ch = 0; ch < 4; ch++)
						out[l] |= (u32)(ac[l][ch] / wsum + 0.5f) << (ch * 8);
				t->col = out[0], t->ofs = out[1];
			}
			if (ring && ring_glow >= 0)
				t->ofs = (t->ofs & 0x00ffffffu) | (u32)(ring_glow + 0.5f) << 24;
			if (xr3d_fill.vfog == 1)
			{
				const float rx = S[0] - m[12], rz = S[2] - m[14];
				float al = xr3d_fill.fa + xr3d_fill.fb * sqrtf(rx * rx + rz * rz);
				al = al < 0 ? 0 : al > 1 ? 1 : al;
				t->ofs = (t->ofs & 0x00ffffffu) | (u32)(al * 255 + 0.5f) << 24;
			}
			if (getenv("M1_XR_FILLDEBUG") && rendered % 300 == 0)
			{
				float q[3];
				xr3d_to_stage(t, q);
				const float err = fabsf(q[0] - S[0]) + fabsf(q[1] - S[1]) + fabsf(q[2] - S[2]);
				if (err > 0.1f)
					printf("xr3d: fill corner %d,%d off by %.2f m: want %.2f %.2f %.2f got %.2f %.2f %.2f (d %.4f, x %g y %g)\n", gx, gz, err, S[0], S[1], S[2], q[0], q[1], q[2], d, t->x, t->y);
			}
		}
	/* each quad: its own 4-vertex strip (copies, so every strip's vertices are consecutive) */
	for (int gz = 0; gz < N; gz++)
		for (int gx = 0; gx < N; gx++)
		{
			const u32 first = c->nv;
			const u32 k[4] = { v0 + gz * (N + 1) + gx, v0 + gz * (N + 1) + gx + 1, v0 + (gz + 1) * (N + 1) + gx, v0 + (gz + 1) * (N + 1) + gx + 1 };
			for (int j = 0; j < 4; j++)
				c->v[c->nv++] = c->v[k[j]];
			static int dbg = -1;	/* M1_XR_FILLDEBUG=1 (tests): red = crosses the game camera's plane, blue = behind it */
			if (dbg < 0)
				dbg = getenv("M1_XR_FILLDEBUG") ? atoi(getenv("M1_XR_FILLDEBUG")) : 0;
			if (dbg)
			{
				int neg = 0;
				for (int j = 0; j < 4; j++)
					neg += c->v[first + j].z < 0;
				for (int j = 0; j < 4; j++)
					c->v[first + j].col = neg == 4 ? 0xff4040ffu : neg ? 0xffff4040u : 0xff40ff40u;
			}
			TaPoly *q = &c->p[c->np++];
			*q = xr3d_fill.tmpl;
			q->first = first, q->count = 4, q->owner = XR3D_FILL_OWNER, q->clip = 0, q->shadow = 0, q->sprite = 0;
		}
	return 1;
}

/* Lava / water (AE6E) in the eyes: the game lays its texture out per triangle of a fan around
   its camera (wedges from anywhere else); here every corner gets u = s * stage x, v = s * stage z
   (s = the fill's held size), texture repeated. Put back by xr3d_lava_restore after the eyes.
   M1_XR_LAVAMAP=0: off */
static float *lava_old;
static u32 *lava_tsp, lava_nv, lava_np, lava_cap, lava_pcap;
static u32 *lava_vi, *lava_pi, *lava_ofs;
static void xr3d_lava_remap(TaCtx *c)
{
	static int on = -1;
	if (on < 0)
		on = getenv("M1_XR_LAVAMAP") ? atoi(getenv("M1_XR_LAVAMAP")) : 0;	/* off: the game's own layout is a crust/glow wave per triangle, meant */
	lava_nv = lava_np = 0;
	if (!on || !(xr3d_iso_s > 0))
		return;
	const float s = xr3d_iso_s;
	for (u32 i = 0; i < c->np; i++)
	{
		TaPoly *p = &c->p[i];
		if (p->owner != 0x8c03ae6eu || p->cls || p->list != 0)
			continue;
		if (lava_np >= lava_pcap)
		{
			lava_pcap = lava_pcap ? lava_pcap * 2 : 1024;
			lava_tsp = realloc(lava_tsp, lava_pcap * sizeof(u32)), lava_pi = realloc(lava_pi, lava_pcap * sizeof(u32));
		}
		lava_tsp[lava_np] = p->tsp, lava_pi[lava_np++] = i;
		p->tsp &= ~(3u << 15) & ~(3u << 17);	/* repeat, no mirror */
		for (u32 k = 0; k < p->count; k++)
		{
			TaVert *t = &c->v[p->first + k];
			if (!(fabsf(t->z) > 1e-7f && fabsf(t->z) < 1e20f && fabsf(t->x) < 1e7f && fabsf(t->y) < 1e7f))
				continue;
			if (lava_nv >= lava_cap)
			{
				lava_cap = lava_cap ? lava_cap * 2 : 8192;
				lava_old = realloc(lava_old, lava_cap * 2 * sizeof(float)), lava_vi = realloc(lava_vi, lava_cap * sizeof(u32));
				lava_ofs = realloc(lava_ofs, lava_cap * sizeof(u32));
			}
			float q[3];
			xr3d_to_stage(t, q);
			lava_old[lava_nv * 2] = t->u, lava_old[lava_nv * 2 + 1] = t->v, lava_ofs[lava_nv] = t->ofs, lava_vi[lava_nv++] = p->first + k;
			t->u = s * q[0], t->v = s * q[2];
		}
	}
	/* its glow (offset alpha = per-corner fog amount) is also laid out in rings and spokes
	   around the game camera: bright bands from anywhere else. Every corner (and the fill) gets
	   one value instead: the median of the frame, smoothed. M1_XR_LAVAGLOW=0: the game's own */
	static int glow = -1;
	if (glow < 0)
		glow = getenv("M1_XR_LAVAGLOW") ? atoi(getenv("M1_XR_LAVAGLOW")) : 1;
	if (!glow || lava_nv == 0)
		return;
	u32 hist[256] = { 0 };
	for (u32 j = 0; j < lava_nv; j++)
		hist[lava_ofs[j] >> 24]++;
	u32 acc = 0, med = 0;
	for (med = 0; med < 255 && (acc += hist[med]) < lava_nv / 2; med++)
		;
	static float sm = -1;
	static u32 sm_stage = ~0u;
	const u32 stage = rd32(0x8c25b8bcu);
	if (sm < 0 || sm_stage != stage)
		sm = (float)med, sm_stage = stage;
	sm += ((float)med - sm) * 0.02f;
	const u32 a = (u32)(sm + 0.5f) << 24;
	for (u32 j = 0; j < lava_nv; j++)
		c->v[lava_vi[j]].ofs = (c->v[lava_vi[j]].ofs & 0x00ffffffu) | a;
	for (u32 i = 0; i < c->np; i++)
		if (c->p[i].owner == XR3D_FILL_OWNER)
			for (u32 k = 0; k < c->p[i].count; k++)
				c->v[c->p[i].first + k].ofs = (c->v[c->p[i].first + k].ofs & 0x00ffffffu) | a;
	if (rendered % 300 == 0)
		printf("xr3d: lava map %.4f per m, glow %u (median %u) over %u corners\n", s, a >> 24, med, lava_nv);
}
static void xr3d_lava_restore(TaCtx *c)
{
	for (u32 j = 0; j < lava_nv; j++)
		c->v[lava_vi[j]].u = lava_old[j * 2], c->v[lava_vi[j]].v = lava_old[j * 2 + 1], c->v[lava_vi[j]].ofs = lava_ofs[j];
	for (u32 j = 0; j < lava_np; j++)
		c->p[lava_pi[j]].tsp = lava_tsp[j];
	lava_nv = lava_np = 0;
}

/* World cache (VR eyes, fights): the game draws only the scenery its own camera sees, so in the
   headset everything behind / beside that camera was black. Every scenery and floor polygon the
   game draws is remembered in stage space; one the game does not draw this frame is drawn from
   memory (re-projected to the game camera's screen like the fill, so the eye pass rebuilds it).
   A remembered polygon whose middle lies in the game's view but was not drawn is forgotten (moved
   or gone). Cleared on a new stage. M1_XR_CACHE=0: off. Log `xr3d: world cache`. */
typedef struct
{
	u64 key;
	TaPoly p;
	u32 seen, nv;
	float mid[3];	/* middle (stage) */
	float (*q)[3];	/* stage positions */
	TaVert *t;		/* uv and colours as last drawn */
	u8 alive;
} XrCacheEnt;
enum { XRC_MAX = 32768, XRC_HASH = 65536 };
static XrCacheEnt *xrc_e;
static int *xrc_h;
static u32 xrc_n, xrc_frame, xrc_stage = ~0u, xrc_matched;
static float xrc_shift;

static int xr3d_cache_owner(u32 o)
{
	return o == 0x8c03bd7eu || o == 0x8c03be92u;	/* scenery (the floor jumbled: left out) */
}

static void xr3d_cache_reset(void)
{
	for (u32 i = 0; i < xrc_n; i++)
		free(xrc_e[i].q), free(xrc_e[i].t);
	xrc_n = 0;
	for (int i = 0; i < XRC_HASH; i++)
		xrc_h[i] = -1;
}

static int xr3d_cache_find(u64 key, int add)
{
	u32 h = (u32)(key ^ (key >> 29)) & (XRC_HASH - 1);
	for (;; h = (h + 1) & (XRC_HASH - 1))
	{
		const int i = xrc_h[h];
		if (i < 0)
		{
			if (!add || xrc_n >= XRC_MAX)
				return -1;
			xrc_h[h] = (int)xrc_n;
			memset(&xrc_e[xrc_n], 0, sizeof(xrc_e[0]));
			xrc_e[xrc_n].key = key;
			return (int)xrc_n++;
		}
		if (xrc_e[i].key == key)
			return i;
	}
}

static void xr3d_cache_add(TaCtx *c)
{
	static int on = -1;
	if (on < 0)
	{
		extern int m1_vr_nocull(void);	/* the game draws every piece itself (m1.c): no need */
		on = getenv("M1_XR_CACHE") ? atoi(getenv("M1_XR_CACHE")) : !m1_vr_nocull();
	}
	if (!on)
		return;
	if (!xrc_e)
	{
		xrc_e = calloc(XRC_MAX, sizeof(*xrc_e));
		xrc_h = malloc(XRC_HASH * sizeof(int));
		if (!xrc_e || !xrc_h)
		{
			on = 0;
			return;
		}
		xrc_n = 0;
		for (int i = 0; i < XRC_HASH; i++)
			xrc_h[i] = -1;
	}
	const u32 stage = rd32(0x8c25b8bcu);
	if (stage != xrc_stage)
		xr3d_cache_reset(), xrc_stage = stage;
	xrc_frame++;
	const u32 np0 = c->np;
	int added = 0;
	/* 1. remember what the game drew */
	for (u32 i = 0; i < np0; i++)
	{
		const TaPoly *p = &c->p[i];
		if (!xr3d_cache_owner(p->owner) || p->cls || p->count < 3 || p->count > 64 || p->sprite)
			continue;
		const TaVert *v = &c->v[p->first];
		float q[64][3];
		int ok = 1;
		/* the key: what it is (texture, words, corners' uv) and where (its middle on a 2 m grid);
		   the neighbouring cells are searched too, the rebuilt positions wobble a little */
		u64 shape = 1469598103934665603ull ^ p->tcw ^ ((u64)p->tsp << 32) ^ ((u64)p->count << 20) ^ p->list;
		float mid[3] = { 0, 0, 0 };
		int front = 1;	/* every corner in front of the game camera: positions exact */
		for (u32 k = 0; k < p->count && ok; k++)
		{
			ok = fabsf(v[k].z) > 1e-7f && fabsf(v[k].z) < 1e20f && fabsf(v[k].x) < 1e7f && fabsf(v[k].y) < 1e7f;
			if (!ok)
				break;
			front &= v[k].z > 1.0f / 2000 && v[k].z < 10;
			xr3d_to_stage(&v[k], q[k]);
			for (int j = 0; j < 3; j++)
				ok &= fabsf(q[k][j]) < 1e5f, mid[j] += q[k][j] / p->count;
			u32 uv[2];
			memcpy(&uv[0], &v[k].u, 4), memcpy(&uv[1], &v[k].v, 4);
			shape = (shape ^ uv[0]) * 1099511628211ull, shape = (shape ^ uv[1]) * 1099511628211ull;
		}
		if (!ok)
			continue;
		const int cx0 = (int)floorf(mid[0] / 2), cy0 = (int)floorf(mid[1] / 2), cz0 = (int)floorf(mid[2] / 2);
		int e = -1;
		float bd = 1.5f * 1.5f;
		for (int dx = -1; dx <= 1; dx++)
			for (int dy = -1; dy <= 1; dy++)
				for (int dz = -1; dz <= 1; dz++)
				{
					const u64 key = (shape ^ ((u64)(u32)(cx0 + dx) * 73856093u) ^ ((u64)(u32)(cy0 + dy) * 19349663u << 21) ^ ((u64)(u32)(cz0 + dz) * 83492791u << 42)) | 1;
					const int f = xr3d_cache_find(key, 0);
					if (f >= 0 && xrc_e[f].seen != xrc_frame)
					{
						const float ex = xrc_e[f].mid[0] - mid[0], ey = xrc_e[f].mid[1] - mid[1], ez = xrc_e[f].mid[2] - mid[2];
						if (ex * ex + ey * ey + ez * ez < bd)
							bd = ex * ex + ey * ey + ez * ez, e = f;
					}
				}
		if (e >= 0 && !front)
		{
			xrc_e[e].seen = xrc_frame;	/* the game draws it (rebuilt behind its camera): no copy */
			continue;
		}
		if (!front)
			continue;
		if (e >= 0)
			xrc_shift += sqrtf(bd), xrc_matched++;
		else
		{
			const u64 key = (shape ^ ((u64)(u32)cx0 * 73856093u) ^ ((u64)(u32)cy0 * 19349663u << 21) ^ ((u64)(u32)cz0 * 83492791u << 42)) | 1;
			e = xr3d_cache_find(key, 1);
			if (e < 0 || xrc_e[e].seen == xrc_frame)
				continue;	/* full, or a twin already taken this frame */
		}
		XrCacheEnt *E = &xrc_e[e];
		memcpy(E->mid, mid, sizeof(mid));
		if (E->nv != p->count)
		{
			free(E->q), free(E->t);
			E->q = malloc(p->count * sizeof(*E->q)), E->t = malloc(p->count * sizeof(TaVert));
			if (!E->q || !E->t)
			{
				free(E->q), free(E->t), E->q = 0, E->t = 0, E->nv = 0, E->alive = 0;
				continue;
			}
			E->nv = p->count;
			added++;
		}
		memcpy(E->q, q, p->count * sizeof(*E->q));
		memcpy(E->t, v, p->count * sizeof(TaVert));
		E->p = *p, E->seen = xrc_frame, E->alive = 1;
	}
	/* 2. draw what it did not */
	const float *m = xr3d_model;
	float inv[9];
	m3_inverse(m, inv);
	int drawn = 0, dropped = 0, live = 0;
	for (u32 e = 0; e < xrc_n; e++)
	{
		XrCacheEnt *E = &xrc_e[e];
		if (!E->alive)
			continue;
		live++;
		if (E->seen == xrc_frame)
			continue;
		if (c->nv + E->nv >= TA_MAXV || c->np + 1 >= TA_MAXP)
			break;
		if (xr3d_fill.ok && xr3d_fill.stage == stage)
		{	/* wholly under the lava / water surface (statue parts): the hole fill would not hide it */
			float top = -1e30f;
			for (u32 k = 0; k < E->nv; k++)
				top = E->q[k][1] > top ? E->q[k][1] : top;
			if (top < xr3d_fill.h - 0.05f)
				continue;
		}
		const u32 first = c->nv;
		float mx = 0, my = 0, md = 0;
		for (u32 k = 0; k < E->nv; k++)
		{
			const float r[3] = { E->q[k][0] - m[12], E->q[k][1] - m[13], E->q[k][2] - m[14] };
			const float X = inv[0] * r[0] + inv[1] * r[1] + inv[2] * r[2];
			const float Y = inv[3] * r[0] + inv[4] * r[1] + inv[5] * r[2];
			float d = -(inv[6] * r[0] + inv[7] * r[1] + inv[8] * r[2]);
			if (fabsf(d) < 1e-3f)
				d = d < 0 ? -1e-3f : 1e-3f;
			TaVert *t = &c->v[c->nv++];
			*t = E->t[k];
			t->x = X / d * xr3d_pr[2] + xr3d_pr[0];
			t->y = -Y / d * xr3d_pr[3] + xr3d_pr[1];
			t->z = 1 / d;
			mx += X, my += Y, md += d;
		}
		/* its middle inside the game's view, well in front: the game would have drawn it */
		mx /= E->nv, my /= E->nv, md /= E->nv;
		if (md > 2)
		{
			const float sx = mx / md * xr3d_pr[2] + xr3d_pr[0], sy = -my / md * xr3d_pr[3] + xr3d_pr[1];
			if (sx > 16 && sx < 624 && sy > 16 && sy < 464)
			{
				E->alive = 0, c->nv = first, dropped++;
				continue;
			}
		}
		TaPoly *P = &c->p[c->np++];
		*P = E->p;
		P->first = first, P->count = E->nv, P->clip = 0, P->shadow = 0;
		if (getenv("M1_XR_CACHEDEBUG"))	/* tests: what the game did not draw itself, magenta */
			for (u32 k = 0; k < E->nv; k++)
				c->v[first + k].col = 0xffff00ffu, c->v[first + k].ofs = 0;
		drawn++;
	}
	if (xrc_n >= XRC_MAX - 64)	/* full: keep the living, forget the dead */
	{
		u32 w = 0;
		for (u32 e = 0; e < xrc_n; e++)
			if (xrc_e[e].alive)
				xrc_e[w++] = xrc_e[e];
			else
				free(xrc_e[e].q), free(xrc_e[e].t);
		xrc_n = w;
		for (int i = 0; i < XRC_HASH; i++)
			xrc_h[i] = -1;
		for (u32 e = 0; e < xrc_n; e++)
		{
			u32 h = (u32)(xrc_e[e].key ^ (xrc_e[e].key >> 29)) & (XRC_HASH - 1);
			while (xrc_h[h] >= 0)
				h = (h + 1) & (XRC_HASH - 1);
			xrc_h[h] = (int)e;
		}
	}
	if (rendered % 300 == 0)
		printf("xr3d: world cache stage %u: %d remembered, %d drawn from memory, %d new, %d forgotten, matched %u moved %.3f m\n", stage, live, drawn, added, dropped, xrc_matched, xrc_matched ? xrc_shift / xrc_matched : 0);
	xrc_matched = 0, xrc_shift = 0;
}

static int xr3d_views = 1;	/* matrices in the eye pass: 2 = multiview (both eyes at once) */
static void xr3d_draw_view(TaCtx *c, u32 bg, const float mvp[16], const float pr[4], int mr)
{
	glUseProgram(prog);
	glUniform1i(u_xr3d, 1);
	glUniformMatrix4fv(u_xr_mvp, xr3d_views, GL_FALSE, mvp);
	glUniform4f(u_xr_proj, pr[0], pr[1], pr[2], pr[3]);
	glDisable(GL_SCISSOR_TEST);
	if (mr)
		glClearColor(getenv("M1_XR_MRGREY") ? 0.5f : 0, getenv("M1_XR_MRGREY") ? 0.5f : 0, getenv("M1_XR_MRGREY") ? 0.5f : 0, 0);	/* tests: a grey "room" */
	else
		glClearColor(((bg >> 16) & 255) / 255.0f, ((bg >> 8) & 255) / 255.0f, (bg & 255) / 255.0f, 1);
	glClearDepth(1.0);
	glDepthMask(GL_TRUE);
	glStencilMask(0xff);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
	xr3d_on = 1;
	draw_lists(c);
	xr3d_on = 0, xr3d_clipcut = 0;
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);	/* the room floor may have left it off */
	glDepthRange(0.0, 1.0);	/* the fill may have left it at the far end */
	st_valid = 0;
	glUniform1i(u_xr3d, 0);
}

/* the bound framebuffer, every step-th pixel, as a PPM (diagnostic pictures) */
static void xr3d_save(const char *name, int w, int h, int step)
{
	u8 *px = malloc((size_t)w * h * 4);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
	const int ow = w / step, oh = h / step;
	FILE *f = fopen(name, "wb");
	if (f)
	{
		fprintf(f, "P6\n%d %d\n255\n", ow, oh);
		for (int y = oh - 1; y >= 0; y--)
			for (int x = 0; x < ow; x++)
				fwrite(px + ((size_t)y * step * w + (size_t)x * step) * 4, 1, 3, f);
		fclose(f);
		printf("xr3d: saved %s (%dx%d)\n", name, ow, oh);
	}
	free(px);
}

static void m4_mul(float o[16], const float a[16], const float b[16])
{
	float t[16];
	for (int col = 0; col < 4; col++)
		for (int r = 0; r < 4; r++)
			t[col * 4 + r] = a[r] * b[col * 4] + a[4 + r] * b[col * 4 + 1] + a[8 + r] * b[col * 4 + 2] + a[12 + r] * b[col * 4 + 3];
	memcpy(o, t, sizeof(t));
}

/* What the game camera is looking at, on the stage: the mean position of the fighters and
   weapons near the middle of the screen. In a fight that is between the fighters,
   in an intro the fighter being shown, at the end the winner. Smoothed; a jump (cut) snaps.
   Needs xr3d_model / xr3d_pr set. */
static float xr3d_heading;	/* the game camera's smoothed heading on the stage (radians) */
static int xr3d_heading_set;
/* VR ROOM: the height the fighters stand on (stage space). Their lowest corner each frame (feet,
   or a body lying down); the ground is the lowest of those over the last ~2 s, so jumps do not
   lift it; it follows changes smoothly.
   Ring outs: once both fighters have stood on the ground together, one that drops more than 0.6 m
   below it has fallen out and no longer counts, or the stage (and the winner) would rise as the
   other falls; xr3d_update_focus holds the view still meanwhile (xr3d_fallen). Both that low and
   steady for 3 s: a lower floor after all. A new fight starts afresh. M1_XR_RINGOUT=0: old */
static float xr3d_room_g;	/* this frame's ground (stage y) */
static int xr3d_fallen;	/* VR ROOM: bit 0 P1, bit 1 P2 is below the ground (ring out) */
static float xr3d_ground(const TaCtx *c)
{
	enum { W = 120 };
	static float hist[2][W], g, prev[2];	/* per fighter: a falling one leaves no trace in the ground */
	static int n, pos, have, settled, steady, on = -1;
	static u64 last_render;
	if (on < 0)
		on = !(getenv("M1_XR_RINGOUT") && !atoi(getenv("M1_XR_RINGOUT")));
	if (on && rendered > last_render + 30)	/* not drawn for a while: another fight */
		n = pos = have = settled = steady = xr3d_fallen = 0;
	last_render = rendered;
	float low2[2] = { 1e30f, 1e30f }, low = 1e30f;
	for (u32 i = 0; i < c->np; i++)
		if (c->p[i].owner == 0x8c03cf60u && c->p[i].cls == 0)
			for (u32 k = 0; k < c->p[i].count; k++)
			{
				const TaVert *t = &c->v[c->p[i].first + k];
				if (t->z > 1e-4f && t->z < 1e4f)
				{
					float q[3];
					xr3d_to_stage(t, q);
					float *l = &low2[c->p[i].player == 2];
					*l = q[1] < *l ? q[1] : *l;
				}
			}
	{	/* tests: M1_XR_FAKEFALL=frames: P2 falls like in a ring out (to -30 m) for 4 s of every that many frames */
		static int fake = -1;
		if (fake < 0)
			fake = getenv("M1_XR_FAKEFALL") ? atoi(getenv("M1_XR_FAKEFALL")) : 0;
		const int at = fake ? (int)(rendered % (u64)fake) : 0;
		if (at && at < 240 && low2[1] < 1e29f)
			low2[1] -= fminf(30, 4.9f * (at / 60.f) * (at / 60.f));
	}
	const int seen = (low2[0] < 1e29f) | (low2[1] < 1e29f) << 1;
	int fallen = 0;
	if (on && settled > 30)
	{
		for (int k = 0; k < 2; k++)
			if (!(seen >> k & 1))
				fallen |= xr3d_fallen & 1 << k;	/* out of sight: as it was */
			else if (low2[k] < g - 0.6f)
				fallen |= 1 << k;
		steady = seen == 3 && fallen == 3 && fabsf(low2[0] - prev[0]) < 0.03f && fabsf(low2[1] - prev[1]) < 0.03f ? steady + 1 : 0;
		if (steady > 180)
			fallen = 0, n = pos = have = steady = 0;
	}
	else if (seen == 3 && fabsf(low2[0] - low2[1]) < 0.3f)
		settled++;
	else
		settled = 0;
	prev[0] = low2[0], prev[1] = low2[1];
	if (fallen != xr3d_fallen)
		printf("xr3d: ring out: P1 %s, P2 %s (ground %.2f, lowest P1 %.2f P2 %.2f)\n", fallen & 1 ? "fallen" : "in", fallen & 2 ? "fallen" : "in", g,
			   seen & 1 ? low2[0] : 0.f, seen & 2 ? low2[1] : 0.f);
	xr3d_fallen = fallen;
	for (int k = 0; k < 2; k++)
		if (!(fallen >> k & 1))
			low = low2[k] < low ? low2[k] : low;
	if (low > 1e29f)
		return have ? g : 0;
	for (int w = 0; w < 2; w++)
		if (fallen >> w & 1)
			for (int k = 0; k < W; k++)
				hist[w][k] = low2[w] = 1e30f;	/* nor later, when it is back for the next round */
	hist[0][pos] = low2[0], hist[1][pos] = low2[1], pos = (pos + 1) % W, n += n < W;
	float m = 1e30f;
	for (int k = 0; k < n; k++)
		for (int w = 0; w < 2; w++)
			if (!(fallen >> w & 1))
				m = hist[w][k] < m ? hist[w][k] : m;
	if (m > 1e29f)
		return g;
	if (!have || fabsf(m - g) > 1.5f)
		g = m, have = 1;	/* first frame, or a cut to another place: at once */
	else
		g += (m - g) * 0.05f;
	static u64 next;
	if (rendered >= next)
		next = rendered + 300, printf("xr3d: room ground %.2f (lowest fighter corner now %.2f)\n", g, low);
	return g;
}

/* VR ROOM controls (xr.c reads it): the game takes left/right and up/down as seen by its TV camera.
   The room view stays put, so when that camera is on the other side of the fight, the pad would
   act mirrored. Bit 0: swap left/right (P1's side on the TV picture differs from P1's side as seen
   from the room view), bit 1: swap up/down (the TV camera looks the other way). M1_XR_ROOM_FLIP=0
   off, 1 left/right only, 3 both (default) */
int xr3d_room_flip;
static void xr3d_room_flip_update(const double ps[3][4], float hx, float hz)
{
	static int mask = -1;
	if (mask < 0)
		mask = getenv("M1_XR_ROOM_FLIP") ? atoi(getenv("M1_XR_ROOM_FLIP")) & 3 : 3;
	int f = xr3d_room_flip;
	const float s1 = (float)(ps[1][3] / ps[1][2]), s2 = (float)(ps[2][3] / ps[2][2]);	/* TV screen x */
	const float rx = cosf(xr3d_heading), rz = -sinf(xr3d_heading);	/* the room view's right */
	const float side = (float)((ps[2][0] / ps[2][2] - ps[1][0] / ps[1][2]) * rx + (ps[2][1] / ps[2][2] - ps[1][1] / ps[1][2]) * rz);	/* > 0: P1 left in the room */
	if (fabsf(s2 - s1) > 30 && fabsf(side) > 0.3f)
		f = (f & ~1) | ((s1 < s2) != (side > 0));
	const float hl = sqrtf(hx * hx + hz * hz);
	if (hl > 1e-3f)
	{
		const float d = (hx * -sinf(xr3d_heading) + hz * -cosf(xr3d_heading)) / hl;	/* TV forward . room forward */
		if (d < -0.3f) f |= 2;
		else if (d > 0.3f) f &= ~2;
	}
	f &= mask;
	if (f != xr3d_room_flip)
		printf("xr3d: room controls %s left/right, %s up/down\n", f & 1 ? "swap" : "keep", f & 2 ? "swap" : "keep");
	xr3d_room_flip = f;
}

static void xr3d_update_focus(const TaCtx *c)
{
	static int have, was_fallen;
	double sx = 0, sz = 0;
	if (xr3d_room && xr3d_fallen)
	{	/* VR ROOM, a ring out: the view stays with the ring, not with the one falling */
		was_fallen = 1;
		return;
	}
	u32 n = 0;
	for (u32 i = 0; i < c->np; i++)
	{
		const TaPoly *p = &c->p[i];
		if (p->cls || (p->owner != 0x8c03cf60u && p->owner != 0x8c03d720u) || p->count < 3)
			continue;	/* fighters and weapons only (xr3d_owner_skip) */
		for (u32 k = 0; k < p->count; k++)
		{
			const TaVert *t = &c->v[p->first + k];
			if (!(t->z > 1e-7f && t->z < 1e20f) || fabsf(t->x - 320) > 220 || fabsf(t->y - 240) > 200)
				continue;
			float w[3];
			xr3d_to_stage(t, w);
			sx += w[0], sz += w[2], n++;
		}
	}
	if (n < 30)
		return;	/* nothing to follow: stay */
	float fx = (float)(sx / n), fz = (float)(sz / n);
	/* M1_XR_FOLLOW=2 (default): VR-friendly. The heading comes from the two fighters (two groups of
	   their corners), not from the game camera: you look across the line between them, from the
	   TV camera's side, and the stage turns only slowly as they circle; the focus (their
	   midpoint) moves only when it drifts more than 1 m (dead zone). Launches, throws and camera
	   swoops no longer swing the stage. 1 = follow the game camera (old), 0 = fixed heading */
	static int follow = -1;
	if (follow < 0)
		follow = getenv("M1_XR_FOLLOW") ? atoi(getenv("M1_XR_FOLLOW")) : 2;
	if (follow == 2)
	{
		enum { MAXP = 8192 };
		static float px[MAXP], pz[MAXP];
		int np = 0;
		double ps[3][4] = { { 0 } };	/* per player (TaPoly.player 1/2): stage x, z, count; screen x */
		for (u32 i = 0; i < c->np && np < MAXP; i++)
		{
			const TaPoly *p = &c->p[i];
			if (p->cls || p->owner != 0x8c03cf60u || p->count < 3)
				continue;
			for (u32 k = 0; k < p->count && np < MAXP; k += 2)
			{
				const TaVert *t = &c->v[p->first + k];
				if (!(t->z > 1e-7f && t->z < 1e20f) || fabsf(t->x - 320) > 600 || fabsf(t->y - 240) > 500)
					continue;
				float w[3];
				xr3d_to_stage(t, w);
				px[np] = w[0], pz[np] = w[2], np++;
				if (p->player == 1 || p->player == 2)
					ps[p->player][0] += w[0], ps[p->player][1] += w[2], ps[p->player][2] += 1, ps[p->player][3] += t->x;
			}
		}
		if (np >= 30)
		{
			/* two groups: start from the two ends along the widest axis, 6 rounds of k-means */
			float mx = 0, mz = 0;
			for (int j = 0; j < np; j++)
				mx += px[j], mz += pz[j];
			mx /= np, mz /= np;
			float cxx = 0, czz = 0, cxz = 0;
			for (int j = 0; j < np; j++)
				cxx += (px[j] - mx) * (px[j] - mx), czz += (pz[j] - mz) * (pz[j] - mz), cxz += (px[j] - mx) * (pz[j] - mz);
			const float ang = 0.5f * atan2f(2 * cxz, cxx - czz), ax = cosf(ang), az = sinf(ang);
			float a[2] = { 1e30f, -1e30f }, A[2][2] = { { mx, mz }, { mx, mz } };
			for (int j = 0; j < np; j++)
			{
				const float d = (px[j] - mx) * ax + (pz[j] - mz) * az;
				if (d < a[0]) a[0] = d, A[0][0] = px[j], A[0][1] = pz[j];
				if (d > a[1]) a[1] = d, A[1][0] = px[j], A[1][1] = pz[j];
			}
			for (int it = 0; it < 6; it++)
			{
				double s[2][3] = { { 0 } };
				for (int j = 0; j < np; j++)
				{
					const float d0 = (px[j] - A[0][0]) * (px[j] - A[0][0]) + (pz[j] - A[0][1]) * (pz[j] - A[0][1]);
					const float d1 = (px[j] - A[1][0]) * (px[j] - A[1][0]) + (pz[j] - A[1][1]) * (pz[j] - A[1][1]);
					const int g = d1 < d0;
					s[g][0] += px[j], s[g][1] += pz[j], s[g][2] += 1;
				}
				for (int g = 0; g < 2; g++)
					if (s[g][2] > 0)
						A[g][0] = (float)(s[g][0] / s[g][2]), A[g][1] = (float)(s[g][1] / s[g][2]);
			}
			/* P1 on the left, P2 on the right (M1_XR_P1LEFT=0: old, the TV camera's side): with both
			   players' corners known (TaPoly.player), A[0] = P2, A[1] = P1, and the view across their
			   line is chosen so that P2 is on the right */
			static int p1left = -1;
			if (p1left < 0)
				p1left = getenv("M1_XR_P1LEFT") ? atoi(getenv("M1_XR_P1LEFT")) : 1;
			const int byplayer = p1left && ps[1][2] >= 15 && ps[2][2] >= 15;
			int reset = 0;	/* a round starts: both fighters jump back to their places */
			{
				static int had;
				static float last[3][2];
				if (byplayer)
				{
					float q[3][2];
					for (int g = 1; g <= 2; g++)
						q[g][0] = (float)(ps[g][0] / ps[g][2]), q[g][1] = (float)(ps[g][1] / ps[g][2]);
					if (!had)
						reset = 1;	/* both in sight again (after an intro / a winner pose) */
					else
					{
						int jumped = 0;
						for (int g = 1; g <= 2; g++)
							jumped += (q[g][0] - last[g][0]) * (q[g][0] - last[g][0]) + (q[g][1] - last[g][1]) * (q[g][1] - last[g][1]) > 1.5f * 1.5f;
						reset = jumped == 2;
					}
					for (int g = 1; g <= 2; g++)
					{
						last[g][0] = q[g][0], last[g][1] = q[g][1];
						A[2 - g][0] = q[g][0], A[2 - g][1] = q[g][1];	/* g 1 -> A[1], g 2 -> A[0] */
					}
				}
				had = byplayer;
				if (byplayer && was_fallen)
					reset = 1, was_fallen = 0;	/* the next round after a ring out */
				if (byplayer && getenv("M1_XR_SIDELOG") && rendered % 60 == 0)
					printf("xr3d: sides render %llu P1 screen x %.0f P2 %.0f, heading %.0f deg\n", (unsigned long long)rendered, ps[1][3] / ps[1][2], ps[2][3] / ps[2][2], xr3d_heading * 57.29578f);
				if (reset && (getenv("M1_XR_SEQ") || getenv("M1_XR_SIDELOG")))
					printf("xr3d: round start? render %llu P1 %.2f %.2f (screen x %.0f) P2 %.2f %.2f (screen x %.0f)\n", (unsigned long long)rendered,
						A[1][0], A[1][1], ps[1][3] / ps[1][2], A[0][0], A[0][1], ps[2][3] / ps[2][2]);
			}
			const float lx = A[1][0] - A[0][0], lz = A[1][1] - A[0][1], len = sqrtf(lx * lx + lz * lz);
			if (getenv("M1_XR_SEQ") && rendered < xr3d_seq_until)
				printf("xr3d: seq render %llu fighters at %.2f %.2f and %.2f %.2f (stage x z)\n", (unsigned long long)rendered, A[0][0], A[0][1], A[1][0], A[1][1]);
			static int fhave;
			static float ffx, ffz;
			const float midx = (A[0][0] + A[1][0]) / 2, midz = (A[0][1] + A[1][1]) / 2;
			if (!fhave || (midx - ffx) * (midx - ffx) + (midz - ffz) * (midz - ffz) > 25 || (reset && xr3d_room))
				ffx = midx, ffz = midz, fhave = 1;	/* a cut (intro: the other fighter) */
			else
			{	/* dead zone: follow only the part of the drift beyond 1 m, gently. VR ROOM: the fight is
				   in the real room, so the stage stays put: 2.5 m (M1_XR_ROOM_DEADZONE), very slowly */
				static float room_dz = -1;
				if (room_dz < 0)
					room_dz = getenv("M1_XR_ROOM_DEADZONE") ? (float)atof(getenv("M1_XR_ROOM_DEADZONE")) : 2.5f;
				const float dz = xr3d_room ? room_dz : 1.0f, gain = xr3d_room ? 0.01f : 0.05f;
				const float ex = midx - ffx, ez = midz - ffz, el = sqrtf(ex * ex + ez * ez);
				if (el > dz)
					ffx += ex * (1 - dz / el) * gain, ffz += ez * (1 - dz / el) * gain;
			}
			const float dx2 = ffx - xr3d_focus[0], dz2 = ffz - xr3d_focus[1];
			const int cut2 = !have || dx2 * dx2 + dz2 * dz2 > 25;
			xr3d_focus[0] = ffx, xr3d_focus[1] = ffz, have = 1;
			/* heading: across the fighters' line (two fighters at least 1.2 m apart), on the
			   game camera's side; slow (no snap except on a cut) */
			const float hx = -xr3d_model[8], hz = -xr3d_model[10];
			if (len > 1.2f)
			{
				float fwx = -lz / len, fwz = lx / len;
				if (!byplayer && fwx * hx + fwz * hz < 0)
					fwx = -fwx, fwz = -fwz;	/* players unknown: the TV camera's side */
				const float a2 = atan2f(-fwx, -fwz);
				float d = a2 - xr3d_heading;
				while (d > 3.14159265f) d -= 6.2831853f;
				while (d < -3.14159265f) d += 6.2831853f;
				if (!xr3d_heading_set || (cut2 && fabsf(d) > 0.5f) || (reset && fabsf(d) > 0.05f))
					xr3d_heading = a2, xr3d_heading_set = 1;
				else if (fabsf(d) > 0.15f && !xr3d_room)	/* small wobbles: ignored; VR ROOM: the stage never turns in a round */
					xr3d_heading += d * 0.015f;
			}
			else if (!xr3d_heading_set && hx * hx + hz * hz > 1e-4f)
				xr3d_heading = atan2f(-hx, -hz), xr3d_heading_set = 1;	/* one fighter: the camera's */
			if (xr3d_room && byplayer && xr3d_heading_set)
				xr3d_room_flip_update(ps, hx, hz);
			return;
		}
	}
	const float dx = fx - xr3d_focus[0], dz = fz - xr3d_focus[1];
	int cut = !have || dx * dx + dz * dz > 25;
	if (cut)
		xr3d_focus[0] = fx, xr3d_focus[1] = fz, have = 1;
	else
		xr3d_focus[0] += dx * 0.06f, xr3d_focus[1] += dz * 0.06f;
	/* the game camera's heading on the stage: its forward (camera -z) = -(third column) */
	const float hx = -xr3d_model[8], hz = -xr3d_model[10];
	if (hx * hx + hz * hz > 1e-4f)
	{
		const float a = atan2f(-hx, -hz);
		float d = a - xr3d_heading;
		while (d > 3.14159265f) d -= 6.2831853f;
		while (d < -3.14159265f) d += 6.2831853f;
		if (cut || !xr3d_heading_set || fabsf(d) > 1.2f)
			xr3d_heading = a, xr3d_heading_set = 1;	/* a cut: jump */
		else
			xr3d_heading += d * 0.06f;
	}
}


/* World-lock check (fights): in stage space the arena floor (owner 0x8C03B4E0) must lie level and
   stand still while the game camera moves. Every 300 frames: its tilt (degrees from level) and how
   far the same floor corners moved between frames (m), mean / max. */
/* tests (M1_XR_LOCKCHECK=1, also on with M1_CAMLOG / M1_XR_SEQ / M1_XR_NEARLOG / M1_XR_LOCKSEARCH):
   how well the world lock holds - floor tilt and drift, the fighters' middle per frame with the
   game camera still / moving, foot vs floor depth, which frame's camera fits */
static void xr3d_lockcheck(const TaCtx *c)
{
	static int on = -1;
	if (on < 0)
		on = getenv("M1_XR_LOCKCHECK") || getenv("M1_CAMLOG") || getenv("M1_XR_SEQ") || getenv("M1_XR_NEARLOG") || getenv("M1_XR_LOCKSEARCH");
	if (!on)
		return;
	enum { K = 4096 };
	static u32 key[K];
	static float pos[K][3];
	static double tsum, msum;
	static float tmax, mmax;
	static u32 nt, nm, frames;
	double nx = 0, ny = 0, nz = 0;
	u32 k = 0;
	const double msum0 = msum;
	const u32 nm0 = nm;
	for (u32 i = 0; i < c->np && k < K; i++)
	{
		const TaPoly *p = &c->p[i];
		if (p->owner != 0x8c03b4e0u || p->cls || p->count < 3)
			continue;
		const TaVert *v = &c->v[p->first];
		int ok = 1;
		for (u32 j = 0; j < p->count; j++)
			if (!(v[j].z > 1e-7f && v[j].z < 1e20f))
				ok = 0;
		if (!ok)
			continue;
		for (u32 j = 0; j + 2 < p->count; j++)
		{
			float a[3], b[3], d[3];
			xr3d_to_stage(&v[j], a), xr3d_to_stage(&v[j + 1], b), xr3d_to_stage(&v[j + 2], d);
			const float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, w[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
			float n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
			if (n[1] < 0)
				n[0] = -n[0], n[1] = -n[1], n[2] = -n[2];
			nx += n[0], ny += n[1], nz += n[2];
		}
		/* the polygon's first corner, matched by texture + uv at the same index in the last frame */
		u32 h = p->tcw * 2654435761u;
		memcpy(&h, &v[0].u, 4), h ^= p->tcw;
		u32 hv;
		memcpy(&hv, &v[0].v, 4);
		h = h * 31u + hv;
		float q[3];
		xr3d_to_stage(&v[0], q);
		if (key[k] == h && h)
		{
			const float d = sqrtf((q[0] - pos[k][0]) * (q[0] - pos[k][0]) + (q[1] - pos[k][1]) * (q[1] - pos[k][1]) + (q[2] - pos[k][2]) * (q[2] - pos[k][2]));
			if (d < 5)
				msum += d, nm++, mmax = d > mmax ? d : mmax;
		}
		key[k] = h, memcpy(pos[k], q, sizeof(q));
		k++;
	}
	const double nl = sqrt(nx * nx + ny * ny + nz * nz);
	if (nl > 0)
	{
		const float t = (float)(acos(ny / nl) * 57.29578);
		tsum += t, nt++, tmax = t > tmax ? t : tmax;
	}
	/* M1_XR_LOCKSEARCH=1: the floor's tilt for focal scales x, y 0.70..1.30 (which projection fits) */
	static int search = -1;
	if (search < 0)
		search = getenv("M1_XR_LOCKSEARCH") != 0;
	static double gsum[13][13];
	if (search)
	{
		const float keep2 = xr3d_pr[2], keep3 = xr3d_pr[3];
		for (int a = 0; a < 13; a++)
			for (int b = 0; b < 13; b++)
			{
				xr3d_pr[2] = keep2 * (0.70f + 0.05f * a), xr3d_pr[3] = keep3 * (0.70f + 0.05f * b);
				double mx = 0, my = 0, mz = 0;
				for (u32 i = 0; i < c->np; i++)
				{
					const TaPoly *p = &c->p[i];
					if (p->owner != 0x8c03b4e0u || p->cls || p->count < 3)
						continue;
					const TaVert *v = &c->v[p->first];
					int ok = 1;
					for (u32 j = 0; j < p->count; j++)
						if (!(v[j].z > 1e-7f && v[j].z < 1e20f))
							ok = 0;
					for (u32 j = 0; ok && j + 2 < p->count; j++)
					{
						float A[3], B[3], D[3];
						xr3d_to_stage(&v[j], A), xr3d_to_stage(&v[j + 1], B), xr3d_to_stage(&v[j + 2], D);
						const float u[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] }, w[3] = { D[0] - A[0], D[1] - A[1], D[2] - A[2] };
						float n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
						if (n[1] < 0)
							n[0] = -n[0], n[1] = -n[1], n[2] = -n[2];
						mx += n[0], my += n[1], mz += n[2];
					}
				}
				const double l = sqrt(mx * mx + my * my + mz * mz);
				gsum[a][b] += l > 0 ? acos(my / l) * 57.29578 : 0;
			}
		xr3d_pr[2] = keep2, xr3d_pr[3] = keep3;
		if ((frames + 1) % 300 == 0)
		{
			int ba = 0, bb = 0;
			for (int a = 0; a < 13; a++)
				for (int b = 0; b < 13; b++)
					if (gsum[a][b] < gsum[ba][bb])
						ba = a, bb = b;
			printf("xr3d: lock search: best focal scale x %.2f y %.2f: mean tilt %.2f deg (as read: %.2f; f %.1f / %.1f)\n",
				   0.70f + 0.05f * ba, 0.70f + 0.05f * bb, gsum[ba][bb] / 300, gsum[6][6] / 300, keep2, keep3);
			memset(gsum, 0, sizeof(gsum));
		}
	}
	/* fighters: the mean of their corners in stage space should move smoothly (people move < ~10 cm a
	   frame) however the game camera moves. Split by the camera's own motion this frame. */
	{
		double fx = 0, fy = 0, fz = 0, gx = 0, gy = 0, gz = 0;
		u32 fn = 0;
		static float prev_model[16];
		static int prev_ok;
		for (u32 i = 0; i < c->np; i++)
		{
			const TaPoly *p = &c->p[i];
			if (p->owner != 0x8c03cf60u || p->cls)
				continue;
			for (u32 j = 0; j < p->count; j++)
			{
				const TaVert *t = &c->v[p->first + j];
				if (!(t->z > 1e-7f && t->z < 1e20f))
					continue;
				float q[3];
				xr3d_to_stage(t, q);
				fx += q[0], fy += q[1], fz += q[2], fn++;
				if (prev_ok)
				{	/* the same corner with last frame's camera */
					float keep[16];
					memcpy(keep, xr3d_model, sizeof(keep));
					memcpy(xr3d_model, prev_model, sizeof(keep));
					xr3d_to_stage(t, q);
					memcpy(xr3d_model, keep, sizeof(keep));
					gx += q[0], gy += q[1], gz += q[2];
				}
			}
		}
		/* the game camera in the stage: model applied to the eye point (0,0,0) and its forward */
		const float cp[3] = { xr3d_model[12], xr3d_model[13], xr3d_model[14] }, cf[3] = { -xr3d_model[8], -xr3d_model[9], -xr3d_model[10] };
		static float lf[3], lcp[3], lcf[3], lg[3];
		static double gmove;
		static u32 ngmove;
		int cam_moving_now = 0;
		static int have;
		static double jstill, jmove;
		static float jmax_still, jmax_move;
		static u32 nstill, nmove;
		if (fn > 30)
		{
			const float f[3] = { (float)(fx / fn), (float)(fy / fn), (float)(fz / fn) };
			if (have)
			{
				const float j = sqrtf((f[0] - lf[0]) * (f[0] - lf[0]) + (f[1] - lf[1]) * (f[1] - lf[1]) + (f[2] - lf[2]) * (f[2] - lf[2]));
				const float cm = sqrtf((cp[0] - lcp[0]) * (cp[0] - lcp[0]) + (cp[1] - lcp[1]) * (cp[1] - lcp[1]) + (cp[2] - lcp[2]) * (cp[2] - lcp[2]));
				const float dot = cf[0] * lcf[0] + cf[1] * lcf[1] + cf[2] * lcf[2];
				const float ca = acosf(dot > 1 ? 1 : dot < -1 ? -1 : dot) * 57.29578f;
				if (cm > 5 || ca > 30)
					;	/* a cut */
				else if (cm > 0.05f || ca > 1.0f)
				{
					cam_moving_now = 1;
					{
						static int events;
						if (getenv("M1_XR_SEQ") && !strcmp(getenv("M1_XR_SEQ"), "auto") && j > 0.2f && rendered > xr3d_seq_until + 60 && events < 4)
							xr3d_seq_until = rendered + 14, events++;
					}
					if (getenv("M1_XR_SEQ"))
						printf("xr3d: seq render %llu camera moved %.2f m %.1f deg, fighters' middle %.3f m\n", (unsigned long long)rendered, cm, ca, j);
					jmove += j, nmove++, jmax_move = j > jmax_move ? j : jmax_move;
					if (prev_ok)
					{
						const float g[3] = { (float)(gx / fn), (float)(gy / fn), (float)(gz / fn) };
						gmove += sqrtf((g[0] - lg[0]) * (g[0] - lg[0]) + (g[1] - lg[1]) * (g[1] - lg[1]) + (g[2] - lg[2]) * (g[2] - lg[2])), ngmove++;
					}
				}
				else
					jstill += j, nstill++, jmax_still = j > jmax_still ? j : jmax_still;
			}
			memcpy(lf, f, sizeof(f)), have = 1;
			if (prev_ok)
				lg[0] = (float)(gx / fn), lg[1] = (float)(gy / fn), lg[2] = (float)(gz / fn);
		}
		memcpy(lcp, cp, sizeof(cp)), memcpy(lcf, cf, sizeof(cf));
		memcpy(prev_model, xr3d_model, sizeof(prev_model)), prev_ok = 1;
		/* M1_XR_LOCKSEARCH=2: which depth scale (zs) and focal scale (fs) for the fighters' corners
		   makes them move least on frames where the camera moves */
		{	/* foot test: the lowest fighter corner on screen vs the floor's 1/w at that pixel */
			float bx = 0, by = -1e9f, bz = 0;
			for (u32 i = 0; i < c->np; i++)
			{
				const TaPoly *p = &c->p[i];
				if (p->owner != 0x8c03cf60u || p->cls)
					continue;
				for (u32 j = 0; j < p->count; j++)
				{
					const TaVert *t = &c->v[p->first + j];
					if (t->z > 1e-7f && t->z < 1e20f && t->y > by && t->y < 470 && t->x > 10 && t->x < 630)
						bx = t->x, by = t->y, bz = t->z;
				}
			}
			float fz = 0;
			int found = 0;
			for (u32 i = 0; i < c->np && !found && by > -1e8f; i++)
			{
				const TaPoly *p = &c->p[i];
				if (p->owner != 0x8c03b4e0u || p->cls || p->count < 3)
					continue;
				for (u32 j = 2; j < p->count && !found; j++)
				{
					const TaVert *a = &c->v[p->first + j - 2], *b = &c->v[p->first + j - 1], *d = &c->v[p->first + j];
					if (!(a->z > 0 && b->z > 0 && d->z > 0))
						continue;
					const float den = (b->y - d->y) * (a->x - d->x) + (d->x - b->x) * (a->y - d->y);
					if (fabsf(den) < 1e-6f)
						continue;
					const float l1 = ((b->y - d->y) * (bx - d->x) + (d->x - b->x) * (by - d->y)) / den;
					const float l2 = ((d->y - a->y) * (bx - d->x) + (a->x - d->x) * (by - d->y)) / den;
					const float l3 = 1 - l1 - l2;
					if (l1 >= 0 && l2 >= 0 && l3 >= 0)
						fz = l1 * a->z + l2 * b->z + l3 * d->z, found = 1;
				}
			}
			static double rs, rs2;
			static u32 rn;
			if (found)
			{
				const double r = bz / fz;
				rs += r, rs2 += r * r, rn++;
				if (getenv("M1_CAMLOG"))
					printf("foot %.1f %.1f fighter 1/w %.4f floor %.4f ratio %.3f (fighter %.2f m, floor %.2f m)\n", bx, by, bz, fz, r, 1 / bz, 1 / fz);
			}
			if ((frames + 1) % 300 == 0 && rn)
			{
				const double m = rs / rn;
				printf("xr3d: lock check: fighter foot 1/w / floor 1/w at that pixel: mean %.3f sd %.3f (%u frames)\n", m, sqrt(fmax(0, rs2 / rn - m * m)), rn);
				rs = rs2 = 0, rn = 0;
			}
		}
		if (getenv("M1_XR_NEARLOG"))
		{	/* tests: scenery polygons by their nearest corner to the game camera (and behind it) */
			static u32 h[8], behind, frames_n;
			for (u32 i = 0; i < c->np; i++)
			{
				const TaPoly *p = &c->p[i];
				if (p->cls || p->owner == 0x8c03cf60u || p->owner == 0x8c03d720u || !p->owner)
					continue;
				float zmin = 1e30f;
				int neg = 0;
				for (u32 j = 0; j < p->count; j++)
				{
					const float iw = c->v[p->first + j].z;
					if (iw < 0)
						neg = 1;
					else if (iw > 0 && 1 / iw < zmin)
						zmin = 1 / iw;
				}
				if (neg)
					behind++;
				else
					h[zmin < 0.25f ? 0 : zmin < 0.5f ? 1 : zmin < 1 ? 2 : zmin < 2 ? 3 : zmin < 4 ? 4 : zmin < 8 ? 5 : zmin < 16 ? 6 : 7]++;
			}
			if (++frames_n % 300 == 0)
			{
				printf("xr3d: scenery by nearest corner (<0.25 <0.5 <1 <2 <4 <8 <16 m, more; behind the camera): %u %u %u %u %u %u %u %u; %u\n",
					   h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], behind);
				memset(h, 0, sizeof(h)), behind = 0;
			}
		}
		if (getenv("M1_CAMLOG") && fn > 30)
		{	/* raw: fighters' camera-space middle (screen x right, y down, z = 1/(1/w)) and the camera matrix */
			double ax = 0, ay = 0, az = 0;
			u32 m = 0;
			for (u32 i = 0; i < c->np; i++)
			{
				const TaPoly *p = &c->p[i];
				if (p->owner != 0x8c03cf60u || p->cls)
					continue;
				for (u32 j = 0; j < p->count; j++)
				{
					const TaVert *t = &c->v[p->first + j];
					if (!(t->z > 1e-7f && t->z < 1e20f))
						continue;
					const float Z = 1 / t->z;
					ax += (t->x - xr3d_pr[0]) * Z / xr3d_pr[2], ay += (t->y - xr3d_pr[1]) * Z / xr3d_pr[3], az += Z, m++;
				}
			}
			printf("camv %llu %.5f %.5f %.5f", (unsigned long long)rendered, ax / m, ay / m, az / m);
			for (int i = 0; i < 16; i++)
				printf(" %.6f", c->cam[i]);
			printf(" pr %.2f %.2f %.2f %.2f\n", xr3d_pr[0], xr3d_pr[1], xr3d_pr[2], xr3d_pr[3]);
		}
		if (getenv("M1_CAMLOG"))
			printf("render %llu frame cam t %.3f %.3f %.3f moving %d floor corners moved %.3f m (%u) fighters' middle %.2f %.2f %.2f\n", (unsigned long long)rendered, c->cam[12], c->cam[13], c->cam[14], cam_moving_now,
				   nm > nm0 ? (msum - msum0) / (nm - nm0) : -1, nm - nm0, fn ? fx / fn : 0, fn ? fy / fn : 0, fn ? fz / fn : 0);
		static int fsearch = -1;
		if (fsearch < 0)
			fsearch = getenv("M1_XR_LOCKSEARCH") && atoi(getenv("M1_XR_LOCKSEARCH")) == 2;
		if (fsearch && fn > 30)
		{
			enum { NZ = 13, NF = 9 };
			static float last[NZ][NF][3];
			static double acc[NZ][NF];
			static int lhave;
			const int moving = cam_moving_now;
			for (int a = 0; a < NZ; a++)
				for (int b = 0; b < NF; b++)
				{
					const float zs = powf(2.0f, (a - 6) / 4.0f), fs = 0.8f + 0.05f * b;
					double sx2 = 0, sy2 = 0, sz2 = 0;
					u32 m = 0;
					for (u32 i = 0; i < c->np; i++)
					{
						const TaPoly *p = &c->p[i];
						if (p->owner != 0x8c03cf60u || p->cls)
							continue;
						for (u32 j = 0; j < p->count; j++)
						{
							const TaVert *t = &c->v[p->first + j];
							if (!(t->z > 1e-7f && t->z < 1e20f))
								continue;
							const float Z = zs / t->z;
							const float v[3] = { (t->x - xr3d_pr[0]) * Z / (xr3d_pr[2] * fs), -(t->y - xr3d_pr[1]) * Z / (xr3d_pr[3] * fs), -Z };
							const float *mm = xr3d_model;
							sx2 += mm[0] * v[0] + mm[4] * v[1] + mm[8] * v[2] + mm[12];
							sy2 += mm[1] * v[0] + mm[5] * v[1] + mm[9] * v[2] + mm[13];
							sz2 += mm[2] * v[0] + mm[6] * v[1] + mm[10] * v[2] + mm[14];
							m++;
						}
					}
					const float q[3] = { (float)(sx2 / m), (float)(sy2 / m), (float)(sz2 / m) };
					if (lhave && moving)
						acc[a][b] += sqrtf((q[0] - last[a][b][0]) * (q[0] - last[a][b][0]) + (q[1] - last[a][b][1]) * (q[1] - last[a][b][1]) + (q[2] - last[a][b][2]) * (q[2] - last[a][b][2]));
					memcpy(last[a][b], q, sizeof(q));
				}
			lhave = 1;
			if ((frames + 1) % 300 == 0)
			{
				int ba = 6, bb = 4;
				for (int a = 0; a < NZ; a++)
					for (int b = 0; b < NF; b++)
						if (acc[a][b] < acc[ba][bb])
							ba = a, bb = b;
				printf("xr3d: lock search fighters: best depth scale %.2f focal scale %.2f: %.2f (as read %.2f; depth x0.5 %.2f, x2 %.2f)\n",
					   powf(2.0f, (ba - 6) / 4.0f), 0.8f + 0.05f * bb, acc[ba][bb], acc[6][4], acc[2][4], acc[10][4]);
				memset(acc, 0, sizeof(acc));
			}
		}
		/* which frame's camera fits the fighters: s_k(N) = M(N+k) * v(N), k = -2..2 (v = the fighters'
		   middle in camera space), per-frame jumps on camera-moving frames */
		{
			enum { R = 8 };
			static float Mh[R][16], vh[R][3];
			static int mov[R], okh[R];
			static long fno;
			static double kj[5];
			static u32 kn;
			const int slot = (int)(fno % R);
			memcpy(Mh[slot], xr3d_model, sizeof(Mh[0]));
			okh[slot] = 0;
			if (fn > 30)
			{
				/* camera-space middle: un-project each corner and average */
				double ax = 0, ay = 0, az = 0;
				u32 m = 0;
				for (u32 i = 0; i < c->np; i++)
				{
					const TaPoly *p = &c->p[i];
					if (p->owner != 0x8c03cf60u || p->cls)
						continue;
					for (u32 j = 0; j < p->count; j++)
					{
						const TaVert *t = &c->v[p->first + j];
						if (!(t->z > 1e-7f && t->z < 1e20f))
							continue;
						const float Z = 1 / t->z;
						ax += (t->x - xr3d_pr[0]) * Z / xr3d_pr[2], ay += -(t->y - xr3d_pr[1]) * Z / xr3d_pr[3], az += -Z, m++;
					}
				}
				vh[slot][0] = (float)(ax / m), vh[slot][1] = (float)(ay / m), vh[slot][2] = (float)(az / m), okh[slot] = 1;
			}
			mov[slot] = cam_moving_now;
			/* evaluate frame N-2 against N-3 */
			if (fno >= 6)
			{
				const int a = (int)((fno - 2) % R), b = (int)((fno - 3) % R);
				if (okh[a] && okh[b] && mov[a])
				{
					for (int k = -2; k <= 2; k++)
					{
						const float *Ma = Mh[(fno - 2 + k + R) % R], *Mb = Mh[(fno - 3 + k + R) % R];
						float sa[3], sb[3];
						for (int i = 0; i < 3; i++)
						{
							sa[i] = Ma[i] * vh[a][0] + Ma[4 + i] * vh[a][1] + Ma[8 + i] * vh[a][2] + Ma[12 + i];
							sb[i] = Mb[i] * vh[b][0] + Mb[4 + i] * vh[b][1] + Mb[8 + i] * vh[b][2] + Mb[12 + i];
						}
						kj[k + 2] += sqrtf((sa[0] - sb[0]) * (sa[0] - sb[0]) + (sa[1] - sb[1]) * (sa[1] - sb[1]) + (sa[2] - sb[2]) * (sa[2] - sb[2]));
					}
					kn++;
				}
			}
			fno++;
			if ((frames + 1) % 300 == 0 && kn)
			{
				printf("xr3d: lock check: fighters with the camera of frame N-2 %.3f, N-1 %.3f, N %.3f, N+1 %.3f, N+2 %.3f m per moving frame (%u)\n",
					   kj[0] / kn, kj[1] / kn, kj[2] / kn, kj[3] / kn, kj[4] / kn, kn);
				memset(kj, 0, sizeof(kj)), kn = 0;
			}
		}
		if ((frames + 1) % 300 == 0)
		{
			printf("xr3d: lock check: fighters' middle moved per frame: camera still %.3f (max %.3f, %u frames), camera moving %.3f (max %.3f, %u frames) m; with last frame's camera %.3f\n",
				   nstill ? jstill / nstill : 0, jmax_still, nstill, nmove ? jmove / nmove : 0, jmax_move, nmove, ngmove ? gmove / ngmove : 0);
			gmove = 0, ngmove = 0;
			jstill = jmove = 0, jmax_still = jmax_move = 0, nstill = nmove = 0;
		}
	}
	if (++frames % 300 == 0)
	{
		printf("xr3d: lock check: floor tilt mean %.2f max %.2f deg; floor corners moved mean %.4f max %.3f m per frame (%u frames)\n",
			   nt ? tsum / nt : 0, tmax, nm ? msum / nm : 0, mmax, nt);
		tsum = msum = 0, tmax = mmax = 0, nt = nm = 0;
	}
}
/* model := T(-focus) * model: the focus point onto the placement point (floor ahead) */
static void xr3d_apply_focus(float model[16])
{
	static int on = -1;
	if (on < 0)
		on = getenv("M1_XR_FOCUS") ? atoi(getenv("M1_XR_FOCUS")) : 1;
	if (!on)
		return;
	model[12] -= xr3d_focus[0];
	model[14] -= xr3d_focus[1];
	/* M1_XR_FOLLOW=0: keep the stage's own heading. Otherwise turn the stage about the focus so
	   the game camera's heading points the way the player faces: the same side of the fight as
	   on the TV, the horizon always level (yaw only) */
	static int follow = -1;
	if (follow < 0)
		follow = getenv("M1_XR_FOLLOW") ? atoi(getenv("M1_XR_FOLLOW")) : 2;
	if (!follow || !xr3d_heading_set)
		return;
	const float c = cosf(-xr3d_heading), sn = sinf(-xr3d_heading);
	for (int j = 0; j < 4; j++)
	{
		const float x = model[j * 4], z = model[j * 4 + 2];
		model[j * 4] = c * x + sn * z;
		model[j * 4 + 2] = -sn * x + c * z;
	}
}

/* World lock: the camera matrix the game passed to view_set_camera (m1.c) turns a point of the
   camera's space back into the stage's. Assumed layout, as the SH-4's ftrv uses it: column-major,
   view_i = sum_j C[4j + i] * world_j + C[12 + i]; rows are normalised (focal or aspect scales
   folded in are divided out). model = A * C^-1 * F: F turns the shader's GL-handed camera space
   (y up, looking down -z) into the game's (y down, looking down +z); A stands the stage's up
   axis (voted over the frames, from the camera's up) on the room's +y. Returns 0 when there
   is no usable camera (M1_XR_WORLD=0: never, the game camera stays at the head). */
static const TaCtx *xr3d_cam_ctx;
	/* the frame being drawn: its own camera (ta.c), not the newest */
static int xr3d_world_model(float model[16])
{
	extern float m1_cam[16];
	extern u64 m1_cam_seq;
	static int on = -1;
	if (on < 0)
		on = getenv("M1_XR_WORLD") ? atoi(getenv("M1_XR_WORLD")) : 1;
	if (!on || !m1_cam_seq)
		return 0;
	float C[16];
	/* the camera the frame's polygons were made with (M1_XR_CAMLATCH=0: the newest one, old) */
	static int latch = -1;
	if (latch < 0)
		latch = getenv("M1_XR_CAMLATCH") ? atoi(getenv("M1_XR_CAMLATCH")) : 1;
	const int own = latch && xr3d_cam_ctx && xr3d_cam_ctx->cam_seq;
	memcpy(C, own ? xr3d_cam_ctx->cam : m1_cam, sizeof(C));
	{
		/* how often the newest camera is not the frame's own (a moving camera then shook the scene) */
		static u32 n, differ;
		static float maxd;
		n++;
		if (xr3d_cam_ctx && xr3d_cam_ctx->cam_seq && memcmp(xr3d_cam_ctx->cam, m1_cam, sizeof(C)))
		{
			differ++;
			const float d = fabsf(xr3d_cam_ctx->cam[12] - m1_cam[12]) + fabsf(xr3d_cam_ctx->cam[13] - m1_cam[13]) + fabsf(xr3d_cam_ctx->cam[14] - m1_cam[14]);
			maxd = d > maxd ? d : maxd;
		}
		if (n % 600 == 0)
		{
			printf("xr3d: frame camera vs newest: %u of 600 frames differ (largest move %.2f), using %s\n", differ, maxd, own ? "the frame's own" : "the newest");
			differ = 0, maxd = 0;
		}
	}
	/* translation in the last row instead (row-major): transpose */
	const float tl = fabsf(C[12]) + fabsf(C[13]) + fabsf(C[14]), tr = fabsf(C[3]) + fabsf(C[7]) + fabsf(C[11]);
	const int transposed = tr > tl;
	if (transposed)
		for (int r = 0; r < 4; r++)
			for (int k = r + 1; k < 4; k++)
			{
				const float t = C[k * 4 + r];
				C[k * 4 + r] = C[r * 4 + k], C[r * 4 + k] = t;
			}
	float R[3][3], t[3], sc[3];
	for (int i = 0; i < 3; i++)
	{
		sc[i] = sqrtf(C[i] * C[i] + C[4 + i] * C[4 + i] + C[8 + i] * C[8 + i]);
		if (!(sc[i] > 1e-6f && sc[i] < 1e6f))
			return 0;
		for (int j = 0; j < 3; j++)
			R[i][j] = C[j * 4 + i] / sc[i];
		t[i] = C[12 + i] / sc[i];
	}
	const float det = R[0][0] * (R[1][1] * R[2][2] - R[1][2] * R[2][1]) - R[0][1] * (R[1][0] * R[2][2] - R[1][2] * R[2][0])
					+ R[0][2] * (R[1][0] * R[2][1] - R[1][1] * R[2][0]);
	/* the camera's up (view -y) in the stage: R^T (0, -1, 0) */
	const float up[3] = { -R[1][0], -R[1][1], -R[1][2] };
	static u32 votes[6];	/* +x -x +y -y +z -z */
	{
		int best = 0;
		for (int k = 1; k < 3; k++)
			if (fabsf(up[k]) > fabsf(up[best]))
				best = k;
		if (fabsf(up[best]) > 0.9f)
			votes[best * 2 + (up[best] < 0)]++;
	}
	int axis = 2;	/* +y until voted */
	for (int k = 0; k < 6; k++)
		if (votes[k] > votes[axis])
			axis = k;
	/* A: stage -> room (rows) */
	float A[3][3] = { { 0 } };
	switch (axis)
	{
	case 0: A[0][1] = -1, A[1][0] = 1, A[2][2] = 1; break;	/* +x up */
	case 1: A[0][1] = 1, A[1][0] = -1, A[2][2] = 1; break;	/* -x up */
	case 2: A[0][0] = 1, A[1][1] = 1, A[2][2] = 1; break;	/* +y up */
	case 3: A[0][0] = 1, A[1][1] = -1, A[2][2] = -1; break;	/* -y up */
	case 4: A[0][0] = 1, A[1][2] = 1, A[2][1] = -1; break;	/* +z up */
	default: A[0][0] = 1, A[1][2] = -1, A[2][1] = 1; break;	/* -z up */
	}
	if (det < 0)
		for (int j = 0; j < 3; j++)
			A[0][j] = -A[0][j];	/* a mirrored stage: mirror x back */
	/* C^-1: world = R^T (v - t); then F: v_game = (x, -y, -z) of the GL-handed point */
	float Ci[16] = { 0 }, F[16] = { 0 }, Am[16] = { 0 }, M[16];
	for (int i = 0; i < 3; i++)
		for (int j = 0; j < 3; j++)
			Ci[j * 4 + i] = R[j][i];
	/* the game's matrix holds the camera's POSITION in its translation (v = R (w - p)), so
	   world = R^T v + p (found 2026-12-18: the old R^T (v - t) slid the whole stage whenever the
	   game camera moved). M1_XR_CAMPOS=0 = old. */
	static int campos = -1;
	if (campos < 0)
		campos = getenv("M1_XR_CAMPOS") ? atoi(getenv("M1_XR_CAMPOS")) : 1;
	for (int i = 0; i < 3; i++)
		Ci[12 + i] = campos ? C[12 + i] : -(R[0][i] * t[0] + R[1][i] * t[1] + R[2][i] * t[2]);
	Ci[15] = 1;
	F[0] = 1, F[5] = -1, F[10] = -1, F[15] = 1;
	for (int i = 0; i < 3; i++)
		for (int j = 0; j < 3; j++)
			Am[j * 4 + i] = A[i][j];
	Am[15] = 1;
	m4_mul(M, Ci, F);
	m4_mul(model, Am, M);
	static u64 next;
	if (rendered >= next)
	{
		next = rendered + 300;
		printf("xr3d: camera #%llu%s: row scales %.3f %.3f %.3f det %.2f, up %.2f %.2f %.2f, stage up axis %d (votes %u %u %u %u %u %u), camera at %.0f %.0f %.0f\n",
			   (unsigned long long)m1_cam_seq, transposed ? " (transposed)" : "", sc[0], sc[1], sc[2], det, up[0], up[1], up[2], axis,
			   votes[0], votes[1], votes[2], votes[3], votes[4], votes[5], Ci[12], Ci[13], Ci[14]);
		printf("xr3d: camera matrix");
		for (int k = 0; k < 16; k++)
			printf(" %.3f", m1_cam[k]);
		printf("\n");
	}
	return 1;
}

/* M1_XR3D_PREVIEW=1 (no headset): every 300 renders, the 3D pass seen from the camera
   (xr3d_cam_N.ppm, should match the game picture) and from 60 degrees to the side, turned about
   a point 6 m ahead (xr3d_side_N.ppm, shows whether depth is right) */
static int xr3d_hud_draw(TaCtx *c, int rw, int rh);
static void xr3d_room_floor_add(TaCtx *c, float ground);
static void xr3d_room_stage_add(TaCtx *c, float ground);
static void xr3d_preview(TaCtx *c, u32 bg, int rw, int rh)
{
	xr3d_cam_ctx = c;
	static u64 next = 300;
	static GLuint fbo, col, dep;
	if (getenv("M1_XR_HUDSHOT") && rendered % 300 == 150 && rd32(0x8c24a584) == 1)
	{	/* tests: the headset's HUD picture, xr3d_hud_N.ppm */
		if (xr3d_hud_draw(c, rw, rh))
		{
			char name[64];
			snprintf(name, sizeof(name), "xr3d_hud_%llu.ppm", (unsigned long long)rendered);
			xr3d_save(name, rw, rh, 1);
		}
		glUseProgram(prog);
		glBindVertexArray(vao);
		st_valid = 0;
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolve_fbo);
		glBindFramebuffer(GL_READ_FRAMEBUFFER, resolve_fbo);
		glViewport(0, 0, rw, rh);
	}
	/* M1_XR_SEQ=from,count (tests): the preview pictures on every frame of that stretch, to see motion */
	static long seq_from = -2, seq_n;
	if (seq_from == -2)
	{
		seq_from = -1;
		if (getenv("M1_XR_SEQ"))
			sscanf(getenv("M1_XR_SEQ"), "%ld,%ld", &seq_from, &seq_n);
	}
	const int in_seq = (seq_from >= 0 && (long)rendered >= seq_from && (long)rendered < seq_from + seq_n) || rendered < xr3d_seq_until;
	if (rendered < next && !in_seq)
	{
		/* follow the focus every frame, as the headset does */
		float pr[4], model[16];
		xr3d_projection(pr);
		if (rd32(0x8c24a584) == 1 && xr3d_world_model(model))
		{
			memcpy(xr3d_model, model, sizeof(model));
			memcpy(xr3d_pr, pr, sizeof(xr3d_pr));
			xr3d_lockcheck(c);
			xr3d_update_focus(c);
			if (getenv("M1_XR_ROOM"))
			{	/* VR ROOM: the ground too */
				const float g = xr3d_ground(c);
				if (getenv("M1_XR_SIDELOG") && rendered % 30 == 0)
					printf("xr3d: room render %llu focus %.2f %.2f ground %.2f fallen %d\n", (unsigned long long)rendered, xr3d_focus[0], xr3d_focus[1], g, xr3d_fallen);
			}
			else
			{	/* the world cache learns every frame, as in the headset */
				const u32 kv = c->nv, kp = c->np;
				xr3d_cache_add(c);
				c->nv = kv, c->np = kp;
			}
		}
		return;
	}
	next = rendered + 300;
	const int W = getenv("M1_XR_PREVIEW_SIZE") ? atoi(getenv("M1_XR_PREVIEW_SIZE")) : 800, H = W;	/* tests: bigger = closer to the headset */
	if (!fbo)
	{
		glGenFramebuffers(1, &fbo);
		glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glGenTextures(1, &col);
		glBindTexture(GL_TEXTURE_2D, col);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, col, 0);
		glGenRenderbuffers(1, &dep);
		glBindRenderbuffer(GL_RENDERBUFFER, dep);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, dep);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glViewport(0, 0, W, H);
	float pr[4];
	xr3d_projection(pr);
	xr3d_stats(c, pr);
	xr3d_hide_stage = getenv("M1_XR_MR") && atoi(getenv("M1_XR_MR"));
	xr3d_room = getenv("M1_XR_ROOM") && atoi(getenv("M1_XR_ROOM"));	/* VR ROOM preview */
	if (xr3d_room)
		xr3d_hide_stage = 1;
	const float n = 0.05f, fa = 10000, sc = getenv("M1_XR_SCALE") ? (float)atof(getenv("M1_XR_SCALE")) : 1.0f;
	float P[16] = { 0 }, S[16] = { 0 }, V[16] = { 0 }, M[16], model[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	P[0] = 1, P[5] = 1, P[10] = -(fa + n) / (fa - n), P[11] = -1, P[14] = -2 * fa * n / (fa - n);	/* 90 deg */
	S[0] = S[5] = S[10] = sc, S[15] = 1;
	/* M1_XR_GAMECAM=1 (tests): view 0 from exactly the game's camera with its projection, to
	   compare the eye renderer with the flat picture pixel for pixel */
	const int gamecam = getenv("M1_XR_GAMECAM") != 0;
	if (gamecam)
		P[0] = pr[2] / 320, P[5] = pr[3] / 240;
	else if (xr3d_world_model(model))
	{
		S[13] = -1.6f, S[14] = -2.0f;	/* as xr.c: the stage on the floor 2 m ahead of a standing head */
		memcpy(xr3d_model, model, sizeof(model));
		memcpy(xr3d_pr, pr, sizeof(xr3d_pr));
		if (rd32(0x8c24a584) == 1)
		{
			xr3d_lockcheck(c);
			xr3d_update_focus(c);
			xr3d_apply_focus(model);
			printf("xr3d: focus %.2f %.2f\n", xr3d_focus[0], xr3d_focus[1]);
		}
	}
	m4_mul(S, S, model);
	const u32 keep_nv = c->nv, keep_np = c->np;
	if (rd32(0x8c24a584) == 1 && !xr3d_room)
		xr3d_fill_add(c), xr3d_cache_add(c), xr3d_lava_remap(c);	/* fill, world cache, lava map, as in the headset */
	if (rd32(0x8c24a584) == 1 && xr3d_room)
	{
		const float g = xr3d_ground(c);
		xr3d_room_stage_add(c, g);	/* VR ROOM: the arena's edge / top / all (menu ROOM FLOOR) */
		xr3d_room_floor_add(c, g);	/* VR ROOM: the shadow floor (test view not lowered) */
	}
	for (int view = 0; view < 2; view++)
	{
		/* view 1: R_y(60) about (0, 0, -d): V = T(0,0,-d) * R * T(0,0,d), d = 2 m (the stage) */
		const float a = view ? 1.0472f : 0, ca = cosf(a), sa = sinf(a), d = 2;
		memset(V, 0, sizeof(V));
		V[0] = ca, V[2] = -sa, V[5] = 1, V[8] = sa, V[10] = ca, V[15] = 1;
		V[12] = sa * d, V[13] = 0, V[14] = -d + ca * d;
		if (gamecam && view)
			break;
		m4_mul(M, V, S);
		m4_mul(M, P, M);
		xr3d_draw_view(c, bg, M, pr, xr3d_hide_stage);
		char name[64];
		snprintf(name, sizeof(name), view ? "xr3d_side_%llu.ppm" : "xr3d_cam_%llu.ppm", (unsigned long long)rendered);
		xr3d_save(name, W, H, 1);
		if (view == 1 && getenv("M1_XR_OWNERS") && rd32(0x8c24a584) == 1)
		{
			/* M1_XR_OWNERS=1: the side view once per owner, xr3d_owner_<owner>_N.ppm */
			u32 seen[16];
			int ns = 0;
			for (u32 i = 0; i < c->np && ns < 16; i++)
			{
				int k;
				for (k = 0; k < ns && seen[k] != c->p[i].owner; k++)
					;
				if (k == ns && c->p[i].cls == 0)
					seen[ns++] = c->p[i].owner;
			}
			for (int k = 0; k < ns; k++)
			{
				const int hid = xr3d_hide_stage;
				xr3d_hide_stage = 0, xr3d_only_owner = seen[k];
				xr3d_draw_view(c, bg, M, pr, 1);
				xr3d_hide_stage = hid, xr3d_only_owner = ~0u;
				snprintf(name, sizeof(name), "xr3d_owner_%08x_%llu.ppm", seen[k], (unsigned long long)rendered);
				xr3d_save(name, W, H, 2);
			}
		}
		if (view == 1 && getenv("M1_XR_DRAWERS") && rd32(0x8c24a584) == 1)
			for (int d = 0; d < 4; d++)	/* M1_XR_DRAWERS=1: the side view once per stage drawer */
			{
				xr3d_only_drawer = d;
				xr3d_draw_view(c, bg, M, pr, 1);
				xr3d_only_drawer = -1;
				snprintf(name, sizeof(name), "xr3d_drawer%d_%llu.ppm", d, (unsigned long long)rendered);
				xr3d_save(name, W, H, 2);
			}
	}
	/* M1_XR_LOOK=1 (tests): from where the player stands (the stage 2 m ahead), the head turned
	   to 6 directions (yaw 0, +-60, +-120, 180) and tilted 25 deg down: xr3d_look_<yaw>_N.ppm */
	if (getenv("M1_XR_LOOK") && rd32(0x8c24a584) == 1 && rendered % 600 == 0)
		for (int k = 0; k < 6; k++)
		{
			static const int yaws[6] = { 0, 60, -60, 120, -120, 180 };
			const float ya = yaws[k] * 0.0174533f, pa = (getenv("M1_XR_LOOKPITCH") ? (float)atof(getenv("M1_XR_LOOKPITCH")) : -25) * 0.0174533f;
			const float cy = cosf(ya), sy = sinf(ya), cp = cosf(pa), sp = sinf(pa);
			/* head H = Ry(ya) * Rx(pa); the view is its transpose (column-major) */
			const float Hm[9] = { cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp };	/* H, row-major */
			float V2[16] = { 0 };
			for (int r = 0; r < 3; r++)
				for (int q = 0; q < 3; q++)
					V2[q * 4 + r] = Hm[q * 3 + r];	/* (H^T)[r][q] = H[q][r], column-major */
			V2[15] = 1;
			m4_mul(M, V2, S);
			m4_mul(M, P, M);
			if (getenv("M1_XR_LOOKOWNER"))	/* tests: only that owner (hex) */
				xr3d_only_owner = (u32)strtoul(getenv("M1_XR_LOOKOWNER"), 0, 16);
			xr3d_draw_view(c, bg, M, pr, xr3d_hide_stage);
			xr3d_only_owner = ~0u;
			char name[64];
			snprintf(name, sizeof(name), "xr3d_look_%d_%llu.ppm", yaws[k], (unsigned long long)rendered);
			xr3d_save(name, W, H, 1);
		}
	xr3d_lava_restore(c);
	c->nv = keep_nv, c->np = keep_np;
	glUseProgram(prog);
	glBindVertexArray(vao);
	st_valid = 0;
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolve_fbo);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, resolve_fbo);
	glViewport(0, 0, rw, rh);
}

/* VR ROOM: how much of the arena is shown, so ring-outs can be seen coming (GRAPHICS menu
   ROOM FLOOR, [vr] room_floor, M1_XR_ROOM_FLOOR): 0 off (fighters only), 1 its edge as a bright
   line on the floor, 2 its top, 3 all of the arena's floor mesh (top + sides) */
int xr3d_room_floor = -1;
int xr3d_room_floor_mode(void)
{
	if (xr3d_room_floor < 0)
	{
		const char *v = getenv("M1_XR_ROOM_FLOOR") ? getenv("M1_XR_ROOM_FLOOR") : config_get("vr", "room_floor");
		xr3d_room_floor = v ? atoi(v) & 3 : 1;
	}
	return xr3d_room_floor;
}

/* a stage point -> a TaVert as the game would have sent it (screen x, y, 1/w; behind the game
   camera: negative 1/w, as vr_mesh_behind) */
static void xr3d_stage_vert(const float S[3], const float inv[9], TaVert *t)
{
	const float *m = xr3d_model;
	const float r[3] = { S[0] - m[12], S[1] - m[13], S[2] - m[14] };
	const float X = inv[0] * r[0] + inv[1] * r[1] + inv[2] * r[2];
	const float Y = inv[3] * r[0] + inv[4] * r[1] + inv[5] * r[2];
	const float Zc = inv[6] * r[0] + inv[7] * r[1] + inv[8] * r[2];
	float d = -Zc;
	if (fabsf(d) < 0.02f)
		d = d < 0 ? -0.02f : 0.02f;
	memset(t, 0, sizeof(*t));
	t->x = X / d * xr3d_pr[2] + xr3d_pr[0];
	t->y = -Y / d * xr3d_pr[3] + xr3d_pr[1];
	t->z = 1 / d;
}

/* VR ROOM: the arena's floor (owners B4E0, B700 on Chaos) as the game drew it this frame, its
   triangles copied (owner XR3D_ROOMSTAGE_OWNER, which ROOM keeps): mode 3 all within 40 m of the
   fighters, mode 2 the top only (level within 14 deg, within 0.4 m of the ground the fighters stand
   on); mode 1 instead the outline of that top (edges used by one top triangle only) as a 6 cm line
   lying 1 cm above it. Caller restores nv/np */
static void xr3d_room_stage_add(TaCtx *c, float ground)
{
	const int mode = xr3d_room_floor_mode();
	if (!mode)
		return;
	enum { MAXT = 8192, H = 32768 };
	static u32 tri[MAXT][3];	/* vertex indices, front-facing order */
	static u8 top[MAXT];
	static struct { int ax, az, bx, bz; float a[3], b[3]; u32 n; } edge[H];
	static u32 used[H], nused;
	int nt = 0, ntop = 0;
	const u32 np0 = c->np;
	for (u32 i = 0; i < np0 && nt < MAXT; i++)
	{
		const TaPoly *p = &c->p[i];
		if ((p->owner != 0x8c03b4e0u && p->owner != 0x8c03b700u) || p->cls || p->sprite || p->count < 3)
			continue;
		for (u32 k = 0; k + 2 < p->count && nt < MAXT; k++)
		{
			u32 a = p->first + k, b = a + 1, d = a + 2;
			if (k & 1)
			{
				const u32 x = a;
				a = b, b = x;	/* strips alternate their winding */
			}
			float q[3][3];
			const u32 id[3] = { a, b, d };
			int ok = 1;
			for (int j = 0; j < 3; j++)
			{
				const TaVert *t = &c->v[id[j]];
				if (!(fabsf(t->z) > 1e-7f && fabsf(t->z) < 1e20f))
				{
					ok = 0;
					break;
				}
				xr3d_to_stage(t, q[j]);
			}
			if (!ok)
				continue;
			const float mx = (q[0][0] + q[1][0] + q[2][0]) / 3 - xr3d_focus[0], mz = (q[0][2] + q[1][2] + q[2][2]) / 3 - xr3d_focus[1];
			if (mx * mx + mz * mz > 40 * 40)
				continue;
			const float u[3] = { q[1][0] - q[0][0], q[1][1] - q[0][1], q[1][2] - q[0][2] }, w[3] = { q[2][0] - q[0][0], q[2][1] - q[0][1], q[2][2] - q[0][2] };
			const float n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
			const float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
			if (!(len > 1e-6f))
				continue;
			int lvl = fabsf(n[1]) > 0.97f * len;
			for (int j = 0; j < 3 && lvl; j++)
				lvl = fabsf(q[j][1] - ground) < 0.4f;
			tri[nt][0] = a, tri[nt][1] = b, tri[nt][2] = d, top[nt] = (u8)lvl;
			ntop += lvl;
			if (mode == 3 || (mode == 2 && lvl))
			{
				if (c->nv + 3 >= TA_MAXV || c->np + 1 >= TA_MAXP)
					return;
				TaPoly *o = &c->p[c->np++];
				*o = *p;
				o->owner = XR3D_ROOMSTAGE_OWNER, o->stage = 0, o->player = 0;
				o->first = c->nv, o->count = 3;
				for (int j = 0; j < 3; j++)
					c->v[c->nv++] = c->v[id[j]];
			}
			else if (mode == 1 && lvl)
			{	/* the top's edges, keyed by their ends rounded to 3 cm */
				for (int j = 0; j < 3; j++)
				{
					const float *A = q[j], *B = q[(j + 1) % 3];
					int ax = (int)lrintf(A[0] / 0.03f), az = (int)lrintf(A[2] / 0.03f), bx = (int)lrintf(B[0] / 0.03f), bz = (int)lrintf(B[2] / 0.03f);
					if (ax == bx && az == bz)
						continue;
					const int sw = ax > bx || (ax == bx && az > bz);
					if (sw)
					{
						int t;
						t = ax, ax = bx, bx = t;
						t = az, az = bz, bz = t;
					}
					u32 h = ((u32)ax * 73856093u ^ (u32)az * 19349663u ^ (u32)bx * 83492791u ^ (u32)bz * 2654435761u) & (H - 1);
					while (edge[h].n && !(edge[h].ax == ax && edge[h].az == az && edge[h].bx == bx && edge[h].bz == bz))
						h = (h + 1) & (H - 1);
					if (!edge[h].n)
					{
						if (nused >= H / 2)
							continue;
						edge[h].ax = ax, edge[h].az = az, edge[h].bx = bx, edge[h].bz = bz;
						memcpy(edge[h].a, sw ? B : A, sizeof(float) * 3), memcpy(edge[h].b, sw ? A : B, sizeof(float) * 3);
						used[nused++] = h;
					}
					edge[h].n++;
				}
			}
			nt++;
		}
	}
	int nborder = 0;
	if (mode == 1)
	{
		float inv[9];
		m3_inverse(xr3d_model, inv);
		TaPoly tmpl;
		memset(&tmpl, 0, sizeof(tmpl));
		tmpl.isp = 6u << 29;	/* depth: greater or equal, writes depth, no culling, untextured, Gouraud */
		tmpl.tsp = (1u << 29) | (2u << 22);	/* src ONE, dst ZERO; no fog */
		tmpl.list = 0, tmpl.shadow = 0, tmpl.owner = XR3D_ROOMSTAGE_OWNER;
		for (u32 e = 0; e < nused; e++)
		{
			const u32 h = used[e];
			if (edge[h].n == 1 && c->nv + 8 < TA_MAXV && c->np + 2 < TA_MAXP)
			{	/* a 10 cm band 2 cm above the top + a 6 cm upright strip along it (seen edge-on from
				   far, a flat line alone breaks up) */
				const float *A = edge[h].a, *B = edge[h].b;
				const float dx = B[0] - A[0], dz = B[2] - A[2], l = sqrtf(dx * dx + dz * dz);
				const float hw = 0.05f, px = -dz / l * hw, pz = dx / l * hw;
				const float ex = dx / l * hw, ez = dz / l * hw;	/* overlap at the corners */
				const float P[8][3] = {
					{ A[0] - ex + px, A[1] + 0.02f, A[2] - ez + pz }, { A[0] - ex - px, A[1] + 0.02f, A[2] - ez - pz },
					{ B[0] + ex + px, B[1] + 0.02f, B[2] + ez + pz }, { B[0] + ex - px, B[1] + 0.02f, B[2] + ez - pz },
					{ A[0] - ex, A[1], A[2] - ez }, { A[0] - ex, A[1] + 0.06f, A[2] - ez },
					{ B[0] + ex, B[1], B[2] + ez }, { B[0] + ex, B[1] + 0.06f, B[2] + ez } };
				for (int k = 0; k < 2; k++)
				{
					TaPoly *o = &c->p[c->np++];
					*o = tmpl;
					o->first = c->nv, o->count = 4;
					for (int j = 0; j < 4; j++)
					{
						TaVert *t = &c->v[c->nv++];
						xr3d_stage_vert(P[k * 4 + j], inv, t);
						t->col = k ? 0xff1890c0u : 0xff30e8ffu;	/* bright cyan, the strip darker */
					}
				}
				nborder++;
			}
			edge[h].n = 0;
		}
		nused = 0;
	}
	static u64 next;
	if (rendered >= next)
		next = rendered + 600, printf("xr3d: room floor mode %d: %d floor triangles, %d top, %d edge lines\n", mode, nt, ntop, nborder);
}

/* VR ROOM: an invisible floor (depth + shadow stencil only, no colour) at the ground the
   fighters stand on, a 16 x 16 grid of 1.5 m cells around the focus, so the game's shadow
   volumes darken the real floor under them. Added to c for the eyes (caller restores nv/np).
   M1_XR_ROOMSHADOW=0: off */
static void xr3d_room_floor_add(TaCtx *c, float ground)
{
	static int on = -1;
	if (on < 0)
		on = getenv("M1_XR_ROOMSHADOW") ? atoi(getenv("M1_XR_ROOMSHADOW")) : 1;
	if (!on || !xr3d_shadows_on())
		return;
	enum { N = 16 };
	const float cell = 1.5f, *m = xr3d_model;
	float inv[9];
	m3_inverse(m, inv);
	if (c->nv + (N + 1) * (N + 1) + 4 * N * N >= TA_MAXV || c->np + N * N >= TA_MAXP)
		return;
	const u32 v0 = c->nv;
	for (int gz = 0; gz <= N; gz++)
		for (int gx = 0; gx <= N; gx++)
		{
			const float S[3] = { xr3d_focus[0] + (gx - N / 2) * cell, ground, xr3d_focus[1] + (gz - N / 2) * cell };
			const float r[3] = { S[0] - m[12], S[1] - m[13], S[2] - m[14] };
			const float X = inv[0] * r[0] + inv[1] * r[1] + inv[2] * r[2];
			const float Y = inv[3] * r[0] + inv[4] * r[1] + inv[5] * r[2];
			const float Zc = inv[6] * r[0] + inv[7] * r[1] + inv[8] * r[2];
			float d = -Zc;
			if (fabsf(d) < 0.02f)
				d = d < 0 ? -0.02f : 0.02f;
			TaVert *t = &c->v[c->nv++];
			memset(t, 0, sizeof(*t));
			t->x = X / d * xr3d_pr[2] + xr3d_pr[0];
			t->y = -Y / d * xr3d_pr[3] + xr3d_pr[1];
			t->z = 1 / d;
		}
	TaPoly tmpl;
	memset(&tmpl, 0, sizeof(tmpl));
	tmpl.isp = 4u << 29;	/* depth: greater (nearer), writes depth, no culling, untextured */
	tmpl.tsp = (1u << 29) | (2u << 22);	/* src ONE, dst ZERO; no fog */
	tmpl.list = 0, tmpl.shadow = 1, tmpl.owner = XR3D_ROOMFLOOR_OWNER;
	for (int gz = 0; gz < N; gz++)
		for (int gx = 0; gx < N; gx++)
		{
			const u32 first = c->nv;
			const u32 k[4] = { v0 + gz * (N + 1) + gx, v0 + gz * (N + 1) + gx + 1, v0 + (gz + 1) * (N + 1) + gx, v0 + (gz + 1) * (N + 1) + gx + 1 };
			for (int j = 0; j < 4; j++)
				c->v[c->nv++] = c->v[k[j]];
			TaPoly *q = &c->p[c->np++];
			*q = tmpl;
			q->first = first, q->count = 4;
		}
}

/* VR fights: the game's 2D layer alone (health bars, timer, texts, the pause menu) into its own
   picture with a clear background, shown see-through in place of the whole flat screen
   (xr.c xr_eye_hud). Colours come out premultiplied (blended onto 0 alpha). M1_XR_HUD=0: the old
   flat screen panel */
static GLuint hud_fbo, hud_tex, hud_ds;
static int hud_w, hud_h;
static int xr3d_hud_draw(TaCtx *c, int rw, int rh)
{
	static int on = -1;
	if (on < 0)
		on = getenv("M1_XR_HUD") ? atoi(getenv("M1_XR_HUD")) : 1;
	if (!on)
		return 0;
	if (!hud_fbo || hud_w != rw || hud_h != rh)
	{
		if (!hud_fbo)
			glGenFramebuffers(1, &hud_fbo), glGenTextures(1, &hud_tex), glGenRenderbuffers(1, &hud_ds);
		glBindTexture(GL_TEXTURE_2D, hud_tex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, rw, rh, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
		glBindRenderbuffer(GL_RENDERBUFFER, hud_ds);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, rw, rh);
		glBindFramebuffer(GL_FRAMEBUFFER, hud_fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hud_tex, 0);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, hud_ds);
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
		{
			printf("xr3d: HUD picture not available\n");
			on = 0;
			return 0;
		}
		hud_w = rw, hud_h = rh;
	}
	glBindFramebuffer(GL_FRAMEBUFFER, hud_fbo);
	glViewport(0, 0, rw, rh);
	glDisable(GL_SCISSOR_TEST);
	glClearColor(0, 0, 0, 0);
	glClearDepth(1.0);
	glDepthMask(GL_TRUE);
	glStencilMask(0xff);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
	glUseProgram(prog);
	glBindVertexArray(vao);
	st_valid = 0;
	xr3d_hud = 1;
	draw_lists(c);
	xr3d_hud = 0;
	st_valid = 0;
	return 1;
}

/* multiview eye pass (Quest, xr.c xr_mv_*): a second main program whose vertex shader runs once
   per eye (GL_OVR_multiview2) and takes the eye's matrix from xr_mvp_v[gl_ViewID_OVR]. For the
   pass, prog / UL point at it (mv_switch) and the main program's uniform values are copied over. */
static GLuint prog_flat, prog_mv;
static ULocs UL_flat, UL_mv;
static int mv_state = -1;	/* -1 not tried, 0 off, 1 ready */
#if defined(__ANDROID__)
static struct { GLint src, dst; GLenum type; } mv_tab[64];
static int mv_ntab;
static void uni_locs(GLuint p)
{
	UL.tex = glGetUniformLocation(p, "tex");
	UL.mode = glGetUniformLocation(p, "mode");
	UL.flags = glGetUniformLocation(p, "flags");
	UL.alpha_ref = glGetUniformLocation(p, "alpha_ref");
	UL.fog = glGetUniformLocation(p, "fog");
	UL.fog_col = glGetUniformLocation(p, "fog_col");
	UL.fog_col_ram = glGetUniformLocation(p, "fog_col_ram");
	UL.fog_density = glGetUniformLocation(p, "fog_density");
	UL.fog_tab = glGetUniformLocation(p, "fog_tab");
	UL.target = glGetUniformLocation(p, "target");
	UL.ymap = glGetUniformLocation(p, "ymap");
	UL.xmap = glGetUniformLocation(p, "xmap");
	UL.umap = glGetUniformLocation(p, "umap");
	UL.xoff = glGetUniformLocation(p, "xoff");
	UL.xzoom = glGetUniformLocation(p, "xzoom");
	UL.xr3d = glGetUniformLocation(p, "xr3d");
	UL.xr_mvp = glGetUniformLocation(p, "xr_mvp");
	if (UL.xr_mvp < 0)
		UL.xr_mvp = glGetUniformLocation(p, "xr_mvp_v");
	UL.xr_proj = glGetUniformLocation(p, "xr_proj");
}
static int mv_ready(void)
{
	if (mv_state >= 0)
		return mv_state;
	mv_state = 0;
	if (!xr_mv_on())
		return 0;
	/* the vertex shader with the multiview header and a matrix per eye */
	const char *ver_end = strchr(vs_src, '\n') + 1;	/* after "#version 320 es" */
	const char *decl = "uniform mat4 xr_mvp;";
	const char *d = strstr(vs_src, decl);
	if (!d)
		return 0;
	static char src[16384];
	snprintf(src, sizeof(src), "%.*s#extension GL_OVR_multiview2 : require\n%.*s"	/* (extensions before any code) */
			 "layout(num_views = 2) in;\nuniform mat4 xr_mvp_v[2];\n#define xr_mvp xr_mvp_v[gl_ViewID_OVR]\n%s",
			 (int)(ver_end - vs_src), vs_src, (int)(d - ver_end), ver_end, d + strlen(decl));
	prog_mv = glCreateProgram();
	glAttachShader(prog_mv, shader(GL_VERTEX_SHADER, src));
	glAttachShader(prog_mv, shader(GL_FRAGMENT_SHADER, fs_src));
	glLinkProgram(prog_mv);
	GLint ok = 0;
	glGetProgramiv(prog_mv, GL_LINK_STATUS, &ok);
	if (!ok)
	{
		char log[1024];
		glGetProgramInfoLog(prog_mv, sizeof(log), NULL, log);
		printf("xr3d: multiview program failed: %s\n", log);
		return 0;
	}
	prog_flat = prog;
	UL_flat = UL;
	uni_locs(prog_mv);
	UL_mv = UL;
	UL = UL_flat;
	/* the uniforms to copy at each pass (all but the eye matrices) */
	GLint n = 0;
	glGetProgramiv(prog_flat, GL_ACTIVE_UNIFORMS, &n);
	for (GLint i = 0; i < n; i++)
	{
		char name[64], nm[80];
		GLsizei len;
		GLint size;
		GLenum type;
		glGetActiveUniform(prog_flat, (GLuint)i, sizeof(name), &len, &size, &type, name);
		char *br = strchr(name, '[');
		if (br)
			*br = 0;
		if (!strcmp(name, "xr_mvp"))
			continue;
		for (GLint k = 0; k < size && mv_ntab < 64; k++)
		{
			if (size > 1)
				snprintf(nm, sizeof(nm), "%s[%d]", name, k);
			else
				snprintf(nm, sizeof(nm), "%s", name);
			const GLint a = glGetUniformLocation(prog_flat, nm), b = glGetUniformLocation(prog_mv, nm);
			if (a >= 0 && b >= 0)
				mv_tab[mv_ntab].src = a, mv_tab[mv_ntab].dst = b, mv_tab[mv_ntab++].type = type;
		}
	}
	mv_state = 1;
	printf("xr3d: multiview program ready (%d uniforms shared)\n", mv_ntab);
	return 1;
}
/* on: the eye pass uses the multiview program (with the main program's uniform values); off: back */
static void mv_switch(int on)
{
	if (on)
	{
		glUseProgram(prog_mv);
		for (int i = 0; i < mv_ntab; i++)
		{
			GLfloat f[16];
			GLint v[4];
			const GLint a = mv_tab[i].src, b = mv_tab[i].dst;
			switch (mv_tab[i].type)
			{
			case GL_FLOAT: glGetUniformfv(prog_flat, a, f); glUniform1fv(b, 1, f); break;
			case GL_FLOAT_VEC2: glGetUniformfv(prog_flat, a, f); glUniform2fv(b, 1, f); break;
			case GL_FLOAT_VEC3: glGetUniformfv(prog_flat, a, f); glUniform3fv(b, 1, f); break;
			case GL_FLOAT_VEC4: glGetUniformfv(prog_flat, a, f); glUniform4fv(b, 1, f); break;
			case GL_FLOAT_MAT4: glGetUniformfv(prog_flat, a, f); glUniformMatrix4fv(b, 1, GL_FALSE, f); break;
			case GL_INT_VEC2: glGetUniformiv(prog_flat, a, v); glUniform2iv(b, 1, v); break;
			case GL_INT_VEC4: glGetUniformiv(prog_flat, a, v); glUniform4iv(b, 1, v); break;
			default: glGetUniformiv(prog_flat, a, v); glUniform1iv(b, 1, v); break;	/* int, bool, samplers */
			}
		}
		prog = prog_mv;
		UL = UL_mv;
		xr3d_views = 2;
	}
	else
	{
		prog = prog_flat;
		UL = UL_flat;
		xr3d_views = 1;
		glUseProgram(prog);
	}
	st_valid = 0;
}
#else
static int mv_ready(void) { return 0; }
static void mv_switch(int on) { (void)on; }
#endif

/* 3D fights show the eyes + the HUD alone: the flat picture is not used, so it is not drawn
   (set by the last eye pass; M1_XR_FLATSKIP=0 draws it anyway) */
static int xr3d_flat_unused;
extern double xr_t_eyes;	/* xr.c timing: time spent drawing the eyes */
double xr_now(void);
static void xr3d_pass_(TaCtx *c, u32 bg, int rw, int rh);
static void xr3d_pass(TaCtx *c, u32 bg, int rw, int rh)
{
	const double t = xr_now();
	xr3d_flat_unused = 0;
	xr3d_pass_(c, bg, rw, rh);
	xr_t_eyes += xr_now() - t;
}
static void xr3d_pass_(TaCtx *c, u32 bg, int rw, int rh)
{
	xr3d_cam_ctx = c;
	if (!xr_frame_begin())
		return;
	float pr[4];
	xr3d_projection(pr);
	xr3d_stats(c, pr);
	/* every 600 renders: the left eye's picture, xr3d_eye_NN.ppm, the last 12 kept (overwritten in
	   turn; newest = latest file time). M1_XR3D_SHOTS=0: none */
	static int shots_left = -1;
	if (shots_left < 0)
#if defined(__ANDROID__)
		shots_left = getenv("M1_XR3D_SHOTS") ? atoi(getenv("M1_XR3D_SHOTS")) : 0;	/* Quest: reading the eye back stalls the GPU */
#else
		shots_left = getenv("M1_XR3D_SHOTS") ? atoi(getenv("M1_XR3D_SHOTS")) : 12;
#endif
	const int shoot = shots_left > 0 && rendered % 600 == 0;
	static int shot_no;
	const int mr = xr_mr_active();
	xr3d_hide_stage = mr;
	xr3d_room = xr_room_active();
	float model[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	const int world = xr3d_world_model(model);
	memcpy(xr3d_model, model, sizeof(model));
	memcpy(xr3d_pr, pr, sizeof(xr3d_pr));
	if (!xr3d_room || !world || rd32(0x8c24a584) != 1)
		xr3d_room_flip = 0;	/* menus and the other views: the pad as it is */
	if (world && rd32(0x8c24a584) == 1)
	{
		xr3d_lockcheck(c);
		xr3d_update_focus(c);
		xr3d_apply_focus(model);
		if (xr3d_room)
			model[13] -= (xr3d_room_g = xr3d_ground(c));	/* the ground the fighters stand on -> the real floor */
	}
	u32 n3d = 0;	/* 3D polygons in the frame: few (menus) -> the flat picture as a big screen */
	for (u32 k = 0; k < c->np && n3d < 20; k++)
		if (c->p[k].cls == 0 && c->p[k].count >= 3 && !flat_near(c, &c->p[k]))
			n3d++;
	/* 3D only in a fight (game mode 1): the intro and other screens are films made with camera
	   tricks (backdrops that face the camera, cuts), so they play on the big flat screen.
	   M1_XR3D_ALL=1: 3D on every screen */
	static int all = -1;
	if (all < 0)
		all = getenv("M1_XR3D_ALL") ? atoi(getenv("M1_XR3D_ALL")) : 0;
	const int fight = rd32(0x8c24a584) == 1;
	if (!all && !fight)
		n3d = 0;
	const int hud = n3d >= 20 && xr3d_hud_draw(c, rw, rh);	/* before the fill (2D only anyway) */
	{
		static int skip = -1;
		if (skip < 0)
			skip = !(getenv("M1_XR_FLATSKIP") && !atoi(getenv("M1_XR_FLATSKIP")));
		xr3d_flat_unused = skip && hud && fight;
	}
	const u32 keep_nv = c->nv, keep_np = c->np;
	if (n3d >= 20 && fight && !xr3d_room)
		xr3d_fill_add(c), xr3d_cache_add(c), xr3d_lava_remap(c);
	if (n3d >= 20 && fight && xr3d_room && world)
		xr3d_room_stage_add(c, xr3d_room_g), xr3d_room_floor_add(c, xr3d_room_g);
	float mv_mvp[32];
	int mv_w, mv_h;
	if (!shoot && mv_ready() && xr_mv_begin(model, world, mv_mvp, &mv_w, &mv_h))
	{
		/* multiview (Quest): both eyes in one pass */
		mv_switch(1);
		if (n3d < 20)
		{
			glClearColor(0, 0, 0, mr ? 0 : 1);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
		}
		else
			xr3d_draw_view(c, bg, mv_mvp, pr, mr);
		mv_switch(0);
		if (hud)
			xr_mv_panel(hud_tex, rw, rh, 0, 1);
		else if (!(xr3d_room && n3d >= 20))
			xr_mv_panel(resolve_tex, rw, rh, n3d < 20, 0);
		glUseProgram(prog);
		glBindVertexArray(vao);
		xr_mv_end();
	}
	else
	for (int i = 0; i < 2; i++)
	{
		float mvp[16];
		int w, h;
		if (!xr_eye_begin(i, model, world, mvp, &w, &h))
			continue;
		if (n3d < 20)
		{
			/* no 3D: an empty room (black, or the real room in MR) and the big screen */
			glClearColor(0, 0, 0, mr ? 0 : 1);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
		}
		else
			xr3d_draw_view(c, bg, mvp, pr, mr);
		if (hud)
			xr_eye_hud(i, hud_tex, rw, rh);	/* fights: the HUD alone, see-through */
		else if (!(xr3d_room && n3d >= 20))	/* VR ROOM fights: no flat picture either */
			xr_eye_panel(i, resolve_tex, rw, rh, n3d < 20);
		if (i == 0 && shoot)
		{
			char name[64];
			snprintf(name, sizeof(name), "xr3d_eye_%02d.ppm", shot_no++ % shots_left);
			xr_eye_resolve(i);
			xr3d_save(name, w, h, 4);
		}
		glUseProgram(prog);
		glBindVertexArray(vao);
		xr_eye_end(i);
	}
	xr3d_lava_restore(c);
	c->nv = keep_nv, c->np = keep_np;	/* the fill was for the eyes only */
	xr_frame_end();
	glUseProgram(prog);
	glUniform1i(u_xr3d, 0);
	glBindVertexArray(vao);
	st_valid = 0;
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolve_fbo);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, resolve_fbo);
	glViewport(0, 0, rw, rh);
}

/* Text over the finished picture in the BIOS font, like the game's help line: white with a dark
   outline and shadow; nothing without the font. Output only, never the game's state. */
const char *online_latest(void);
static GLuint label_prog;
static GLint u_v_col;
typedef struct
{
	GLuint tex;
	int w;
	char text[48];
} Label;
/* text 18 of 480 lines high, 8 lines above the bottom: at the right edge (right, 10 lines in)
   or centred, at opacity a */
static void draw_label(Label *lb, const char *text, int rw, int rh, int right, float a)
{
	const u8 *font = hw_font_12x24();
	if (!font)
		return;
	if (!blur_prog)
		blur_init();	/* its full-target triangle and vertex shader */
	if (!label_prog)
	{
		static const char *fs =
			M1_GLSL_VERSION
			"in vec2 uv; out vec4 o;\n"
			"uniform sampler2D src; uniform vec4 col;\n"
			"void main() { o = vec4(col.rgb, col.a * texture(src, uv).r); }\n";
		label_prog = glCreateProgram();
		glAttachShader(label_prog, shader(GL_VERTEX_SHADER, blur_vs));
		glAttachShader(label_prog, shader(GL_FRAGMENT_SHADER, fs));
		glLinkProgram(label_prog);
		u_v_col = glGetUniformLocation(label_prog, "col");
	}
	if (!lb->tex || strcmp(text, lb->text))
	{
		snprintf(lb->text, sizeof(lb->text), "%s", text);
		if (lb->tex)
			glDeleteTextures(1, &lb->tex);
		/* the text as a coverage mask, bottom row first (GL); glyph i is ASCII 32 + i */
		const int n = (int)strlen(lb->text);
		lb->w = n * 12;
		u8 *px = calloc((size_t)lb->w * 24, 1);
		for (int k = 0; k < n; k++)
		{
			const int ch = (u8)lb->text[k];
			if (ch < 33 || ch > 126)
				continue;
			const u8 *g = font + (ch - 32) * 36;
			for (int y = 0; y < 24; y++)
				for (int x = 0; x < 12; x++)
				{
					const int bit = y * 12 + x;
					if (g[bit >> 3] & (0x80 >> (bit & 7)))
						px[(23 - y) * lb->w + k * 12 + x] = 255;
				}
		}
		glGenTextures(1, &lb->tex);
		glBindTexture(GL_TEXTURE_2D, lb->tex);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, lb->w, 24, 0, GL_RED, GL_UNSIGNED_BYTE, px);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
		free(px);
	}
	const float s = rh / 480.0f * 0.75f;
	const int w = (int)(lb->w * s + 0.5f), h = (int)(24 * s + 0.5f);
	const int x = right ? rw - (int)(10 * rh / 480.0f) - w : (rw - w) / 2, y = (int)(8 * rh / 480.0f);
	const int sh = rh >= 1440 ? 3 : rh >= 720 ? 2 : 1;	/* outline width in pixels */
	glUseProgram(label_prog);
	glBindVertexArray(blur_vao);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_STENCIL_TEST);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glBindTexture(GL_TEXTURE_2D, lb->tex);
	/* a dark outline (8 directions) and a drop shadow, so it reads over any background (the
	   unlocked main menu's bright collage too) */
	glUniform4f(u_v_col, 0, 0, 0, 0.85f * a);
	for (int dy = -1; dy <= 1; dy++)
		for (int dx = -1; dx <= 1; dx++)
			if (dx || dy)
			{
				glViewport(x + dx * sh, y + dy * sh, w, h);
				glDrawArrays(GL_TRIANGLES, 0, 3);
			}
	glViewport(x + 2 * sh, y - 2 * sh, w, h);
	glUniform4f(u_v_col, 0, 0, 0, 0.6f * a);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	glViewport(x, y, w, h);
	glUniform4f(u_v_col, 0.92f, 0.92f, 0.92f, 0.9f * a);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	glViewport(0, 0, rw, rh);
	glUseProgram(prog);
	glBindVertexArray(vao);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glEnable(GL_DEPTH_TEST);
}

/* "ver. 1.0.1" in the main menu's lower right corner. A newer release (online.c's update check)
   is added: "ver. 1.1.6 (1.1.7 is out)". */
static void draw_version(int rw, int rh)
{
	static Label lb;
	char text[48];
	if (online_latest()[0])
		snprintf(text, sizeof(text), "ver. %s (%s is out)", VOLDORIUM_VERSION, online_latest());
	else
		snprintf(text, sizeof(text), "ver. %s", VOLDORIUM_VERSION);
	draw_label(&lb, text, rw, rh, 1, 1);
}

/* Esc quits only when pressed twice (issue #16): the first press shows "Press Esc again to quit"
   at the bottom centre for ESC_MS; a second press within that time quits (or leaves an online
   match). The game runs on meanwhile. EXIT GAME in the main menu and closing the window still
   quit straight away. Wall-clock time: output only, never the game's state. */
#define ESC_MS 2000
static u32 esc_at;	/* SDL_GetTicks of the first press, 0: none */
static int esc_confirmed(void)
{
	const u32 now = SDL_GetTicks();
	if (esc_at && now - esc_at < ESC_MS)
		return 1;
	esc_at = now ? now : 1;
	return 0;
}
static void draw_esc_prompt(int rw, int rh)
{
	static Label lb;
	if (!esc_at)
		return;
	const u32 t = SDL_GetTicks() - esc_at;
	if (t >= ESC_MS)
	{
		esc_at = 0;
		return;
	}
	const float a = t < ESC_MS - 400 ? 1.0f : (float)(ESC_MS - t) / 400.0f;	/* fades out at the end */
	draw_label(&lb, "Press Esc again to quit", rw, rh, 0, a);
}
/* M1_PERF=1: every 300 renders, the mean wall time per frame spent in the game (everything
   between two renders, pacing included unless M1_FAST) and in drawing, with the game mode */
static u64 perf_prev;
static double perf_game, perf_draw, perf_polys;
static void perf_report(u64 t0, u64 t1, const TaCtx *c)
{
	static int on = -1;
	if (on < 0)
		on = getenv("M1_PERF") != 0;
	if (!on)
		return;
	const double f = 1000.0 / (double)SDL_GetPerformanceFrequency();
	{
		/* M1_PERF=slow (or with a number: the threshold in ms, default 12): also every frame
		   whose game plus draw time is over it, with its texture decodes */
		static double slow = -1;
		static u64 last_dec;
		if (slow < 0)
		{
			const char *e = getenv("M1_PERF");
			slow = !strncmp(e, "slow", 4) ? (e[4] ? atof(e + 4) : 12.0) : 0;
		}
		u64 tex_decodes(void);
		const double g = perf_prev ? (double)(t0 - perf_prev) * f : 0, d = (double)(t1 - t0) * f;
		{
			extern double tex_decode_ms;
			extern u64 tex_lookups, tex_probes;
			u32 tex_slots_used(void);
			if (slow > 0 && g + d > slow)
				printf("perf slow: render %llu mode %u: game %.1f ms, draw %.1f ms, %u polygons, %llu texture decodes (%.1f ms), %llu lookups %llu probes, %u slots used\n",
					   (unsigned long long)rendered, rd32(0x8c24a584), g, d, c ? c->np : 0,
					   (unsigned long long)(tex_decodes() - last_dec), tex_decode_ms,
					   (unsigned long long)tex_lookups, (unsigned long long)tex_probes, tex_slots_used());
			tex_decode_ms = 0;
			tex_lookups = tex_probes = 0;
		}
		last_dec = tex_decodes();
	}
	if (perf_prev)
		perf_game += (double)(t0 - perf_prev) * f;
	perf_draw += (double)(t1 - t0) * f;
	perf_polys += c ? c->np : 0;
	perf_prev = t1;
	if (rendered % 300 == 0)
	{
		printf("perf: renders %llu-%llu, mode %u: game %.2f ms, draw %.2f ms per frame, %.0f polygons\n",
			   (unsigned long long)rendered - 299, (unsigned long long)rendered, rd32(0x8c24a584),
			   perf_game / 300, perf_draw / 300, perf_polys / 300);
		{
			u64 tex_decodes(void), tex_rehashed(void);
			static u64 last, last_same;
			printf("      texture decodes: %.1f per frame, %.1f rewritten unchanged\n", (double)(tex_decodes() - last) / 300,
				   (double)(tex_rehashed() - last_same) / 300);
			last = tex_decodes();
			last_same = tex_rehashed();
		}
		{
			extern double aica_ms;
			u64 m1_cycles(void);
			static u64 last_cyc;
			printf("      sound chip %.2f ms per frame, %.2f V Blanks per frame\n", aica_ms / 300,
				   (double)(m1_cycles() - last_cyc) / 3333333.0 / 300);
			{
				u64 m1_calls(void);
				static u64 last_calls;
				printf("      %.0f dispatcher calls per frame\n", (double)(m1_calls() - last_calls) / 300);
				extern u64 cyc_src[4];
				static u64 last_src[4];
				printf("      cycles per frame: calls %.0f, hardware %.0f, loops %.0f, other %.0f\n",
					   (double)(cyc_src[0] - last_src[0]) / 300, (double)(cyc_src[1] - last_src[1]) / 300,
					   (double)(cyc_src[2] - last_src[2]) / 300, (double)(cyc_src[3] - last_src[3]) / 300);
				memcpy(last_src, cyc_src, sizeof(last_src));
				last_calls = m1_calls();
			}
			aica_ms = 0;
			last_cyc = m1_cycles();
		}
		if (perf_rtt[0] + perf_rtt[1] + perf_rtt[2] > 0)
			printf("      of which render to texture: draw %.2f, read back %.2f, to VRAM %.2f ms\n",
				   perf_rtt[0] / 300, perf_rtt[1] / 300, perf_rtt[2] / 300);
		perf_game = perf_draw = perf_polys = perf_rtt[0] = perf_rtt[1] = perf_rtt[2] = 0;
	}
}

void render_frame(TaCtx *c)
{
	extern int m1_resim;
	if (m1_resim)
		return;	/* GGPO re-simulation (netplay.c): not shown */
	const u64 perf_t0 = SDL_GetPerformanceCounter();
	render_frame_draw(c);
	gp_mark(5);
	if (gp_on > 0)
	{
		double t = 0;
		for (int i = 0; i < 5; i++)
			t += gp_ms[i];
		if (t > 4)
		{
			printf("gpuprof render %llu mode %u: setup %.2f opaque %.2f shadows %.2f translucent %.2f rest %.2f ms, %u polys %u volumes, flushes %u\n",
				   (unsigned long long)rendered, rd32(0x8c24a584), gp_ms[0], gp_ms[1], gp_ms[2], gp_ms[3], gp_ms[4], c ? c->np : 0, c ? c->nmv : 0, gp_flush[0]);
			gp_batch_report(gp_ms[3]);
		}
		gp_nb = 0;
		memset(gp_ms, 0, sizeof(gp_ms)), gp_flush[0] = 0, gp_t = 0;
	}
	perf_report(perf_t0, SDL_GetPerformanceCounter(), c);
}

static void render_frame_draw(TaCtx *c)
{
	rendered++;
	{
		/* M1_MODELOG=1: each game mode change, with the render and the video frame (to compare
		   timings with Flycast's heartbeat) */
		static u32 last = ~0u;
		if (getenv("M1_MODELOG") && rd32(0x8c24a584) != last)
		{
			extern u64 m1_cycles(void);
			printf("modelog render %llu frame %llu: mode %u\n", (unsigned long long)rendered, (unsigned long long)(m1_cycles() / 3333333u),
				   last = rd32(0x8c24a584));
		}
	}
	dump_list(c);
	if (!video_enabled() || !c)
		return;
	if (hw_reg(0x005f8060) & 0x1000000u)
	{
		render_to_texture(c);
		return;
	}
	glUniform2f(u_target, 640.0f, 480.0f);
	int ww, wh;
	SDL_GL_GetDrawableSize(win, &ww, &wh);
	/* the picture centred in the window, drawn at the chosen resolution; its shape is the
	   resolution's (native: the window's), from 4:3 to 16:9 */
	view_aspect = picture_aspect(res_w ? res_w : ww, res_w ? res_h : wh);
	view_zoom = (16.0f / 9) / view_aspect;
	glUniform1f(u_xzoom, view_zoom);
	int vw = ww, vh = (int)(ww / view_aspect + 0.5f);
	if (vh > wh) { vh = wh; vw = (int)(wh * view_aspect + 0.5f); }
	int rw = res_w ? res_w : vw, rh = res_w ? res_h : vh;
	if (!res_w && res_pct)	/* a share of native, upscaled with FSR into the window */
	{
		rw = vw * res_pct / 100, rh = vh * res_pct / 100;
		rw = rw < 64 ? 64 : rw, rh = rh < 48 ? 48 : rh;
	}
	frame_target(rw, rh);
	glBindFramebuffer(GL_FRAMEBUFFER, frame_fbo);
	glViewport(0, 0, rw, rh);
	vp_x = 0; vp_y = 0; vp_w = rw; vp_h = rh; tgt_w = 640; tgt_h = 480;
	const u32 bg = background_colour();
	glDisable(GL_SCISSOR_TEST);
	glClearColor(((bg >> 16) & 255) / 255.0f, ((bg >> 8) & 255) / 255.0f, (bg & 255) / 255.0f, 1);
	glClearDepth(1.0);
	glDepthMask(GL_TRUE);
	glStencilMask(0xff);
	/* VS screen -> fight (game modes 16 and 17, then 0): once the stage's textures are copied into
	   video memory, the VS screen's last few frames would draw its pictures from the stage's
	   textures. The last whole picture is shown again instead, until the fight starts. The VS
	   screen's pictures: the pages of video memory written as it opens (mode 16 and its first
	   frame in mode 17); a later bulk write over them (or a megabyte or more anywhere: the stage
	   before Inferno's is small) starts the hold. Pages written since the previous frame, from
	   their generations */
	static int hold;
	{
		static u32 gens[VRAM_SIZE >> 12], last_mode;
		static u8 vs_page[VRAM_SIZE >> 12];
		const u32 mode = rd32(0x8c24a584);
		const int opening = mode == 16 || (mode == 17 && last_mode != 17);
		if (mode == 16 && last_mode != 16)
			memset(vs_page, 0, sizeof(vs_page));
		u32 changed = 0, over = 0;
		for (u32 pg = 0; pg < (VRAM_SIZE >> 12); pg++)
		{
			const u32 g = hw_vram_gen(pg);
			if (g != gens[pg])
			{
				changed++;
				over += vs_page[pg];
				if (opening)
					vs_page[pg] = 1;
			}
			gens[pg] = g;
		}
		if (mode != 17 && mode != 0)
			hold = 0;
		else if (!opening && (changed >= 256 || over >= 16))
			hold = 1;
		if (getenv("M1_MODELOG") && (mode == 16 || mode == 17 || mode == 0) && changed)
			printf("modelog render %llu: mode %u pages %u over %u hold %d\n", (unsigned long long)rendered, mode, changed, over, hold);
		last_mode = mode;
	}
	if (!hold && !(xr3d_flat_unused && getenv("M1_XR") && xr_view_mode()))
	{
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
		draw_lists(c);
	}
	if (getenv("M1_FLICKLOG"))	/* tests: every render's polygon counts (flicker hunt) */
	{
		u32 nl[5] = { 0 }, n2d = 0;
		for (u32 i = 0; c && i < c->np; i++)
		{
			nl[c->p[i].list < 5 ? c->p[i].list : 4]++;
			n2d += c->p[i].cls != 0;
		}
		printf("flick %llu mode %u np %u lists %u/%u/%u/%u/%u 2d %u hold %d bg %06x\n", (unsigned long long)rendered, rd32(0x8c24a584), c ? c->np : 0,
			   nl[0], nl[1], nl[2], nl[3], nl[4], n2d, hold, bg & 0xffffff);
	}
	if (rd32(0x8c24a584) == 11)	/* game mode 11: the main menu */
		draw_version(rw, rh);
	draw_esc_prompt(rw, rh);
	/* resolve the samples, then the screenshots read the finished picture */
	glDisable(GL_SCISSOR_TEST);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, frame_fbo);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolve_fbo);
	glBlitFramebuffer(0, 0, rw, rh, 0, 0, rw, rh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, resolve_fbo);
	/* XR present (after the frame is resolved into resolve_tex) */
	xri_resolve_fbo = resolve_fbo;
	if (getenv("M1_XR"))
	{
		if (xr_view_mode())	/* 3D or MR: the eye pass; 0: the flat screen (GRAPHICS menu, M1_XR3D) */
			xr3d_pass(c, bg, rw, rh);
		else
			xr_present(resolve_tex, rw, rh);
	}
	else if (getenv("M1_XR3D_PREVIEW"))
		xr3d_preview(c, bg, rw, rh);
	if (getenv("M1_XR3D_PREVIEW") && rendered < xr3d_seq_until)
		screenshot(rendered, rw, rh);	/* M1_XR_SEQ=auto: the flat picture too */
	for (int i = 0; i < nshots; i++)
		if (shots[i] == rendered)
		{
			screenshot(rendered, rw, rh);
			/* with each test screenshot: the frame's polygons by TSP fog mode (0 table, 1 per
			   vertex, 2 none, 3 table mode 2) and the fog registers */
			u32 n[4] = { 0 };
			for (u32 k = 0; k < c->np; k++)
				n[(c->p[k].tsp >> 22) & 3]++;
			printf("fog: render %llu mode %u: table %u, vertex %u, none %u, table2 %u; FOG_COL_RAM %06x FOG_COL_VERT %06x "
				   "FOG_DENSITY %04x table %04x %04x .. %04x\n", (unsigned long long)rendered, rd32(0x8c24a584), n[0], n[1], n[2], n[3],
				   hw_reg(0x005f80b0) & 0xffffff, hw_reg(0x005f80b4) & 0xffffff, hw_reg(0x005f80b8) & 0xffff,
				   hw_reg(0x005f8200) & 0xffff, hw_reg(0x005f8204) & 0xffff, hw_reg(0x005f83fc) & 0xffff);
		}
	{
		static long long at = -2;	/* M1_SCREENSHOT_AT=n (tests): as F12 at render n */
		if (at == -2)
			at = getenv("M1_SCREENSHOT_AT") ? atoll(getenv("M1_SCREENSHOT_AT")) : -1;
		if ((long long)rendered == at)
			player_shot = 1;
	}
	if (player_shot)
	{
		player_shot = 0;
		player_screenshot(rw, rh);
	}
	{
		int art_frame(const TaCtx *c);
		void art_shot(const u8 *rgb, int w, int h);
		if (art_frame(c))
		{
			u8 *px = malloc((size_t)rw * rh * 3);
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
			m1_read_rgb(0, 0, rw, rh, px);
			art_shot(px, rw, rh);
			free(px);
		}
	}
	/* to the window, scaled to the picture's area */
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
	glViewport(0, 0, ww, wh);
	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	const int x0 = (ww - vw) / 2, y0 = (wh - vh) / 2;
	/* smaller than its area: FSR 1 (unless [video] upscale = linear); otherwise copied or scaled */
	if (!(rw < vw && rh < vh && fsr_present(rw, rh, x0, y0, vw, vh)))
	{
		glBindFramebuffer(GL_READ_FRAMEBUFFER, resolve_fbo);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
		glBlitFramebuffer(0, 0, rw, rh, x0, y0, x0 + vw, y0 + vh, GL_COLOR_BUFFER_BIT, rw == vw && rh == vh ? GL_NEAREST : GL_LINEAR);
	}
	{
		/* M1_WINSHOT=n (tests): the window's picture at render n, after upscaling, as win_n.ppm */
		static long long at = -2;
		if (at == -2)
			at = getenv("M1_WINSHOT") ? atoll(getenv("M1_WINSHOT")) : -1;
		if ((long long)rendered == at)
		{
			u8 *px = malloc((size_t)ww * wh * 3);
			glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
			m1_read_rgb(0, 0, ww, wh, px);
			char name[64];
			snprintf(name, sizeof(name), "win_%lld.ppm", at);
			FILE *f = fopen(name, "wb");
			if (f)
			{
				fprintf(f, "P6\n%d %d\n255\n", ww, wh);
				for (int y = wh - 1; y >= 0; y--)
					fwrite(px + (size_t)y * ww * 3, 1, (size_t)ww * 3, f);
				fclose(f);
			}
			free(px);
			printf("saved %s (%dx%d)\n", name, ww, wh);
		}
	}
	glBindFramebuffer(GL_FRAMEBUFFER, frame_fbo);
	SDL_GL_SwapWindow(win);
	{
		/* M1_FRAMETIME=1 (tests): every 300 swaps, the time between them: mean, shortest,
		   longest, and how many took more than 1.5 frames (a frame held an extra refresh) */
		static int on = -1;
		static u64 last, n, slow;
		static double sum, lo = 1e9, hi;
		if (on < 0)
			on = getenv("M1_FRAMETIME") != 0;
		if (on)
		{
			const u64 now = SDL_GetPerformanceCounter();
			if (last)
			{
				const double ms = (double)(now - last) * 1000.0 / (double)SDL_GetPerformanceFrequency();
				sum += ms, n++;
				lo = ms < lo ? ms : lo;
				hi = ms > hi ? ms : hi;
				slow += ms > 25.0;
				if (n == 300)
				{
					printf("frametime: mean %.2f ms, min %.2f, max %.2f, %llu over 25 ms (mode %u)\n", sum / n, lo, hi,
						   (unsigned long long)slow, rd32(0x8c24a584));
					n = slow = 0, sum = hi = 0, lo = 1e9;
				}
			}
			last = now;
		}
	}
}
