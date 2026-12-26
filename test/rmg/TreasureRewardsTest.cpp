/*
 * TreasureRewardsTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/CCreatureHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/constants/EntityIdentifiers.h"
#include "../../lib/json/JsonNode.h"
#include "../../lib/mapObjects/CGPandoraBox.h"
#include "../../lib/modding/IdentifierStorage.h"
#include "../../lib/modding/ModScope.h"
#include "../../lib/rewardable/Info.h"
#include "../../lib/rmg/PandoraBoxTreasures.h"
#include "../../lib/rmg/SeerHutTreasures.h"
#include "../../lib/rmg/TreasureRewards.h"
#include "../mock/mock_IGameInfoCallback.h"

namespace test
{
using namespace ::testing;

class TreasureRewardsTest : public Test
{
protected:
	static constexpr ui32 STEP = PandoraBoxTreasures::AMOUNT_STEP;

	static const CMapGenerator::Config & testConfig()
	{
		static const CMapGenerator::Config config = []()
		{
			CMapGenerator::Config result{};
			// Arbitrary test multipliers, deliberately not the config/randomMap.json values
			result.pandoraMultiplierGold = 1000;
			result.pandoraMultiplierExperience = 3000;
			return result;
		}();
		return config;
	}

	static JsonNode entry(const std::string & text)
	{
		return JsonNode(text.data(), text.size(), "TreasureRewardsTest");
	}

	static const CCreature * creature(const std::string & name)
	{
		auto id = LIBRARY->identifiers()->getIdentifier(ModScope::scopeGame(), "creature", name);
		if(!id)
			throw std::runtime_error("unknown creature: " + name);
		return (*LIBRARY->creh)[CreatureID(*id)];
	}

	static std::vector<const CCreature *> castleNatives()
	{
		std::vector<const CCreature *> natives;
		for(const auto * cre : LIBRARY->creh->getObjects())
		{
			if(cre && !cre->special && cre->getFactionID() == FactionID::CASTLE)
				natives.push_back(cre);
		}
		return natives;
	}

	using CreatureLimits = std::vector<std::pair<const CCreature *, ui32>>;

	/// (creature, zoneLimit) of every native creature box forEachCustomReward builds for a zone of `faction`
	static CreatureLimits nativeCreatureBoxes(const std::vector<std::string> & entryTexts, FactionID faction)
	{
		std::vector<JsonNode> entries;
		for(const auto & text : entryTexts)
			entries.push_back(entry(text));

		CreatureLimits boxes;
		TreasureRewards::forEachCustomReward(entries, PandoraBoxTreasures::rewardDefaults(testConfig()), faction, TreasureRewards::nativeCreatures(faction),
			[&boxes](const TreasureRewards::CustomReward & reward, const CCreature * cre) { boxes.emplace_back(cre, reward.zoneLimit); },
			[](const TreasureRewards::CustomReward &, const JsonNode &) { ADD_FAILURE() << "native creature entry handled as a plain entry"; });
		return boxes;
	}
};

TEST_F(TreasureRewardsTest, ExperienceOnlyBoxDefaultsToBuiltInPreset)
{
	/*
	 * Asserts: an experience-only box without rmg value or rarity gets the built-in experience
	 * preset: the config multiplier per AMOUNT_STEP of experience, and the preset rarity.
	 * Pass: value is 2 * pandoraMultiplierExperience for 2 steps, rarity is PandoraBoxTreasures::EXPERIENCE_RARITY.
	 * Fail: the entry is rejected, or the value or rarity differs from the built-in box.
	 */

	auto box = TreasureRewards::readCustomReward(entry(R"({ "experience" : )" + std::to_string(2 * STEP) + " }"), PandoraBoxTreasures::rewardDefaults(testConfig()));

	ASSERT_TRUE(box.has_value());
	EXPECT_EQ(box->value, 2u * testConfig().pandoraMultiplierExperience);
	EXPECT_EQ(box->rarity, PandoraBoxTreasures::EXPERIENCE_RARITY);
}

