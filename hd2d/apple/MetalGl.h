/*
 * MetalGl.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
// The OpenGL functions the renderer uses, implemented with Metal. For iOS, which has no sufficient OpenGL, and for macOS if
// SDL uses Metal.
// Only what the renderer needs works, see HD_GL in gl.h
#pragma once
#include <cstdint>

namespace hd
{
/// Prepares rendering with the device of a CAMetalLayer. False if it is not sufficient
bool metal_start(void * layer);
/// Function loader for gl_init()
void * metal_function(const char * name);
/// Creates a texture that can be shared with another renderer, only for metal_copy(). Returns its memory, a CVPixelBuffer
/// with BGRA pixels that exists until metal_delete(). Null on failure
void * metal_texture(int width, int height, uint32_t & name);
void metal_delete(uint32_t texture);
/// Copies a texture to one of metal_texture() with the same size and waits until the picture is complete
bool metal_copy(uint32_t from, uint32_t to);
}
