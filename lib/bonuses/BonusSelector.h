/*
 * BonusSelector.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "Bonus.h"

class CSelector : std::function<bool(const Bonus*)>
{
	using TBase = std::function<bool(const Bonus*)>;
public:
	CSelector() = default;
	template<typename T>
	CSelector(const T &t,	//SFINAE trick -> include this c-tor in overload resolution only if parameter is class
							//(includes functors, lambdas) or function. Without that VC is going mad about ambiguities.
		typename std::enable_if_t < std::is_class_v<T> || std::is_function_v<T> > *dummy = nullptr)
		: TBase(t)
	{}

	CSelector(std::nullptr_t)
	{}

	CSelector And(CSelector rhs) const
	{
		//lambda may likely outlive "this" (it can be even a temporary) => we copy the OBJECT (not pointer)
		auto thisCopy = *this;
		return [thisCopy, rhs](const Bonus *b) mutable { return thisCopy(b) && rhs(b); };
	}
	CSelector Or(CSelector rhs) const
	{
		auto thisCopy = *this;
		return [thisCopy, rhs](const Bonus *b) mutable { return thisCopy(b) || rhs(b); };
	}

	CSelector Not() const
	{
		auto thisCopy = *this;
		return [thisCopy](const Bonus *b) mutable { return !thisCopy(b); };
	}

	bool operator()(const Bonus *b) const
	{
		return TBase::operator()(b);
	}

	operator bool() const
	{
		return !!static_cast<const TBase&>(*this);
	}
};

template<typename T>
class CSelectFieldEqual
{
	T Bonus::*ptr;

public:
	CSelectFieldEqual(T Bonus::*Ptr)
		: ptr(Ptr)
	{
	}

	CSelector operator()(const T &valueToCompareAgainst) const
	{
		auto ptr2 = ptr; //We need a COPY because we don't want to reference this (might be outlived by lambda)
		return [ptr2, valueToCompareAgainst](const Bonus *bonus)
		{
			return bonus->*ptr2 == valueToCompareAgainst;
		};
	}
};

class CWillLastTurns
{
	int turnsRequested;
public:
	CWillLastTurns(int turnsRequested):
		turnsRequested(turnsRequested)
	{}

	bool operator()(const Bonus *bonus) const
	{
		return turnsRequested <= 0					//every present effect will last zero (or "less") turns
			|| !Bonus::NTurns(bonus) //so do every not expriing after N-turns effect
			|| bonus->turnsRemain > turnsRequested;
	}
};

class CWillLastDays
{
	int daysRequested;

public:
	CWillLastDays(int daysRequested):
		daysRequested(daysRequested)
	{}

	bool operator()(const Bonus *bonus) const
	{
		if(daysRequested <= 0 || Bonus::Permanent(bonus) || Bonus::OneBattle(bonus))
			return true;
		else if(Bonus::OneDay(bonus))
			return false;
		else if(Bonus::NDays(bonus) || Bonus::OneWeek(bonus))
		{
			return bonus->turnsRemain > daysRequested;
		}
		return false; // TODO: ONE_WEEK need support for turnsRemain, but for now we'll exclude all unhandled durations
	}
};


namespace Selector
{
	extern DLL_LINKAGE const CSelectFieldEqual<BonusType> & type();
	extern DLL_LINKAGE const CSelectFieldEqual<BonusSubtypeID> & subtype();
	extern DLL_LINKAGE const CSelectFieldEqual<BonusSource> & sourceType();
	extern DLL_LINKAGE const CSelectFieldEqual<BonusLimitEffect> & effectRange();
	CWillLastTurns DLL_LINKAGE turns(int turns);
	CWillLastDays DLL_LINKAGE days(int days);

	CSelector DLL_LINKAGE typeSubtype(BonusType Type, BonusSubtypeID Subtype);
	CSelector DLL_LINKAGE source(BonusSource source, BonusSourceID sourceID);
	CSelector DLL_LINKAGE sourceTypeSel(BonusSource source);

	/// Selects bonuses that amplify bonuses of specified source type.
	/// If sourceID is empty, only source type is checked
	/// If sourceID is set, bonus must either declare this exact source ID, or declare no source ID at all
	CSelector DLL_LINKAGE targetSource(BonusSource source, BonusSourceID sourceID = BonusSourceID());

	CSelector DLL_LINKAGE valueType(BonusValueType valType);
	/// Selects independent min and max bonuses, which limit total value instead of adding to it
	CSelector DLL_LINKAGE valueLimit();
	CSelector DLL_LINKAGE typeSubtypeValueType(BonusType Type, BonusSubtypeID Subtype, BonusValueType valType);

	/// Selects bonuses that are removed together with the given one, e.g. by dispel
	CSelector DLL_LINKAGE removedWith(const Bonus & removed);

	/**
	 * Selects all bonuses
	 * Usage example: Selector::all.And(<functor>).And(<functor>)...)
	 */
	extern DLL_LINKAGE CSelector all;

	/**
	 * Selects nothing
	 * Usage example: Selector::none.Or(<functor>).Or(<functor>)...)
	 */
	extern DLL_LINKAGE CSelector none;
}
