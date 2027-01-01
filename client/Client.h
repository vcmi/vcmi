/*
 * Client.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include <memory>
#include <vcmi/Environment.h>

#include "../lib/callback/BattleInterfaceHost.h"
#include "../lib/callback/IClient.h"
#include "../lib/callback/CGameInfoCallback.h"
#include "../lib/ConditionalWait.h"
#include "../lib/ResourceSet.h"


struct CPackForClient;
struct CPackForServer;
class IBattlePacksReceiver;
class CBattleGameInterface;
class CGameInterface;
class BattleAction;
class BattleInfo;
struct BankConfig;
class CCallback;
class CBattleCallback;

namespace events
{
	class EventBus;
}

class CClient;
class CBaseForCLApply;

template<typename T>
class ThreadSafeVector
{
	using TLock = std::unique_lock<std::mutex>;
	std::vector<T> items;
	std::mutex mx;
	std::condition_variable cond;
	std::atomic<bool> isTerminating = false;

public:
	void requestTermination()
	{
		isTerminating = true;
		clear();
	}

	void clear()
	{
		TLock lock(mx);
		items.clear();
		cond.notify_all();
	}

	void pushBack(const T & item)
	{
		assert(!isTerminating);

		TLock lock(mx);
		items.push_back(item);
		cond.notify_all();
	}

	void waitWhileContains(const T & item)
	{
		TLock lock(mx);
		cond.wait(lock, [this, &item](){ return !vstd::contains(items, item);});

		if (isTerminating)
			throw TerminationRequestedException();
	}

	bool tryRemovingElement(const T & item) //returns false if element was not present
	{
		assert(!isTerminating);

		TLock lock(mx);
		auto itr = vstd::find(items, item);
		if(itr == items.end()) //not in container
		{
			return false;
		}

		items.erase(itr);
		cond.notify_all();
		return true;
	}
};

class CPlayerEnvironment : public Environment
{
public:
	PlayerColor player;
	CClient * cl;
	std::shared_ptr<CCallback> mainCallback;

	CPlayerEnvironment(PlayerColor player_, CClient * cl_, std::shared_ptr<CCallback> mainCallback_);
	const Services * services() const override;
	const BattleCb * battle(const BattleID & battle) const override;
	const GameCb * game() const override;
};

/// Complete set of gameplay state that CClient operates on.
/// Swapped out as a whole while a replay is being shown, so that the live game is left untouched.
struct ClientSession
{
	std::shared_ptr<CGameState> gamestate;
	std::map<PlayerColor, std::shared_ptr<CGameInterface>> playerint;
	std::map<PlayerColor, std::shared_ptr<CBattleGameInterface>> battleints;
	std::map<PlayerColor, std::vector<std::shared_ptr<IBattlePacksReceiver>>> additionalBattleInts;
	std::map<PlayerColor, std::shared_ptr<CBattleCallback>> battleCallbacks;
	std::map<PlayerColor, std::shared_ptr<CPlayerEnvironment>> playerEnvironments;
	std::set<PlayerColor> advInterfaceReadySent;
};

/// Class which handles client - server logic
class CClient : public Environment, public IClient, public BattleInterfaceHost, public ClientSession
{
	int requestCounter = 1;

public:
	CClient();
	~CClient();

	const Services * services() const override;
	const BattleCb * battle(const BattleID & battle) const override;
	const GameCb * game() const override;

	std::shared_ptr<CGameState> gameStatePtr() { return gamestate; }
	CGameState & gameState() { return *gamestate; }
	const CGameState & gameState() const { return *gamestate; }
	IGameInfoCallback & gameInfo();

	void newGame(std::shared_ptr<CGameState> gameState);
	void loadGame(std::shared_ptr<CGameState> gameState);

	void endNetwork();
	void finishGameplay();
	void endGame();

	void initMapHandler();
	void initPlayerEnvironments();
	void initPlayerInterfaces();
	std::string aiNameForPlayer(const PlayerSettings & ps, bool battleAI, bool alliedToHuman) const; //empty means no AI -> human
	std::string aiNameForPlayer(bool battleAI, bool alliedToHuman) const;
	void installNewPlayerInterface(std::shared_ptr<CGameInterface> gameInterface, PlayerColor color, bool battlecb = false);
	void installNewBattleInterface(std::shared_ptr<CBattleGameInterface> battleInterface, PlayerColor color, bool needCallback = true);

	//Set of metrhods that allows adding more interfaces for this player that'll receive game event call-ins.
	void registerBattleInterface(std::shared_ptr<IBattlePacksReceiver> battleEvents, PlayerColor color);
	void unregisterBattleInterface(std::shared_ptr<IBattlePacksReceiver> battleEvents, PlayerColor color);

	ThreadSafeVector<int> waitingRequest;

	/// While set, this client only observes a replay and must not send anything to the server
	std::atomic<bool> observerMode = false;

	void handlePack(CPackForClient & pack); //applies the given pack and deletes it

	/// Applies the pack on gamestate only, without notifying any interface.
	/// Used by the replay system to fast-forward to the turn that shall be shown.
	/// Just like handlePack(), the caller must already hold the interface mutex.
	void applyPackSilently(CPackForClient & pack);

	/// Replaces the entire gameplay state of this client and returns the previous one
	ClientSession swapSession(ClientSession replacement);

	/// Creates a callback and a human interface for a single player of the currently installed gamestate.
	/// Unlike initPlayerInterfaces() this never creates any AI and never talks to the server.
	void installObserverInterface(PlayerColor color);

	/// Adds a human interface that only watches the game, without owning any player.
	/// Requires session/spectate to be set, see CClient::battleStarted().
	void installSpectatorInterface();
	void removeSpectatorInterface();

	/// Starts a turn on this client only, without asking the server for one.
	void giveTurnLocally(PlayerColor color);

	/// The gosolo cheat: hands every human player on this client to an AI, showing as much of the
	/// game as the mode asks for, or gives control back. Expects the interface mutex to be held, and
	/// must not be called from a netpack visitor - it replaces the very interfaces those iterate over.
	void toggleAiSolo(EAiSoloMode mode, bool ownVision = false);

	int sendRequest(const CPackForServer & request, PlayerColor player, bool waitTillRealize) override; //returns ID given to that request
	std::optional<BattleAction> makeSurrenderRetreatDecision(PlayerColor player, const BattleID & battleID, const BattleStateInfoForRetreat & battleState) override;

	// BattleInterfaceHost impl
	void forEachBattleInterface(const BattleInfo & battle, const std::function<void(IBattlePacksReceiver &)> & functor) override;
	void battleStarted(const BattleID & battle) override;
	void battleFinished(const BattleID & battleID) override;
	void startPlayerBattleAction(const BattleID & battleID, PlayerColor color) override;

	friend class CCallback; //handling players actions
	friend class CBattleCallback; //handling players actions

	void removeGUI() const;

private:
	std::optional<PlayerColor> findPlayerColorForSpectatorInterface() const;
};
