/*
 * CServerHandler.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "Translator.h"

#include "../lib/CStopWatch.h"
#include "../lib/ConditionalWait.h"

#include "../lib/network/NetworkInterface.h"
#include "../lib/StartInfo.h"
#include "../lib/mapping/CMapInfo.h"
#include "../lib/mapping/CMapHeader.h"
#include "../lib/mapping/ScenarioList.h"
#include "../lib/gameState/GameStatistics.h"

#include <atomic>
#include <condition_variable>
#include <mutex>

class GameConnection;
class PlayerColor;
struct StartInfo;
struct TurnTimerInfo;

class CMapInfo;
class CGameState;
struct ClientPlayer;
struct CPackForLobby;
struct CPackForServer;
struct CPackForClient;
struct LobbyModsCheck;
struct LobbyReloadMods;

class HighScoreParameter;

class NetworkLagCompensator;
class GameplayReplayer;
class CClient;
class CBaseForLobbyApply;
class GlobalLobbyClient;
class GameChatHandler;
class IServerRunner;

enum class ESelectionScreen : ui8;
enum class ELoadMode : ui8;

// TODO: Add mutex so we can't set CONNECTION_CANCELLED if client already connected, but thread not setup yet
enum class EClientState : ui8
{
	NONE = 0,
	CONNECTING, // Trying to connect to server
	CONNECTION_CANCELLED, // Connection cancelled by player, stop attempts to connect
	LOBBY, // Client is connected to lobby
	LOBBY_CAMPAIGN, // Client is on scenario bonus selection screen
	STARTING, // Gameplay interfaces being created, we pause netpacks retrieving
	GAMEPLAY, // In-game, used by some UI
	DISCONNECTING, // We disconnecting, drop all netpacks
	CAMPAIGN_SCENARIO_WON, // Campaign scenario is won and its game is destroyed, drop game netpacks until the lobby of the next scenario
};

enum class EServerMode : uint8_t
{
	NONE = 0,
	LOCAL, // no global lobby
	LOBBY_HOST, // We are hosting global server available via global lobby
	LOBBY_GUEST // Connecting to a remote server via proxy provided by global lobby
};

class IServerAPI
{
protected:
	virtual void sendLobbyPack(const CPackForLobby & pack) const = 0;

public:
	virtual ~IServerAPI() {}

	virtual void sendClientConnecting() const = 0;
	virtual void sendClientDisconnecting() = 0;
	virtual void startCampaign(const std::string & fileURI, const std::string & campaignSet) const = 0;
	virtual void setCampaignMap(CampaignScenarioID mapId) const = 0;
	virtual void setCampaignBonus(int bonusId) const = 0;
	virtual void setBattleOnlyModeStartInfo(std::shared_ptr<BattleOnlyModeStartInfo> startInfo) const = 0;
	/// reloadMods: accept reload of game library if the selection needs other mods
	virtual void selectScenario(const ScenarioSelection & selection, std::shared_ptr<CMapGenOptions> mapGenOpts = {}, bool reloadMods = false) const = 0;
	virtual void setPlayer(PlayerColor color) const = 0;
	virtual void setPlayerName(PlayerColor color, const std::string & name) const = 0;
	virtual void setPlayerHandicap(PlayerColor color, Handicap handicap) const = 0;
	virtual void setPlayerOption(ui8 what, int32_t value, PlayerColor player) const = 0;
	virtual void setDifficulty(int to) const = 0;
	virtual void setTurnTimerInfo(const TurnTimerInfo &) const = 0;
	virtual void setSimturnsInfo(const SimturnsInfo &) const = 0;
	virtual void setExtraOptionsInfo(const ExtraOptionsInfo & info) const = 0;
	virtual void sendMessage(const std::string & txt) const = 0;
	virtual void sendGuiAction(ui8 action) const = 0; // TODO: possibly get rid of it?
	virtual void sendStartGame(bool allowOnlyAI = false, bool verify = true) const = 0;
	virtual void sendRestartGame() const = 0;
};

/// structure to handle running server and connecting to it
class CServerHandler final : public IServerAPI, public LobbyInfo, public INetworkClientListener, public INetworkTimerListener, boost::noncopyable
{
	friend class ApplyOnLobbyHandlerNetPackVisitor;

	std::unique_ptr<INetworkHandler> networkHandler;
	std::shared_ptr<INetworkConnection> networkConnection;
	std::unique_ptr<GlobalLobbyClient> lobbyClient;
	std::unique_ptr<GameChatHandler> gameChat;
	std::unique_ptr<IServerRunner> serverRunner;
	std::unique_ptr<NetworkLagCompensator> networkLagCompensator;
	std::unique_ptr<GameplayReplayer> gameplayReplayer;
	/// Selected once connected, and started once the server has loaded it
	std::optional<ScenarioSelection> scenarioToStart;
	bool reloadModsForScenarioToStart = false;
	std::vector<std::string> localPlayerNames;
	/// Quick save of the running game can be loaded, as reported by the server
	bool quickSaveAvailable = false;

	/// Texts of the map and campaign being set up. Rebuilt on every lobby update, since each one
	/// replaces the lobby state, and texts of the map that is gone must stop shadowing the new one
	std::vector<TranslatorOverlay> lobbyTextOverlays;
	/// Texts of the running game, dropped when it ends
	std::vector<TranslatorOverlay> gameplayTextOverlays;

	void installLobbyTexts();

	std::thread threadNetwork;

	/// Network thread waits on it while main thread reloads game library on LobbyReloadMods, so that next packs are read with the new library
	ConditionalWait libraryReloadWait;
	/// File of the selection that caused the last reload, to select in the list of the new lobby screen
	std::string fileToSelectAfterReload;

	std::atomic<EClientState> state;
	std::atomic<bool> gameplayRetiring = false;
	std::atomic<bool> lowMemoryRecoveryActive = false;
	std::atomic<unsigned int> activeGameplayPackCallbacks = 0;
	std::mutex gameplayPackCallbacksMutex;
	std::condition_variable gameplayPackCallbacksCondition;
	ELoadMode recoveryLoadMode = ELoadMode::SINGLE;
	bool lobbyPreviewMode = false;
	std::function<void()> onLobbyPreviewJoin;

	void threadRunNetwork();
	void waitForServerShutdown();
	/// Network thread, reloads game library with mods required by the server and returns once it is done
	void reloadLibrary(const LobbyReloadMods & pack);
	/// Replaces open windows with the lobby screen
	void openLobbyScreen();
	/// Closes connection to server, if any, without notifying the server
	void closeConnection();

	void onPacketReceived(const NetworkConnectionPtr &, const std::vector<std::byte> & message) override;
	void onConnectionFailed(const std::string & errorMessage) override;
	void onConnectionEstablished(const NetworkConnectionPtr &) override;
	void onDisconnected(const NetworkConnectionPtr &, const std::string & errorMessage) override;
	void onTimer() override;

	void applyPackOnLobbyScreen(CPackForLobby & pack);

	/// Stops replay and interfaces of the running game, they still exist afterwards
	void stopGameplay();
	void waitForGameplayPackCallbacks();
	void completeLowMemoryRecovery(bool openLoadScreen);
	/// Destroys interfaces and game state of a stopped game
	void destroyGameplay();
	/// Ends won scenario of an unfinished campaign, keeping the connection for the lobby of the next scenario
	void endCampaignScenario();

	std::string serverHostname;
	ui16 serverPort;

	bool isServerLocal() const;

public:
	/// High-level connection overlay that is capable of (de)serializing network data
	std::shared_ptr<GameConnection> logicConnection;

	////////////////////
	// FIXME: Bunch of crutches to glue it all together

	/// Campaign started outside of the campaign list, for example from a campaign set
	struct CampaignToStart
	{
		std::string fileURI;
		std::string campaignSet;
	};
	/// Sent once connected, kept until the server selects it, or rejects it
	std::optional<CampaignToStart> campaignToStart;

	ESelectionScreen screenType; // To create lobby UI only after server is setup
	EServerMode serverMode;
	ELoadMode loadMode; // For saves filtering in SelectionTab
	bool hotseatMode;
	bool battleMode;
	////////////////////

	std::unique_ptr<CStopWatch> th;
	std::unique_ptr<CClient> client;

	CServerHandler();
	~CServerHandler();
	
	/// Drops lobby state and windows that hold data of current LIBRARY. Requires no running game
	void onLibraryUnloading();
	/// Makes main menu the active interface and starts its music
	void showMainMenu();
	void resetStateForLobby(EStartMode mode, ESelectionScreen screen, EServerMode serverMode, const std::vector<std::string> & playerNames);
	void startLocalServerAndConnect(bool connectToLobby);
	void connectToServer(const std::string & addr, const ui16 port);

	GameChatHandler & getGameChat();
	GlobalLobbyClient & getGlobalLobby();
	INetworkHandler & getNetworkHandler();
	/// Queue work for the current game. The caller holds the interface mutex.
	void postGameplayTask(std::function<void(std::unique_lock<std::mutex> &)> task);

	// Helpers for lobby state access
	std::set<PlayerColor> getHumanColors();
	PlayerColor myFirstColor() const;
	bool isMyColor(PlayerColor color) const;
	PlayerConnectionID myFirstId() const; // Used by chat only!

	EClientState getState() const;
	void setState(EClientState newState);
	/// Aborts connection attempt requested by player, including already established connection to remote server
	void cancelConnection();

	bool isHost() const;
	bool isGuest() const;
	bool hasQuickSave() const;
	/// Called after a quick save is written, before the server can be asked about it
	void onQuickSaveWritten();
	bool hasRemoteClientInLobby() const;
	bool inLobbyRoom() const;
	bool inGame() const;

	const std::string & getCurrentHostname() const;
	const std::string & getLocalHostname() const;
	const std::string & getRemoteHostname() const;

	ui16 getCurrentPort() const;
	ui16 getLocalPort() const;
	ui16 getRemotePort() const;

	// Lobby server API for UI
	void sendLobbyPack(const CPackForLobby & pack) const override;

	void sendClientConnecting() const override;
	void sendClientDisconnecting() override;
	void startCampaign(const std::string & fileURI, const std::string & campaignSet) const override;
	void setCampaignMap(CampaignScenarioID mapId) const override;
	void setCampaignBonus(int bonusId) const override;
	void setBattleOnlyModeStartInfo(std::shared_ptr<BattleOnlyModeStartInfo> startInfo) const override;
	void selectScenario(const ScenarioSelection & selection, std::shared_ptr<CMapGenOptions> mapGenOpts = {}, bool reloadMods = false) const override;
	void setPlayer(PlayerColor color) const override;
	void setPlayerName(PlayerColor color, const std::string & name) const override;
	void setPlayerHandicap(PlayerColor color, Handicap handicap) const override;
	void setPlayerOption(ui8 what, int32_t value, PlayerColor player) const override;
	void setDifficulty(int to) const override;
	void setTurnTimerInfo(const TurnTimerInfo &) const override;
	void setSimturnsInfo(const SimturnsInfo &) const override;
	void setExtraOptionsInfo(const ExtraOptionsInfo &) const override;
	void sendMessage(const std::string & txt) const override;
	void sendGuiAction(ui8 action) const override;
	void sendRestartGame() const override;
	void sendStartGame(bool allowOnlyAI = false, bool verify = true) const override;

	void startScenarioAfterConnection(const ScenarioSelection & selection, bool reloadMods = false);
	/// Returns file to select in the list after a reload of game library, empty if there is none or it was already taken
	std::string takeFileToSelectAfterReload();
	bool validateGameStart(bool allowOnlyAI = false) const;
	void debugStartTest(std::string filename, bool save = false);

	void startGameplay(std::shared_ptr<CGameState> gameState);
	void quickLoadGame() const;
	void showHighScoresAndEndGameplay(PlayerColor player, bool victory, const StatisticDataSet & statistic);
	void stopNetwork();
	void waitForNetworkThread(bool interfaceMutexHeld = true);
	void endNetwork();
	void endGameplay();
	void restartGameplay();
	/// Recovery is available only in an active local single-player game.
	bool canRecoverFromLowMemory();
	bool requestLowMemoryRecovery();
	/// True while recovery is quiescing gameplay or handing off to the load selection.
	bool isLowMemoryRecoveryActive() const;
	/// Advances recovery; returns true while retirement is still in progress.
	bool pollLowMemoryRecovery(bool openLoadScreen = true);
	/// Drains an accepted recovery before application shutdown. interfaceMutex must be held.
	void drainLowMemoryRecoveryForShutdown();
	/// Called once the server has returned to lobby with the next scenario of the campaign
	void openNextCampaignScenarioLobby();
	void sendNextCampaignScenario() const;
	void startCampaignScenario(std::shared_ptr<CampaignState> ourCampaign, const StatisticDataSet & statistic);
	void showServerError(const std::string & txt) const;

	// TODO: LobbyState must be updated within game so we should always know how many player interfaces our client handle
	int howManyPlayerInterfaces();
	ELoadMode getLoadMode();

	void visitForLobby(CPackForLobby & lobbyPack);
	void visitForClient(CPackForClient & clientPack);

	GameplayReplayer & replayer();

	/// Safe to call at any time, also outside of a running game
	bool isReplayActive() const;

	void sendGamePack(const CPackForServer & pack) const;

	void startLobbyPreview(const std::string & addr, ui16 port, std::function<void()> onJoin);
	void onLobbyPreviewResponse(LobbyModsCheck & pack);
};
