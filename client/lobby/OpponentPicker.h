/*
 * OpponentPicker.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../windows/GUIClasses.h"

/// One line of the opponent picker
struct OpponentChoice
{
	std::string id; ///< opponent id to send; empty for headers, status lines and refresh
	std::string label; ///< as shown, with VCMI colour markup
	std::string tooltip; ///< right-click text
	bool selectable = false;
	bool refresh = false; ///< reloads the model list
	std::string reason; ///< why it can't be picked, for unavailable models
};

/// What the configured AI router offers, for the lobby: loaded on a background thread when asked,
/// kept for about a minute, refreshed on demand. Built-in AIs need no network and are always listed.
class OpponentCatalog
{
	struct State;
	std::shared_ptr<State> state;

	OpponentCatalog();

public:
	static OpponentCatalog & get();

	/// Starts loading the router's models if nothing is loaded, the list is older than a minute, or force
	void ensureFresh(bool force = false);
	bool loading() const;
	/// Seconds since the last load finished, or -1 if none did
	int ageSeconds() const;
	/// One line about the router: "Router: 50 models", "Router unreachable: ...", "No AI router configured"
	std::string routerStatus() const;

	/// Every line of the picker, in groups: VCMI, chat models by provider, decision models, the slot's
	/// chat model paired with each decision model for battles (composites, D6), external bot (only
	/// when enabled in settings), then the refresh line. current: the slot's opponent now
	std::vector<OpponentChoice> choices(const std::string & current = {}) const;
	/// Picker lines for a battle-only side: Human (when allowHuman), built-in battle AIs, chat & decision
	/// models (subscriptions greyed as too slow per unit turn), external bot, refresh.
	std::vector<OpponentChoice> battleChoices(const std::string & current = {}, bool allowHuman = true) const;
	/// Right-click text for an opponent id: name, id, kind, who plays its battles, availability
	std::string describe(const std::string & opponentId) const;
	/// Short single-battle cost estimate (e.g. "~$0.01/battle") and cap text for the battle lab
	std::string battleCostEstimate(const std::string & opponentId) const;
	double maxCostUsd() const;

	/// Called on the main thread whenever a load finishes
	void setListener(std::function<void()> listener);
};

/// The opponent picker of one computer slot in the lobby (host only)
class OpponentPickerWindow : public CObjectListWindow
{
	PlayerColor color;

public:
	OpponentPickerWindow(PlayerColor color, const std::vector<OpponentChoice> & choices, const std::string & current, const std::string & title, const std::string & description);

	PlayerColor getColor() const { return color; }

	/// Opens the picker for a slot, with the catalog as it is now (it reopens itself when a load finishes)
	static void open(PlayerColor color, const std::string & current);
	/// Remembers the choice for new games with this colour
	static void remember(PlayerColor color, const std::string & opponentId);
};
