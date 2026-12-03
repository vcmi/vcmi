/*
 * BattleReasoningPanel.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../gui/CIntObject.h"
#include "../../lib/ai/AiBudget.h"

class CButton;
class CFilledTexture;
class CLabel;
class CTextBox;
class TransparentFilledRectangle;

/// Toggleable in-battle reasoning panel (W14).
/// Hidden by default; reads revealed entries from the host's in-process ModelAI instances
/// (never serialized, and entries only appear after their action has been applied).
class BattleReasoningPanel : public CIntObject
{
	std::shared_ptr<CFilledTexture> background;
	std::shared_ptr<TransparentFilledRectangle> border;
	std::shared_ptr<CLabel> titleLabel;
	std::shared_ptr<CButton> closeButton;
	std::shared_ptr<CTextBox> textBox;

	size_t lastCount = 0;
	bool opened = false;
	std::function<void()> onClose;

	std::string formatEntries(const std::vector<AiRouter::BattleReasoningEntry> & entries) const;

public:
	static constexpr int WIDTH = 300;
	static constexpr int HEIGHT = 260;

	BattleReasoningPanel(const Point & position, std::function<void()> onClose);

	void setOpen(bool open);
	bool isOpen() const { return opened; }
	size_t entryCount() const { return lastCount; }
	void refresh();

	void show(Canvas & to) override;
	void showAll(Canvas & to) override;
};
