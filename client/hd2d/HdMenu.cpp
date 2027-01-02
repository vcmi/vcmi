/*
 * HdMenu.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "HdMenu.h"

#include "Hd2d.h"

#include "../GameEngine.h"
#include "../gui/FramerateManager.h"
#include "../gui/Shortcut.h"
#include "../gui/WindowHandler.h"
#include "../render/Colors.h"
#include "../widgets/Buttons.h"
#include "../widgets/Images.h"
#include "../widgets/ObjectLists.h"
#include "../widgets/TextControls.h"
#include "../windows/CWindowObject.h"
#include "../windows/InfoWindows.h"
#include "../windows/settings/SettingsMainWindow.h"
#include "render/Canvas.h"
#include "render/IFont.h"
#include "render/IRenderHandler.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/texts/CGeneralTextHandler.h"

#include "../lib/hd2d/gfx.h"

namespace hd2d
{

namespace
{
	constexpr int WIDTH = 780;
	constexpr int TABS = 196;
	constexpr int NAME = 230;
	constexpr int BUTTON_WIDTH = 64; ///< Of the button that opens this window on touch screens
	constexpr int LINES = 12; ///< Number of lines of the longest page

	/// Taller lines for touch input, if the screen has room
	int lineHeight()
	{
		return std::clamp((ENGINE->screenDimensions().y - 130) / LINES, 38, 48);
	}

	/// Indices of the headings with at least one visible setting
	std::vector<int> headings()
	{
		std::vector<int> list;
		for(int i = 0; i < hd::N_OPTS; i++)
			if(!hd::OPTS[i].key && hd::config_shown(hd::OPTS[i]))
				list.push_back(i);
		return list;
	}

	std::string text(const std::string & key)
	{
		return LIBRARY->generaltexth->translate("vcmi.hd2d." + key);
	}

	bool isSwitch(const hd::Opt & o)
	{
		return o.i && !o.names && static_cast<int>(o.lo) == 0 && static_cast<int>(o.hi) == 1;
	}

	std::string shownValue(const hd::Opt & o, float value)
	{
		if(o.names)
			return text(std::string(o.key) + ".value" + std::to_string(static_cast<int>(value)));
		if(isSwitch(o))
			return text(value > 0 ? "menu.on" : "menu.off");
		return boost::str(boost::format(o.i || o.hi >= 20 ? "%.0f" : "%.2f") % value);
	}
}

/// One setting. The whole line is clickable: a switch toggles, a list selects the next entry (left half: previous),
/// a slider is set to the clicked position
class Line : public CIntObject
{
	const hd::Opt & o;
	bool sliding = false;

	Rect bar() const
	{
		return Rect(pos.x + NAME, pos.y + 3, pos.w - NAME, pos.h - 6);
	}

	void slideTo(int x)
	{
		const Rect b = bar();
		const float part = std::clamp((x - b.x - 6.f) / (b.w - 12.f), 0.f, 1.f);
		const float value = o.lo + part * (o.hi - o.lo);
		hd::config_set(o.key, o.i || o.hi >= 20 ? std::round(value) : std::round(value * 100) / 100);
	}

public:
	Line(const hd::Opt & o, const Rect & place) : CIntObject(LCLICK | SHOW_POPUP | DRAG | GESTURE), o(o)
	{
		pos = place + pos.topLeft();
	}

	void clickPressed(const Point & cursor) override
	{
		const int value = static_cast<int>(hd::config_get(o));
		const int count = static_cast<int>(o.hi - o.lo) + 1;
		if(isSwitch(o))
		{
			hd::config_set(o.key, !value);
			ENGINE->windows().totalRedraw(); // The client may have to redraw the screen itself now
		}
		else if(o.names)
			hd::config_set(o.key, (value + (cursor.x < bar().center().x ? count - 1 : 1)) % count);
		else if(cursor.x >= bar().x)
		{
			sliding = true;
			slideTo(cursor.x);
		}
	}

	void clickReleased(const Point & cursor) override
	{
		sliding = false;
		saveSettings(); // Not only when the menu closes: phones can end the game at any time
	}
	void clickCancel(const Point & cursor) override
	{
		clickReleased(cursor);
	}

	void mouseDragged(const Point & cursor, const Point & distance) override
	{
		if(sliding)
			slideTo(cursor.x);
	}

	void gesture(bool on, const Point & from, const Point & to) override
	{
		sliding = on && !isSwitch(o) && !o.names && from.x >= bar().x;
		if(!on)
			saveSettings();
	}

	void gesturePanning(const Point & from, const Point & cursor, const Point & distance) override
	{
		if(sliding)
			slideTo(cursor.x);
	}

	void showPopupWindow(const Point & cursor) override
	{
		const std::string help = "vcmi.hd2d." + std::string(o.key) + ".help";
		std::string content = "{" + text(std::string(o.key) + ".hover") + "}\n\n";
		if(LIBRARY->generaltexth->identifierExists(help))
			content += LIBRARY->generaltexth->translate(help) + "\n\n";
		CRClickPopup::createAndPush(content + boost::str(boost::format(text("menu.default")) % shownValue(o, hd::config_get(o, hd::config_defaults()))));
	}

	void showAll(Canvas & to) override
	{
		const float value = hd::config_get(o);
		const Rect b = bar();
		const Rect inner = b.resize(-2);
		to.drawColorBlended(b, ColorRGBA(0, 0, 0, 130));
		if(isSwitch(o) && value > 0)
			to.drawColorBlended(inner, ColorRGBA(150, 110, 30, 190));
		else if(!isSwitch(o) && !o.names)
			to.drawColorBlended(
				Rect(inner.topLeft(), Point(static_cast<int>(inner.w * (value - o.lo) / (o.hi - o.lo)), inner.h)), ColorRGBA(150, 110, 30, 190)
			);
		to.drawBorder(b, ColorRGBA(172, 140, 72));
		to.drawText(
			Point(pos.x, pos.y + (pos.h - static_cast<int>(ENGINE->renderHandler().loadFont(FONT_MEDIUM)->getLineHeight())) / 2),
			FONT_MEDIUM,
			Colors::WHITE,
			ETextAlignment::TOPLEFT,
			text(std::string(o.key) + ".hover")
		);
		to.drawText(b.center(), FONT_MEDIUM, Colors::YELLOW, ETextAlignment::CENTER, shownValue(o, value));
		if(o.names)
		{
			to.drawText(Point(b.x + 12, b.center().y), FONT_MEDIUM, Colors::YELLOW, ETextAlignment::CENTER, "<");
			to.drawText(Point(b.x + b.w - 12, b.center().y), FONT_MEDIUM, Colors::YELLOW, ETextAlignment::CENTER, ">");
		}
	}
};

class Page : public CIntObject
{
	std::vector<std::shared_ptr<Line>> lines;
	const hd::Opt * first;

public:
	Page(int heading) : first(&hd::OPTS[heading + 1])
	{
		OBJECT_CONSTRUCTION;
		const int h = lineHeight();
		for(const hd::Opt * o = first; o < hd::OPTS + hd::N_OPTS && o->key; o++)
			if(hd::config_shown(*o))
				lines.push_back(std::make_shared<Line>(*o, Rect(TABS + 20, 46 + h * static_cast<int>(lines.size()), WIDTH - TABS - 36, h)));
	}

	void reset() const
	{
		const hd::Config defaults = hd::config_defaults();
		for(const hd::Opt * o = first; o < hd::OPTS + hd::N_OPTS && o->key; o++)
			if(hd::config_shown(*o))
				hd::config_set(o->key, hd::config_get(*o, defaults));
	}
};

static int lastPage;

class Menu : public CWindowObject
{
	std::shared_ptr<CFilledTexture> back;
	std::shared_ptr<CToggleGroup> tabs;
	std::shared_ptr<CTabbedInt> pages;
	std::shared_ptr<CButton> reset;
	std::shared_ptr<CButton> done;
	std::shared_ptr<CLabel> status;

public:
	Menu();

	void show(Canvas & to) override;
	void notFocusedClick() override; ///< click outside closes the menu, also on the button that opened it
};

// No shadow: the window is redrawn over itself every frame, so the shadow would get darker
Menu::Menu() : CWindowObject(BORDERED | SHADOW_DISABLED)
{
	OBJECT_CONSTRUCTION;
	const std::vector<int> list = headings();
	const int h = lineHeight();
	pos.w = WIDTH;
	pos.h = 46 + LINES * h + 48;
	back = std::make_shared<CFilledTexture>(ImagePath::builtin("DiBoxBck"), Rect(0, 0, pos.w, pos.h));

	lastPage = std::clamp<int>(lastPage, 0, list.size() - 1);
	pages = std::make_shared<CTabbedInt>(
		[list](size_t number)
		{
			return std::make_shared<Page>(list.at(number));
		},
		Point(),
		lastPage
	);
	pages->setRedrawParent(true);
	tabs = std::make_shared<CToggleGroup>(
		[this](int number)
		{
			lastPage = number;
			pages->setActive(number);
		}
	);
	for(int i = 0; i < static_cast<int>(list.size()); i++)
	{
		auto tab =
			std::make_shared<CToggleButton>(Point(10, 46 + i * h + (h - 32) / 2), AnimationPath::builtin("settingsWindow/button190"), CButton::tooltip());
		tab->setTextOverlay(text(std::string("page.") + hd::OPTS[list[i]].page), FONT_MEDIUM, Colors::YELLOW);
		tabs->addToggle(i, tab);
	}
	tabs->setSelected(lastPage);

	status = std::make_shared<CLabel>(WIDTH / 2, 20, FONT_MEDIUM, ETextAlignment::CENTER, Colors::YELLOW);
	status->setAutoRedraw(false);
	const int y = pos.h - 40;
	reset = std::make_shared<CButton>(
		Point(TABS + 20, y),
		AnimationPath::builtin("settingsWindow/button190"),
		CButton::tooltip(),
		[this]()
		{
			std::dynamic_pointer_cast<Page>(pages->getItem())->reset();
			saveSettings();
			ENGINE->windows().totalRedraw();
		}
	);
	reset->setTextOverlay(text("menu.reset"), FONT_MEDIUM, Colors::YELLOW);
	done = std::make_shared<CButton>(
		Point(WIDTH - 206, y),
		AnimationPath::builtin("settingsWindow/button190"),
		CButton::tooltip(),
		[]()
		{
			menuCloses();
		},
		EShortcut::GLOBAL_RETURN
	);
	done->setTextOverlay(text("menu.close"), FONT_MEDIUM, Colors::YELLOW);

	addUsedEvents(LCLICK);
	center();
	if(ENGINE->screenDimensions().x >= WIDTH * 3 / 2) // On wide screens, move the menu to the side so the scene stays visible
		moveTo(Point(20, pos.y));
}

void Menu::notFocusedClick()
{
	menuCloses();
}

void Menu::show(Canvas & to)
{
	// Redraw the window below, so the effect of settings is visible
	const auto windows = ENGINE->windows().findWindows<IShowActivatable>();
	if(windows.size() > 1)
		windows[windows.size() - 2]->show(to);
	if(unable())
		status->setText(text(needsRestart() ? "menu.restart" : "menu.failed"));
	else
		status->setText(boost::str(boost::format(text(hd::g_mobile ? "menu.titleTouch" : "menu.title")) % ENGINE->framerate().getFramerate()));
	showAll(to);
}

void menu()
{
	WindowHandler & windows = ENGINE->windows();
	if(windows.topWindow<Menu>())
		menuCloses();
	else if(windows.count() && !windows.isTopWindowPopup())
	{
		if(const auto options = windows.topWindow<SettingsMainWindow>())
			options->close();
		windows.createAndPushWindow<Menu>();
	}
}

void menuCloses()
{
	if(ENGINE->windows().topWindow<Menu>())
		ENGINE->windows().popWindows(1);
}

void menuKeys(const std::vector<EShortcut> & pressed)
{
	if(vstd::contains(pressed, EShortcut::HD2D_SETTINGS))
		menu();

	int * setting = vstd::contains(pressed, EShortcut::HD2D_PICTURE)                ? &hd::cfg.on
				  : vstd::contains(pressed, EShortcut::HD2D_SMOKE) ? &hd::cfg.fog_smoke
																					: nullptr;
	if(setting)
	{
		*setting = (*setting + 1) % (setting == &hd::cfg.fog_smoke ? 3 : 2);
		saveSettings();
		ENGINE->windows().totalRedraw();
	}
}

bool isMenu(const CIntObject & window)
{
	return dynamic_cast<const Menu *>(&window) != nullptr;
}

/// Only there while the 3D rendering is on; the main settings window can switch it on
class MenuButton : public CButton
{
public:
	explicit MenuButton(const Point & topRight);
	void show(Canvas & to) override;
	void showAll(Canvas & to) override;
	bool receiveEvent(const Point & position, int eventType) const override;
};

MenuButton::MenuButton(const Point & topRight)
	: CButton(
		  topRight - Point(BUTTON_WIDTH, 0),
		  AnimationPath::builtin("hd2d/menu"),
		  CButton::tooltip(),
		  []()
		  {
			  menu();
		  }
	  )
{
	setTextOverlay(text("menu.button"), FONT_BIG, Colors::YELLOW);
}

void MenuButton::show(Canvas & to)
{
	showAll(to); // The 3D rendering overwrites the button, redraw it every frame
}

void MenuButton::showAll(Canvas & to)
{
	if(enabled())
		CButton::showAll(to);
}

bool MenuButton::receiveEvent(const Point & position, int eventType) const
{
	return enabled() && CButton::receiveEvent(position, eventType);
}

std::shared_ptr<CIntObject> menuButton(const Point & topRight)
{
	return hd::g_mobile ? std::make_shared<MenuButton>(topRight) : nullptr;
}

}
