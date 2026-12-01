/*
 * AiBudget.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "AiBudget.h"

namespace AiRouter
{
namespace
{
std::mutex currentMutex;
std::shared_ptr<GameBudget> currentBudget;
}

GameBudget::GameBudget(const std::string & gameKey, double capUsd)
	: gameKey(gameKey)
	, capUsd(capUsd)
{
}

std::shared_ptr<GameBudget> GameBudget::forGame(const std::string & gameKey, double capUsd)
{
	std::lock_guard lock(currentMutex);
	if(!currentBudget || currentBudget->gameKey != gameKey)
		currentBudget = std::make_shared<GameBudget>(gameKey, capUsd);
	return currentBudget;
}

std::shared_ptr<GameBudget> GameBudget::current()
{
	std::lock_guard lock(currentMutex);
	return currentBudget;
}

double GameBudget::cap() const
{
	std::lock_guard lock(mx);
	return capUsd;
}

double GameBudget::spent() const
{
	std::lock_guard lock(mx);
	return spentTotal.costUsd;
}

double GameBudget::remaining() const
{
	std::lock_guard lock(mx);
	return std::max(0.0, capUsd - spentTotal.costUsd);
}

bool GameBudget::exhausted() const
{
	return remaining() <= 0;
}

bool GameBudget::allows(double estimatedCostUsd)
{
	std::lock_guard lock(mx);
	if(spentTotal.costUsd + std::max(0.0, estimatedCostUsd) <= capUsd && spentTotal.costUsd < capUsd)
		return true;
	++refusedCalls;
	return false;
}

void GameBudget::record(const std::string & player, const Usage & usage)
{
	std::lock_guard lock(mx);
	spentTotal += usage;
	perPlayer[player] += usage;
	++calls;
}

void GameBudget::restore(double spentUsd, int64_t callsBefore)
{
	std::lock_guard lock(mx);
	if(spentUsd > spentTotal.costUsd)
	{
		spentTotal.costUsd = spentUsd;
		spentTotal.costReported = false;
	}
	calls = std::max(calls, callsBefore);
}

bool GameBudget::stopModels(const std::string & reason)
{
	std::lock_guard lock(mx);
	if(exhaustionAnnounced)
		return false;
	exhaustionAnnounced = true;
	stopReason = reason;
	return true;
}

std::string GameBudget::stoppedReason() const
{
	std::lock_guard lock(mx);
	return stopReason;
}

JsonNode GameBudget::toJson() const
{
	std::lock_guard lock(mx);
	JsonNode result;
	result["cap_usd"].Float() = capUsd;
	result["spent_usd"].Float() = spentTotal.costUsd;
	result["exhausted"].Bool() = spentTotal.costUsd >= capUsd;
	result["calls"].Integer() = calls;
	result["calls_refused_by_budget"].Integer() = refusedCalls;
	if(!stopReason.empty())
		result["models_stopped"].String() = stopReason;
	result["usage"] = spentTotal.toJson();
	for(const auto & [player, usage] : perPlayer)
		result["players"][player] = usage.toJson();
	return result;
}
}
