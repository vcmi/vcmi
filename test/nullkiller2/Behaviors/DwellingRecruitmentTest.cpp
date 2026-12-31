/*
 * DwellingRecruitmentTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "AI/Nullkiller2/AIUtility.h"
#include "AI/Nullkiller2/Engine/PriorityEvaluator.h"

#include "mock/TinyH3MBuilder.h"
#include "nullkiller2/NullkillerTest.h"

#include "lib/CCreatureHandler.h"
#include "lib/CPlayerState.h"
#include "lib/battle/CombatValue.h"
#include "lib/callback/IClient.h"
#include "lib/mapObjects/CGDwelling.h"
#include "lib/mapObjects/CGHeroInstance.h"
#include "lib/networkPacks/PacksForServer.h"

namespace
{
const PlayerColor PLAYER(0);
const CreatureID DRAGON(133); ///< crystal dragon

/// Applies requests that change army of the hero and records them
class RecordingClient : public IClient
{
public:
	std::optional<BattleAction> makeSurrenderRetreatDecision(PlayerColor, const BattleID &, const BattleStateInfoForRetreat &) override
	{
		return std::nullopt;
	}

	int sendRequest(const CPackForServer & request, PlayerColor, bool) override
	{
		if(const auto * disband = dynamic_cast<const DisbandCreature *>(&request))
		{
			dismissed.push_back(disband->pos);
			hero->eraseStack(disband->pos);
		}
		if(const auto * recruit = dynamic_cast<const RecruitCreatures *>(&request))
		{
			recruited.emplace_back(recruit->crid, recruit->amount);
			hero->addToSlot(hero->getSlotFor(recruit->crid), recruit->crid, recruit->amount);
		}
		return ++requestID;
	}

	CGHeroInstance * hero = nullptr;
	std::vector<SlotID> dismissed;
	std::vector<std::pair<CreatureID, int>> recruited;

private:
	int requestID = 0;
};

class Nullkiller2_Behaviors_DwellingRecruitment : public NullkillerTest
{
protected:
	/// Hero without free slots and own dwelling with five dragons; the second stack is the weakest one
	void startGame(uint16_t weakestCount = 1, uint16_t otherCount = 100)
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder
			.size(36, false)
			.playerActive(PLAYER)
			.hero({5, 5, 0}, HeroTypeID(0), PLAYER)
			.heroGarrison({
				{CreatureID(2), otherCount}, {CreatureID(0), weakestCount}, {CreatureID(4), otherCount}, {CreatureID(6), otherCount},
				{CreatureID(8), otherCount}, {CreatureID(10), otherCount}, {CreatureID(12), otherCount}})
			.dwelling({15, 15, 0}, MapObjectSubID(0), PLAYER);
		startWithMap(std::move(builder));
		revealMap(PLAYER);

		hero = findHeroByOwner(PLAYER);
		dwelling = findFirst<CGDwelling>();
		ASSERT_NE(hero, nullptr);
		ASSERT_NE(dwelling, nullptr);
		ASSERT_EQ(hero->stacksCount(), GameConstants::ARMY_SIZE);
		setStock(DRAGON, 5);

		client.hero = hero;
		gateway = makeGateway(PLAYER, &client);
	}

	void setStock(CreatureID creature, ui32 count)
	{
		dwelling->creatures = {{count, {creature}}};
	}

	/// Sets resources to exactly the price of given number of dragons
	void setFunds(int dragons)
	{
		gameState()->getPlayerState(PLAYER)->resources = DRAGON.toCreature()->getFullRecruitCost() * dragons;
	}

	bool shouldVisitDwelling() const
	{
		return NK2AI::shouldVisit(gateway->nullkiller.get(), hero, dwelling);
	}

	RecordingClient client;
	CGHeroInstance * hero = nullptr;
	CGDwelling * dwelling = nullptr;
	std::unique_ptr<NK2AI::AIGateway> gateway;
};
}

TEST_F(Nullkiller2_Behaviors_DwellingRecruitment, fullArmyReplacesWeakestStackWithDragons)
{
	ASSERT_NO_FATAL_FAILURE(startGame());
	setFunds(2);

	EXPECT_TRUE(shouldVisitDwelling());
	gateway->recruitCreatures(dwelling, hero);

	EXPECT_EQ(client.dismissed, std::vector<SlotID>{SlotID(1)});
	EXPECT_EQ(client.recruited, (std::vector<std::pair<CreatureID, int>>{{DRAGON, 2}}));
}

TEST_F(Nullkiller2_Behaviors_DwellingRecruitment, fullArmyKeepsStacksWorthMoreThanRecruits)
{
	ASSERT_NO_FATAL_FAILURE(startGame(10000, 10000));
	setFunds(1);

	EXPECT_FALSE(shouldVisitDwelling());
	gateway->recruitCreatures(dwelling, hero);

	EXPECT_TRUE(client.dismissed.empty());
	EXPECT_TRUE(client.recruited.empty());
}

TEST_F(Nullkiller2_Behaviors_DwellingRecruitment, fullArmyKeepsMoraleInsteadOfFewRecruits)
{
	ASSERT_NO_FATAL_FAILURE(startGame(1, 1000));
	setFunds(2);

	EXPECT_FALSE(shouldVisitDwelling()) << "dragons are worth more than the pikeman, but less than morale of an army of one faction";
	gateway->recruitCreatures(dwelling, hero);

	EXPECT_TRUE(client.dismissed.empty());
	EXPECT_TRUE(client.recruited.empty());
}

TEST_F(Nullkiller2_Behaviors_DwellingRecruitment, creaturesBoughtDuringVisitAreNotDismissed)
{
	ASSERT_NO_FATAL_FAILURE(startGame());
	setFunds(10);
	const CreatureID royalGriffin(5);
	dwelling->creatures = {{5, {royalGriffin}}, {5, {DRAGON}}};

	gateway->recruitCreatures(dwelling, hero);

	EXPECT_EQ(client.dismissed, std::vector<SlotID>{SlotID(1)});
	EXPECT_EQ(client.recruited, (std::vector<std::pair<CreatureID, int>>{{DRAGON, 5}})) << "griffins would take the only slot worth replacing";
}

// level 1 creatures are added without a recruitment window, so no stack is dismissed for them
TEST_F(Nullkiller2_Behaviors_DwellingRecruitment, fullArmyIgnoresFreeCreatures)
{
	ASSERT_NO_FATAL_FAILURE(startGame());
	setFunds(5);
	setStock(CreatureID(14), 1000);

	EXPECT_FALSE(shouldVisitDwelling());
}

TEST_F(Nullkiller2_Behaviors_DwellingRecruitment, dwellingIsValuedByAffordablePartOfItsStock)
{
	ASSERT_NO_FATAL_FAILURE(startGame());
	const NK2AI::RewardEvaluator evaluator(gateway->nullkiller.get());
	const auto dragonValue = LIBRARY->creh->getCombatValue().getAIValue(DRAGON.toCreature());

	setFunds(2);
	EXPECT_EQ(evaluator.getArmyReward(dwelling, hero, hero, true), 2 * dragonValue) << "stock of five must not become worthless";
	EXPECT_EQ(evaluator.getGoldCost(dwelling, hero, hero), 2 * DRAGON.toCreature()->getFullRecruitCost().marketValue());

	setFunds(0);
	EXPECT_EQ(evaluator.getArmyReward(dwelling, hero, hero, true), 0);
	EXPECT_EQ(evaluator.getGoldCost(dwelling, hero, hero), 0);
}
