/*
 * BattleReasoningPanel.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattleReasoningPanel.h"

#include "../Client.h"
#include "../CServerHandler.h"
#include "../GameInstance.h"
#include "../widgets/Buttons.h"
#include "../widgets/GraphicalPrimitiveCanvas.h"
#include "../widgets/Images.h"
#include "../widgets/Slider.h"
#include "../widgets/TextControls.h"

#include "../../lib/CCreatureHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/callback/CGameInterface.h"
#include "../../lib/texts/CGeneralTextHandler.h"
#include "../../lib/texts/MetaString.h"

namespace
{
std::vector<AiRouter::BattleReasoningEntry> collectEntries()
{
	std::vector<AiRouter::BattleReasoningEntry> all;
	if(!GAME->server().client)
		return all;
	for(const auto & [color, iface] : GAME->server().client->playerint)
	{
		if(auto provider = std::dynamic_pointer_cast<AiRouter::IBattleReasoningProvider>(iface))
		{
			auto entries = provider->battleReasoningEntries();
			all.insert(all.end(), std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
		}
	}
	return all;
}
}

BattleReasoningPanel::BattleReasoningPanel(const Point & position, std::function<void()> onClose_)
	: onClose(std::move(onClose_))
{
	OBJECT_CONSTRUCTION;
	pos += position;
	pos.w = WIDTH;
	pos.h = HEIGHT;

	background = std::make_shared<CFilledTexture>(ImagePath::builtin("DiBoxBck"), Rect(1, 1, pos.w - 2, pos.h - 2));
	border = std::make_shared<TransparentFilledRectangle>(Rect(0, 0, pos.w, pos.h), ColorRGBA(0, 0, 0, 140), Colors::BRIGHT_YELLOW);
	titleLabel = std::make_shared<CLabel>(10, 14, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::YELLOW, LIBRARY->generaltexth->translate("vcmi.lobby.battleLab.reasoning.title"));
	closeButton = std::make_shared<CButton>(Point(pos.w - 34, 4), AnimationPath::builtin("settingsWindow/button32"), CButton::tooltip(), [this]()
	{
		setOpen(false);
		if(onClose)
			onClose();
	});
	closeButton->setTextOverlay("X", FONT_SMALL, Colors::WHITE);

	textBox = std::make_shared<CTextBox>(LIBRARY->generaltexth->translate("vcmi.lobby.battleLab.reasoning.empty"), Rect(8, 28, pos.w - 16, pos.h - 36), CSlider::BLUE, FONT_TINY, ETextAlignment::TOPLEFT, Colors::WHITE);

	setEnabled(false);
}

std::string BattleReasoningPanel::formatEntries(const std::vector<AiRouter::BattleReasoningEntry> & entries) const
{
	if(entries.empty())
		return LIBRARY->generaltexth->translate("vcmi.lobby.battleLab.reasoning.empty");

	std::string out;
	// Show newest entries first so the latest completed model turn is visible immediately
	for(auto it = entries.rbegin(); it != entries.rend(); ++it)
	{
		if(!out.empty())
			out += "\n\n";
		MetaString rTag;
		rTag.appendTextID("vcmi.lobby.battleLab.reasoning.round");
		rTag.replaceNumber(it->round);
		out += "{" + rTag.toString(&GAME->translator()) + " " + it->modelName;
		if(!it->unitCreatureKey.empty())
		{
			std::string unitLabel = it->unitCreatureKey;
			const si32 rawId = CreatureID::decode(it->unitCreatureKey);
			if(rawId >= 0)
			{
				const auto * cr = CreatureID(rawId).toCreature();
				if(cr)
					unitLabel = it->unitCount == 1 ? cr->getNameSingularTranslated() : cr->getNamePluralTranslated();
			}
			out += " - " + (it->unitCount > 0 ? (std::to_string(it->unitCount) + " " + unitLabel) : unitLabel);
		}
		out += "}\n" + it->chosenAction;
		if(it->confidence.has_value())
		{
			MetaString confLine;
			confLine.appendTextID("vcmi.lobby.battleLab.reasoning.confidence");
			std::string confVal = boost::str(boost::format("%.2f") % *it->confidence);
			if(!it->scores.empty())
			{
				confVal += " (";
				for(size_t i = 0; i < it->scores.size(); ++i)
				{
					if(i > 0)
						confVal += ", ";
					confVal += it->scores[i].first + "=" + boost::str(boost::format("%.2f") % it->scores[i].second);
				}
				confVal += ")";
			}
			confLine.replaceRawString(confVal);
			out += "\n" + confLine.toString(&GAME->translator());
		}
		if(!it->reasoning.empty())
			out += "\n" + it->reasoning;
	}
	return out;
}

void BattleReasoningPanel::setOpen(bool open)
{
	opened = open;
	setEnabled(open);
	if(open)
		refresh();
	redraw();
}

void BattleReasoningPanel::refresh()
{
	auto entries = collectEntries();
	if(entries.size() == lastCount && !entries.empty())
		return;
	lastCount = entries.size();
	textBox->setText(formatEntries(entries));
	if(opened)
		redraw();
}

void BattleReasoningPanel::show(Canvas & to)
{
	if(opened)
		showAll(to);
}

void BattleReasoningPanel::showAll(Canvas & to)
{
	if(opened)
		CIntObject::showAll(to);
}
