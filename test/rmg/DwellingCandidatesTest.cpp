/*
 * DwellingCandidatesTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/CCreatureHandler.h"
#include "../../lib/CRandomGenerator.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/constants/EntityIdentifiers.h"
#include "../../lib/entities/faction/CTownHandler.h"
#include "../../lib/mapObjectConstructors/AObjectTypeHandler.h"
#include "../../lib/mapObjectConstructors/CObjectClassesHandler.h"
#include "../../lib/modding/IdentifierStorage.h"
#include "../../lib/rmg/Functions.h"

#include <set>
#include <string>
#include <vector>

namespace test
{
using namespace ::testing;

class DwellingCandidatesTest : public Test
{
protected:
	static std::string subtypeName(const DwellingCandidate & dwelling)
	{
		return LIBRARY->objtypeh->getHandlerFor(dwelling.id).getSubTypeName();
	}

	static std::vector<std::string> subtypeNames(const std::vector<DwellingCandidate> & dwellings)
	{
		std::vector<std::string> names;
		names.reserve(dwellings.size());
		for(const auto & dwelling : dwellings)
			names.push_back(subtypeName(dwelling));
		return names;
	}

	static bool containsSubtype(const std::vector<DwellingCandidate> & dwellings, const std::string & name)
	{
		for(const auto & dwelling : dwellings)
		{
			if(subtypeName(dwelling) == name)
				return true;
		}
		return false;
	}

	static CompoundMapObjectID objectId(const std::string & type, const std::string & subtype)
	{
		const auto & handler = LIBRARY->objtypeh->getHandlerFor(*LIBRARY->identifiers(), "core", type, subtype);
		return CompoundMapObjectID(handler.getIndex(), handler.getSubIndex());
	}
};

TEST_F(DwellingCandidatesTest, NeutralLevel10HasThreeDragonDwellings)
{
	/*
	 * Asserts: the native scan on grass keeps the three core dragon dwellings of creature
	 * level 10, and a level entry picks exactly those three.
	 * Pass: frozenCliffs, crystalCavern and sulfurousLair.
	 * Fail: a dragon dwelling is missing, an extra dwelling appears, or the list is empty.
	 */

	CRandomGenerator rng(1);
	const auto terrain = TerrainId(ETerrainId::GRASS);
	EXPECT_THAT(subtypeNames(dwellingCandidates(FactionID::NEUTRAL, 10, terrain, rng)),
		UnorderedElementsAre("frozenCliffs", "crystalCavern", "sulfurousLair"));
}

TEST_F(DwellingCandidatesTest, NeutralLevel7And9AreEmpty)
{
	/*
	 * Asserts: core data has no neutral creature of level 7 or 9, so a level entry of
	 * those levels has no candidate.
	 * Pass: both lists are empty.
	 * Fail: a dwelling is returned for a level that has no matching creature.
	 */

	CRandomGenerator rng(1);
	const auto terrain = TerrainId(ETerrainId::GRASS);
	EXPECT_THAT(dwellingCandidates(FactionID::NEUTRAL, 7, terrain, rng), IsEmpty());
	EXPECT_THAT(dwellingCandidates(FactionID::NEUTRAL, 9, terrain, rng), IsEmpty());
}

TEST_F(DwellingCandidatesTest, NeutralLevel1HasHovelAndThatchedHut)
{
	/*
	 * Asserts: peasant and halfling are different creatures, so both of their dwellings
	 * remain as candidates.
	 * Pass: hovel and thatchedHut.
	 * Fail: one is dropped as a duplicate, or a third dwelling appears.
	 */

	CRandomGenerator rng(1);
	const auto terrain = TerrainId(ETerrainId::GRASS);
	EXPECT_THAT(subtypeNames(dwellingCandidates(FactionID::NEUTRAL, 1, terrain, rng)),
		UnorderedElementsAre("hovel", "thatchedHut"));
}

TEST_F(DwellingCandidatesTest, ConfluxLevel2IsAltarOfAirAndScanKeepsElementalConflux)
{
	/*
	 * Asserts: elementalConflux is banned for a level entry and the ROE elemental
	 * subIDs are skipped, so conflux level 2 has only altarOfAir; the native scan still
	 * contains elementalConflux.
	 * Pass: dwellingCandidates is altarOfAir only; factionDwellings contains elementalConflux.
	 * Fail: elementalConflux is a candidate, altarOfAir is missing, or the scan drops it.
	 */

	CRandomGenerator rng(1);
	const auto terrain = TerrainId(ETerrainId::GRASS);
	EXPECT_THAT(subtypeNames(dwellingCandidates(FactionID::CONFLUX, 2, terrain, rng)),
		UnorderedElementsAre("altarOfAir"));
	EXPECT_TRUE(containsSubtype(factionDwellings(FactionID::CONFLUX, terrain), "elementalConflux"));
}

