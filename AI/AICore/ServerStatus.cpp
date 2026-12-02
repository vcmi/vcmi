/*
 * ServerStatus.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ServerStatus.h"

#include "../../lib/UnlockGuard.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/networkPacks/PacksForClient.h"
#include "../../lib/networkPacks/PacksForServer.h"
#include "../../lib/serializer/CTypeList.h"

namespace AICore
{
void ServerStatus::addQuestion(QuestionID questionID)
{
	if(questionID == QuestionID(-1))
		return;
	std::lock_guard lock(mx);
	pendingQuestions.insert(questionID);
}

void ServerStatus::requestSent(const CPackForServer * pack, int requestID)
{
	if(auto answer = dynamic_cast<const QuestionAnswer *>(pack))
	{
		std::lock_guard lock(mx);
		answerRequests[requestID] = answer->questionID;
	}
}

void ServerStatus::requestRealized(const PackageApplied * pa)
{
	std::lock_guard lock(mx);
	if(pa->packType == CTypeList::getInstance().getTypeID<EndTurn>(nullptr) && pa->result)
		turnActive = false;

	if(pa->packType == CTypeList::getInstance().getTypeID<MakeAction>(nullptr) && !pa->result)
	{
		// the server skips the unit's turn instead; the battle options are built to avoid this
		++rejectedBattleActions;
		logAi->warn("AI: the server refused a battle action (%d so far)", rejectedBattleActions);
	}

	if(pa->packType == CTypeList::getInstance().getTypeID<QuestionAnswer>(nullptr))
	{
		auto it = answerRequests.find(pa->requestID);
		if(it != answerRequests.end())
		{
			if(pa->result)
				pendingQuestions.erase(it->second);
			else
				logAi->error("AI: server rejected answer to question %d", it->second.getNum());
			answerRequests.erase(it);
		}
	}
	cv.notify_all();
}

void ServerStatus::playerBlocked(int reason, bool start)
{
	std::lock_guard lock(mx);
	if(start && reason == PlayerBlocked::UPCOMING_BATTLE)
		battleOngoing = true;
	if(reason == PlayerBlocked::ONGOING_MOVEMENT)
		heroMoving = start;
	cv.notify_all();
}

void ServerStatus::heroVisit(bool start)
{
	std::lock_guard lock(mx);
	visitsInProgress += start ? 1 : -1;
	vstd::amax(visitsInProgress, 0);
	cv.notify_all();
}

void ServerStatus::battleStarted()
{
	std::lock_guard lock(mx);
	battleOngoing = true;
}

void ServerStatus::battleEnded()
{
	std::lock_guard lock(mx);
	battleOngoing = false;
	cv.notify_all();
}

void ServerStatus::setHavingTurn(bool value)
{
	std::lock_guard lock(mx);
	if(value)
		++turnNumber;
	turnActive = value;
}

int ServerStatus::battleActionsRejected() const
{
	std::lock_guard lock(mx);
	return rejectedBattleActions;
}

int ServerStatus::currentTurn() const
{
	std::lock_guard lock(mx);
	return turnNumber;
}

bool ServerStatus::havingTurn(int turn) const
{
	std::lock_guard lock(mx);
	return turnActive && turnNumber == turn;
}

bool ServerStatus::havingTurn() const
{
	std::lock_guard lock(mx);
	return turnActive;
}

void ServerStatus::setGameEnded()
{
	std::lock_guard lock(mx);
	ended = true;
	cv.notify_all();
}

bool ServerStatus::gameEnded() const
{
	std::lock_guard lock(mx);
	return ended;
}

void ServerStatus::setPlannedTeleportExit(const int3 & tile)
{
	std::lock_guard lock(mx);
	teleportExit = tile;
}

int3 ServerStatus::plannedTeleportExit() const
{
	std::lock_guard lock(mx);
	return teleportExit;
}

void ServerStatus::setPlannedExchange(const std::optional<PlannedExchange> & exchange)
{
	std::lock_guard lock(mx);
	exchange_ = exchange;
}

std::optional<ServerStatus::PlannedExchange> ServerStatus::plannedExchange() const
{
	std::lock_guard lock(mx);
	return exchange_;
}

void ServerStatus::waitTillFree()
{
	auto unlock = vstd::makeUnlockSharedGuard(CGameState::mutex);
	std::unique_lock lock(mx);
	cv.wait(lock, [this]()
	{
		return ended || (!battleOngoing && !heroMoving && visitsInProgress == 0 && pendingQuestions.empty());
	});
}
}
