/*
 * CQuestLoaderTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "QuestAssertions.h"
#include "QuestScenarios.h"
#include "QuestTest.h"

#include "../../lib/mapObjects/CGCreature.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/Quest.h"
#include "../../lib/mapObjects/MiscObjects.h"
#include "../../lib/mapObjects/army/CStackBasicDescriptor.h"
#include "../../lib/mapping/MapDifficulty.h"
#include "../../lib/modding/ModScope.h"
#include "../../lib/rewardable/Configuration.h"
#include "../../lib/rewardable/Limiter.h"
#include "../../lib/serializer/JsonSerializer.h"
#include "../../lib/serializer/JsonDeserializer.h"
#include "../../lib/json/JsonNode.h"

// What survives the .h3m → Quest mapping pipeline. Each test loads a SOD
// scenario and asserts the resulting Quest::mission matches the limiter the
// scenario asked for.

using namespace QuestScenarios;

namespace
{

// One row per single-seer scenario: (scenario factory, expected limiter).
struct LoaderCase
{
	const char *                          name;
	Scenario                            (*factory)();
	std::function<Rewardable::Limiter()>  expected;
	int                                   lastDay = -1;
};

Rewardable::Limiter limArtifact(ArtifactID id)
{
	Rewardable::Limiter l;
	l.artifacts.push_back(id);
	return l;
}

Rewardable::Limiter limCreatures(CreatureID id, int count)
{
	Rewardable::Limiter l;
	l.creatures.emplace_back(id, count);
	return l;
}

Rewardable::Limiter limResources(GameResID which, int amount)
{
	Rewardable::Limiter l;
	l.resources[which] = amount;
	return l;
}

} // namespace

class QuestLoaderTest : public QuestTest, public ::testing::WithParamInterface<LoaderCase> {};

TEST_P(QuestLoaderTest, LoadsExpectedMission)
{
	auto s = GetParam().factory();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));
	const auto * seer = expectAt<SeerHut>(s.questPos);

	ExpectedMission expected;
	expected.limiter = GetParam().expected();
	expected.lastDay = GetParam().lastDay;
	EXPECT_QUEST_MISSION(seer->getQuest(), expected);
}

INSTANTIATE_TEST_SUITE_P(All, QuestLoaderTest, ::testing::Values(
	LoaderCase{"SeerArtifact",          seerArtifact,                    [] { return limArtifact (kArtifactSash); }},
	LoaderCase{"SeerArtifactAssembled", seerArtifactAssembledInBackpack, [] { return limArtifact (kArtifactHelm); }},
	LoaderCase{"SeerArmy",              seerArmy,                        [] { return limCreatures(kCreatureGriffin, 5); }},
	LoaderCase{"SeerResources",         seerResources,
		[] {
			Rewardable::Limiter l;
			l.resources[GameResID::WOOD] = 5;
			l.resources[GameResID::GOLD] = 5000;
			return l;
		}},
	LoaderCase{"SeerHero",              seerHero,
		[] { Rewardable::Limiter l; l.heroes.push_back(kHeroTyris); return l; }},
	LoaderCase{"SeerPlayer",            seerPlayer,
		[] { Rewardable::Limiter l; l.players.push_back(PlayerColor(1));        return l; }},
	LoaderCase{"SeerTimeout",           seerTimeout,
		[] { return limResources(GameResID(GameResID::WOOD), 1); }, /*lastDay=*/7},
	LoaderCase{"QuestGuard",            questGuard,
		[] { return limResources(GameResID(GameResID::WOOD), 1000); }}
),
[](const ::testing::TestParamInfo<LoaderCase> & info) { return std::string(info.param.name); });

// Two-seer scenarios don't fit the single-row table cleanly — kept as TEST_F.

class QuestLoaderTwoSeerTest : public QuestTest {};

TEST_F(QuestLoaderTwoSeerTest, SeerLevel)
{
	auto s = seerLevel();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	ExpectedMission easyExp;
	easyExp.limiter.heroLevel = 3;
	ExpectedMission hardExp;
	hardExp.limiter.heroLevel = 10;

	EXPECT_QUEST_MISSION(expectAt<SeerHut>(s.questPos )->getQuest(), easyExp);
	EXPECT_QUEST_MISSION(expectAt<SeerHut>(s.questPos2)->getQuest(), hardExp);
}

