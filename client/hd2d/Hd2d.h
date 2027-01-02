/*
 * Hd2d.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "render/IScreenHandler.h"

class int3;

namespace hd
{
struct World;
}
class IMapRendererContext;
class MapViewModel;
class TerrainType;

/// Client interface of the 3D rendering of adventure map and battles. If something can't be drawn in 3D,
/// the drawing functions return false and the client draws it
namespace hd2d
{

/// True if this build includes the 3D rendering
bool available();

/// Loads the settings. Must be called before the window is created
void start();

/// Stores the settings that differ from the defaults
void saveSettings();

/// Enabled in the settings, even if it doesn't work
bool requested();
/// Enabled in the settings, no failure so far and the screen is drawn by the GPU
bool enabled();
/// True after a failure or if the screen is not drawn by the GPU: original graphics are used
bool unable();

/// True if the 3D rendering was switched on while a renderer other than OpenGL is in use
bool needsRestart();

/// Mobile devices: limit the frame rate to the setting instead of the screen refresh rate, to save power and reduce heat
bool saving();

/// Draws the scene in place of a layer, at the target area of the interface
bool draw(GpuRenderLayer layer, const hd::World & world, const Rect & target);

/// Draws the adventure map (HdMap.cpp)
bool drawMap(IMapRendererContext & context, const MapViewModel & model, const Rect & target);

/// Returns the terrain type of the renderer (hd::T_..) that matches this terrain or is most similar
int landKind(const TerrainType & terrain);

/// Tile under a point of the map view: of the object there, or of the ground. Nothing if the map is not shown in 3D
std::optional<int3> mapTileAt(const MapViewModel & model, const Point & position);

/// The client draws the map itself again
void mapLeft();

}
