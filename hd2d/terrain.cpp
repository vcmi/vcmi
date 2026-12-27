/*
 * terrain.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
// Generates the ground heights, which the original data lacks: hills depending on terrain type, river beds and sea floors
// under the water pixels of the tiles, and raised cave walls.
#include "scene.h"
#include <algorithm>
#include <cmath>
namespace hd
{

static float hash(int x, int y)
{
	uint32_t n = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
	n = (n ^ n >> 13) * 1274126177u;
	return ((n ^ n >> 16) & 0xffff) / 65535.f;
}
static float noise(float x, float y)
{
	const float fx = floorf(x);
	const float fy = floorf(y);
	const int i = (int)fx;
	const int j = (int)fy;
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
static float smooth(float a, float b, float x)
{
	x = std::clamp((x - a) / (b - a), 0.f, 1.f);
	return x * x * (3 - 2 * x);
}

/// Replaces each value of f with the squared distance to the nearest zero (Felzenszwalb and Huttenlocher)
static void distances(std::vector<float> & f, int w, int h)
{
	const int n = std::max(w, h);
	std::vector<float> g(n);
	std::vector<float> z(n + 1);
	std::vector<int> v(n);
	auto line = [&](float * p, int step, int len)
	{
		int k = 0;
		for(int i = 0; i < len; i++)
			g[i] = p[i * step];
		v[0] = 0;
		z[0] = -1e20f;
		z[1] = 1e20f;
		for(int q = 1; q < len; q++)
		{
			float s;
			while((s = ((g[q] + static_cast<float>(q) * q) - (g[v[k]] + static_cast<float>(v[k]) * v[k])) / (2.f * (q - v[k]))) <= z[k])
				k--;
			v[++k] = q;
			z[k] = s;
			z[k + 1] = 1e20f;
		}
		k = 0;
		for(int q = 0; q < len; q++)
		{
			while(z[k + 1] < q)
				k++;
			p[q * step] = static_cast<float>(q - v[k]) * (q - v[k]) + g[v[k]];
		}
	};
	for(int y = 0; y < h; y++)
		line(&f[static_cast<size_t>(y) * w], 1, w);
	for(int x = 0; x < w; x++)
		line(&f[x], w, h);
}
static void blur(std::vector<float> & f, int w, int h, int r)
{
	std::vector<float> t(f.size());
	for(int pass = 0; pass < 2; pass++)
	{
		const int n = pass ? h : w;
		const int m = pass ? w : h;
		const int s = pass ? w : 1;
		const int o = pass ? 1 : w;
		for(int j = 0; j < m; j++)
		{
			const float * a = &f[static_cast<size_t>(j) * o];
			float sum = 0;
			for(int k = -r; k <= r; k++)
				sum += a[std::clamp(k, 0, n - 1) * s];
			for(int i = 0; i < n; i++)
			{
				t[static_cast<size_t>(j) * o + i * s] = sum / (2 * r + 1);
				sum += a[std::min(i + r + 1, n - 1) * s] - a[std::max(i - r, 0) * s];
			}
		}
		f.swap(t);
	}
}

void make_land(MapData & m, int level)
{
	Land & l = m.land[level];
	l.sw = m.w * 8;
	l.sh = m.h * 8;
	std::vector<float> wet((size_t)l.sw * l.sh);
	std::vector<float> rock((size_t)l.sw * l.sh); // Share of the 4 x 4 px of each sample
	auto pixel = [&](uint16_t c, int x, int y)
	{
		return m.px[static_cast<size_t>((c & 0x3fff) - 1) * 1024 + (c & 0x8000 ? 31 - y : y) * 32 + (c & 0x4000 ? 31 - x : x)];
	};
	auto liquid = [](uint32_t p)
	{
		const int a = p >> 24;
		return a == LIQ_WATER || a == LIQ_LAVA || a == LIQ_MUD;
	};
	for(int ty = 0; ty < m.h; ty++)
		for(int tx = 0; tx < m.w; tx++)
		{
			const uint16_t * c = &m.cell[((static_cast<size_t>(level) * m.h + ty) * m.w + tx) * 4];
			const bool sea = c[3] == T_WATER;
			const bool stone = c[3] == T_ROCK;
			if(!sea && !stone && !c[1])
				continue;
			for(int y = 0; y < 32; y++)
				for(int x = 0; x < 32; x++)
				{
					float & w = wet[static_cast<size_t>(ty * 8 + y / 4) * l.sw + tx * 8 + x / 4];
					if(c[1] && liquid(pixel(c[1], x, y)))
						w += 1 / 16.f;
					else if(c[0] && sea && liquid(pixel(c[0], x, y)))
						w += 1 / 16.f;
					if(stone && c[0] && !(pixel(c[0], x, y) & 0xffffff))
						rock[static_cast<size_t>(ty * 8 + y / 4) * l.sw + tx * 8 + x / 4] += 1 / 16.f;
				}
		}
	std::vector<float> in(wet.size());
	std::vector<float> out(wet.size());
	for(size_t i = 0; i < wet.size(); i++)
	{
		in[i] = wet[i] >= .5f ? 1e12f : 0;
		out[i] = wet[i] >= .5f ? 0 : 1e12f;
	}
	distances(in, l.sw, l.sh);
	distances(out, l.sw, l.sh);
	l.shore.resize(wet.size());
	for(size_t i = 0; i < wet.size(); i++)
		l.shore[i] = std::clamp(4 * (sqrtf(std::min(in[i], 1e6f)) - sqrtf(std::min(out[i], 1e6f)) + (wet[i] >= .5f ? -.5f : .5f)), -200.f, 200.f);
	blur(l.shore, l.sw, l.sh, 1);
	blur(rock, l.sw, l.sh, 2);
	blur(rock, l.sw, l.sh, 1);
	// Hill height per terrain type, px
	static const std::array<float, 12> AMP = {9, 12, 9, 12, 4, 15, 8, 11, 0, 0, 24, 15};
	std::vector<float> amp(static_cast<size_t>(m.w) * m.h);
	for(size_t i = 0; i < amp.size(); i++)
		amp[i] = AMP[std::min<int>(m.cell[(i + static_cast<size_t>(level) * m.w * m.h) * 4 + 3], 11)];
	blur(amp, m.w, m.h, 1);
	l.w = m.w * 4 + 1;
	l.h = m.h * 4 + 1;
	l.z.resize(static_cast<size_t>(l.w) * l.h);
	for(int j = 0; j < l.h; j++)
		for(int i = 0; i < l.w; i++)
		{
			const int sx = std::min(i * 2, l.sw - 1);
			const int sy = std::min(j * 2, l.sh - 1);
			const float d = l.shore[(size_t)sy * l.sw + sx];
			const float x = i * 8.f;
			const float y = j * 8.f;
			const float a = amp[static_cast<size_t>(std::min(j / 4, m.h - 1)) * m.w + std::min(i / 4, m.w - 1)];
			const float n =
				(noise(x / 230 + 7 * level, y / 230) - .5f) * 1.5f + (noise(x / 95, y / 95 + 31) - .5f) * .7f + (noise(x / 41 + 11, y / 41) - .5f) * .3f;
			float z = d < 0 ? a * n * smooth(6, 100, -d) - 4 * smooth(-9, 0, d) : -4 - std::min(d * .6f, 24.f);
			z += 44 * smooth(.25f, .95f, rock[static_cast<size_t>(sy) * l.sw + sx]);
			l.z[static_cast<size_t>(j) * l.w + i] = z;
		}
}

float land_height(const Land & l, float x, float y)
{
	if(l.z.empty())
		return 0;
	x = std::clamp(x / 8, 0.f, l.w - 1.001f);
	y = std::clamp(y / 8, 0.f, l.h - 1.001f);
	const int i = (int)x;
	const int j = (int)y;
	const float u = x - i;
	const float v = y - j;
	const float * p = &l.z[(size_t)j * l.w + i];
	return (p[0] * (1 - u) + p[1] * u) * (1 - v) + (p[l.w] * (1 - u) + p[l.w + 1] * u) * v;
}
}
