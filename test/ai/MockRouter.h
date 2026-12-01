/*
 * MockRouter.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

/// Tests that talk to AI/python/tests/mock_router.py. AI/python/tests/run_cpp_tests.sh starts it
/// and sets VCMI_AI_MOCK_ROUTER_URL and VCMI_AI_MOCK_ROUTER_KEY; without them these tests are skipped.
namespace MockRouter
{
inline std::string url()
{
	const char * value = std::getenv("VCMI_AI_MOCK_ROUTER_URL");
	return value ? value : "";
}

inline std::string key()
{
	const char * value = std::getenv("VCMI_AI_MOCK_ROUTER_KEY");
	return value ? value : "";
}
}

#define REQUIRE_MOCK_ROUTER() \
	do { if(MockRouter::url().empty()) GTEST_SKIP() << "VCMI_AI_MOCK_ROUTER_URL not set; run AI/python/tests/run_cpp_tests.sh"; } while(false)
