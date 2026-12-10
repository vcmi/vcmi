/*
* DangerHitMapAnalyzer.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "../StdInc.h"
#include "DangerHitMapAnalyzer.h"

#include "../Engine/Nullkiller.h"
#include "../Engine/NullkillerSharedState.h"
#include "../pforeach.h"
#include "../../../lib/callback/GameRandomizer.h"
#include "../../../lib/logging/VisualLogger.h"

namespace NK2AI
{

const HitMapInfo HitMapInfo::NoThreat;

void logHitmap(PlayerColor playerID, DangerHitMapAnalyzer & data, const CCallback & cc)
{
#if NK2AI_TRACE_LEVEL >= 1
	logVisual->updateWithLock(
		playerID.toString() + ".danger.max",
		[&data, &cc](IVisualLogBuilder & b)
		{
			foreach_visible_tile_pos(
				cc,
				[&b, &data](const int3 & pos)
				{
					auto & threat = data.getTileThreat(pos).maximumDanger;
					b.addText(pos, std::to_string(threat.danger));

					if(threat.heroPtr.isVerified())
					{
						b.addText(pos, std::to_string(threat.turn));
						b.addText(pos, threat.heroPtr->getNameTranslated());
					}
				}
			);
		}
	);

	logVisual->updateWithLock(
		playerID.toString() + ".danger.fast",
		[&data, &cc](IVisualLogBuilder & b)
		{
			foreach_visible_tile_pos(
				cc,
				[&b, &data](const int3 & pos)
				{
					auto & threat = data.getTileThreat(pos).fastestDanger;
					b.addText(pos, std::to_string(threat.danger));

					if(threat.heroPtr.isVerified())
					{
						b.addText(pos, std::to_string(threat.turn));
						b.addText(pos, threat.heroPtr->getNameTranslated());
					}
				}
			);
		}
	);
#endif
}

static void updateThreat(HitMapNode & node, const HitMapInfo & newThreat)
{
	if(newThreat.value() > node.maximumDanger.value())
		node.maximumDanger = newThreat;

	if(newThreat.turn < node.fastestDanger.turn
		|| (newThreat.turn == node.fastestDanger.turn && node.fastestDanger.danger < newThreat.danger))
	{
		node.fastestDanger = newThreat;
	}
}

DangerHitMapAnalyzer::~DangerHitMapAnalyzer()
{
	// an analyzer allocated later at the same address would match the owner and read stale threats
	if(aiNk->sharedState && sharedHitMap().owner == this)
		sharedHitMap().owner = nullptr;
}

HitMap & DangerHitMapAnalyzer::sharedHitMap() const
{
	return aiNk->sharedState->hitMap;
}

bool DangerHitMapAnalyzer::isHitMapUpToDate() const
{
	return hitMapUpToDate && sharedHitMap().owner == this;
}

static void resizeTileArray(auto & array, const int3 & mapSize)
{
	if(array.shape()[0] != mapSize.x || array.shape()[1] != mapSize.y || array.shape()[2] != mapSize.z)
		array.resize(boost::extents[mapSize.x][mapSize.y][mapSize.z]);
}

static bool containsTile(const auto & array, const int3 & tile)
{
	return tile.x >= 0 && tile.y >= 0 && tile.z >= 0
		&& tile.x < static_cast<int>(array.shape()[0])
		&& tile.y < static_cast<int>(array.shape()[1])
		&& tile.z < static_cast<int>(array.shape()[2]);
}

void DangerHitMapAnalyzer::updateHitMap()
{
	if(isHitMapUpToDate())
		return;

	logAi->trace("Update danger hitmap");

	hitMapUpToDate = true;
	auto start = std::chrono::high_resolution_clock::now();

	auto cc = aiNk->cc.get();
	auto mapSize = aiNk->cc->getMapSize();
	auto & hitMap = sharedHitMap().nodes;

	// threats of another player may be on any tile, while our own are only renewed on visible ones below
	if(sharedHitMap().owner != this)
	{
		resizeTileArray(hitMap, mapSize);
		for(auto * node = hitMap.data(); node != hitMap.data() + hitMap.num_elements(); ++node)
			node->reset();
		sharedHitMap().owner = this;
	}

	enemyHeroAccessibleObjects.clear();
	townThreats.clear();
	approachingThreats.clear();

	std::map<PlayerColor, HeroMap<HeroRole>> heroes;

	for(const ObjectInstanceID objId : aiNk->memory->visitableObjs)
	{
		const CGObjectInstance * obj = cc->getObjInstance(objId);
		if(!obj)
			continue;

		if(obj->ID == Obj::HERO)
		{
			auto hero = dynamic_cast<const CGHeroInstance *>(obj);

			heroes[hero->tempOwner][hero] = HeroRole::MAIN;
		}
		if(obj->ID == Obj::TOWN)
		{
			auto town = dynamic_cast<const CGTownInstance *>(obj);

			if(town->getGarrisonHero())
				heroes[town->getGarrisonHero()->tempOwner][town->getGarrisonHero()] = HeroRole::MAIN;
		}
	}

	auto ourTowns = cc->getTownsInfo();

	for(auto town : ourTowns)
	{
		townThreats[town->id]; // insert empty list
	}

	// keys are inserted before the parallel scan, which only updates their values
	for(const auto & [player, playerHeroes] : heroes)
	{
		if(player.isValidPlayer() && aiNk->cc->getPlayerRelations(aiNk->playerID, player) == PlayerRelations::ENEMIES)
		{
			for(const auto & hero : playerHeroes)
				approachingThreats[hero.first->visitablePos()];
		}
	}

	foreach_visible_tile_pos(*aiNk->cc, [&](const int3 & pos){
		hitMap[pos.x][pos.y][pos.z].reset();
	});

	for(auto pair : heroes)
	{
		if(!pair.first.isValidPlayer())
			continue;

		if(aiNk->cc->getPlayerRelations(aiNk->playerID, pair.first) != PlayerRelations::ENEMIES)
			continue;

		PathfinderSettings ps;

		ps.scoutTurnDistanceLimit = ps.mainTurnDistanceLimit = aiNk->settings->getThreatTurnDistanceLimit();
		ps.useHeroChain = false;

		aiNk->pathfinder->updatePaths(pair.second, ps);

		aiNk->makingTurnInterruption.interruptionPoint();

		pforeachTileReach(mapSize, aiNk, [&](const int3 & pos, const std::vector<AITileReach> & reaches)
		{
			for(const AITileReach & reach : reaches)
			{
				const CGHeroInstance * hero = reach.actor->hero;
				const uint64_t heroStrength = normalizeHeroStrength(hero->getHeroStrength()) * getHeroArmyStrengthWithCommander(hero, reach.actor->creatureSet);
				auto & node = hitMap[pos.x][pos.y][pos.z];

				HitMapInfo newThreat;

				newThreat.heroPtr = HeroPtr(hero, aiNk->cc.get());
				newThreat.turn = reach.turns;
				newThreat.threat = heroStrength * (1 - reach.cost / 2.0);
				// TODO: Mircea: Why is this danger calculated so differently than FuzzyHelper::evaluateDanger?
				// shouldn't it use the path danger instead of hero strength?
				newThreat.danger = heroStrength;
#if NK2AI_TRACE_LEVEL >= 1
				auto danger2 = aiNk->dangerEvaluator->evaluateDanger(pos, hero);
				logAi->trace("Danger comparison for (%d %d %d) %s is %f vs %f",
					pos.x, pos.y, pos.z, hero->getNameTranslated(), newThreat.danger, danger2);
#endif
				updateThreat(node, newThreat);

				if(hero->visitablePos() != pos)
				{
					if(auto approaching = approachingThreats.find(pos); approaching != approachingThreats.end())
						updateThreat(approaching->second, newThreat);
				}

				auto objects = cc->getVisitableObjs(pos);

				for(auto obj : objects)
				{
					if(obj->ID == Obj::TOWN && obj->getOwner() == aiNk->playerID)
					{
						auto & threats = townThreats[obj->id];
						auto threat = std::find_if(threats.begin(), threats.end(), [&](const HitMapInfo & i) -> bool
							{
								return i.heroPtr.idOrNone() == hero->id;
							});

						if(threat == threats.end())
						{
							threats.emplace_back();
							threat = std::prev(threats.end(), 1);
						}

						if(newThreat.value() > threat->value())
						{
							*threat = newThreat;
						}

						if(newThreat.turn == 0)
						{
							if(cc->getPlayerRelations(obj->tempOwner, aiNk->playerID) != PlayerRelations::ENEMIES)
								enemyHeroAccessibleObjects.emplace_back(hero, obj);
						}
					}
				}
			}
		});
	}

	logAi->trace("Danger hit map updated in %ld", timeElapsed(start));

	logHitmap(aiNk->playerID, *this, *aiNk->cc);
}

void DangerHitMapAnalyzer::calculateTileOwners()
{
	if(tileOwnersUpToDate) return;

	tileOwnersUpToDate = true;

	auto * cc = aiNk->cc.get();
	auto mapSize = aiNk->cc->getMapSize();

	resizeTileArray(closestTowns, mapSize);

	std::vector<std::unique_ptr<CGHeroInstance>> temporaryHeroes;
	HeroMap<const CGTownInstance *> heroTownMap;
	HeroMap<HeroRole> townHeroes;

	auto addTownHero = [&](const CGTownInstance * town)
	{
			auto *townHero = temporaryHeroes.emplace_back(std::make_unique<CGHeroInstance>(town->cb)).get();
			GameRandomizer randomizer(*town->cb);
			auto visitablePos = town->visitablePos();
			
			townHero->id = town->id;
			townHero->setOwner(aiNk->playerID); // lets avoid having multiple colors
			townHero->initHero(randomizer, static_cast<HeroTypeID>(0), true);
			townHero->pos = townHero->convertFromVisitablePos(visitablePos);
			townHero->initObj(randomizer);
			
			heroTownMap[townHero] = town;
			townHeroes[townHero] = HeroRole::MAIN;
	};

	for(const ObjectInstanceID objId : aiNk->memory->visitableObjs)
	{
		const CGObjectInstance * obj = cc->getObjInstance(objId);
		// own towns are added from getTownsInfo() below
		if(obj && obj->ID == Obj::TOWN && obj->getOwner() != aiNk->playerID)
			addTownHero(dynamic_cast<const CGTownInstance *>(obj));
	}

	for(const auto *town : cc->getTownsInfo())
	{
		addTownHero(town);
	}

	PathfinderSettings ps;
	ps.mainTurnDistanceLimit = ps.scoutTurnDistanceLimit = aiNk->settings->getMainHeroTurnDistanceLimit();

	aiNk->pathfinder->updatePaths(townHeroes, ps);

	pforeachTileReach(mapSize, aiNk, [&](const int3 & pos, const std::vector<AITileReach> & reaches)
		{
			float ourDistance = std::numeric_limits<float>::max();
			float enemyDistance = std::numeric_limits<float>::max();
			const CGTownInstance * enemyTown = nullptr;
			const CGTownInstance * ourTown = nullptr;

			for(const AITileReach & reach : reaches)
			{
				const auto *town = heroTownMap.at(reach.actor->hero);

				if(town->getOwner() == aiNk->playerID)
				{
					if(ourDistance > reach.cost)
					{
						ourDistance = reach.cost;
						ourTown = town;
					}
				}
				else
				{
					if(enemyDistance > reach.cost)
					{
						enemyDistance = reach.cost;
						enemyTown = town;
					}
				}
			}

			if(vstd::isAlmostEqual(ourDistance, enemyDistance))
			{
				closestTowns[pos.x][pos.y][pos.z] = nullptr;
			}
			else if(!enemyTown || ourDistance < enemyDistance)
			{
				closestTowns[pos.x][pos.y][pos.z] = ourTown;
			}
			else
			{
				closestTowns[pos.x][pos.y][pos.z] = enemyTown;
			}
		});
}

const std::vector<HitMapInfo> & DangerHitMapAnalyzer::getTownThreats(const CGTownInstance * town) const
{
	static const std::vector<HitMapInfo> empty = {};

	auto result = townThreats.find(town->id);

	return result == townThreats.end() ? empty : result->second;
}

PlayerColor DangerHitMapAnalyzer::getTileOwner(const int3 & tile) const
{
	const auto *town = getClosestTown(tile);

	return town ? town->getOwner() : PlayerColor::NEUTRAL;
}

const CGTownInstance * DangerHitMapAnalyzer::getClosestTown(const int3 & tile) const
{
	if(!containsTile(closestTowns, tile))
		throw std::out_of_range("Tile owners have no tile " + tile.toString());

	return closestTowns[tile.x][tile.y][tile.z];
}

uint64_t DangerHitMapAnalyzer::enemyCanKillOurHeroesAlongThePath(const AIPath & path) const
{
	int3 tile = path.targetTile();
	int turn = path.turn();

	const auto& info = getTileThreat(tile);
	
	return (info.fastestDanger.turn <= turn && !isSafeToVisit(path.targetHero, path.heroArmy, info.fastestDanger.danger, aiNk->settings->getSafeAttackRatio()))
		|| (info.maximumDanger.turn <= turn && !isSafeToVisit(path.targetHero, path.heroArmy, info.maximumDanger.danger, aiNk->settings->getSafeAttackRatio()));
}

const HitMapNode & DangerHitMapAnalyzer::getObjectThreat(const CGObjectInstance * obj) const
{
	auto tile = obj->visitablePos();
	return getTileThreat(tile);
}

const HitMapNode & DangerHitMapAnalyzer::getApproachingThreat(const int3 & tile) const
{
	const auto approaching = approachingThreats.find(tile);
	return approaching != approachingThreats.end() ? approaching->second : getTileThreat(tile);
}

const HitMapNode & DangerHitMapAnalyzer::getTileThreat(const int3 & tile) const
{
	const auto & hitMap = sharedHitMap().nodes;

	if(sharedHitMap().owner != this)
		throw std::logic_error("Danger hit map of player " + aiNk->playerID.toString() + " is read after it was recomputed for another player");

	if(!containsTile(hitMap, tile))
		throw std::out_of_range("Danger hit map has no tile " + tile.toString());

	return hitMap[tile.x][tile.y][tile.z];
}

std::set<const CGObjectInstance *> DangerHitMapAnalyzer::getOneTurnAccessibleObjects(const CGHeroInstance * enemy) const
{
	std::set<const CGObjectInstance *> result;

	for(const auto & obj : enemyHeroAccessibleObjects)
	{
		if(obj.hero == enemy)
			result.insert(obj.obj);
	}

	return result;
}

}
