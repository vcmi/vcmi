/*
 * BattleAISettings.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

/// Settings of BattleAI that affect decision quality and speed. Loaded from
/// config/ai/battleai/battleai-settings.json for a type of AI and game difficulty
struct BattleAISettings
{
	bool useSpells = true;
	/// Rounds of combat simulated to evaluate an attack
	int simulationTurns = 2;
	/// Chance in percent to consider casting on a turn of our unit after the first one in a round
	int spellCastChance = 100;

	/// Settings of given AI type ("enemy", "neutral" or "autocombat") for given game difficulty
	static BattleAISettings load(const std::string & aiType, int difficulty);
};
