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

#include "../StartInfo.h"

namespace AiRouter
{
namespace
{
std::mutex currentMutex;
std::shared_ptr<GameBudget> currentBudget;

constexpr double CHAT_INPUT_TOKENS_PER_DAY = 4000;
constexpr double CHAT_OUTPUT_TOKENS_PER_DAY = 500;
constexpr double DECISION_CALLS_PER_DAY = 13;
constexpr double DECISION_INPUT_TOKENS_PER_CALL = 700;
constexpr double CHAT_BATTLE_INPUT_TOKENS_PER_CALL = 1500;
constexpr double CHAT_BATTLE_OUTPUT_TOKENS_PER_CALL = 150;
}

JsonNode PlayerSpend::toJson() const
{
	JsonNode result = usage.toJson();
	result["calls"].Integer() = calls;
	result["failed_calls"].Integer() = failedCalls;
	result["reported_usd"].Float() = reportedUsd;
	result["estimated_usd"].Float() = estimatedUsd;
	result["avg_latency_ms"].Integer() = calls > 0 ? latency.count() / calls : 0;
	if(subscription)
		result["subscription"].Bool() = true;
	return result;
}

GameBudget::GameBudget(const std::string & gameKey, double capUsd, int64_t callCap)
	: gameKey(gameKey)
	, capUsd(capUsd)
	, callCap(callCap)
{
}

std::string GameBudget::keyOf(const StartInfo * startInfo)
{
	return startInfo ? std::to_string(startInfo->startTime) + "|" + startInfo->fileURI : "game";
}

std::shared_ptr<GameBudget> GameBudget::forGame(const std::string & gameKey, double capUsd, int64_t callCap)
{
	std::lock_guard lock(currentMutex);
	if(!currentBudget || currentBudget->gameKey != gameKey)
		currentBudget = std::make_shared<GameBudget>(gameKey, capUsd, callCap);
	return currentBudget;
}

std::shared_ptr<GameBudget> GameBudget::current()
{
	std::lock_guard lock(currentMutex);
	return currentBudget;
}

std::shared_ptr<GameBudget> GameBudget::find(const std::string & gameKey)
{
	std::lock_guard lock(currentMutex);
	if(currentBudget && currentBudget->gameKey == gameKey)
		return currentBudget;
	return nullptr;
}

double GameBudget::cap() const
{
	std::lock_guard lock(mx);
	return capUsd;
}

int64_t GameBudget::callCapacity() const
{
	std::lock_guard lock(mx);
	return callCap;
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

int64_t GameBudget::subscriptionCallsMade() const
{
	std::lock_guard lock(mx);
	return subscriptionCalls;
}

bool GameBudget::hasEstimates() const
{
	std::lock_guard lock(mx);
	for(const auto & entry : perPlayer)
		if(entry.second.estimatedUsd > 0)
			return true;
	return false;
}

std::map<std::string, PlayerSpend> GameBudget::players() const
{
	std::lock_guard lock(mx);
	return perPlayer;
}

bool GameBudget::allows(double estimatedCostUsd)
{
	std::lock_guard lock(mx);
	if(spentTotal.costUsd + std::max(0.0, estimatedCostUsd) <= capUsd && spentTotal.costUsd < capUsd)
		return true;
	++refusedCalls;
	return false;
}

bool GameBudget::allowsSubscriptionCall()
{
	std::lock_guard lock(mx);
	if(callCap <= 0 || subscriptionCalls < callCap)
		return true;
	++refusedCalls;
	return false;
}

void GameBudget::record(const std::string & player, const Usage & usage, std::chrono::milliseconds latency, bool ok, bool subscription)
{
	std::lock_guard lock(mx);
	Usage counted = usage;
	if(subscription)
	{
		// the CLI's cost figure is what the call would cost on an API, not money the player pays
		counted.costUsd = 0;
		counted.costReported = false;
		++subscriptionCalls;
	}
	spentTotal += counted;
	PlayerSpend & spend = perPlayer[player];
	spend.usage += counted;
	spend.subscription = spend.subscription || subscription;
	++spend.calls;
	if(!ok)
		++spend.failedCalls;
	spend.latency += latency;
	if(counted.costReported)
		spend.reportedUsd += counted.costUsd;
	else
		spend.estimatedUsd += counted.costUsd;
	++calls;
	checkThresholds(true);
}

void GameBudget::checkThresholds(bool announce)
{
	const double usdPercent = capUsd > 0 ? 100.0 * spentTotal.costUsd / capUsd : 0;
	const double callPercent = callCap > 0 ? 100.0 * static_cast<double>(subscriptionCalls) / static_cast<double>(callCap) : 0;
	for(int percent : WARNING_PERCENTS)
	{
		if(usdPercent >= percent && warnedUsd.insert(percent).second && announce)
		{
			pendingWarnings.push_back({false, percent});
			allWarnings.push_back({false, percent});
			logGlobal->info("AI budget: the game's model players have spent %d%% of the game's cap", percent);
		}
		if(callPercent >= percent && warnedCalls.insert(percent).second && announce)
		{
			pendingWarnings.push_back({true, percent});
			allWarnings.push_back({true, percent});
			logGlobal->info("AI budget: the game's subscription players have made %d%% of the game's call cap", percent);
		}
	}
}

void GameBudget::restore(double spentUsd, int64_t callsBefore, int64_t subscriptionCallsBefore)
{
	std::lock_guard lock(mx);
	if(spentUsd > spentTotal.costUsd)
	{
		spentTotal.costUsd = spentUsd;
		spentTotal.costReported = false;
	}
	calls = std::max(calls, callsBefore);
	subscriptionCalls = std::max(subscriptionCalls, subscriptionCallsBefore);
	checkThresholds(false);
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

std::vector<BudgetWarning> GameBudget::takeWarnings()
{
	std::lock_guard lock(mx);
	std::vector<BudgetWarning> result;
	result.swap(pendingWarnings);
	return result;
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
	if(callCap > 0 || subscriptionCalls > 0)
	{
		result["subscription_call_cap"].Integer() = callCap;
		result["subscription_calls"].Integer() = subscriptionCalls;
	}
	if(!stopReason.empty())
		result["models_stopped"].String() = stopReason;
	result["usage"] = spentTotal.toJson();
	result["warnings"].Vector();
	for(const auto & warning : allWarnings)
	{
		JsonNode entry;
		entry["cap"].String() = warning.calls ? "subscription_calls" : "usd";
		entry["percent"].Integer() = warning.percent;
		result["warnings"].Vector().push_back(entry);
	}
	for(const auto & [player, spend] : perPlayer)
		result["players"][player] = spend.toJson();
	return result;
}

std::optional<double> estimateGameCostUsd(const ModelInfo & model, int days)
{
	if(model.inputCostPerToken <= 0 && model.outputCostPerToken <= 0)
		return std::nullopt;
	if(model.kind == ModelKind::DECISION)
		return days * DECISION_CALLS_PER_DAY * DECISION_INPUT_TOKENS_PER_CALL * model.inputCostPerToken;
	return days * (CHAT_INPUT_TOKENS_PER_DAY * model.inputCostPerToken + CHAT_OUTPUT_TOKENS_PER_DAY * model.outputCostPerToken);
}

std::optional<double> estimateBattleCostUsd(const ModelInfo & model, int unitTurns)
{
	if(model.inputCostPerToken <= 0 && model.outputCostPerToken <= 0)
		return std::nullopt;
	if(model.kind == ModelKind::DECISION)
		return unitTurns * DECISION_INPUT_TOKENS_PER_CALL * model.inputCostPerToken;
	return unitTurns * (CHAT_BATTLE_INPUT_TOKENS_PER_CALL * model.inputCostPerToken + CHAT_BATTLE_OUTPUT_TOKENS_PER_CALL * model.outputCostPerToken);
}
}
