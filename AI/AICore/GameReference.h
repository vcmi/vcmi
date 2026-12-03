/*
 * GameReference.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/constants/EntityIdentifiers.h"

class CCreature;
class CSpell;
class CSkill;
class CArtifact;
class CGTownInstance;

/// Plain-text facts about game entities from the loaded game data (mods included), for model opponents:
/// the data a player reads in the game's help screens. Names are short JSON keys, as in the turn summary.
namespace AICore::GameReference
{
/// Entity kinds lookup() takes
const std::vector<std::string> & lookupKinds();

/// The creature's abilities, one line each: its visible bonuses as the creature window describes them
std::vector<std::string> creatureAbilities(const CCreature & creature);
/// The creature a dwelling building of the town recruits, or nullptr if the building is not a dwelling
const CCreature * dwellingCreature(const CGTownInstance & town, const BuildingID & building);

std::string describeCreature(const CCreature & creature);
std::string describeSpell(const CSpell & spell);
std::string describeSkill(const CSkill & skill);
std::string describeArtifact(const CArtifact & artifact);
/// Cost, effects and requirements of a building of the town, with which requirements are not built yet
std::string describeBuilding(const CGTownInstance & town, const BuildingID & building);

/// Describes the entity of a kind (see lookupKinds) named by its JSON key (with or without mod scope) or its
/// name, in any case; buildings are looked up in the town, also as "#id". Returns why nothing matched otherwise
std::string lookup(const std::string & kind, const std::string & name, const CGTownInstance * town);
}
