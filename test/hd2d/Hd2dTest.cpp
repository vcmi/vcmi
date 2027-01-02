/*
 * Hd2dTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../client/lib/hd2d/config.h"
#include "../../client/lib/hd2d/apple/MetalShader.h"
#include "../../client/lib/hd2d/poses.h"
#include "../../client/lib/hd2d/scene.h"

using namespace hd;

TEST(Hd2dTest, LandOfPond)
{
	// 4 x 4 tiles of water in the middle of 12 x 12 tiles of grass
	MapData map;
	map.w = map.h = 12;
	map.n = 2;
	map.px.resize(2 * 32 * 32, 0xff207020);
	std::fill(map.px.begin() + 32 * 32, map.px.end(), static_cast<uint32_t>(LIQ_WATER) << 24 | 0x803010u);
	map.cell.resize(12 * 12 * 4);
	for(int i = 0; i < 12 * 12; i++)
	{
		const bool water = i % 12 >= 4 && i % 12 < 8 && i / 12 >= 4 && i / 12 < 8;
		map.cell[i * 4] = water ? 2 : 1;
		map.cell[i * 4 + 3] = water ? T_WATER : T_GRASS;
	}
	make_land(map, 0);

	const Land & land = map.land[0];
	const auto shore = [&land](int x, int y)
	{
		return land.shore[(y / 4) * land.sw + x / 4];
	};
	EXPECT_NEAR(shore(192, 192), 64, 5);
	EXPECT_NEAR(shore(128, 192), 0, 5);
	EXPECT_NEAR(shore(32, 192), -96, 6);
	EXPECT_LT(land_height(land, 192, 192), -20);
	EXPECT_GT(land_height(land, 30, 30), -12);
}

/// 12 x 12 tiles of grass with a brook in column 5, 4 px wide
static MapData brook()
{
	MapData map;
	map.w = map.h = 12;
	map.n = 3; // Grass, brook, road
	map.px.resize(3 * 32 * 32, 0xff207020);
	for(int i = 0; i < 32 * 32; i++)
		map.px[32 * 32 + i] = i % 32 >= 13 && i % 32 < 17 ? static_cast<uint32_t>(LIQ_WATER) << 24 | 0x803010u : 0;
	map.cell.resize(12 * 12 * 4);
	for(int i = 0; i < 12 * 12; i++)
	{
		map.cell[i * 4] = 1;
		map.cell[i * 4 + 1] = i % 12 == 5 ? 2 : 0;
		map.cell[i * 4 + 3] = T_GRASS;
	}
	return map;
}

/// Distance to the shore in the middle of the brook
static float depthOfBrook(const Land & land, int y)
{
	return std::max(land.shore[(y / 4) * land.sw + 43], land.shore[(y / 4) * land.sw + 44]);
}

/// -127: the brook runs north, 127: south
static int flowOfBrook(const Land & land, int y)
{
	return land.flow[((y / 4) * land.sw + 43) * 2 + 1] - 128;
}

TEST(Hd2dTest, NarrowBrookIsFilledWithWater)
{
	MapData map = brook();
	make_land(map, 0);
	const Land & land = map.land[0];
	for(int y = 40; y < 340; y += 7)
	{
		EXPECT_GE(depthOfBrook(land, y), 1);
		EXPECT_LE(land_height(land, 175, static_cast<float>(y)), -4.5f);
		EXPECT_LE(land.shore[(y / 4) * land.sw + 46], -1);
	}
}

TEST(Hd2dTest, RiversRunToTheSea)
{
	MapData map = brook();
	make_land(map, 0);
	EXPECT_GT(flowOfBrook(map.land[0], 200), 100); // No sea: south

	for(int x = 0; x < 12; x++) // Sea in the north
	{
		map.cell[x * 4 + 1] = 0;
		map.cell[x * 4 + 3] = T_WATER;
	}
	map.land[0] = {};
	make_land(map, 0);
	for(int y = 40; y < 370; y += 7)
		EXPECT_LT(flowOfBrook(map.land[0], y), -100);

	for(int x = 4; x < 7; x++) // A delta there has no end
	{
		map.cell[(12 + x) * 4 + 3] = T_WATER;
		map.cell[(12 + x) * 4 + 1] = map.cell[(24 + x) * 4 + 1] = 2;
	}
	map.land[0] = {};
	make_land(map, 0);
	EXPECT_LT(flowOfBrook(map.land[0], 300), -100);
}

TEST(Hd2dTest, RoadCrossesRiver)
{
	MapData map = brook();
	map.cell[(5 * 12 + 5) * 4 + 2] = 3;
	make_land(map, 0);
	const Land & land = map.land[0];
	EXPECT_LT(land.shore[(190 / 4) * land.sw + 43], -1); // Roads are half a tile lower
	EXPECT_GE(depthOfBrook(land, 164), 1);
	EXPECT_GT(flowOfBrook(land, 100), 100); // Still runs south
}

TEST(Hd2dTest, LavaHasNoWater)
{
	MapData map = brook();
	for(int i = 32 * 32; i < 2 * 32 * 32; i++)
		if(map.px[i])
			map.px[i] = static_cast<uint32_t>(LIQ_LAVA) << 24 | 0x1040ffu;
	make_land(map, 0);
	EXPECT_LT(depthOfBrook(map.land[0], 200), 0);
	EXPECT_GT(flowOfBrook(map.land[0], 200), 100);
}

TEST(Hd2dTest, CameraPicksProjectedPoint)
{
	Land flat;
	flat.w = flat.h = 200;
	flat.z.resize(200 * 200, 0);
	const Camera camera = camera_for(800, 800, 0, 1600, 900);
	for(float x : {600.f, 800.f, 1000.f})
		for(float y : {700.f, 800.f, 900.f})
		{
			float u;
			float v;
			float depth;
			float px;
			float py;
			ASSERT_TRUE(camera_project(camera, x, y, 0, u, v, depth));
			ASSERT_TRUE(camera_pick(camera, flat, u, v, px, py));
			EXPECT_NEAR(px, x, 1);
			EXPECT_NEAR(py, y, 1);
		}
}

TEST(Hd2dTest, CameraStaysOnMap)
{
	float last = 0;
	for(int x = -500; x <= 72 * 32 + 500; x += 10)
	{
		Camera camera = camera_for(x, 1000, 0, 1600, 900);
		camera_edges(camera, 72, 72, 0);
		EXPECT_GT(camera.tx, 0);
		EXPECT_LT(camera.tx, 72 * 32);
		if(x > -500)
		{
			EXPECT_GE(camera.tx, last - .1f);
			EXPECT_LE(camera.tx, last + 10.1f);
		}
		last = camera.tx;
	}
}

TEST(Hd2dTest, CameraTurnsWithoutJumps)
{
	for(int width : {36, 252})
		for(int height : {36, 252})
			for(float position : {0.f, .05f, .5f, 1.f})
			{
				const float x = width * 32 * position;
				const float y = height * 32 * position;
				Camera last;
				for(int i = 0; i <= 470; i++)
				{
					Camera camera = camera_for(x, y, 0, 1600, 900);
					camera.pitch = (28 + i * .1f) / 57.29578f;
					camera_edges(camera, width, height, 0);
					if(i > 0)
					{
						ASSERT_NEAR(camera.tx, last.tx, 32);
						ASSERT_NEAR(camera.ty, last.ty, 32);
					}
					last = camera;

					// The centre of the original view stays visible
					float u;
					float v;
					float depth;
					ASSERT_TRUE(camera_project(camera, x, y, 0, u, v, depth));
					ASSERT_NEAR(u, .5f, .501f);
					ASSERT_NEAR(v, .5f, .501f);
				}
			}
}

TEST(Hd2dTest, CameraHoldsHero)
{
	for(int size : {36, 72, 252})
		for(int height : {400, 900, 2400})
			for(float room : {0.4f, 0.6f, 1.f})
				for(float hero : {16.f, 300.f, size * 16.f, size * 32.f - 16})
				{
					const auto limited = [size, height, room](float v)
					{
						Camera camera = camera_for(v, v, 0, height * 16 / 9, height);
						camera_edges(camera, size, size, room);
						return camera;
					};
					const Camera onHero = limited(hero);
					EXPECT_NEAR(camera_held(hero, onHero.tx, hero, onHero.tx), hero, .1f);
					EXPECT_NEAR(camera_held(hero, onHero.ty, hero, onHero.ty), hero, .1f);

					// Scrolling across the map, the camera neither jumps nor moves backwards
					float lastX = 0;
					float lastY = 0;
					for(int v = 0; v <= size * 32; v += 4)
					{
						const Camera camera = limited(v);
						const float x = camera_held(v, camera.tx, hero, onHero.tx);
						const float y = camera_held(v, camera.ty, hero, onHero.ty);
						if(v > 0)
						{
							ASSERT_GE(x, lastX - .01f);
							ASSERT_GE(y, lastY - .01f);
							ASSERT_LE(x, lastX + 7);
							ASSERT_LE(y, lastY + 7);
						}
						lastX = x;
						lastY = y;
					}
				}
}

TEST(Hd2dTest, SettingsAreClamped)
{
	const Config before = cfg;
	EXPECT_TRUE(config_set("bloom", 1000));
	EXPECT_LE(cfg.bloom, 10);
	EXPECT_FALSE(config_set("unknown", 1));
	EXPECT_FALSE(config_set("bloom", NAN));
	cfg = before;
}

TEST(Hd2dTest, PosesBetweenImages)
{
	Spr creature = {};
	creature.anim = 1;
	creature.frames = 6;
	const auto image = [&creature](int number)
	{
		creature.frame = number;
		creature.u = number * 100;
		return creature;
	};
	PoseTrack track;
	EXPECT_EQ(track.advance(image(0), 2, 10, .016), 1); // Nothing to blend with yet
	EXPECT_EQ(track.advance(image(1), 2, 10.1, .016), 1);
	EXPECT_EQ(track.steps, 4);
	EXPECT_EQ(track.advance(image(1), 2, 10.13, .016), 2);
	EXPECT_EQ(track.advance(image(1), 2, 10.3, .016), 4); // The image itself
	EXPECT_EQ(track.advance(image(4), 2, 10.4, .016), 1); // Skipped images are not blended
	EXPECT_EQ(track.steps, 1);
}

TEST(Hd2dTest, MetalShaders)
{
	MetalLayout layout;
	const std::string vertex = metal_shader(
		"#version 320 es\nlayout(location = 2) in vec4 a_c; // comment\nuniform vec4 u_a, u_b[3];\nuniform float u_time;\nflat out int v_kind;\n"
		"void main() { v_kind = int(a_c.x); gl_Position = u_a; }\n",
		true,
		layout
	);
	const std::string fragment = metal_shader(
		"#define NIGHT\nflat in int v_kind;\nuniform float u_time;\nuniform sampler2D u_from[2], u_fog;\nlayout(location = 0) out vec4 o_f[2];\n"
		"#ifdef NIGHT\nuniform vec3 u_moon;\n#else\nuniform vec3 u_sun;\n#endif\n"
		"const vec2 P[2] = vec2[](vec2(0, 1),\n\tvec2(1, 0));\nvoid get(out vec4 c) { c = vec4(P[0], 0, 1); }\nvoid main() { get(o_f[0]); }\n",
		false,
		layout
	);
	const auto has = [](const std::string & text, const std::string & part)
	{
		return text.find(part) != std::string::npos;
	};
	// Both stages use the same places: u_a, three times u_b, u_time, u_moon
	EXPECT_EQ(layout.slots, 6);
	EXPECT_EQ(layout.textures, 3);
	EXPECT_EQ(layout.attributes, 1u << 2);
	EXPECT_TRUE(has(vertex, "float u_time = uniforms[4].x;"));
	EXPECT_TRUE(has(fragment, "float u_time = uniforms[4].x;"));
	EXPECT_TRUE(has(vertex, "int v_kind [[user(v_kind)]] [[flat]];"));
	EXPECT_TRUE(has(fragment, "constant vec2 P[2] = {vec2(0, 1),\n\tvec2(1, 0)};"));
	EXPECT_TRUE(has(fragment, "void get(thread vec4 & c)"));
	EXPECT_TRUE(has(fragment, "o.c1 = s.o_f[1];"));
	EXPECT_TRUE(has(fragment, "sampler2DBorder u_fog"));
	EXPECT_FALSE(has(fragment, "u_sun"));
}
