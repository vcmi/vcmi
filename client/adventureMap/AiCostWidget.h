/*
 * AiCostWidget.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../gui/CIntObject.h"

class CFilledTexture;
class CLabel;
class TransparentFilledRectangle;

namespace AiRouter
{
class GameBudget;
}

/// The game's AI spend against its cap, on the host's adventure map (W11 in docs/ai/PLAN-ai-opponents.md).
/// Model players run on the host, so only the host has a budget to show; guests see nothing.
/// Polls the budget once a second, posts the 50/80/100 % warnings to the local chat,
/// and shows per-player details on right-click.
class AiCostWidget : public CIntObject
{
	std::string gameKey;
	std::shared_ptr<AiRouter::GameBudget> budget;
	std::shared_ptr<CFilledTexture> background;
	std::shared_ptr<TransparentFilledRectangle> border;
	std::shared_ptr<TransparentFilledRectangle> barBackground;
	std::shared_ptr<TransparentFilledRectangle> bar;
	std::shared_ptr<CLabel> labelMain;
	std::shared_ptr<CLabel> labelCalls;
	uint32_t sinceUpdate = 0;
	std::string shownText;
	bool shown = false;

	int screenshotStep = 0; ///< VCMI_AI_COST_SCREENSHOTS: next step, 0 = not started
	uint32_t screenshotTimer = 0;

	void update();
	void postWarnings();
	void takeScreenshots(uint32_t msPassed);

public:
	static constexpr int WIDTH = 124;

	/// position: top-left corner on the screen
	explicit AiCostWidget(const Point & position);

	/// Whether the game has model players at all
	static bool gameHasModelPlayers();
	/// Right-click text: per model player its spend, calls, tokens, calls per day and latency
	std::string detailsText() const;

	void tick(uint32_t msPassed) override;
	void show(Canvas & to) override;
	void showAll(Canvas & to) override;
	void showPopupWindow(const Point & cursorPosition) override;
};