TEST_F(QuestLoaderTwoSeerTest, SeerPrimarySkill)
{
	auto s = seerPrimarySkill();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	ExpectedMission easyExp;
	easyExp.limiter.primary = {3, 0, 0, 0};
	ExpectedMission hardExp;
	hardExp.limiter.primary = {10, 0, 0, 0};

	EXPECT_QUEST_MISSION(expectAt<SeerHut>(s.questPos )->getQuest(), easyExp);
	EXPECT_QUEST_MISSION(expectAt<SeerHut>(s.questPos2)->getQuest(), hardExp);
}

// Kill-quest tests assert the resolved ObjectInstanceID matches the placed object.

class QuestLoaderKillTest : public QuestTest {};

TEST_F(QuestLoaderKillTest, SeerKillCreature)
{
	auto s = seerKillCreature();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));
	const auto * seer    = expectAt<SeerHut> (s.questPos);
	const auto * monster = expectAt<CGCreature>(s.secondHeroPos);
	ASSERT_FALSE(seer->getQuest().mission.destroyedObjects.empty());
	EXPECT_EQ(seer->getQuest().mission.destroyedObjects.front(), monster->id);
}

TEST_F(QuestLoaderKillTest, SeerKillHero)
{
	auto s = seerKillHero();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));
	const auto * seer   = expectAt<SeerHut>     (s.questPos);
	const auto * target = expectAt<CGHeroInstance>(s.secondHeroPos);
	ASSERT_FALSE(seer->getQuest().mission.destroyedObjects.empty());
	EXPECT_EQ(seer->getQuest().mission.destroyedObjects.front(), target->id);
}

// Pure classification check: defineQuestName must map the limiter shape (plus the
// kill-target backups) to the right EQuestMission. No map fixture needed.

namespace
{
EQuestMission classify(const std::function<void(Quest &)> & setup)
{
	Quest q;
	setup(q);
	q.defineQuestName();
	return q.missionKind;
}
}

TEST(QuestKind, classifiedByLimiterShape)
{
	EXPECT_EQ(classify([](Quest &){}),                                                                        EQuestMission::NONE);
	EXPECT_EQ(classify([](Quest & q){ q.mission.heroLevel = 5; }),                                            EQuestMission::LEVEL);
	EXPECT_EQ(classify([](Quest & q){ q.mission.primary[0] = 3; }),                                           EQuestMission::PRIMARY_SKILL);
	EXPECT_EQ(classify([](Quest & q){ q.mission.destroyedObjects.emplace_back(0); q.heroNameTextID = "Bob"; }),     EQuestMission::KILL_HERO);
	EXPECT_EQ(classify([](Quest & q){ q.mission.destroyedObjects.emplace_back(0); q.stackToKill = CreatureID(0); }), EQuestMission::KILL_CREATURE);
	EXPECT_EQ(classify([](Quest & q){ q.mission.artifacts.push_back(ArtifactID(0)); }),                       EQuestMission::ARTIFACT);
	EXPECT_EQ(classify([](Quest & q){ q.mission.scrolls.push_back(SpellID(0)); }),                            EQuestMission::ARTIFACT);
	EXPECT_EQ(classify([](Quest & q){ q.mission.creatures.emplace_back(CreatureID(0), 1); }),                 EQuestMission::ARMY);
	EXPECT_EQ(classify([](Quest & q){ q.mission.resources[GameResID::GOLD] = 1000; }),                        EQuestMission::RESOURCES);
	EXPECT_EQ(classify([](Quest & q){ q.mission.heroes.push_back(HeroTypeID(0)); }),                          EQuestMission::HERO);
	EXPECT_EQ(classify([](Quest & q){ q.mission.players.push_back(PlayerColor(0)); }),                        EQuestMission::PLAYER);
	EXPECT_EQ(classify([](Quest & q){ q.mission.daysPassed = 10; }),                                          EQuestMission::HOTA_REACH_DATE);
	EXPECT_EQ(classify([](Quest & q){ q.mission.heroClasses.push_back(HeroClassID(0)); }),                    EQuestMission::HOTA_HERO_CLASS);
	EXPECT_EQ(classify([](Quest & q){ q.mission.allowedDifficulties = MapDifficultySet(1); }),               EQuestMission::HOTA_GAME_DIFFICULTY);
	EXPECT_EQ(classify([](Quest & q){ q.mission.requiredKeys.push_back(MapObjectSubID(0)); }),               EQuestMission::KEYMASTER);
}

