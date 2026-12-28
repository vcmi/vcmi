/*
 * Pictures.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "Pictures.h"

#include "../lib/hd2d/config.h"
#include "../lib/hd2d/hd.h"
#include "../../lib/filesystem/Filesystem.h"
#include "../../lib/mapObjects/ObjectTemplate.h"
#include "../GameEngine.h"
#include "../render/CAnimation.h"
#include "../render/CBitmapHandler.h"
#include "../render/CDefFile.h"
#include "../render/IImageLoader.h"
#include "../render/IRenderHandler.h"
#include "render/SDL_Extensions.h"

#ifdef VCMI_SDL3
#	include <SDL3/SDL_surface.h>
#else
#	include <SDL_surface.h>
#	define SDL_DestroySurface SDL_FreeSurface
#endif

namespace hd2d
{

void logOnce(const std::string & text)
{
	static std::set<std::string> said;
	if(said.size() < 500 && said.insert(text).second)
		logGlobal->warn("3D graphics: %s", text);
}

// Reading images

static constexpr int maxSide = 2048;

struct FrameLoader final : IImageLoader
{
	Frame & f;
	size_t at = 0;
	size_t line = 0;

	explicit FrameLoader(Frame & f) : f(f) {}

	void init(Point size, Point margins, Point full, SDL_Color * pal) override
	{
		if(size.x < 0 || size.y < 0 || size.x > maxSide || size.y > maxSide || full.x < 1 || full.y < 1 || full.x > maxSide || full.y > maxSide)
			throw std::runtime_error("unexpected size");
		f.full = full;
		f.rect = Rect(margins, size);
		f.index.assign(static_cast<size_t>(size.x) * size.y, 0);
		for(int i = 0; i < 256; i++)
			f.palette[i] = pal[i].r | pal[i].g << 8 | pal[i].b << 16 | 0xff000000u;
	}
	void load(size_t size, const ui8 * data) override
	{
		if(at < f.index.size())
			std::copy_n(data, std::min(size, f.index.size() - at), f.index.begin() + at);
		at += size;
	}
	void load(size_t size, ui8 color) override
	{
		if(at < f.index.size())
			std::fill_n(f.index.begin() + at, std::min(size, f.index.size() - at), color);
		at += size;
	}
	void endLine() override
	{
		line += f.rect.w;
		at = line;
	}
};

static std::shared_ptr<CDefFile> defFile(AnimationPath path)
{
	// Frames of one animation are usually read in sequence
	static AnimationPath lastPath;
	static std::shared_ptr<CDefFile> last;

	if(!boost::starts_with(path.getName(), "SPRITES"))
		path = path.addPrefix("SPRITES/");
	if(!last || path != lastPath)
	{
		last = CResourceHandler::get()->existsResource(path) ? std::make_shared<CDefFile>(path) : nullptr;
		lastPath = path;
	}
	return last;
}

bool readFrame(const ImageLocator & locator, Frame & out)
{
	out = Frame();
	try
	{
		if(locator.image)
		{
			SDL_Surface * raw = BitmapHandler::loadBitmap(*locator.image);
			if(!raw)
				return false;
			// Images from mods can be indexed like the original ones but in another format: keep the indices if color 0 is cyan
			if(const SDL_Palette * palette = CSDL_Ext::getPalette(raw); palette && palette->ncolors > 8 && raw->w <= maxSide && raw->h <= maxSide
																		&& raw->pitch >= raw->w && palette->colors[0].r < 8 && palette->colors[0].g > 247
																		&& palette->colors[0].b > 247)
			{
				out.index.resize(static_cast<size_t>(raw->w) * raw->h);
				for(int y = 0; y < raw->h; y++)
					std::copy_n(
						static_cast<const uint8_t *>(raw->pixels) + static_cast<size_t>(y) * raw->pitch, raw->w, &out.index[static_cast<size_t>(y) * raw->w]
					);
				for(int i = 0; i < std::min<int>(palette->ncolors, out.palette.size()); i++)
					out.palette[i] = palette->colors[i].r | palette->colors[i].g << 8 | palette->colors[i].b << 16 | 0xff000000;
			}
#ifdef VCMI_SDL3
			SDL_Surface * surface = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_ABGR8888);
#else
			SDL_Surface * surface = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_ABGR8888, 0);
#endif
			SDL_DestroySurface(raw);
			if(!surface)
				return false;

			const bool fits = surface->w > 0 && surface->h > 0 && surface->w <= maxSide && surface->h <= maxSide;
			if(fits)
			{
				out.full = Point(surface->w, surface->h);
				out.rect = Rect(Point(), out.full);
				out.color.resize(static_cast<size_t>(surface->w) * surface->h);
				for(int y = 0; y < surface->h; y++)
					memcpy(
						&out.color[static_cast<size_t>(y) * surface->w],
						static_cast<const char *>(surface->pixels) + static_cast<size_t>(y) * surface->pitch,
						surface->w * 4
					);
			}
			SDL_DestroySurface(surface);
			return fits;
		}
		if(locator.defFile)
		{
			const auto file = defFile(*locator.defFile);
			if(!file || locator.defFrame < 0 || locator.defGroup < 0 || !file->hasFrame(locator.defFrame, locator.defGroup))
				return false;
			FrameLoader loader(out);
			file->loadFrame(locator.defFrame, locator.defGroup, loader);
			out.color.resize(out.index.size());
			for(size_t i = 0; i < out.index.size(); i++)
				out.color[i] = out.palette[out.index[i]];
			return !out.index.empty();
		}
	}
	catch(const std::exception & e)
	{
		logOnce(boost::str(boost::format("Failed to load %s: %s") % (locator.image ? locator.image->getName() : locator.defFile->getName()) % e.what()));
	}
	return false;
}

// Animations

size_t Animation::size(size_t group) const
{
	return layout ? layout->size(group) : 0;
}

Animation & animation(const AnimationPath & path, bool withMovement)
{
	static std::map<std::pair<AnimationPath, bool>, Animation> known;

	const auto [it, fresh] = known.try_emplace({path, withMovement});
	Animation & a = it->second;
	if(!fresh)
		return a;

	a.path = path;
	a.id = static_cast<uint32_t>(known.size());
	if(path.empty())
		return a;

	a.layout = ENGINE->renderHandler().loadAnimation(path, EImageBlitMode::COLORKEY);
	// Same flipped groups as in MapRendererObjects
	if(withMovement)
		for(const auto & [from, to] : {std::pair(1, 13), std::pair(2, 14), std::pair(3, 15), std::pair(6, 10), std::pair(7, 11), std::pair(8, 12)})
			a.layout->createFlippedGroup(from, to);

	std::string name = path.getName();
	name = name.substr(name.find_last_of('/') + 1); // Upper case, without extension
	for(const hd::Vent & v : hd::VENTS)
		if(boost::iequals(name + ".def", v.name))
			a.vent = 1 + (&v - hd::VENTS);
	return a;
}

// Atlas

static constexpr std::array<uint32_t, 9> FLAG_COLORS =
	{0xff0000ff, 0xffff5231, 0xff52739c, 0xff299442, 0xff0084ff, 0xffa5298c, 0xffa59c08, 0xff8c7bc6, 0xff848484}; // ABGR; index 8: no owner

static uint32_t flagColor(int flag)
{
	return FLAG_COLORS[flag < 0 || flag > 7 ? 8 : flag];
}

static uint32_t foamed(uint32_t c)
{
	const int r = c & 255;
	const int g = c >> 8 & 255;
	const int b = c >> 16 & 255;
	return b > 60 && b > r * 5 / 4 && b >= g ? 0xffd8d0b8 : c;
}

/// Replaces the purple of river mouths and lakes with the river color
static uint32_t river(uint32_t c)
{
	const int r = c & 255;
	const int g = c >> 8 & 255;
	const int b = c >> 16 & 255;
	const int l = r + g + b;
	return b > r * 5 / 4 && b > g * 5 / 4 ? 0xff000000 | std::min(l * 112 / 380, 255) << 16 | std::min(l * 86 / 380, 255) << 8 | l * 50 / 380 : c;
}

uint32_t softPixel(const Frame & f, size_t i)
{
	uint32_t c = f.color[i];
	if(!f.index.empty() && f.index[i] < 8)
	{
		// Palette indices 0..7 have special meanings if they have these colors (same as ScalableImage)
		static constexpr std::array<uint32_t, 8> special = {0xffff00, 0xff96ff, 0xff64ff, 0xff32ff, 0xff00ff, 0x00ffff, 0xff00b4, 0x00ff00}; // BGR
		static constexpr std::array<uint32_t, 8> means = {0, 64u << 24, 64u << 24, 128u << 24, 128u << 24, 0, 128u << 24, 64u << 24};
		const int p = f.index[i];
		bool similar = p == 0;
		if(!similar)
			similar = std::abs(static_cast<int>(c & 255) - static_cast<int>(special[p] & 255)) < 8
				   && std::abs(static_cast<int>(c >> 8 & 255) - static_cast<int>(special[p] >> 8 & 255)) < 8
				   && std::abs(static_cast<int>(c >> 16 & 255) - static_cast<int>(special[p] >> 16 & 255)) < 8;
		if(similar)
			return means[p];
	}
	const uint32_t a = c >> 24;
	return (c & 255) * a / 255 | (c >> 8 & 255) * a / 255 << 8 | (c >> 16 & 255) * a / 255 << 16 | a << 24;
}

hd::Img cutOut(Frame & f, int flag, int vent, bool soft, std::vector<uint8_t> * result)
{
	const int W = f.rect.w;
	const int H = f.rect.h;
	std::vector<uint8_t> solid(static_cast<size_t>(W) * H);

	for(size_t i = 0; i < solid.size(); i++)
	{
		if(soft)
		{
			const uint32_t c = softPixel(f, i);
			solid[i] = c >> 24 > 7 && (f.index.empty() || f.index[i] > 7 || (c & 0xffffff));
			continue;
		}
		if(f.index.empty())
		{
			solid[i] = f.color[i] >> 24 > 150; // Shadows are semi-transparent
			continue;
		}
		// Indices 0..7: transparency, shadows (the renderer casts its own) and flag. Those are bright colors;
		// many images use these indices for dark colors of their own
		const int p = f.index[i];
		solid[i] = p > 7 || (p && (!f.bright(p) || (p == 5 && flag >= FLAG_NEUTRAL)));
	}
	if(vent) // Remove the painted smoke, the renderer draws its own
		std::fill_n(solid.begin(), std::min<size_t>(solid.size(), static_cast<size_t>(std::max(hd::VENTS[vent - 1].cut - f.rect.y, 0)) * W), 0);

	std::vector<size_t> lone; // Isolated pixels, left over from the edges of shadows
	for(int y = 0; y < H; y++)
		for(int x = 0; x < W; x++)
		{
			if(!solid[static_cast<size_t>(y) * W + x])
				continue;
			int n = 0;
			for(int b = std::max(y - 1, 0); b <= std::min(y + 1, H - 1); b++)
				for(int a = std::max(x - 1, 0); a <= std::min(x + 1, W - 1); a++)
					n += solid[static_cast<size_t>(b) * W + a];
			if(n < 2)
				lone.push_back(static_cast<size_t>(y) * W + x);
		}
	for(const size_t i : lone)
		solid[i] = 0;

	int x0 = W;
	int y0 = H;
	int x1 = -1;
	int y1 = -1;
	for(int y = 0; y < H; y++)
		for(int x = 0; x < W; x++)
			if(solid[static_cast<size_t>(y) * W + x])
			{
				x0 = std::min(x0, x);
				x1 = std::max(x1, x);
				y0 = std::min(y0, y);
				y1 = std::max(y1, y);
			}
	if(x1 < 0)
		return {};

	const int rim = result ? 3 : 0;
	x0 -= rim;
	y0 -= rim;
	x1 += rim;
	y1 += rim;
	const int w = x1 - x0 + 1;
	const int h = y1 - y0 + 1;
	std::vector<uint32_t> px(static_cast<size_t>(w) * h);
	for(int y = rim; y < h - rim; y++)
		for(int x = rim; x < w - rim; x++)
		{
			const size_t i = static_cast<size_t>(y0 + y) * W + x0 + x;
			if(!solid[i])
				continue;
			if(soft)
			{
				px[static_cast<size_t>(y) * w + x] = softPixel(f, i);
				continue;
			}
			const uint32_t c = f.color[i] | 0xff000000u;
			const bool isFlag = !f.index.empty() && f.index[i] == 5 && flag >= FLAG_NEUTRAL && f.bright(5);
			uint32_t & to = px[static_cast<size_t>(y) * w + x];
			if(isFlag)
				to = flagColor(flag);
			else if(flag == FLAG_SEA)
				to = foamed(c);
			else
				to = flag == FLAG_RIVER ? river(c) : c;
		}

	if(result)
	{
		result->resize(px.size());
		for(size_t i = 0; i < px.size(); i++)
			(*result)[i] = px[i] >> 24 > 127;
	}

	hd::Img m = hd::atlas_add(px.data(), w, h, flag < FLAG_NEUTRAL ? 0 : flagColor(flag));
	m.ox = f.rect.x + x0;
	m.oy = f.full.y - (f.rect.y + y1 + 1);
	m.ex += m.ox;
	m.ey += m.oy;
	return m;
}

template<typename Key, typename Make>
static const Picture & cached(std::map<Key, Picture> & known, int & generation, const Key & key, const Make & make)
{
	if(generation != hd::g_atlas_gen) // The atlas has been reset
	{
		known.clear();
		generation = hd::g_atlas_gen;
	}
	if(const auto it = known.find(key); it != known.end())
		return it->second;

	const Picture made = make();
	if(generation != hd::g_atlas_gen)
	{
		known.clear();
		generation = hd::g_atlas_gen;
	}
	return known[key] = made;
}

const Picture & picture(const Animation & a, size_t group, size_t frame, int flag)
{
	static std::map<std::tuple<uint32_t, size_t, size_t, int>, Picture> known;
	static int generation;

	const int vent = hd::cfg.volcano > 0 ? a.vent : 0;
	return cached(
		known,
		generation,
		{a.id * 2 + (vent != 0), group, frame, flag},
		[&]
		{
			Picture p;
			Frame f;
			if(frame >= a.size(group))
				return p;
			const ImageLocator locator = a.layout->getImageLocator(frame, group);
			if(!readFrame(locator, f))
			{
				logOnce("Missing image " + std::to_string(frame) + " in group " + std::to_string(group) + " of " + a.path.getName());
				return p;
			}
			p.full = f.full;
			p.mirrored = locator.verticalFlip; // Name of the property in ImageLocator
			p.img = cutOut(f, flag, vent);
			return p;
		}
	);
}

const Picture & picture(const ImagePath & path)
{
	static std::map<ImagePath, Picture> known;
	static int generation;

	return cached(
		known,
		generation,
		path,
		[&]
		{
			Picture p;
			Frame f;
			if(readFrame(ImageLocator(path, EImageBlitMode::COLORKEY), f))
			{
				p.full = f.full;
				p.img = cutOut(f, FLAG_NONE, 0);
			}
			return p;
		}
	);
}

// Depth shapes

int shapeOf(Animation & a, size_t group, const ObjectTemplate * object)
{
	static std::map<std::tuple<uint32_t, size_t, const ObjectTemplate *>, int> known;

	const auto key = std::make_tuple(a.id, group, object);
	if(const auto it = known.find(key); it != known.end() && hd::shape_live(it->second))
		return hd::shape_slot(it->second);

	Point full;
	std::vector<uint8_t> all;
	Frame f;
	for(size_t i = 0; i < std::min<size_t>(a.size(group), 8); i++)
	{
		const ImageLocator locator = a.layout->getImageLocator(i, group);
		if(!readFrame(locator, f))
			continue;
		if(all.empty())
		{
			full = f.full;
			all.resize(static_cast<size_t>(full.x) * full.y);
		}
		for(int y = 0; y < f.rect.h; y++)
			for(int x = 0; x < f.rect.w; x++)
			{
				const size_t p = static_cast<size_t>(y) * f.rect.w + x;
				const int X = f.rect.x + x;
				const int Y = f.rect.y + y;
				if((f.index.empty() ? f.color[p] >> 24 > 150 : f.index[p] > 7) && X >= 0 && Y >= 0 && X < full.x && Y < full.y)
					all[static_cast<size_t>(Y) * full.x + X] = 1;
			}
	}
	if(all.empty())
		return hd::MAX_SHAPES; // Never drawn

	const int columns = std::max(full.x / 32, 1);
	const int rows = std::max(full.y / 32, 1);
	std::vector<int> lo(columns, 0);
	std::vector<int> hi(columns, -1);
	for(int c = 0; c < columns; c++)
	{
		if(!object)
		{
			if(c == columns / 2)
				hi[c] = 0;
			continue;
		}
		for(int r = rows - 1; r >= 0; r--)
			if(const int fromRight = columns - 1 - c;
			   object->isWithin(fromRight, r) && (object->isBlockedAt(fromRight, r) || object->isVisitableAt(fromRight, r)))
			{
				lo[c] = r;
				hi[c] = std::max(hi[c], r);
			}
	}
	const int made = hd::shape_make(
		full.x,
		full.y,
		object && object->printPriority > 0,
		lo.data(),
		hi.data(),
		[&](int x, int fromBelow)
		{
			return all[static_cast<size_t>(full.y - 1 - fromBelow) * full.x + x] != 0;
		}
	);
	known[key] = made;
	return hd::shape_slot(made);
}

}
