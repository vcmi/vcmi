/*
 * BattleLabResultWindow.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattleLabResultWindow.h"

#include "../CServerHandler.h"
#include "../GameEngine.h"
#include "../GameInstance.h"
#include "../gui/Shortcut.h"
#include "../gui/WindowHandler.h"
#include "../lobby/BattleLabHelpers.h"
#include "../mainmenu/CMainMenu.h"
#include "../widgets/Buttons.h"
#include "../widgets/GraphicalPrimitiveCanvas.h"
#include "../widgets/Images.h"
#include "../widgets/Slider.h"
#include "../widgets/TextControls.h"

#include "../../lib/CConfigHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/serializer/JsonSerializer.h"
#include "../../lib/texts/CGeneralTextHandler.h"
#include "../../lib/texts/MetaString.h"

#include <random>

namespace
{
std::string tr(const std::string & key)
{
	return LIBRARY->generaltexth->translate(key);
}

std::string formatCasualties(const std::vector<std::pair<std::string, int>> & casualties)
{
	if(casualties.empty())
		return tr("vcmi.lobby.battleLab.result.none");
	std::string text;
	for(size_t i = 0; i < casualties.size(); ++i)
	{
		if(i > 0)
			text += ", ";
		text += std::to_string(casualties[i].second) + " " + casualties[i].first;
	}
	return text;
}

int64_t pickNewSeed(int64_t previous)
{
	static std::mt19937 rng(std::random_device{}());
	int64_t next = static_cast<int64_t>(rng() & 0x7fffffffu);
	if(next == 0 || next == previous)
		next = previous + 1;
	return next;
}
}

BattleLabResultWindow::BattleLabResultWindow(BattleLabOutcome outcome_)
	: CWindowObject(BORDERED)
	, outcome(std::move(outcome_))
{
	OBJECT_CONSTRUCTION;
	pos = Rect(0, 0, 500, 330);
	center();

	bg = std::make_shared<FilledTexturePlayerColored>(Rect(0, 0, pos.w, pos.h));
	bg->setPlayerColor(PlayerColor(0));
	updateShadow();

	titleLabel = std::make_shared<CLabel>(pos.w / 2, 22, FONT_BIG, ETextAlignment::CENTER, Colors::YELLOW, tr("vcmi.lobby.battleLab.result.title"));

	MetaString winnerLine;
	winnerLine.appendTextID("vcmi.lobby.battleLab.result.winner");
	winnerLine.replaceRawString(outcome.winnerText);
	winnerLabel = std::make_shared<CLabel>(24, 52, FONT_MEDIUM, ETextAlignment::CENTERLEFT, Colors::WHITE, winnerLine.toString(&GAME->translator()));

	MetaString roundsLine;
	roundsLine.appendTextID("vcmi.lobby.battleLab.result.rounds");
	roundsLine.replaceNumber(outcome.rounds);
	roundsLabel = std::make_shared<CLabel>(pos.w - 24, 52, FONT_MEDIUM, ETextAlignment::CENTERRIGHT, Colors::YELLOW, roundsLine.toString(&GAME->translator()));

	std::string body;
	for(int s = 0; s < 2; ++s)
	{
		const auto & side = outcome.sides[s];
		if(s > 0)
			body += "\n\n";
		body += "{" + side.label + "} (" + side.controllerName + ")\n";
		MetaString lossesLine;
		lossesLine.appendTextID("vcmi.lobby.battleLab.result.losses");
		lossesLine.replaceRawString(formatCasualties(side.casualties));
		lossesLine.replaceNumber(side.aiValueLost);
		body += lossesLine.toString(&GAME->translator());
		if(side.isModel)
		{
			MetaString spendLine;
			spendLine.appendTextID("vcmi.lobby.battleLab.result.spend");
			spendLine.replaceRawString(side.controllerName);
			spendLine.replaceRawString(boost::str(boost::format("$%.4f") % side.costUsd));
			spendLine.replaceNumber(side.calls);
			spendLine.replaceNumber(side.avgLatencyMs);
			body += "\n" + spendLine.toString(&GAME->translator());
		}
	}

	summaryBox = std::make_shared<CTextBox>(body, Rect(24, 74, pos.w - 48, 160), CSlider::BLUE, FONT_SMALL, ETextAlignment::TOPLEFT, Colors::WHITE);

	const bool hasSetup = outcome.setup != nullptr;

	// Row 1: Repeat, New seed, Swap sides
	btnRepeat = std::make_shared<CButton>(Point(24, 246), AnimationPath::builtin("GSPBUT2"), CButton::tooltip(), [this]()
	{
		if(!outcome.setup)
			return;
		auto copy = std::make_shared<BattleOnlyModeStartInfo>(*outcome.setup);
		close();
		launchSetup(copy);
	}, EShortcut::GLOBAL_ACCEPT);
	btnRepeat->setTextOverlay(tr("vcmi.lobby.battleLab.result.repeat"), FONT_SMALL, Colors::WHITE);
	btnRepeat->block(!hasSetup);

	btnRepeatNewSeed = std::make_shared<CButton>(Point(186, 246), AnimationPath::builtin("GSPBUT2"), CButton::tooltip(), [this]()
	{
		if(!outcome.setup)
			return;
		auto copy = std::make_shared<BattleOnlyModeStartInfo>(*outcome.setup);
		copy->battleSeed = pickNewSeed(copy->battleSeed);
		if(copy->obstacleMode == BattleOnlyModeStartInfo::EObstacleMode::SEED)
			copy->obstacleSeed = pickNewSeed(copy->obstacleSeed);
		close();
		launchSetup(copy);
	});
	btnRepeatNewSeed->setTextOverlay(tr("vcmi.lobby.battleLab.result.repeatNewSeed"), FONT_SMALL, Colors::WHITE);
	btnRepeatNewSeed->block(!hasSetup);

	btnSwap = std::make_shared<CButton>(Point(348, 246), AnimationPath::builtin("GSPBUT2"), CButton::tooltip(), [this]()
	{
		if(!outcome.setup)
			return;
		auto copy = std::make_shared<BattleOnlyModeStartInfo>(*outcome.setup);
		BattleLab::swapSides(*copy);
		close();
		launchSetup(copy);
	});
	btnSwap->setTextOverlay(tr("vcmi.lobby.battleLab.result.swapSides"), FONT_SMALL, Colors::WHITE);
	btnSwap->block(!hasSetup);

	// Row 2: Edit setup, Main menu, Exit
	btnEdit = std::make_shared<CButton>(Point(24, 286), AnimationPath::builtin("GSPBUT2"), CButton::tooltip(), [this]()
	{
		editSetup();
	});
	btnEdit->setTextOverlay(tr("vcmi.lobby.battleLab.result.editSetup"), FONT_SMALL, Colors::WHITE);
	btnEdit->block(!hasSetup);

	btnMainMenu = std::make_shared<CButton>(Point(186, 286), AnimationPath::builtin("GSPBUT2"), CButton::tooltip(), [this]()
	{
		close();
		if(GAME->mainmenu())
			GAME->mainmenu()->menu->switchToTab("main");
	}, EShortcut::GLOBAL_CANCEL);
	btnMainMenu->setTextOverlay(tr("vcmi.lobby.battleLab.result.mainMenu"), FONT_SMALL, Colors::WHITE);

	btnExit = std::make_shared<CButton>(Point(348, 286), AnimationPath::builtin("GSPBUT2"), CButton::tooltip(), [this]()
	{
		close();
		GAME->onShutdownRequested(false);
	});
	btnExit->setTextOverlay(tr("vcmi.lobby.battleLab.result.exit"), FONT_SMALL, Colors::WHITE);
}

void BattleLabResultWindow::launchSetup(std::shared_ptr<BattleOnlyModeStartInfo> setup)
{
	// Persist the launched setup so Edit setup and the next lobby session reflect it
	JsonNode node;
	JsonSerializer handler(nullptr, node);
	setup->serializeJson(handler);
	Settings storage = persistentStorage.write["battleModeSettings"];
	storage->Struct() = node.Struct();

	ENGINE->dispatchMainThread([setup]()
	{
		GAME->server().debugStartBattle(setup);
	});
}

void BattleLabResultWindow::editSetup()
{
	if(outcome.setup)
	{
		JsonNode node;
		JsonSerializer handler(nullptr, node);
		outcome.setup->serializeJson(handler);
		Settings storage = persistentStorage.write["battleModeSettings"];
		storage->Struct() = node.Struct();
	}
	close();
	ENGINE->dispatchMainThread([]()
	{
		CMainMenu::openLobby(ESelectionScreen::newGame, true, {}, ELoadMode::NONE, true);
	});
}
