/*
 * LobbyNetPackVisitors.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../lib/networkPacks/NetPackVisitor.h"

class GameConnection;

class ClientPermissionsCheckerNetPackVisitor : public ::ICPackVisitor
{
private:
	std::shared_ptr<GameConnection> connection;
	CVCMIServer & srv;
	bool result;

public:
	ClientPermissionsCheckerNetPackVisitor(CVCMIServer & srv, const std::shared_ptr<GameConnection> & connection)
		: connection(connection)
		, srv(srv)
		, result(false)
	{
	}

	bool getResult() const
	{
		return result;
	}

	void visitForLobby(CPackForLobby & pack) override;
	void visitLobbyQuickLoadGame(LobbyQuickLoadGame & pack) override;
	void visitLobbyClientConnected(LobbyClientConnected & pack) override;
	void visitLobbyClientDisconnected(LobbyClientDisconnected & pack) override;
	void visitLobbyRestartGame(LobbyRestartGame & pack) override;
	void visitLobbyNextCampaignScenario(LobbyNextCampaignScenario & pack) override;
	void visitLobbyPrepareStartGame(LobbyPrepareStartGame & pack) override;
	void visitLobbyStartGame(LobbyStartGame & pack) override;
	void visitLobbyChangePlayerOption(LobbyChangePlayerOption & pack) override;
	void visitLobbyChatMessage(LobbyChatMessage & pack) override;
	void visitLobbyGuiAction(LobbyGuiAction & pack) override;
	void visitLobbyPvPAction(LobbyPvPAction & pack) override;
	void visitLobbyDelete(LobbyDelete & pack) override;
	void visitLobbyRequestScenarioList(LobbyRequestScenarioList & pack) override;
	void visitLobbyRequestScenarioInfo(LobbyRequestScenarioInfo & pack) override;
	void visitLobbyRequestQuickLoadInfo(LobbyRequestQuickLoadInfo & pack) override;
	void visitLobbyQueryState(LobbyQueryState & pack) override;
	void visitLobbySetBattleOnlyModeStartInfo(LobbySetBattleOnlyModeStartInfo & pack) override;
	void visitLobbySetMap(LobbySetMap & pack) override;
	void visitLobbySetCampaign(LobbySetCampaign & pack) override;
};

class ApplyOnServerAfterAnnounceNetPackVisitor : public ::ICPackVisitor
{
private:
	CVCMIServer & srv;

public:
	ApplyOnServerAfterAnnounceNetPackVisitor(CVCMIServer & srv)
		: srv(srv)
	{
	}

	void visitForLobby(CPackForLobby & pack) override;
	void visitLobbyQuickLoadGame(LobbyQuickLoadGame & pack) override;
	void visitLobbyClientConnected(LobbyClientConnected & pack) override;
	void visitLobbyClientDisconnected(LobbyClientDisconnected & pack) override;
	void visitLobbyRestartGame(LobbyRestartGame & pack) override;
	void visitLobbyNextCampaignScenario(LobbyNextCampaignScenario & pack) override;
	void visitLobbyStartGame(LobbyStartGame & pack) override;
	void visitLobbyQueryState(LobbyQueryState & pack) override;
};

class ApplyOnServerNetPackVisitor : public ::ICPackVisitor
{
private:
	std::shared_ptr<GameConnection> connection;
	CVCMIServer & srv;
	bool result;

public:
	ApplyOnServerNetPackVisitor(CVCMIServer & srv, const std::shared_ptr<GameConnection> & connection)
		: connection(connection)
		, srv(srv)
		, result(true)
	{
	}

	bool getResult() const
	{
		return result;
	}

	void visitLobbyQuickLoadGame(LobbyQuickLoadGame & pack) override;
	void visitLobbyClientConnected(LobbyClientConnected & pack) override;
	void visitLobbyClientDisconnected(LobbyClientDisconnected & pack) override;
	void visitLobbySetMap(LobbySetMap & pack) override;
	void visitLobbySetCampaign(LobbySetCampaign & pack) override;
	void visitLobbySetCampaignMap(LobbySetCampaignMap & pack) override;
	void visitLobbySetCampaignBonus(LobbySetCampaignBonus & pack) override;
	void visitLobbyRestartGame(LobbyRestartGame & pack) override;
	void visitLobbyNextCampaignScenario(LobbyNextCampaignScenario & pack) override;
	void visitLobbyStartGame(LobbyStartGame & pack) override;
	void visitLobbyChangePlayerOption(LobbyChangePlayerOption & pack) override;
	void visitLobbySetPlayer(LobbySetPlayer & pack) override;
	void visitLobbySetPlayerName(LobbySetPlayerName & pack) override;
	void visitLobbySetPlayerOpponent(LobbySetPlayerOpponent & pack) override;
	void visitLobbySetPlayerHandicap(LobbySetPlayerHandicap & pack) override;
	void visitLobbySetTurnTime(LobbySetTurnTime & pack) override;
	void visitLobbySetExtraOptions(LobbySetExtraOptions & pack) override;
	void visitLobbySetSimturns(LobbySetSimturns & pack) override;
	void visitLobbySetDifficulty(LobbySetDifficulty & pack) override;
	void visitLobbyForceSetPlayer(LobbyForceSetPlayer & pack) override;
	void visitLobbyQueryState(LobbyQueryState & pack) override;
	void visitLobbyPvPAction(LobbyPvPAction & pack) override;
	void visitLobbyDelete(LobbyDelete & pack) override;
	void visitLobbyRequestScenarioList(LobbyRequestScenarioList & pack) override;
	void visitLobbyRequestScenarioInfo(LobbyRequestScenarioInfo & pack) override;
	void visitLobbyRequestQuickLoadInfo(LobbyRequestQuickLoadInfo & pack) override;
	void visitLobbySetBattleOnlyModeStartInfo(LobbySetBattleOnlyModeStartInfo & pack) override;
};
