/*
 * poses.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
// Smoother creature animation: poses between two images of an animation
#pragma once
#include "gfx.h"
namespace hd
{

/// Position of the stored part of a sprite relative to its foot, not mirrored, px, y down
inline int pose_left(const Spr & s)
{
	return static_cast<int>(lroundf(s.fx & 128 ? s.ax - s.x - s.w : s.x - s.ax));
}
inline int pose_top(const Spr & s)
{
	return static_cast<int>(lroundf(s.y - s.oy - s.h - s.ay));
}

/// Animation state of one creature
struct PoseTrack
{
	uint32_t uid = 0; ///< Spr::uid, 0: unused
	Spr from{}; ///< The image before the last one
	Spr to{}; ///< The last image
	double changed = 0;
	double start = 0;
	double duration = 0;
	int steps = 1; ///< Parts into which the change from one image to the next is divided
	int rendered = 0; ///< Step that is stored in the texture, 0: none
	bool seen = false;

	/// mode: Config::creature_interp. Returns the step to show at that time: 1 .. steps - 1 for a pose in between, steps for the image itself
	int advance(const Spr & s, int mode, double now, double frame_time);
};

void poses_reset();
void poses_begin(uint32_t map, int mode, float dt); ///< Once per frame
/// Replaces the image of a creature by a pose in between, if there is one at that time
void poses_apply(const Spr & s, Inst & card, double now, GLuint atlas);
void poses_bind(GLuint atlas); ///< For the shaders that use CARD_ART
}
