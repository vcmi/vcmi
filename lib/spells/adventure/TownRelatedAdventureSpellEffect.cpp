/*
 * TownRelatedAdventureSpellEffect.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "TownRelatedAdventureSpellEffect.h"

#include "AdventureSpellMechanics.h"

#include "../CSpell.h"

#include "../../CPlayerState.h"
#include "../../callback/IGameInfoCallback.h"
#include "../../mapObjects/CGHeroInstance.h"
#include "../../mapObjects/CGTownInstance.h"
#include "../../networkPacks/PacksForClient.h"

namespace spells
{
namespace adventure
{
std::vector<const CGTownInstance *> TownRelatedAdventureSpellEffect::getPlayerTeamTowns(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	std::vector<const CGTownInstance *> result;

	const TeamState * team = env->getCb()->getPlayerTeam(parameters.caster->getCasterOwner());
	for(const auto & color : team->players)
	{
		for(const auto * town : env->getCb()->getPlayerState(color)->getTowns())
		{
			if(!skipOccupiedTowns || town->getVisitingHero() == nullptr)
				result.push_back(town);
		}
	}

	return result;
}

const CGTownInstance * TownRelatedAdventureSpellEffect::findNearestTown(const int3 & position, const std::vector<const CGTownInstance *> & pool)
{
	const CGTownInstance * nearest = nullptr;
	ui32 nearestDistance = 0;

	for(const auto * town : pool)
	{
		const ui32 distance = town->visitablePos().dist2dSQ(position);

		if(!nearest || distance < nearestDistance || (distance == nearestDistance && town->id < nearest->id))
		{
			nearest = town;
			nearestDistance = distance;
		}
	}

	return nearest;
}

TownRelatedAdventureSpellEffect::TownRelatedAdventureSpellEffect(const CSpell * owner_, bool allowTownSelection_, bool skipOccupiedTowns_)
	: owner(owner_)
	, allowTownSelection(allowTownSelection_)
	, skipOccupiedTowns(skipOccupiedTowns_)
{
}

bool TownRelatedAdventureSpellEffect::shouldOfferTownInDialog(const CGTownInstance * town) const
{
	return town != nullptr;
}

ESpellCastResult TownRelatedAdventureSpellEffect::beginCastExtraChecks(SpellCastEnvironment *, const AdventureSpellCastParameters &, const std::vector<const CGTownInstance *> &) const
{
	return ESpellCastResult::OK;
}

ESpellCastResult TownRelatedAdventureSpellEffect::onNoTownToSelect(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	InfoWindow iw;
	iw.player = parameters.caster->getCasterOwner();
	iw.text.appendTextID("core.genrltxt.124");
	env->apply(iw);
	return ESpellCastResult::CANCEL;
}

ESpellCastResult TownRelatedAdventureSpellEffect::beginCast(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters, const AdventureSpellMechanics & mechanics) const
{
	std::vector<const CGTownInstance *> towns = getPlayerTeamTowns(env, parameters);

	if(!parameters.caster->getHeroCaster())
	{
		env->complain("Not a hero caster!");
		return ESpellCastResult::ERROR;
	}

	auto extraChecksResult = beginCastExtraChecks(env, parameters, towns);
	if(extraChecksResult != ESpellCastResult::OK)
		return extraChecksResult;

	if(towns.empty())
		return onNoTownToSelect(env, parameters);

	if(!parameters.pos.isValid() && allowTownSelection)
	{
		std::vector<ObjectInstanceID> offeredTownIDs;
		offeredTownIDs.reserve(towns.size());

		for(const auto * town : towns)
		{
			if(shouldOfferTownInDialog(town))
				offeredTownIDs.push_back(town->id);
		}

		if(offeredTownIDs.empty())
			return onNoTownToSelect(env, parameters);

		MapObjectSelectDialog request;
		request.player = parameters.caster->getCasterOwner();
		configureDialogTitleAndDescription(request.title, request.description);
		request.icon = Component(ComponentType::SPELL, owner->id);
		request.objects = offeredTownIDs;

		// The cast pauses here, so everything needed to complete it is passed by value
		env->askToSelectTown(request, owner->id, parameters.caster->getHeroCaster()->id);
		return ESpellCastResult::PENDING;
	}

	return ESpellCastResult::OK;
}
}
}