TEST_F(TreasureRewardsTest, GoldOnlyBoxDefaultsToBuiltInPreset)
{
	/*
	 * Asserts: a gold-only box without rmg value or rarity gets the built-in gold preset, and
	 * zoneLimit defaults to 0 (unlimited) with no faction restriction.
	 * Pass: value is 2 * pandoraMultiplierGold for 2 steps, rarity is PandoraBoxTreasures::GOLD_RARITY,
	 * zoneLimit is 0 and zoneFactions is empty.
	 * Fail: the entry is rejected, a default differs, or the box gets a zone limit or factions.
	 */

	auto box = TreasureRewards::readCustomReward(entry(R"({ "resources" : { "gold" : )" + std::to_string(2 * STEP) + " } }"), PandoraBoxTreasures::rewardDefaults(testConfig()));

	ASSERT_TRUE(box.has_value());
	EXPECT_EQ(box->value, 2u * testConfig().pandoraMultiplierGold);
	EXPECT_EQ(box->rarity, PandoraBoxTreasures::GOLD_RARITY);
	EXPECT_EQ(box->zoneLimit, 0u);
	EXPECT_TRUE(box->zoneFactions.empty());
}

TEST_F(TreasureRewardsTest, ExplicitRmgFieldsWinOverDefaults)
{
	/*
	 * Asserts: rmg value, rarity and zoneLimit set in the entry replace the preset defaults.
	 * Pass: value 12345, rarity 9999 and zoneLimit 1 are read as written.
	 * Fail: the preset value or rarity is used although the entry sets its own.
	 */

	auto box = TreasureRewards::readCustomReward(entry(R"({ "experience" : 5000, "rmg" : { "value" : 12345, "rarity" : 9999, "zoneLimit" : 1 } })"), PandoraBoxTreasures::rewardDefaults(testConfig()));

	ASSERT_TRUE(box.has_value());
	EXPECT_EQ(box->value, 12345u);
	EXPECT_EQ(box->rarity, 9999u);
	EXPECT_EQ(box->zoneLimit, 1u);
}

TEST_F(TreasureRewardsTest, BoxWithoutPresetNeedsValueAndRarity)
{
	/*
	 * Asserts: a box that is neither gold-only nor experience-only has no default, so it is
	 * rejected unless both rmg value and rarity are set. Gold plus wood is not gold-only.
	 * Pass: spells without rmg, spells with only a value, and gold plus wood are rejected; spells
	 * with both fields are accepted with those values.
	 * Fail: a box without a preset gets a made-up value or rarity, or a complete entry is rejected.
	 */

	EXPECT_FALSE(TreasureRewards::readCustomReward(entry(R"({ "spells" : [ "fly" ] })"), PandoraBoxTreasures::rewardDefaults(testConfig())).has_value());
	EXPECT_FALSE(TreasureRewards::readCustomReward(entry(R"({ "spells" : [ "fly" ], "rmg" : { "value" : 8000 } })"), PandoraBoxTreasures::rewardDefaults(testConfig())).has_value());
	EXPECT_FALSE(TreasureRewards::readCustomReward(entry(R"({ "resources" : { "gold" : 5000, "wood" : 10 } })"), PandoraBoxTreasures::rewardDefaults(testConfig())).has_value());

	auto box = TreasureRewards::readCustomReward(entry(R"({ "spells" : [ "fly" ], "rmg" : { "value" : 8000, "rarity" : 2 } })"), PandoraBoxTreasures::rewardDefaults(testConfig()));
	ASSERT_TRUE(box.has_value());
	EXPECT_EQ(box->value, 8000u);
	EXPECT_EQ(box->rarity, 2u);
}

