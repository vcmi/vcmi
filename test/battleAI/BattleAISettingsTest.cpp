/*
 * BattleAISettingsTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "AI/BattleAI/BattleAISettings.h"

// load() returns defaults on invalid config, so values that differ from them are checked
TEST(BattleAISettingsTest, DifficultiesInheritBaseOfTheirType)
{
	for(const std::string type : {"enemy", "neutral", "autocombat"})
		for(int difficulty = 0; difficulty < 5; ++difficulty)
			EXPECT_EQ(BattleAISettings::load(type, difficulty).simulationTurns, 1) << type << " " << difficulty;

	const auto pawn = BattleAISettings::load("enemy", 0);
	EXPECT_EQ(pawn.topCasts, 1);
	EXPECT_EQ(pawn.waitedAttacks, 0);
	EXPECT_EQ(pawn.blockingCheckTurns, 0);
	EXPECT_FALSE(pawn.moveTowardsUnreachableWithAttack);
	EXPECT_FALSE(pawn.recomputeAllDamageAfterCast);
	EXPECT_DOUBLE_EQ(BattleAISettings::load("enemy", 1).lopsidedStrengthRatio, 4);
}

TEST(BattleAISettingsTest, FullStrengthFromRookAndInAutocombat)
{
	for(const std::string type : {"enemy", "neutral"})
	{
		const auto pawn = BattleAISettings::load(type, 0);
		const auto knight = BattleAISettings::load(type, 1);
		EXPECT_LT(pawn.spellCastChance, knight.spellCastChance) << type;
		EXPECT_LT(knight.spellCastChance, 100) << type;
	}

	const auto expectFullStrength = [](const std::string & type, int difficulty)
	{
		const auto settings = BattleAISettings::load(type, difficulty);
		EXPECT_EQ(settings.spellCastChance, 100) << type << " " << difficulty;
		EXPECT_EQ(settings.topCasts, 3) << type << " " << difficulty;
		EXPECT_EQ(settings.waitedAttacks, -1) << type << " " << difficulty;
		EXPECT_EQ(settings.lopsidedStrengthRatio, 0) << type << " " << difficulty;
	};

	for(int difficulty = 0; difficulty < 5; ++difficulty)
	{
		expectFullStrength("autocombat", difficulty);
		if(difficulty >= 2)
		{
			expectFullStrength("enemy", difficulty);
			expectFullStrength("neutral", difficulty);
		}
	}
}
