/*
 * StartingHeroTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../mock/TinyMapGameTest.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/entities/artifact/CArtifact.h"
#include "../../lib/entities/artifact/CArtifactInstance.h"
#include "../../lib/mapping/CMap.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/networkPacks/PacksForClient.h"

class StartingHeroTest : public TinyMapGameTest
{
protected:
	const PlayerColor player = PlayerColor(0);
	const int3 townPos = int3(10, 10, 0);

	const Services * gameServices() override { return LIBRARY; }

	TinyH3M::TinyH3MBuilder mapWithMainTown()
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder.size(36, false)
			.playerActive(player)
			.playerMainTown(player, townPos, true)
			.town(townPos, FactionID::CASTLE, player);
		return builder;
	}

	/// Defeated hero returns to the pool, where each hero type has a single place
	void expectHeroReturnsToPool(CGHeroInstance * hero)
	{
		const HeroTypeID type = hero->getHeroTypeID();
		EXPECT_EQ(map()->tryGetFromHeroPool(type), nullptr) << "hero is both on map and in the pool";

		RemoveObject defeat(hero->id, PlayerColor::NEUTRAL);
		gameState()->apply(defeat);
		EXPECT_EQ(map()->tryGetFromHeroPool(type), hero);
	}
};

TEST_F(StartingHeroTest, heroIsGeneratedInMainTown)
{
	startWithMap(mapWithMainTown());

	auto * town = findAll<CGTownInstance>().front();
	ASSERT_NE(town->getVisitingHero(), nullptr);
	EXPECT_EQ(town->getVisitingHero()->getOwner(), player);
}

TEST_F(StartingHeroTest, heroIsNotGeneratedInMainTownThatAlreadyHasVisitingHero)
{
	auto builder = mapWithMainTown();
	builder.hero(townPos + int3(-1, 0, 0), HeroTypeID(0), player);
	startWithMap(std::move(builder));

	auto * town = findAll<CGTownInstance>().front();
	ASSERT_NE(town->getVisitingHero(), nullptr);
	EXPECT_EQ(town->getVisitingHero()->getHeroTypeID(), HeroTypeID(0));
	EXPECT_EQ(findAll<CGHeroInstance>().size(), 1);
}

/// Random hero on the map becomes the hero that was chosen by the player
class RandomHeroTest : public StartingHeroTest
{
protected:
	const HeroTypeID CHOSEN_HERO = HeroTypeID(0);

	void configurePlayer(PlayerSettings & settings) const override { settings.hero = CHOSEN_HERO; }
};

TEST_F(RandomHeroTest, randomHeroUsesSettingsFromMapHeader)
{
	const ArtifactID worn(7);
	const ArtifactID carried(8);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false)
		.playerActive(player)
		.predefinedHero(CHOSEN_HERO, 5000, {{ArtifactPosition::RIGHT_HAND, worn}}, {carried})
		.randomHero({5, 5, 0}, player);
	startWithMap(std::move(builder));

	auto * hero = findHeroByOwner(player);
	ASSERT_NE(hero, nullptr);
	EXPECT_EQ(hero->exp, 5000);
	ASSERT_NE(hero->getArt(ArtifactPosition::RIGHT_HAND), nullptr);
	EXPECT_EQ(hero->getArt(ArtifactPosition::RIGHT_HAND)->getTypeId(), worn);
	ASSERT_EQ(hero->artifactsInBackpack.size(), 1);
	EXPECT_EQ(hero->artifactsInBackpack.front().getArt()->getTypeId(), carried);
	expectHeroReturnsToPool(hero);
}

TEST_F(RandomHeroTest, randomHeroKeepsItsOwnSettings)
{
	const ArtifactID own(9);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false)
		.playerActive(player)
		.predefinedHero(CHOSEN_HERO, 5000, {{ArtifactPosition::RIGHT_HAND, ArtifactID(7)}}, {})
		.randomHero({5, 5, 0}, player)
		.heroExperience(20000)
		.heroBackpack({own});
	startWithMap(std::move(builder));

	auto * hero = findHeroByOwner(player);
	ASSERT_NE(hero, nullptr);
	EXPECT_EQ(hero->exp, 20000);
	EXPECT_EQ(hero->getArt(ArtifactPosition::RIGHT_HAND), nullptr);
	ASSERT_EQ(hero->artifactsInBackpack.size(), 1);
	EXPECT_EQ(hero->artifactsInBackpack.front().getArt()->getTypeId(), own);
	expectHeroReturnsToPool(hero);
}

/// Campaign heroes are placed on the map without taking the predefined hero from the pool
class HeroPlacedOverPredefinedOneTest : public StartingHeroTest
{
	void mapLoaded(CMap * loadedMap) override
	{
		StartingHeroTest::mapLoaded(loadedMap);

		auto predefined = std::make_shared<CGHeroInstance>(loadedMap->cb);
		predefined->setHeroType(HeroTypeID(0));
		loadedMap->addToHeroPool(predefined);
	}
};

TEST_F(HeroPlacedOverPredefinedOneTest, predefinedHeroDoesNotStayInPool)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false)
		.playerActive(player)
		.hero({5, 5, 0}, HeroTypeID(0), player);
	startWithMap(std::move(builder));

	auto * hero = findHeroByOwner(player);
	ASSERT_NE(hero, nullptr);
	expectHeroReturnsToPool(hero);
}

/// Heroes of battle only mode are fully described by the lobby, so they get no scenario bonus
class BattleOnlyStartTest : public StartingHeroTest
{
protected:
	void configurePlayer(PlayerSettings & settings) const override
	{
		settings.bonus = PlayerStartingBonus::ARTIFACT;
	}

	void mapLoaded(CMap * loadedMap) override
	{
		StartingHeroTest::mapLoaded(loadedMap);
		loadedMap->battleOnly = battleOnly;
	}

	int treasuresOfHero()
	{
		auto builder = mapWithMainTown();
		builder.hero(townPos + int3(-1, 0, 0), HeroTypeID(0), player);
		startWithMap(std::move(builder));

		const auto * hero = findAll<CGHeroInstance>().front();
		const auto isTreasure = [](const ArtSlotInfo & slot){ return slot.getArt() && slot.getArt()->getType()->aClass == EArtifactClass::ART_TREASURE; };
		return std::ranges::count_if(hero->artifactsInBackpack, isTreasure)
			+ std::ranges::count_if(hero->artifactsWorn, [&](const auto & slot){ return isTreasure(slot.second); });
	}

	bool battleOnly = false;
};

TEST_F(BattleOnlyStartTest, HeroGetsStartingArtifactInScenario)
{
	EXPECT_EQ(treasuresOfHero(), 1);
}

TEST_F(BattleOnlyStartTest, HeroGetsNoStartingArtifactInBattleOnlyMode)
{
	battleOnly = true;
	EXPECT_EQ(treasuresOfHero(), 0);
}
