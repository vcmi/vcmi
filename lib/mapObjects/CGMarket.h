/*
 * CGMarket.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "CGObjectInstance.h"
#include "IMarket.h"

class MarketInstanceConstructor;

class CGMarket : public CGObjectInstance, public IMarket
{
protected:
	const MarketInstanceConstructor * getMarketHandler() const;

public:
	CGMarket(IGameInfoCallback *cb);
	///IObjectInterface
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override; //open trading window
	void initObj(IGameRandomizer & gameRandomizer) override;//set skills for trade

	MetaString getPopupText(PlayerColor player) const override;
	MetaString getPopupText(const CGHeroInstance * hero) const override;

	///IMarket
	ObjectInstanceID getObjInstanceID() const override;
	int getMarketEfficiency() const override;
	int availableUnits(EMarketMode mode, int marketItemSerial) const override; //-1 if unlimited
	std::vector<TradeItemBuy> availableItemsIds(EMarketMode mode) const override;
	std::set<EMarketMode> availableModes() const override;
	double getMarketExchangeEffectiveness() const override;
	bool allowsSkillUpgrades() const override;
};

class DLL_LINKAGE CGBlackMarket : public CGMarket
{
public:
	using CGMarket::CGMarket;

	std::vector<ArtifactID> artifacts; //available artifacts
	/// Stock on the first day, set by the map. Missing and NONE entries are random. Not stored in saves
	std::vector<ArtifactID> startingArtifacts;

	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	void newTurn(IGameEventCallback & gameEvents, IGameRandomizer & gameRandomizer) const override; //reset artifacts for black market every month
	void markFixedArtifacts(IGameRandomizer & gameRandomizer) const override;
	std::vector<TradeItemBuy> availableItemsIds(EMarketMode mode) const override;
	MetaString getPopupText(PlayerColor player) const override;
	std::vector<Component> getPopupComponents(PlayerColor player) const override;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGMarket&>(*this);
		h & artifacts;
	}

protected:
	void serializeJsonOptions(JsonSerializeFormat & handler) override;
};

class DLL_LINKAGE CGUniversity : public CGMarket
{
public:
	using CGMarket::CGMarket;

	std::string getSpeechTranslated() const;

	std::vector<TradeItemBuy> skills; //available skills
	/// If not empty, skills set by the map from which the offer is rolled on start of the game. Not stored in saves
	std::set<SecondarySkill> possibleSkills;

	std::vector<TradeItemBuy> availableItemsIds(EMarketMode mode) const override;
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override; //open window
	std::vector<Component> getPopupComponents(PlayerColor player) const override;
	bool wasVisited (PlayerColor player) const override;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGMarket&>(*this);
		h & skills;
	}

protected:
	void serializeJsonOptions(JsonSerializeFormat & handler) override;
};
