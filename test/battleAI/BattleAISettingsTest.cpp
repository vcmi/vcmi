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

// load() returns defaults on invalid config, so non-default values are checked
TEST(BattleAISettingsTest, DifficultiesInheritBaseOfTheirType)
{
	for(const std::string type : {"enemy", "neutral", "autocombat"})
	{
		const auto king = BattleAISettings::load(type, 4);
		EXPECT_EQ(king.simulationTurns, 10) << type;
		EXPECT_TRUE(king.useSpells) << type;

		EXPECT_EQ(BattleAISettings::load(type, 1).simulationTurns, 2) << type;
	}

	EXPECT_EQ(BattleAISettings::load("enemy", 0).spellCastChance, 0);
	EXPECT_EQ(BattleAISettings::load("enemy", 4).spellCastChance, 100);
	EXPECT_EQ(BattleAISettings::load("autocombat", 0).spellCastChance, 100) << "auto-combat plays at full strength on every difficulty";
	EXPECT_EQ(BattleAISettings::load("enemy", 0).topCasts, 1);
	EXPECT_EQ(BattleAISettings::load("enemy", 4).topCasts, 0);
	EXPECT_EQ(BattleAISettings::load("enemy", 2).waitedAttacks, 3);
	EXPECT_EQ(BattleAISettings::load("enemy", 4).waitedAttacks, -1);
	EXPECT_FALSE(BattleAISettings::load("enemy", 0).moveTowardsUnreachableWithAttack);
	EXPECT_TRUE(BattleAISettings::load("enemy", 2).moveTowardsUnreachableWithAttack);
	EXPECT_EQ(BattleAISettings::load("enemy", 2).blockingCheckTurns, 1);
	EXPECT_TRUE(BattleAISettings::load("autocombat", 0).recomputeAllDamageAfterCast);
	EXPECT_FALSE(BattleAISettings::load("enemy", 3).recomputeAllDamageAfterCast);
	EXPECT_DOUBLE_EQ(BattleAISettings::load("enemy", 4).lopsidedStrengthRatio, 4);
	EXPECT_DOUBLE_EQ(BattleAISettings::load("autocombat", 4).lopsidedStrengthRatio, 0);
}
