/*
 * BattleActionPayloads.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "BattleActionPayloads.h"

#include "../../../lib/battle/BattleAction.h"
#include "../../../lib/battle/CBattleInfoCallback.h"
#include "../../../lib/battle/actions/ActionOption.h"
#include "../../../lib/spells/CSpell.h"

namespace scripting::api
{

ActionOptionPayload::ActionOptionPayload(const ActionOption & option, const BonusList & bonuses)
	: spell(option.spell.hasValue() ? option.spell.toSpell() : nullptr)
	, bonuses(bonuses)
{
}

ActionApproachPayload::ActionApproachPayload(const ActionApproach & approach)
	: direction(approach.direction)
	, from(approach.from)
{
}

ActionApproach ActionApproachPayload::toApproach() const
{
	return {direction, from};
}

ActionContextPayload::ActionContextPayload(const ActionContext & context, bool legal)
	: actor(context.actor)
	, hoveredHex(context.hoveredHex)
	, approach(context.approach ? std::optional(ActionApproachPayload(*context.approach)) : std::nullopt)
	, partialTarget(context.partialTarget)
	, side(context.side)
	, legal(legal)
{
}

BattleActionPayload::BattleActionPayload(const CBattleInfoCallback & battle, const BattleAction & action, const BonusList & bonuses)
	: side(action.side)
	, actor(battle.battleGetUnitByID(action.stackNumber))
	, spell(action.spell.hasValue() ? action.spell.toSpell() : nullptr)
	, target(action.getTarget(&battle))
	, bonuses(bonuses)
{
}

DamageEstimationPayload::DamageEstimationPayload(const DamageEstimation & estimation)
{
	damage.min = estimation.damage.min;
	damage.max = estimation.damage.max;
	kills.min = estimation.kills.min;
	kills.max = estimation.kills.max;
}

ActionPreview ActionPreviewDescriptor::toPreview() const
{
	std::vector<uint32_t> affectedUnitIDs;
	for(const auto * unit : affectedUnits)
		affectedUnitIDs.push_back(unit->unitId());
	return {cursor, text.toMetaString(), shadedHexes, affectedUnitIDs};
}

}
