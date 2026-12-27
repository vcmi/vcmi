/*
 * Disabled.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "Hd2d.h"
#include "HdBattle.h"
#include "HdMenu.h"

#include "../../lib/int3.h"

/// Compiled instead of the other files of this folder when ENABLE_HD2D is off: the client always draws its own graphics
#ifdef VCMI_IOS
namespace hd // hd2d/apple/MetalGl.h, for SharedGlApple
{
bool metal_start(void * layer)
{
	return false;
}
void * metal_function(const char * name)
{
	return nullptr;
}
uint32_t metal_texture(void * io_surface)
{
	return 0;
}
void metal_delete(uint32_t texture)
{
}
bool metal_copy(uint32_t from, uint32_t to)
{
	return false;
}
}
#endif

namespace hd2d
{

struct BattleScene
{
};

bool available()
{
	return false;
}
void start() {}
bool enabled()
{
	return false;
}
bool saving()
{
	return false;
}
bool drawMap(IMapRendererContext & context, const MapViewModel & model, const Rect & target)
{
	return false;
}
std::optional<int3> mapTileAt(const MapViewModel & model, const Point & position)
{
	return std::nullopt;
}

bool battles()
{
	return false;
}
void battleBegins() {}
bool drawBattle(BattleInterface & battle, std::shared_ptr<BattleScene> & scene, const std::function<void(Canvas &)> & over)
{
	return false;
}
std::optional<Point> battlePlace(const Point & onField)
{
	return std::nullopt;
}
std::optional<Point> battlePoint(const Point & cursor, const BattleInterface * battle, bool active)
{
	return std::nullopt;
}
void battleTurn(const Point & moved) {}
void battleZoom(const Point & cursor, float factor) {}
void battleCameraHome() {}

void menu() {}
void menuCloses() {}
bool isMenu(const CIntObject & window)
{
	return false;
}
void menuKeys(const std::vector<EShortcut> & pressed) {}
std::shared_ptr<CIntObject> menuButton(const Point & topRight)
{
	return nullptr;
}

}
