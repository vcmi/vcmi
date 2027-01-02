/*
 * BonusSelector.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "BonusSelector.h"

namespace Selector
{
	DLL_LINKAGE const CSelectFieldEqual<BonusType> & type()
	{
		static const CSelectFieldEqual<BonusType> stype(&Bonus::type);
		return stype;
	}

	DLL_LINKAGE const CSelectFieldEqual<BonusSubtypeID> & subtype()
	{
		static const CSelectFieldEqual<BonusSubtypeID> ssubtype(&Bonus::subtype);
		return ssubtype;
	}

	DLL_LINKAGE const CSelectFieldEqual<BonusSource> & sourceType()
	{
		static const CSelectFieldEqual<BonusSource> ssourceType(&Bonus::source);
		return ssourceType;
	}

	DLL_LINKAGE const CSelectFieldEqual<BonusLimitEffect> & effectRange()
	{
		static const CSelectFieldEqual<BonusLimitEffect> seffectRange(&Bonus::effectRange);
		return seffectRange;
	}

	DLL_LINKAGE CWillLastTurns turns(int turns)
	{
		return CWillLastTurns(turns);
	}

	DLL_LINKAGE CWillLastDays days(int days)
	{
		return CWillLastDays(days);
	}

	CSelector DLL_LINKAGE typeSubtype(BonusType Type, BonusSubtypeID Subtype)
	{
		return type()(Type).And(subtype()(Subtype));
	}

	CSelector DLL_LINKAGE source(BonusSource source, BonusSourceID sourceID)
	{
		return CSelectFieldEqual<BonusSource>(&Bonus::source)(source)
			.And(CSelectFieldEqual<BonusSourceID>(&Bonus::sid)(sourceID));
	}

	CSelector DLL_LINKAGE sourceTypeSel(BonusSource source)
	{
		return CSelectFieldEqual<BonusSource>(&Bonus::source)(source);
	}

	CSelector DLL_LINKAGE targetSource(BonusSource source, BonusSourceID sourceID)
	{
		auto bySourceType = CSelectFieldEqual<BonusSource>(&Bonus::targetSourceType)(source);

		if(!sourceID.hasValue())
			return bySourceType; // no source ID specified - filter by source type only

		CSelectFieldEqual<BonusSourceID> bySourceID(&Bonus::targetSourceID);
		return bySourceType.And(bySourceID(sourceID).Or(bySourceID(BonusSourceID())));
	}

	CSelector DLL_LINKAGE valueType(BonusValueType valType)
	{
		return CSelectFieldEqual<BonusValueType>(&Bonus::valType)(valType);
	}

	CSelector DLL_LINKAGE valueLimit()
	{
		return valueType(BonusValueType::INDEPENDENT_MIN).Or(valueType(BonusValueType::INDEPENDENT_MAX));
	}

	CSelector DLL_LINKAGE typeSubtypeValueType(BonusType Type, BonusSubtypeID Subtype, BonusValueType valType)
	{
		return type()(Type)
				.And(subtype()(Subtype))
				.And(valueType(valType));
	}

	CSelector DLL_LINKAGE removedWith(const Bonus & removed)
	{
		return CSelector([one = removed](const Bonus * b)
		{
			//compare everything but turnsRemain, limiter and propagator
			if(one.duration != b->duration
				|| one.type != b->type
				|| one.subtype != b->subtype
				|| one.source != b->source
				|| one.valType != b->valType
				|| one.effectRange != b->effectRange)
				return false;

			// getBonuses() returns only the strongest cast of a spell, so match all casts of that spell
			if(one.source == BonusSource::SPELL_EFFECT && one.type != BonusType::SPELL_CAST_COUNTER)
				return one.sid.as<SpellWithMasteryID>().getSpellID() == b->sid.as<SpellWithMasteryID>().getSpellID();

			return one.val == b->val && one.sid == b->sid;
		});
	}

	DLL_LINKAGE CSelector all([](const Bonus * b){return true;});
	DLL_LINKAGE CSelector none([](const Bonus * b){return false;});
}
