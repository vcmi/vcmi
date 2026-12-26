/*
 * TownRelatedAdventureSpellEffect.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "AdventureSpellEffect.h"

class CGTownInstance;
class CSpell;
struct MapObjectSelectDialog;
class MetaString;

namespace spells
{
namespace adventure
{	
class TownRelatedAdventureSpellEffect : public IAdventureSpellEffect
{
protected:
	const CSpell * owner;
	bool allowTownSelection;
	bool skipOccupiedTowns;

	explicit TownRelatedAdventureSpellEffect(const CSpell * owner, bool allowTownSelection, bool skipOccupiedTowns);
	std::vector<const CGTownInstance *> getPlayerTeamTowns(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const;

	virtual bool shouldOfferTownInDialog(const CGTownInstance * town) const;
	virtual void configureDialogTitleAndDescription(MetaString & title, MetaString & description) const = 0;
	virtual ESpellCastResult beginCastExtraChecks(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters, const std::vector<const CGTownInstance *> & towns) const;
	virtual ESpellCastResult onNoTownToSelect(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const;

public:
	ESpellCastResult beginCast(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters, const AdventureSpellMechanics & mechanics) const override;
	bool occupiedTownsSkipped() const { return skipOccupiedTowns; }

	/// Town closest to the position in the xy plane; on a tie, the town with the lower object ID
	static const CGTownInstance * findNearestTown(const int3 & position, const std::vector<const CGTownInstance *> & pool);
};
}
}
