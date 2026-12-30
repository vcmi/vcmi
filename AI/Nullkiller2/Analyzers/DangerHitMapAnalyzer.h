/*
* DangerHitMapAnalyzer.h, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#pragma once

#include "../AIUtility.h"
#include "../Pathfinding/AIPathfinder.h"

namespace NK2AI
{

struct AIPath;

struct HitMapInfo
{
	static const HitMapInfo NoThreat;

	uint64_t danger = 0;
	uint8_t turn = PathfinderSettings::MaxTurnDistanceLimit;
	float threat = 0.f;
	HeroPtr heroPtr = HeroPtr(nullptr, nullptr);

	double value() const
	{
		return danger / std::sqrt(turn / 3.0f + 1);
	}
};

struct HitMapNode
{
	// threat = path.getHeroStrength() * (1 - path.movementCost() / 2.0); danger = path.getHeroStrength()
	HitMapInfo maximumDanger = HitMapInfo::NoThreat;
	// threat = path.getHeroStrength() * (1 - path.movementCost() / 2.0); danger = path.getHeroStrength()
	HitMapInfo fastestDanger = HitMapInfo::NoThreat;
};

/// Threats on every tile as seen by one AI player. One instance is shared by all players, see NullkillerSharedState
struct HitMap
{
	boost::multi_array<HitMapNode, 3> nodes; ///< [w][h][level]
	uint32_t generation = 1; ///< increased whenever threats are computed for any player
};

struct EnemyHeroAccessibleObject
{
	const CGHeroInstance * hero;
	const CGObjectInstance * obj;

	EnemyHeroAccessibleObject(const CGHeroInstance * hero, const CGObjectInstance * obj)
		:hero(hero), obj(obj)
	{
	}
};

class DangerHitMapAnalyzer
{
private:
	/// Town that is closest to each tile, [w][h][level]
	boost::multi_array<const CGTownInstance *, 3> closestTowns;
	tbb::concurrent_vector<EnemyHeroAccessibleObject> enemyHeroAccessibleObjects;
	uint32_t hitMapGeneration = 0; ///< generation of the shared hit map that was computed for this player
	bool hitMapUpToDate = false;
	bool tileOwnersUpToDate = false;
	const Nullkiller * aiNk;
	std::map<ObjectInstanceID, std::vector<HitMapInfo>> townThreats;
	std::map<int3, HitMapNode> approachingThreats; ///< threats of other heroes to tiles that enemy heroes stand on

	HitMap & sharedHitMap() const;

public:
	DangerHitMapAnalyzer(const Nullkiller * aiNk) :aiNk(aiNk) {}

	void updateHitMap();
	void calculateTileOwners();
	uint64_t enemyCanKillOurHeroesAlongThePath(const AIPath & path) const;
	const HitMapNode & getObjectThreat(const CGObjectInstance * obj) const;
	const HitMapNode & getTileThreat(const int3 & tile) const;
	/// Threat of heroes that do not stand on the tile, e.g. not of the defenders of a town or of a hero on it
	const HitMapNode & getApproachingThreat(const int3 & tile) const;
	std::set<const CGObjectInstance *> getOneTurnAccessibleObjects(const CGHeroInstance * enemy) const;
	void resetHitmap() {hitMapUpToDate = false;}
	/// False also when the shared hit map was recomputed for another AI player since the last update
	bool isHitMapUpToDate() const;
	void resetTileOwners() { tileOwnersUpToDate = false; }
	bool isTileOwnersUpToDate() const { return tileOwnersUpToDate; }
	PlayerColor getTileOwner(const int3 & tile) const;
	const CGTownInstance * getClosestTown(const int3 & tile) const;
	const std::vector<HitMapInfo> & getTownThreats(const CGTownInstance * town) const;
};

}