TEST_F(TreasureRewardsTest, NativeCreaturesBoxDefaultsToBuiltInCreatureBox)
{
	/*
	 * Asserts: an rmg.nativeCreatures entry needs no content, value or rarity: it takes the built-in
	 * creature box rarity, leaves the value to the per-creature built-in formula, and keeps its level;
	 * explicit rmg fields still win, and a missing level means all levels.
	 * Pass: level 1 with PandoraBoxTreasures::CREATURES_RARITY and no value; the second entry has level 0, value
	 * 7000, rarity 9999 and zoneLimit 100.
	 * Fail: the entry is rejected for lacking value or rarity, or a field is read wrong.
	 */

	auto box = TreasureRewards::readCustomReward(entry(R"({ "rmg" : { "nativeCreatures" : { "level" : 1 } } })"), PandoraBoxTreasures::rewardDefaults(testConfig()));
	ASSERT_TRUE(box.has_value());
	EXPECT_EQ(box->nativeCreaturesLevel, 1);
	EXPECT_EQ(box->nativeCreaturesKind, TreasureRewards::NativeCreatureKind::ALL);
	EXPECT_EQ(box->rarity, PandoraBoxTreasures::CREATURES_RARITY);
	EXPECT_FALSE(box->value.has_value());

	auto allLevels = TreasureRewards::readCustomReward(entry(R"({ "rmg" : { "nativeCreatures" : { }, "value" : 7000, "rarity" : 9999, "zoneLimit" : 100 } })"), PandoraBoxTreasures::rewardDefaults(testConfig()));
	ASSERT_TRUE(allLevels.has_value());
	EXPECT_EQ(allLevels->nativeCreaturesLevel, 0);
	EXPECT_EQ(allLevels->nativeCreaturesKind, TreasureRewards::NativeCreatureKind::ALL);
	EXPECT_EQ(allLevels->value, 7000u);
	EXPECT_EQ(allLevels->rarity, 9999u);
	EXPECT_EQ(allLevels->zoneLimit, 100u);
}

TEST_F(TreasureRewardsTest, NativeCreaturesBoxRejectsOtherContent)
{
	/*
	 * Asserts: rmg.nativeCreatures generates the whole content, so an entry that also has its own
	 * content is rejected instead of silently dropping part of it.
	 * Pass: nativeCreatures plus experience gives nullopt; a plain experience box has no native level.
	 * Fail: the mixed entry is accepted, or a normal box is treated as a native creature box.
	 */

	EXPECT_FALSE(TreasureRewards::readCustomReward(entry(R"({ "experience" : 5000, "rmg" : { "nativeCreatures" : { "level" : 1 } } })"), PandoraBoxTreasures::rewardDefaults(testConfig())).has_value());

	auto plain = TreasureRewards::readCustomReward(entry(R"({ "experience" : 5000 })"), PandoraBoxTreasures::rewardDefaults(testConfig()));
	ASSERT_TRUE(plain.has_value());
	EXPECT_FALSE(plain->nativeCreaturesLevel.has_value());
	EXPECT_EQ(plain->nativeCreaturesKind, TreasureRewards::NativeCreatureKind::ALL);
}

TEST_F(TreasureRewardsTest, NativeCreaturesKindBasicAndUpgrade)
{
	/*
	 * Asserts: nativeCreatures.kind of basic or upgrade is stored when level is 1 or more.
	 * Pass: level 1 + kind basic is BASIC; level 1 + kind upgrade is UPGRADE.
	 * Fail: kind is left at ALL, or the entry is rejected.
	 */

	auto basic = TreasureRewards::readCustomReward(entry(R"({ "rmg" : { "nativeCreatures" : { "level" : 1, "kind" : "basic" } } })"), PandoraBoxTreasures::rewardDefaults(testConfig()));
	ASSERT_TRUE(basic.has_value());
	EXPECT_EQ(basic->nativeCreaturesLevel, 1);
	EXPECT_EQ(basic->nativeCreaturesKind, TreasureRewards::NativeCreatureKind::BASIC);

	auto upgrade = TreasureRewards::readCustomReward(entry(R"({ "rmg" : { "nativeCreatures" : { "level" : 1, "kind" : "upgrade" } } })"), PandoraBoxTreasures::rewardDefaults(testConfig()));
	ASSERT_TRUE(upgrade.has_value());
	EXPECT_EQ(upgrade->nativeCreaturesLevel, 1);
	EXPECT_EQ(upgrade->nativeCreaturesKind, TreasureRewards::NativeCreatureKind::UPGRADE);
}

