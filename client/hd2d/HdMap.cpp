/*
 * HdMap.cpp, part of VCMI engine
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
#include "Pictures.h"

#include "../CPlayerInterface.h"
#include "../GameEngine.h"
#include "../GameInstance.h"
#include "../PlayerLocalState.h"
#include "../mapView/IMapRendererContext.h"
#include "../mapView/MapRenderer.h"
#include "../mapView/MapViewModel.h"
#include "../mapView/mapHandler.h"
#include "../render/CAnimation.h"

#include "../../lib/CConfigHandler.h"
#include "../../lib/CCreatureHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/RiverHandler.h"
#include "../../lib/RoadHandler.h"
#include "../../lib/StartInfo.h"
#include "../../lib/TerrainHandler.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/callback/Calendar.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/MiscObjects.h"
#include "../../lib/mapObjects/ObjectTemplate.h"
#include "../../lib/mapping/CMap.h"
#include "../../lib/mapping/TerrainTile.h"

#include "../lib/hd2d/gfx.h"
#include "../../lib/ScopeGuard.h"

namespace hd2d
{

static std::shared_ptr<const hd::World> shown; ///< last drawn map scene, for mouse picking
static constexpr uint32_t firstUid = 0x10000; ///< Uid of object number 0; each object has 4 uids

// Ground

/// Returns the terrain type of the renderer (hd::T_..) that matches this terrain or is most similar
int landKind(const TerrainType & t)
{
	static const std::map<std::string, int> known = {
		{"dirt",      hd::T_DIRT },
		{"sand",      hd::T_SAND },
		{"grass",     hd::T_GRASS},
		{"snow",      hd::T_SNOW },
		{"swamp",     hd::T_SWAMP},
		{"rough",     hd::T_ROUGH},
		{"subterra",  hd::T_CAVE },
		{"lava",      hd::T_LAVA },
		{"water",     hd::T_WATER},
		{"rock",      hd::T_ROCK },
		{"highlands", hd::T_HIGH },
		{"wasteland", hd::T_WASTE}
	};

	const std::string key = t.getJsonKey();
	if(const auto it = known.find(key.substr(key.find(':') + 1)); it != known.end())
		return it->second;

	int best = -1;
	if(t.isWater())
		best = hd::T_WATER;
	else if(t.isRock())
		best = hd::T_ROCK;
	if(best < 0) // Compare minimap colors
	{
		int nearest = INT_MAX;
		for(const auto & other : LIBRARY->terrainTypeHandler->getObjects())
		{
			const std::string name = other->getJsonKey();
			const auto it = known.find(name.substr(name.find(':') + 1));
			if(it == known.end() || it->second == hd::T_WATER || it->second == hd::T_ROCK || it->second == hd::T_LAVA || it->second == hd::T_CAVE)
				continue;
			const auto square = [](int v)
			{
				return v * v;
			};
			const int distance = square(other->minimapUnblocked.r - t.minimapUnblocked.r) + square(other->minimapUnblocked.g - t.minimapUnblocked.g)
							   + square(other->minimapUnblocked.b - t.minimapUnblocked.b);
			if(distance < nearest)
			{
				nearest = distance;
				best = it->second;
			}
		}
	}
	logOnce("Unknown terrain " + key + ", using the appearance of terrain " + std::to_string(best));
	return std::max(best, 0);
}

/// Collects 32 x 32 images of ground, rivers and roads for the renderer. Alpha of a pixel: type of liquid (hd::LIQ_..)
class Ground
{
	hd::MapData & map;
	std::map<std::tuple<int, int, int>, uint16_t> have;

public:
	enum Kind
	{
		LAND,
		RIVER,
		ROAD
	};

	explicit Ground(hd::MapData & map) : map(map) {}

	/// Returns the image index + 1, mirror flags in bits 14 and 15; 0: no image
	uint16_t get(Kind kind, int which, const AnimationPath & tiles, int image, int mirror, const std::function<int(int palette, uint32_t color)> & liquid)
	{
		const auto [it, fresh] = have.try_emplace({kind, which, image}, 0);
		if(fresh)
		{
			Frame f;
			const Animation & a = animation(tiles);
			if(image >= static_cast<int>(a.size(0)) || map.n >= 0x3ffe || !readFrame(a.layout->getImageLocator(image, 0), f))
				logOnce("Missing terrain images in " + tiles.getName());
			else
			{
				it->second = static_cast<uint16_t>(++map.n);
				map.px.resize(static_cast<size_t>(map.n) * 1024);
				uint32_t * out = &map.px[static_cast<size_t>(map.n - 1) * 1024];
				for(int i = 0; i < 1024; i++)
				{
					const int x = (i % 32) * f.full.x / 32 - f.rect.x;
					const int y = (i / 32) * f.full.y / 32 - f.rect.y;
					if(x < 0 || y < 0 || x >= f.rect.w || y >= f.rect.h)
						continue;
					const size_t p = static_cast<size_t>(y) * f.rect.w + x;
					const int index = f.index.empty() ? -1 : f.index[p];
					const uint32_t c = f.color[p];
					if(kind != LAND && (index >= 0 ? index < 8 : c >> 24 < 128))
						continue;
					out[i] = (c & 0xffffff) | static_cast<uint32_t>(liquid(index, c)) << 24;
				}
			}
		}
		return it->second ? it->second | (mirror & 3) << 14 : 0;
	}

	/// Draws a part of a river mouth on the image of a tile: pixels of the mouth, 0: transparent
	uint16_t cover(uint16_t image, const std::array<uint32_t, 1024> & pixels)
	{
		if(map.n >= 0x3ffe)
			return image;
		std::array<uint32_t, 1024> out = pixels;
		for(int i = 0; i < 1024; i++)
			if(!out[i] && image)
			{
				const int x = image & 0x4000 ? 31 - i % 32 : i % 32;
				const int y = image & 0x8000 ? 31 - i / 32 : i / 32;
				out[i] = map.px[static_cast<size_t>((image & 0x3fff) - 1) * 1024 + y * 32 + x];
			}
		map.px.insert(map.px.end(), out.begin(), out.end());
		return static_cast<uint16_t>(++map.n);
	}
};

/// The mouth of a river is an object on the map. To have the water of the river it is drawn as part of the ground
struct Mouth
{
	Point size; ///< In tiles
	std::vector<uint32_t> px; ///< Like MapData::px. Empty: unknown, drawn like other objects
};

static int mouthLiquid(const std::string & name)
{
	static const std::map<std::string, int> liquids = {
		{"waterRiver", hd::LIQ_WATER},
		{"iceRiver",   hd::LIQ_WATER},
		{"mudRiver",   hd::LIQ_MUD  },
		{"lavaRiver",  hd::LIQ_LAVA }
	};
	for(const auto & river : LIBRARY->riverTypeHandler->getObjects())
		if(!river->deltaName.empty() && boost::algorithm::istarts_with(name, river->deltaName))
		{
			const std::string key = river->getJsonKey();
			const auto it = liquids.find(key.substr(key.find(':') + 1));
			if(it != liquids.end())
				return it->second;
		}
	return hd::LIQ_NONE;
}

static const Mouth & mouthOf(const AnimationPath & path)
{
	static std::map<AnimationPath, Mouth> known;
	const auto [it, fresh] = known.try_emplace(path);
	Mouth & mouth = it->second;
	if(!fresh)
		return mouth;

	const std::string name = path.getName();
	const int liquid = mouthLiquid(name.substr(name.find_last_of('/') + 1));
	const Animation & a = animation(path);
	if(liquid == hd::LIQ_NONE || a.size(0) < 2)
		return mouth;
	std::vector<uint32_t> px;
	for(size_t n = 0; n < a.size(0); n++)
	{
		Frame f;
		if(!readFrame(a.layout->getImageLocator(n, 0), f))
			return mouth;
		if(n == 0)
		{
			mouth.size = f.full / 32;
			px.resize(static_cast<size_t>(mouth.size.x) * mouth.size.y * 1024);
		}
		if(f.full != mouth.size * 32 || Rect(Point(), f.full).intersect(f.rect).dimensions() != f.rect.dimensions())
			return mouth;
		for(int y = 0; y < f.rect.h; y++)
			for(int x = 0; x < f.rect.w; x++)
			{
				const size_t from = static_cast<size_t>(y) * f.rect.w + x;
				const uint32_t c = f.color[from] & 0xffffff;
				uint32_t & to = px[static_cast<size_t>(f.rect.y + y) * f.full.x + f.rect.x + x];
				if(n == 0 && (f.index.empty() ? f.color[from] >> 24 > 127 : f.index[from] > 7))
					to = c | static_cast<uint32_t>(hd::LIQ_NONE) << 24;
				else if(n > 0 && to && c != (to & 0xffffff)) // Liquid is what differs between the frames
					to = (to & 0xffffff) | static_cast<uint32_t>(liquid) << 24;
			}
	}
	mouth.px = std::move(px);
	return mouth;
}

static bool isMouth(const CGObjectInstance & o)
{
	return o.ID == Obj::RIVER_DELTA && o.appearance && !mouthOf(o.appearance->animationFile).px.empty();
}

static void addMouths(const CMap & map, int level, hd::MapData & to, Ground & ground)
{
	for(const auto & o : map.objects)
	{
		if(!o || !isMouth(*o) || o->anchorPos().z != level)
			continue;
		const Mouth & mouth = mouthOf(o->appearance->animationFile);
		const Point first(o->anchorPos().x - mouth.size.x + 1, o->anchorPos().y - mouth.size.y + 1); // The position of an object is its lower right tile
		for(int i = 0; i < mouth.size.x * mouth.size.y; i++)
		{
			const Point part(i % mouth.size.x, i / mouth.size.x);
			const Point tile = first + part;
			if(tile.x < 0 || tile.y < 0 || tile.x >= to.w || tile.y >= to.h)
				continue;
			std::array<uint32_t, 1024> px;
			for(int y = 0; y < 32; y++)
				std::copy_n(&mouth.px[(static_cast<size_t>(part.y) * 32 + y) * mouth.size.x * 32 + part.x * 32], 32, &px[y * 32]);
			uint16_t & river = to.cell[(static_cast<size_t>(tile.y) * to.w + tile.x) * 4 + 1];
			if(std::any_of(px.begin(), px.end(), [](uint32_t c) { return c != 0; }))
				river = ground.cover(river, px);
		}
	}
}

static bool within(int v, std::initializer_list<std::pair<int, int>> ranges)
{
	return std::any_of(
		ranges.begin(),
		ranges.end(),
		[v](const auto & r)
		{
			return v >= r.first && v <= r.second;
		}
	);
}

static std::shared_ptr<const hd::MapData> makeGround(const CMap & map, int level)
{
	static uint32_t id;
	const double begin = hd::now();
	auto result = std::make_shared<hd::MapData>();
	result->id = ++id;
	result->w = map.width;
	result->h = map.height;
	result->cell.resize(static_cast<size_t>(map.width) * map.height * 4);

	Ground ground(*result);
	std::map<TerrainId, int> kinds;
	for(int y = 0; y < map.height; y++)
		for(int x = 0; x < map.width; x++)
		{
			const TerrainTile & t = map.getTile(int3(x, y, level));
			uint16_t * cell = &result->cell[(static_cast<size_t>(y) * map.width + x) * 4];

			if(const TerrainType * land = t.getTerrain())
			{
				const auto [it, fresh] = kinds.try_emplace(t.getTerrainID(), 0);
				if(fresh)
					it->second = landKind(*land);
				const int kind = it->second;
				cell[3] = static_cast<uint16_t>(kind);
				cell[0] = ground.get(
					Ground::LAND,
					t.getTerrainID().getNum(),
					land->tilesFilename,
					t.terView,
					t.extTileFlags,
					[kind](int p, uint32_t c) -> int
					{
						// Palette ranges rotated by the palette animation, and the main color of the sea (228)
						if(kind == hd::T_WATER
						   && (p < 0 ? static_cast<int>(c >> 16 & 255) > static_cast<int>(c & 255) * 5 / 4
									 : within(
										   p,
										   {
											   {228, 240},
                                               {242, 254}
                        }
									   )))
							return hd::LIQ_WATER;
						return kind == hd::T_LAVA
									&& within(
										p,
										{
											{246, 254}
                        }
									)
								 ? hd::LIQ_LAVA
								 : hd::LIQ_NONE;
					}
				);
			}
			if(t.hasRiver())
			{
				const std::string key = t.getRiver()->getJsonKey();
				const std::string name = key.substr(key.find(':') + 1);
				cell[1] = ground.get(
					Ground::RIVER,
					t.getRiverID().getNum(),
					t.getRiver()->tilesFilename,
					t.riverDir,
					t.extTileFlags >> 2,
					[&name](int p, uint32_t c) -> int
					{
						if(name == "waterRiver")
							return p < 0
										|| within(
											p,
											{
												{183, 200}
                            }
										)
									 ? hd::LIQ_WATER
									 : hd::LIQ_NONE;
						if(name == "iceRiver")
							return hd::LIQ_ICE;
						if(name == "mudRiver")
							return p < 0
										|| within(
											p,
											{
												{183, 188},
                                                {228, 245}
                            }
										)
									 ? hd::LIQ_MUD
									 : hd::LIQ_NONE;
						if(name == "lavaRiver")
							return p < 0
										|| within(
											p,
											{
												{240, 248}
                            }
										)
									 ? hd::LIQ_LAVA
									 : hd::LIQ_NONE;
						return hd::LIQ_NONE;
					}
				);
			}
			if(t.hasRoad())
				cell[2] = ground.get(
					Ground::ROAD,
					t.getRoadID().getNum(),
					t.getRoad()->tilesFilename,
					t.roadDir,
					t.extTileFlags >> 4,
					[](int, uint32_t) -> int
					{
						return hd::LIQ_NONE;
					}
				);
		}
	addMouths(map, level, *result, ground);
	hd::make_land(*result, 0);
	logGlobal->info(
		"3D graphics: level %d of the map: %dx%d, %d ground pictures, %d ms",
		level,
		map.width,
		map.height,
		result->n,
		static_cast<int>((hd::now() - begin) * 1000)
	);
	return result;
}

static std::shared_ptr<const hd::MapData> groundOf(const CMap & map, int level)
{
	struct Level
	{
		std::shared_ptr<const hd::MapData> data;
		uint64_t hash = 0;
		double checked = -1;
	};
	static std::map<int, Level> levels;
	static const CMap * of;

	if(of != &map)
	{
		levels.clear();
		of = &map;
	}

	// Scripts can change the terrain, and the map of the next game can have the same address
	Level & l = levels[level];
	const double now = hd::now();
	if(!l.data || now - l.checked > 1)
	{
		uint64_t hash = map.width * 1009 + map.height;
		for(int y = 0; y < map.height; y++)
			for(int x = 0; x < map.width; x++)
			{
				const TerrainTile & t = map.getTile(int3(x, y, level));
				for(const uint64_t v :
					{static_cast<uint64_t>(t.terrainType.getNum()) << 40 | static_cast<uint64_t>(t.riverType.getNum() & 0xff) << 32
						 | static_cast<uint64_t>(t.roadType.getNum() & 0xff) << 24,
					 static_cast<uint64_t>(t.terView) << 24 | t.riverDir << 16 | t.roadDir << 8 | (t.extTileFlags & 63)})
					hash = (hash ^ v) * 1099511628211ULL;
			}
		for(const auto & o : map.objects)
			if(o && isMouth(*o))
				hash = (hash ^ (static_cast<uint64_t>(o->id.getNum()) << 32 | o->anchorPos().x << 16 | o->anchorPos().y << 8 | o->anchorPos().z)) * 1099511628211ULL;
		if(!l.data || hash != l.hash)
		{
			l.data = makeGround(map, level);
			l.hash = hash;
		}
		l.checked = now;
	}
	return l.data;
}

// Visible objects

/// Fires, portals, wells, lava, and creatures made of fire
static bool glowing(int type, int subtype)
{
	static const std::set<int> types = {12, 43, 44, 45, 48, 49, 60, 127, 128, 157, 158};
	static const std::set<int> creatures = {52, 53, 114, 129, 130, 131};
	return types.count(type) || (type == Obj::MONSTER && creatures.count(subtype));
}

/// Inhabited buildings: lit windows after dark
static bool lamps(int type)
{
	static const std::set<int> types = {17, 20, 47, 53, 87, 88, 89, 90, 95, 98, 100};
	return types.count(type);
}

/// Draw order: flat objects first, then from north to south. late: 1 visitable object, 2 hero or boat
struct Order
{
	bool flat;
	int y;
	int late;
	int x;
	size_t index;

	bool operator<(const Order & o) const
	{
		return std::tie(o.flat, y, late, x, index) < std::tie(flat, o.y, o.late, o.x, o.index);
	}
};

/// One object and another one that is drawn over it on a tile they share: positions in Gatherer::list
using Overlap = std::pair<int, int>;

/// Sorts by rows, but objects that share tiles keep the order they have there. That order follows the ground contact of each
/// column: trees can be in front of a mountain although both end in the same row. If the tiles disagree, the majority decides
static void sortLikeTiles(std::vector<Order> & order, const std::vector<Overlap> & overlaps)
{
	std::sort(order.begin(), order.end());
	const int n = static_cast<int>(order.size());
	std::vector<int> rank(n);
	for(int i = 0; i < n; i++)
		rank[order[i].index] = i;

	std::vector<std::tuple<int, int, int>> votes; // Two ranks, the lower first; 1 if the tile has the same order, else -1
	votes.reserve(overlaps.size());
	for(const auto & [below, above] : overlaps)
	{
		const auto [low, high] = std::minmax(rank[below], rank[above]);
		votes.emplace_back(low, high, rank[below] < rank[above] ? 1 : -1);
	}
	std::sort(votes.begin(), votes.end());

	std::vector<std::vector<int>> above(n);
	std::vector<int> below(n); // Number of objects that have to be drawn first
	for(size_t i = 0; i < votes.size();)
	{
		const auto [low, high, first] = votes[i];
		int sum = 0;
		for(; i < votes.size() && std::get<0>(votes[i]) == low && std::get<1>(votes[i]) == high; i++)
			sum += std::get<2>(votes[i]);
		above[sum < 0 ? high : low].push_back(sum < 0 ? low : high);
		below[sum < 0 ? low : high]++;
	}

	std::set<int> ready;
	std::set<int> waiting;
	for(int i = 0; i < n; i++)
		(below[i] ? waiting : ready).insert(i);
	std::vector<Order> sorted;
	sorted.reserve(n);
	while(!ready.empty() || !waiting.empty())
	{
		std::set<int> & from = ready.empty() ? waiting : ready; // None is ready if they overlap in a circle: continue with the first
		const int i = *from.begin();
		from.erase(from.begin());
		sorted.push_back(order[i]);
		for(const int k : above[i])
			if(--below[k] == 0 && waiting.erase(k))
				ready.insert(k);
	}
	order.swap(sorted);
}

struct Gatherer
{
	IMapRendererContext & context;
	hd::World & w;
	std::vector<hd::Spr> list;
	std::vector<Order> order;

	bool explored(const hd::Img & i, float left, float below) const
	{
		for(int y = static_cast<int>(std::floor((below - i.oy - i.h) / 32)); y <= static_cast<int>(std::floor((below - i.oy - 1) / 32)); y++)
			for(int x = static_cast<int>(std::floor((left + i.ox) / 32)); x <= static_cast<int>(std::floor((left + i.ox + i.w - 1) / 32)); x++)
				if(x >= 0 && y >= 0 && x < w.map->w && y < w.map->h && !w.fog[static_cast<size_t>(y) * w.map->w + x])
					return true;
		return false;
	}

	static hd::Spr sprite(const Picture & p, float left, float below, int fx)
	{
		hd::Spr s = {};
		s.x = left;
		s.y = below;
		s.u = p.img.u;
		s.v = p.img.v;
		s.w = p.img.w;
		s.h = p.img.h;
		s.ox = p.img.ox;
		s.oy = p.img.oy;
		s.layer = p.img.layer;
		s.fx = static_cast<uint8_t>(fx | (p.mirrored ? 128 : 0));
		s.shape = 0xffff;
		s.ex = p.img.ex;
		s.ey = p.img.ey;
		s.emit = p.img.emit;
		s.glow = p.img.glow;
		return s;
	}

	/// right, below: lower right corner of the image on the map; shape: number of its depth shape; foot: shape with its ground contact
	void put(const Picture & p, int shape, int foot, float right, float below, int fx, int type, uint32_t uid, Order o, int vent = 0)
	{
		if(!p.img.w || shape >= hd::MAX_SHAPES || !explored(p.img, right - p.full.x, below))
			return;
		hd::Spr s = sprite(p, right - p.full.x, below, fx);
		s.shape = static_cast<uint16_t>(shape);
		s.type = static_cast<uint16_t>(type);
		s.uid = uid;
		s.ax = s.x + p.full.x / 2.f;
		s.ay = s.y - hd::g_shapes[foot].foot;
		s.vent = static_cast<uint8_t>(vent);
		o.index = list.size();
		list.push_back(s);
		order.push_back(o);
	}

	void object(const CGObjectInstance & o)
	{
		if(o.ID == Obj::EVENT || !o.appearance || o.appearance->animationFile.empty() || isMouth(o))
			return;
		const int3 anchor = o.anchorPos();
		const auto seen = static_cast<float>(std::clamp(context.objectTransparency(o.id, anchor), 0.0, 1.0)); // Fades while being removed or appearing
		if(seen <= 0)
			return;
		const auto fading = vstd::makeScopeGuard(
			[this, seen, first = list.size()]()
			{
				for(size_t i = first; i < list.size(); i++)
					list[i].fade = static_cast<uint8_t>(std::lround((1 - seen) * 255));
			}
		);

		const bool rides = o.ID == Obj::HERO || o.ID == Obj::BOAT;
		const auto * boat = o.ID == Obj::BOAT ? dynamic_cast<const CGBoat *>(&o) : nullptr;
		const CGHeroInstance * hero = boat ? boat->getBoardedHero() : dynamic_cast<const CGHeroInstance *>(&o);

		Animation & a = animation(boat && !boat->actualAnimation.empty() ? boat->actualAnimation : o.appearance->animationFile, rides);
		const size_t group = context.objectGroupIndex(o.id);
		const size_t frames = a.size(group);
		if(!frames)
		{
			logOnce("Missing images in group " + std::to_string(group) + " of " + a.path.getName());
			return;
		}

		const Point offset = context.objectImageOffset(o.id, anchor);
		const float right = (anchor.x + 1) * 32 + offset.x;
		const float below = (anchor.y + 1) * 32 + offset.y;
		const int type = o.ID.getNum();
		const uint32_t uid = firstUid + o.id.getNum() * 4;

		if(rides)
		{
			const int fx = hd::FX_HERO | (hero && context.isActiveHero(hero) ? hd::FX_ACTIVE : 0);
			const int shape = shapeOf(a, group, nullptr);
			const int standing = shapeOf(a, 0, nullptr); // One foot for all directions and for moving, so that nothing jumps
			const int foot = standing < hd::MAX_SHAPES ? standing : shape;
			const Order at = {false, static_cast<int>(std::floor((below - 32) / 32)), 2, static_cast<int>(std::floor((right - 64) / 32)), 0};
			const int owner = hero && hero->getOwner().isValidPlayer() ? hero->getOwner().getNum() : -1;

			// Part of a hero or boat: flag, waves around a boat
			const auto part = [&](const AnimationPath & path, int flag, int extra, uint32_t number, const Order & where, const Point & moved)
			{
				Animation & p = animation(path, true);
				if(const size_t n = p.size(group))
					put(picture(p, group, context.objectImageIndex(o.id, n), flag),
						shape,
						foot,
						right + moved.x,
						below + moved.y,
						fx | extra,
						type,
						uid + number,
						where);
			};
			if(boat && owner >= 0)
			{
				if(!boat->overlayAnimation.empty())
					part(boat->overlayAnimation, FLAG_NONE, hd::FX_FLAT, 2, {false, at.y, 1, at.x, 0}, Point());
				if(!boat->flagAnimations[owner].empty())
					part(boat->flagAnimations[owner], owner, 0, 1, at, context.objectFlagOffset(o.id));
			}
			if(!boat && owner >= 0)
				part(AnimationPath::builtin("AF0" + std::to_string(owner)), owner, 0, 1, at, Point());
			put(picture(a, group, context.objectImageIndex(o.id, frames), owner), shape, foot, right, below, fx, type, uid, at);
			return;
		}

		const bool flat = o.appearance->printPriority > 0;
		int flag = o.getOwner().isValidPlayer()             ? o.getOwner().getNum()
				 : o.getOwner() == PlayerColor::UNFLAGGABLE ? static_cast<int>(FLAG_NONE)
															: static_cast<int>(FLAG_NEUTRAL);
		if(flag == FLAG_NONE)
		{
			if(type == 147 || type == 161) // rocks
				flag = w.map->cell[(static_cast<size_t>(std::clamp(anchor.y, 0, w.map->h - 1)) * w.map->w + std::clamp(anchor.x, 0, w.map->w - 1)) * 4 + 3]
							== hd::T_WATER
						 ? FLAG_SEA
						 : FLAG_NONE;
			else if(type == 143 || type == 126 || (type >= 109 && type <= 111)) // unknown mouth, lake, water wheel, watering hole, whirlpool
				flag = FLAG_RIVER;
		}

		const Picture * p = nullptr;
		if(const int from = context.attackedMonsterDirection(&o); from != -1)
			if(const auto * creature = CreatureID(o.subID.getNum()).toCreature())
			{
				const ImagePath & fighting = from == 1 || from == 2 || from == 7 || from == 8 ? creature->mapAttackFromRight : creature->mapAttackFromLeft;
				if(!fighting.empty())
					p = &picture(fighting);
			}
		if(!p || !p->img.w)
			p = &picture(a, group, context.objectImageIndex(o.id, frames), flag);

		const int shape = shapeOf(a, group, o.appearance.get());
		put(*p,
			shape,
			shape,
			right,
			below,
			(flat ? hd::FX_FLAT : 0) | (glowing(type, o.subID.getNum()) ? hd::FX_GLOW : 0) | (lamps(type) ? hd::FX_LAMP : 0),
			type,
			uid,
			{flat, anchor.y, o.appearance->isVisitable() ? 1 : 0, anchor.x, 0},
			hd::cfg.volcano > 0 ? a.vent : 0);
	}

	/// Adds an image drawn by the client on a tile: hero path, grid etc.
	void onTile(const Picture & p, int x, int y)
	{
		if(p.img.w)
			w.spr.push_back(sprite(p, x * 32.f, y * 32.f + 32, hd::FX_FLAT | hd::FX_PATH));
	}

	void overlays(int level)
	{
		static MapRendererPath path;
		static Animation & arrows = animation(AnimationPath::builtin("ADAG"));
		static const ImagePath grid = ImagePath::builtin("debug/grid");
		static const ImagePath blocked = ImagePath::builtin("debug/blocked");
		static const ImagePath visitable = ImagePath::builtin("debug/visitable");
		static const ImagePath outOfRange = ImagePath::builtin("debug/spellRange");

		path.prepareFrame(context);
		const bool showPath = settings["adventure"]["showMovePath"].Bool();
		const bool cheats = GAME->interface()->cb->getStartInfo()->extraOptionsInfo.cheatsAllowed && (context.showVisitable() || context.showBlocked());

		for(int y = w.wy; y < w.wy + w.wm; y++)
			for(int x = w.wx; x < w.wx + w.wn; x++)
			{
				const int3 tile(x, y, level);
				if(showPath)
					if(const size_t i = path.selectImage(context, tile); i < arrows.size(0))
						onTile(picture(arrows, 0, i, FLAG_NONE), x, y);
				if(context.showGrid())
					onTile(picture(grid), x, y);
				if(cheats)
				{
					bool isBlocked = false;
					bool isVisitable = false;
					for(const auto & id : context.getObjects(tile))
						if(const auto * o = context.getObject(id); o && context.objectTransparency(id, tile) > 0 && !context.isActiveHero(o))
						{
							isBlocked |= o->blockingAt(tile);
							isVisitable |= o->visitableAt(tile);
						}
					if(isBlocked && context.showBlocked())
						onTile(picture(blocked), x, y);
					if(isVisitable && context.showVisitable())
						onTile(picture(visitable), x, y);
				}
				if(context.showSpellRange(tile))
					onTile(picture(outOfRange), x, y);
			}
	}
};

static std::shared_ptr<hd::World> gather(IMapRendererContext & context, const MapViewModel & model, const Rect & target)
{
	const CMap & map = *GAME->map().getMap();
	const int level = model.getLevel();
	const float scale = 32.f / model.getSingleTileSize().x; // Map pixels per interface pixel

	auto w = std::make_shared<hd::World>();
	w->no = hd::scene_no();
	w->t = hd::now();
	w->map = groundOf(map, level);
	w->under = map.mapLayers.at(level) == MapLayerId::UNDERGROUND;
	w->rw = std::max<int>(std::lround(target.w * scale), 32);
	w->rh = std::max<int>(std::lround(target.h * scale), 32);
	w->day = GAME->interface()->cb->getCalendar().getDayOfWeek();

	hd::g_zoom = hd::cfg.zoom;
	const float cx = model.getMapViewCenter().x * scale;
	const float cy = model.getMapViewCenter().y * scale;
	hd::Camera camera = hd::camera_for(cx, cy, hd::land_height(w->map->land[0], cx, cy), w->rw, w->rh);
	hd::camera_edges(camera, map.width, map.height, hd::cfg.edge_room);
	const CArmedInstance * selected = GAME->interface()->localState->getCurrentArmy(); // Hero or town
	if(hd::cfg.hero_center && selected && selected->visitablePos().z == level)
	{
		const CGHeroInstance * hero = GAME->interface()->localState->getCurrentHero();
		const CGObjectInstance * moving = hero && hero->inBoat() ? static_cast<const CGObjectInstance *>(hero->getBoat()) : selected;
		const Point at = Point(selected->visitablePos()) * 32 + Point(16, 16) + context.objectImageOffset(moving->id, moving->anchorPos());
		hd::Camera centred = hd::camera_for(at.x, at.y, 0, w->rw, w->rh);
		hd::camera_edges(centred, map.width, map.height, hd::cfg.edge_room);
		camera.tx = hd::camera_held(cx, camera.tx, at.x, centred.tx);
		camera.ty = hd::camera_held(cy, camera.ty, at.y, centred.ty);
	}
	w->cx = camera.tx;
	w->cy = camera.ty;

	int x0;
	int y0;
	int x1;
	int y1;
	hd::camera_window(camera, x0, y0, x1, y1);
	x0 = std::clamp(x0, 0, map.width);
	y0 = std::clamp(y0, 0, map.height);
	x1 = std::clamp(x1, x0, map.width);
	y1 = std::clamp(y1, y0, map.height);
	w->wx = x0;
	w->wy = y0;
	w->wn = x1 - x0;
	w->wm = y1 - y0;

	w->fog.resize(static_cast<size_t>(map.width) * map.height);
	for(int y = 0; y < map.height; y++)
		for(int x = 0; x < map.width; x++)
			w->fog[static_cast<size_t>(y) * map.width + x] = context.isVisible(int3(x, y, level)) ? 0 : 255;

	Gatherer g{context, *w, {}, {}};
	std::map<ObjectInstanceID, int> seen; // Position in g.list of standing objects other than heroes and boats, otherwise -1
	std::vector<Overlap> overlaps;
	for(int y = y0; y < y1; y++)
		for(int x = x0; x < x1; x++)
		{
			int below = -1;
			for(const ObjectInstanceID & id : context.getObjects(int3(x, y, level)))
			{
				const auto [it, isNew] = seen.try_emplace(id, -1);
				if(const CGObjectInstance * o = isNew ? context.getObject(id) : nullptr)
				{
					const size_t next = g.list.size();
					g.object(*o);
					if(g.list.size() > next && !g.order[next].flat && g.order[next].late < 2)
						it->second = static_cast<int>(next);
				}
				if(it->second < 0)
					continue;
				if(below >= 0)
					overlaps.emplace_back(below, it->second);
				below = it->second;
			}
		}

	sortLikeTiles(g.order, overlaps);
	w->spr.reserve(g.list.size() + 64);
	for(const Order & o : g.order)
	{
		w->spr.push_back(g.list[o.index]);
		(o.flat ? w->flats : w->stands)++;
	}
	g.overlays(level);
	return w;
}

bool drawMap(IMapRendererContext & context, const MapViewModel & model, const Rect & target)
{
	if(battleCovers())
		return true;
	// World view, View Earth and puzzle map are drawn as flat maps
	if(!enabled() || context.showImageOverlay() || context.filterGrayscale() || !GAME->map().getMap() || model.getSingleTileSize().x < 1)
	{
		mapLeft();
		return false;
	}
	try
	{
		int atlas = hd::g_atlas_gen;
		shown = gather(context, model, target);
		if(atlas != hd::g_atlas_gen) // The atlas was full and has been reset, which invalidated earlier sprites: gather again
			shown = gather(context, model, target);
		if(draw(GpuRenderLayer::MAP, *shown, target))
			return true;
	}
	catch(const std::exception & e)
	{
		logOnce(std::string("Failed to draw the map: ") + e.what());
	}
	mapLeft();
	return false;
}

void mapLeft()
{
	shown = nullptr;
}

std::optional<int3> mapTileAt(const MapViewModel & model, const Point & position)
{
	const Point size = model.getPixelsVisibleDimensions();
	if(!enabled() || !shown || size.x < 1 || size.y < 1)
		return std::nullopt;

	const float u = (position.x + .5f) / size.x;
	const float v = (position.y + .5f) / size.y;
	const hd::Camera & camera = hd::hd_camera();
	float x;
	float y;
	const hd::Spr * hit = hd::scene_hit(*shown, camera, u, v, x, y);
	if(!hit && !hd::camera_pick(camera, shown->map->land[0], u, v, x, y))
		return int3(-1, -1, model.getLevel());
	const int3 tile(static_cast<int>(std::floor(x / 32)), static_cast<int>(std::floor(y / 32)), model.getLevel());

	// Tall sprites cover other tiles: pointing at one selects its object, unless the tile has something visitable
	const CGObjectInstance * object =
		hit && hit->uid >= firstUid ? GAME->interface()->cb->getObjInstance(ObjectInstanceID((hit->uid - firstUid) / 4)) : nullptr;
	if(object && object->isVisitable() && !object->blockingAt(tile) && !object->visitableAt(tile))
		if(const CMap & map = *GAME->map().getMap(); !map.isInTheMap(tile) || map.getTile(tile).visitableObjects.empty())
			return object->visitablePos();
	return tile;
}

}