TEST_F(DwellingCandidatesTest, RampartLevel6DropsBannedUnicornGladeBig)
{
	/*
	 * Asserts: unicornGladeBig is banned for a level entry, so rampart level 6 has only
	 * unicornGlade, while the native scan still contains both.
	 * Pass: dwellingCandidates is unicornGlade only; factionDwellings has both names.
	 * Fail: the big glade is a candidate, or the scan drops either dwelling.
	 */

	CRandomGenerator rng(1);
	const auto terrain = TerrainId(ETerrainId::GRASS);
	EXPECT_THAT(subtypeNames(dwellingCandidates(FactionID::RAMPART, 6, terrain, rng)),
		UnorderedElementsAre("unicornGlade"));
	const auto natives = factionDwellings(FactionID::RAMPART, terrain);
	EXPECT_TRUE(containsSubtype(natives, "unicornGlade"));
	EXPECT_TRUE(containsSubtype(natives, "unicornGladeBig"));
}

TEST_F(DwellingCandidatesTest, CandidatesAreUniqueCreaturesFromTheNativeScan)
{
	/*
	 * Asserts: for every core faction and creature level, no two candidates share a
	 * creature, and every candidate is in factionDwellings of that faction.
	 * Pass: each candidate's creature appears once, and its id is in the scan.
	 * Fail: two dwellings of the same creature both remain, or a candidate is not in the scan.
	 */

	const auto terrain = TerrainId(ETerrainId::GRASS);
	for(const auto faction : LIBRARY->townh->getAllowedFactions(false))
	{
		const auto natives = factionDwellings(faction, terrain);
		std::set<CompoundMapObjectID> nativeIds;
		for(const auto & dwelling : natives)
			nativeIds.insert(dwelling.id);

		for(int level = 1; level <= 20; ++level)
		{
			CRandomGenerator rng(1);
			const auto candidates = dwellingCandidates(faction, level, terrain, rng);
			std::set<const CCreature *> creatures;
			for(const auto & candidate : candidates)
			{
				EXPECT_TRUE(creatures.insert(candidate.creature).second)
					<< "faction " << FactionID::encode(faction.getNum()) << " level " << level;
				EXPECT_TRUE(nativeIds.count(candidate.id))
					<< subtypeName(candidate) << " faction " << FactionID::encode(faction.getNum())
					<< " level " << level;
			}
		}
	}
}

TEST_F(DwellingCandidatesTest, CastleLevel7IsPortalOfGlory)
{
	/*
	 * Asserts: Castle's only level-7 dwelling is the angel dwelling.
	 * Pass: portalOfGlory only.
	 * Fail: an extra dwelling appears, or the angel dwelling is missing.
	 */

	CRandomGenerator rng(1);
	EXPECT_THAT(subtypeNames(dwellingCandidates(FactionID::CASTLE, 7, TerrainId(ETerrainId::GRASS), rng)),
		UnorderedElementsAre("portalOfGlory"));
}

TEST_F(DwellingCandidatesTest, WaterTerrainHasNoDwellings)
{
	/*
	 * Asserts: dwellings have no water templates, so both the native scan and a
	 * level entry are empty on water.
	 * Pass: both lists are empty.
	 * Fail: a dwelling is returned for water terrain.
	 */

	CRandomGenerator rng(1);
	const auto terrain = TerrainId(ETerrainId::WATER);
	EXPECT_THAT(factionDwellings(FactionID::NEUTRAL, terrain), IsEmpty());
	EXPECT_THAT(dwellingCandidates(FactionID::NEUTRAL, 10, terrain, rng), IsEmpty());
}