TEST_F(TreasureRewardsTest, NativeCreaturesKindNeedsLevel)
{
	/*
	 * Asserts: kind without a level of 1 or more is ignored; the entry is kept as all natives.
	 * Pass: kind with no level, and kind with level 0, both keep ALL.
	 * Fail: the entry is rejected, or kind is stored without a usable level.
	 */

	auto noLevel = TreasureRewards::readCustomReward(entry(R"({ "rmg" : { "nativeCreatures" : { "kind" : "upgrade" } } })"), PandoraBoxTreasures::rewardDefaults(testConfig()));
	ASSERT_TRUE(noLevel.has_value());
	EXPECT_EQ(noLevel->nativeCreaturesLevel, 0);
	EXPECT_EQ(noLevel->nativeCreaturesKind, TreasureRewards::NativeCreatureKind::ALL);

	auto levelZero = TreasureRewards::readCustomReward(entry(R"({ "rmg" : { "nativeCreatures" : { "level" : 0, "kind" : "basic" } } })"), PandoraBoxTreasures::rewardDefaults(testConfig()));
	ASSERT_TRUE(levelZero.has_value());
	EXPECT_EQ(levelZero->nativeCreaturesLevel, 0);
	EXPECT_EQ(levelZero->nativeCreaturesKind, TreasureRewards::NativeCreatureKind::ALL);
}

TEST_F(TreasureRewardsTest, NativeCreaturesUnknownKindIsRejected)
{
	/*
	 * Asserts: an unknown nativeCreatures.kind is an invalid entry, as other invalid pandoraBoxes
	 * entries are.
	 * Pass: kind elite gives nullopt.
	 * Fail: the entry is accepted with ALL, BASIC or UPGRADE.
	 */

	EXPECT_FALSE(TreasureRewards::readCustomReward(entry(R"({ "rmg" : { "nativeCreatures" : { "level" : 3, "kind" : "elite" } } })"), PandoraBoxTreasures::rewardDefaults(testConfig())).has_value());
}

TEST_F(TreasureRewardsTest, SelectNativeCreaturesFiltersCastleLevel1)
{
	/*
	 * Asserts: selectNativeCreatures keeps Castle natives of the requested level and kind, in
	 * natives order. Castle level 1 is pikeman (basic) and halberdier (upgrade of pikeman).
	 * Pass: BASIC is {pikeman}, UPGRADE is {halberdier}, ALL is both in that order.
	 * Fail: an upgrade is treated as basic, the pair is empty, or the order is reversed.
	 */

	const auto natives = castleNatives();
	const auto * pikeman = creature("pikeman");
	const auto * halberdier = creature("halberdier");

	TreasureRewards::CustomReward box;
	box.nativeCreaturesLevel = 1;

	box.nativeCreaturesKind = TreasureRewards::NativeCreatureKind::BASIC;
	EXPECT_THAT(TreasureRewards::selectNativeCreatures(box, natives), ElementsAre(pikeman));

	box.nativeCreaturesKind = TreasureRewards::NativeCreatureKind::UPGRADE;
	EXPECT_THAT(TreasureRewards::selectNativeCreatures(box, natives), ElementsAre(halberdier));

	box.nativeCreaturesKind = TreasureRewards::NativeCreatureKind::ALL;
	EXPECT_THAT(TreasureRewards::selectNativeCreatures(box, natives), ElementsAre(pikeman, halberdier));
}

TEST_F(TreasureRewardsTest, SelectNativeCreaturesSplitsNativesAndKeepsOrder)
{
	/*
	 * Asserts: over all levels, BASIC and UPGRADE split the natives into two disjoint sets and
	 * keep the order of natives.
	 * Pass: every native is in exactly one of the two results, and each result is a subsequence
	 * of natives.
	 * Fail: a creature is in both, in neither, or the order of natives is not kept.
	 */

	const auto natives = castleNatives();
	ASSERT_FALSE(natives.empty());

	TreasureRewards::CustomReward box;
	box.nativeCreaturesLevel = 0;

	box.nativeCreaturesKind = TreasureRewards::NativeCreatureKind::BASIC;
	const auto basic = TreasureRewards::selectNativeCreatures(box, natives);
	box.nativeCreaturesKind = TreasureRewards::NativeCreatureKind::UPGRADE;
	const auto upgrade = TreasureRewards::selectNativeCreatures(box, natives);

	EXPECT_EQ(basic.size() + upgrade.size(), natives.size());

	size_t basicIndex = 0;
	size_t upgradeIndex = 0;
	for(const auto * native : natives)
	{
		if(basicIndex < basic.size() && basic[basicIndex] == native)
			++basicIndex;
		else if(upgradeIndex < upgrade.size() && upgrade[upgradeIndex] == native)
			++upgradeIndex;
		else
			ADD_FAILURE() << "native is in neither result, or the order of natives is not kept";
	}
	EXPECT_EQ(basicIndex, basic.size());
	EXPECT_EQ(upgradeIndex, upgrade.size());
}

