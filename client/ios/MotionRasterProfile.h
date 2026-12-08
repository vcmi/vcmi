/*
 * MotionRasterProfile.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#pragma once

#include "../../lib/memory/MemoryBudget.h"

/// Enables transient motion raster only after the iOS process has a calibrated memory profile.
inline bool usesCalibratedMotionRaster()
{
#ifdef VCMI_IOS
	static const bool enabled = MemoryBudget::instance().observe().calibratedLimitBytes != 0;
	return enabled;
#else
	return false;
#endif
}
