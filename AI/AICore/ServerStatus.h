/*
 * ServerStatus.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/constants/EntityIdentifiers.h"
#include "../../lib/int3.h"

struct CPackForServer;
struct PackageApplied;

namespace AICore
{
/// What the server is still processing for an AI player: battles, hero movement, object visits,
/// unanswered questions and the end of turn. Mirrors the parts of Nullkiller2's AIStatus the
/// front ends need. Thread safe; fed from the game's event callbacks.
class ServerStatus
{
public:
	/// What an "exchange" action moves once the two heroes' exchange window opens
	struct PlannedExchange
	{
		ObjectInstanceID hero; ///< the hero that walks
		ObjectInstanceID other;
		std::string army; ///< "give" (hero to other), "take" or "none"
		std::string artifacts;
		int stacksMoved = -1; ///< set when the exchange ran; -1 = not yet
		bool artifactsMoved = false;
	};

private:
	mutable std::mutex mx;
	std::condition_variable cv;
	bool battleOngoing = false;
	bool heroMoving = false;
	bool turnActive = false;
	int turnNumber = 0; ///< counts the turns given to this player (see havingTurn(int))
	int rejectedBattleActions = 0; ///< battle actions the server refused (the unit lost its turn)
	bool ended = false;
	int visitsInProgress = 0;
	std::set<QuestionID> pendingQuestions;
	std::map<int, QuestionID> answerRequests;

	/// Exit chosen by the path a hero is walking, for the teleport dialog that follows
	int3 teleportExit = int3(-1);
	std::optional<PlannedExchange> exchange_; ///< set by an "exchange" action, for the exchange window that follows

public:
	/// Registers a question the server waits for us to answer (ignores QuestionID(-1))
	void addQuestion(QuestionID questionID);

	void requestSent(const CPackForServer * pack, int requestID);
	void requestRealized(const PackageApplied * pa);
	void playerBlocked(int reason, bool start);
	void heroVisit(bool start);
	void battleStarted();
	void battleEnded();

	void setHavingTurn(bool value);
	bool havingTurn() const;
	/// The turn that started last
	int currentTurn() const;
	/// How many of this player's battle actions the server has refused so far
	int battleActionsRejected() const;
	/// Whether the player still has that turn. The next turn can start while the thread that ended
	/// the previous one still checks whether that worked; ending it too would skip it.
	bool havingTurn(int turn) const;

	/// The game ended for this player, or the AI is shutting down; wakes every waiter
	void setGameEnded();
	bool gameEnded() const;

	void setPlannedTeleportExit(const int3 & tile);
	int3 plannedTeleportExit() const;

	void setPlannedExchange(const std::optional<PlannedExchange> & exchange);
	std::optional<PlannedExchange> plannedExchange() const;

	/// Blocks until no battle, movement, visit or question is in progress (or the game ended).
	/// Releases the caller's shared lock on the game state while waiting.
	void waitTillFree();
};
}
