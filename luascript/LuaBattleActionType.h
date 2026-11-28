/*
 * LuaBattleActionType.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../lib/battle/actions/ScriptedBattleActionType.h"

namespace scripting
{
class LuaContext;
class LuaScriptInstance;

/// Battle action type that forwards its rules to the functions of a Lua script of the same name
class LuaBattleActionType final : public ScriptedBattleActionType
{
	const LuaScriptInstance * script;

	std::shared_ptr<LuaContext> contextOf(const CBattleInfoCallback & battle) const;
	/// Trigger bonuses of the option for the acting unit, empty if the unit no longer has them
	BonusList getOptionBonuses(const battle::Unit & actor, const ActionOption & option) const;

protected:
	bool isAvailable(const CBattleInfoCallback & battle, const battle::Unit & actor, const ActionOption & option, const BonusList & bonuses) const override;
	bool validateRules(const CBattleInfoCallback & battle, const BattleAction & action, const BonusList & bonuses, spells::Problem & problem) const override;

public:
	LuaBattleActionType(const LuaScriptInstance * script, BattleActionID id, ScriptedBattleActionConfig config);
	~LuaBattleActionType() override;

	int getPriority(const CBattleInfoCallback & battle, const ActionOption & option, const battle::Unit & actor, const battle::Unit * target) const override;
	std::vector<ActionApproach> getApproaches(const CBattleInfoCallback & battle, const ActionOption & option, const battle::Unit & actor, const BattleHex & hoveredHex) const override;
	bool isMeleeAttackFrom(const CBattleInfoCallback & battle, const ActionOption & option, const battle::Unit & actor, const BattleHex & targetHex, const BattleHex & attackFrom) const override;
	ActionPreview preview(const IGameInfoCallback & game, const CBattleInfoCallback & battle, const ActionOption & option, const ActionContext & context) const override;
	std::optional<battle::Target> buildTarget(const CBattleInfoCallback & battle, const ActionOption & option, const ActionContext & context) const override;
	void apply(IBattleActionEnvironment & env, const CBattleInfoCallback & battle, const BattleAction & action) const override;
};

}
