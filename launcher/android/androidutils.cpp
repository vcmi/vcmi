/*
 * androidutils.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "androidutils.h"
#include "../../lib/CAndroidVMHelper.h"

namespace android
{
void initClassloader()
{
	withJniEnv(&CAndroidVMHelper::initClassloader);
}
}
