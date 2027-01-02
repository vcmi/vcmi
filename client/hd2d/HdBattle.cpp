/*
 * HdBattle.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
// 3D rendering of battles. The client's battle controllers animate as usual; their images are placed as sprites into a 3D scene.
// Around the field, land is generated from the ground of the battlefield background, with trees and mountains.
// Battle coordinates: pixels of the battlefield background (800 x 556), ground seen from straight above.
#include "StdInc.h"
#include "Hd2d.h"
#include "HdBattle.h"
#include "Pictures.h"

#include "../CPlayerInterface.h"
#include "../GameEngine.h"
#include "../GameInstance.h"
#include "../battle/BattleEffectsController.h"
#include "../battle/BattleFieldController.h"
#include "../battle/BattleHero.h"
#include "../battle/BattleInterface.h"
#include "../battle/BattleObstacleController.h"
#include "../battle/BattleProjectileController.h"
#include "../battle/BattleSiegeController.h"
#include "../battle/BattleStacksController.h"
#include "../battle/BattleWindow.h"
#include "../battle/CreatureAnimation.h"
#include "../gui/WindowHandler.h"
#include "../render/CAnimation.h"
#include "../render/Colors.h"
#include "../render/Graphics.h"
#include "render/Canvas.h"

#include "../../lib/BattleFieldHandler.h"
#include "../../lib/CConfigHandler.h"
#include "../../lib/CStack.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/ObstacleHandler.h"
#include "../../lib/TerrainHandler.h"
#include "../../lib/battle/CObstacleInstance.h"
#include "../../lib/battle/CPlayerBattleCallback.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/callback/Calendar.h"
#include "../../lib/entities/faction/CFaction.h"
#include "../../lib/entities/faction/CTown.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGTownInstance.h"

#include "../lib/hd2d/gfx.h"

namespace hd2d
{

// Position of the field in the generated land of 112 x 112 tiles.
// With the camera turned and zoomed out, the view reaches 1000 px beyond the field
static constexpr int OX = 1392;
static constexpr int OY = 1500;
static constexpr uint32_t creatureUid = 0x40000; ///< Uid of a creature sprite: creatureUid + 8 * unit ID

static bool broken; ///< the current battle can't be drawn
static std::weak_ptr<BattleScene> current; ///< scene of the battle on screen

struct BattleScene
{
	std::shared_ptr<const hd::MapData> arena;
	std::shared_ptr<const hd::World> shown;
	std::array<bool, GameConstants::BFIELD_SIZE> reach{};
	std::map<int, hd::Spr> obstacles; ///< last sprite of each obstacle, by unique ID; used while it fades out
};

bool battles()
{
	return enabled() && hd::cfg.battle && !broken;
}

bool battleCovers()
{
	return battles() && !ENGINE->windows().findWindows<BattleWindow>().empty();
}

void battleBegins()
{
	broken = false;
	hd::g_bcam = {-.55f, -.22f, .62f, 0, 0};
	hd::g_bcam_to = {0, 0, 1, 0, 0};
}

// Sprites and their depth

enum Kind
{
	FLAT, ///< lies on the ground
	STAND, ///< upright body
	THING, ///< stands on its lower outline: rocks, stumps
	SOFT ///< magic, projectiles: keeps the alpha of the image
};

/// Creates the depth shape of a sprite and returns its number.
/// m: solid pixels, rows from the top; below: empty rows under them; foot: ground line, in pixels above the lower edge
static int depthOf(const std::vector<uint8_t> & m, int w, int h, int below, int foot, Kind kind)
{
	constexpr int N = hd::SHAPE;
	hd::Shape s;
	const int H = h + below;
	s.w = w;
	s.h = H;
	s.foot = static_cast<uint16_t>(std::max(foot, 0));
	const float cw = w / static_cast<float>(N);
	const float ch = H / static_cast<float>(N);
	const auto solid = [&](int x, int u)
	{
		return u >= below && u < H && m[static_cast<size_t>(H - 1 - u) * w + x];
	};
	const auto put = [&](int i, int j, float front, float back, float from)
	{
		uint8_t * d = s.d[j * N + i];
		d[0] = static_cast<uint8_t>(std::clamp(front + .5f, 0.f, 255.f));
		d[1] = static_cast<uint8_t>(std::clamp(back + .5f, 0.f, 255.f));
		d[2] = static_cast<uint8_t>(std::clamp(from + .5f, 0.f, 255.f));
	};

	if(kind == FLAT || kind == SOFT)
	{
		for(int j = 0; j < N; j++)
			for(int i = 0; i < N; i++)
			{
				const float u = (j + .5f) * ch;
				const float f = kind == FLAT ? u : std::min(u, static_cast<float>(foot));
				put(i, j, f, f, kind == FLAT ? u : static_cast<float>(foot));
			}
	}
	else if(kind == STAND) // Depth grows with the distance from the outline
	{
		static float d[N + 2][N + 2];
		static float t[N][N];
		for(auto & row : d)
			for(float & v : row)
				v = 0;
		for(int j = 0; j < N; j++)
			for(int i = 0; i < N; i++)
				d[j + 1][i + 1] = solid(std::min(static_cast<int>((i + .5f) * cw), w - 1), std::min(static_cast<int>((j + .5f) * ch), H - 1)) ? 1e6f : 0;

		const float dg = std::sqrt(cw * cw + ch * ch);
		for(int j = 1; j <= N; j++)
			for(int i = 1; i <= N; i++)
				d[j][i] = std::min({d[j][i], d[j][i - 1] + cw, d[j - 1][i] + ch, d[j - 1][i - 1] + dg, d[j - 1][i + 1] + dg});
		for(int j = N; j > 0; j--)
			for(int i = N; i > 0; i--)
				d[j][i] = std::min({d[j][i], d[j][i + 1] + cw, d[j + 1][i] + ch, d[j + 1][i + 1] + dg, d[j + 1][i - 1] + dg});

		const float R = std::clamp(std::min(w, h) * .3f, 8.f, 26.f);
		const float most = R * .62f;
		for(int j = 0; j < N; j++)
			for(int i = 0; i < N; i++)
			{
				const float q = 1 - std::min(d[j + 1][i + 1] / R, 1.f);
				t[j][i] = most * std::sqrt(1 - q * q);
			}
		for(int j = 0; j < N; j++)
			for(int i = 0; i < N; i++)
			{
				float sum = 0;
				float n = 0;
				for(int b = std::max(j - 1, 0); b <= std::min(j + 1, N - 1); b++)
					for(int a = std::max(i - 1, 0); a <= std::min(i + 1, N - 1); a++)
					{
						sum += t[b][a];
						n++;
					}
				const float u = (j + .5f) * ch;
				const float k = sum / n * std::clamp((u - foot) / 12, 0.f, 1.f);
				if(u < foot)
					put(i, j, u, u, static_cast<float>(foot));
				else
					put(i, j, foot - k, foot + k, static_cast<float>(foot));
			}
	}
	else
	{
		std::array<float, N> base;
		std::array<float, N> b;
		std::array<bool, N> any;
		int lowest = H;
		for(int i = 0; i < N; i++)
		{
			const int x0 = i * w / N;
			const int x1 = std::max(x0 + 1, (i + 1) * w / N);
			int low = H;
			for(int x = x0; x < x1; x++)
				for(int u = below; u < low; u++)
					if(solid(x, u))
						low = u;
			any[i] = low < H;
			base[i] = static_cast<float>(low);
			lowest = std::min(lowest, low);
		}
		const float deep = std::clamp(h * .38f, 6.f, 44.f);
		const float most = lowest + std::max(h * .4f, 12.f);
		for(int i = 0; i < N; i++)
			if(any[i] && base[i] > most) // Columns that don't reach the ground
				any[i] = false;
		for(int i = 0; i < N; i++)
		{
			int l = i;
			int r = i;
			while(l >= 0 && !any[l])
				l--;
			while(r < N && !any[r])
				r++;
			b[i] = l < 0 && r >= N ? static_cast<float>(lowest)
				 : l < 0           ? base[r]
				 : r >= N          ? base[l]
				 : l == r          ? base[i]
								   : base[l] + (base[r] - base[l]) * (i - l) / (r - l);
		}
		for(int i = 0; i < N; i++)
			base[i] = (b[std::max(i - 1, 0)] + 2 * b[i] + b[std::min(i + 1, N - 1)]) / 4;
		for(int j = 0; j < N; j++)
			for(int i = 0; i < N; i++)
			{
				const float u = (j + .5f) * ch;
				const float lean = deep * .5f;
				const float up = std::clamp((u - base[i]) / std::max(H - base[i], 1.f), 0.f, 1.f);
				put(i, j, u < base[i] ? u : base[i] + lean * up, u < base[i] ? u : base[i] + deep - (deep - lean) * up, base[i]);
			}
	}
	return hd::shape_add(s);
}

struct Cut
{
	hd::Img img;
	Point full; ///< size of the whole image
	int x = 0; ///< position of the cut out part in the image, x from the left, y from the top
	int y = 0;
	int below = 0; ///< empty rows below the part, down to the ground line
	int shape = -1;
};

using CutKey = std::tuple<std::string, int, int, int, int, int>; // Image, frame, group, kind, foot, player

/// foot: row of the whole image that touches the ground
static const Cut & cut(const CutKey & key, Kind kind, int foot, const std::function<bool(Frame &)> & load)
{
	static std::map<CutKey, Cut> known;
	static int generation;

	if(generation != hd::g_atlas_gen)
	{
		known.clear();
		generation = hd::g_atlas_gen;
	}
	if(const auto it = known.find(key); it != known.end() && (it->second.shape < 0 || hd::shape_live(it->second.shape)))
		return it->second;

	Cut c;
	Frame f;
	std::vector<uint8_t> solid;
	if(load(f))
	{
		c.full = f.full;
		c.img = cutOut(f, FLAG_NONE, 0, kind == SOFT, &solid);
		if(c.img.w)
		{
			c.x = c.img.ox;
			c.y = f.full.y - c.img.oy - c.img.h;
			const int bottom = kind == STAND || kind == SOFT ? std::max(c.y + c.img.h, foot + 28) : c.y + c.img.h;
			c.below = bottom - c.y - c.img.h;
			c.shape = depthOf(solid, c.img.w, c.img.h, c.below, bottom - foot, kind);
		}
	}
	else
		logOnce("Missing image " + std::get<0>(key) + ", " + std::to_string(std::get<2>(key)) + ":" + std::to_string(std::get<1>(key)));
	if(generation != hd::g_atlas_gen)
	{
		known.clear();
		generation = hd::g_atlas_gen;
	}
	return known[key] = c;
}

static std::string nameOf(const ImageLocator & l)
{
	if(l.image)
		return l.image->getName();
	return l.defFile ? l.defFile->getName() : "";
}

static CutKey keyOf(const ImageLocator & l, int kind, int foot, int player)
{
	return {nameOf(l), l.defFrame, l.defGroup, kind, foot, player};
}

static const Cut & cut(const ImageLocator & l, Kind kind, int foot, PlayerColor player = PlayerColor::CANNOT_DETERMINE)
{
	return cut(
		keyOf(l, kind, foot, player.getNum()),
		kind,
		foot,
		[&](Frame & f)
		{
			if(!readFrame(l, f))
				return false;
			if(player.isValidPlayer())
				for(size_t i = 0; i < f.index.size(); i++)
					if(f.index[i] >= 224)
					{
						const ColorRGBA & c = graphics->playerColorPalette[player.getNum()][f.index[i] - 224];
						f.color[i] = c.r | c.g << 8 | c.b << 16 | 0xff000000u;
					}
			return true;
		}
	);
}

static Point fullSize(const ImageLocator & l)
{
	static std::map<CutKey, Point> known;
	const auto [it, fresh] = known.try_emplace(keyOf(l, 0, 0, 0));
	Frame f;
	if(fresh && readFrame(l, f))
		it->second = f.full;
	return it->second;
}

/// Row of the feet: the lowest solid row of the first HOLDING frame, if it is close to the usual ground line
static int feet(const CAnimation & a)
{
	static std::map<std::string, int> known;
	constexpr int usual = 263;
	const auto group = static_cast<size_t>(ECreatureAnimType::HOLDING);
	if(!a.size(group))
		return usual;

	const ImageLocator l = a.getImageLocator(0, group);
	const auto [it, fresh] = known.try_emplace(nameOf(l), usual);
	Frame f;
	if(fresh && readFrame(l, f))
		for(int y = f.rect.h - 1; y >= 0; y--)
		{
			int n = 0;
			for(size_t i = static_cast<size_t>(y) * f.rect.w; i < static_cast<size_t>(y + 1) * f.rect.w; i++)
				n += f.index.empty() ? f.color[i] >> 24 > 150 : f.index[i] > 7;
			if(n < 3)
				continue;
			if(const int low = f.rect.y + y; low > usual - 24 && low < usual + 20)
				it->second = low;
			break;
		}
	return it->second;
}

// Land around the field

static float hash(int x, int y)
{
	uint32_t n = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
	n = (n ^ n >> 13) * 1274126177u;
	return ((n ^ n >> 16) & 0xffff) / 65535.f;
}

static float noise(float x, float y)
{
	const float fx = std::floor(x);
	const float fy = std::floor(y);
	const int i = static_cast<int>(fx);
	const int j = static_cast<int>(fy);
	float u = x - fx;
	float v = y - fy;
	u = u * u * (3 - 2 * u);
	v = v * v * (3 - 2 * v);
	const float a = hash(i, j);
	const float b = hash(i + 1, j);
	const float c = hash(i, j + 1);
	const float d = hash(i + 1, j + 1);
	return (a + (b - a) * u) * (1 - v) + (c + (d - c) * u) * v;
}

static float ramp(float a, float b, float x)
{
	x = std::clamp((x - a) / (b - a), 0.f, 1.f);
	return x * x * (3 - 2 * x);
}

/// Surroundings of a type of battlefield
struct Kit
{
	// Plant kinds, one letter each: O oak, P pine, D dead, W willow, A palm, B bush, R rock, S spike, C cactus, Y crystal
	const char * tall;
	const char * low;
	int many; ///< number of tall plants
	float hills;
	float sky[2][3]; ///< RGB: overhead, at the horizon
	float rock[4]; ///< RGB of the mountains, amount of snow
	uint32_t leaf[3]; ///< 0xRRGGBB
};

static const auto KITS = std::to_array<Kit>({
	// Indexed by hd::T_..
	{"OPOPO", "BBROB", 260, 1,    {{.32f, .48f, .68f}, {.70f, .74f, .74f}}, {.44f, .38f, .33f, .6f},  {0x5c7a2c, 0xa8702c, 0x7d8434}},
	{"AAC",   "CRRCA", 60,  .8f,  {{.38f, .56f, .78f}, {.90f, .82f, .66f}}, {.72f, .52f, .34f, 0},    {0x6d8c3c, 0x7f9440, 0x5c7a34}},
	{"OOOPP", "BBBRO", 280, 1,    {{.28f, .48f, .74f}, {.72f, .80f, .84f}}, {.42f, .42f, .40f, .8f},  {0x4e7f2a, 0x6b9434, 0x3f6d2c}},
	{"PPPPD", "PRRBP", 260, 1.2f, {{.44f, .60f, .84f}, {.84f, .89f, .95f}}, {.46f, .48f, .54f, 1.6f}, {0x35583c, 0x2f5040, 0x3f6242}},
	{"WWDWO", "BBDRB", 170, .35f, {{.30f, .38f, .38f}, {.50f, .56f, .47f}}, {.30f, .32f, .26f, 0},    {0x4d6a30, 0x5f7434, 0x3f5a30}},
	{"ODODR", "BRRBR", 130, 1,    {{.36f, .50f, .70f}, {.80f, .75f, .62f}}, {.55f, .43f, .31f, 0},    {0x7d8434, 0x8c7c30, 0x66752c}},
	{"SSSR",  "RSRYR", 170, 1.4f, {{.03f, .03f, .05f}, {.10f, .10f, .14f}}, {.30f, .29f, .34f, 0},    {0x4aa8ff, 0x9a60ff, 0x40e0c0}},
	{"DDRS",  "RRDRR", 130, 1.2f, {{.15f, .08f, .08f}, {.46f, .21f, .12f}}, {.17f, .13f, .13f, 0},    {0x403030, 0x403030, 0x403030}},
	{"R",     "R",     0,   0,    {{.26f, .46f, .74f}, {.72f, .81f, .88f}}, {.42f, .42f, .40f, 0},    {0x4e7f2a, 0x6b9434, 0x3f6d2c}},
	{"OOP",   "BBR",   200, 1,    {{.28f, .48f, .74f}, {.72f, .80f, .84f}}, {.42f, .42f, .40f, .8f},  {0x4e7f2a, 0x6b9434, 0x3f6d2c}},
	{"PPOPO", "BRRBP", 240, 1.4f, {{.28f, .48f, .74f}, {.72f, .80f, .84f}}, {.45f, .44f, .43f, 1.2f}, {0x44702c, 0x5b8432, 0x3a6034}},
	{"DDR",   "RRCDR", 90,  .9f,  {{.42f, .48f, .58f}, {.82f, .68f, .52f}}, {.58f, .40f, .27f, 0},    {0x7d7434, 0x8c7c30, 0x66652c}},
});
static const Kit COVE = {
	"AWAO",
	"BBRB",
	190,
	.5f,
	{{.40f, .42f, .52f}, {.98f, .70f, .44f}},
	{.42f, .38f, .32f, 0},
	{0x5d7a30, 0x74842c, 0x4a6a2c}
}; // Pirate cove
static const Kit CURSED = {
	"DDDS",
	"RRSR",
	170,
	1.1f,
	{{.16f, .15f, .20f}, {.42f, .39f, .42f}},
	{.33f, .30f, .32f, 0},
	{0x4a4438, 0x54483a, 0x3e3a34}
};
static const Kit CLOUDS = {
	"R",
	"R",
	0,
	.8f,
	{{.30f, .50f, .82f}, {.84f, .90f, .97f}},
	{.84f, .88f, .96f, 0},
	{0, 0, 0}
};
static const Kit PAINTED = {"R", "R", 0, 0, {}, {.42f, .42f, .40f, 0}, {}}; // Battlefield of a mod with its painted background

enum
{
	SPECIAL_CURSED = 2,
	SPECIAL_FOG = 4,
	SPECIAL_POOLS = 6,
	SPECIAL_FIERY = 7,
	SPECIAL_ROCKS = 8,
	SPECIAL_CLOUDS = 9
};
static constexpr int coveSiege = 10; ///< MapData::siege of the cove: 1 + town number

static const Kit & kitOf(const hd::MapData & m)
{
	if(!m.back.empty())
		return PAINTED;
	if(m.siege == coveSiege)
		return COVE;
	if(!m.siege)
		switch(m.special)
		{
			case SPECIAL_CLOUDS:
				return CLOUDS;
			case SPECIAL_CURSED:
			case SPECIAL_FOG:
				return CURSED;
			case SPECIAL_FIERY:
				return KITS[hd::T_LAVA];
			case SPECIAL_ROCKS:
				return KITS[hd::T_ROUGH];
			default:
				break;
		}
	return KITS[std::clamp(m.ground, 0, 11)];
}

static void makePlants(hd::MapData & m, int seed)
{
	using namespace hd;
	const Kit & k = kitOf(m);
	const hd::Land & land = m.land[0];
	int n = 0;
	const auto rnd = [&]
	{
		return hash(seed & 0xffff, ++n * 31 + 7);
	};

	const auto put = [&](std::string_view set, float x, float y, float size)
	{
		struct Sort
		{
			char c;
			int first;
			int n;
			float wide;
			float high;
			float size;
		};
		static const Sort SORTS[] = {
			{'O', M_OAK,     3, 84, 300, .95f},
			{'P', M_PINE,    3, 58, 360, .92f},
			{'D', M_DEAD,    2, 60, 250, .85f},
			{'W', M_WILLOW,  2, 84, 280, .95f},
			{'A', M_PALM,    2, 70, 280, .8f },
			{'B', M_BUSH,    2, 36, 40,  1.1f},
			{'R', M_ROCK,    3, 46, 40,  .8f },
			{'S', M_SPIKE,   2, 60, 210, 1.1f},
			{'C', M_CACTUS,  1, 30, 150, .8f },
			{'Y', M_CRYSTAL, 1, 24, 78,  .9f }
		};
		const int count = static_cast<int>(set.size());
		const char c = set[std::min(static_cast<int>(rnd() * count), count - 1)];
		const Sort * q = std::ranges::find(SORTS, c, &Sort::c);
		size *= q->size * (.75f + .5f * rnd());
		if(c == 'R' && set == k.tall)
			size *= 2.4f;
		if(c == 'S' && set == k.low)
			size *= .4f;
		const float wide = q->wide * size;
		const float high = q->high * size;
		if(x + wide > -26 && x - wide < PAINT_W + 26 && y > 30 - high * .1f) // Keep the field and the area south of it free
			return;
		if(y > 210 - high && x > -60 - (y - 210 + high) * .8f && x < PAINT_W + 60 + (y - 210 + high) * .8f) // Would block the view of the camera
			return;
		if(m.siege && x + wide > 470 && y > 60) // Area of the town
			return;
		for(const Plant & o : m.plants)
		{
			const float dx = o.x - m.ox - x;
			const float dy = (o.y - m.oy - y) * 1.3f;
			const float d = wide * .55f + (o.kind < M_BUSH && o.kind != M_ROCK ? 40 : 18) * o.size;
			if(dx * dx + dy * dy < d * d)
				return;
		}
		const float z = land_height(land, m.ox + x, m.oy + y);
		if(z > 300 || land.shore[static_cast<size_t>(m.oy + y) / 4 * land.sw + static_cast<size_t>(m.ox + x) / 4] > -4)
			return;
		const uint32_t col = k.leaf[std::min(static_cast<int>(rnd() * 3), 2)];
		Plant p = {m.ox + x, m.oy + y, z - 1, rnd() * 6.28f, 0, 0, 0, size, q->first + std::min(static_cast<int>(rnd() * q->n), q->n - 1)};
		const float l = c == 'P' ? .62f : 1.05f;
		const float a = .85f + .3f * rnd();
		p.r = (col >> 16 & 255) / 255.f * l * a;
		p.g = (col >> 8 & 255) / 255.f * l * (.92f + .16f * rnd());
		p.b = (col & 255) / 255.f * l * a;
		if(c == 'R' || c == 'S')
		{
			p.r = k.rock[0] * a;
			p.g = k.rock[1] * a;
			p.b = k.rock[2] * a;
		}
		if(c == 'C')
		{
			p.r = .33f * a;
			p.g = .47f * a;
			p.b = .20f * a;
		}
		m.plants.push_back(p);
	};

	if(!m.deck && m.special != SPECIAL_CLOUDS && m.back.empty())
	{
		for(int i = 0; i < 70; i++) // Edge of the forest
		{
			const float x = -330 + 1460 * rnd();
			put(k.tall, x, -40 - 150 * rnd(), 1.f);
		}
		for(int i = 0; i < 60; i++)
		{
			const float x = rnd() > .5f ? -90 - 260 * rnd() : PAINT_W + 90 + 260 * rnd();
			put(k.tall, x, -60 + 420 * rnd(), .9f);
		}
		for(int i = 0, t = 0; i < k.many * 3 && t < k.many; i++)
		{
			const float x = -1300 + 3400 * rnd();
			const float y = -60 - 1000 * rnd();
			if(noise(x / 210 + 40, y / 190 + 20) > .40f)
			{
				put(k.tall, x, y, 1.1f);
				t++;
			}
		}
		for(int i = 0; i < 130; i++)
		{
			const float x = -480 + 1760 * rnd();
			const float y = 34 - 220 * rnd() * rnd();
			put(k.low, x, y, 1);
		}
		for(int i = 0; i < 110; i++)
		{
			const float x = rnd() > .5f ? -36 - 420 * rnd() : PAINT_W + 36 + 420 * rnd();
			put(k.low, x, -60 + 700 * rnd(), .9f);
		}
	}

	// Torches and lamps, lit at night
	static const float LAND[][2] = {
		{-34, 46 },
        {190, 34 },
        {400, 28 },
        {610, 34 },
        {834, 46 },
        {-62, 300},
        {862, 300},
        {-84, 545},
        {884, 545},
        {215, 655},
        {585, 655}
	};
	static const float TOWN[][2] = {
		{-34, 46 },
        {190, 34 },
        {400, 28 },
        {-62, 300},
        {-84, 545},
        {215, 655},
        {476, 276},
        {476, 370},
        {716, 236},
        {716, 452},
        {900, 250}
	};
	static const float SHIP1[][3] = {
		{-140, -88, 38},
		{260,  -88, 38},
		{600,  -88, 38},
		{980,  -88, 38},
		{150,  0,   96},
		{690,  0,   96},
		{-70,  612, 19},
		{200,  612, 19},
		{600,  612, 19},
		{870,  612, 19},
		{-232, 330, 90},
		{1052, 330, 90}
	};
	static const float SHIP2[][3] = {
		{296, -170, 117},
		{496, -170, 117},
		{120, -54,  100},
		{690, -54,  100},
		{380, 330,  19 },
		{412, 330,  19 },
		{376, 545,  19 },
		{416, 545,  19 },
		{-60, 330,  40 },
		{860, 330,  40 },
		{-60, 60,   30 },
		{860, 60,   30 }
	};
	const auto lamp = [&](float x, float y, float z, int kind)
	{
		m.plants.push_back({m.ox + x, m.oy + y, z, kind == M_LAMP ? 0 : rnd() * 6.28f, .13f, .12f, .12f, 1, kind});
	};
	const auto torches = [&](const auto & places)
	{
		for(const auto & t : places)
		{
			const float y = m.back.empty() ? t[1] : std::max<float>(t[1], 62); // In front of the wall in the image of a mod
			lamp(t[0], y, land_height(land, m.ox + t[0], m.oy + y) - 1, M_TORCH);
		}
	};
	const auto lamps = [&](const auto & places)
	{
		for(const auto & t : places)
			lamp(t[0], t[1], t[2], M_LAMP);
	};
	if(m.deck == 1)
		lamps(SHIP1);
	else if(m.deck)
		lamps(SHIP2);
	else if(m.siege)
		torches(TOWN);
	else
		torches(LAND);
}

/// Height factor of the islands on the horizon, in ship battles
static float island(float x, float y)
{
	const float a = (x - 760) / 330;
	const float b = (y + 1010) / 95;
	const float c = (x + 420) / 190;
	const float d = (y + 1060) / 70;
	return std::exp(-a * a - b * b) + .7f * std::exp(-c * c - d * d);
}

/// Signed distance from the hull, negative: on board
static float aboard(int ships, float x, float y)
{
	if(ships == 1)
	{
		const float t = std::max({(x - 1000) / 420, (-x - 420) / 420, 0.f});
		const float w = 350 - 330 * std::min(t * t, 1.f);
		return std::max(std::abs(y - hd::SHIP_Y) - w, std::max(x - 1420, -x - 640));
	}
	const float l = hd::ship_gap(-1, y) - x;
	const float r = x - hd::ship_gap(1, y);
	return std::max(-std::max(l, r), std::max(-430 - y, y - 1000));
}

/// Fills the height map and the water map: flat on the field, hills around it
static void makeHills(hd::MapData & m, float amp, bool moat)
{
	using hd::PAINT_H;
	using hd::PAINT_W;

	hd::Land & l = m.land[0];
	l.w = m.w * 4 + 1;
	l.h = m.h * 4 + 1;
	l.z.resize(static_cast<size_t>(l.w) * l.h);
	l.sw = m.w * 8;
	l.sh = m.h * 8;
	l.shore.assign(static_cast<size_t>(l.sw) * l.sh, -100.f);

	const auto ridge = [](float x, float y)
	{
		float s = 0;
		float a = .55f;
		for(int k = 0; k < 4; k++, x = x * 2.03f + 11, y = y * 2.03f + 7, a *= .5f)
		{
			const float n = 1 - std::abs(2 * noise(x, y) - 1);
			s += a * n * n;
		}
		return s;
	};
	const auto out = [](float x, float y)
	{
		const float dx = std::max({-x, x - PAINT_W, 0.f});
		const float dy = std::max({40 - y, y - PAINT_H, 0.f});
		return std::sqrt(dx * dx + dy * dy);
	};

	for(int j = 0; j < l.h; j++)
		for(int i = 0; i < l.w; i++)
		{
			const float x = i * 8.f - m.ox;
			const float y = j * 8.f - m.oy;
			const float south = 1 - .85f * ramp(PAINT_H - 200, PAINT_H + 100, y);
			const float n = noise(i / 38.f + 5, j / 30.f) * .65f + noise(i / 14.f, j / 14.f + 9) * .35f;
			const float distant = std::max(ramp(0, 1, (-y - 430) / 760), .75f * south * ramp(0, 1, (std::max(-x, x - PAINT_W) - 520) / 640));
			float z = amp * south * ramp(30, 420, out(x, y)) * n * 95 + amp * distant * (70 + 640 * ridge(x / 520 + 3, y / 520 + 8));
			if(m.siege)
				z *= 1 - ramp(440, 520, x) * ramp(-20, 60, y);
			if(m.deck)
				z = aboard(m.deck, x, y) < -3 ? 0.f : std::max(-130.f, -130 + island(x, y) * (150 + 260 * ridge(x / 240 + 3, y / 240 + 8)));
			l.z[static_cast<size_t>(j) * l.w + i] = z;
		}

	if(m.deck || m.special == SPECIAL_POOLS || (m.ground == hd::T_SWAMP && m.special < 0 && m.back.empty()))
		for(int j = 0; j < l.sh; j++)
			for(int i = 0; i < l.sw; i++)
			{
				const float x = i * 4.f + 2 - m.ox;
				const float y = j * 4.f + 2 - m.oy;
				const float d = out(x, y);
				const float n = noise(i / 23.f + 3, j / 15.f) * .7f + noise(i / 7.f, j / 6.f) * .3f;
				l.shore[static_cast<size_t>(j) * l.sw + i] = m.deck                     ? std::min(aboard(m.deck, x, y) * 1.2f, 60 - 150 * island(x, y))
														   : m.special == SPECIAL_POOLS ? 34 - d * .16f + (n - .5f) * 36
														   : d < 20                     ? -20.f
																						: (n - .60f) * 90;
			}
	if(!m.deck)
		for(int j = 0; j < l.h; j++) // Lower the ground under water
			for(int i = 0; i < l.w; i++)
				if(const float w = l.shore[static_cast<size_t>(std::min(j * 2, l.sh - 1)) * l.sw + std::min(i * 2, l.sw - 1)]; w > -4)
				{
					float & z = l.z[static_cast<size_t>(j) * l.w + i];
					z = std::min(z, -w * .9f - 3);
				}

	if(!moat)
		return;
	const auto deep = [](float x, float y) // Depth profile of the moat: distance from the line along the moat hexes, with a passage at the gate
	{
		static const float P[8][2] = {
			{556, 86 },
            {520, 154},
            {454, 280},
            {452, 322},
            {454, 364},
            {520, 490},
            {542, 532},
            {580, 606}
		};
		float d = 1e9f;
		for(int i = 0; i < 7; i++)
		{
			const float ax = P[i][0];
			const float ay = P[i][1];
			const float bx = P[i + 1][0] - ax;
			const float by = P[i + 1][1] - ay;
			const float t = std::clamp(((x - ax) * bx + (y - ay) * by) / (bx * bx + by * by), 0.f, 1.f);
			d = std::min(d, std::hypot(x - ax - bx * t, y - ay - by * t));
		}
		return std::max(d, 34 - std::abs(y - 322) * 1.5f);
	};
	const bool wet = m.siege == 1; // Only the moat of the castle contains water
	for(int j = 0; j < l.h; j++)
		for(int i = 0; i < l.w; i++)
			l.z[static_cast<size_t>(j) * l.w + i] -= (wet ? 24.f : 12.f) * (1 - ramp(9, 27, deep(i * 8.f - m.ox, j * 8.f - m.oy)));
	if(wet)
		for(int j = 0; j < l.sh; j++)
			for(int i = 0; i < l.sw; i++)
			{
				float & s = l.shore[static_cast<size_t>(j) * l.sw + i];
				s = std::max(s, (17 - deep(i * 4.f + 2 - m.ox, j * 4.f + 2 - m.oy)) * 1.6f);
			}
}

/// Splits the image of a battlefield into the ground and the background painted above it
static void splitPainting(hd::MapData & m)
{
	using hd::PAINT_W;
	constexpr int parts = 16;
	constexpr int first = 62; // Range of rows where the ground can begin
	constexpr int last = 128;
	constexpr int span = 8;

	// Average colour of each row in 16 parts of its width
	std::array<std::array<std::array<float, 3>, parts>, last + span> colors = {};
	for(int y = first - span; y < last + span; y++)
		for(int x = 0; x < PAINT_W; x++)
			for(int i = 0; i < 3; i++)
				colors[y][x * parts / PAINT_W][i] += (m.paint[static_cast<size_t>(y) * PAINT_W + x] >> (8 * i) & 255) * static_cast<float>(parts) / PAINT_W;

	// The ground begins where the rows below differ most from those above, in most parts of the width; lower rows are preferred
	float most = 0;
	for(int y = first; y < last; y++)
	{
		std::array<float, parts> change = {};
		for(int k = 0; k < parts; k++)
			for(int i = 0; i < 3; i++)
			{
				float sum = 0;
				for(int j = 0; j < span; j++)
					sum += colors[y + j][k][i] - colors[y - 1 - j][k][i];
				change[k] += std::abs(sum);
			}
		std::sort(change.begin(), change.end());
		const float value = std::accumulate(change.begin() + parts / 4, change.end() - parts / 4, 0.f) * (1 + std::min(y - 56, 48) / 32.f);
		if(value > most)
		{
			most = value;
			m.top = y;
		}
	}

	// More sky or ceiling: the highest row continues and blends into a single colour
	constexpr int added = 330;
	m.back.resize(static_cast<size_t>(PAINT_W) * (added + m.top));
	std::copy_n(m.paint.begin(), static_cast<size_t>(PAINT_W) * m.top, m.back.begin() + static_cast<size_t>(PAINT_W) * added);
	for(int y = added - 1; y >= 0; y--)
		for(int x = 0; x < PAINT_W; x++)
		{
			const uint32_t * below = &m.back[static_cast<size_t>(y + 1) * PAINT_W];
			const int reach = 2 + (added - y) / 3;
			const uint32_t a = below[std::max(x - reach, 0)];
			const uint32_t b = below[std::min(x + reach, PAINT_W - 1)];
			uint32_t mixed = 0xff000000u;
			for(int s = 0; s < 24; s += 8)
				mixed |= ((a >> s & 255) + (b >> s & 255) + 2 * (below[x] >> s & 255) + 2) / 4 << s;
			m.back[static_cast<size_t>(y) * PAINT_W + x] = mixed;
		}
}

/// Key without the mod scope
static std::string shortName(const std::string & key)
{
	return key.substr(key.find(':') + 1);
}

static int townKind(const CGTownInstance & town)
{
	static const std::map<std::string, int> known = {
		{"castle",     0 },
		{"rampart",    1 },
		{"tower",      2 },
		{"inferno",    3 },
		{"necropolis", 4 },
		{"dungeon",    5 },
		{"stronghold", 6 },
		{"fortress",   7 },
		{"conflux",    8 },
		{"cove",       9 },
		{"factory",    10},
		{"bulwark",    11}
	};
	const std::string key = town.getFaction()->getJsonKey();
	if(const auto it = known.find(shortName(key)); it != known.end())
		return it->second;
	logOnce("Unknown town " + key + ", using the walls of Castle");
	return 0;
}

static Point hexMiddle(const BattleHex & hex)
{
	return Point(hex.getX() * 44 + (hex.getY() % 2 ? 0 : 22) + 36, hex.getY() * 42 + 112);
}

// Contents of the scene

struct BattleGatherer
{
	BattleInterface & battle;
	BattleScene & scene;
	hd::World & w;
	std::vector<hd::Spr> flats;
	std::vector<hd::Spr> stands;
	std::vector<hd::Spr> marks;

	static std::shared_ptr<const hd::MapData> makeArena(const BattleInterface & battle)
	{
		using hd::PAINT_H;
		using hd::PAINT_W;
		static uint32_t id = 0x80000000;
		static const std::map<std::string, int> specials = {
			{"sand_shore",    0             },
			{"magic_plains",  1             },
			{"cursed_ground", SPECIAL_CURSED},
			{"holy_ground",   3             },
			{"evil_fog",      SPECIAL_FOG   },
			{"clover_field",  5             },
			{"lucid_pools",   SPECIAL_POOLS },
			{"fiery_fields",  SPECIAL_FIERY },
			{"rocklands",     SPECIAL_ROCKS },
			{"magic_clouds",  SPECIAL_CLOUDS}
		};

		const BattleSiegeController * siege = battle.siegeController.get();
		const BattleField field = battle.getBattle()->battleGetBattlefieldType();
		const std::string name = field == BattleField::NONE ? "" : shortName(field.getInfo()->getJsonKey());
		const TerrainType * terrain = battle.getBattle()->battleTerrainType().toEntity(LIBRARY);

		auto m = std::make_shared<hd::MapData>();
		m->id = ++id;
		m->w = 112;
		m->h = 112;
		m->ox = OX;
		m->oy = OY;
		m->cell.resize(static_cast<size_t>(m->w) * m->h * 4);
		m->ground = terrain ? landKind(*terrain) : hd::T_GRASS;
		m->siege = siege ? 1 + townKind(*siege->getSiegedTown()) : 0;
		m->deck = 0;
		if(!siege && name == "ship")
			m->deck = 1;
		else if(!siege && name == "ship_to_ship")
			m->deck = 2;
		if(m->deck)
			m->ground = hd::T_WATER;
		else if(m->ground == hd::T_WATER || m->ground == hd::T_ROCK)
			m->ground = hd::T_SAND;
		if(const auto it = specials.find(name); it != specials.end() && !siege)
			m->special = it->second;

		// Battlefield background, including the absolute obstacles
		m->paint.assign(static_cast<size_t>(PAINT_W) * PAINT_H, 0xff000000u);
		const auto paint = [&](const ImagePath & path, const Point & at, bool whole)
		{
			Frame f;
			if(!readFrame(ImageLocator(path, whole ? EImageBlitMode::OPAQUE : EImageBlitMode::COLORKEY), f))
			{
				logOnce("Missing image " + path.getName());
				return;
			}
			const float sx = whole ? f.full.x / static_cast<float>(PAINT_W) : 1.f;
			const float sy = whole ? f.full.y / static_cast<float>(PAINT_H) : 1.f;
			for(int y = std::max(at.y, 0); y < PAINT_H; y++)
				for(int x = std::max(at.x, 0); x < PAINT_W; x++)
				{
					const int X = static_cast<int>((x - at.x + .5f) * sx) - f.rect.x;
					const int Y = static_cast<int>((y - at.y + .5f) * sy) - f.rect.y;
					if(X < 0 || Y < 0 || X >= f.rect.w || Y >= f.rect.h)
						continue;
					const size_t i = static_cast<size_t>(Y) * f.rect.w + X;
					uint32_t & to = m->paint[static_cast<size_t>(y) * PAINT_W + x];
					if(whole)
					{
						to = f.color[i] | 0xff000000u;
						continue;
					}
					const uint32_t c = softPixel(f, i);
					const uint32_t rest = 255 - (c >> 24);
					uint32_t mixed = 0xff000000u;
					for(int s = 0; s < 24; s += 8)
						mixed |= std::min((c >> s & 255) + (to >> s & 255) * rest / 255, 255u) << s;
					to = mixed;
				}
		};
		if(siege)
			paint(siege->getBattleBackgroundName(), Point(), true);
		else if(field != BattleField::NONE)
			paint(field.getInfo()->graphics, Point(), true);
		for(const auto & o : battle.getBattle()->battleGetAllObstacles())
			if(o->obstacleType == CObstacleInstance::ABSOLUTE_OBSTACLE)
				paint(o->getAnimation().toType<EResType::IMAGE>(), Point(o->getInfo().width, o->getInfo().height), false);

		// The original battlefields are called CmBk.. Those of HotA continue the terrain of the map, like the original ones
		const std::string picture = field == BattleField::NONE ? "" : field.getInfo()->graphics.getName();
		if(hd::cfg.mod_fields && !siege && !m->deck && !picture.empty() && !boost::algorithm::istarts_with(picture.substr(picture.rfind('/') + 1), "cmbk")
		   && !boost::algorithm::istarts_with(field.getInfo()->getJsonKey(), "hota"))
		{
			splitPainting(*m);
			m->special = -1;
		}

		const Kit & kit = kitOf(*m);
		memcpy(m->sky, kit.sky, sizeof m->sky);
		memcpy(m->rock, kit.rock, sizeof m->rock);
		if(!m->back.empty())
			for(auto & color : m->sky)
				for(int i = 0; i < 3; i++)
					color[i] = (m->back[PAINT_W / 2] >> (8 * i) & 255) / 255.f;
		std::array<uint64_t, 3> sum = {};
		for(size_t i = static_cast<size_t>(PAINT_W) * 131; i < m->paint.size(); i++)
			for(int s = 0; s < 3; s++)
				sum[s] += m->paint[i] >> (8 * s) & 255;
		m->avg = 0xff000000u;
		for(int s = 0; s < 3; s++)
			m->avg |= static_cast<uint32_t>(sum[s] / ((PAINT_H - 131) * PAINT_W)) << (8 * s);

		makeHills(*m, kit.hills, siege && siege->getWallPieceExistence(EWallVisual::MOAT));
		makePlants(*m, static_cast<int>(hd::now() * 1000));
		if(m->deck)
			m->land[0].floor = 0;
		logGlobal->info(
			"3D graphics: battlefield %s: ground %d, special %d, siege %d, deck %d, %d things around",
			name,
			m->ground,
			m->special,
			m->siege,
			m->deck,
			static_cast<int>(m->plants.size())
		);
		return m;
	}

	/// True if the share of glowing pixels exceeds the threshold; such sprites glow and light their surroundings
	static bool madeOfFire(const Cut & c, float share)
	{
		return c.img.emit > c.img.w * c.img.h * share;
	}

	/// at: position of the whole image on the field; wide: its width; foot: row on the ground; ax: x of its anchor point
	hd::Spr * put(const Cut & c, const Point & at, int wide, bool mirrored, int foot, float ax, int fx, uint32_t uid, bool turns)
	{
		if(!c.img.w || c.shape < 0)
			return nullptr;
		hd::Spr s = {};
		s.x = OX + at.x + (mirrored ? wide - c.x - c.img.w : c.x);
		s.y = OY + at.y + c.y + c.img.h + c.below;
		s.u = c.img.u;
		s.v = c.img.v;
		s.w = c.img.w;
		s.h = c.img.h;
		s.oy = static_cast<int16_t>(c.below);
		s.layer = c.img.layer;
		s.fx = static_cast<uint8_t>(fx | (mirrored ? 128 : 0));
		s.shape = static_cast<uint16_t>(hd::shape_slot(c.shape));
		s.uid = uid;
		s.ex = c.img.ex - c.img.ox;
		s.ey = c.img.ey - c.img.oy + c.below;
		s.emit = c.img.emit;
		s.glow = c.img.glow;
		s.ax = OX + ax;
		s.ay = OY + at.y + foot;
		s.scale = 1;
		s.turn = turns;
		auto & list = fx & hd::FX_FLAT ? flats : stands;
		list.push_back(s);
		return &list.back();
	}

	/// tower: x, y and height of the tower it stands on, or null
	void creature(const CStack & stack, const float * tower)
	{
		BattleStacksController & all = *battle.stacksController;
		const auto it = all.stackAnimation.find(stack.unitId());
		if(it == all.stackAnimation.end())
			return;
		const CreatureAnimation & a = *it->second;
		const bool right = all.facingRight(&stack);
		const CAnimation & pictures = right ? *a.forward : *a.reverse;
		const auto group = static_cast<size_t>(a.type);
		const auto frame = static_cast<size_t>(std::max(a.currentFrame, 0.f));
		if(frame >= pictures.size(group))
			return;

		ColorRGBA tint = Colors::TRANSPARENCY;
		int alpha = 255;
		for(const auto & filter : all.stackFilterEffects)
			if(filter.target == &stack)
			{
				tint = filter.effectColor;
				alpha = filter.transparency * alpha / 255;
			}
		if(alpha < 4)
			return;

		const bool lies = a.isDead();
		const int foot = feet(*a.forward);
		// Taken from the HOLDING frame, so the result is the same for all animations
		const auto calm = static_cast<size_t>(ECreatureAnimType::HOLDING);
		const bool fiery = !lies && a.forward->size(calm)
						&& madeOfFire(
							cut(a.forward->getImageLocator(0, calm), STAND, foot), .3f
							// Share of glowing pixels: 0.1 to 0.2 for gremlins, cyclopes and thunderbirds, 0.37 for the fire elemental
						);
		const ImageLocator locator = pictures.getImageLocator(frame, group);
		const Cut & c = cut(locator, lies ? FLAT : STAND, lies ? 0 : foot);
		hd::Spr * s =
			put(c,
				a.pos.topLeft(),
				c.full.x,
				locator.verticalFlip,
				foot,
				a.pos.x + (right ? 196.f : 254.f),
				lies    ? hd::FX_FLAT
				: fiery ? hd::FX_GLOW
						: 0,
				creatureUid + stack.unitId() * 8,
				!lies);
		if(!s)
			return;
		if(!lies && pictures.size(group) > 1)
		{
			s->anim = 1 + (static_cast<uint32_t>(stack.creatureIndex()) << 8 | static_cast<uint32_t>(group));
			s->frame = static_cast<uint16_t>(frame);
			s->frames = static_cast<uint16_t>(pictures.size(group));
		}
		s->fade = static_cast<uint8_t>(255 - alpha);
		s->tint = tint.r | tint.g << 8 | tint.b << 16 | static_cast<uint32_t>(tint.a) << 24;
		if(a.isIdle() && a.border.a)
			s->line = a.border.b > 128 ? 0xffffe080 : 0xff40e8ff; // ABGR: light blue under the mouse, yellow on its turn
		if(tower)
		{
			const float dx = OX + tower[0] - s->ax;
			const float dy = OY + tower[1] - s->ay;
			s->x += dx;
			s->ax += dx;
			s->y += dy;
			s->ay += dy;
			s->turn = 1 + tower[2];
		}
	}

	// Same condition as in BattleStacksController
	bool ghost(const CStack & stack) const
	{
		const auto it = battle.stacksController->stackAnimation.find(stack.unitId());
		return it == battle.stacksController->stackAnimation.end()
			|| (stack.isGhost() && (it->second->getType() == ECreatureAnimType::DEAD || it->second->getType() == ECreatureAnimType::HOLDING));
	}

	void creatures()
	{
		for(const CStack * stack : battle.getBattle()->battleGetAllStacks(false))
			if(!ghost(*stack))
				creature(*stack, nullptr);
		for(const uint32_t id : battle.stacksController->fadingStacks)
			if(const CStack * stack = battle.getBattle()->battleGetStackByID(id, false); stack && stack->isGhost())
				creature(*stack, nullptr);
	}

	void hero(const BattleHero & h)
	{
		const Point middle = h.pos.center() - battle.fieldController->pos.topLeft();
		const PlayerColor owner = h.hero->tempOwner;
		const auto part = [&](const CAnimation & a, size_t group, float at, const Point & moved, int number)
		{
			const auto frame = static_cast<size_t>(std::max(at, 0.f));
			if(frame >= a.size(group))
				return;
			const ImageLocator l = a.getImageLocator(frame, group);
			const Point full = fullSize(l);
			const Point topLeft = middle - full / 2 + moved;
			const int foot = 127 - topLeft.y;
			if(hd::Spr * s =
				   put(cut(l, STAND, foot, number ? owner : PlayerColor::CANNOT_DETERMINE),
					   topLeft,
					   full.x,
					   l.verticalFlip,
					   foot,
					   h.defender ? 768.f : 32.f,
					   0,
					   0x32000 + h.defender * 16 + number,
					   true))
				s->type = number ? 0 : 1;
		};
		part(*h.flagAnimation, 0, h.flagCurrentFrame, Point(h.defender ? -4 : 4, -41), 1);
		part(*h.animation, static_cast<size_t>(h.phase), h.currentFrame, Point(), 0);
	}

	void obstacles()
	{
		BattleObstacleController & all = *battle.obstacleController;
		const auto tick = static_cast<size_t>(all.timePassed * AnimationControls::getObstaclesSpeed());
		for(const auto & o : battle.getBattle()->battleGetAllObstacles())
		{
			const auto it = all.obstacleAnimations.find(o->uniqueID);
			if(o->obstacleType == CObstacleInstance::ABSOLUTE_OBSTACLE || o->obstacleType == CObstacleInstance::MOAT || it == all.obstacleAnimations.end()
			   || !it->second->size(0))
				continue;
			const ImageLocator l = it->second->getImageLocator(tick % it->second->size(0), 0);
			const Point full = fullSize(l);
			const Point at = battle.fieldController->hexPositionLocal(o->pos).bottomLeft() - Point(0, o->getAnimationYOffset(full.y));
			const uint32_t uid = 0x20000000 + o->uniqueID * 4;
			const hd::Spr * s;
			if(o->obstacleType == CObstacleInstance::USUAL)
			{
				const bool lies = !o->getInfo().isForegroundObstacle;
				const Cut & c = cut(l, lies ? FLAT : THING, 0);
				s =
					put(c,
						at,
						full.x,
						l.verticalFlip,
						c.y + c.img.h - (lies ? 0 : 9),
						at.x + c.x + c.img.w / 2.f,
						lies                 ? hd::FX_FLAT
						: madeOfFire(c, .1f) ? hd::FX_GLOW
											 : 0,
						uid,
						!lies && c.img.w < 140);
			}
			else // Created by a spell
			{
				const int foot = hexMiddle(o->pos).y + 8 - at.y;
				const bool lies = full.y <= 50;
				const Cut & c = cut(l, lies ? FLAT : SOFT, foot);
				// Only mostly red glow counts as fire: additive glow would wash out the ground under a force field
				const bool fire = (c.img.glow & 255) > (c.img.glow >> 16 & 255);
				s =
					put(c,
						at,
						full.x,
						l.verticalFlip,
						foot,
						at.x + full.x / 2.f,
						lies   ? hd::FX_FLAT
						: fire ? hd::FX_SOFT | hd::FX_GLOW
							   : hd::FX_SOFT,
						uid,
						!lies);
			}
			if(s)
				scene.obstacles[o->uniqueID] = *s;
		}
		for(const auto & fading : all.fadingObstacles)
			if(const auto it = scene.obstacles.find(fading.id); it != scene.obstacles.end())
			{
				hd::Spr s = it->second;
				s.fade = static_cast<uint8_t>(fading.started ? std::min(fading.elapsed * 255 / 500, 254u) : 0);
				(s.fx & hd::FX_FLAT ? flats : stands).push_back(s);
			}
	}

	void effects()
	{
		for(const BattleEffect & e : battle.effectsController->battleEffects)
		{
			const auto group = static_cast<size_t>(e.type);
			if(!e.animation || !e.animation->size(group))
				continue;
			const ImageLocator l = e.animation->getImageLocator(static_cast<size_t>(std::max(e.currentFrame, 0.f)) % e.animation->size(group), group);
			const Point full = fullSize(l);
			const int foot = (e.tile.isValid() ? hexMiddle(e.tile).y + 8 : std::min(e.pos.y + full.y - 10, hd::PAINT_H)) - e.pos.y;
			if(hd::Spr * s = put(
				   cut(l, SOFT, foot), e.pos, full.x, l.verticalFlip, foot, e.pos.x + full.x / 2.f, hd::FX_SOFT | hd::FX_GLOW, 0x10000000 + e.effectID * 4, true
			   ))
				s->fade = static_cast<uint8_t>(255 * (1 - std::clamp(e.transparencyFactor, 0.f, 1.f)));
		}
	}

	void missiles()
	{
		uint32_t uid = 0x34000;
		for(const auto & p : battle.projectilesController->projectiles)
		{
			uid += 4;
			if(!p->playing)
				continue;
			const float x = vstd::lerp(p->from.x, p->dest.x, p->progress);
			if(const auto * ray = dynamic_cast<const ProjectileRay *>(p.get()))
			{
				beam(*ray, uid);
				continue;
			}
			// Ground line under the projectile: interpolated from the feet of the shooter to the target
			float under = p->from.y + 60;
			if(const auto it = battle.stacksController->stackAnimation.find(p->shooterID); it != battle.stacksController->stackAnimation.end())
				under = it->second->pos.y + feet(*it->second->forward);
			under += (p->dest.y + 38 - under) * std::clamp(p->progress, 0.f, 1.f);

			const CAnimation * a = nullptr;
			size_t frame = 0;
			size_t group = 0;
			Point at;
			if(const auto * stone = dynamic_cast<const ProjectileCatapult *>(p.get()))
			{
				a = stone->animation.get();
				if(!a || !a->size(0))
					continue;
				frame = (static_cast<size_t>(std::max(stone->frameProgress, 0.f)) + 1) % a->size(0);
				at = Point(
					x, vstd::lerp(p->from.y, p->dest.y, p->progress) + .005f * (x - p->from.x) * (x - p->dest.x)
					// Same curve as calculateCatapultParabolaY
				);
			}
			else if(const auto * arrow = dynamic_cast<const ProjectileMissile *>(p.get()))
			{
				a = arrow->animation.get();
				group = arrow->reverse;
				frame = std::max(arrow->frameNum, 0);
				if(!a || frame >= a->size(group))
					continue;
				at = Point(x, vstd::lerp(p->from.y, p->dest.y, p->progress)) - fullSize(a->getImageLocator(frame, group)) / 2;
			}
			else
				continue;
			const ImageLocator l = a->getImageLocator(frame, group);
			const Point full = fullSize(l);
			const int foot = static_cast<int>(under) - at.y;
			put(cut(l, SOFT, std::max(foot, full.y)), at, full.x, l.verticalFlip, std::max(foot, full.y), at.x + full.x / 2.f, hd::FX_SOFT, uid, true);
		}
	}

	/// Ray attack of a caster: its lines are rasterized into an image
	void beam(const ProjectileRay & r, uint32_t uid)
	{
		// Each step is a separate image in the atlas
		constexpr int steps = 8;
		const int step = std::clamp(static_cast<int>(std::ceil(r.progress * steps)), 1, steps);
		std::vector<Point> way = r.path;
		if(way.size() < 2)
			way = {r.from, r.from + (r.dest - r.from) * step / steps};
		else
		{
			const int hops = std::max(r.hopCount, 1);
			const size_t each = (way.size() - 1) / hops;
			way.resize(std::min(way.size(), each * std::min(hops, static_cast<int>(r.progress * hops) + 1) + 1));
		}
		const int lines = static_cast<int>(r.rayConfig.size());
		Rect box(way[0], Point(1, 1));
		for(const Point & p : way)
			box = box.include(Rect(p, Point(1, 1)));
		box = box.resize(lines / 2 + 2);
		if(!lines || box.w > 1024 || box.h > 1024)
			return;

		const int foot = std::min(box.h + 12, hd::PAINT_H - box.y);
		std::string name = "ray " + std::to_string(r.rayConfig[0].start.r << 16 | r.rayConfig[0].start.g << 8 | r.rayConfig[0].start.b);
		for(const Point & p : way)
			name += ' ' + std::to_string(p.x) + ',' + std::to_string(p.y);
		const Cut c =
			cut({name, static_cast<int>(way.size()), 0, SOFT, foot, 0},
				SOFT,
				foot,
				[&](Frame & f)
				{
					f.full = box.dimensions();
					f.rect = Rect(Point(), f.full);
					f.color.assign(static_cast<size_t>(box.w) * box.h, 0);
					for(size_t i = 1; i < way.size(); i++)
					{
						const Point d = way[i] - way[i - 1];
						const bool across = std::abs(d.x) > std::abs(d.y);
						const int n = std::max({std::abs(d.x), std::abs(d.y), 1});
						for(int k = 0; k <= n; k++)
							for(int l = 0; l < lines; l++)
							{
								const Point p = way[i - 1] - box.topLeft() + d * k / n + (across ? Point(0, l - lines / 2) : Point(l - lines / 2, 0));
								const ColorRGBA & a = r.rayConfig[l].start;
								const ColorRGBA & b = r.rayConfig[l].end;
								const auto mix = [&](int from, int to)
								{
									return static_cast<uint32_t>(from + (to - from) * k / n);
								};
								if(p.x >= 0 && p.y >= 0 && p.x < box.w && p.y < box.h)
									f.color[static_cast<size_t>(p.y) * box.w + p.x] =
										mix(a.r, b.r) | mix(a.g, b.g) << 8 | mix(a.b, b.b) << 16 | mix(a.a, b.a) << 24;
							}
					}
					return true;
				});
		put(c, box.topLeft(), box.w, false, foot, box.center().x, hd::FX_SOFT | hd::FX_GLOW, uid, true);
	}

	void siege(hd::Siege & to)
	{
		static const float TOWERS[3][3] = {
			{862 - 56, 330, 176},
            {640,      566, 118},
            {600,      108, 118}  // x, y, height of the towers of the 3D walls (nature.cpp)
		};
		static constexpr std::array battlements = {EWallVisual::KEEP_BATTLEMENT, EWallVisual::BOTTOM_BATTLEMENT, EWallVisual::UPPER_BATTLEMENT};
		static constexpr std::array<std::pair<EWallPart, int>, 7> parts = {
			{{EWallPart::KEEP, 14},
			 {EWallPart::BOTTOM_TOWER, 13},
			 {EWallPart::BOTTOM_WALL, 12},
			 {EWallPart::BELOW_GATE, 10},
			 {EWallPart::OVER_GATE, 8},
			 {EWallPart::UPPER_WALL, 6},
			 {EWallPart::UPPER_TOWER, 5}}
		};

		const BattleSiegeController & all = *battle.siegeController;
		to.town = w.map->siege - 1;
		to.flag = flagOf(all.town->getOwner());
		to.part.fill(2);
		for(const auto & [part, number] : parts)
		{
			const EWallState state = battle.getBattle()->battleGetWallState(part);
			if(state == EWallState::DESTROYED)
				to.part[number] = 0;
			else if(state == EWallState::DAMAGED)
				to.part[number] = 1;
		}
		const EGateState gate = battle.getBattle()->battleGetGateState();
		if(gate == EGateState::DESTROYED)
			to.gate = 0;
		else if(gate == EGateState::OPENED)
			to.gate = 1;
		else
			to.gate = all.wallPieceImages[EWallVisual::GATE] ? 2 : 3;

		for(size_t i = 0; i < battlements.size(); i++)
			if(all.getWallPieceExistence(battlements[i]))
				for(const CStack * stack : battle.getBattle()->battleGetAllStacks(true))
					if(stack->initialPosition == all.getTurretBattleHex(battlements[i]))
						creature(*stack, TOWERS[i]);
	}

	static uint32_t flagOf(const PlayerColor & player)
	{
		static constexpr std::array<uint32_t, 9> colors = {0xd02020, 0x2050d8, 0xb89060, 0x20a030, 0xe88020, 0x9030b0, 0x20a0a8, 0xe080a0, 0x909090};
		return colors[player.isValidPlayer() ? player.getNum() : 8];
	}

	void hexes(hd::Battle & to)
	{
		BattleFieldController & field = *battle.fieldController;
		const bool turn = battle.stacksController->getActiveStack() != nullptr;
		if(turn && field.backgroundNeedsRebuild)
		{
			field.backgroundNeedsRebuild = false;
			const BattleHexArray shaded = field.getShadedHexes();
			for(int i = 0; i < GameConstants::BFIELD_SIZE; i++)
				scene.reach[i] = shaded.contains(i);
		}
		to.grid = settings["battle"]["cellBorders"].Bool();
		for(int i = 0; i < GameConstants::BFIELD_SIZE; i++)
			to.hex[i] = turn && scene.reach[i];

		const BattleHex hovered = field.getHoveredHex();
		const CStack * stack = field.getHoveredStack();
		if(!stack && hovered == BattleHex::INVALID)
			return;
		const bool enemy = stack && battle.getBattle()->battleGetOwner(stack) != battle.curInt->playerID;
		for(const BattleHex & hex : field.getMovementRangeForHoveredStack())
			if(hex.isValid())
				to.hex[hex.toInt()] |= enemy ? 12 : 4;
		const BattleHexArray target = field.getHighlightedHexesForMovementTarget();
		for(const BattleHex & hex : target)
			if(hex.isValid())
				to.hex[hex.toInt()] |= 2;
		if(target.empty() && settings["battle"]["mouseShadow"].Bool() && hovered.isAvailable())
			to.hex[hovered.toInt()] |= 2;
		if(stack && stack->isShooter())
		{
			range(stack->getPosition(), stack->getRangedFullDamageDistance(), *field.rangedFullDamageLimitImages);
			range(stack->getPosition(), stack->getShootingRangeDistance(), *field.shootingRangeLimitImages);
		}
	}

	void range(const BattleHex & from, uint8_t distance, const CAnimation & pictures)
	{
		const BattleFieldController & field = *battle.fieldController;
		const BattleHexArray inside = field.getRangeHexes(from, distance);
		const BattleHexArray limit = field.getRangeLimitHexes(from, inside, distance);
		const auto sides = field.getOutsideNeighbourDirectionsForLimitHexes(inside, limit);
		for(size_t i = 0; i < sides.size() && i < limit.size(); i++)
		{
			const size_t frame = BattleFieldController::rangeLimitFrame(sides[i]);
			if(frame >= pictures.size(0))
				continue;
			const ImageLocator l = pictures.getImageLocator(frame, 0);
			const Cut & c = cut(l, SOFT, -100);
			const size_t before = stands.size();
			if(hd::Spr * s = put(c, field.hexPositionLocal(limit[i]).topLeft(), c.full.x, l.verticalFlip, 0, 0, 0, 0, false))
			{
				s->fx |= hd::FX_FLAT | hd::FX_PATH;
				s->shape = 0xffff;
				marks.push_back(*s);
				stands.resize(before);
			}
		}
	}

	/// The painted background of a mod's battlefield behind the field, continued to both sides by mirroring. Its ends blend into the sky
	void background()
	{
		using hd::PAINT_W;
		const std::vector<uint32_t> & back = w.map->back;
		if(back.empty())
			return;
		constexpr float scale = 2;
		constexpr float width = PAINT_W * scale - 2;
		const int height = static_cast<int>(back.size() / PAINT_W);
		for(int i = -2; i <= 2; i++)
		{
			const int end = i / 2;
			const Cut c = cut(
				CutKey("background", static_cast<int>(w.map->id), end, SOFT, height, 0),
				SOFT,
				height,
				[&](Frame & f)
				{
					f.full = Point(PAINT_W, height);
					f.rect = Rect(Point(), f.full);
					f.color = back;
					const uint32_t sky = back[PAINT_W / 2];
					for(size_t k = 0; end && k < f.color.size(); k++)
					{
						const int x = static_cast<int>(k % PAINT_W);
						const int part = (end < 0 ? PAINT_W - x : x) * 256 / PAINT_W;
						uint32_t mixed = 0xff000000u;
						for(int s = 0; s < 24; s += 8)
							mixed |= ((back[k] >> s & 255) * (256 - part) + (sky >> s & 255) * part) / 256 << s;
						f.color[k] = mixed;
					}
					return true;
				}
			);
			const Point at(static_cast<int>(i * width), 24 - height);
			if(hd::Spr * s = put(c, at, PAINT_W, i % 2, height, i * width + PAINT_W / 2.f, hd::FX_PATH, 0x35000 + (i + 2) * 8, false))
			{
				s->scale = scale;
				s->emit = 0;
			}
		}
	}

	void all()
	{
		auto b = std::make_shared<hd::Battle>();
		background();
		obstacles();
		creatures();
		if(battle.siegeController)
			siege(b->siege);
		if(battle.attackingHero)
			hero(*battle.attackingHero);
		if(battle.defendingHero)
			hero(*battle.defendingHero);
		effects();
		missiles();
		hexes(*b);
		if(w.map->deck)
		{
			b->siege.ship = w.map->deck;
			b->siege.flag = flagOf(battle.defendingHeroInstance ? battle.defendingHeroInstance->getOwner() : PlayerColor::NEUTRAL);
		}
		w.battle = b;
		w.flats = static_cast<int>(flats.size());
		w.stands = static_cast<int>(stands.size());
		w.spr = std::move(flats);
		w.spr.insert(w.spr.end(), stands.begin(), stands.end());
		w.spr.insert(w.spr.end(), marks.begin(), marks.end());
	}

	static std::shared_ptr<const hd::World> gather(BattleInterface & battle, BattleScene & scene)
	{
		auto w = std::make_shared<hd::World>();
		const Point size = ENGINE->screenDimensions();
		const Point shake = battle.fieldController->shakeOffset;
		w->no = hd::scene_no();
		w->t = hd::now();
		w->map = scene.arena;
		w->rw = size.x;
		w->rh = size.y;
		w->cx = OX + hd::PAINT_W / 2.f - shake.x;
		w->cy = OY + 330.f - shake.y;
		w->wn = scene.arena->w;
		w->wm = scene.arena->h;
		w->fog.assign(static_cast<size_t>(w->wn) * w->wm, 0);
		w->day = battle.curInt->cb->getCalendar().getDayOfWeek();
		BattleGatherer{battle, scene, *w, {}, {}, {}}.all();
		return w;
	}

	/// Draws the stack amount boxes over the 3D rendering
	static void labels(BattleInterface & battle, Canvas & canvas)
	{
		for(const CStack * stack : battle.getBattle()->battleGetAllStacks(false))
			if(battle.stacksController->stackAnimation.count(stack->unitId()) && battle.stacksController->stackNeedsAmountBox(stack))
				battle.stacksController->showStackAmountBox(canvas, stack);
	}
};

bool drawBattle(BattleInterface & battle, std::shared_ptr<BattleScene> & scene, const std::function<void(Canvas &)> & over)
{
	if(!battles())
		return false;
	try
	{
		if(!scene)
			scene = std::make_shared<BattleScene>();
		if(!scene->arena)
			scene->arena = BattleGatherer::makeArena(battle);

		static double last;
		const double now = hd::now();
		const float step = 1 - std::exp(-4.5f * static_cast<float>(std::clamp(now - last, 0., .1)));
		last = now;
		for(float hd::BattleCam::* part : {&hd::BattleCam::yaw, &hd::BattleCam::pitch, &hd::BattleCam::zoom, &hd::BattleCam::x, &hd::BattleCam::y})
			hd::g_bcam.*part += (hd::g_bcam_to.*part - hd::g_bcam.*part) * step;

		const int atlas = hd::g_atlas_gen;
		scene->shown = BattleGatherer::gather(battle, *scene);
		if(atlas != hd::g_atlas_gen) // The atlas was full and has been reset, which invalidated earlier sprites: gather again
			scene->shown = BattleGatherer::gather(battle, *scene);
		if(draw(GpuRenderLayer::BATTLE, *scene->shown, Rect(Point(), ENGINE->screenDimensions())))
		{
			current = scene;
			Canvas canvas = ENGINE->screenHandler().getCanvasOver(GpuRenderLayer::BATTLE);
			BattleGatherer::labels(battle, canvas);
			over(canvas);
			return true;
		}
	}
	catch(const std::exception & e)
	{
		logOnce(std::string("Failed to draw the battle: ") + e.what());
	}
	broken = true;
	return false;
}

// Mouse input

static std::shared_ptr<const hd::World> onScreen()
{
	const auto scene = current.lock();
	return battles() && scene ? scene->shown : nullptr;
}

std::optional<Point> battlePlace(const Point & onField)
{
	const auto w = onScreen();
	float u;
	float v;
	float distance;
	if(!w)
		return std::nullopt;
	if(!hd::camera_project(hd::battle_camera(*w), OX + onField.x, OY + onField.y, 0, u, v, distance))
		return Point(-1000, -1000); // Behind the camera
	return Point(std::lround(u * w->rw), std::lround(v * w->rh));
}

/// Returns a point on the click area of the hero under the cursor, or nothing. With the setting battle_aim also a point on the hex of
/// the creature under the cursor: with the low camera a body covers three rows of hexes, so the body counts as the creature, and its
/// left, right, top and bottom map to the same side of the hex (attack direction)
static std::optional<Point>
bodyAt(const hd::World & w, const hd::Camera & camera, float u, float v, const Point & ground, const BattleInterface & battle, bool active)
{
	std::optional<Point> result;
	float best = 1e9f;
	for(const hd::Spr & s : w.spr)
	{
		const CStack * stack = s.uid >= creatureUid && s.uid < 0x10000000 && !(s.fx & hd::FX_FLAT)
								 ? battle.getBattle()->battleGetStackByID((s.uid - creatureUid) / 8, true)
								 : nullptr;
		if(s.type != 1
		   && (!hd::cfg.battle_aim
			   || !stack
			   || !stack->getPosition().isValid()
			   // The active stack is skipped: it would cover the hexes it can move to
			   || (!active && stack == battle.stacksController->getActiveStack())))
			continue;
		float side;
		float up;
		float distance;
		if(!hd::camera_on_thing(camera, s.ax, s.ay, 0, u, v, side, up, distance) || distance > best)
			continue;
		const float px = s.ax + side - s.x; // Position in the sprite, from its lower left corner
		const float py = s.y - (s.ay - up) - s.oy;
		if(px < 0 || py < 0 || px >= s.w || py >= s.h)
			continue;
		if(s.type == 1)
		{
			best = distance;
			result = Point(s.ax < OX + hd::PAINT_W / 2 ? 32 : hd::PAINT_W - 32, 60);
			continue;
		}
		const Point a = hexMiddle(stack->getPosition());
		const Point b = stack->doubleWide() && stack->occupiedHex().isValid() ? hexMiddle(stack->occupiedHex()) : a;
		const int left = std::min(a.x, b.x);
		const int right = std::max(a.x, b.x);
		if(std::abs(ground.y - a.y) < 21 && ground.x > left - 22 && ground.x < right + 22) // The ground point is already on its hex
		{
			best = distance;
			result = ground;
			continue;
		}
		const float x = s.ax + side - OX;
		const auto solid = [&](int dx, int dy)
		{
			return hd::atlas_solid(s, static_cast<int>(px) + dx, static_cast<int>(py) + dy);
		};
		// Tolerance of 4 px; thin parts like wings and spears far from the hex select the hex behind
		if(x < left - 26 || x > right + 26 || !(solid(0, 0) || solid(-4, 0) || solid(4, 0) || solid(0, -4) || solid(0, 4)))
			continue;
		const int middle = std::abs(x - a.x) <= std::abs(x - b.x) ? a.x : b.x;
		const float dx = std::clamp(x - middle, -19.f, 19.f);
		const float top = 23 - .5f * std::abs(dx);
		best = distance;
		result = Point(middle + dx, a.y + std::clamp(24 - 48 * std::clamp(up / (s.h * .9f), 0.f, 1.f), -top, top));
	}
	return result;
}

std::optional<Point> battlePoint(const Point & cursor, const BattleInterface * battle, bool active)
{
	const auto w = onScreen();
	if(!w)
		return std::nullopt;
	const float u = (cursor.x + .5f) / w->rw;
	const float v = (cursor.y + .5f) / w->rh;
	const hd::Camera camera = hd::battle_camera(*w);
	float x = w->cx;
	float y = OY + 2.f;
	hd::camera_pick(camera, w->map->land[0], u, v, x, y);
	Point ground(static_cast<int>(std::floor(x)) - OX, static_cast<int>(std::floor(y)) - OY);
	if(battle)
		if(const auto body = bodyAt(*w, camera, u, v, ground, *battle, active))
			return body;

	ground.x = std::clamp(ground.x, 0, hd::PAINT_W - 1);
	ground.y = std::clamp(ground.y, 0, hd::PAINT_H - 1);
	if(battle && ground.y < 140
	   && (ground.x < 66 || ground.x >= hd::PAINT_W - 66)) // Not on the sprite of a hero: move the point out of the click areas of the heroes
		ground.x = ground.y < 86 ? hd::PAINT_W / 2 : std::clamp(ground.x, 66, hd::PAINT_W - 67);
	if(ground.y < 86)
		ground.y = 0;
	return ground;
}

void battleTurn(const Point & moved)
{
	hd::BattleCam & c = hd::g_bcam_to;
	c.yaw = std::clamp(c.yaw - moved.x * .0035f, -.85f, .85f);
	c.pitch = std::clamp(c.pitch + moved.y * .0025f, -.42f, .7f);
}

void battleZoom(const Point & cursor, float factor)
{
	const auto w = onScreen();
	if(!w)
		return;
	hd::BattleCam & c = hd::g_bcam_to;
	const float zoom = std::clamp(c.zoom * factor, .6f, 3.f);
	const float k = c.zoom / zoom;
	c.zoom = zoom;

	// Keep the point under the cursor in place; zooming out moves the camera back to the center
	float x = w->cx;
	float y = w->cy;
	hd::camera_pick(hd::battle_camera(*w), w->map->land[0], (cursor.x + .5f) / w->rw, (cursor.y + .5f) / w->rh, x, y);
	const float room = std::clamp(zoom - 1, 0.f, 1.f);
	c.x = std::clamp((x - w->cx) * (1 - k) + c.x * k, -400 * room, 400 * room);
	c.y = std::clamp((y - w->cy) * (1 - k) + c.y * k, -250 * room, 230 * room);
}

void battleCameraHome()
{
	hd::g_bcam_to = {0, 0, 1, 0, 0};
}

}
