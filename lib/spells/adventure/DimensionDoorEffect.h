/*
 * DimensionDoorEffect.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "AdventureSpellEffect.h"

struct TerrainTile;

class DimensionDoorEffect final : public AdventureSpellRangedEffect
{
	std::string cursor;
	std::string cursorGuarded;
	int movementPointsRequired;
	int movementPointsTaken;
	bool waterLandFailureTakesPoints;
	bool exposeFow;

public:
	DimensionDoorEffect(const CSpell * s, const JsonNode & config);

	int getMovementPointsRequired() const;
	int getMovementPointsTaken() const;
	bool doesWaterLandFailureTakePoints() const;
	bool doesExposeFogOfWar() const;
	bool isValidTargetFrom(const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & source, const int3 & destination) const final;
	/// Whether a hero can teleport between these tiles, not counting the range and the fog of war
	bool canLandOn(const TerrainTile & source, const TerrainTile & destination) const;

private:
	/// Whether the hero can stand on the destination tile after teleport, by the rule that applies to any movement of the hero
	static bool canHeroStandOn(const CGHeroInstance * hero, const TerrainTile & destination);

	bool canBeCastImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster) const final;
	bool canBeCastAtImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const final;
	ESpellCastResult applyAdventureEffects(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const final;
	void endCast(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const final;
	std::string getCursorForTarget(const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const final;
};
