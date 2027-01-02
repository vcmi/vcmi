/*
 * CGCreatureSizeTest.cpp, part of VCMI engine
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

#include "../../lib/CCreatureHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/IGameSettings.h"
#include "../../lib/callback/GameRandomizer.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/mapObjectConstructors/AObjectTypeHandler.h"
#include "../../lib/mapObjectConstructors/CObjectClassesHandler.h"
#include "../../lib/mapObjects/CGCreature.h"
#include "../../lib/mapping/CMap.h"

namespace
{
const CreatureID pikeman(0);
}

class CGCreatureSizeTest : public TinyMapGameTest
{
protected:
	void startWithPikemen(uint16_t count, std::optional<int32_t> guardedValue)
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::HOTA);
		builder.hotaVersion(5)
			.size(36, false)
			.playerActive(PlayerColor(0))
			.hero({5, 5, 0}, HeroTypeID(0), PlayerColor(0))
			.monster({10, 10, 0}, pikeman, count);
		if(guardedValue)
			builder.monsterGuardedValue(*guardedValue);
		startWithMap(std::move(builder));
	}

	int pikemenCount() const
	{
		return gameState()->getMap().getObjects<CGCreature>().front()->getStack(SlotID(0)).getCount();
	}
};

TEST_F(CGCreatureSizeTest, sizeIsDefinedByValueOfGuardedObjects)
{
	startWithPikemen(0, 7000);
	// (7000 - 500) * 1.5 + (7000 - 5000) = 11750
	EXPECT_EQ(pikemenCount(), 11750 / pikeman.toCreature()->getAIValue());
}

TEST_F(CGCreatureSizeTest, lowGuardedValueStillCreatesMonster)
{
	startWithPikemen(0, 500);
	EXPECT_EQ(pikemenCount(), 1);
}

TEST_F(CGCreatureSizeTest, extremeGuardedValueIsLimitedByGrowthCap)
{
	startWithPikemen(0, 999999); // highest value found in existing maps
	EXPECT_EQ(pikemenCount(), gameState()->getSettings().getInteger(EGameSettings::CREATURES_WEEKLY_GROWTH_CAP));
}

TEST_F(CGCreatureSizeTest, guardedValueIsIgnoredWithoutFlag)
{
	startWithPikemen(33, std::nullopt);
	EXPECT_EQ(pikemenCount(), 33);
}

TEST_F(CGCreatureSizeTest, randomCreatureIsSelectedToMatchValue)
{
	startWithPikemen(1, std::nullopt);
	GameRandomizer randomizer(*gameState());

	for(int i = 0; i < 100; ++i)
	{
		const auto * creature = randomizer.rollCreatureForAIValue(std::nullopt, 10000, true).toCreature();
		const int amount = 10000 / creature->getAIValue();
		EXPECT_GE(amount, (creature->getAdvMapAmountMin() + creature->getAdvMapAmountMax()) / 2) << creature->getJsonKey();
	}

	// not enough even for one creature of 7th tier, but monster of this tier is required
	EXPECT_EQ(randomizer.rollCreatureForAIValue(7, 1, true).toCreature()->getLevel(), 7);
}
