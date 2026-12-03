/*
 * BattleOnlyMap.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

class BattleOnlyModeStartInfo;

/// Map on which battle-only mode is played, not shown in the scenario list
namespace BattleOnlyMap
{
/// Builds map with heroes, armies and battlefield of the start info, writes it to a per-process file in the user data directory, and returns its resource URI
std::string write(const BattleOnlyModeStartInfo & startInfo);
/// Removes the per-process map file written by write(), if it exists
void cleanup();
}
