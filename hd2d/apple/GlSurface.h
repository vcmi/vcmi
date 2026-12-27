/*
 * GlSurface.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
// macOS: SDL uses OpenGL 2.1 there, which can't share textures with newer versions. Both contexts can access an IOSurface
#pragma once
#include <cstdint>
#include <memory>

namespace hd
{
/// Memory for a picture. Null on failure
std::shared_ptr<void> gl_surface(int width, int height);
/// Copies a texture of the current OpenGL context with the same size to the surface, or the other way round
void gl_surface_write(void * surface, uint32_t texture);
void gl_surface_read(void * surface, uint32_t texture);
}
