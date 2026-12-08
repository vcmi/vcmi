/*
 * MapMotionRaster.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#pragma once

#include "render/Canvas.h"
#include "render/Colors.h"
#include "render/MotionRasterPolicy.h"

/// Per-map policy and tile-paint boundary for temporary motion-quality reduction.
class MapMotionRaster
{
	MotionRasterDeadline deadline;

public:
	bool active() const { return deadline.active(); }

	bool update(bool enabled, bool moving, std::chrono::steady_clock::time_point now, bool holdBetweenSteps)
	{
		return deadline.update(enabled, moving, now, holdBetweenSteps);
	}

	bool reset() { return deadline.reset(); }

	template<typename Paint>
	static void paintTile(Canvas & target, Canvas & fullIntermediate, Canvas * nativeIntermediate,
		const Point & tileSize, Paint && paint)
	{
		if (nativeIntermediate)
		{
			nativeIntermediate->drawColor(Rect(Point(0, 0), Point(32, 32)), Colors::TRANSPARENCY);
			paint(*nativeIntermediate);
			target.drawScaled(*nativeIntermediate, Point(0, 0), tileSize);
		}
		else if (tileSize == Point(32, 32))
			paint(target);
		else
		{
			paint(fullIntermediate);
			target.drawScaled(fullIntermediate, Point(0, 0), tileSize);
		}
	}
};