TEST_F(TreasureRewardsTest, SelectNativeCreaturesUpgradeIsMeasuredAgainstNatives)
{
	/*
	 * Asserts: a creature counts as an upgrade only when its base is also in natives, not when
	 * it is an upgrade in the creature table.
	 * Pass: natives of only halberdier + UPGRADE is empty.
	 * Fail: halberdier is selected because pikeman exists in the game data.
	 */

	const auto * halberdier = creature("halberdier");
	TreasureRewards::CustomReward box;
	box.nativeCreaturesLevel = 1;
	box.nativeCreaturesKind = TreasureRewards::NativeCreatureKind::UPGRADE;

	EXPECT_THAT(TreasureRewards::selectNativeCreatures(box, {halberdier}), IsEmpty());
}

TEST_F(TreasureRewardsTest, ZoneFactionsResolveIncludingNeutral)
{
	/*
	 * Asserts: rmg zoneFactions names resolve to faction ids, "neutral" included (neutral zones
	 * have the neutral faction as their town type).
	 * Pass: the set is exactly { CASTLE, NEUTRAL }.
	 * Fail: a name is not resolved, or neutral is dropped.
	 */

	auto box = TreasureRewards::readCustomReward(entry(R"({ "experience" : 5000, "rmg" : { "zoneFactions" : [ "castle", "neutral" ] } })"), PandoraBoxTreasures::rewardDefaults(testConfig()));

	ASSERT_TRUE(box.has_value());
	EXPECT_THAT(box->zoneFactions, UnorderedElementsAre(FactionID::CASTLE, FactionID::NEUTRAL));
}

TEST_F(TreasureRewardsTest, MapOptionsLoadIntoPandoraBox)
{
	/*
	 * Asserts: a pandoraBoxes entry (without rmg), placed under "options", loads into a Pandora box
	 * through the map loader's own CGObjectInstance::serializeJson, with no object-instance
	 * resolver, exactly as PandoraBoxTreasures does when it generates a custom box.
	 * Pass: the box has one first-visit reward granting Town Portal and 1000 experience.
	 * Fail: the short form is not read, the reward is split, or loading needs an instance resolver.
	 */

	// create() asserts a callback; PandoraBoxTreasures passes the map's, the box only stores it
	NiceMock<IGameInfoCallbackMock> gameInfo;
	auto box = TreasureRewards::loadPandoraBoxOptions(entry(R"({ "spells" : [ "townPortal" ], "experience" : 1000 })"), &gameInfo);
	ASSERT_NE(box, nullptr);

	ASSERT_EQ(box->configuration.info.size(), 1u);
	const auto & info = box->configuration.info.front();
	EXPECT_EQ(info.visitType, Rewardable::EEventType::EVENT_FIRST_VISIT);
	EXPECT_THAT(info.reward.spells, ElementsAre(SpellID(SpellID::decode("townPortal"))));
	EXPECT_EQ(info.reward.heroExperience, 1000);
}

TEST_F(TreasureRewardsTest, SeerHutExperienceOnlyDefaultsToAmountAndRarity)
{
	/*
	 * Asserts: an experience-only seer hut without rmg value or rarity gets the amount as value
	 * and SeerHutTreasures::EXPERIENCE_RARITY.
	 * Pass: value 7000 and rarity 10.
	 * Fail: the Pandora experience formula is used, or the entry is rejected.
	 */

	auto hut = TreasureRewards::readCustomReward(entry(R"({ "experience" : 7000 })"), SeerHutTreasures::rewardDefaults());

	ASSERT_TRUE(hut.has_value());
	EXPECT_EQ(hut->value, 7000u);
	EXPECT_EQ(hut->rarity, SeerHutTreasures::EXPERIENCE_RARITY);
}

