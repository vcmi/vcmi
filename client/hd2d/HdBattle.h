/*
 * HdBattle.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/Point.h"

class BattleInterface;
class Canvas;

/// Interface between the client's battle classes and the 3D rendering of battles. The field fills the screen;
/// coordinates of the client stay in pixels of the original battlefield
namespace hd2d
{

struct BattleScene;

/// 3D battles are enabled and the current battle has not failed to draw
bool battles();

/// A 3D battle is open, possibly below other windows
bool battleCovers();

void battleBegins();

/// over: draws interface elements over the 3D rendering. False: the client has to draw this battle
bool drawBattle(BattleInterface & battle, std::shared_ptr<BattleScene> & scene, const std::function<void(Canvas &)> & over);

/// Screen position of a point of the field. Nothing if no 3D battle is shown
std::optional<Point> battlePlace(const Point & onField);

/// Point of the field under the cursor. If battle is set, a creature's body maps to its hex
std::optional<Point> battlePoint(const Point & cursor, const BattleInterface * battle, bool active = false);

/// Camera controls
void battleTurn(const Point & moved);
void battleZoom(const Point & cursor, float factor);
void battleCameraHome();

}
