/*
 * TinyH3MBuilderTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"

#include "../mock/TinyH3MBuilder.h"
#include "../mock/TinyMapGameTest.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/IGameSettings.h"
#include "../../lib/callback/EditorCallback.h"
#include "../../lib/callback/GameRandomizer.h"
#include "../../lib/campaign/CampaignState.h"
#include "../../lib/entities/hero/CHeroClass.h"
#include "../../lib/entities/hero/CHeroHandler.h"
#include "../../lib/entities/artifact/CArtifactInstance.h"
#include "../../lib/filesystem/CMemoryBuffer.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/army/CCommanderInstance.h"
#include "../../lib/mapObjects/Quest.h"
#include "../../lib/mapObjects/MiscObjects.h"
#include "../../lib/mapping/CMap.h"
#include "../../lib/mapping/CMapHeader.h"
#include "../../lib/mapping/MapFormat.h"
#include "../../lib/mapping/MapFormatH3M.h"

namespace
{
auto loadHeader(std::vector<uint8_t> bytes)
{
	CMemoryBuffer buf;
	buf.write(bytes.data(), static_cast<si64>(bytes.size()));
	buf.seek(0);

	// modName "core" so readLocalizedString -> mapRegisterLocalizedString can resolve mod language
	CMapLoaderH3M loader("TinyH3MBuilderTest", "core", "ASCII", &buf);
	return loader.loadMapHeader();
}

// Returned aggregate keeps the backing buffer and EditorCallback alive for the lifetime of the CMap.
struct LoadedMap
{
	std::unique_ptr<CMap>           map;
	std::unique_ptr<CMemoryBuffer>  stream;
	std::unique_ptr<EditorCallback> cb;
};

LoadedMap loadMap(std::vector<uint8_t> bytes)
{
	LoadedMap r;
	r.stream = std::make_unique<CMemoryBuffer>();
	r.stream->write(bytes.data(), static_cast<si64>(bytes.size()));
	r.stream->seek(0);
	// Same callback the mapeditor uses — provides the non-null IGameInfoCallback that
	// per-type object handlers (Keymaster / Border Guard / ...) assert on in their factory.
	r.cb = std::make_unique<EditorCallback>(nullptr);

	CMapLoaderH3M loader("TinyH3MBuilderTest", "core", "ASCII", r.stream.get());
	r.map = loader.loadMap(r.cb.get());
	r.cb->setMap(r.map.get());
	return r;
}
}

TEST(TinyH3MBuilderTest, TwoLevelMapHasTwoLayers)
{
	auto bytes = TinyH3M::TinyH3MBuilder(EMapFormat::ROE)
		.size(36, /*twoLevel*/ true)
		.name("TwoLevelROE")
		.buildAndDump("TwoLevelMapHasTwoLayers");

	auto header = loadHeader(std::move(bytes));
	ASSERT_NE(header, nullptr);
	EXPECT_EQ(header->mapLayers.size(), 2u);
}

TEST(TinyH3MBuilderTest, HotaAllowedDifficulties)
{
	// normal and expert only
	auto bytes = TinyH3M::TinyH3MBuilder(EMapFormat::HOTA)
		.hotaVersion(5)
		.size(36, /*twoLevel*/ false)
		.allowedDifficulties(0b01010)
		.buildAndDump("HotaAllowedDifficulties");

	auto header = loadHeader(std::move(bytes));
	ASSERT_NE(header, nullptr);
	const auto & allowed = header->allowedDifficulties;
	EXPECT_FALSE(allowed.contains(EMapDifficulty::EASY));
	EXPECT_TRUE(allowed.contains(EMapDifficulty::NORMAL));
	EXPECT_EQ(allowed.closest(EMapDifficulty::EASY), EMapDifficulty::NORMAL);
	EXPECT_EQ(allowed.closest(EMapDifficulty::HARD), EMapDifficulty::EXPERT);
	EXPECT_EQ(allowed.closest(EMapDifficulty::IMPOSSIBLE), EMapDifficulty::EXPERT);
	EXPECT_EQ(allowed.closest(EMapDifficulty::EXPERT), EMapDifficulty::EXPERT);
}

TEST(TinyH3MBuilderTest, HotaCombatRoundLimit)
{
	for(const int limit : {100, -1})
	{
		auto bytes = TinyH3M::TinyH3MBuilder(EMapFormat::HOTA)
			.combatRoundLimit(limit)
			.build();
		auto loaded = loadMap(std::move(bytes));
		ASSERT_NE(loaded.map, nullptr);
		EXPECT_EQ(loaded.map->getSettings().getInteger(EGameSettings::COMBAT_MAX_ROUNDS), limit);
	}
}

