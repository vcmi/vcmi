/*
 * gl.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
// Only functions of both OpenGL 4.1 and OpenGL ES 3.2 are used, so that all platforms share one code path.
// The DSA-style helpers below replace functions that ES does not provide.
#pragma once
#include "hd.h"
#ifdef __ANDROID__
#	include <GLES3/gl32.h>
#	define HD_ES 1
namespace hd
{
#else
#	define GL_GLES_PROTOTYPES 0
#	include "khronos/GLES3/gl32.h"
// clang-format off
#	define HD_GL(X) \
		X(ACTIVETEXTURE, ActiveTexture) X(ATTACHSHADER, AttachShader) X(BINDBUFFER, BindBuffer) X(BINDFRAMEBUFFER, BindFramebuffer) \
		X(BINDSAMPLER, BindSampler) X(BINDTEXTURE, BindTexture) X(BINDVERTEXARRAY, BindVertexArray) X(BLENDFUNC, BlendFunc) X(BLENDFUNCSEPARATE, BlendFuncSeparate) X(BUFFERDATA, BufferData) \
		X(BUFFERSUBDATA, BufferSubData) X(CHECKFRAMEBUFFERSTATUS, CheckFramebufferStatus) X(CLEARBUFFERFV, ClearBufferfv) \
		X(COMPILESHADER, CompileShader) X(CREATEPROGRAM, CreateProgram) X(CREATESHADER, CreateShader) X(DELETEFRAMEBUFFERS, DeleteFramebuffers) \
		X(DELETEPROGRAM, DeleteProgram) X(DELETESHADER, DeleteShader) X(DELETETEXTURES, DeleteTextures) X(DEPTHFUNC, DepthFunc) \
		X(DEPTHMASK, DepthMask) X(DISABLE, Disable) X(DRAWARRAYS, DrawArrays) \
		X(DRAWARRAYSINSTANCED, DrawArraysInstanced) X(DRAWBUFFERS, DrawBuffers) X(DRAWELEMENTSINSTANCED, DrawElementsInstanced) X(ENABLE, Enable) \
		X(ENABLEVERTEXATTRIBARRAY, EnableVertexAttribArray) X(FRAMEBUFFERTEXTURE2D, FramebufferTexture2D) \
		X(FRAMEBUFFERTEXTURELAYER, FramebufferTextureLayer) X(GENBUFFERS, GenBuffers) \
		X(GENFRAMEBUFFERS, GenFramebuffers) X(GENSAMPLERS, GenSamplers) X(GENTEXTURES, GenTextures) X(GENVERTEXARRAYS, GenVertexArrays) \
		X(GENERATEMIPMAP, GenerateMipmap) X(GETERROR, GetError) X(GETINTEGERV, GetIntegerv) X(GETPROGRAMINFOLOG, GetProgramInfoLog) \
		X(GETPROGRAMIV, GetProgramiv) X(GETSHADERINFOLOG, GetShaderInfoLog) X(GETSHADERIV, GetShaderiv) \
		X(GETTEXLEVELPARAMETERIV, GetTexLevelParameteriv) X(GETSTRING, GetString) X(GETSTRINGI, GetStringi) \
		X(GETUNIFORMLOCATION, GetUniformLocation) X(LINKPROGRAM, LinkProgram) X(PIXELSTOREI, PixelStorei) \
		X(POLYGONOFFSET, PolygonOffset) X(SAMPLERPARAMETERI, SamplerParameteri) \
		X(SHADERSOURCE, ShaderSource) X(TEXPARAMETERF, TexParameterf) X(TEXPARAMETERFV, TexParameterfv) X(TEXPARAMETERI, TexParameteri) \
		X(TEXSTORAGE2D, TexStorage2D) X(TEXSTORAGE3D, TexStorage3D) X(TEXSUBIMAGE2D, TexSubImage2D) X(TEXSUBIMAGE3D, TexSubImage3D) \
		X(UNIFORM1F, Uniform1f) X(UNIFORM1I, Uniform1i) X(UNIFORM2F, Uniform2f) X(UNIFORM3F, Uniform3f) X(UNIFORM4F, Uniform4f) \
		X(UNIFORM4FV, Uniform4fv) X(UNIFORM4I, Uniform4i) X(UNIFORMMATRIX4FV, UniformMatrix4fv) X(USEPROGRAM, UseProgram) \
		X(VERTEXATTRIBDIVISOR, VertexAttribDivisor) X(VERTEXATTRIBPOINTER, VertexAttribPointer) X(VIEWPORT, Viewport)
// clang-format on
namespace hd
{
namespace hdgl
{
#	define X(TYPE, NAME) extern PFNGL##TYPE##PROC gl##NAME;
	HD_GL(X)
#	undef X
}
using namespace hdgl;
#endif

/// Call with the renderer's context current. get: function loader, unused on Android. False if the context is not sufficient
bool gl_init(void * (*get)(const char *));
extern bool g_es; ///< The context is OpenGL ES, also possible on PC

// The target (2D, array, 3D) is recorded at creation. Modifying a texture binds it to a texture unit reserved for that
void glCreateTextures(GLenum target, GLsizei n, GLuint * t);
void glBindTextureUnit(GLuint unit, GLuint t);
void glTextureStorage2D(GLuint t, GLsizei levels, GLenum f, GLsizei w, GLsizei h);
void glTextureStorage3D(GLuint t, GLsizei levels, GLenum f, GLsizei w, GLsizei h, GLsizei d);
void glTextureSubImage2D(GLuint t, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum type, const void * px);
void glTextureSubImage3D(GLuint t, GLint level, GLint x, GLint y, GLint z, GLsizei w, GLsizei h, GLsizei d, GLenum f, GLenum type, const void * px);
void glTextureParameteri(GLuint t, GLenum p, GLint v);
void glTextureParameterf(GLuint t, GLenum p, GLfloat v);
void glGenerateTextureMipmap(GLuint t);
// Buffers are modified through GL_COPY_WRITE_BUFFER, which is not used otherwise
void glNamedBufferData(GLuint b, GLsizeiptr n, const void * p, GLenum use);
void glNamedBufferSubData(GLuint b, GLintptr at, GLsizeiptr n, const void * p);
// These leave the framebuffer bound
void glNamedFramebufferTexture(GLuint f, GLenum at, GLuint t);
void glNamedFramebufferDrawBuffers(GLuint f, int n); ///< Enables the first n color attachments
void glClearNamedFramebufferfv(GLuint f, GLenum what, GLint i, const float * v);

#ifndef GL_RGBA16
#	define GL_RGBA16 0x805B
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY
#	define GL_TEXTURE_MAX_ANISOTROPY 0x84FE
#endif

/// Framebuffer with its textures
struct Target
{
	GLuint fbo = 0;
	GLuint tex[8] = {};
	GLuint depth = 0;
	GLenum fmt[8] = {};
	GLenum depth_fmt = 0;
	int n = 0;
	int w = 0;
	int h = 0;
	void resize(int w, int h);
};
extern bool g_gl_failed; ///< A shader program failed to link; the renderer can't be used
/// Stage sources without #version
GLuint gl_program(const char * name, std::initializer_list<std::pair<GLenum, std::string>> stages);
inline GLint L(GLuint p, const char * n)
{
	return glGetUniformLocation(p, n);
}
}
