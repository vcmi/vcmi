/*
 * AiCostWidget.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "AiCostWidget.h"

#include "../CPlayerInterface.h"
#include "../CServerHandler.h"
#include "../GameChatHandler.h"
#include "../GameEngine.h"
#include "../GameInstance.h"
#include "../render/Colors.h"
#include "../widgets/GraphicalPrimitiveCanvas.h"
#include "../widgets/Images.h"
#include "../widgets/TextControls.h"
#include "../gui/WindowHandler.h"
#include "render/IScreenHandler.h"
#include "../windows/InfoWindows.h"
#include "../windows/settings/SettingsMainWindow.h"

#include "../../lib/CConfigHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/StartInfo.h"
#include "../../lib/ai/AiBudget.h"
#include "../../lib/ai/AiCatalog.h"
#include "../../lib/ai/AiConfig.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/texts/CGeneralTextHandler.h"
#include "../../lib/texts/MetaString.h"

namespace
{
constexpr uint32_t UPDATE_INTERVAL_MS = 1000;
constexpr int HEIGHT_ONE_LINE = 19;
constexpr int HEIGHT_TWO_LINES = 32;

std::string money(double usd)
{
	return boost::str(boost::format(usd < 0.1 ? "$%.3f" : "$%.2f") % usd);
}

std::string text(const std::string & key)
{
	return LIBRARY->generaltexth->translate(key);
}

/// Replaces each "%s" in the text of key with the next value
std::string format(const std::string & key, const std::vector<std::string> & values)
{
	MetaString result = MetaString::createFromTextID(key);
	for(const auto & value : values)
		result.replaceRawString(value);
	return result.toString(&GAME->translator());
}

std::string thousands(int64_t tokens)
{
	if(tokens >= 10000)
		return std::to_string(tokens / 1000) + "k";
	return std::to_string(tokens);
}

ColorRGBA levelColor(double percent)
{
	if(percent >= 80)
		return Colors::RED;
	if(percent >= 50)
		return Colors::YELLOW;
	return Colors::GREEN;
}
}

AiCostWidget::AiCostWidget(const Point & position)
	: CIntObject(TIME)
	, gameKey(AiRouter::GameBudget::keyOf(GAME->interface()->cb->getStartInfo()))
{
	OBJECT_CONSTRUCTION;
	pos += position;
	pos.w = WIDTH;
	pos.h = HEIGHT_ONE_LINE;
	recActions &= ~DEACTIVATE; // keeps polling (and warning) while other windows are open

	update();
}

bool AiCostWidget::gameHasModelPlayers()
{
	const StartInfo * startInfo = GAME->interface()->cb->getStartInfo();
	if(!startInfo)
		return false;
	for(const auto & entry : startInfo->playerInfos)
	{
		auto id = AiRouter::OpponentId::parse(entry.second.opponent);
		if(id && id->isModel())
			return true;
	}
	return false;
}

void AiCostWidget::tick(uint32_t msPassed)
{
	if(std::getenv("VCMI_AI_COST_SCREENSHOTS"))
		takeScreenshots(msPassed);
	sinceUpdate += msPassed;
	if(sinceUpdate < UPDATE_INTERVAL_MS)
		return;
	sinceUpdate = 0;
	update();
}

void AiCostWidget::update()
{
	if(!budget)
		budget = AiRouter::GameBudget::find(gameKey);
	if(!budget)
		return;

	postWarnings();

	const bool visible = settings["ai"]["modelOpponents"]["showCostIndicator"].Bool();
	// which caps to show follows the game's opponents, also before their first call
	bool apiPlayers = false;
	bool subscriptionPlayers = false;
	for(const auto & entry : GAME->interface()->cb->getStartInfo()->playerInfos)
	{
		auto id = AiRouter::OpponentId::parse(entry.second.opponent);
		if(!id || !id->isModel())
			continue;
		const bool cli = AiRouter::usesSubscription(entry.second.opponent);
		subscriptionPlayers = subscriptionPlayers || cli;
		apiPlayers = apiPlayers || !cli || id->isComposite(); // a composite's decision model costs dollars
	}
	if(!apiPlayers && !subscriptionPlayers)
		apiPlayers = true;

	const double cap = budget->cap();
	const double spent = budget->spent();
	const int64_t callCap = budget->callCapacity();
	const int64_t subCalls = budget->subscriptionCallsMade();
	const double usdPercent = cap > 0 ? 100 * spent / cap : 0;
	const double callPercent = callCap > 0 ? 100.0 * static_cast<double>(subCalls) / static_cast<double>(callCap) : 0;

	std::string mainText;
	std::string callsText;
	double percent = 0;
	const std::string callCapText = callCap > 0 ? std::to_string(callCap) : "-";
	if(apiPlayers)
	{
		mainText = format("vcmi.aiCost.indicator.usd", {(budget->hasEstimates() ? "~" : "") + money(spent), money(cap)});
		percent = usdPercent;
		if(subscriptionPlayers)
		{
			callsText = format("vcmi.aiCost.indicator.calls", {std::to_string(subCalls), callCapText});
			percent = std::max(percent, callPercent);
		}
	}
	else
	{
		mainText = format("vcmi.aiCost.indicator.calls", {std::to_string(subCalls), callCapText});
		percent = callPercent;
	}

	const std::string newText = mainText + "|" + callsText + "|" + std::to_string(static_cast<int>(percent)) + (visible ? "" : "|hidden");
	if(newText == shownText)
		return;
	shownText = newText;

	if(visible != shown)
	{
		shown = visible;
		if(shown)
			addUsedEvents(SHOW_POPUP);
		else
			removeUsedEvents(SHOW_POPUP);
	}

	OBJECT_CONSTRUCTION;
	pos.h = callsText.empty() ? HEIGHT_ONE_LINE : HEIGHT_TWO_LINES;
	const ColorRGBA color = levelColor(percent);
	const int barWidth = pos.w - 6;
	// same look as the turn timer
	background = std::make_shared<CFilledTexture>(ImagePath::builtin("DiBoxBck"), Rect(1, 1, pos.w - 2, pos.h - 2));
	border = std::make_shared<TransparentFilledRectangle>(Rect(0, 0, pos.w, pos.h), ColorRGBA(0, 0, 0, 128), Colors::BRIGHT_YELLOW);
	labelMain = std::make_shared<CLabel>(pos.w / 2, 2, FONT_SMALL, ETextAlignment::TOPCENTER, percent >= 50 ? color : Colors::WHITE, mainText);
	labelCalls = callsText.empty() ? nullptr : std::make_shared<CLabel>(pos.w / 2, 15, FONT_SMALL, ETextAlignment::TOPCENTER, Colors::WHITE, callsText);
	barBackground = std::make_shared<TransparentFilledRectangle>(Rect(3, pos.h - 4, barWidth, 2), ColorRGBA(60, 60, 60, 255));
	const int filled = std::clamp(static_cast<int>(barWidth * percent / 100), 0, barWidth);
	bar = filled > 0 ? std::make_shared<TransparentFilledRectangle>(Rect(3, pos.h - 4, filled, 2), color) : nullptr;
	redraw();
}

void AiCostWidget::postWarnings()
{
	for(const auto & warning : budget->takeWarnings())
	{
		std::string message;
		if(warning.calls)
			message = format("vcmi.aiCost.warning.calls", {std::to_string(budget->subscriptionCallsMade()), std::to_string(budget->callCapacity()), std::to_string(warning.percent) + "%"});
		else
			message = format("vcmi.aiCost.warning.usd", {(budget->hasEstimates() ? "~" : "") + money(budget->spent()), money(budget->cap()), std::to_string(warning.percent) + "%"});
		// local only: the spend is the host's business, so it never goes through the server to guests
		GAME->server().getGameChat().onNewSystemMessageReceived(message);
		logGlobal->info("AI spend warning in the local chat: %s", message);
	}
}

void AiCostWidget::show(Canvas & to)
{
	// drawn over the map view, which repaints every frame
	showAll(to);
}

void AiCostWidget::showAll(Canvas & to)
{
	if(shown)
		CIntObject::showAll(to);
}

std::string AiCostWidget::detailsText() const
{
	if(!budget)
		return "";
	const StartInfo * startInfo = GAME->interface()->cb->getStartInfo();
	const int64_t day = std::max<int64_t>(1, GAME->interface()->cb->getCalendar().getCurrentDay());

	std::string result = text("vcmi.aiCost.details.title") + "\n\n";
	bool anyEstimate = false;
	bool anySubscription = false;
	for(const auto & [player, spend] : budget->players())
	{
		const PlayerColor color(PlayerColor::decode(player));
		std::string name = player;
		if(startInfo && startInfo->playerInfos.count(color))
			name = AiRouter::displayName(startInfo->playerInfos.at(color).opponent);
		MetaString colorName;
		colorName.appendName(color);

		std::string amount;
		if(spend.subscription)
		{
			anySubscription = true;
			amount = text("vcmi.aiCost.details.subscription");
		}
		else
		{
			const bool estimated = spend.estimatedUsd > 0;
			anyEstimate = anyEstimate || estimated;
			amount = (estimated ? "~" : "") + money(spend.usage.costUsd);
		}
		const double perDay = static_cast<double>(spend.calls) / static_cast<double>(day);
		const double latency = spend.calls > 0 ? static_cast<double>(spend.latency.count()) / static_cast<double>(spend.calls) / 1000.0 : 0;
		result += format("vcmi.aiCost.details.player", {
			colorName.toString(&GAME->translator()), name, amount, std::to_string(spend.calls),
			thousands(spend.usage.inputTokens), thousands(spend.usage.outputTokens),
			boost::str(boost::format("%.1f") % perDay), boost::str(boost::format("%.1f") % latency)}) + "\n";
	}
	if(budget->players().empty())
		result += text("vcmi.aiCost.details.noCalls") + "\n";

	result += "\n" + format("vcmi.aiCost.details.cap", {money(budget->cap())});
	const double turnCap = AiRouter::AiConfig::load().maxTurnCostUsd();
	if(turnCap > 0)
		result += "\n" + format("vcmi.aiCost.details.turnCap", {money(turnCap)});
	if(anySubscription)
		result += "\n" + format("vcmi.aiCost.details.callCap", {std::to_string(budget->subscriptionCallsMade()), budget->callCapacity() > 0 ? std::to_string(budget->callCapacity()) : "-"});
	result += "\n" + text(anyEstimate ? "vcmi.aiCost.details.estimated" : "vcmi.aiCost.details.reported");
	const std::string stopped = budget->stoppedReason();
	if(!stopped.empty())
		result += "\n\n" + format("vcmi.aiCost.details.stopped", {stopped});
	result += "\n\n" + text("vcmi.aiCost.details.hide");
	return result;
}

void AiCostWidget::takeScreenshots(uint32_t msPassed)
{
	// Once the models have spent something: the map with the indicator, its details popup and the
	// adventure options, two seconds apart, in the user data folder's extracted/screenshots
	if(screenshotStep == 0 && (!budget || budget->players().empty()))
		return;
	screenshotTimer += msPassed;
	if(screenshotTimer < 2000)
		return;
	screenshotTimer = 0;
	switch(screenshotStep++)
	{
		case 0:
			ENGINE->screenHandler().screenShot();
			break;
		case 1:
			CRClickPopup::createAndPush(detailsText());
			break;
		case 2:
			ENGINE->screenHandler().screenShot();
			break;
		case 3:
		{
			for(const auto & popup : ENGINE->windows().findWindows<CRClickPopup>())
				popup->close();
			Settings lastTab = settings.write["general"]["lastSettingsTab"];
			lastTab->Integer() = 1; // the adventure options
			ENGINE->windows().createAndPushWindow<SettingsMainWindow>();
			break;
		}
		case 4:
			ENGINE->screenHandler().screenShot();
			break;
		case 5:
			for(const auto & window : ENGINE->windows().findWindows<SettingsMainWindow>())
				window->close();
			break;
		default:
			break;
	}
}

void AiCostWidget::showPopupWindow(const Point & cursorPosition)
{
	CRClickPopup::createAndPush(detailsText());
}