TEST(TinyH3MBuilderTest, EmptyROEFullLoad)
{
	auto bytes = TinyH3M::TinyH3MBuilder(EMapFormat::ROE)
		.size(36, /*twoLevel*/ false)
		.name("EmptyROEFull")
		.difficulty(EMapDifficulty::NORMAL)
		.buildAndDump("EmptyROEFullLoad");

	auto loaded = loadMap(std::move(bytes));
	ASSERT_NE(loaded.map, nullptr);
	EXPECT_EQ(loaded.map->width, 36);
	EXPECT_EQ(loaded.map->height, 36);
	EXPECT_EQ(loaded.map->levels(), 1);
	EXPECT_TRUE(loaded.map->getHeroesOnMap().empty());
}

TEST(TinyH3MBuilderTest, EmptySODFullLoad)
{
	auto bytes = TinyH3M::TinyH3MBuilder(EMapFormat::SOD)
		.size(36, /*twoLevel*/ false)
		.name("EmptySODFull")
		.difficulty(EMapDifficulty::NORMAL)
		.buildAndDump("EmptySODFullLoad");

	auto loaded = loadMap(std::move(bytes));
	ASSERT_NE(loaded.map, nullptr);
	EXPECT_EQ(loaded.map->width, 36);
	EXPECT_EQ(loaded.map->height, 36);
	EXPECT_EQ(loaded.map->levels(), 1);
	EXPECT_TRUE(loaded.map->getHeroesOnMap().empty());
}

TEST(TinyH3MBuilderTest, AllSupportedObjectsLoad)
{
	// One instance of every object kind the builder currently emits. Acceptance
	// bar is "CMapLoaderH3M::loadMap returns a non-null CMap" — per-type body
	// assertions live in dedicated tests.
	auto bytes = TinyH3M::TinyH3MBuilder(EMapFormat::SOD)
		.size(36, /*twoLevel*/ false)
		.name("AllObjects")
		.playerActive(PlayerColor(0))
		.randomTown ({ 5,  5, 0}, PlayerColor(0))
		.monster    ({10, 10, 0}, CreatureID(27), /*count*/ 7) // Gold Dragon
		.resource   ({11, 10, 0}, GameResID(GameResID::GOLD), /*amount*/ 1000)
		.artifact   ({12, 10, 0}, ArtifactID(7))               // Centaur Axe — first artifact with a map sprite
		.keymaster  ({15, 15, 0}, /*color*/ 0)
		.borderGuard({16, 15, 0}, /*color*/ 0)
		.borderGate ({17, 15, 0}, /*color*/ 0)
		.questGuard ({20, 20, 0})
		.seerHut    ({22, 22, 0})
		.buildAndDump("AllSupportedObjectsLoad");

	auto loaded = loadMap(std::move(bytes));
	ASSERT_NE(loaded.map, nullptr);
	EXPECT_EQ(loaded.map->width, 36);
	// 1 town + 1 monster + 1 resource + 1 artifact + 3 border + 1 quest guard + 1 seer = 9
	size_t live = 0;
	for(const auto & obj : loaded.map->objects)
		if(obj) ++live;
	EXPECT_EQ(live, 9u);
}

namespace
{
template<class T>
const T * findFirst(const CMap & map)
{
	for(const auto & obj : map.objects)
	{
		if(const auto * casted = dynamic_cast<const T *>(obj.get()))
			return casted;
	}
	return nullptr;
}

template<class T>
std::vector<const T *> findAll(const CMap & map)
{
	std::vector<const T *> out;
	for(const auto & obj : map.objects)
	{
		if(const auto * casted = dynamic_cast<const T *>(obj.get()))
			out.push_back(casted);
	}
	return out;
}
}

