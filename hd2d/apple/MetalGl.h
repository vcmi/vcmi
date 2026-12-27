/*
 * MetalGl.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
// iOS has no sufficient OpenGL, so the OpenGL functions the renderer uses are implemented with Metal there.
// Only what the renderer needs works, see HD_GL in gl.h
#pragma once
#include <cstdint>

namespace hd
{
/// Prepares rendering with the device of a CAMetalLayer. False if it is not sufficient
bool metal_start(void * layer);
/// Function loader for gl_init()
void * metal_function(const char * name);
/// Name of a new texture that uses the memory of an IOSurface with BGRA pixels. Only for metal_copy(). 0 on failure
uint32_t metal_texture(void * io_surface);
void metal_delete(uint32_t texture);
/// Copies a texture to one of metal_texture() with the same size and waits until the picture is complete
bool metal_copy(uint32_t from, uint32_t to);
}
