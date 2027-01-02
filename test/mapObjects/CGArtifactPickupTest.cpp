/*
 * CGArtifactPickupTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../quest/QuestTest.h"
#include "../mock/TinyH3MBuilder.h"

#include "../../lib/CPlayerState.h"
#include "../../lib/callback/GameRandomizer.h"
#include "../../lib/entities/artifact/CArtifact.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/MiscObjects.h"

namespace
{
using Condition = CGArtifact::PickupCondition;

const int3 heroPos(5, 5, 0);
const int3 artifactPos(6, 5, 0);
const ArtifactID centaurAxe(7);

// bits of artifact settings in HotA map
constexpr uint8_t FLAG_GUARDS = 1 << 0;
constexpr uint8_t FLAG_WISDOM = 1 << 1;
constexpr uint8_t FLAG_GOLD_2000 = 1 << 3;
constexpr uint8_t FLAG_GOLD_2500 = 1 << 4;
constexpr uint8_t FLAG_GOLD_3000 = 1 << 5;
}

class CGArtifactPickupTest : public QuestTest
{
protected:
	CGArtifact * artifact = nullptr;
	CGHeroInstance * hero = nullptr;

	void startWithArtifact(uint32_t pickupMode, uint8_t pickupFlags)
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::HOTA);
		builder.hotaVersion(5)
			.size(36, false)
			.playerActive(PlayerColor(0))
			.hero(heroPos, HeroTypeID(0), PlayerColor(0))
			.artifact(artifactPos, centaurAxe)
			.artifactPickup(pickupMode, pickupFlags);
		startWithMap(std::move(builder));

		artifact = findFirst<CGArtifact>();
		hero = findHeroAt(heroPos);
		ASSERT_NE(artifact, nullptr);
		ASSERT_NE(hero, nullptr);
	}

	ResourceSet & resources() const
	{
		return gameState()->getPlayerState(PlayerColor(0))->resources;
	}

	std::string lastMessage() const
	{
		const auto & windows = gameEvents().infoWindows;
		return windows.empty() ? "" : windows.back().text.toString(LIBRARY->staticTexts());
	}
};

TEST_F(CGArtifactPickupTest, HeroWithoutRequiredSkillIsRefused)
{
	startWithArtifact(2, FLAG_WISDOM);
	ASSERT_EQ(artifact->pickupCondition, Condition::WISDOM);
	hero->setSecSkillLevel(SecondarySkill::WISDOM, 0, ChangeValueMode::ABSOLUTE);

	visit(hero, artifact);

	EXPECT_TRUE(gameEvents().blockingDialogs.empty());
	EXPECT_NE(lastMessage().find("wise person"), std::string::npos) << lastMessage();
	EXPECT_FALSE(artifact->meetsPickupCondition(hero));

	hero->setSecSkillLevel(SecondarySkill::WISDOM, MasteryLevel::BASIC, ChangeValueMode::ABSOLUTE);
	visit(hero, artifact);

	EXPECT_TRUE(gameEvents().blockingDialogs.empty());
	EXPECT_EQ(gameEvents().infoWindows.back().components.front().type, ComponentType::ARTIFACT) << "artifact must be given for free";
}

TEST_F(CGArtifactPickupTest, PriceIsPaidOnlyAfterAcceptance)
{
	startWithArtifact(2, FLAG_GOLD_2500);
	ASSERT_EQ(artifact->pickupCondition, Condition::PRICE_MINOR);
	ASSERT_TRUE(artifact->pickupResource.hasValue());
	ASSERT_NE(artifact->pickupResource, GameResID(GameResID::GOLD));

	ResourceSet initial;
	initial[GameResID::GOLD] = 4000;
	initial[artifact->pickupResource] = 4;
	resources() = initial;

	visit(hero, artifact);
	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	EXPECT_NE(gameEvents().blockingDialogs.back().text.toString(LIBRARY->staticTexts()).find("2500 gold and 3"), std::string::npos);
	EXPECT_EQ(resources(), initial);

	answerDialog(hero, 0);
	EXPECT_EQ(resources(), initial);
	EXPECT_NE(lastMessage().find("refusal"), std::string::npos) << lastMessage();

	visit(hero, artifact);
	answerDialog(hero, 1);
	EXPECT_EQ(resources()[GameResID::GOLD], 1500);
	EXPECT_EQ(resources()[artifact->pickupResource], 1);
}

TEST_F(CGArtifactPickupTest, PlayerThatCanNotAffordPriceKeepsResources)
{
	startWithArtifact(2, FLAG_GOLD_2000);
	ResourceSet initial;
	initial[GameResID::GOLD] = 1999;
	resources() = initial;

	visit(hero, artifact);
	answerDialog(hero, 1);

	EXPECT_EQ(resources(), initial);
	EXPECT_NE(lastMessage().find("can't afford"), std::string::npos) << lastMessage();
}

TEST_F(CGArtifactPickupTest, GuardsMatchPriceOfArtifact)
{
	startWithArtifact(2, FLAG_GUARDS);
	EXPECT_EQ(artifact->pickupCondition, Condition::NONE) << "artifact with guards must have no other conditions";
	ASSERT_EQ(artifact->stacksCount(), 1);

	const auto & guards = artifact->getStack(SlotID(0));
	const int price = centaurAxe.toArtifact()->getPrice();
	const int creatureValue = guards.getCreature()->getAIValue();
	EXPECT_LE(creatureValue, price);
	EXPECT_LE(std::abs(guards.getCount() * creatureValue - price), creatureValue / 2 + 1);
}

TEST_F(CGArtifactPickupTest, RandomModeSelectsPriceByClass)
{
	startWithArtifact(1, 0);
	GameRandomizer randomizer(*gameState());

	std::set<Condition> rolled;
	for(int i = 0; i < 200; ++i)
	{
		artifact->clearSlots();
		artifact->pickupCondition = Condition::NONE;
		artifact->initObj(randomizer);
		rolled.insert(artifact->pickupCondition);
	}

	// treasure artifact always has the lowest price, and artifact with guards has no other conditions
	const std::set<Condition> expected = {Condition::NONE, Condition::WISDOM, Condition::LEADERSHIP, Condition::PRICE_TREASURE};
	EXPECT_EQ(rolled, expected);
}

TEST_F(CGArtifactPickupTest, FlagsAreIgnoredIfConditionsAreDisabled)
{
	startWithArtifact(0, FLAG_GOLD_3000);
	EXPECT_TRUE(artifact->possiblePickupConditions.empty());
	EXPECT_EQ(artifact->pickupCondition, Condition::NONE);
}