TEST(TinyH3MBuilderTest, HeroesPlacement)
{
	// Fixed hero (Orrin, type 0) owned by red, plus a random hero owned by blue.
	auto bytes = TinyH3M::TinyH3MBuilder(EMapFormat::SOD)
		.size(36, /*twoLevel*/ false)
		.name("HeroesPlacement")
		.playerActive(PlayerColor(0))
		.playerActive(PlayerColor(1))
		.hero      ({5, 5, 0}, HeroTypeID(0), PlayerColor(0))
		.randomHero({6, 6, 0}, PlayerColor(1))
		.buildAndDump("HeroesPlacement");

	auto loaded = loadMap(std::move(bytes));
	ASSERT_NE(loaded.map, nullptr);

	const auto heroes = findAll<CGHeroInstance>(*loaded.map);
	ASSERT_EQ(heroes.size(), 2u);

	const CGHeroInstance * fixed = nullptr;
	const CGHeroInstance * random = nullptr;
	for(const auto * h : heroes)
	{
		if(h->getOwner() == PlayerColor(0))
			fixed = h;
		else if(h->getOwner() == PlayerColor(1))
			random = h;
	}

	ASSERT_NE(fixed, nullptr);
	ASSERT_NE(random, nullptr);
	EXPECT_EQ(fixed->getHeroTypeID(), HeroTypeID(0));
	EXPECT_EQ(fixed->anchorPos(), int3(5, 5, 0));
	EXPECT_EQ(random->anchorPos(), int3(6, 6, 0));
	EXPECT_EQ(loaded.map->getObjectiveObjectFrom(fixed->anchorPos(), Obj::HERO), fixed);
}

class HotaHeroLevelTest : public TinyMapGameTest
{
protected:
	CGHeroInstance * startWithHero(const std::function<void(TinyH3M::TinyH3MBuilder &)> & configureHero)
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::HOTA);
		builder.hotaVersion(5)
			.size(36, /*twoLevel*/ false)
			.playerActive(PlayerColor(0))
			.hero({5, 5, 0}, HeroTypeID(0), PlayerColor(0));
		configureHero(builder);
		startWithMap(std::move(builder));
		return findHeroByOwner(PlayerColor(0));
	}
};

TEST_F(HotaHeroLevelTest, DefaultLevelDoesNotOverrideExperience)
{
	auto * hero = startWithHero([](auto & builder) { builder.heroExperience(40000); });
	ASSERT_NE(hero, nullptr);
	EXPECT_EQ(hero->exp, 40000);
	EXPECT_GT(hero->level, 1u);
}

TEST_F(HotaHeroLevelTest, ExplicitLevelInH3ExperienceOverflowRange)
{
	auto * hero = startWithHero([](auto & builder) { builder.heroHotaLevel(100); });
	ASSERT_NE(hero, nullptr);
	EXPECT_EQ(hero->level, 100u);
	EXPECT_EQ(hero->exp, LIBRARY->heroh->reqExp(100));
}

TEST_F(HotaHeroLevelTest, CannotGainExperienceIsIndependentFromHeroLevel)
{
	auto * hero = startWithHero([](auto & builder) { builder.heroHotaLevel(10).heroHotaCannotGainXP(true); });
	ASSERT_NE(hero, nullptr);
	EXPECT_EQ(hero->level, 10u);
	EXPECT_FALSE(hero->canGainExperience());
}

TEST_F(HotaHeroLevelTest, LevelAboveExperienceTable)
{
	auto * hero = startWithHero([](auto & builder) { builder.heroHotaLevel(30000).heroHotaAlwaysAddSkills(false); });
	ASSERT_NE(hero, nullptr);
	EXPECT_EQ(hero->level, 30000u);
	EXPECT_FALSE(hero->canGainExperience());
}

TEST_F(HotaHeroLevelTest, CommanderStartsAtHeroLevelWithRolledSkills)
{
	overrideSettingBeforeInit(EGameSettings::MODULE_COMMANDERS, true);
	auto * hero = startWithHero([](auto & builder) { builder.heroHotaLevel(10); });
	ASSERT_NE(hero, nullptr);
	const auto * commander = hero->getCommander();
	ASSERT_NE(commander, nullptr);
	EXPECT_EQ(commander->level, 10u);

	size_t learnedSkills = commander->specialSkills.size();
	for(auto skillLevel : commander->secondarySkills)
		learnedSkills += skillLevel;
	EXPECT_EQ(learnedSkills, 9u);
}

TEST_F(HotaHeroLevelTest, CommanderFollowsHeroAboveExperienceTable)
{
	overrideSettingBeforeInit(EGameSettings::MODULE_COMMANDERS, true);
	auto * hero = startWithHero([](auto & builder) { builder.heroHotaLevel(300).heroHotaAlwaysAddSkills(false); });
	ASSERT_NE(hero, nullptr);
	const auto * commander = hero->getCommander();
	ASSERT_NE(commander, nullptr);
	EXPECT_EQ(commander->level, 300u);
	EXPECT_FALSE(commander->gainsLevel());
}

