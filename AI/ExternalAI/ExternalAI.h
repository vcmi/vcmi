/*
 * ExternalAI.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/callback/CAdventureAI.h"

class AsyncRunner;
class CCallback;
class PathfinderCache;
class JsonNode;
class CGHeroInstance;
class CGTownInstance;

/// Adventure AI that hands every adventure-map decision to an external process.
///
/// The process listens on a TCP port on localhost (env VCMI_EXTERNAL_AI_PORT, default 7777).
/// Messages are one JSON object per line in both directions:
///   AI -> process: {"type":"hello"}, {"type":"state",...}, {"type":"game_over",...}
///   process -> AI: one action per "state": move / build / recruit / recruit_hero / end_turn
/// Battles are delegated to the configured combat AI; dialogs are answered with defaults.
class DLL_EXPORT ExternalAI : public CAdventureAI
{
	std::shared_ptr<CCallback> cc;
	std::unique_ptr<AsyncRunner> asyncTasks;
	std::unique_ptr<PathfinderCache> pathfinderCache;

	// Status of things the server is still processing for us
	std::mutex mx;
	std::condition_variable cv;
	bool battleOngoing = false;
	bool heroMoving = false;
	bool havingTurn = false;
	bool gameEnded = false;
	int visitsInProgress = 0;
	std::set<QuestionID> pendingQuestions;
	std::map<int, QuestionID> answerRequests;

	// Connection to the external process
	int sock = -1;
	std::string readBuffer;
	std::mutex sendMutex;

	void connectToController();
	void sendMessage(const JsonNode & message);
	JsonNode receiveMessage();

	void addQuestion(QuestionID questionID);
	void answerAsync(QuestionID questionID, int selection);
	void waitTillFree();

	void playTurn();
	JsonNode describeState(const JsonNode & lastResult);
	JsonNode describeHero(const CGHeroInstance * hero);
	JsonNode describeTown(const CGTownInstance * town);
	JsonNode executeAction(const JsonNode & action, bool & endTurn);
	JsonNode moveHero(const CGHeroInstance * hero, const int3 & destination);
	void finishTurn();

public:
	ExternalAI();
	~ExternalAI() override;

	std::string getBattleAIName() const override;

	void initGameInterface(std::shared_ptr<Environment> env, std::shared_ptr<CCallback> callback) override;
	void yourTurn(QuestionID questionID) override;
	void finish() override;

	void heroGotLevel(const CGHeroInstance * hero, PrimarySkill pskill, const std::vector<SecondarySkill> & skills, bool moreLevelsFollow, QuestionID questionID) override;
	void commanderGotLevel(const CCommanderInstance * commander, std::vector<ui32> skills, bool moreLevelsFollow, QuestionID questionID) override;
	void showBlockingDialog(const std::string & text, const std::vector<Component> & components, QuestionID questionID, const int soundID, bool selection, bool cancel, bool safeToAutoaccept) override;
	void showTeleportDialog(const CGHeroInstance * hero, TeleportChannelID channel, TTeleportExitsList exits, bool impassable, QuestionID questionID) override;
	void showGarrisonDialog(const CArmedInstance * up, const CGHeroInstance * down, QuestionID questionID, const MetaString & customTitle) override;
	void showMapObjectSelectDialog(QuestionID questionID, const Component & icon, const MetaString & title, const MetaString & description, const std::vector<ObjectInstanceID> & objects) override;
	void showRecruitmentDialog(const CGDwelling * dwelling, const CArmedInstance * dst, int level, QuestionID questionID) override;
	void showMarketWindow(const IMarket * market, const CGHeroInstance * visitor, QuestionID questionID) override;
	void showUniversityWindow(const IMarket * market, const CGHeroInstance * visitor, QuestionID questionID) override;
	void showTavernWindow(const CGObjectInstance * object, const CGHeroInstance * visitor, QuestionID questionID) override;
	void heroExchangeStarted(ObjectInstanceID hero1, ObjectInstanceID hero2, QuestionID questionID) override;
	std::optional<BattleAction> makeSurrenderRetreatDecision(const BattleID & battleID, const BattleStateInfoForRetreat & battleState) override;

	void requestSent(const CPackForServer * pack, int requestID) override;
	void requestRealized(PackageApplied * pa) override;
	void playerBlocked(int reason, bool start) override;
	void heroVisit(const CGHeroInstance * visitor, const CGObjectInstance * visitedObj, bool start) override;
	void battleStart(const BattleID & battleID, const CCreatureSet * army1, const CCreatureSet * army2, int3 tile, const CGHeroInstance * hero1, const CGHeroInstance * hero2, BattleSide side, bool replayAllowed) override;
	void battleEnd(const BattleID & battleID, const BattleResult * br, QuestionID questionID) override;
	void battleEnded() override;
	void gameOver(PlayerColor player, const EVictoryLossCheckResult & victoryLossCheckResult) override;
};
