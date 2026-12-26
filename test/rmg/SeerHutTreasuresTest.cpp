/*
 * SeerHutTreasuresTest.cpp, part of VCMI engine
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
#include "../../lib/mapObjectConstructors/AObjectTypeHandler.h"
#include "../../lib/mapObjectConstructors/CObjectClassesHandler.h"
#include "../../lib/mapObjects/Quest.h"
#include "../../lib/modding/ModScope.h"
#include "../../lib/rewardable/Info.h"
#include "../../lib/rmg/ObjectConfig.h"
#include "../../lib/rmg/ObjectInfo.h"
#include "../../lib/rmg/SeerHutTreasures.h"
#include "../../lib/rmg/TreasureRewards.h"
#include "../../lib/serializer/JsonDeserializer.h"
#include "../mock/mock_IGameInfoCallback.h"

#include <limits>

namespace test
{
using namespace ::testing;

namespace
{
ObjectConfig loadObjectConfig(const std::string & text)
{
	JsonNode json(text.data(), text.size(), "SeerHutTreasuresTest");
	json.setModScope(ModScope::scopeBuiltin());
	ObjectConfig config;
	InstantIdentifierResolver resolver(*LIBRARY->identifiers());
	JsonDeserializer handler(nullptr, resolver, json);
	config.serializeJson(handler, *LIBRARY->objtypeh);
	return config;
}

std::vector<const CCreature *> castleNatives()
{
	return TreasureRewards::nativeCreatures(FactionID::CASTLE);
}

std::vector<int> creatureTier()
{
	return {5000, 5000, 5000, 5000, 5000, 5000, 5000};
}
}

TEST(SeerHutTreasuresTest, AddSeerHutQuestStoresArtifactAndReward)
{
	/*
	 * Asserts: addQuest gives the hut one quest whose mission is the artifact and whose
	 * reward holds the given experience.
	 * Pass: allQuests size 1, mission.artifacts is that artifact, reward experience is 7000.
	 * Fail: no quest is added, the artifact is missing, or the reward is left unset.
	 */

	NiceMock<IGameInfoCallbackMock> gameInfo;
	auto hut = std::dynamic_pointer_cast<SeerHut>(LIBRARY->objtypeh->getHandlerFor(Obj::SEER_HUT, 0).create(&gameInfo, nullptr));
	ASSERT_NE(hut, nullptr);

	Rewardable::VisitInfo reward;
	reward.reward.heroExperience = 7000;
	reward.visitType = Rewardable::EEventType::EVENT_FIRST_VISIT;
	const ArtifactID artifact(ArtifactID::decode("centaurAxe"));
	SeerHutTreasures::addQuest(*hut, artifact, reward);

	ASSERT_EQ(hut->allQuests().size(), 1u);
	EXPECT_THAT(hut->getQuest().mission.artifacts, ElementsAre(artifact));
	ASSERT_TRUE(hut->getQuest().reward.has_value());
	EXPECT_EQ(hut->getQuest().reward->reward.heroExperience, 7000);
}

TEST(SeerHutTreasuresTest, PickSeerHutSlotsRespectsBudgetAndZoneLimit)
{
	/*
	 * Asserts: pickSlots never exceeds the slot budget, never picks an index more than
	 * its maxPerZone, and stops when every candidate is used up.
	 * Pass: 5 slots of two maxPerZone-1 candidates is exactly 2 picks; no candidates is empty.
	 * Fail: a candidate is over-used, or unused capacity is filled with extra picks.
	 */

	ObjectInfo first;
	first.probability = 1;
	first.maxPerZone = 1;
	ObjectInfo second;
	second.probability = 1;
	second.maxPerZone = 1;
	CRandomGenerator rng(1);

	auto picks = SeerHutTreasures::pickSlots({first, second}, 5, rng);
	EXPECT_LE(picks.size(), 5u);
	EXPECT_EQ(picks.size(), 2u);
	EXPECT_THAT(picks, UnorderedElementsAre(0u, 1u));

	EXPECT_THAT(SeerHutTreasures::pickSlots({}, 5, rng), IsEmpty());
}

