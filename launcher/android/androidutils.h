/*
 * androidutils.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include <jni.h>

#include <concepts>

#if __has_include(<QJniEnvironment>)
#	include <QJniEnvironment>
#	define HAS_QJNI_ENVIRONMENT
#else
#	include <QAndroidJniEnvironment>
#endif

namespace android
{
void initClassloader();

void withJniEnv(std::invocable<JNIEnv *> auto && f)
{
#ifdef HAS_QJNI_ENVIRONMENT
	f(QJniEnvironment::getJniEnv());
#else
	f(QAndroidJniEnvironment{});
#endif
}
}
