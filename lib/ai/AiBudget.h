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

namespace AiRouter
{
/// Money all model players of one game may spend together (VCMI_AI_MAX_COST_USD, $20 by default).
/// Thread safe: model players may think at the same time.
class DLL_LINKAGE GameBudget
{
	mutable std::mutex mx;
	std::string gameKey;
	double capUsd;
	Usage spentTotal;
	int64_t calls = 0;
	int64_t refusedCalls = 0;
	std::map<std::string, Usage> perPlayer;
	bool exhaustionAnnounced = false;
	std::string stopReason; ///< why model players stopped calling models, once they did

public:
	GameBudget(const std::string & gameKey, double capUsd);

	/// The budget of the game identified by gameKey; created on first use, replaced when another game starts
	static std::shared_ptr<GameBudget> forGame(const std::string & gameKey, double capUsd);
	/// The budget of the game in progress, if any model player asked for one
	static std::shared_ptr<GameBudget> current();

	double cap() const;
	double spent() const;
	double remaining() const;
	bool exhausted() const;

	/// Whether a call expected to cost about estimatedCostUsd fits; counts the refusals
	bool allows(double estimatedCostUsd);
	/// Adds what a call actually used (also for failed calls that were billed)
	void record(const std::string & player, const Usage & usage);

	/// After loading a save: what the game had spent before (the larger of this and what is known)
	void restore(double spentUsd, int64_t callsBefore);
	/// Model players switch to their fallback for the rest of the game once the budget can't pay for
	/// another call. The first caller gets true (and announces it); later callers get false.
	bool stopModels(const std::string & reason);
	/// Why models were stopped, empty while they may still be called
	std::string stoppedReason() const;

	JsonNode toJson() const;
};

/// Implemented by AIs that report their own statistics in the results file (VCMI_RESULTS_FILE)
class DLL_LINKAGE IAiResultsReporter
{
public:
	virtual ~IAiResultsReporter() = default;
	virtual JsonNode aiResults() const = 0;
};
}