TEST_F(HotaHeroLevelTest, MapLevelLimitCapsLevelsGainedFromExperience)
{
	auto * hero = startWithHero([](auto & builder) { builder.heroLevelLimit(5).heroExperience(40000); });
	ASSERT_NE(hero, nullptr);
	EXPECT_EQ(hero->level, 5u);
	EXPECT_FALSE(hero->gainsLevel());
	EXPECT_FALSE(hero->canGainExperience());
	EXPECT_EQ(hero->experienceToGainLevels(1), 0u);
}

TEST_F(HotaHeroLevelTest, ExplicitLevelAboveMapLimitRollsSkillsOnlyUpToLimit)
{
	overrideSettingBeforeInit(EGameSettings::MODULE_COMMANDERS, true);
	auto * hero = startWithHero([](auto & builder) { builder.heroLevelLimit(5).heroHotaLevel(10); });
	ASSERT_NE(hero, nullptr);
	EXPECT_EQ(hero->level, 10u);

	int primarySkillsGained = 0;
	for(auto skill : PrimarySkill::ALL_SKILLS())
		primarySkillsGained += hero->getBasePrimarySkillValue(skill) - hero->getHeroClass()->primarySkillInitial[skill.getNum()];
	EXPECT_EQ(primarySkillsGained, 4);

	const auto * commander = hero->getCommander();
	ASSERT_NE(commander, nullptr);
	EXPECT_EQ(commander->level, 10u);

	size_t learnedSkills = commander->specialSkills.size();
	for(auto skillLevel : commander->secondarySkills)
		learnedSkills += skillLevel;
	EXPECT_EQ(learnedSkills, 4u);
}

TEST_F(HotaHeroLevelTest, CampaignCrossoverKeepsLevelAndExperienceLock)
{
	auto * hero = startWithHero([](auto & builder) { builder.heroHotaLevel(10).heroHotaCannotGainXP(true); });
	ASSERT_NE(hero, nullptr);

	auto carried = CampaignState::crossoverDeserialize(CampaignState::crossoverSerialize(hero), map());
	GameRandomizer randomizer(*gameState());
	carried->initHero(randomizer);

	EXPECT_EQ(carried->level, 10u);
	EXPECT_EQ(carried->exp, hero->exp);
	EXPECT_FALSE(carried->canGainExperience());
}

TEST(TinyH3MBuilderTest, SpellScrollLoads)
{
	// SpellID 15 = Magic Arrow (always available, no expansion required).
	const SpellID spell{15};

	auto bytes = TinyH3M::TinyH3MBuilder(EMapFormat::SOD)
		.size(36, /*twoLevel*/ false)
		.name("ScrollMagicArrow")
		.scroll({10, 10, 0}, spell)
		.buildAndDump("SpellScrollLoads");

	auto loaded = loadMap(std::move(bytes));
	ASSERT_NE(loaded.map, nullptr);

	const auto * scroll = findFirst<CGArtifact>(*loaded.map);
	ASSERT_NE(scroll, nullptr);
	EXPECT_EQ(scroll->anchorPos(), int3(10, 10, 0));

	const auto * inst = scroll->getArtifactInstance();
	ASSERT_NE(inst, nullptr);
	EXPECT_EQ(inst->getScrollSpellID(), spell);
}

TEST(TinyH3MBuilderTest, HeroCustomisation)
{
	// Hero with garrison, experience, primary skills, and a backpack artifact.
	auto bytes = TinyH3M::TinyH3MBuilder(EMapFormat::SOD)
		.size(36, /*twoLevel*/ false)
		.name("HeroCustom")
		.playerActive(PlayerColor(0))
		.hero({5, 5, 0}, HeroTypeID(0), PlayerColor(0))
		.heroGarrison({{CreatureID(0), 10}, {CreatureID(1), 5}}) // 10 pikemen + 5 archers
		.heroExperience(40000)                                    // ~level 5
		.heroPrimary(5, 3, 1, 2)
		.heroBackpack({ArtifactID(7)})                            // Centaur Axe in backpack
		.buildAndDump("HeroCustomisation");

	auto loaded = loadMap(std::move(bytes));
	ASSERT_NE(loaded.map, nullptr);

	const auto * hero = findFirst<CGHeroInstance>(*loaded.map);
	ASSERT_NE(hero, nullptr);
	EXPECT_EQ(hero->exp, 40000);
	// Garrison: 7 slots, first two populated.
	EXPECT_TRUE(hero->hasStackAtSlot(SlotID(0)));
	EXPECT_TRUE(hero->hasStackAtSlot(SlotID(1)));
	EXPECT_EQ(hero->getStackCount(SlotID(0)), 10);
	EXPECT_EQ(hero->getStackCount(SlotID(1)), 5);
}

