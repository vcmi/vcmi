/*
 * scene.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
// Public interface of the renderer: the data for one frame, filled by the client on the game thread.
// Map coordinates: X east, Y south, Z up, in original graphics pixels, 32 per tile. The original graphics show the ground
// from straight above and standing objects from the front and above: a point (X, Y, Z) appears at (X, Y - Z).
#pragma once
#include "hd.h"
#include <functional>
namespace hd
{

enum
{
	FX_HERO = 1, ///< Hero
	FX_GLOW = 2, ///< Fire or magic: bright pixels emit light
	FX_FLAT = 4, ///< Lies on the ground
	FX_ACTIVE = 8, ///< Selected hero
	FX_PATH = 16, ///< Marking on the ground, e.g. a path arrow or a range limit
	FX_LAMP = 32, ///< Has windows that are lit after dark
	FX_SOFT = 64 ///< Alpha blended: magic, fire, missiles
}; // 128 in Spr::fx: the picture is mirrored

/// One sprite on the map or the battlefield
struct Spr
{
	float x; ///< Left edge of the full picture, map px
	float y; ///< Lower edge of the full picture, map px: the south side of its lowest row of tiles
	uint16_t u; ///< Position of the stored pixels in the atlas
	uint16_t v;
	uint16_t w; ///< Width of the stored pixels
	uint16_t h; ///< Height of the stored pixels
	int16_t ox; ///< Left edge of the stored pixels within the full picture
	int16_t oy; ///< Lower edge of the stored pixels within the full picture
	uint8_t layer; ///< Atlas layer
	uint8_t fx; ///< FX_ flags, 128: mirrored
	uint16_t shape; ///< Shape slot with the depth data; MAX_SHAPES or more: none
	uint16_t type; ///< Object type ID
	uint32_t uid; ///< Identifies the same object in consecutive frames; 0: unknown
	float ex; ///< Centre of the glowing pixels in the full picture, y up
	float ey;
	float emit; ///< Number of glowing pixels
	uint32_t glow; ///< Average colour of the glowing pixels, ABGR
	float ax; ///< Ground point it stands on, map px
	float ay;
	float scale; ///< Size factor relative to the picture, 0 counts as 1
	uint32_t line; ///< Outline colour, ABGR; 0: no outline
	float turn; ///< Battles. 1: rotates around (ax, ay) to face the camera; above 1: also raised by turn - 1 px
	uint8_t vent; ///< 1 + index into VENTS; 0: no volcano smoke
	uint8_t fade; ///< Transparency of the whole sprite, 0 (opaque) to 255
	uint32_t tint; ///< Battles, spell effects: ABGR colour that replaces the hue, keeping luminance; alpha is the strength
	uint32_t anim; ///< Battles: identifies the animation of a standing creature, 0: none
	uint16_t frame; ///< Current image of that animation
	uint16_t frames; ///< Number of images in that animation
};
/// Smoke emitter of one volcano picture
struct Vent
{
	char name[13]; ///< Animation file name
	float x; ///< Crater in the full picture, y down
	float y;
	float r0; ///< Radius of the crater
	float r1; ///< Radius of the cloud above it
	float h; ///< Height of the cloud
	float thick; ///< Density of the cloud
	int cut; ///< Rows above this one show painted smoke and are removed; 0: none
};
inline constexpr Vent VENTS[] = {
	{"avlvol50.def", 91, 99, 11,   34, 150, 1,    84},
	{"avlvol30.def", 27, 45, 4,    16, 92,  .9f,  42},
	{"zwvolc1.def",  85, 34, 4.5f, 17, 96,  .9f,  29}, // From the WoG mod
	{"avlvol10.def", 33, 38, 6,    13, 58,  .45f, 0 },
	{"avlvol20.def", 40, 17, 4,    11, 54,  .45f, 0 },
	{"avlvol40.def", 48, 17, 6,    14, 66,  .45f, 0 },
};
constexpr int MAX_VENTS = 16; ///< Maximum number visible at once
/// Resolution of the depth data of a picture in both directions
constexpr int SHAPE = 32;
/// Depth data of a picture
struct Shape
{
	uint8_t d[SHAPE * SHAPE][3]; ///< Row 0 is the lowest. Front, back, and ground contact of the column, px north of the picture's lower edge
	uint16_t w; ///< Full picture width
	uint16_t h; ///< Full picture height
	uint16_t foot; ///< Lowest ground contact
};
/// Samples channel `back` (index into Shape::d) at u, v (0..1) with bilinear filtering, as the texture lookup does
inline float shape_at(const Shape & s, float u, float v, int back)
{
	u = std::clamp(u * SHAPE - .5f, 0.f, SHAPE - 1.f);
	v = std::clamp(v * SHAPE - .5f, 0.f, SHAPE - 1.f);
	const int x = std::min(static_cast<int>(u), SHAPE - 2);
	const int y = std::min(static_cast<int>(v), SHAPE - 2);
	const float f = u - x;
	const float g = v - y;
	auto q = [&](int i, int j)
	{
		return s.d[(y + j) * SHAPE + x + i][back];
	};
	return (q(0, 0) * (1 - f) + q(1, 0) * f) * (1 - g) + (q(0, 1) * (1 - f) + q(1, 1) * f) * g;
}
/// Key of one picture in the atlas
inline uint32_t pic_key(int u, int v, int layer)
{
	return static_cast<uint32_t>(u | v << 13 | layer << 26);
}
/// Pixels to copy into the atlas
struct SprUpload
{
	uint16_t u;
	uint16_t v;
	uint16_t w;
	uint16_t h;
	uint8_t layer;
	std::vector<uint32_t> px;
};

enum
{
	LIQ_NONE = 255, ///< Solid ground
	LIQ_WATER = 64,
	LIQ_LAVA = 96,
	LIQ_MUD = 128,
	LIQ_ICE = 160
}; // Alpha values of ground pixels, marking liquids; 0: transparent
/// Terrain types
enum
{
	T_DIRT,
	T_SAND,
	T_GRASS,
	T_SNOW,
	T_SWAMP,
	T_ROUGH,
	T_CAVE,
	T_LAVA,
	T_WATER,
	T_ROCK,
	T_HIGH,
	T_WASTE
};
/// Ground surface of one map level (terrain.cpp)
struct Land
{
	int w = 0; ///< Width of z, one height every 8 px
	int h = 0; ///< Height of z
	std::vector<float> z;
	int sw = 0; ///< Width of shore, one value every 4 px
	int sh = 0; ///< Height of shore
	std::vector<float> shore; ///< Signed distance to the shore in px: positive in water, negative on land
};
/// Models of battlefield scenery; the gap to the next value is the number of variants
enum
{
	M_OAK,
	M_PINE = 3,
	M_ROCK = 6,
	M_DEAD = 9,
	M_WILLOW = 11,
	M_PALM = 13,
	M_BUSH = 15,
	M_SPIKE = 17,
	M_CACTUS = 19,
	M_CRYSTAL,
	M_TORCH,
	M_LAMP,
	M_COUNT
};
/// One instance of a scenery model
struct Plant
{
	float x; ///< Position, map px
	float y;
	float z;
	float turn; ///< Rotation in radians
	float r; ///< Colour
	float g;
	float b;
	float size; ///< Scale
	int kind; ///< M_ model
};
/// Data that stays the same between frames of one map or battlefield
struct MapData
{
	uint32_t id = 0;
	int w = 0; ///< Width in tiles
	int h = 0; ///< Height in tiles
	int levels = 1;
	std::vector<uint16_t> cell; ///< 4 per tile: land, river, road (index into px + 1, 0: none; bits 14, 15: mirrored in x, y), terrain type
	int n = 0; ///< Number of tile pictures in px
	std::vector<uint32_t> px; ///< Tile pictures, 32 x 32 each
	std::array<Land, 2> land;
	/// Battlefield background, PAINT_W x PAINT_H ABGR, seen from above except for the horizon at its top; empty on the adventure map
	std::vector<uint32_t> paint;
	/// Position of the background on the map, T_ terrain, special terrain of the battlefield:
	/// -1 none, 2 cursed ground, 4 evil fog, 6 lucid pools, 7 fiery fields, 8 rocklands, 9 magic clouds
	int ox = 0;
	int oy = 0;
	int ground = 0;
	int special = -1;
	int top = 90; ///< Row of the background where the ground begins
	/// Battlefields of mods: what is painted above that row, with more sky added, PAINT_W wide, ABGR. Empty: land is generated instead
	std::vector<uint32_t> back;
	int siege = 0; ///< 1 + town type of a siege; 0: none
	int deck = 0; ///< 1: on a ship, 2: on two ships side by side
	std::vector<Plant> plants; ///< Surrounding scenery (nature.cpp)
	float sky[2][3] = {}; ///< Sky RGB overhead and at the horizon
	float rock[4] = {}; ///< Mountain RGB and amount of snow on them
	uint32_t avg = 0; ///< Average ground colour
	bool moonlit = false; ///< Painted as a night scene: snow is dimmed
};
constexpr int PAINT_W = 800;
constexpr int PAINT_H = 556;
constexpr float SHIP_Y = 262; ///< Centre line of a ship that lies along x, in battlefield px; half width 350
/// Ship to ship battle: x of the inner edge of one ship's deck at y; side: -1 left, 1 right
inline float ship_gap(int side, float y)
{
	const float t = std::clamp((230 - y) / 330, 0.f, 1.f);
	return 396 + side * (13.f + 24 * t * t * (3 - 2 * t));
}
/// State of the town walls in a siege, or of the ships in a sea battle
struct Siege
{
	int ship = 0; ///< Same as MapData::deck
	int town = -1; ///< Town type, -1: none
	int gate = 3; ///< 3 closed, 2 opening, 1 open, 0 destroyed
	/// State of the wall parts: 0 destroyed, 1 damaged, 2 intact.
	/// Indices: 5 upper tower, 6 upper wall, 8 over gate, 10 below gate, 12 bottom wall, 13 bottom tower, 14 keep
	std::array<uint8_t, 18> part = {};
	uint32_t flag = 0; ///< Owner colour, 0xRRGGBB

	bool operator==(const Siege &) const = default;
};
/// Creature count label
struct Label
{
	float x; ///< Ground point, map px
	float y;
	float hp;
	int n; ///< Number of creatures
	uint32_t col;
};
struct Battle
{
	std::array<uint8_t, 17 * 11> hex = {}; ///< Flags: 1 reachable by the active stack, 2 hovered or targeted, 4 movement range of the hovered stack
	bool grid = false; ///< Show all hex borders
	std::vector<Label> labels;
	Siege siege;
};
/// Fills m.land[level] from the tiles of that level
void make_land(MapData & m, int level);
float land_height(const Land & l, float x, float y);

/// Everything needed to render one frame: the adventure map or a battle
struct World
{
	uint32_t no = 0; ///< Frame number from scene_no()
	double t = 0; ///< Seconds
	std::shared_ptr<const MapData> map;
	int z = 0; ///< Map level
	bool under = false; ///< Underground level
	float cx = 0; ///< Centre of the original view, map px
	float cy = 0;
	int rw = 0; ///< Width of that view on the game screen
	int rh = 0; ///< Height of that view on the game screen
	std::vector<Spr> spr; ///< In drawing order: flat sprites, standing sprites, path and range marks
	int flats = 0; ///< Number of flat sprites in spr
	int stands = 0; ///< Number of standing sprites in spr
	std::vector<uint8_t> fog; ///< One byte per map tile, 255: not explored
	int day = 1; ///< Day of the week, 1..7
	int wx = 0; ///< First column of the gathered tiles
	int wy = 0; ///< First row of the gathered tiles
	int wn = 0; ///< Number of gathered columns
	int wm = 0; ///< Number of gathered rows
	std::shared_ptr<const Battle> battle; ///< Set for a battle
	bool hero = false; ///< A hero is selected, at hx, hy
	float hx = 0;
	float hy = 0;
};
constexpr int ATLAS = 4096;
constexpr int ATLAS_LAYERS = 3;
constexpr int MAX_SHAPES = 2048;

// atlas.cpp: the sprite atlas and the depth data of the sprites

/// Location of a picture in the atlas
struct Img
{
	uint16_t u = 0;
	uint16_t v = 0;
	uint16_t w = 0;
	uint16_t h = 0;
	int16_t ox = 0;
	int16_t oy = 0;
	uint8_t layer = 0;
	float ex = 0;
	float ey = 0;
	float emit = 0;
	uint32_t glow = 0;
}; // ox to glow: as in Spr
/// px: premultiplied ABGR, top row first; flag: a colour excluded from the glowing pixels
Img atlas_add(const uint32_t * px, int w, int h, uint32_t flag = 0);
/// Whether the sprite is opaque at x, y, counted from the lower left of the picture as displayed (mirroring applied)
bool atlas_solid(const Spr & s, int x, int y);
extern int g_atlas_gen; ///< Incremented each time the atlas is cleared, which invalidates all earlier Img
/// Builds the depth data of a picture and returns its number (see shape_live).
/// lo, hi: first and last blocked row of each tile column, counted from the bottom; hi < lo: none blocked.
/// solid(x, y): opacity of a pixel, y counted from the bottom
int shape_make(int W, int H, bool flat, const int * lo, const int * hi, const std::function<bool(int, int)> & solid);
int shape_add(const Shape & s);
/// Index in g_shapes of shape number n
inline int shape_slot(int n)
{
	return n % MAX_SHAPES;
}
/// False once shape n is about to be overwritten by newer shapes
bool shape_live(int n);
extern std::array<Shape, MAX_SHAPES> g_shapes;
uint32_t scene_no();
double now();
struct Camera;
/// Standing sprite visible at view point u, v (0..1), or nullptr; x, y: the hit pixel in original flat map coordinates
const Spr * scene_hit(const World & w, const Camera & c, float u, float v, float & x, float & y);
/// Returns and clears the pending atlas and shape uploads; reset: the atlas was cleared
void scene_uploads(std::vector<SprUpload> & out, std::vector<std::pair<int, Shape>> & shapes, bool & reset);

// camera.cpp: used to collect the visible tiles, by the renderer and for mouse input

/// Perspective camera
struct Camera
{
	float tx; ///< Point looked at, map px
	float ty;
	float tz;
	float pitch; ///< Downward angle, radians
	float fov; ///< Vertical field of view, radians
	float dist; ///< Distance to the target, px
	float aspect; ///< Width / height
	float yaw; ///< Radians, clockwise from north
};
/// Mouse adjustment of the battle camera, relative to the settings
struct BattleCam
{
	float yaw; ///< Radians
	float pitch; ///< Radians
	float zoom; ///< Factor
	float x; ///< px
	float y;
};
extern BattleCam g_bcam; ///< Current value
extern BattleCam g_bcam_to; ///< Target it is eased toward
Camera battle_camera(const World & w);
/// Projects a world point to view coordinates u, v (0..1, v down); far_: depth along the view axis. False if behind the camera
bool camera_project(const Camera & c, float x, float y, float z, float & u, float & v, float & far_);
/// Maps view point u, v onto the upright sprite standing at x, y, z; right, up: offset from its foot in picture px
bool camera_on_thing(const Camera & c, float x, float y, float z, float u, float v, float & right, float & up, float & far_);
extern bool g_battle_shown; ///< A battle is being displayed
float thing_height(); ///< Vertical scale of standing sprites
extern float g_zoom; ///< Current zoom, eased toward cfg.zoom
Camera camera_for(float cx, float cy, float ground, int rw, int rh);
void camera_edges(Camera & c, int w, int h); ///< Limits how far the view extends beyond a map of w x h tiles
void camera_window(const Camera & c, int & x0, int & y0, int & x1, int & y1); ///< Tile rectangle to gather for this view
void camera_ray(const Camera & c, float u, float v, float e[3], float d[3]); ///< Eye position e and direction d through view point u, v (0..1)
bool camera_pick(const Camera & c, const Land & l, float u, float v, float & x, float & y); ///< Ground point under view point u, v (0..1)
}
