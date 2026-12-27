/*
 * SharedGlApple.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#define GL_SILENCE_DEPRECATION
#include "StdInc.h"
#include "SharedGlApple.h"

#include <CoreVideo/CoreVideo.h>
#include <SDL3/SDL.h>

#ifdef VCMI_MAC
#	include <OpenGL/CGLIOSurface.h>
#	include <OpenGL/OpenGL.h>
#	include <OpenGL/gl3.h>
#	include <dlfcn.h>
#else
#	include "../../hd2d/apple/MetalGl.h"
#endif

SDL_Texture * SharedGlApple::createTexture(SDL_Renderer * renderer, int width, int height, uint32_t & name)
{
	const CFDictionaryRef empty = CFDictionaryCreate(nullptr, nullptr, nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	const void * keys[] = {kCVPixelBufferIOSurfacePropertiesKey, kCVPixelBufferMetalCompatibilityKey};
	const void * values[] = {empty, kCFBooleanTrue};
	const CFDictionaryRef options = CFDictionaryCreate(nullptr, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CVPixelBufferRef buffer = nullptr;
	CVPixelBufferCreate(nullptr, width, height, kCVPixelFormatType_32BGRA, options, &buffer);
	CFRelease(options);
	CFRelease(empty);

	SDL_Texture * result = nullptr;
	if(buffer && bindSurface(CVPixelBufferGetIOSurface(buffer), width, height, name))
	{
		SDL_PropertiesID properties = SDL_CreateProperties();
		SDL_SetNumberProperty(properties, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_ARGB8888);
		SDL_SetNumberProperty(properties, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
		SDL_SetNumberProperty(properties, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, width);
		SDL_SetNumberProperty(properties, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, height);
		SDL_SetPointerProperty(properties, SDL_PROP_TEXTURE_CREATE_METAL_PIXELBUFFER_POINTER, buffer);
		result = SDL_CreateTextureWithProperties(renderer, properties);
		SDL_DestroyProperties(properties);
	}
	CVPixelBufferRelease(buffer); // Both textures keep its memory
	return result;
}

#ifdef VCMI_MAC

SharedGlApple::~SharedGlApple()
{
	if(context)
		CGLDestroyContext(static_cast<CGLContextObj>(context));
}

bool SharedGlApple::makeCurrent()
{
	if(!context)
	{
		const CGLPixelFormatAttribute attributes[] = {
			kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_GL4_Core), kCGLPFAAccelerated, static_cast<CGLPixelFormatAttribute>(0)
		};
		CGLPixelFormatObj format = nullptr;
		GLint count = 0;
		CGLChoosePixelFormat(attributes, &format, &count);
		if(!format)
			return false;

		CGLContextObj created = nullptr;
		CGLCreateContext(format, nullptr, &created);
		CGLDestroyPixelFormat(format);
		context = created;
	}
	return context && CGLSetCurrentContext(static_cast<CGLContextObj>(context)) == kCGLNoError;
}

bool SharedGlApple::enter(SDL_Renderer * renderer)
{
	return std::string(SDL_GetRendererName(renderer)) == "metal" && makeCurrent();
}

void SharedGlApple::leave()
{
	CGLSetCurrentContext(nullptr);
}

void * SharedGlApple::function(const char * name)
{
	return dlsym(RTLD_DEFAULT, name);
}

bool SharedGlApple::bindSurface(void * surface, int width, int height, uint32_t & name)
{
	if(!makeCurrent())
		return false;
	glGenTextures(1, &name);
	glBindTexture(GL_TEXTURE_RECTANGLE, name);
	const CGLError error = CGLTexImageIOSurface2D(
		static_cast<CGLContextObj>(context),
		GL_TEXTURE_RECTANGLE,
		GL_RGBA,
		width,
		height,
		GL_BGRA,
		GL_UNSIGNED_INT_8_8_8_8_REV,
		static_cast<IOSurfaceRef>(surface),
		0
	);
	leave();
	if(error != kCGLNoError)
		SDL_SetError("%s", CGLErrorString(error));
	return error == kCGLNoError;
}

void SharedGlApple::deleteTexture(uint32_t name)
{
	if(name && makeCurrent())
	{
		glDeleteTextures(1, &name);
		leave();
	}
}

void SharedGlApple::copy(uint32_t from, uint32_t to, int width, int height)
{
	if(!makeCurrent())
		return;
	if(!framebuffers[0])
		glGenFramebuffers(2, framebuffers);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffers[0]);
	glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, from, 0);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffers[1]);
	glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_RECTANGLE, to, 0);
	glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	glFlush(); // Metal waits for flushed commands before it reads the texture
	leave();
}

#else

SharedGlApple::~SharedGlApple() = default;

bool SharedGlApple::enter(SDL_Renderer * renderer)
{
	void * layer = SDL_GetRenderMetalLayer(renderer); // Null if SDL uses another renderer
	return layer && hd::metal_start(layer);
}

void SharedGlApple::leave() {}

void * SharedGlApple::function(const char * name)
{
	return hd::metal_function(name);
}

bool SharedGlApple::bindSurface(void * surface, int width, int height, uint32_t & name)
{
	name = hd::metal_texture(surface);
	return name != 0;
}

void SharedGlApple::deleteTexture(uint32_t name)
{
	hd::metal_delete(name);
}

void SharedGlApple::copy(uint32_t from, uint32_t to, int width, int height)
{
	hd::metal_copy(from, to);
}

#endif
