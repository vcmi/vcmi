/*
 * atlas.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
// The sprite atlas, the opacity masks used for mouse picking, and the depth data of each sprite.
#include "scene.h"
#include <chrono>
#include <unordered_map>
namespace hd
{

double now()
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
uint32_t scene_no()
{
	static uint32_t no;
	return ++no;
}

static std::vector<SprUpload> s_up;
static std::vector<std::pair<int, Shape>> s_newshapes;
static bool s_reset;
void scene_uploads(std::vector<SprUpload> & out, std::vector<std::pair<int, Shape>> & shapes, bool & reset)
{
	out.swap(s_up);
	shapes.swap(s_newshapes);
	reset = s_reset;
	s_up.clear();
	s_newshapes.clear();
	s_reset = false;
}

// Atlas
static std::unordered_map<uint32_t, std::vector<bool>> s_masks; // By pic_key: opaque pixels, top row first
static int s_sx;
static int s_sy;
static int s_sh;
static int s_sl;
int g_atlas_gen;
static bool try_place(int w, int h, Img & m)
{
	if(s_sx + w > ATLAS)
	{
		s_sx = 0;
		s_sy += s_sh;
		s_sh = 0;
	}
	if(s_sy + h > ATLAS)
	{
		s_sx = s_sy = s_sh = 0;
		s_sl++;
	}
	if(s_sl >= ATLAS_LAYERS)
		return false;
	m.u = s_sx;
	m.v = s_sy;
	m.layer = s_sl;
	s_sx += w;
	s_sh = std::max(s_sh, h);
	return true;
}
static void place(int w, int h, Img & m)
{
	if(try_place(w, h, m))
		return;
	hdlog("Sprite atlas is full (%u images), clearing it", static_cast<unsigned>(s_masks.size()));
	s_masks.clear();
	s_sx = s_sy = s_sh = s_sl = 0;
	g_atlas_gen++;
	s_up.clear();
	s_reset = true;
	try_place(w, h, m);
}
/// Fire and magic pixels: bright and saturated. The sprite shader uses a similar rule
static bool glows(uint32_t c)
{
	const int r = c & 255;
	const int g = c >> 8 & 255;
	const int b = c >> 16 & 255;
	const int hi = std::max({r, g, b});
	const int lo = std::min({r, g, b});
	return hi > 170 && hi - lo > 90 && !(r > 150 && g < 60 && b < 60);
}
bool atlas_solid(const Spr & s, int x, int y)
{
	if(s.fx & 128)
		x = s.w - 1 - x;
	if(x < 0 || y < 0 || x >= s.w || y >= s.h)
		return false;
	const auto m = s_masks.find(pic_key(s.u, s.v, s.layer));
	return m != s_masks.end() && m->second.size() == static_cast<size_t>(s.w) * s.h && m->second[static_cast<size_t>(s.h - 1 - y) * s.w + x];
}
Img atlas_add(const uint32_t * px, int w, int h, uint32_t flag)
{
	Img m;
	if(w < 1 || h < 1 || w > ATLAS / 2 || h > ATLAS / 2)
		return m; // Oversized pictures, possible with mods, are skipped
	m.w = w;
	m.h = h;
	place(w + 2, h + 2, m);
	SprUpload up{m.u, m.v, static_cast<uint16_t>(w + 2), static_cast<uint16_t>(h + 2), m.layer, std::vector<uint32_t>(static_cast<size_t>(w + 2) * (h + 2))};
	m.u++;
	m.v++;
	auto & mask = s_masks[pic_key(m.u, m.v, m.layer)];
	mask.assign(static_cast<size_t>(w) * h, false);
	std::array<uint32_t, 3> sum = {};
	for(int y = 0; y < h; y++)
		for(int x = 0; x < w; x++)
		{
			const uint32_t c = px[static_cast<size_t>(y) * w + x];
			up.px[static_cast<size_t>(y + 1) * up.w + x + 1] = c;
			mask[static_cast<size_t>(y) * w + x] = c >> 24 > 127;
			if(c >> 24 > 60 && c != flag && glows(c))
			{
				m.ex += x;
				m.ey += h - 1 - y;
				m.emit++;
				sum[0] += c & 255;
				sum[1] += c >> 8 & 255;
				sum[2] += c >> 16 & 255;
			}
		}
	if(m.emit)
	{
		m.ex /= m.emit;
		m.ey /= m.emit;
		for(int k = 0; k < 3; k++)
			m.glow |= static_cast<uint32_t>(sum[k] / m.emit) << (8 * k);
	}
	s_up.push_back(std::move(up));
	return m;
}

// Picture depth
// The object masks give the tiles an object occupies; the picture shows its front and, above that, its top. What is
// unknown is how a pixel's picture height splits into depth and height: the front leans back from its ground contact to the
// middle of the blocked tiles at the top. The back, not visible in the picture, slopes down behind it, for shadows
struct Column
{
	float base;
	float mid;
	float back;
	float top;
	bool any;
	bool stands;
};
int shape_make(int W, int H, bool flat, const int * lo, const int * hi, const std::function<bool(int, int)> & solid)
{
	Shape s;
	s.w = W;
	s.h = H;
	std::array<Column, SHAPE> c = {};
	for(int i = 0; i < SHAPE; i++)
	{
		const int x0 = std::min(i * W / SHAPE, W - 1);
		const int x1 = std::max(x0 + 1, (i + 1) * W / SHAPE);
		int low = H;
		int top = -1;
		for(int x = x0; x < x1; x++)
			for(int u = 0; u < H; u++)
				if(solid(x, u))
				{
					low = std::min(low, u);
					top = std::max(top, u);
				}
		const int t = std::clamp((x0 + x1) / 64, 0, std::max(W / 32 - 1, 0));
		c[i].any = top >= 0;
		if(!c[i].any)
			continue;
		c[i].top = top + 1.f;
		if(hi[t] < lo[t])
			continue;
		const float d0 = lo[t] * 32.f;
		const float d1 = (hi[t] + 1) * 32.f;
		if(low >= d1)
			continue;
		c[i].stands = true;
		c[i].base = std::clamp(static_cast<float>(low), d0, d1 - 8);
		c[i].back = d1 - c[i].base;
		c[i].mid = std::min(c[i].back / 2, (c[i].top - c[i].base) * .45f);
	}
	int stands = 0;
	for(const Column & q : c)
		stands += q.stands;
	for(int i = 0; i < SHAPE; i++)
	{ // Columns that overhang or have no blocked tile: interpolate from neighbouring ones
		if(!c[i].any || c[i].stands)
			continue;
		if(!stands)
		{
			int low = 0;
			while(low < H && !solid(std::min(i * W / SHAPE, W - 1), low))
				low++;
			c[i].base = static_cast<float>(std::min(low, static_cast<int>(c[i].top)));
			c[i].mid = 4;
			c[i].back = 12;
			continue;
		}
		int a = i;
		int b = i;
		while(a >= 0 && !c[a].stands)
			a--;
		while(b < SHAPE && !c[b].stands)
			b++;
		const Column & p = c[a >= 0 ? a : b];
		const Column & q = c[b < SHAPE ? b : a];
		const float t = a >= 0 && b < SHAPE ? static_cast<float>(i - a) / (b - a) : 0;
		c[i].base = p.base + (q.base - p.base) * t;
		c[i].mid = p.mid + (q.mid - p.mid) * t;
		c[i].back = p.back + (q.back - p.back) * t;
	}
	std::array<Column, SHAPE> e;
	for(int i = 0; i < SHAPE; i++)
	{ // Smooth steps between neighbouring columns
		std::array<float, 3> sum = {};
		float n = 0;
		for(int k = std::max(i - 2, 0); k <= std::min(i + 2, SHAPE - 1); k++)
			if(c[k].any)
			{
				sum[0] += c[k].base;
				sum[1] += c[k].mid;
				sum[2] += c[k].back;
				n++;
			}
		e[i] = c[i];
		if(n)
		{
			e[i].base = sum[0] / n;
			e[i].mid = sum[1] / n;
			e[i].back = sum[2] / n;
		}
		else
			e[i].base = static_cast<float>(H);
	}
	// Front line averaged over wide ranges: porches and steps affect only the low part, not the roof above
	std::array<float, SHAPE> wall = {};
	for(int i = 0; i < SHAPE; i++)
	{
		float n = 0;
		const int r = std::min({7, i, SHAPE - 1 - i}); // Symmetric window, so that slanted fronts keep their slope
		for(int k = i - r; k <= i + r; k++)
			if(c[k].any)
			{
				wall[i] += e[k].base;
				n++;
			}
		wall[i] = n ? wall[i] / n : e[i].base;
	}
	float foot = 1e9f;
	for(int i = 0; i < SHAPE; i++)
		if(c[i].any && (c[i].stands || !stands))
			foot = std::min(foot, e[i].base);
	s.foot = static_cast<uint16_t>(foot < 1e9f ? foot + .5f : 0);
	for(int j = 0; j < SHAPE; j++)
		for(int i = 0; i < SHAPE; i++)
		{
			const float u = (j + .5f) * H / SHAPE;
			const Column & q = e[i];
			float a = u;
			float b = u;
			if(!flat && u > q.base)
			{
				const float t = std::min((u - q.base) / std::max(q.top - q.base, 1.f), 1.f);
				a = std::min(q.base + (wall[i] - q.base) * std::min((u - q.base) / 48, 1.f) + q.mid * t, u);
				b = std::max(q.base + q.back - (q.back - q.mid) * t, a);
			}
			const std::array<float, 3> v = {a, b, q.base};
			for(int k = 0; k < 3; k++)
				s.d[j * SHAPE + i][k] = static_cast<uint8_t>(std::clamp(v[k] + .5f, 0.f, 255.f));
		}
	return shape_add(s);
}
std::array<Shape, MAX_SHAPES> g_shapes;
static int s_shape_n;
int shape_add(const Shape & s)
{
	const int n = s_shape_n++;
	g_shapes[shape_slot(n)] = s;
	s_newshapes.emplace_back(shape_slot(n), s);
	return n;
}
bool shape_live(int n)
{
	return n >= s_shape_n - MAX_SHAPES + 64;
}

const Spr * scene_hit(const World & w, const Camera & c, float u, float v, float & x, float & y)
{
	const Land & l = w.map->land[w.z];
	for(size_t i = w.spr.size(); i-- > static_cast<size_t>(w.flats);)
	{ // Nearest first
		const Spr & s = w.spr[i];
		if(s.fx & (FX_FLAT | FX_PATH) || s.shape >= MAX_SHAPES)
			continue;
		const Shape & q = g_shapes[s.shape];
		float px;
		float up;
		float far_;
		if(!camera_on_thing(c, s.ax, s.ay, land_height(l, s.ax, s.ay), u, v, px, up, far_))
			continue;
		px += s.ax - s.x;
		up += s.y - s.ay;
		const int X = (int)floorf(s.fx & 128 ? q.w - px : px) - s.ox;
		const int U = (int)floorf(up) - s.oy;
		if(X < 0 || U < 0 || X >= s.w || U >= s.h)
			continue;
		const auto m = s_masks.find(pic_key(s.u, s.v, s.layer));
		if(m == s_masks.end() || m->second.size() != static_cast<size_t>(s.w) * s.h || !m->second[static_cast<size_t>(s.h - 1 - U) * s.w + X])
			continue;
		x = s.x + px;
		y = s.y - up;
		const int tx = (int)floorf(x / 32);
		const int ty = (int)floorf(y / 32);
		return tx >= 0 && ty >= 0 && tx < w.map->w && ty < w.map->h && !w.fog[static_cast<size_t>(ty) * w.map->w + tx] ? &s : nullptr;
	}
	return nullptr;
}
}
