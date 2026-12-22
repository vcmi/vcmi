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
	/// Casts with the best direct effect that are evaluated with the following action of the active unit, 0 for all
	size_t topCasts = 0;
	/// Best attacks that are evaluated also as attacks after waiting, -1 for all
	int waitedAttacks = -1;
	/// Whether movement towards enemies that are unreachable this turn is evaluated for units that can attack
	bool moveTowardsUnreachableWithAttack = true;
	/// Number of turns checked for positions that block stronger allied units, 0 disables the check
	int blockingCheckTurns = 2;
	/// Whether damage between all units is estimated again after a simulated cast, and not only of units it changed
	bool recomputeAllDamageAfterCast = true;
	/// Strength of our army against the enemy one above which settings of the lowest difficulty are used, 0 disables it
	double lopsidedStrengthRatio = 0;

	/// Settings of given AI type ("enemy", "neutral" or "autocombat") for given game difficulty
	static BattleAISettings load(const std::string & aiType, int difficulty);
};
