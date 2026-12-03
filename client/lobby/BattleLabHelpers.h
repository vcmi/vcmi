/*
 * BattleLabHelpers.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/StartInfo.h"

namespace BattleLab
{
enum class PresetTier : int
{
	WEAK = 0,
	MEDIUM = 1,
	STRONG = 2,
	SUPER_STRONG = 3,
};

/// Rolls primary skills and up to 8 secondary skills from the hero's class up to heroLevel[side],
/// deterministically from seed. Leaves selectedHero and army untouched.
void rollHeroLevel(BattleOnlyModeStartInfo & setup, int side, uint32_t seed);

/// Computes total army AI value of side.
int64_t armyAiValue(const BattleOnlyModeStartInfo & setup, int side);

/// Computes resulting morale and luck values (base from army alignment/faction + skills + artifacts + modifier).
int computeMorale(const BattleOnlyModeStartInfo & setup, int side);
int computeLuck(const BattleOnlyModeStartInfo & setup, int side);

/// Applies a hero preset (level, rolled skills, spells, artifacts within budget) to side.
void applyHeroPreset(BattleOnlyModeStartInfo & setup, int side, PresetTier tier, uint32_t seed);

/// Applies an army preset (stacks whose total AI value targets the tier's budget) to side.
void applyArmyPreset(BattleOnlyModeStartInfo & setup, int side, PresetTier tier, uint32_t seed, FactionID factionHint = FactionID::ANY);

/// Fills both sides' armies to match targetAiValue (or the average / medium tier when targetAiValue <= 0).
void applyFairMatch(BattleOnlyModeStartInfo & setup, uint32_t seed, int64_t targetAiValue = 0);

/// Randomises unlocked fields of setup with seed.
void randomizeSetup(BattleOnlyModeStartInfo & setup, const std::array<bool, 2> & lockedSides, bool lockBattlefield, uint32_t seed);

/// Copies side `from` onto side `to` (preserves controllers).
void mirrorSide(BattleOnlyModeStartInfo & setup, int from, int to);

/// Swaps sides 0 and 1 (including controllers).
void swapSides(BattleOnlyModeStartInfo & setup);

/// Folder where user battle setup JSON files are saved/loaded.
boost::filesystem::path setupsDirectory();

/// Saves setup to <setupsDirectory>/<name>.json (sanitises name); returns saved file path.
boost::filesystem::path saveSetupFile(const BattleOnlyModeStartInfo & setup, const std::string & name);

/// Loads a setup JSON file into out. Throws std::runtime_error on failure.
void loadSetupFile(const boost::filesystem::path & file, BattleOnlyModeStartInfo & out);

/// Lists saved .json files in setupsDirectory() (plus shipped AI/python/bench/battles if reachable).
std::vector<boost::filesystem::path> listSetupFiles();
}
