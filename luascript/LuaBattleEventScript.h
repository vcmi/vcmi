/*
 * LuaBattleEventScript.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "../lib/battleScripts/IBattleEventScript.h"

namespace scripting
{
class LuaContext;
class LuaScriptInstance;

/// Dispatches a battle event to the Lua method matching that event, e.g. WAIT to `onWait`.
class LuaBattleEventScript final : public IBattleEventScript
{
public:
	LuaBattleEventScript(const LuaScriptInstance * script);
	~LuaBattleEventScript() override;

	bool handlesEvent(const CBattleInfoCallback & battle, BattleEventType event) const override;
	void run(ServerCallback * server, const CBattleInfoCallback & battle, BattleEventType event, const battle::Unit * self, const battle::Unit * other, const JsonNode & parameters, const BattleEventPayload & payload) const override;

private:
	const LuaScriptInstance * script;

	std::shared_ptr<LuaContext> contextOf(const CBattleInfoCallback & battle) const;
};

}
