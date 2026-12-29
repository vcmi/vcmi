/*
 * BlackMarketTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "GameStateTest.h"

#include "../../lib/entities/artifact/CArtifact.h"

class BlackMarketTest : public GameStateTest
{
};

TEST_F(BlackMarketTest, keepsFixedArtifacts)
{
	startTestGame();

	const ArtifactID fixed(7); // Centaur's Axe
	ASSERT_EQ(fixed.toArtifact()->aClass, EArtifactClass::ART_TREASURE);

	GameRandomizer randomizer(*gameState);
	for(int i = 0; i < 50; ++i)
	{
		const auto stock = randomizer.rollMarketArtifactSet({ArtifactID::NONE, fixed});
		ASSERT_EQ(stock.size(), 7u);
		EXPECT_EQ(stock[1], fixed);
		EXPECT_EQ(std::ranges::count(stock, fixed), 1) << "roll " << i;
		EXPECT_EQ(std::ranges::count(stock, ArtifactID::NONE), 0) << "roll " << i;
	}
}
