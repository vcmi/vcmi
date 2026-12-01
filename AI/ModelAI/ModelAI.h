/*
 * ModelAI.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "ScriptedPolicy.h"

#include "../AICore/CoreAdventureAI.h"
#include "../../lib/ai/AiBudget.h"
#include "../../lib/ai/AiCatalog.h"
#include "../../lib/ai/AiConfig.h"

class HttpClient;
class HttpCancellation;

/// Adventure AI played by an AI model through a router (opponent ids such as "litellm:<model>",
/// "openai-decisions:gpt-6-luna", "openrouter-decisions:typesafe/jev-1.14").
///
/// Milestone B skeleton (docs/ai/PLAN-ai-opponents.md): it loads its configuration, lists the
/// router's models and asks the model once per turn to pick one of the adventure-map options
/// (a chat model through a choose_option tool, a decision model directly). That pick is played
/// first; the scripted fallback (ScriptedPolicy) plays the rest of the turn. Battles go to
/// VCMI's battle AI and dialogs get default answers. The full chat policy is W6.
///
/// Spend is tracked from the first call: every call counts against the game's budget
/// (VCMI_AI_MAX_COST_USD, $20 by default, shared by all model players) and the optional per-turn
/// cap. Calls that would not fit are not made. Errors, timeouts and invalid replies never stall
/// the game: the scripted fallback plays instead, and every fallback is counted.
class DLL_EXPORT ModelAI : public AICore::CoreAdventureAI, public AiRouter::IAiResultsReporter
{
	std::string opponentId;
	std::optional<AiRouter::OpponentId> id;
	AiRouter::AiConfig config;
	std::shared_ptr<AiRouter::GameBudget> budget;
	std::shared_ptr<HttpCancellation> cancellation;
#ifdef ENABLE_LIBCURL
	std::unique_ptr<HttpClient> http;
	AiRouter::ModelClients clients;
#endif
	double inputCostPerToken = 0; ///< from the router's model info, for estimates before a call
	ScriptedPolicy fallback;

	// Per turn, touched only by the turn's worker thread
	bool consultedThisTurn = false;
	double turnSpentUsd = 0;
	std::chrono::steady_clock::time_point turnStarted;

	// Statistics for the results file
	mutable std::mutex statsMutex;
	bool modelReady = false;
	std::string setupError;
	std::string lastError;
	int64_t calls = 0;
	int64_t failedCalls = 0;
	int64_t retries = 0;
	int64_t modelActions = 0;
	int64_t fallbackActions = 0;
	int64_t fallbackTurns = 0;
	int64_t turns = 0;
	int64_t skippedForBudget = 0;
	int64_t skippedForTurnTime = 0;
	std::chrono::milliseconds totalLatency{0};
	AiRouter::Usage usage;

	/// Asks the model to pick one of the state's options; empty node if it didn't (error, budget, ...)
	JsonNode consultModel(const JsonNode & state);
	JsonNode compactState(const JsonNode & state) const;
	void recordCall(const AiRouter::Usage & callUsage, bool ok, std::chrono::milliseconds latency, const std::string & error);
	bool budgetAllows(size_t requestChars);

protected:
	std::string aiName() const override;
	void onGameStart() override;
	JsonNode chooseAction(const JsonNode & state) override;
	void onTurnStarted() override;
	bool controlsDialogs() const override;
	bool controlsBattles() const override;
	void interrupt() override;

public:
	explicit ModelAI(const std::string & opponentId);
	~ModelAI() override;

	JsonNode aiResults() const override;
};
