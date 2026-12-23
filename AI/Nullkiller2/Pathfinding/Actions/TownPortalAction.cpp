/*
* TownPortalAction.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/

#include "StdInc.h"
#include "../../Goals/AdventureSpellCast.h"
#include "../../../../lib/mapObjects/MapObjects.h"
#include "TownPortalAction.h"
#include "../AINodeStorage.h"

namespace NK2AI
{

using namespace AIPathfinding;

void TownPortalAction::execute(AIGateway * aiGw, const CGHeroInstance * hero) const
{
	auto goal = Goals::AdventureSpellCast(hero, usedSpell);
	
	goal.town = target;
	goal.tile = target->visitablePos();

	goal.accept(aiGw);
}

std::string TownPortalAction::toString() const
{
	return "Town Portal to " + target->getNameTextID();
}

bool TownPortalAction::canTarget(const CGTownInstance * town, const CGHeroInstance * caster)
{
	const CGHeroInstance * visitor = town->getVisitingHero();
	if(!visitor || visitor == caster)
		return true;

	// AdventureSpellCast moves the visitor into the garrison of own town if the garrison is empty
	return town->tempOwner == caster->tempOwner && !town->getUpperArmy()->stacksCount();
}

bool TownPortalAction::canAct(const Nullkiller * aiNk, const AIPathNodeInfo & source) const
{
	return canTarget(target, source.targetHero);
}

}
