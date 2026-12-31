/*
 * QuickRecruitmentWindow.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "QuickRecruitmentWindow.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../CPlayerInterface.h"
#include "../widgets/Buttons.h"
#include "../widgets/CreatureCostBox.h"
#include "../widgets/Images.h"
#include "../widgets/Slider.h"
#include "../widgets/TextControls.h"
#include "../GameEngine.h"
#include "../GameInstance.h"
#include "../gui/Shortcut.h"
#include "render/Canvas.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/ResourceSet.h"
#include "../../lib/CCreatureHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/texts/CGeneralTextHandler.h"
#include "CreaturePurchaseCard.h"

int QuickRecruitmentWindow::getAvailableCreatureCount(const CGTownInstance * town)
{
	int result = 0;
	for(std::size_t index = 0; index < town->getTown()->creatures.size(); ++index)
		if(!town->getTown()->creatures.at(index).empty() && !town->creatures.at(index).second.empty() && town->creatures.at(index).first)
			++result;
	return result;
}

ImagePath QuickRecruitmentWindow::getBackgroundName(const CGTownInstance * town)
{
	return ImagePath::builtin("quickRecruitmentDialog" + std::to_string(std::clamp(getAvailableCreatureCount(town), 1, MAX_CREATURES)));
}

void QuickRecruitmentWindow::setButtons()
{
	setCancelButton();
	setBuyButton();
	setMaxButton();
}

void QuickRecruitmentWindow::setCancelButton()
{
	cancelButton = std::make_shared<CButton>(Point((pos.w / 2) + 48, 481), AnimationPath::builtin("ICN6432.DEF"), LIBRARY->generaltexth->zelp[555], [this](){ close(); }, EShortcut::GLOBAL_CANCEL);
	cancelButton->setImageOrder(0, 1, 2, 3);
	cancelButton->setBorderColor(Colors::METALLIC_GOLD);
}

void QuickRecruitmentWindow::setBuyButton()
{
	buyButton = std::make_shared<CButton>(Point((pos.w / 2) - 32, 481), AnimationPath::builtin("IBY6432.DEF"), LIBRARY->generaltexth->zelp[554], [this](){ purchaseUnits(); }, EShortcut::GLOBAL_ACCEPT);
	buyButton->setImageOrder(0, 1, 2, 3);
	buyButton->setBorderColor(Colors::METALLIC_GOLD);
}

void QuickRecruitmentWindow::setMaxButton()
{
	maxButton = std::make_shared<CButton>(Point((pos.w / 2) - 112, 481), AnimationPath::builtin("IRCBTNS.DEF"), LIBRARY->generaltexth->zelp[553], [this](){ maxAllCards(); }, EShortcut::RECRUITMENT_MAX);
	maxButton->setImageOrder(0, 1, 2, 3);
	maxButton->setBorderColor(Colors::METALLIC_GOLD);
}

void QuickRecruitmentWindow::setCreaturePurchaseCards()
{
	const int availableAmount = getAvailableCreatures();
	Point position((pos.w - CARD_WIDTH * availableAmount - CARD_SPACING * (availableAmount - 1)) / 2, 92);
	for(std::size_t index = 0; index < town->getTown()->creatures.size(); ++index)
	{
		if(!town->getTown()->creatures.at(index).empty() && !town->creatures.at(index).second.empty() && town->creatures.at(index).first)
		{
			cards.push_back(std::make_shared<CreaturePurchaseCard>(town->creatures.at(index).second, position, town->creatures.at(index).first, this));
			position.x += CARD_WIDTH + CARD_SPACING;
		}
	}
	totalCost = std::make_shared<CreatureCostBox>(Rect((pos.w / 2) - 50, 391, 100, 74), LIBRARY->generaltexth->allTexts[466]);
}

void QuickRecruitmentWindow::showAll(Canvas & to)
{
	CWindowObject::showAll(to);

	const int availableAmount = getAvailableCreatures();
	const int cardsWidth = CARD_WIDTH * availableAmount + CARD_SPACING * (availableAmount - 1);
	const int firstCardX = (pos.w - cardsWidth) / 2;
	const ColorRGBA cardFrameColor(128, 100, 75);
	for(int index = 0; index < availableAmount; ++index)
	{
		const int cardX = firstCardX + index * (CARD_WIDTH + CARD_SPACING);
		to.drawBorder(Rect(cardX, 92, 102, 132) + pos.topLeft(), cardFrameColor);
		to.drawBorder(Rect(cardX, 324, 102, 57) + pos.topLeft(), Colors::YELLOW);
	}

	to.drawBorder(Rect(pos.w / 2 - 51, 391, 102, 76) + pos.topLeft(), Colors::YELLOW);
}

void QuickRecruitmentWindow::maxAllCards()
{
	auto allAvailableResources = GAME->interface()->cb->getResourceAmount();
	for(const auto & card : std::views::reverse(cards))
	{
		si32 maxAmount = card->creatureOnTheCard->maxAmount(allAvailableResources);
		vstd::amin(maxAmount, card->maxAmount);

		card->slider->setAmount(maxAmount);

		if(card->slider->getValue() != maxAmount)
			card->slider->scrollTo(maxAmount);
		else
			card->sliderMoved(maxAmount);

		card->slider->scrollToMax();
		allAvailableResources -= card->creatureOnTheCard->getFullRecruitCost() * maxAmount;
	}
	maxButton->block(allAvailableResources == GAME->interface()->cb->getResourceAmount());
}


void QuickRecruitmentWindow::purchaseUnits()
{
	int freeSlotsLeft = town->getUpperArmy()->getFreeSlots().size();

	for(const auto & selected : std::views::reverse(cards))
	{
		if(selected->slider->getValue() == 0)
			continue;

		int level = 0;
		int i = 0;
		for(const auto & creatures : town->getTown()->creatures)
		{
			for(const auto & creature : creatures)
				if(creature == selected->creatureOnTheCard->getId())
					level = i;
			i++;
		}

		CreatureID crid = selected->creatureOnTheCard->getId();
		SlotID dstslot = town->getUpperArmy()->getSlotFor(crid);

		if(town->getUpperArmy()->slotEmpty(dstslot))
		{
			if(freeSlotsLeft == 0)
				continue;
			freeSlotsLeft -= 1;
		}

		if(dstslot.validSlot())
			GAME->interface()->cb->recruitCreatures(town, town->getUpperArmy(), crid, selected->slider->getValue(), level);
	}
	close();
}

int QuickRecruitmentWindow::getAvailableCreatures() const
{
	return getAvailableCreatureCount(town);
}

void QuickRecruitmentWindow::updateAllSliders()
{
	auto allAvailableResources = GAME->interface()->cb->getResourceAmount();
	for(const auto & card : std::views::reverse(cards))
		allAvailableResources -= card->creatureOnTheCard->getFullRecruitCost() * card->slider->getValue();
	for(const auto & card : cards)
	{
		si32 maxAmount = card->creatureOnTheCard->maxAmount(allAvailableResources);
		vstd::amin(maxAmount, card->maxAmount);
		if(maxAmount < 0)
			continue;
		if(card->slider->getValue() + maxAmount < card->maxAmount)
			card->slider->setAmount(card->slider->getValue() + maxAmount);
		else
			card->slider->setAmount(card->maxAmount);
		card->slider->scrollTo(card->slider->getValue());
	}
	totalCost->createItems(GAME->interface()->cb->getResourceAmount() - allAvailableResources);
	totalCost->set(GAME->interface()->cb->getResourceAmount() - allAvailableResources);
}

QuickRecruitmentWindow::QuickRecruitmentWindow(const CGTownInstance * town)
	: CWindowObject(PLAYER_COLORED_BORDERED_STATUSBAR, getBackgroundName(town)),
	town(town)
{
	OBJECT_CONSTRUCTION;

	statusbar = CGStatusBar::create(std::make_shared<CPicture>(background->getSurface(), Rect(8, pos.h - 26, pos.w - 16, 19), 8, pos.h - 26));
	title = std::make_shared<CLabel>(pos.w / 2, 30, FONT_BIG, ETextAlignment::CENTER, Colors::YELLOW, LIBRARY->generaltexth->allTexts[16]);
	setButtons();
	setCreaturePurchaseCards();
	maxAllCards();

	center();
}