// HotA builder self-check: a difficulty quest emitted through the
// HOTA wire format parses without error and round-trips into the limiter.

class QuestHotaLoaderTest : public QuestTest {};

TEST_F(QuestHotaLoaderTest, SeerDifficultyQuestRoundTrips)
{
	using B = TinyH3M::TinyH3MBuilder;
	const int3 seerPos(10, 10, 0);

	B builder(EMapFormat::HOTA);
	builder.hotaVersion(3)
		.playerActive(PlayerColor(0))
		.randomTown(int3(5, 5, 0), PlayerColor(0))
		.seerHut(seerPos,
			B::missionDifficulty(static_cast<uint8_t>(1 << static_cast<int>(EMapDifficulty::HARD))),
			B::rewardExperience(100));

	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(builder)));

	const auto * seer = expectAt<SeerHut>(seerPos);
	EXPECT_EQ(seer->getQuest().missionKind, EQuestMission::HOTA_GAME_DIFFICULTY);
	EXPECT_FALSE(seer->getQuest().mission.allowedDifficulties.allowsAll());
	EXPECT_TRUE(seer->getQuest().mission.allowedDifficulties.contains(EMapDifficulty::HARD));
	EXPECT_FALSE(seer->getQuest().mission.allowedDifficulties.contains(EMapDifficulty::EASY));
}

// Limiter::serializeJson chess-name encoding of allowedDifficulties round-trips.
TEST(QuestLimiterJsonTest, AllowedDifficultiesRoundTrips)
{
	Rewardable::Limiter src;
	src.allowedDifficulties = MapDifficultySet(
		(1 << static_cast<int>(EMapDifficulty::HARD)) |
		(1 << static_cast<int>(EMapDifficulty::IMPOSSIBLE)));
	ASSERT_FALSE(src.allowedDifficulties.allowsAll());

	JsonNode node;
	JsonSerializer ser(nullptr, node);
	src.serializeJson(ser);

	Rewardable::Limiter dst;
	InstantIdentifierResolver resolver(*LIBRARY->identifiers());
	JsonDeserializer deser(nullptr, resolver, node);
	dst.serializeJson(deser);

	EXPECT_EQ(dst.allowedDifficulties, src.allowedDifficulties);
}

TEST(QuestLimiterJsonTest, ScrollsRoundTrip)
{
	Rewardable::Limiter src;
	src.scrolls = { SpellID(SpellID::MAGIC_ARROW) };

	JsonNode node;
	JsonSerializer ser(nullptr, node);
	src.serializeJson(ser);
	node.setModScope(ModScope::scopeMap());

	Rewardable::Limiter dst;
	InstantIdentifierResolver resolver(*LIBRARY->identifiers());
	JsonDeserializer deser(nullptr, resolver, node);
	dst.serializeJson(deser);

	EXPECT_EQ(dst.scrolls, src.scrolls);
}

// Limiters written without primary skills, e.g. empty quests of old maps, require no primary skills
TEST(QuestLimiterJsonTest, MissingPrimarySkillsLoadAsZero)
{
	JsonNode node;
	node.Struct();

	Rewardable::Limiter dst;
	InstantIdentifierResolver resolver(*LIBRARY->identifiers());
	JsonDeserializer deser(nullptr, resolver, node);
	dst.serializeJson(deser);

	EXPECT_EQ(dst.primary, std::vector<si32>(GameConstants::PRIMARY_SKILLS, 0));
}

