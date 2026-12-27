/*
 * SharedGlApple.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

struct SDL_Renderer;
struct SDL_Texture;

/// OpenGL for 3D rendering on Apple devices, where the renderer of SDL uses Metal. The pictures are copied to textures
/// that both can access.
/// macOS: a context that is independent of the window, because the one of SDL is limited to OpenGL 2.1
/// iOS: no context. The functions are implemented with Metal, see hd2d/apple/MetalGl.h
class SharedGlApple : boost::noncopyable
{
#ifdef VCMI_MAC
	void * context = nullptr;
	uint32_t framebuffers[2] = {};

	bool makeCurrent();
#endif
	/// Sets the name of an OpenGL texture that uses the memory of an IOSurface
	bool bindSurface(void * surface, int width, int height, uint32_t & name);

public:
	~SharedGlApple();
	bool enter(SDL_Renderer * renderer);
	void leave();
	static void * function(const char * name);

	/// Creates a texture for both: returns that of the renderer and sets the name of the OpenGL one. Null on failure
	SDL_Texture * createTexture(SDL_Renderer * renderer, int width, int height, uint32_t & name);
	void deleteTexture(uint32_t name);
	/// Copies an OpenGL texture to one of createTexture()
	void copy(uint32_t from, uint32_t to, int width, int height);
};
