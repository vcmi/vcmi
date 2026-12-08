/*
 * BattleMotionRaster.h, part of VCMI engine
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

#include <utility>
#include <memory>

/// Transient battlefield raster only; UI, projectiles, and source images stay unchanged.
class BattleMotionRaster
{
public:
	static bool useNative(bool enabled, bool activeFrame, bool animations, int scale)
	{
		return shouldUseMotionRaster(enabled, activeFrame, animations, scale);
	}

	static void drawBackground(Canvas & target, const Canvas & cached, const Point & size)
	{
		if (target.getScalingFactor() == cached.getScalingFactor())
			target.draw(cached, Point(0, 0));
		else
			target.drawScaled(cached, Point(0, 0), size);
	}

	template<typename Paint>
	static void paint(Canvas & target, Canvas * native, const Point & size, Paint && render)
	{
		if (!native)
		{
			std::forward<Paint>(render)(target);
			return;
		}
		native->drawColor(Rect(Point(0, 0), size), Colors::TRANSPARENCY);
		std::forward<Paint>(render)(*native);
		target.drawScaled(*native, Point(0, 0), size);
	}

	template<typename Create, typename Paint>
	static void paintNativeLabel(Canvas & target, std::unique_ptr<Canvas> & scratch,
		const Point & origin, const Point & size, int screenScale, Create && create, Paint && render)
	{
		if (!scratch || scratch->getRenderArea().dimensions().x < size.x * screenScale
			|| scratch->getRenderArea().dimensions().y < size.y * screenScale)
		{
			scratch = std::make_unique<Canvas>(std::forward<Create>(create)(size));
			if (!scratch->isRenderTarget())
				scratch->applyTransparency(true);
		}
		if (target.isRenderTarget() && scratch && !scratch->isRenderTarget())
		{
			Canvas labelTarget(target, Rect(origin, size));
			std::forward<Paint>(render)(labelTarget);
			return;
		}
		Canvas scratchArea(*scratch, Rect(Point(0, 0), size));
		scratchArea.drawColor(Rect(Point(0, 0), size), Colors::TRANSPARENCY);
		std::forward<Paint>(render)(scratchArea);
		target.drawScaled(scratchArea, origin, size);
	}
};
