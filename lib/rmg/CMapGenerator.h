/*
 * CMapGenerator.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "CMapGenOptions.h"
#include "ZonePlacementConfig.h"
#include "../LoadProgress.h"

#include <set>

class MetaString;
class CRmgTemplate;
class CMapGenOptions;
class JsonNode;
class RmgMap;
class CMap;
class Zone;
class CZonePlacer;
class IGameInfoCallback;
class RmgMapDumper;
struct ReservedGate;

using JsonVector = std::vector<JsonNode>;

/// The map generator creates a map randomly.
class DLL_LINKAGE CMapGenerator: public Load::Progress
{
public:
	struct Config
	{
		std::vector<CTreasureInfo> waterTreasure;
		int shipyardGuard;
		int mineExtraResources;
		int minGuardStrength;
		std::string defaultRoadType;
		std::string secondaryRoadType;
		int treasureValueLimit;
		std::vector<int> prisonExperience;
		std::vector<int> prisonValues;
		std::vector<int> scrollValues;
		int pandoraMultiplierGold;
		int pandoraMultiplierExperience;
		int pandoraMultiplierSpells;
		int pandoraSpellSchool;
		int pandoraSpell60;
		std::vector<int> pandoraCreatureValues;
		std::vector<int> questValues;
		std::vector<int> questRewardValues;
		int seerHutValue;
		bool singleThread;
		std::set<std::string> dumpStages;
		ZonePlacementConfig zonePlacement;
	};
	
	explicit CMapGenerator(CMapGenOptions& mapGenOptions, IGameInfoCallback * cb, int RandomSeed);
	~CMapGenerator(); // required due to std::unique_ptr
	
	const Config & getConfig() const;
	
	const CMapGenOptions& getMapGenOptions() const;
	
	std::unique_ptr<CMap> generate();

	void setSingleThread(bool value);
	void setDumpStages(std::set<std::string> stages);

	/// Next unused two-way monolith subtype. Thread-safe; called from the parallel connection-placement phase.
	int getNextMonlithIndex();

	/// Next unused one-way monolith subtype, usable for both the entrance and the exit. Thread-safe.
	int getNextOneWayMonolithIndex();

	/// True if a subterranean gate pair at the given tiles would keep every gate paired with its intended
	/// partner. For use while searching; the answer may go stale once another thread reserves.
	bool canReserveGatePair(const int3 & posA, const int3 & posB) const;

	/// Commit a subterranean gate pair at the given final map positions, false if it would break some
	/// pairing. Gates pair by nearest 2D distance (CGSubterraneanGate::postInit), so a pair must stay
	/// each other's nearest gate. Thread-safe; called from the parallel connection-placement phase.
	bool reserveGatePair(const int3 & posA, const int3 & posB);

	int getPrisonsRemaining() const;
	std::shared_ptr<CZonePlacer> getZonePlacer() const;
	const std::vector<ArtifactID> & getAllPossibleQuestArtifacts() const;
	const std::vector<HeroTypeID> getAllPossibleHeroes() const;
	void banQuestArt(const ArtifactID & id);
	void unbanQuestArt(const ArtifactID & id);
	Zone * getWaterZone(int level) const;
	void addWaterTreasuresInfo();

	int getRandomSeed() const;
	
private:
	/// Attaches VCMI_RMG_log.txt to the rmg logger for this generator and truncates the file.
	class RmgLogFileSession
	{
	public:
		RmgLogFileSession();
		~RmgLogFileSession();
		RmgLogFileSession(const RmgLogFileSession &) = delete;
		RmgLogFileSession & operator=(const RmgLogFileSession &) = delete;
	};
	RmgLogFileSession rmgLogSession;

	std::unique_ptr<vstd::RNG> rand;
	int randomSeed;
	CMapGenOptions& mapGenOptions;
	Config config;
	std::unique_ptr<RmgMap> map;
	std::unique_ptr<RmgMapDumper> mapDumper;
	std::shared_ptr<CZonePlacer> placer;

	std::vector<rmg::ZoneConnection> connectionsLeft;
	
	int monolithIndex;
	int oneWayMonolithIndex;
	std::mutex monolithIndexMutex;

	/// Next unused subtype that every listed object ID can use at this index. Increments the counter.
	static int nextUsableMonolithIndex(int & index, const std::vector<MapObjectID> & objectIds);

	// Placed subterranean gates, each with the squared 2D distance to its committed partner (see reserveGatePair)
	std::vector<ReservedGate> reservedGates;
	mutable std::mutex gateReservationMutex;
	/// Quest artifacts are drawn and returned by zones that are filled in parallel
	std::mutex questArtifactMutex;

	/// canReserveGatePair without taking the lock.
	bool canReserveGatePairLocked(const int3 & posA, const int3 & posB) const;

	std::vector<ArtifactID> questArtifacts;

	/// Generation methods
	void loadConfig();
	
	MetaString getMapDescription() const;

	void initPrisonsRemaining();
	void initQuestArtsRemaining();
	void addPlayerInfo();
	void addHeaderInfo();
	void genZones();
	void fillZones();
};
