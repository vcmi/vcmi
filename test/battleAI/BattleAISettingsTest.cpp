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
}
