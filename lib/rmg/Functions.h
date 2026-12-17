/*
 * Functions.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "Zone.h"
#include <boost/heap/priority_queue.hpp> //A*
#include <map>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class RmgMap;
class ObjectManager;
class ObjectTemplate;
class CMapGenerator;
class CCreature;
struct ObjectInfo;
class CGObjectInstance;

class rmgException : public std::exception
{
	std::string msg;
public:
	explicit rmgException(const std::string& _Message) : msg(_Message)
	{
	}

	const char *what() const noexcept override
	{
		return msg.c_str();
	}
};

void replaceWithCurvedPath(rmg::Path & path, Zone & zone, const int3 & src, bool onlyStraight = true);
rmg::BezierCurve chooseCurve(const Zone & zone, const int3 & src, const rmg::DistanceMap & borderDistance, vstd::RNG & rng);

/// `roads` with dead-end spurs stripped; tiles in `keep` are never removed
rmg::Area pruneRoadDeadEnds(const rmg::Area & roads, const rmg::Tileset & keep);

/// `roads` without 2x2 squares, which are drawn as small rings. Each square loses one tile that is not
/// in `keep` and whose removal keeps the network connected, preferring the one that leaves a diagonal road.
rmg::Area removeRoadSquares(const rmg::Area & roads, const rmg::Tileset & keep);

rmg::Tileset collectDistantTiles(const Zone & zone, int distance);

int chooseRandomAppearance(vstd::RNG & generator, si32 ObjID, TerrainId terrain);

/// Multiplier for the value of a dwelling of given faction, increases with the number of zones of that faction
float getNativeDwellingValueModifier(RmgMap & map, FactionID faction);

/// Value of a dwelling producing given creature, placed in a zone of its own faction, as in SoD
ui32 getNativeDwellingValue(RmgMap & map, const CCreature * creature);

struct DwellingCandidate
{
	CompoundMapObjectID id;
	const CCreature * creature; // first produced creature: decides faction and level
};

/// The dwelling `id` names: a CREATURE_GENERATOR1 or CREATURE_GENERATOR4 subobject with a DwellingInstanceConstructor
/// and its first produced creature; nullopt for any other object, a type-level id (secondaryID -1) or a dwelling without creatures
std::optional<DwellingCandidate> findDwelling(const CompoundMapObjectID & id);

/// Whether a template entry for `id` takes effect in a zone of `zoneFaction`:
/// false only for a dwelling (findDwelling) whose creature's faction is not `zoneFaction`
bool appliesToZoneFaction(const CompoundMapObjectID & id, FactionID zoneFaction);

/// Every dwelling whose first produced creature has `faction` and which has a template for `terrain`; the native dwelling pool of a zone
std::vector<DwellingCandidate> factionDwellings(FactionID faction, TerrainId terrain);
/// Dwellings a level entry may become: factionDwellings() limited to creatures of `level`,
/// without bannedForRandomDwelling dwellings, one dwelling per creature
std::vector<DwellingCandidate> dwellingCandidates(FactionID faction, int level, TerrainId terrain, vstd::RNG & rand);
/// RMG value of a dwelling: its rmg value or AI value x growth, times the native-zone modifier of its faction
ui32 dwellingValue(RmgMap & map, const DwellingCandidate & dwelling);

/// Levels that get their own water zone, ascending
std::vector<int> waterZoneLevels(EWaterContent::EWaterContent water,
	const std::vector<MapLayerId> & levelLayers, const std::set<int> & landZoneLevels);

/// A creature allowed to guard in a zone, with the guard strengths it stands for (exclusive bounds)
struct GuardCandidate
{
	CreatureID id;
	si32 aiValue;
	si32 minStrength; // aiValue * (advMapAmountMin + advMapAmountMax) / 2
	si32 maxStrength; // aiValue * 100
};

/// Guard creature for a strength that no candidate's window contains: the candidate whose window lies
/// nearest to the strength, the first one in order on a tie, Peasant if there are no candidates
CreatureID chooseFallbackGuard(si32 strength, const std::vector<GuardCandidate> & candidates);

/// True when `faction` is a real faction with a town object; false for NONE, RANDOM and town-less factions such as neutral
bool factionHasTown(FactionID faction);

/// Faction for a town whose hint chose `hinted`: `hinted` when it is a faction with a town object, otherwise a
/// random faction from `allowed` that has one, or from the library's default town factions when `allowed` has none
FactionID townFactionOrRandom(FactionID hinted, const std::set<FactionID> & allowed, vstd::RNG & rand);

/// Zones in the order their main town faction must be resolved: every zone named by a zone's first town hint comes
/// before that zone, ties by lower zone id. Only the hint's active field counts (likeZone, else notLikeZone, else
/// relatedToZoneTerrain); a first hint naming its own zone and hints of later towns add no edge.
/// Throws rmgException naming the zones on a cycle.
std::vector<TRmgTemplateZoneId> orderZonesByFirstTownHint(const std::map<TRmgTemplateZoneId, std::vector<rmg::ZoneOptions::CTownHints>> & townHints);

/// Stack size of a guard of given strength, never below 1
si32 guardStackSize(si32 strength, si32 aiValue);

/// Whether candidate can be added to an existing treasure pile
bool canJoinTreasurePile(const ObjectInfo & candidate, const std::vector<ObjectInfo *> & pile);

/// Whether every tile of footprint is at least minDistance (squared tile distance, as in the RMG distance map) away from placed
bool footprintKeepsDistance(const rmg::Area & footprint, const rmg::Area & placed, float minDistance);

/// Minimal distance (squared tile distance, as in the RMG distance map) between treasure piles of a tier with
/// given `tierMin` value. `cumulativeDensity` sums the densities of this tier and all more valuable ones;
/// objects placed in the zone before treasures add as much density as the same number of treasure piles.
float treasureMinDistance(ui32 tierMin, int cumulativeDensity, size_t preplacedObjects, size_t zoneArea);

/// Spell scroll map object holding `spell`.
std::shared_ptr<CGObjectInstance> createSpellScroll(RmgMap & map, SpellID spell);

/// The tile where IBoatGenerator::bestLocation() will put the boat:
/// the first origin + offset, in offsets order, that isWater accepts; int3(-1,-1,-1) if none.
DLL_LINKAGE int3 predictBoatTile(const std::vector<int3> & offsets, const int3 & origin, const std::function<bool(const int3 &)> & isWater);

/// A placed subterranean gate with the squared 2D distance to the gate it was paired with
struct ReservedGate
{
	int3 pos;
	int pairingDistanceSqr;
};

/// True if gates at posA and posB, paired with each other, would make some gate's nearest other-level gate a stranger.
/// Ties count as conflicts, since in-game pairing breaks them by position order rather than by intent.
DLL_LINKAGE bool gatePairConflicts(const std::vector<ReservedGate> & reserved, const int3 & posA, const int3 & posB);
