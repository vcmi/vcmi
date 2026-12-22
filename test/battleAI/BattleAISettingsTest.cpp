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
}
