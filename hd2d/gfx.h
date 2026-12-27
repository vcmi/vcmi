/*
 * gfx.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
// Internal interface between the parts of the renderer, and its entry points (hd_).
#pragma once
#include "config.h"
#include "gl.h"
#include "scene.h"
namespace hd
{

/// Vertex attributes of a sprite, see CARD_VS
struct Inst
{
	float a[4];
	float b[4];
	float c[4];
	float d[4];
	float e[4];
	float f[4];
	float g[4];
};

// hd.cpp; all functions need the renderer's context to be current
bool hd_init(); ///< False if rendering is not supported
/// Renders a frame and returns its texture
GLuint hd_render(const World & world, int width, int height, double now);
void hd_upload(const World & w);
const Camera & hd_camera();
void fs_pass(); ///< Draws one triangle that covers the viewport, with FS_VS

// nature.cpp
GLuint nature_program(bool shadow);
void nature_draw(const MapData & m, const Siege & s, float night);

// waves.cpp
extern const char * FFT_WAVES_GLSL;
void fft_waves_update(double time);
void fft_waves_bind(GLuint prog, int unit);
}
