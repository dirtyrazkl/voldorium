/* OpenGL headers and the differences between desktop GL 3.3 (PC) and OpenGL ES 3.2 (Quest,
   or the PC with M1_GLES for testing). Shaders start with M1_GLSL_VERSION instead of a
   "#version" line. ES extensions used (all on the Quest 3's Adreno 740 and on NVIDIA):
   NV_shader_noperspective_interpolation, EXT_texture_filter_anisotropic, EXT_sRGB_write_control. */
#ifndef M1_GLPORT_H
#define M1_GLPORT_H
#if defined(M1_GLES)
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#define M1_GLSL_VERSION \
	"#version 320 es\n" \
	"#extension GL_NV_shader_noperspective_interpolation : require\n" \
	"precision highp float;\nprecision highp int;\nprecision highp sampler2D;\n"
#define glDepthRange(n, f) glDepthRangef((GLfloat)(n), (GLfloat)(f))
#define glClearDepth(d) glClearDepthf((GLfloat)(d))
#ifndef GL_FRAMEBUFFER_SRGB
#define GL_FRAMEBUFFER_SRGB GL_FRAMEBUFFER_SRGB_EXT
#endif
#ifndef GL_STENCIL_INDEX
#define GL_STENCIL_INDEX GL_STENCIL_INDEX8
#endif
/* GPU timing (M1_GPUPROF=2): EXT_disjoint_timer_query */
#define GL_TIME_ELAPSED GL_TIME_ELAPSED_EXT
#define PFNGLGETQUERYOBJECTUI64VPROC PFNGLGETQUERYOBJECTUI64VEXTPROC
/* vertex colours arrive as B, G, R, A bytes: ES has no GL_BGRA attribute size, so they are read
   as 4 bytes and the shader swaps them (M1_COL_SWIZZLE) */
#define M1_COL_SIZE 4
#define M1_COL_SWIZZLE ".bgra"
#else
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#define M1_GLSL_VERSION "#version 330 core\n"
#define M1_COL_SIZE GL_BGRA
#define M1_COL_SWIZZLE ""
#endif
/* glReadPixels in RGB (screenshots, test pictures): ES reads only RGBA */
static inline void m1_read_rgb(int x, int y, int w, int h, unsigned char *px)
{
#if defined(M1_GLES)
	unsigned char *t = (unsigned char *)malloc((size_t)w * h * 4);
	if (!t)
		return;
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, t);
	for (long i = 0; i < (long)w * h; i++)
		px[i * 3] = t[i * 4], px[i * 3 + 1] = t[i * 4 + 1], px[i * 3 + 2] = t[i * 4 + 2];
	free(t);
#else
	glReadPixels(x, y, w, h, GL_RGB, GL_UNSIGNED_BYTE, px);
#endif
}
#endif