TEST_F(DwellingCandidatesTest, FindDwellingPortalOfGloryIsCastleAngels)
{
	/*
	 * Asserts: portalOfGlory is the Castle angel dwelling.
	 * Pass: findDwelling returns a candidate whose creature is angel of faction castle.
	 * Fail: nullopt, or a different creature or faction.
	 */

	const auto id = objectId("creatureGeneratorCommon", "portalOfGlory");
	const auto dwelling = findDwelling(id);
	ASSERT_TRUE(dwelling.has_value());
	EXPECT_EQ(dwelling->id, id);
	EXPECT_EQ(dwelling->creature->getJsonKey(), "core:angel");
	EXPECT_EQ(dwelling->creature->getFactionID(), FactionID::CASTLE);
}

TEST_F(DwellingCandidatesTest, FindDwellingHydraPondIsFortressHydras)
{
	/*
	 * Asserts: hydraPond is the Fortress hydra dwelling.
	 * Pass: findDwelling returns a candidate whose creature is hydra of faction fortress.
	 * Fail: nullopt, or a different creature or faction.
	 */

	const auto id = objectId("creatureGeneratorCommon", "hydraPond");
	const auto dwelling = findDwelling(id);
	ASSERT_TRUE(dwelling.has_value());
	EXPECT_EQ(dwelling->id, id);
	EXPECT_EQ(dwelling->creature->getJsonKey(), "core:hydra");
	EXPECT_EQ(dwelling->creature->getFactionID(), FactionID::FORTRESS);
}

TEST_F(DwellingCandidatesTest, FindDwellingFrozenCliffsIsNeutralAzureDragons)
{
	/*
	 * Asserts: frozenCliffs is the neutral azure dragon dwelling.
	 * Pass: findDwelling returns a candidate whose creature is azureDragon of faction neutral.
	 * Fail: nullopt, or a different creature or faction.
	 */

	const auto id = objectId("creatureGeneratorCommon", "frozenCliffs");
	const auto dwelling = findDwelling(id);
	ASSERT_TRUE(dwelling.has_value());
	EXPECT_EQ(dwelling->id, id);
	EXPECT_EQ(dwelling->creature->getJsonKey(), "core:azureDragon");
	EXPECT_EQ(dwelling->creature->getFactionID(), FactionID::NEUTRAL);
}

TEST_F(DwellingCandidatesTest, FindDwellingIsNulloptForNonDwellingAndTypeLevel)
{
	/*
	 * Asserts: a cartographer subtype is not a dwelling, and a type-level creature
	 * generator id (secondary -1) is not a concrete dwelling.
	 * Pass: findDwelling is nullopt for both.
	 * Fail: either id is treated as a dwelling.
	 */

	EXPECT_FALSE(findDwelling(objectId("cartographer", "cartographerLand")).has_value());
	EXPECT_FALSE(findDwelling(CompoundMapObjectID(Obj::CREATURE_GENERATOR1, -1)).has_value());
}

TEST_F(DwellingCandidatesTest, AppliesToZoneFactionForDwellingsAndOthers)
{
	/*
	 * Asserts: a concrete dwelling applies only in zones of its creature's faction;
	 * a non-dwelling and a type-level dwelling id apply in every zone.
	 * Pass: portalOfGlory true for castle and false for fortress and neutral;
	 * frozenCliffs true for neutral and false for castle; cartographer and the
	 * type-level creature generator id true for castle, fortress and neutral.
	 * Fail: a dwelling applies in a foreign zone, or a non-dwelling is skipped.
	 */

	const auto portalOfGlory = objectId("creatureGeneratorCommon", "portalOfGlory");
	const auto frozenCliffs = objectId("creatureGeneratorCommon", "frozenCliffs");
	const auto cartographer = objectId("cartographer", "cartographerLand");
	const CompoundMapObjectID typeLevel(Obj::CREATURE_GENERATOR1, -1);

	EXPECT_TRUE(appliesToZoneFaction(portalOfGlory, FactionID::CASTLE));
	EXPECT_FALSE(appliesToZoneFaction(portalOfGlory, FactionID::FORTRESS));
	EXPECT_FALSE(appliesToZoneFaction(portalOfGlory, FactionID::NEUTRAL));

	EXPECT_TRUE(appliesToZoneFaction(frozenCliffs, FactionID::NEUTRAL));
	EXPECT_FALSE(appliesToZoneFaction(frozenCliffs, FactionID::CASTLE));

	for(const auto faction : {FactionID::CASTLE, FactionID::FORTRESS, FactionID::NEUTRAL})
	{
		EXPECT_TRUE(appliesToZoneFaction(cartographer, faction));
		EXPECT_TRUE(appliesToZoneFaction(typeLevel, faction));
	}
}

}
