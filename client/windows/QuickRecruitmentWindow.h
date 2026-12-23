/*
 * QuickRecruitmentWindow.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "CWindowObject.h"

class CGTownInstance;

class CButton;
class CLabel;
class CreatureCostBox;
class CreaturePurchaseCard;

class QuickRecruitmentWindow : public CStatusbarWindow
{
public:
	void updateAllSliders();
	void showAll(Canvas & to) override;
	QuickRecruitmentWindow(const CGTownInstance * town);

private:
	static constexpr int MAX_CREATURES = 8;
	static constexpr int CARD_WIDTH = 100;
	static constexpr int CARD_SPACING = 8;

	static int getAvailableCreatureCount(const CGTownInstance * town);
	static ImagePath getBackgroundName(const CGTownInstance * town);
	int getAvailableCreatures() const;

	void setButtons();
	void setCancelButton();
	void setBuyButton();
	void setMaxButton();

	void setCreaturePurchaseCards();

	void maxAllCards();
	void purchaseUnits();

	const CGTownInstance * town;
	std::shared_ptr<CButton> maxButton;
	std::shared_ptr<CButton> buyButton;
	std::shared_ptr<CButton> cancelButton;
	std::shared_ptr<CLabel> title;
	std::shared_ptr<CreatureCostBox> totalCost;
	std::vector<std::shared_ptr<CreaturePurchaseCard>> cards;
};
