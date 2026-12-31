/*
 * LuaBattleEventScript.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "LuaBattleEventScript.h"

#include "LuaContext.h"
#include "LuaScriptInstance.h"
#include "LuaScriptPool.h"

#include <vcmi/ServerCallback.h>

#include "../lib/battle/CBattleInfoCallback.h"
#include "../lib/battle/Unit.h"

#include <vcmi/spells/Spell.h>

namespace scripting
{

namespace
{

const char * methodName(BattleEventType event)
{
	switch(event)
	{
		case BattleEventType::BEFORE_ATTACK:   return "onBeforeAttack";
		case BattleEventType::AFTER_ATTACK:    return "onAfterAttack";
		case BattleEventType::BEFORE_ATTACKED: return "onBeforeAttacked";
		case BattleEventType::AFTER_ATTACKED:  return "onAfterAttacked";
		case BattleEventType::WAIT:            return "onWait";
		case BattleEventType::DEFEND:          return "onDefend";
		case BattleEventType::BEFORE_MOVE:     return "onBeforeMove";
		case BattleEventType::AFTER_MOVE:      return "onAfterMove";
		case BattleEventType::UNIT_SPELLCAST:  return "onUnitSpellcast";
		case BattleEventType::SPELL_HIT:       return "onSpellHit";
		case BattleEventType::ACTION_FINISHED: return "onActionFinished";
		case BattleEventType::UNIT_DEATH:      return "onDeath";
		case BattleEventType::BATTLE_SETUP:    return "onBattleSetup";
		case BattleEventType::BATTLE_START:    return "onBattleStart";
		case BattleEventType::ROUND_START:     return "onRoundStart";
		case BattleEventType::INVALID:         break;
	}

	throw std::runtime_error("Battle event script called for invalid battle event!");
}

}

LuaBattleEventScript::LuaBattleEventScript(const LuaScriptInstance * script)
	: script(script)
{
}

LuaBattleEventScript::~LuaBattleEventScript() = default;

std::shared_ptr<LuaContext> LuaBattleEventScript::contextOf(const CBattleInfoCallback & battle) const
{
	return LuaContext::of(battle.getScriptContextPool(), script);
}

bool LuaBattleEventScript::handlesEvent(const CBattleInfoCallback & battle, BattleEventType event) const
{
	return contextOf(battle)->hasFunction(methodName(event));
}

void LuaBattleEventScript::run(ServerCallback * server, const CBattleInfoCallback & battle, BattleEventType event, const battle::Unit * self, const battle::Unit * other, const JsonNode & parameters, const BattleEventPayload & payload) const
{
	contextOf(battle)->callMethod<void>(methodName(event), parameters, server, &battle, self, other, payload);
}

}
