/*
 * gl.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "gl.h"
#include <cstdarg>
#include <cstdint>
#include <set>
namespace hd
{

#ifndef __ANDROID__
namespace hdgl
{
#	define X(TYPE, NAME) PFNGL##TYPE##PROC gl##NAME;
	HD_GL(X)
#	undef X
}
#endif
bool g_es;
bool g_mobile;
static std::set<std::string> s_ext;
static std::vector<uint8_t> s_kind; // Indexed by texture name: 0 2D, 1 2D array, 2 3D
static const std::array<GLenum, 3> KIND = {GL_TEXTURE_2D, GL_TEXTURE_2D_ARRAY, GL_TEXTURE_3D};
constexpr GLuint SPARE = 31; // Texture unit used for modifications

void (*g_log)(const char *);
void hdlog(const char * fmt, ...)
{
	std::array<char, 4096> b;
	va_list a;
	va_start(a, fmt);
	vsnprintf(b.data(), b.size(), fmt, a);
	va_end(a);
	if(g_log)
		g_log(b.data());
	else
		fprintf(stderr, "%s\n", b.data());
}

bool gl_init(void * (*get)(const char *))
{
#ifndef __ANDROID__
#	define X(TYPE, NAME)                                    \
		if(!(gl##NAME = (PFNGL##TYPE##PROC)get("gl" #NAME))) \
		{                                                    \
			hdlog("OpenGL function gl" #NAME " is missing"); \
			return false;                                    \
		}
	HD_GL(X)
#	undef X
#endif
	const char * v = reinterpret_cast<const char *>(glGetString(GL_VERSION));
	if(!v)
		return false;
	g_es = strstr(v, "OpenGL ES") != nullptr;
	GLint major = 0;
	GLint minor = 0;
	GLint n = 0;
	GLint bufs = 0;
	glGetIntegerv(GL_MAJOR_VERSION, &major);
	glGetIntegerv(GL_MINOR_VERSION, &minor);
	glGetIntegerv(GL_NUM_EXTENSIONS, &n);
	glGetIntegerv(GL_MAX_DRAW_BUFFERS, &bufs);
	s_ext.clear();
	for(int i = 0; i < n; i++)
		s_ext.emplace(reinterpret_cast<const char *>(glGetStringi(GL_EXTENSIONS, i)));
	hdlog("%s on %s, %d colour buffers", v, glGetString(GL_RENDERER), bufs);
	if(major * 10 + minor < (g_es ? 32 : 41))
	{
		hdlog("OpenGL 4.1 or OpenGL ES 3.2 is required");
		return false;
	}
	if(bufs < 7)
	{
		hdlog("At least 7 colour buffers are required");
		return false;
	}
	if(g_es && !s_ext.count("GL_EXT_float_blend"))
	{
		hdlog("GL_EXT_float_blend is required");
		return false;
	}
	return true;
}

static GLenum kind(GLuint t)
{
	return KIND[t < s_kind.size() ? s_kind[t] : 0];
}
static GLenum spare(GLuint t)
{
	glActiveTexture(GL_TEXTURE0 + SPARE);
	const GLenum k = kind(t);
	glBindTexture(k, t);
	return k;
}
void glCreateTextures(GLenum target, GLsizei n, GLuint * t)
{
	glGenTextures(n, t);
	for(int i = 0; i < n; i++)
	{
		if(t[i] >= s_kind.size())
			s_kind.resize(t[i] + 64);
		s_kind[t[i]] = target == GL_TEXTURE_2D ? 0 : target == GL_TEXTURE_2D_ARRAY ? 1 : 2;
	}
}
void glBindTextureUnit(GLuint unit, GLuint t)
{
	glActiveTexture(GL_TEXTURE0 + unit);
	glBindTexture(kind(t), t);
}
void glTextureStorage2D(GLuint t, GLsizei levels, GLenum f, GLsizei w, GLsizei h)
{
	glTexStorage2D(spare(t), levels, f, w, h);
}
void glTextureStorage3D(GLuint t, GLsizei levels, GLenum f, GLsizei w, GLsizei h, GLsizei d)
{
	glTexStorage3D(spare(t), levels, f, w, h, d);
}
void glTextureSubImage2D(GLuint t, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum type, const void * px)
{
	glTexSubImage2D(spare(t), level, x, y, w, h, f, type, px);
}
void glTextureSubImage3D(GLuint t, GLint level, GLint x, GLint y, GLint z, GLsizei w, GLsizei h, GLsizei d, GLenum f, GLenum type, const void * px)
{
	glTexSubImage3D(spare(t), level, x, y, z, w, h, d, f, type, px);
}
void glTextureParameteri(GLuint t, GLenum p, GLint v)
{
	glTexParameteri(spare(t), p, v);
}
void glTextureParameterf(GLuint t, GLenum p, GLfloat v)
{
	if(p == GL_TEXTURE_MAX_ANISOTROPY && !s_ext.count("GL_EXT_texture_filter_anisotropic") && !s_ext.count("GL_ARB_texture_filter_anisotropic"))
		return;
	glTexParameterf(spare(t), p, v);
}
void glGenerateTextureMipmap(GLuint t)
{
	glGenerateMipmap(spare(t));
}
void glNamedBufferData(GLuint b, GLsizeiptr n, const void * p, GLenum use)
{
	glBindBuffer(GL_COPY_WRITE_BUFFER, b);
	glBufferData(GL_COPY_WRITE_BUFFER, n, p, use);
}
void glNamedBufferSubData(GLuint b, GLintptr at, GLsizeiptr n, const void * p)
{
	glBindBuffer(GL_COPY_WRITE_BUFFER, b);
	glBufferSubData(GL_COPY_WRITE_BUFFER, at, n, p);
}
void glNamedFramebufferTexture(GLuint f, GLenum at, GLuint t)
{
	glBindFramebuffer(GL_FRAMEBUFFER, f);
	glFramebufferTexture2D(GL_FRAMEBUFFER, at, GL_TEXTURE_2D, t, 0);
}
void glNamedFramebufferDrawBuffers(GLuint f, int n)
{
	static const std::array<GLenum, 8> B = {
		GL_COLOR_ATTACHMENT0,
		GL_COLOR_ATTACHMENT1,
		GL_COLOR_ATTACHMENT2,
		GL_COLOR_ATTACHMENT3,
		GL_COLOR_ATTACHMENT4,
		GL_COLOR_ATTACHMENT5,
		GL_COLOR_ATTACHMENT6,
		GL_COLOR_ATTACHMENT7
	};
	glBindFramebuffer(GL_FRAMEBUFFER, f);
	glDrawBuffers(n, B.data());
}
void glClearNamedFramebufferfv(GLuint f, GLenum what, GLint i, const float * v)
{
	glBindFramebuffer(GL_FRAMEBUFFER, f);
	glClearBufferfv(what, i, v);
}

void Target::resize(int nw, int nh)
{
	if(nw == w && nh == h && fbo)
		return;
	w = nw;
	h = nh;
	if(!fbo)
		glGenFramebuffers(1, &fbo);
	else
	{
		glDeleteTextures(n, tex);
		glDeleteTextures(1, &depth);
	}
	auto make = [&](GLuint & t, GLenum f, GLenum filter, GLenum at)
	{
		if(g_es && (f == GL_RG32F || f == GL_R32F || f == GL_RGBA32F) && !s_ext.count("GL_OES_texture_float_linear"))
			filter = GL_NEAREST;
		glCreateTextures(GL_TEXTURE_2D, 1, &t);
		glTextureStorage2D(t, 1, f, w, h);
		glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, filter);
		glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, filter);
		glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glNamedFramebufferTexture(fbo, at, t);
	};
	for(int i = 0; i < n; i++)
		make(tex[i], fmt[i], GL_LINEAR, GL_COLOR_ATTACHMENT0 + i);
	if(depth_fmt)
		make(depth, depth_fmt, GL_NEAREST, GL_DEPTH_ATTACHMENT);
	glNamedFramebufferDrawBuffers(fbo, n);
	const GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	if(st != GL_FRAMEBUFFER_COMPLETE)
		hdlog("Framebuffer incomplete %04x (%dx%d)", st, w, h);
}

/// Texture units of the samplers in SCENE and in the shaders that use it. OpenGL 4.1 has no layout(binding)
static const struct
{
	const char * name;
	int unit;
} UNITS[] = {
	{"u_hgt",   0 },
    {"u_paint", 0 },
    {"u_comp",  1 },
    {"u_tiles", 1 },
    {"u_ckind", 2 },
    {"u_cell",  3 },
    {"u_hexes", 4 },
    {"u_shore", 6 },
    {"u_atlas", 8 },
    {"u_shape", 9 },
    {"u_pose",  10},
    {"u_flow",  1 },
    {"u_rand",  15}
};

bool g_gl_failed;
GLuint gl_program(const char * name, std::initializer_list<std::pair<GLenum, std::string>> stages)
{
	const std::string lang =
		g_es ? "#version 320 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\nprecision highp sampler3D;\nprecision highp "
			   "sampler2DArray;\nprecision highp sampler2DShadow;\nprecision highp usampler2D;\n"
			 : "#version 410 core\n";
	const std::string head = lang + (g_mobile ? "#define MOBILE\n" : "");
	const GLuint p = glCreateProgram();
	std::vector<GLuint> sh;
	std::array<char, 4096> log;
	GLint ok;
	for(auto & st : stages)
	{
		const GLuint s = glCreateShader(st.first);
		const std::string all = head + st.second;
		const char * src = all.c_str();
		glShaderSource(s, 1, &src, nullptr);
		glCompileShader(s);
		glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
		if(!ok)
		{
			glGetShaderInfoLog(s, log.size(), nullptr, log.data());
			hdlog("Failed to compile shader %s (stage %x):\n%s", name, st.first, log.data());
		}
		glAttachShader(p, s);
		sh.push_back(s);
	}
	glLinkProgram(p);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	for(GLuint s : sh)
		glDeleteShader(s);
	if(ok)
	{
		glUseProgram(p);
		for(const auto & u : UNITS)
			glUniform1i(L(p, u.name), u.unit);
		return p;
	}
	glGetProgramInfoLog(p, log.size(), nullptr, log.data());
	hdlog("Failed to link program %s:\n%s", name, log.data());
	glDeleteProgram(p);
	g_gl_failed = true;
	return 0;
}
}