TEST(TinyH3MBuilderTest, DimensionDoorHeroLoadout)
{
	// SpellID 8 = Dimension Door. Keep this tiny generated map as an in-repo
	// DD fixture foundation instead of relying only on external test maps.
	const SpellID dimensionDoor{8};

	auto bytes = TinyH3M::TinyH3MBuilder(EMapFormat::SOD)
		.size(36, /*twoLevel*/ false)
		.name("DimensionDoorHero")
		.playerActive(PlayerColor(0))
		.hero({5, 5, 0}, HeroTypeID(0), PlayerColor(0))
		.heroPrimary(10, 10, 10, 50)
		.heroSecondarySkills({{SecondarySkill::AIR_MAGIC, 3}})
		.heroEquipped({{ArtifactPosition::SPELLBOOK, ArtifactID::SPELLBOOK}})
		.heroSpells({dimensionDoor})
		.buildAndDump("DimensionDoorHeroLoadout");

	auto loaded = loadMap(std::move(bytes));
	ASSERT_NE(loaded.map, nullptr);

	const auto * hero = findFirst<CGHeroInstance>(*loaded.map);
	ASSERT_NE(hero, nullptr);
	EXPECT_TRUE(hero->hasSpellbook());
	EXPECT_TRUE(hero->spellbookContainsSpell(dimensionDoor));
	EXPECT_EQ(hero->getSecSkillLevel(SecondarySkill::AIR_MAGIC), 3);
}

TEST(TinyH3MBuilderTest, KillCreatureQuest)
{
	// Monster + quest guard that targets the monster's wire identifier.
	TinyH3M::TinyH3MBuilder b(EMapFormat::SOD);
	b.size(36).name("KillQuest")
		.playerActive(PlayerColor(0))
		.hero({5, 5, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({10, 10, 0}, CreatureID(27), 3); // Gold Dragons
	const auto target = b.lastHandle();
	ASSERT_NE(target.wireIdentifier, 0u);

	b.questGuard({15, 15, 0}, TinyH3M::TinyH3MBuilder::missionKillCreature(target)
		.withLastDay(10)
		.withFirstVisitText("Slay the dragons"));

	auto loaded = loadMap(b.buildAndDump("KillCreatureQuest"));
	ASSERT_NE(loaded.map, nullptr);

	const auto * guard = findFirst<QuestGuard>(*loaded.map);
	ASSERT_NE(guard, nullptr);
	EXPECT_EQ(guard->getQuest().lastDay, 10);
	// Loader resolves the uint32 wire id to an ObjectInstanceID in afterRead;
	// the resolved target lives in quest.mission.destroyedObjects once mapping completes.
	EXPECT_FALSE(guard->getQuest().mission.destroyedObjects.empty());
}

class HotaAbandonedMineTest : public TinyMapGameTest
{
protected:
	const CGMine * startWithMine(CreatureID guard, int32_t minAmount, int32_t maxAmount)
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::HOTA);
		builder.hotaVersion(5)
			.size(36, /*twoLevel*/ false)
			.playerActive(PlayerColor(0))
			.abandonedMine({10, 10, 0}, guard, minAmount, maxAmount);
		startWithMap(std::move(builder));
		auto mines = findAll<CGMine>();
		return mines.size() == 1 ? mines.front() : nullptr;
	}
};

TEST_F(HotaAbandonedMineTest, CustomGuardsReplaceDefaultOnes)
{
	const auto * mine = startWithMine(CreatureID(CreatureID::IMP), 20, 30);
	ASSERT_NE(mine, nullptr);
	ASSERT_EQ(mine->stacksCount(), 1);
	EXPECT_EQ(mine->getCreature(SlotID(0))->getId(), CreatureID(CreatureID::IMP));
	EXPECT_GE(mine->getStackCount(SlotID(0)), 20);
	EXPECT_LE(mine->getStackCount(SlotID(0)), 30);
}

TEST_F(HotaAbandonedMineTest, DefaultGuardsWithoutCustomOnes)
{
	const auto * mine = startWithMine(CreatureID::NONE, 0, 0);
	ASSERT_NE(mine, nullptr);
	ASSERT_GT(mine->stacksCount(), 0);
	EXPECT_EQ(mine->getCreature(SlotID(0))->getId(), CreatureID(CreatureID::TROGLODYTES));
}
