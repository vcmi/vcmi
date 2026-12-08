/*
* BoatActions.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/

#include "StdInc.h"
#include "../../AIGateway.h"
#include "../../Goals/AdventureSpellCast.h"
#include "../../Goals/CaptureObject.h"
#include "../../Goals/Invalid.h"
#include "../../Goals/BuildBoat.h"
#include "../../Goals/SaveResources.h"
#include "../../../../lib/mapObjects/MapObjects.h"
#include "../../../../lib/spells/CSpell.h"
#include "BoatActions.h"

namespace NK2AI
{

namespace AIPathfinding
{
	void BuildBoatAction::execute(AIGateway * aiGw, const CGHeroInstance * hero) const
	{
		return Goals::BuildBoat(shipyard).accept(aiGw);
	}

	Goals::TSubgoal BuildBoatAction::decompose(const Nullkiller * aiNk, const CGHeroInstance * hero) const
	{
		if(cpsic->getPlayerRelations(aiNk->playerID, shipyard->getObject()->getOwner()) == PlayerRelations::ENEMIES)
		{
			return Goals::sptr(Goals::CaptureObject(targetObject()));
		}

		TResources boatCost;
		shipyard->getBoatCost(boatCost);
		// Keep unaffordable boat costs reserved into the next turn so building goals cannot spend them first.
		if(!cpsic->getResourceAmount().canAfford(boatCost) && !aiNk->areBoatResourcesReservedForNextTurn(boatCost))
			return Goals::sptr(Goals::SaveResources(boatCost, true));

		return Goals::sptr(Goals::Invalid());
	}

	bool BuildBoatAction::canAct(const Nullkiller * aiNk, const CGHeroInstance * hero, const TResources & reservedResources) const
	{
		if(cpsic->getPlayerRelations(hero->tempOwner, shipyard->getObject()->getOwner()) == PlayerRelations::ENEMIES)
		{
#if NK2AI_TRACE_LEVEL > 1
			logAi->trace("Can not build a boat. Shipyard is enemy.");
#endif
			return false;
		}

		if(shipyard->shipyardStatus() != IShipyard::GOOD)
		{
#if NK2AI_TRACE_LEVEL > 1
			logAi->trace("Can not build a boat. Shipyard status is %d.", static_cast<int>(shipyard->shipyardStatus()));
#endif
			return false;
		}

		TResources boatCost;

		shipyard->getBoatCost(boatCost);

		if(!cpsic->getResourceAmount().canAfford(reservedResources + boatCost))
		{
#if NK2AI_TRACE_LEVEL > 1
			logAi->trace("Can not build a boat. Not enough resources.");
#endif

			return false;
		}

		return true;
	}

	bool BuildBoatAction::canAct(const Nullkiller * aiNk, const AIPathNode * source) const
	{
		return canAct(aiNk, source->actor->hero, source->actor->armyCost);
	}

	bool BuildBoatAction::canAct(const Nullkiller * aiNk, const AIPathNodeInfo & source) const
	{
		TResources res;

		return canAct(aiNk, source.targetHero, res);
	}

	const CGObjectInstance * BuildBoatAction::targetObject() const
	{
		return dynamic_cast<const CGObjectInstance*>(shipyard);
	}

	const ChainActor * BuildBoatAction::getActor(const ChainActor * sourceActor) const
	{
		return sourceActor->resourceActor;
	}

	std::shared_ptr<SpecialAction> BuildBoatActionFactory::create(const Nullkiller * aiNk)
	{
		return std::make_shared<BuildBoatAction>(aiNk->cc.get(), dynamic_cast<const IShipyard * >(aiNk->cc->getObj(shipyard)));
	}

	void SummonBoatAction::execute(AIGateway * aiGw, const CGHeroInstance * hero) const
	{
		Goals::AdventureSpellCast(hero, usedSpell).accept(aiGw);
	}

	const ChainActor * SummonBoatAction::getActor(const ChainActor * sourceActor) const
	{
		return sourceActor->castActor;
	}

	void SummonBoatAction::applyOnDestination(
		const CGHeroInstance * hero,
		CDestinationNodeInfo & destination,
		const PathNodeInfo & source,
		AIPathNode * dstMode,
		const AIPathNode * srcNode) const
	{
		dstMode->manaCost = srcNode->manaCost + getManaCost(hero);
		dstMode->theNodeBefore = source.node;
	}

	std::string BuildBoatAction::toString() const
	{
		return "Build Boat at " + shipyard->getObject()->visitablePos().toString();
	}

	bool SummonBoatAction::canAct(const Nullkiller * aiNk, const AIPathNode * source) const
	{
		auto hero = source->actor->hero;

#ifdef VCMI_TRACE_PATHFINDER
		logAi->trace(
			"Hero %s has %d mana and needed %d and already spent %d",
			hero->name,
			hero->mana,
			getManaCost(hero),
			source->manaCost);
#endif

		return hero->mana >= source->manaCost + getManaCost(hero) && !aiNk->pathfinder->getStorage()->isSpellLevelBlockedAt(hero, usedSpell.toSpell(), source->coord);
	}

	std::string SummonBoatAction::toString() const
	{
		return "Summon Boat";
	}

	int32_t SummonBoatAction::getManaCost(const CGHeroInstance * hero) const
	{
		// FIXME: this should be hero->getSpellCost, however currently queries to bonus system are too slow
		return usedSpell.toSpell()->getCost(0);
	}
}

}
