/*
 * MiscObjects.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "IOwnableObject.h"
#include "army/CArmedInstance.h"
#include "../entities/artifact/CArtifactInstance.h"
#include "../ResourceSet.h"
#include "../texts/MetaString.h"

class CMap;
class UpgradeInfo;
class MineInstanceConstructor;

// This one teleport-specific, but has to be available everywhere in callbacks and netpacks
// For now it's will be there till teleports code refactored and moved into own file
using TTeleportExitsList = std::vector<std::pair<ObjectInstanceID, int3>>;

/// Legacy class, use CRewardableObject instead
class CTeamVisited: public CGObjectInstance
{
public:
	using CGObjectInstance::CGObjectInstance;

	std::set<PlayerColor> players; //players that visited this object

	bool wasVisited (const CGHeroInstance * h) const override;
	bool wasVisited(PlayerColor player) const override;
	bool wasVisited(const TeamID & team) const;
	void setPropertyDer(ObjProperty what, ObjPropertyID identifier) override;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGObjectInstance&>(*this);
		h & players;
	}
};

class DLL_LINKAGE CGSignBottle : public CGObjectInstance //signs and ocean bottles
{
public:
	using CGObjectInstance::CGObjectInstance;

	MetaString message;

	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	void initObj(IGameRandomizer & gameRandomizer) override;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGObjectInstance&>(*this);
		h & message;
	}
protected:
	void serializeJsonOptions(JsonSerializeFormat & handler) override;
};

class DLL_LINKAGE CGGarrison : public CArmedInstance, public IOwnableObject
{
public:
	using CArmedInstance::CArmedInstance;

	bool removableUnits;

	void initObj(IGameRandomizer & gameRandomizer) override;
	bool passableFor(PlayerColor color) const override;
	bool isLocked() const override;
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	void battleFinished(IGameEventCallback & gameEvents, const CGHeroInstance *hero, const BattleResult &result) const override;

	const IOwnableObject * asOwnable() const final;
	ResourceSet dailyIncome() const override;
	std::vector<CreatureID> providedCreatures() const override;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CArmedInstance&>(*this);
		h & removableUnits;
	}
protected:
	void serializeJsonOptions(JsonSerializeFormat & handler) override;
	void addAntimagicGarrisonBonus();

};

class DLL_LINKAGE CGArtifact : public CArmedInstance
{
	ArtifactInstanceID storedArtifact;
public:
	using CArmedInstance::CArmedInstance;

	/// Requirement for picking up the artifact
	enum class PickupCondition : int8_t
	{
		NONE,
		GUARDS, ///< defeat random guards, strength of which matches price of the artifact
		WISDOM,
		LEADERSHIP,
		PRICE_BY_CLASS, ///< one of the prices below, depending on class of the artifact
		PRICE_TREASURE,
		PRICE_MINOR,
		PRICE_MAJOR
	};

	MetaString message;

	/// Possible conditions from map file, one of which is rolled on start of the game. Not stored in saves
	std::vector<PickupCondition> possiblePickupConditions;
	PickupCondition pickupCondition = PickupCondition::NONE;
	/// Resource that has to be paid in addition to gold, if any
	GameResID pickupResource;

	/// Resources that player has to pay to pick up the artifact
	ResourceSet getPickupPrice() const;
	/// Returns true if hero has required skill or can afford the price of the artifact
	bool meetsPickupCondition(const CGHeroInstance * hero) const;

	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	void battleFinished(IGameEventCallback & gameEvents, const CGHeroInstance *hero, const BattleResult &result) const override;
	void blockingDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, int32_t answer, const JsonNode & visitState) const override;

	MetaString getObjectName() const override;
	MetaString getPopupText(PlayerColor player) const override;
	MetaString getPopupText(const CGHeroInstance * hero) const override;
	std::vector<Component> getPopupComponents(PlayerColor player) const override;

	void pick(IGameEventCallback & gameEvents, const CGHeroInstance * h) const;
	void initObj(IGameRandomizer & gameRandomizer) override;
	void pickRandomObject(IGameRandomizer & gameRandomizer) override;
	void markFixedArtifacts(IGameRandomizer & gameRandomizer) const override;

	BattleField getBattlefield() const override;

	ArtifactID getArtifactType() const;
	const CArtifactInstance * getArtifactInstance() const;
	void setArtifactInstance(const CArtifactInstance *);

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CArmedInstance&>(*this);
		h & message;
		h & storedArtifact;
		if(h.version >= Handler::Version::HOTA_MAP_FORMAT_EXTENSIONS_3)
		{
			h & pickupCondition;
			h & pickupResource;
		}
	}
protected:
	void serializeJsonOptions(JsonSerializeFormat & handler) override;

private:
	void rollPickupCondition(IGameRandomizer & gameRandomizer);
	/// Places random guards, strength of which matches price of the artifact
	void placeRandomGuards(IGameRandomizer & gameRandomizer);
	/// Text of dialog for current pickup condition
	MetaString getPickupConditionText() const;
	void visitUnguarded(IGameEventCallback & gameEvents, const CGHeroInstance * h) const;
	/// Shows message about found artifact and gives it to hero
	void pickWithMessage(IGameEventCallback & gameEvents, const CGHeroInstance * h) const;
};

class DLL_LINKAGE CGMine : public CArmedInstance, public IOwnableObject
{
public:
	struct InitialGuards
	{
		CreatureID creature	= CreatureID::NONE; // none - use guards from object config
		int minAmount = 0;
		int maxAmount = 0;

		template <typename Handler> void serialize(Handler &h)
		{
			h & creature;
			h & minAmount;
			h & maxAmount;
		}
	};

	GameResID producedResource;
	ui32 producedQuantity;
	std::set<GameResID> abandonedMineResources;
	InitialGuards abandonedMineGuards;

	bool isAbandoned() const;
	
	const MineInstanceConstructor * getResourceHandler() const;
private:
	using CArmedInstance::CArmedInstance;

	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	void battleFinished(IGameEventCallback & gameEvents, const CGHeroInstance *hero, const BattleResult &result) const override;
	void blockingDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, int32_t answer, const JsonNode & visitState) const override;

	void flagMine(IGameEventCallback & gameEvents, const PlayerColor & player) const;
	void initObj(IGameRandomizer & gameRandomizer) override;

	MetaString getObjectName() const override;
	MetaString getHoverText(PlayerColor player) const override;

public:
	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CArmedInstance&>(*this);
		h & producedResource;
		h & producedQuantity;
		h & abandonedMineResources;
		if(h.version >= Handler::Version::HOTA_MAP_FORMAT_EXTENSIONS_2)
			h & abandonedMineGuards;
	}
	ui32 defaultResProduction() const;
	ui32 getProducedQuantity() const;

	const IOwnableObject * asOwnable() const final;
	ResourceSet dailyIncome() const override;
	std::vector<CreatureID> providedCreatures() const override;

protected:
	void serializeJsonOptions(JsonSerializeFormat & handler) override;
};

struct TeleportChannel : public Serializeable
{
	enum EPassability {UNKNOWN, IMPASSABLE, PASSABLE};

	std::vector<ObjectInstanceID> entrances;
	std::vector<ObjectInstanceID> exits;
	EPassability passability = EPassability::UNKNOWN;

	template <typename Handler> void serialize(Handler &h)
	{
		h & entrances;
		h & exits;
		h & passability;
	}
};

class DLL_LINKAGE CGTeleport : public CGObjectInstance
{
	bool isChannelEntrance(const ObjectInstanceID & id) const;
	bool isChannelExit(const ObjectInstanceID & id) const;

protected:
	enum EType {UNKNOWN, ENTRANCE, EXIT, BOTH};
	EType type = EType::UNKNOWN;

	ObjectInstanceID getRandomExit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const;


public:
	using CGObjectInstance::CGObjectInstance;

	TeleportChannelID channel;

	bool isEntrance() const;
	bool isExit() const;

	std::vector<ObjectInstanceID> getAllEntrances(bool excludeCurrent = false) const;
	std::vector<ObjectInstanceID> getAllExits(bool excludeCurrent = false) const;

	virtual void teleportDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, ui32 answer, TTeleportExitsList exits) const = 0;

	static bool isTeleport(const CGObjectInstance * dst);
	static bool isConnected(const CGTeleport * src, const CGTeleport * dst);
	static bool isConnected(const CGObjectInstance * src, const CGObjectInstance * dst);
	/// Creates the channel of this teleport if missing and registers it as entrance / exit, unless it has no visitable tile
	static void addToChannel(std::map<TeleportChannelID, std::shared_ptr<TeleportChannel> > &channelsList, const CGTeleport * obj);
	/// Warns if the map places this teleport with a template that has no visitable tile, which heroes can neither enter nor leave
	void warnIfNotVisitable() const;
	static std::vector<ObjectInstanceID> getPassableExits(const IGameInfoCallback & gameInfo, const CGHeroInstance * h, std::vector<ObjectInstanceID> exits);
	static bool isExitPassable(const IGameInfoCallback & gameInfo, const CGHeroInstance * h, const CGObjectInstance * obj);

	template <typename Handler> void serialize(Handler &h)
	{
		h & type;
		h & channel;
		h & static_cast<CGObjectInstance&>(*this);
	}
};

class CGMonolith : public CGTeleport
{
	TeleportChannelID findMeChannel(const std::vector<Obj> & IDs, MapObjectSubID SubID) const;

protected:
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	void teleportDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, ui32 answer, TTeleportExitsList exits) const override;
	void initObj(IGameRandomizer & gameRandomizer) override;

public:
	using CGTeleport::CGTeleport;

	/// Pairs this monolith/whirlpool with its channel; called once every map object exists
	virtual void assignTeleportChannel();

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGTeleport&>(*this);
	}
};

class CGSubterraneanGate : public CGMonolith
{
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	void initObj(IGameRandomizer & gameRandomizer) override;

public:
	using CGMonolith::CGMonolith;

	static void postInit(IGameInfoCallback * cb);

	/// Partner index for each gate position, -1 for an unpaired gate, by the rule postInit applies.
	/// Positions must be sorted by int3 order.
	DLL_LINKAGE static std::vector<int> pairByPosition(const std::vector<int3> & sortedPositions);

	/// no-op: gates are paired by postInit() above instead
	void assignTeleportChannel() override {}

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGMonolith&>(*this);
	}
};

class DLL_LINKAGE CGWhirlpool : public CGMonolith
{
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	void teleportDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, ui32 answer, TTeleportExitsList exits) const override;

public:
	using CGMonolith::CGMonolith;

	/// Whether whirlpool takes no units from the hero, so the hero also chooses the exit
	static bool isProtected(const CGHeroInstance * h);
	/// Whether whirlpool would take no units from the hero leading the given army
	static bool isProtected(const CGHeroInstance * h, const CCreatureSet & army);

	/// Tiles of the given whirlpools that a hero can arrive at: tiles where the whirlpool is visitable and no hero stands
	static TTeleportExitsList getPassableExitTiles(const IGameInfoCallback & gameInfo, const std::vector<ObjectInstanceID> & exits);

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGMonolith&>(*this);
	}
};

class CGSirens : public CGObjectInstance
{
public:
	using CGObjectInstance::CGObjectInstance;

	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	MetaString getHoverText(const CGHeroInstance * hero) const override;
	void initObj(IGameRandomizer & gameRandomizer) override;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGObjectInstance&>(*this);
	}
};

struct BoatAnimationRange
{
	// Half-open frame range [first, last).
	size_t first = 0;
	size_t last = 0;

	bool valid() const
	{
		return first < last;
	}
};

struct BoatMovementAnimation
{
	BoatAnimationRange low;
	BoatAnimationRange ascending;
	BoatAnimationRange high;
	BoatAnimationRange descending;
	int32_t verticalOffset = 0;

	bool valid() const
	{
		return low.valid() && ascending.valid() && high.valid() && descending.valid();
	}
};

class DLL_LINKAGE CGBoat : public CGObjectInstance, public CBonusSystemNode
{
	ObjectInstanceID boardedHeroID;
	ObjectInstanceID lastHeroID; // hero that used this boat the last time, remains set after hero disembarks

public:
	using CGObjectInstance::CGObjectInstance;

	ui8 direction;
	bool onboardAssaultAllowed; //if true, hero can attack units from transport
	bool onboardVisitAllowed; //if true, hero can visit objects from transport
	EPathfindingLayer layer;
	
	//animation filenames. If empty - animations won't be used
	AnimationPath actualAnimation; //for OH3 boats those have actual animations
	AnimationPath overlayAnimation; //waves animations
	std::array<AnimationPath, PlayerColor::PLAYER_LIMIT_I> flagAnimations;

	CGBoat(IGameInfoCallback * cb);
	bool isCoastVisitable() const override;

	void setBoardedHero(const CGHeroInstance * hero);
	const CGHeroInstance * getBoardedHero() const;
	ObjectInstanceID getLastHeroID() const { return lastHeroID; }
	const BoatMovementAnimation & getMovementAnimation() const;
	AudioPath getMovementSound() const;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGObjectInstance&>(*this);
		h & static_cast<CBonusSystemNode&>(*this);
		h & direction;
		h & boardedHeroID;
		if(h.hasFeature(Handler::Version::BOAT_LAST_HERO))
			h & lastHeroID;
		else
			lastHeroID = ObjectInstanceID();

		h & layer;
		h & onboardAssaultAllowed;
		h & onboardVisitAllowed;
		h & actualAnimation;
		h & overlayAnimation;
		h & flagAnimations;
	}
};

class DLL_LINKAGE CGShipyard : public CGObjectInstance, public IShipyard, public IOwnableObject
{
	friend class ShipyardInstanceConstructor;

	BoatId createdBoat;

protected:
	void getOutOffsets(std::vector<int3> & offsets) const override;
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	const IObjectInterface * getObject() const override;
	BoatId getBoatType() const override;

	const IOwnableObject * asOwnable() const final;
	ResourceSet dailyIncome() const override;
	std::vector<CreatureID> providedCreatures() const override;

public:
	using CGObjectInstance::CGObjectInstance;
	EPathfindingLayer getBoatLayer() const override;
	std::string getShipyardDialogTitleTextID() const override;
	std::string getShipyardBuildButtonTooltipTextID() const override;
	std::string getShipyardCancelButtonTooltipTextID() const override;
	AnimationPath getKingdomOverviewImage() const override;
	template<typename Handler> void serialize(Handler & h)
	{
		h & static_cast<CGObjectInstance&>(*this);
		h & createdBoat;
	}

protected:
	void serializeJsonOptions(JsonSerializeFormat & handler) override;
};

class CGMagi : public CGObjectInstance
{
public:
	using CGObjectInstance::CGObjectInstance;

	void initObj(IGameRandomizer & gameRandomizer) override;
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGObjectInstance&>(*this);
	}
};

class CGDenOfthieves : public CGObjectInstance
{
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
public:
	using CGObjectInstance::CGObjectInstance;
};

class DLL_LINKAGE CGObelisk : public CTeamVisited
{
public:
	using CTeamVisited::CTeamVisited;

	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	void initObj(IGameRandomizer & gameRandomizer) override;
	MetaString getHoverText(PlayerColor player) const override;
	MetaString getObjectDescription(PlayerColor player) const;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CTeamVisited&>(*this);
	}
protected:
	void setPropertyDer(ObjProperty what, ObjPropertyID identifier) override;
};

class CGTerrainPatch : public CGObjectInstance
{
public:
	using CGObjectInstance::CGObjectInstance;

	bool isTile2Terrain() const override
	{
		return true;
	}
};

class DLL_LINKAGE HillFort : public CGObjectInstance, public ICreatureUpgrader
{
	friend class HillFortInstanceConstructor;

	std::vector<int> upgradeCostPercentage;

protected:
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	void fillUpgradeInfo(UpgradeInfo & info, const CStackInstance &stack) const override;

public:
	using CGObjectInstance::CGObjectInstance;

	MetaString getPopupText(PlayerColor player) const override;
	MetaString getPopupText(const CGHeroInstance * hero) const override;

	std::string getDescriptionToolTip() const;
	std::string getUnavailableUpgradeMessage() const;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGObjectInstance&>(*this);
		h & upgradeCostPercentage;
	}
};