TEST(SeerHutTreasuresTest, PickSeerHutSlotsNeverPicksZeroProbability)
{
	/*
	 * Asserts: a candidate with probability 0 is never picked when another candidate has weight.
	 * Pass: every pick of unlimited 0 and 1 is the second index.
	 * Fail: the zero-weight candidate appears in the result.
	 */

	ObjectInfo zero;
	zero.probability = 0;
	zero.maxPerZone = std::numeric_limits<ui32>::max();
	ObjectInfo one;
	one.probability = 1;
	one.maxPerZone = std::numeric_limits<ui32>::max();
	CRandomGenerator rng(1);

	auto picks = SeerHutTreasures::pickSlots({zero, one}, 8, rng);
	ASSERT_EQ(picks.size(), 8u);
	EXPECT_THAT(picks, Each(Eq(1u)));
}

TEST(SeerHutTreasuresTest, ReservationRequiredAndClose)
{
	/*
	 * Asserts: reservation.required sums required and close seerHut counts that readCustomReward
	 * accepts; a required entry above maxTreasureValue still counts; pool sums zoneLimit of limited
	 * seerHuts and skips unlimited, other-faction and over-max entries.
	 * Pass: required 3 from count 2 + close 1; pool 2 from zoneLimit 2; other cases 0.
	 * Fail: max treasure drops a required hut, or an unlimited pool entry is counted.
	 */

	const auto natives = castleNatives();
	const auto tiers = creatureTier();

	{
		const auto config = loadObjectConfig(R"({
			"requiredObjects" : {
				"seerHut" : {
					"req" : { "count" : 2, "config" : { "experience" : 1000 } }
				}
			},
			"closeObjects" : {
				"seerHut" : {
					"close" : { "count" : 1, "config" : { "experience" : 2000 } }
				}
			}
		})");
		const auto reserved = SeerHutTreasures::reservation(config, FactionID::CASTLE, natives, 500, tiers);
		EXPECT_EQ(reserved.required, 3u);
		EXPECT_EQ(reserved.pool, 0u);
	}

	{
		const auto config = loadObjectConfig(R"({
			"requiredObjects" : {
				"seerHut" : {
					"expensive" : { "count" : 1, "config" : { "experience" : 9000 } }
				}
			}
		})");
		const auto reserved = SeerHutTreasures::reservation(config, FactionID::CASTLE, natives, 100, tiers);
		EXPECT_EQ(reserved.required, 1u);
	}

	{
		const auto config = loadObjectConfig(R"({
			"requiredObjects" : {
				"seerHut" : {
					"natives" : { "count" : 1, "config" : { "rmg" : { "nativeCreatures" : { "level" : 1 } } } }
				}
			}
		})");
		TreasureRewards::CustomReward filter;
		filter.nativeCreaturesLevel = 1;
		const size_t accepted = TreasureRewards::selectNativeCreatures(filter, natives).size();
		size_t withHut = 0;
		for(const auto * creature : TreasureRewards::selectNativeCreatures(filter, natives))
		{
			if(TreasureRewards::nativeCreatureCount(creature, tiers))
				++withHut;
		}
		ASSERT_EQ(accepted, withHut);
		ASSERT_GT(withHut, 0u);

		const auto reserved = SeerHutTreasures::reservation(config, FactionID::CASTLE, natives, 100000, tiers);
		EXPECT_EQ(reserved.required, withHut);
	}

	{
		const auto config = loadObjectConfig(R"({
			"seerHuts" : [
				{ "experience" : 1000, "rmg" : { "zoneLimit" : 2 } }
			]
		})");
		const auto reserved = SeerHutTreasures::reservation(config, FactionID::CASTLE, natives, 5000, tiers);
		EXPECT_EQ(reserved.pool, 2u);
	}

	{
		const auto config = loadObjectConfig(R"({
			"seerHuts" : [
				{ "experience" : 1000 },
				{ "experience" : 1000, "rmg" : { "zoneLimit" : 2, "zoneFactions" : [ "inferno" ] } },
				{ "experience" : 9000, "rmg" : { "zoneLimit" : 3 } }
			]
		})");
		const auto reserved = SeerHutTreasures::reservation(config, FactionID::CASTLE, natives, 5000, tiers);
		EXPECT_EQ(reserved.pool, 0u);
	}
}

}
