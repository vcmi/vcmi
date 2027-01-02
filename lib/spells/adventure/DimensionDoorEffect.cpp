/*
 * DimensionDoorEffect.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "DimensionDoorEffect.h"


#include "../../IGameSettings.h"
#include "../../callback/IGameInfoCallback.h"
#include "../../mapObjects/CGHeroInstance.h"
#include "../../mapping/TerrainTile.h"
#include "../../pathfinder/TurnInfo.h"
#include "../../networkPacks/PacksForClient.h"

DimensionDoorEffect::DimensionDoorEffect(const CSpell * s, const JsonNode & config)
	: AdventureSpellRangedEffect(config)
	, cursor(config["cursor"].String())
	, cursorGuarded(config["cursorGuarded"].String())
	, movementPointsRequired(config["movementPointsRequired"].Integer())
	, movementPointsTaken(config["movementPointsTaken"].Integer())
	, waterLandFailureTakesPoints(config["waterLandFailureTakesPoints"].Bool())
	, exposeFow(config["exposeFow"].Bool())
{
}

int DimensionDoorEffect::getMovementPointsRequired() const
{
	return movementPointsRequired;
}

int DimensionDoorEffect::getMovementPointsTaken() const
{
	return movementPointsTaken;
}

bool DimensionDoorEffect::doesWaterLandFailureTakePoints() const
{
	return waterLandFailureTakesPoints;
}

bool DimensionDoorEffect::doesExposeFogOfWar() const
{
	return exposeFow;
}

std::string DimensionDoorEffect::getCursorForTarget(const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const
{
	if(!cb->getSettings().getBoolean(EGameSettings::SPELLS_DIMENSION_DOOR_TRIGGERS_GUARDS))
		return cursor;

	// A hidden landing may be invalid or safe; only visible guarded landings need an attack cursor.
	if(!exposeFow && !cb->isVisibleFor(pos, caster->getCasterOwner()))
		return cursor;

	if(!cb->isTileGuardedUnchecked(pos))
		return cursor;

	return cursorGuarded;
}

bool DimensionDoorEffect::canBeCastImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster) const
{
	if(!caster->getHeroCaster())
		return false;

	if(caster->getHeroCaster()->movementPointsRemaining() <= movementPointsRequired)
	{
		problem.add(MetaString::createFromTextID("core.genrltxt.125"));
		return false;
	}

	return true;
}

bool DimensionDoorEffect::isValidTargetFrom(const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & source, const int3 & destination) const
{
	if(!AdventureSpellRangedEffect::isValidTargetFrom(cb, caster, source, destination))
		return false;

	const TerrainTile * dest = cb->getTileUnchecked(destination);
	const TerrainTile * curr = cb->getTileUnchecked(source);

	if(!dest)
		return false;

	if(!curr)
		return false;

	return canLandOn(*curr, *dest);
}

bool DimensionDoorEffect::canLandOn(const TerrainTile & source, const TerrainTile & destination) const
{
	return exposeFow ? destination.isClear(&source) : !destination.blocked();
}

bool DimensionDoorEffect::canHeroStandOn(const CGHeroInstance * hero, const TerrainTile & destination)
{
	if(!destination.isWater() || hero->inBoat())
		return true;

	const auto turnInfo = hero->getTurnInfo(0);
	return turnInfo->hasFlyingMovement() || turnInfo->hasWaterWalking();
}

bool DimensionDoorEffect::canBeCastAtImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const
{
	const auto * hero = caster->getHeroCaster();
	if(!hero)
		return false;

	if(!isValidTargetFrom(cb, caster, hero->getSightCenter(), pos))
		return false;

	// a hero without boat stands on water only on a coast-visitable object; a target of other terrain type than the source
	// is left to applyAdventureEffects, which fails the cast as configured by waterLandFailureTakesPoints;
	// not part of isValidTargetFrom, which AI also calls for path nodes the hero has not reached yet
	if(!cb->getTileUnchecked(hero->getSightCenter())->isWater())
		return true;

	return canHeroStandOn(hero, *cb->getTileUnchecked(pos));
}

ESpellCastResult DimensionDoorEffect::applyAdventureEffects(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	int3 casterPosition = parameters.caster->getHeroCaster()->getSightCenter();
	const TerrainTile * dest = env->getCb()->getTile(parameters.pos);
	const TerrainTile * curr = env->getCb()->getTile(casterPosition);

	if(!dest->isClear(curr))
	{
		InfoWindow iw;
		iw.player = parameters.caster->getCasterOwner();

		// tile is either blocked or not possible to move (e.g. water <-> land)
		if(waterLandFailureTakesPoints)
		{
			// SOD: DD to such "wrong" terrain results in mana and move points spending, but fails to move hero
			iw.text = MetaString::createFromTextID("core.genrltxt.70"); // Dimension Door failed!
			env->apply(iw);
			// no return - resources will be spent
		}
		else
		{
			// HotA: game will show error message without taking mana or move points, even when DD into terra incognita
			iw.text = MetaString::createFromTextID("vcmi.dimensionDoor.seaToLandError");
			env->apply(iw);
			return ESpellCastResult::CANCEL;
		}
	}

	SetMovePoints smp;
	smp.hid = ObjectInstanceID(parameters.caster->getCasterUnitId());
	if(movementPointsTaken < static_cast<int>(parameters.caster->getHeroCaster()->movementPointsRemaining()))
		smp.val = parameters.caster->getHeroCaster()->movementPointsRemaining() - movementPointsTaken;
	else
		smp.val = 0;
	env->apply(smp);

	return ESpellCastResult::OK;
}

void DimensionDoorEffect::endCast(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	int3 casterPosition = parameters.caster->getHeroCaster()->getSightCenter();
	const TerrainTile * dest = env->getCb()->getTile(parameters.pos);
	const TerrainTile * curr = env->getCb()->getTile(casterPosition);

	if(!dest->isClear(curr))
		return;

	// the cast is already paid for; target validation does not cover every movement rule, e.g. of simultaneous turns
	const auto * hero = parameters.caster->getHeroCaster();
	if(!env->moveHero(hero->id, hero->convertFromVisitablePos(parameters.pos), EMovementMode::DIMENSION_DOOR))
		logGlobal->error("Dimension Door of %s from %s to %s was cast, but the hero could not be moved", hero->getNameTextID(), casterPosition.toString(), parameters.pos.toString());
}
