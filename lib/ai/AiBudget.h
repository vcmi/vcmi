/*
 * AiBudget.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "AiTypes.h"

struct StartInfo;

namespace AiRouter
{
/// What one model player has used so far in a game
struct DLL_LINKAGE PlayerSpend
{
	Usage usage; ///< tokens of every call; costUsd counts only API calls
	int64_t calls = 0;
	int64_t failedCalls = 0;
	std::chrono::milliseconds latency{0}; ///< sum over calls
	double reportedUsd = 0; ///< part of usage.costUsd reported by the router or provider
	double estimatedUsd = 0; ///< part of usage.costUsd estimated from token prices
	bool subscription = false; ///< plays through the player's own CLI (W12): calls count against the call cap, not dollars

	JsonNode toJson() const;
};

/// A spend threshold crossed for the first time (50, 80 or 100 percent of a cap)
struct DLL_LINKAGE BudgetWarning
{
	bool calls = false; ///< the subscription call cap, else the dollar cap
	int percent = 0;
};

/// Money all model players of one game may spend together (VCMI_AI_MAX_COST_USD, $20 by default),
/// and the calls players on subscriptions may make together (VCMI_AI_MAX_SUBSCRIPTION_CALLS).
/// Thread safe: model players may think at the same time while the UI reads it.
class DLL_LINKAGE GameBudget
{
	mutable std::mutex mx;
	std::string gameKey;
	double capUsd;
	int64_t callCap; ///< subscription calls per game, 0 = no cap
	Usage spentTotal;
	int64_t calls = 0;
	int64_t subscriptionCalls = 0;
	int64_t refusedCalls = 0;
	std::map<std::string, PlayerSpend> perPlayer;
	bool exhaustionAnnounced = false;
	std::string stopReason; ///< why model players stopped calling models, once they did
	std::set<int> warnedUsd; ///< thresholds already warned about
	std::set<int> warnedCalls;
	std::vector<BudgetWarning> pendingWarnings; ///< not yet taken by the UI
	std::vector<BudgetWarning> allWarnings; ///< for the results file

	void checkThresholds(bool announce);

public:
	static constexpr std::array<int, 3> WARNING_PERCENTS = {50, 80, 100};

	GameBudget(const std::string & gameKey, double capUsd, int64_t callCap = 0);

	/// The key that identifies a game's budget: its start time and map
	static std::string keyOf(const StartInfo * startInfo);
	/// The budget of the game identified by gameKey; created on first use, replaced when another game starts
	static std::shared_ptr<GameBudget> forGame(const std::string & gameKey, double capUsd, int64_t callCap = 0);
	/// The budget of the game in progress, if any model player asked for one
	static std::shared_ptr<GameBudget> current();
	/// The budget of this game, if model players of this process created one (only on the host)
	static std::shared_ptr<GameBudget> find(const std::string & gameKey);

	double cap() const;
	int64_t callCapacity() const;
	double spent() const;
	double remaining() const;
	bool exhausted() const;
	int64_t subscriptionCallsMade() const;
	/// Whether any recorded cost was estimated from token prices instead of reported
	bool hasEstimates() const;
	std::map<std::string, PlayerSpend> players() const;

	/// Whether a call expected to cost about estimatedCostUsd fits; counts the refusals
	bool allows(double estimatedCostUsd);
	/// Whether another subscription call fits the call cap; counts the refusals
	bool allowsSubscriptionCall();
	/// Adds what a call actually used (also for failed calls that were billed).
	/// Subscription calls add tokens and count against the call cap, never against the dollar cap.
	void record(const std::string & player, const Usage & usage, std::chrono::milliseconds latency = std::chrono::milliseconds(0), bool ok = true, bool subscription = false);

	/// After loading a save: what the game had spent before (the larger of this and what is known).
	/// Thresholds already passed are not warned about again.
	void restore(double spentUsd, int64_t callsBefore, int64_t subscriptionCallsBefore = 0);
	/// Model players switch to their fallback for the rest of the game once the budget can't pay for
	/// another call. The first caller gets true (and announces it); later callers get false.
	bool stopModels(const std::string & reason);
	/// Why models were stopped, empty while they may still be called
	std::string stoppedReason() const;

	/// Thresholds crossed since the last call, oldest first
	std::vector<BudgetWarning> takeWarnings();

	JsonNode toJson() const;
};

/// Rough cost of a game for the lobby: chat models use about 4,000 input and 500 output tokens per
/// day (measured in milestone C), decision models about 13 calls of 700 input tokens per day
/// (milestone E). Empty if the model's prices are unknown.
DLL_LINKAGE std::optional<double> estimateGameCostUsd(const ModelInfo & model, int days);
/// Rough cost of one battle for the battle lab: one call per unit turn (~20 calls per battle by default),
/// ~1,500 input / 150 output tokens per chat battle call, ~700 input tokens per decision call.
DLL_LINKAGE std::optional<double> estimateBattleCostUsd(const ModelInfo & model, int unitTurns = 20);

/// One battle turn's reasoning recorded by an in-process ModelAI (W14).
/// Held pending until the action has been applied (actionFinished) so intent never leaks early.
struct DLL_LINKAGE BattleReasoningEntry
{
	std::string player; ///< colour name, e.g. "blue"
	std::string modelName; ///< display name of the model
	int round = 0;
	std::string unitCreatureKey; ///< creature json key (resolved & translated by the UI)
	int64_t unitCount = 0;
	std::string chosenAction;
	std::string reasoning; ///< chat model text, or empty for decision models
	std::optional<double> confidence; ///< decision model confidence, if any
	std::vector<std::pair<std::string, double>> scores; ///< top option scores from decision model
};

/// Implemented by AIs that report their own statistics in the results file (VCMI_RESULTS_FILE)
class DLL_LINKAGE IAiResultsReporter
{
public:
	virtual ~IAiResultsReporter() = default;
	virtual JsonNode aiResults() const = 0;
};

/// Implemented by AIs that expose per-unit-turn battle reasoning in-process (host only, never serialized)
class DLL_LINKAGE IBattleReasoningProvider
{
public:
	virtual ~IBattleReasoningProvider() = default;
	/// Reveals the most recently staged battle turn entry once the action has been applied
	virtual void commitPendingBattleReasoning() = 0;
	/// All revealed entries so far, oldest first
	virtual std::vector<BattleReasoningEntry> battleReasoningEntries() const = 0;
};
}