TEST_F(TreasureRewardsTest, SeerHutGoldOnlyDefaultsToAmountAndRarity)
{
	/*
	 * Asserts: a gold-only seer hut without rmg value or rarity gets the gold amount as value
	 * and SeerHutTreasures::GOLD_RARITY.
	 * Pass: value 7000 and rarity 10.
	 * Fail: the Pandora gold formula is used, or the entry is rejected.
	 */

	auto hut = TreasureRewards::readCustomReward(entry(R"({ "resources" : { "gold" : 7000 } })"), SeerHutTreasures::rewardDefaults());

	ASSERT_TRUE(hut.has_value());
	EXPECT_EQ(hut->value, 7000u);
	EXPECT_EQ(hut->rarity, SeerHutTreasures::GOLD_RARITY);
}

TEST_F(TreasureRewardsTest, SeerHutNativeCreaturesDefaultsToCreatureRarityWithoutValue)
{
	/*
	 * Asserts: a nativeCreatures seer hut takes SeerHutTreasures::CREATURES_RARITY and leaves value unset.
	 * Pass: rarity 3 and no value.
	 * Fail: the entry is rejected for lacking value, or a value is filled in.
	 */

	auto hut = TreasureRewards::readCustomReward(entry(R"({ "rmg" : { "nativeCreatures" : { "level" : 3, "kind" : "upgrade" } } })"), SeerHutTreasures::rewardDefaults());

	ASSERT_TRUE(hut.has_value());
	EXPECT_EQ(hut->rarity, SeerHutTreasures::CREATURES_RARITY);
	EXPECT_FALSE(hut->value.has_value());
}

TEST_F(TreasureRewardsTest, SeerHutWithoutPresetNeedsValueAndRarity)
{
	/*
	 * Asserts: a seer hut that is not gold-only, experience-only or nativeCreatures is rejected
	 * without rmg value and rarity.
	 * Pass: spells without rmg gives nullopt.
	 * Fail: the entry is accepted with a made-up value or rarity.
	 */

	EXPECT_FALSE(TreasureRewards::readCustomReward(entry(R"({ "spells" : [ "fly" ] })"), SeerHutTreasures::rewardDefaults()).has_value());
}

TEST_F(TreasureRewardsTest, SeerHutAndPandoraDefaultsAreIndependent)
{
	/*
	 * Asserts: the same gold entry read with pandoraRewardDefaults still uses the Pandora gold
	 * formula, so the two default sets do not share multipliers.
	 * Pass: Pandora value is 7000 * pandoraMultiplierGold / AMOUNT_STEP.
	 * Fail: the seer hut amount-as-value is used for Pandora as well.
	 */

	const auto gold = entry(R"({ "resources" : { "gold" : 7000 } })");
	auto pandora = TreasureRewards::readCustomReward(gold, PandoraBoxTreasures::rewardDefaults(testConfig()));

	ASSERT_TRUE(pandora.has_value());
	EXPECT_EQ(pandora->value, static_cast<ui32>(static_cast<ui64>(7000) * testConfig().pandoraMultiplierGold / STEP));
	EXPECT_EQ(pandora->rarity, PandoraBoxTreasures::GOLD_RARITY);
}