// The unrestricted default writes no field (avoids "[]" on every limiter).
TEST(QuestLimiterJsonTest, AllowedDifficultiesDefaultOmitted)
{
	Rewardable::Limiter src;
	ASSERT_TRUE(src.allowedDifficulties.allowsAll());

	JsonNode node;
	JsonSerializer ser(nullptr, node);
	src.serializeJson(ser);

	EXPECT_TRUE(node["allowedDifficulties"].isNull());
}

class QuestJsonRewardTest : public QuestTest {};

TEST_F(QuestJsonRewardTest, SeerRewardSurvivesVmapRoundTrip)
{
	// serializeJsonOptions is protected
	struct SeerProbe : public SeerHut
	{
		using SeerHut::SeerHut;
		using SeerHut::serializeJsonOptions;
	};

	auto s = seerLevel();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	// as loaded from H3M: reward only in the quest
	SeerProbe source(gameState().get());
	source.addQuest();
	source.getQuest().mission.heroLevel = 3;
	Rewardable::VisitInfo vinfo;
	vinfo.visitType = Rewardable::EEventType::EVENT_FIRST_VISIT;
	vinfo.reward.heroExperience = 100;
	source.getQuest().reward = vinfo;

	JsonNode written;
	JsonSerializer saver(nullptr, written);
	source.serializeJsonOptions(saver);
	ASSERT_EQ(written["quests"].Vector().size(), 1u);

	// load it back
	SeerProbe loaded(gameState().get());
	InstantIdentifierResolver resolver(*LIBRARY->identifiers());
	JsonDeserializer loader(nullptr, resolver, written);
	loaded.serializeJsonOptions(loader);
	ASSERT_EQ(loaded.allQuests().size(), 1u);
	ASSERT_TRUE(loaded.getQuest().reward.has_value());
	EXPECT_EQ(loaded.getQuest().reward->reward.heroExperience, 100);
}

TEST_F(QuestJsonRewardTest, SeerFromOldestVmapFormatHasQuestWithReward)
{
	struct SeerProbe : public SeerHut
	{
		using SeerHut::SeerHut;
		using SeerHut::serializeJsonOptions;
	};

	auto s = seerLevel();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	JsonNode options;
	options["quest"].Struct();
	options["reward"]["experience"].Integer() = 5000;

	SeerProbe loaded(gameState().get());
	InstantIdentifierResolver resolver(*LIBRARY->identifiers());
	JsonDeserializer loader(nullptr, resolver, options);
	loaded.serializeJsonOptions(loader);
	ASSERT_EQ(loaded.allQuests().size(), 1u);
	ASSERT_TRUE(loaded.getQuest().reward.has_value());
	EXPECT_EQ(loaded.getQuest().reward->reward.heroExperience, 5000);
}

TEST_F(QuestJsonRewardTest, SeerQuestsTakeRewardsStoredInRewardable)
{
	struct SeerProbe : public SeerHut
	{
		using SeerHut::SeerHut;
		using SeerHut::serializeJsonOptions;
	};

	auto s = seerLevel();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	JsonNode options;
	options["quests"].Vector().resize(2);
	options["rewardable"]["info"].Vector().resize(2);
	options["rewardable"]["info"].Vector()[0]["reward"]["heroExperience"].Integer() = 5000;
	options["rewardable"]["info"].Vector()[1]["reward"]["heroExperience"].Integer() = 7000;

	SeerProbe loaded(gameState().get());
	InstantIdentifierResolver resolver(*LIBRARY->identifiers());
	JsonDeserializer loader(nullptr, resolver, options);
	loaded.serializeJsonOptions(loader);
	ASSERT_EQ(loaded.allQuests().size(), 2u);
	ASSERT_TRUE(loaded.allQuests()[0]->reward.has_value());
	ASSERT_TRUE(loaded.allQuests()[1]->reward.has_value());
	EXPECT_EQ(loaded.allQuests()[0]->reward->reward.heroExperience, 5000);
	EXPECT_EQ(loaded.allQuests()[1]->reward->reward.heroExperience, 7000);
	EXPECT_TRUE(loaded.configuration.info.empty());
}
