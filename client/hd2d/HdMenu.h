/*
 * HdMenu.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/Point.h"
#include "../gui/Shortcut.h"

class CIntObject;

namespace hd2d
{

/// Opens the window with the settings of the 3D graphics, or closes it
void menu();

/// Closes the settings window if it is the top window
void menuCloses();

bool isMenu(const CIntObject & window);

/// Handles the shortcuts for the settings window, for 3D on/off and for the smoke over unexplored land
void menuKeys(const std::vector<EShortcut> & pressed);

/// Button that opens the settings on touch screens. Returns nullptr on platforms with a keyboard. Whatever lies under the button must ignore clicks on it
std::shared_ptr<CIntObject> menuButton(const Point & topRight);

}
