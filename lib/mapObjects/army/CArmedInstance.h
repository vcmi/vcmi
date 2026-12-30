/*
 * CArmedInstance.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "CCreatureSet.h"

#include "../CGObjectInstance.h"

#include "../../bonuses/BonusCache.h"
#include "../../bonuses/CBonusSystemNode.h"
#include "../../constants/Enumerations.h"

#include <vcmi/Entity.h>

class BattleInfo;
class CGameState;
class JsonSerializeFormat;

class DLL_LINKAGE CArmedInstance: public CGObjectInstance, public CBonusSystemNode, public CCreatureSet, public IConstBonusProvider
{
private:
	BonusValueCache alignmentMix;

	/// Returns true if creatures of this alignment can be mixed with others without morale penalty
	bool canMixAlignment(EAlignment alignment) const;

protected:
	virtual CBonusSystemNode & whereShouldBeAttached(CGameState & gs);
	virtual CBonusSystemNode & whatShouldBeAttached();

public:
	BattleInfo * battle; //set to the current battle, if engaged

	void randomizeArmy(FactionID type);
	virtual void updateMoraleBonusFromArmy();

	/// Returns true if some creatures can be mixed without morale penalty. Unlike hasBonusOfType() takes no memory for its cache
	bool hasTroopMixingBonus() const { return alignmentMix.hasBonus(); }

	void armyChanged() override;
	CArmedInstance * getArmy() final
	{
		return this;
	}
	const CArmedInstance * getArmy() const final
	{
		return this;
	}

	//////////////////////////////////////////////////////////////////////////
	//IConstBonusProvider
	const IBonusBearer * getBonusBearer() const override;

	void attachToBonusSystem(CGameState & gs) override;
	void detachFromBonusSystem(CGameState & gs) override;
	void restoreBonusSystem(CGameState & gs) override;

	/// Links units to this army, for armies that were deserialized outside of game state loading
	void attachUnitsToArmy();
	//////////////////////////////////////////////////////////////////////////

	CArmedInstance(IGameInfoCallback * cb);
	CArmedInstance(IGameInfoCallback * cb, BonusNodeType nodeType, bool isHypothetic);

	PlayerColor getOwner() const override
	{
		return this->tempOwner;
	}

	TerrainId getCurrentTerrain() const;

	/// Units can be added to this army and rearranged within it, but not removed from it
	virtual bool isLocked() const;

	/// Object name, id and position, to identify this army in error messages
	std::string describeArmy() const;

	void serializeJsonOptions(JsonSerializeFormat & handler) override;

	template<typename Handler>
	void serialize(Handler & h)
	{
		h & static_cast<CGObjectInstance &>(*this);
		h & static_cast<CBonusSystemNode &>(*this);
		h & static_cast<CCreatureSet &>(*this);

		if(!h.saving && h.loadingGamestate)
			attachUnitsToArmy();
	}
};
