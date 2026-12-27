/*
 * GlSurface.mm, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#define GL_SILENCE_DEPRECATION
#include "GlSurface.h"
#import <CoreVideo/CoreVideo.h>
#import <IOSurface/IOSurfaceObjC.h>
#import <OpenGL/CGLIOSurface.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl3.h>

namespace hd
{
std::shared_ptr<void> gl_surface(int width, int height)
{
	IOSurface * surface = [[IOSurface alloc] initWithProperties:@{
		IOSurfacePropertyKeyWidth: @(width),
		IOSurfacePropertyKeyHeight: @(height),
		IOSurfacePropertyKeyBytesPerElement: @4,
		IOSurfacePropertyKeyPixelFormat: @(kCVPixelFormatType_32BGRA)
	}];
	if(!surface)
		return nullptr;
	return std::make_shared<IOSurface *>(surface);
}

/// The state of the context is the same afterwards, because the renderer of SDL relies on it
static void copy(void * p, GLuint texture, bool read)
{
	IOSurface * surface = *static_cast<IOSurface * __strong *>(p);
	const GLsizei w = (GLsizei)surface.width;
	const GLsizei h = (GLsizei)surface.height;
	GLint from = 0;
	GLint to = 0;
	GLint bound = 0;
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &from);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &to);
	glGetIntegerv(GL_TEXTURE_BINDING_RECTANGLE, &bound);
	const bool scissor = glIsEnabled(GL_SCISSOR_TEST);

	GLuint shared = 0;
	GLuint framebuffers[2] = {};
	glGenTextures(1, &shared);
	glGenFramebuffers(2, framebuffers);
	glBindTexture(GL_TEXTURE_RECTANGLE, shared);
	CGLTexImageIOSurface2D(
		CGLGetCurrentContext(), GL_TEXTURE_RECTANGLE, GL_RGBA, w, h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, (__bridge IOSurfaceRef)surface, 0
	);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffers[read ? 0 : 1]);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffers[read ? 1 : 0]);
	glFramebufferTexture2D(read ? GL_READ_FRAMEBUFFER : GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_RECTANGLE, shared, 0);
	glFramebufferTexture2D(read ? GL_DRAW_FRAMEBUFFER : GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
	glDisable(GL_SCISSOR_TEST);
	glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);

	if(scissor)
		glEnable(GL_SCISSOR_TEST);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
	glBindTexture(GL_TEXTURE_RECTANGLE, bound);
	glDeleteFramebuffers(2, framebuffers);
	glDeleteTextures(1, &shared);
	glFlush(); // Other contexts only see the result of flushed commands
}

void gl_surface_write(void * surface, uint32_t texture)
{
	copy(surface, texture, false);
}

void gl_surface_read(void * surface, uint32_t texture)
{
	copy(surface, texture, true);
}
}
