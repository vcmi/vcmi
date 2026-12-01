/*
 * ScriptedPolicy.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/json/JsonNode.h"

/// The scripted adventure-map fallback of model opponents: the rules of the Python greedy bot
/// (AI/python/vcmi_bridge/greedy.py) on protocol v2 "state" messages. Each call picks the first
/// thing worth doing: build, recruit, hire a hero, collect the garrison, walk to the nearest
/// worthwhile object, explore, take a boat; otherwise end the turn. Nothing is tried twice a day.
class ScriptedPolicy
{
	int64_t day = -1;
	std::set<std::string> tried; ///< actions already attempted today
	std::set<int64_t> doneObjects; ///< one-time objects already taken

	bool once(const std::string & key);
	const JsonNode * pickTarget(const JsonNode & hero, const JsonNode & objects, const std::string & me) const;

public:
	JsonNode chooseAction(const JsonNode & state);
};
