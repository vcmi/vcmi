/*
 * CVCMIServer.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "IGameServer.h"

#include "../lib/network/NetworkInterface.h"
#include "../lib/networkPacks/PacksForLobby.h"
#include "../lib/StartInfo.h"

class CMapInfo;

struct CPackForLobby;

class GameConnection;
struct StartInfo;
struct LobbyInfo;
struct PlayerSettings;
class PlayerColor;
class MetaString;

class CGameHandler;
class CBaseForServerApply;
class CBaseForGHApply;
class GlobalLobbyProcessor;
class IServerLibraryReloader;
class ServerBattleAI;

class CVCMIServer : public LobbyInfo, public INetworkServerListener, public INetworkTimerListener, public IServerDiscoveryAnnouncer, public IGameServer
{
	std::chrono::steady_clock::time_point gameplayStartTime;
	std::chrono::steady_clock::time_point lastTimerUpdateTime;

	std::unique_ptr<INetworkHandler> networkHandler;
	/// Network server instance that receives and processes incoming connections on active socket
	std::unique_ptr<INetworkServer> networkServer;

	/// Handles connection with global lobby. Must be constructed and destroyed after network handler
	std::unique_ptr<GlobalLobbyProcessor> lobbyProcessor;

	/// Null if game library of this server can not be reloaded
	std::unique_ptr<IServerLibraryReloader> libraryReloader;

	EServerState state = EServerState::LOBBY;

	std::shared_ptr<GameConnection> findConnection(const std::shared_ptr<INetworkConnection> &);

	GameConnectionID currentClientId;
	PlayerConnectionID currentPlayerId;
	uint16_t port;
	bool runByClient;

	std::shared_ptr<IServerDiscoveryListener> discoveryListener;

	/// Map info last sent to clients in LobbyUpdateMapInfo
	std::shared_ptr<CMapInfo> announcedMapInfo;

	bool loadSavedGame(CGameHandler & handler, const StartInfo & info);

	/// Drops lobby state that refers to entities of the game library, keeps options that do not
	void resetLobbyForReload();
public:
	uint16_t getPort() const override
	{
		return port;
	}

	bool isInLobby() const override;

	// IGameServer impl
	void setState(EServerState value) override;
	EServerState getState() const override;
	bool isPlayerHost(const PlayerColor & color) const override;
	bool hasPlayerAt(PlayerColor player, GameConnectionID connectionID) const override;
	bool hasBothPlayersAtSameConnection(PlayerColor left, PlayerColor right) const override;
	void applyPack(CPackForClient & pack) override;
	void sendPack(CPackForClient & pack, GameConnectionID connectionID) override;
	bool canSaveGame() const override;
	void applyPackAfter(CPackForClient & pack, const std::function<void()> & taskBeforeApply) override;

	/// List of all active connections
	std::vector<std::shared_ptr<GameConnection>> activeConnections;

	/// Last list requested by the host, sent again after files are deleted
	std::optional<LobbyRequestScenarioList> lastScenarioListRequest;

	/// Heroes and battlefield of battle-only mode, last sent by a client
	std::shared_ptr<BattleOnlyModeStartInfo> battleOnlyModeStartInfo;

	uint16_t prepare(bool connectToLobby, bool listenForConnections);

	// INetworkListener impl
	void onDisconnected(const std::shared_ptr<INetworkConnection> & connection, const std::string & errorMessage) override;
	void onPacketReceived(const std::shared_ptr<INetworkConnection> & connection, const std::vector<std::byte> & message) override;
	void onNewConnection(const std::shared_ptr<INetworkConnection> &) override;
	void onTimer() override;

	std::shared_ptr<CGameHandler> gh;
	/// Exists for as long as the game handler
	std::shared_ptr<ServerBattleAI> battleAI;

	CVCMIServer(uint16_t port, bool runByClient, std::unique_ptr<IServerLibraryReloader> libraryReloader);
	~CVCMIServer();

	void run();

	bool wasStartedByClient() const;
	bool prepareToStartGame();
	void prepareToRestart();
	void startGameImmediately();
	uint16_t startAcceptingIncomingConnections(bool listenForConnections);

	void threadHandleClient(std::shared_ptr<GameConnection> c);

	void announcePack(CPackForLobby & pack);

	void announceTxt(const MetaString & txt, const std::string & playerName = "System");
	void announceTxt(const std::string & txt, const std::string & playerName = "System");

	void setPlayerConnectedId(PlayerSettings & pset, PlayerConnectionID player) const;
	void updateStartInfoOnMapChange(std::shared_ptr<CMapInfo> mapInfo, std::shared_ptr<CMapGenOptions> mapGenOpt = {});

	/// Replaces game library with a library of provided mods, as "mods" section of scenario metadata. Clients reload theirs on LobbyReloadMods.
	/// Returns false if the library is unchanged, after the reason is shown to the host. Disconnects the host if it has reloaded its library while this server has not
	bool reloadLibrary(const JsonNode & mods, bool exact, const std::string & selectedFile, const std::shared_ptr<GameConnection> & host);

	void clientConnected(std::shared_ptr<GameConnection> c, const std::vector<std::string> & names, const std::string & uuid, EStartMode mode);
	void clientDisconnected(std::shared_ptr<GameConnection> c);

	void announceMessage(const MetaString & txt);
	void announceMessage(const std::string & txt);

	void handleReceivedPack(std::shared_ptr<GameConnection> connection, CPackForLobby & pack);

	void updateAndPropagateLobbyState();

	INetworkHandler & getNetworkHandler();
	INetworkServer & getNetworkServer();

	// Work with LobbyInfo
	void setPlayer(PlayerColor clickedColor);
	void setPlayerName(PlayerColor player, const std::string & name);
	void setPlayerHandicap(PlayerColor player, Handicap handicap);
	void optionNextHero(PlayerColor player, int dir); //dir == -1 or +1
	void optionSetHero(PlayerColor player, HeroTypeID id);
	HeroTypeID nextAllowedHero(PlayerColor player, HeroTypeID id, int direction);
	bool canUseThisHero(PlayerColor player, HeroTypeID ID);
	std::vector<HeroTypeID> getUsedHeroes();
	void optionNextBonus(PlayerColor player, int dir); //dir == -1 or +1
	void optionSetBonus(PlayerColor player, PlayerStartingBonus id);
	void optionNextCastle(PlayerColor player, int dir); //dir == -1 or +
	void optionSetCastle(PlayerColor player, FactionID id);

	// Campaigns
	/// Selects campaign and its first available scenario, or its current scenario if it can still be played
	void setCampaign(std::shared_ptr<CampaignState> campaign);
	void setCampaignMap(CampaignScenarioID mapId);
	void setCampaignBonus(int bonusId);

	PlayerConnectionID getIdOfFirstUnallocatedPlayer() const;

	void multiplayerWelcomeMessage();
	void startDiscoveryListener();
	void stopDiscoveryListener();
};
