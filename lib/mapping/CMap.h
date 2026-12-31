/*
 * CMap.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "CMapEvent.h"
#include "CMapHeader.h"
#include "TerrainTile.h"
#include "MapTilesStorage.h"

#include "../mapObjects/CGObjectInstance.h"
#include "../callback/GameCallbackHolder.h"
#include "../networkPacks/TradeItem.h"
#include "../scripting/IScriptVariablesHost.h"
#include "../scripting/ScriptVariablesStorage.h"

class CArtifactInstance;
class CArtifactSet;
class CGObjectInstance;
class CGHeroInstance;
class CGHeroPlaceholder;
class CCommanderInstance;
class CGameState;
class CGCreature;
class Quest;
class CGTownInstance;
class IModableArt;
class CInputStream;
class CMapEditManager;
class JsonSerializeFormat;
class IGameSettings;
class GameSettings;
struct TeleportChannel;
enum class EGameSettings;

/// The rumor struct consists of a rumor name and text.
struct Rumor
{
	std::string name;
	MetaString text;

	Rumor() = default;
	~Rumor() = default;

	template <typename Handler>
	void serialize(Handler & h)
	{
		h & name;
		h & text;
	}

	void serializeJson(JsonSerializeFormat & handler);
};

/// The map contains the map header, the tiles of the terrain, objects, heroes, towns, rumors...
class DLL_LINKAGE CMap : public CMapHeader, public GameCallbackHolder, public IScriptVariablesHost
{
	friend class CSerializer;

	std::unique_ptr<GameSettings> gameSettings;

	/// All artifacts that exists on map, whether on map, in hero inventory, or stored in some object
	std::vector<std::shared_ptr<CArtifactInstance>> artInstances;
	/// All heroes that are currently free for recruitment in taverns and are not present on map
	std::vector<std::shared_ptr<CGHeroInstance> > heroesPool;

	/// Precomputed indices of all towns on map
	std::vector<ObjectInstanceID> towns;

	/// Precomputed indices of all heroes on map. Does not includes heroes in prisons
	std::vector<ObjectInstanceID> heroesOnMap;

	void deserializeHeroPool(const std::vector<std::shared_ptr<CGHeroInstance> > &);
	void rebuildInstanceNames();
	/// Drops teleports without a visitable tile from channels loaded from saves made before CGTeleport::addToChannel skipped them
	void removeDecorativeTeleportsFromChannels();

public:
	/// Central lists of items in game. Position of item in the vectors below is their (instance) id.
	/// TODO: make private
	std::vector<std::shared_ptr<CGObjectInstance>> objects;

	/// Live values of script variables owned by this map, namespaced by mod scope.
	ScriptVariablesStorage scriptVariables;
	/// Declarations (name, initial value, campaign flags) used to seed scriptVariables at game start.
	std::vector<ScriptVariableDefinition> scriptVariableDefinitions;
	/// Generated Lua source for the map's event scripts (empty if the map has no event system).
	std::string scriptSource;

	ScriptVariablesStorage & getScriptVariables() override { return scriptVariables; }
	const ScriptVariablesStorage & getScriptVariables() const override { return scriptVariables; }

	explicit CMap(IGameInfoCallback *cb);
	~CMap();
	void initTerrain();
	/// Appends a new, empty level filled with the layer type's default terrain.
	void addLevel(const MapLayerId & layerType);

	CMapEditManager * getEditManager();
	inline TerrainTile & getTile(const int3 & tile);
	inline const TerrainTile & getTile(const int3 & tile) const;
	bool isCoastalTile(const int3 & pos) const;
	inline bool isInTheMap(const int3 & pos) const;

	bool canMoveBetween(const int3 &src, const int3 &dst) const;
	bool checkForVisitableDir(const int3 & src, const TerrainTile * pom, const int3 & dst) const;
	int3 guardingCreaturePosition (int3 pos) const;

	void calculateGuardingGreaturePositions();
	void calculateGuardingGreaturePositions(int3 topleft, int3 bottomright);

	/// Creates instance of spell scroll artifact with provided spell
	CArtifactInstance * createScroll(const SpellID & spellId);

	/// Creates instance of requested artifact
	/// For combined artifact this method will also create alll required components
	/// For scrolls this method will also initialize its spell
	CArtifactInstance * createArtifact(const ArtifactID & artId, const SpellID & spellId = SpellID::NONE);

	/// Creates single instance of requested artifact
	/// Does NOT creates components for combined artifacts
	/// Does NOT initializes spell when spell scroll artifact is created
	CArtifactInstance * createArtifactComponent(const ArtifactID & artId);

	/// Returns pointer to requested Artifact Instance. Throws on invalid ID
	CArtifactInstance * getArtifactInstance(const ArtifactInstanceID & artifactID);
	/// Returns pointer to requested Artifact Instance. Throws on invalid ID
	const CArtifactInstance * getArtifactInstance(const ArtifactInstanceID & artifactID) const;

	/// Completely removes artifact instance from the game
	void eraseArtifactInstance(const ArtifactInstanceID art);

	void moveArtifactInstance(CArtifactSet & srcSet, const ArtifactPosition & srcSlot, CArtifactSet & dstSet, const ArtifactPosition & dstSlot);
	void putArtifactInstance(CArtifactSet & set, const ArtifactInstanceID art, const ArtifactPosition & slot);
	void removeArtifactInstance(CArtifactSet & set, const ArtifactPosition & slot);

	/// Generates unique string identifier for provided object instance
	void generateUniqueInstanceName(CGObjectInstance * target);

	/// Generates new, unique numeric identifier that can be used for creation of a new object
	ObjectInstanceID allocateUniqueInstanceID();

	/// Adds provided object to the map
	/// Throws on error, for example if object is already on map
	void addNewObject(std::shared_ptr<CGObjectInstance> obj);

	/// Moves anchor position of requested object to specified coordinates and updates map state
	/// Throws in invalid object instance ID
	void moveObject(ObjectInstanceID target, const int3 & dst);

	/// Clamps visitable x/y into the map and shifts anchor by the same delta.
	/// Returns true if object position was changed.
	bool adjustToMapBounds(CGObjectInstance * obj);

	/// Hides object from map without actually removing it from object list
	void hideObject(CGObjectInstance * obj);

	/// Shows previously hiiden object on map
	void showObject(CGObjectInstance * obj);

	/// Tells whether a hole left by digging is located on the tile
	bool isHoleAt(const int3 & pos) const;

	/// Returns false if hero can never dig on the tile, due to its terrain or an obstacle covering it
	bool canEverDigAt(const int3 & pos) const;

	/// Battlefield of the magical terrain (e.g. cursed ground) covering the tile, NONE if there is none
	BattleField getSpecialTerrain(const int3 & tile) const { return specialTerrain[tile]; }
	/// Rebuilds the index of magical terrain, needed once objects are placed and initialized
	void calculateSpecialTerrain();

	/// Remove objects and shifts object indicies.
	/// Only for use in map editor / RMG
	std::shared_ptr<CGObjectInstance> removeObject(ObjectInstanceID oldObject);

	/// Inserts a new object with the specified id
	/// If an object with this id already exists, it will be removed
	/// Returns pointer to old object or nullptr if the object does not exist
	std::shared_ptr<CGObjectInstance> replaceObject(ObjectInstanceID oldObjectId, const std::shared_ptr<CGObjectInstance> & newObject);

	/// Erases object from map without shifting indices
	/// Returns pointer to old object, which can be manipulated or dropped
	std::shared_ptr<CGObjectInstance> eraseObject(ObjectInstanceID oldObject);

	bool isHeroOnMap(const ObjectInstanceID &heroId) const;
	void heroAddedToMap(const CGHeroInstance * hero);
	void heroRemovedFromMap(const CGHeroInstance * hero);
	void townAddedToMap(const CGTownInstance * town);
	void townRemovedFromMap(const CGTownInstance * town);

	/// Adds provided hero to map pool. Hero with same identity must not exist
	void addToHeroPool(std::shared_ptr<CGHeroInstance> hero);

	/// Attempts to take hero of specified identity from pool. Returns nullptr on failure
	/// Hero is removed from pool on success
	std::shared_ptr<CGHeroInstance> tryTakeFromHeroPool(HeroTypeID hero);

	/// Attempts to access hero of specified identity in pool. Returns nullptr on failure
	CGHeroInstance * tryGetFromHeroPool(HeroTypeID hero);

	/// Returns list of identities of heroes currently present in pool
	std::vector<HeroTypeID> getHeroesInPool() const;

	CGObjectInstance * getObject(ObjectInstanceID obj);
	const CGObjectInstance * getObject(ObjectInstanceID obj) const;

	void attachToBonusSystem(CGameState & gs);

	/// Returns all valid objects of specified class present on map
	template<typename ObjectType = CGObjectInstance>
	std::vector<const ObjectType *> getObjects() const
	{
		std::vector<const ObjectType *> result;
		for (const auto & object : objects)
		{
			auto casted = dynamic_cast<const ObjectType*>(object.get());
			if (casted)
				result.push_back(casted);
		}
		return result;
	}

	/// Returns all valid objects of specified class present on map
	template<typename ObjectType = CGObjectInstance>
	std::vector<ObjectType *> getObjects()
	{
		std::vector<ObjectType *> result;
		for (const auto & object : objects)
		{
			auto casted = dynamic_cast<ObjectType*>(object.get());
			if (casted)
				result.push_back(casted);
		}
		return result;
	}

	/// Returns all valid artifacts present on map
	std::vector<CArtifactInstance *> getArtifacts()
	{
		std::vector<CArtifactInstance *> result;
		for (const auto & art : artInstances)
			if (art)
				result.push_back(art.get());

		return result;
	}

	bool isWaterMap() const;
	bool calculateWaterContent();
	void banWaterArtifacts();
	void banHero(const HeroTypeID& id);
	void unbanHero(const HeroTypeID & id);
	void banWaterSpells();
	void banWaterSkills();
	void banWaterContent();

	/// Gets object of specified type on requested position
	const CGObjectInstance * getObjectiveObjectFrom(const int3 & pos, Obj type);
	const CGHeroPlaceholder * findHeroPlaceholder(const int3 & position) const;
	const CGHeroPlaceholder * isHeroPlaceholderObjective(const EventCondition & condition) const;

	/// Returns pointer to hero of specified type if hero is present on map
	CGHeroInstance * getHero(HeroTypeID heroId);
	const CGHeroInstance * getHero(HeroTypeID heroId) const;

	/// Returns ID's of all heroes that are currently present on map
	/// Includes all garrisoned and imprisoned heroes
	const std::vector<ObjectInstanceID> & getHeroesOnMap() const;

	/// Returns ID's of all towns present on map
	const std::vector<ObjectInstanceID> & getAllTowns() const;

	/// Returns hero or random hero standing at entrance of specified town, if any
	const CGObjectInstance * getHeroAtTownEntrance(const CGTownInstance & town) const;

	/// Sets the victory/loss condition objectives ??
	void resolveHeroPlaceholderObjectives();
	void checkForObjectives();

	void resolveQuestIdentifiers();

	void reindexObjects();

	std::vector<Rumor> rumors;
	std::set<SpellID> allowedSpells;
	std::set<ArtifactID> allowedArtifact;
	std::set<SecondarySkill> allowedAbilities;
	std::vector<CMapEvent> events;
	int3 grailPos;
	int grailRadius;

	//Helper lists
	std::map<TeleportChannelID, std::shared_ptr<TeleportChannel> > teleportChannels;

	std::unique_ptr<CMapEditManager> editManager;
	MapTilesStorage<int3> guardingCreaturePositions;
	/// Not serialized - rebuilt from terrain patch objects by CGameState. Empty until the game is initialized
	MapTilesStorage<BattleField> specialTerrain;

	std::map<std::string, std::shared_ptr<CGObjectInstance> > instanceNames;

	bool waterMap;

	ui8 obeliskCount = 0; //how many obelisks are on map
	std::map<TeamID, ui8> obelisksVisited; //map: team_id => how many obelisks has been visited

	std::vector<ArtifactID> townMerchantArtifacts;

	void overrideGameSettings(const JsonNode & input);
	void overrideGameSetting(EGameSettings option, const JsonNode & input);
	const IGameSettings & getSettings() const;

	void parseUidCounter();

private:

	/// a 3-dimensional array of terrain tiles
	MapTilesStorage<TerrainTile> terrain;

	si32 uidCounter; 

	/// holes are neither visitable nor blocking, so tiles do not know about them
	std::unordered_set<int3> holePositions;

public:
	template <typename Handler>
	void serialize(Handler &h)
	{
		h & static_cast<CMapHeader&>(*this);
		h & triggeredEvents; //from CMapHeader

		// before control history existed, CONTROL meant current ownership
		if(!h.saving && !h.hasFeature(Handler::Version::CONTROL_LOSS_TRACKING))
		{
			for(auto & event : triggeredEvents)
			{
				event.trigger = event.trigger.morph([](EventCondition cond) -> EventExpression::Variant
				{
					if(cond.condition == EventCondition::CONTROL)
						cond.condition = EventCondition::CONTROL_CURRENT;
					return cond;
				});
			}
		}
		h & rumors;
		h & allowedSpells;
		h & allowedAbilities;
		h & allowedArtifact;
		h & events;
		h & grailPos;
		h & artInstances;

		if (h.saving)
			h & heroesPool;
		else
		{
			std::vector<std::shared_ptr<CGHeroInstance> > poolFromSave;
			h & poolFromSave;
			deserializeHeroPool(poolFromSave);
		}

		//TODO: viccondetails
		h & terrain;
		h & guardingCreaturePositions;

		h & objects;
		h & heroesOnMap;

		if(!h.saving)
		{
			holePositions.clear();
			for(const auto & object : objects)
			{
				if(object && object->ID == Obj::HOLE)
					holePositions.insert(object->anchorPos());
			}
		}

		h & teleportChannels;

		if(!h.saving)
			removeDecorativeTeleportsFromChannels();

		h & towns;
		if(!h.hasFeature(Handler::Version::COMPACT_SAVES))
			h & artInstances;

		// static members
		h & obeliskCount;
		h & obelisksVisited;
		h & townMerchantArtifacts;
		if(!h.hasFeature(Handler::Version::COMPACT_SAVES))
			h & instanceNames;
		else if(!h.saving)
			rebuildInstanceNames();
		h & *gameSettings;
		h & uidCounter;

		if(h.hasFeature(Handler::Version::SCRIPT_VARIABLES))
		{
			h & scriptVariables;
			h & scriptVariableDefinitions;
			h & scriptSource;
		}
	}
};

inline bool CMap::isInTheMap(const int3 & pos) const
{
	// Check whether coord < 0 is done implicitly. Negative signed int overflows to unsigned number larger than all signed ints.
	return
		static_cast<uint32_t>(pos.x) < static_cast<uint32_t>(width) &&
		static_cast<uint32_t>(pos.y) < static_cast<uint32_t>(height) &&
		static_cast<uint32_t>(pos.z) <= levels() - 1;
}

inline TerrainTile & CMap::getTile(const int3 & tile)
{
	assert(isInTheMap(tile));
	return terrain[tile];
}

inline const TerrainTile & CMap::getTile(const int3 & tile) const
{
	assert(isInTheMap(tile));
	return terrain[tile];
}
