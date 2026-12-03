/*
 * StartInfo.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "vstd/DateUtils.h"

#include "GameConstants.h"
#include "TurnTimerInfo.h"
#include "ExtraOptionsInfo.h"
#include "campaign/CampaignConstants.h"
#include "mapping/MapDifficulty.h"
#include "serializer/GameConnectionID.h"
#include "serializer/Serializeable.h"
#include "serializer/PlayerConnectionID.h"
#include "mapObjects/army/CStackBasicDescriptor.h"
#include "ResourceSet.h"

class BattleOnlyModeStartInfo;
class CMapGenOptions;
class ITranslator;
class CampaignState;
class CMapInfo;
struct PlayerInfo;
class PlayerColor;

struct DLL_LINKAGE SimturnsInfo
{
	/// Minimal number of turns that must be played simultaneously even if contact has been detected
	int requiredTurns = 0;
	/// Maximum number of turns that might be played simultaneously unless contact is detected
	int optionalTurns = 0;
	/// If set to true, human and 1 AI can act at the same time
	bool allowHumanWithAI = false;
	/// If set to true, allied players can play simultaneously even after contacting each other
	bool ignoreAlliedContacts = true;

	bool operator == (const SimturnsInfo & other) const
	{
		return requiredTurns == other.requiredTurns &&
				optionalTurns == other.optionalTurns &&
				ignoreAlliedContacts == other.ignoreAlliedContacts &&
				allowHumanWithAI == other.allowHumanWithAI;
	}

	template <typename Handler>
	void serialize(Handler &h)
	{
		h & requiredTurns;
		h & optionalTurns;
		h & allowHumanWithAI;
		h & ignoreAlliedContacts;
	}
};

enum class PlayerStartingBonus : int8_t
{
	RANDOM   = -1,
	ARTIFACT =  0,
	GOLD     =  1,
	RESOURCE =  2
};

struct DLL_LINKAGE Handicap {
	TResources startBonus = TResources();
	int percentIncome = 100;
	int percentGrowth = 100;

	template <typename Handler>
	void serialize(Handler &h)
	{
		h & startBonus;
		h & percentIncome;
		h & percentGrowth;
	}
};

/// Struct which describes the name, the color, the starting bonus of a player
struct DLL_LINKAGE PlayerSettings
{
	PlayerStartingBonus bonus;
	FactionID castle;
	HeroTypeID hero;
	HeroTypeID heroPortrait; //-1 if default, else ID

	std::string heroNameTextId;
	PlayerColor color; //from 0 -

	Handicap handicap;

	std::string name;
	std::set<PlayerConnectionID> connectedPlayerIDs; //Empty - AI, or connectrd player ids
	bool compOnly; //true if this player is a computer only player; required for RMG
	/// Who plays this slot when a computer plays it: "builtin:Nullkiller2", "external:<port>" or an AI model id
	/// such as "litellm:anthropic/claude-opus-5-5" (see lib/ai/AiCatalog.h). Empty: the default AI from settings
	std::string opponent;
	template <typename Handler>
	void serialize(Handler &h)
	{
		h & castle;
		h & hero;
		h & heroPortrait;
		h & heroNameTextId;
		h & bonus;
		h & color;
		h & handicap;
		h & name;
		h & connectedPlayerIDs;
		h & compOnly;
		if(h.version >= Handler::Version::AI_OPPONENT_ID)
			h & opponent;
		// older saves have no opponent: the default AI (Nullkiller2) plays
	}

	PlayerSettings();
	bool isControlledByAI() const;
	bool isControlledByHuman() const;

	FactionID getCastleValidated() const;
	HeroTypeID getHeroValidated() const;
};

enum class EStartMode : int32_t
{
	NEW_GAME,
	LOAD_GAME,
	CAMPAIGN,
	INVALID = 255
};

enum class ELoadMode : ui8
{
	NONE = 0, SINGLE, MULTI, CAMPAIGN, TUTORIAL
};

/// Struct which describes the difficulty, the turn time,.. of a heroes match.
struct DLL_LINKAGE StartInfo : public Serializeable
{
	EStartMode mode;
	ui8 difficulty; //0=easy; 4=impossible

	using TPlayerInfos = std::map<PlayerColor, PlayerSettings>;
	TPlayerInfos playerInfos; //color indexed

	time_t startTime;
	std::string saveDirectory;
	std::string fileURI;
	SimturnsInfo simturnsInfo;
	TurnTimerInfo turnTimerInfo;
	ExtraOptionsInfo extraOptionsInfo;
	std::string mapname; // empty for random map, otherwise name of the map or savegame
	bool createRandomMap() const { return mapGenOptions != nullptr; }
	std::shared_ptr<CMapGenOptions> mapGenOptions;
	std::shared_ptr<BattleOnlyModeStartInfo> battleOnlyModeStartInfo;

	std::shared_ptr<CampaignState> campState;

	PlayerSettings & getIthPlayersSettings(const PlayerColor & no);
	const PlayerSettings & getIthPlayersSettings(const PlayerColor & no) const;
	PlayerSettings * getPlayersSettings(PlayerConnectionID connectedPlayerId);

	// TODO: Must be client-side
	std::string getCampaignName(const ITranslator * translator) const;

	/// Controls check for handling of garrisons by AI in Restoration of Erathia campaigns to match H3 behavior
	bool restrictedGarrisonsForAI() const;

	EMapDifficulty getDifficulty() const;

	template <typename Handler>
	void serialize(Handler &h)
	{
		h & mode;
		h & difficulty;
		h & playerInfos;
		h & startTime;
		h & fileURI;
		h & simturnsInfo;
		h & turnTimerInfo;
		h & extraOptionsInfo;
		h & mapname;
		h & mapGenOptions;
		h & campState;
		if(h.hasFeature(Handler::Version::GAME_SESSION_DIRECTORY))
			h & saveDirectory;
		else if(!h.saving)
			saveDirectory.clear();
		if(h.hasFeature(Handler::Version::BATTLE_LAB_SETUP))
			h & battleOnlyModeStartInfo;
		else if(!h.saving)
			battleOnlyModeStartInfo.reset();
	}

	StartInfo()
		: mode(EStartMode::INVALID)
		, difficulty(1)
		, startTime(std::time(nullptr))
	{

	}
};

struct ClientPlayer
{
	GameConnectionID connection;
	std::string name;

	template <typename Handler> void serialize(Handler &h)
	{
		h & connection;
		h & name;
	}
};

struct DLL_LINKAGE LobbyState
{
	std::shared_ptr<StartInfo> si;
	std::map<PlayerConnectionID, ClientPlayer> playerNames; // id of player <-> player name;
	GameConnectionID hostClientId = GameConnectionID::INVALID;
	// TODO: Campaign-only and we don't really need either of them.
	// Before start both go into CCampaignState that is part of StartInfo
	CampaignScenarioID campaignMap;
	int campaignBonus;
	LobbyState() : si(new StartInfo()), campaignMap(CampaignScenarioID::NONE), campaignBonus(-1) {}

	template <typename Handler> void serialize(Handler &h)
	{
		h & si;
		h & playerNames;
		h & hostClientId;
		h & campaignMap;
		h & campaignBonus;
	}
};

struct DLL_LINKAGE LobbyInfo : public LobbyState
{
	/// Selected map, save or campaign; sent separately from LobbyState in LobbyUpdateMapInfo
	std::shared_ptr<CMapInfo> mi;
	std::string uuid;

	LobbyInfo() {}

	void verifyStateBeforeStart(bool ignoreNoHuman = false) const;

	bool isClientHost(GameConnectionID clientId) const;
	bool isPlayerHost(const PlayerColor & color) const;
	std::set<PlayerColor> getAllClientPlayers(GameConnectionID clientId) const;
	std::vector<PlayerConnectionID> getConnectedPlayerIdsForClient(GameConnectionID clientId) const;

	// Helpers for lobby state access
	std::set<PlayerColor> clientHumanColors(GameConnectionID clientId);
	PlayerColor clientFirstColor(GameConnectionID clientId) const;
	bool isClientColor(GameConnectionID clientId, const PlayerColor & color) const;
	PlayerConnectionID clientFirstId(GameConnectionID clientId) const; // Used by chat only!
	PlayerInfo & getPlayerInfo(PlayerColor color);
	TeamID getPlayerTeamId(const PlayerColor & color);
};

class DLL_LINKAGE BattleOnlyModeStartInfo : public Serializeable
{
public:
	enum class EFortLevel : uint8_t
	{
		NONE = 0,
		FORT = 1,
		CITADEL = 2,
		CASTLE = 3,
	};

	enum class EObstacleMode : uint8_t
	{
		NONE = 0,
		RANDOM = 1,
		SEED = 2,
	};

	TerrainId selectedTerrain;
	FactionID selectedTown;
	BattleField selectedBattlefield;
	EFortLevel fortLevel;
	EObstacleMode obstacleMode;
	int64_t obstacleSeed;
	int64_t battleSeed;
	int64_t setupSeed;

	std::array<HeroTypeID, 2> selectedHero;
	std::array<std::array<CStackBasicDescriptor, GameConstants::ARMY_SIZE>, 2> selectedArmy;

	std::array<std::array<int, GameConstants::PRIMARY_SKILLS>, 2> primSkillLevel;
	std::array<std::array<std::pair<SecondarySkill, MasteryLevel::Type>, 8>, 2> secSkillLevel;
	std::array<int, 2> heroLevel;
	std::array<int, 2> moraleModifier;
	std::array<int, 2> luckModifier;

	std::array<std::map<ArtifactPosition, ArtifactID>, 2> artifacts;
	std::array<std::vector<SpellID>, 2> spells;

	std::array<bool, 2> warMachines;
	std::array<bool, 2> ballista;
	std::array<bool, 2> ammoCart;
	std::array<bool, 2> firstAidTent;

	std::array<bool, 2> spellBook;
	/// Controller per side: "human", empty (default: red human, blue AI), or an opponent id (see AiCatalog.h)
	std::array<std::string, 2> controller;

	BattleOnlyModeStartInfo();

	/// Validates that this setup has a terrain or town, an attacker hero, and a defender (hero or siege garrison).
	/// Returns empty string if valid, or a short reason describing what is missing.
	std::string validate() const;
	/// Parses a JSON battle setup file strictly (with JsonParser) and validates required fields.
	/// Throws std::runtime_error identifying the file on any syntax or validation error.
	static BattleOnlyModeStartInfo loadFromJsonFile(const std::string & path);

	void serializeJson(JsonSerializeFormat & handler);

	template <typename Handler> void serialize(Handler &h)
	{
		h & selectedTerrain;
		h & selectedTown;
		h & selectedHero;
		h & selectedArmy;
		h & primSkillLevel;
		h & secSkillLevel;
		h & artifacts;
		h & warMachines;
		h & spellBook;
		h & spells;
		if(h.hasFeature(Handler::Version::BATTLE_LAB_SETUP))
		{
			h & selectedBattlefield;
			h & fortLevel;
			h & obstacleMode;
			h & obstacleSeed;
			h & battleSeed;
			h & setupSeed;
			h & heroLevel;
			h & moraleModifier;
			h & luckModifier;
			h & ballista;
			h & ammoCart;
			h & firstAidTent;
			h & controller;
		}
		else if(!h.saving)
		{
			selectedBattlefield = BattleField::NONE;
			fortLevel = EFortLevel::CASTLE;
			obstacleMode = EObstacleMode::RANDOM;
			obstacleSeed = 0;
			battleSeed = 0;
			setupSeed = 0;
			heroLevel = {1, 1};
			moraleModifier = {0, 0};
			luckModifier = {0, 0};
			ballista = warMachines;
			ammoCart = warMachines;
			firstAidTent = warMachines;
			controller = {"", ""};
		}
	}
};
