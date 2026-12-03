/*
 * BattleLabResultWindow.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../windows/CWindowObject.h"
#include "../../lib/StartInfo.h"

class CButton;
class CLabel;
class CTextBox;
class FilledTexturePlayerColored;

struct BattleLabSideOutcome
{
	std::string label;
	std::string controllerName;
	std::vector<std::pair<std::string, int>> casualties;
	int64_t aiValueLost = 0;
	int64_t calls = 0;
	double costUsd = 0.0;
	int64_t avgLatencyMs = 0;
	bool isModel = false;
};

struct BattleLabOutcome
{
	std::string winnerText;
	int rounds = 0;
	std::array<BattleLabSideOutcome, 2> sides;
	std::shared_ptr<BattleOnlyModeStartInfo> setup;
};

/// Result window shown after a battle-only match finishes: winner, rounds, losses and AI spend,
/// with actions to Repeat, Repeat with a new seed, Swap sides, Edit setup, Main menu or Exit.
class BattleLabResultWindow : public CWindowObject
{
	std::shared_ptr<FilledTexturePlayerColored> bg;
	std::shared_ptr<CLabel> titleLabel;
	std::shared_ptr<CLabel> winnerLabel;
	std::shared_ptr<CLabel> roundsLabel;
	std::shared_ptr<CTextBox> summaryBox;

	std::shared_ptr<CButton> btnRepeat;
	std::shared_ptr<CButton> btnRepeatNewSeed;
	std::shared_ptr<CButton> btnSwap;
	std::shared_ptr<CButton> btnEdit;
	std::shared_ptr<CButton> btnMainMenu;
	std::shared_ptr<CButton> btnExit;

	BattleLabOutcome outcome;

	void launchSetup(std::shared_ptr<BattleOnlyModeStartInfo> setup);
	void editSetup();

public:
	explicit BattleLabResultWindow(BattleLabOutcome outcome);
};