TEST_F(TreasureRewardsTest, FactionNativeCreaturesEntryReplacesGeneralEntry)
{
	/*
	 * Asserts: a level 1 basic entry limited to a zone faction replaces the general level 1 basic
	 * entry in zones of that faction, while other factions keep the general entry.
	 * Pass: Castle gets only pikeman with limit 2, Tower only gremlin with limit 4, Rampart only
	 * centaur with limit 3.
	 * Fail: Castle or Tower also get the general entry's box (limits add up), or Rampart loses it.
	 */

	const std::vector<std::string> entries = {
		R"({ "rmg" : { "nativeCreatures" : { "level" : 1, "kind" : "basic" }, "rarity" : 9999, "zoneLimit" : 3 } })",
		R"({ "rmg" : { "nativeCreatures" : { "level" : 1, "kind" : "basic" }, "rarity" : 9999, "zoneLimit" : 2, "zoneFactions" : [ "castle" ] } })",
		R"({ "rmg" : { "nativeCreatures" : { "level" : 1, "kind" : "basic" }, "rarity" : 9999, "zoneLimit" : 4, "zoneFactions" : [ "tower" ] } })",
	};

	EXPECT_THAT(nativeCreatureBoxes(entries, FactionID::CASTLE), ElementsAre(Pair(creature("pikeman"), 2u)));
	EXPECT_THAT(nativeCreatureBoxes(entries, FactionID::TOWER), ElementsAre(Pair(creature("gremlin"), 4u)));
	EXPECT_THAT(nativeCreatureBoxes(entries, FactionID::RAMPART), ElementsAre(Pair(creature("centaur"), 3u)));
}

TEST_F(TreasureRewardsTest, FactionNativeCreaturesEntryReplacesOnlyCreaturesItSelects)
{
	/*
	 * Asserts: a Castle level 1 basic entry replaces the general level 1 entry only for the
	 * creature it selects; the general entry still gives the upgraded level 1 creature.
	 * Pass: exactly pikeman with limit 2 and halberdier with limit 3.
	 * Fail: pikeman also gets limit 3, or halberdier is dropped.
	 */

	const std::vector<std::string> entries = {
		R"({ "rmg" : { "nativeCreatures" : { "level" : 1 }, "zoneLimit" : 3 } })",
		R"({ "rmg" : { "nativeCreatures" : { "level" : 1, "kind" : "basic" }, "zoneLimit" : 2, "zoneFactions" : [ "castle" ] } })",
	};

	EXPECT_THAT(nativeCreatureBoxes(entries, FactionID::CASTLE), UnorderedElementsAre(Pair(creature("pikeman"), 2u), Pair(creature("halberdier"), 3u)));
}

TEST_F(TreasureRewardsTest, ReadSingleRewardLoadsShortFormAsOneReward)
{
	/*
	 * Asserts: the short form with spells and experience loads to exactly one first-visit reward
	 * that holds both.
	 * Pass: Town Portal and 1000 experience in one VisitInfo.
	 * Fail: the short form is split, empty, or rejected.
	 */

	NiceMock<IGameInfoCallbackMock> gameInfo;
	auto reward = TreasureRewards::readSingleReward(entry(R"({ "spells" : [ "townPortal" ], "experience" : 1000 })"), &gameInfo);

	ASSERT_TRUE(reward.has_value());
	EXPECT_EQ(reward->visitType, Rewardable::EEventType::EVENT_FIRST_VISIT);
	EXPECT_THAT(reward->reward.spells, ElementsAre(SpellID(SpellID::decode("townPortal"))));
	EXPECT_EQ(reward->reward.heroExperience, 1000);
}

TEST_F(TreasureRewardsTest, ReadSingleRewardRejectsTwoInfoEntries)
{
	/*
	 * Asserts: a rewardable block with two info entries is not a single reward.
	 * Pass: nullopt.
	 * Fail: the first or both entries are accepted.
	 */

	NiceMock<IGameInfoCallbackMock> gameInfo;
	EXPECT_FALSE(TreasureRewards::readSingleReward(entry(R"({ "rewardable" : { "info" : [ { "reward" : { "heroExperience" : 1000 } }, { "reward" : { "heroExperience" : 2000 } } ] } })"), &gameInfo).has_value());
}

TEST_F(TreasureRewardsTest, ReadSingleRewardRejectsEmptyContent)
{
	/*
	 * Asserts: an empty entry does not load to exactly one reward.
	 * Pass: nullopt.
	 * Fail: an empty VisitInfo is accepted as the single reward.
	 */

	NiceMock<IGameInfoCallbackMock> gameInfo;
	EXPECT_FALSE(TreasureRewards::readSingleReward(entry("{}"), &gameInfo).has_value());
}


}
