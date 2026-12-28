/*
 * hd.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "gfx.h"
#include "passes.h"
#include "poses.h"
#include "scene_shaders.h"
#include <algorithm>
#include <cmath>
#include <thread>
#include <unordered_map>
namespace hd
{

struct V3
{
	float x;
	float y;
	float z;
};
static V3 operator+(V3 a, V3 b)
{
	return {a.x + b.x, a.y + b.y, a.z + b.z};
}

static V3 operator-(V3 a, V3 b)
{
	return {a.x - b.x, a.y - b.y, a.z - b.z};
}

static V3 operator*(V3 a, float s)
{
	return {a.x * s, a.y * s, a.z * s};
}

static float dot(V3 a, V3 b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

static V3 cross(V3 a, V3 b)
{
	return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

static V3 norm(V3 a)
{
	float l = sqrtf(dot(a, a));
	return l > 0 ? a * (1 / l) : V3{0, 0, 1};
}

// Programs (p_), textures and render targets (t_), other state (s_)
static GLuint p_compose;
static GLuint p_ground;
static GLuint p_gshadow;
static GLuint p_sea;
static GLuint p_card;
static GLuint p_cshadow;
static GLuint p_ao;
static GLuint p_blur;
static GLuint p_light;
static GLuint p_shaft;
static GLuint p_down;
static GLuint p_up;
static GLuint p_tone;
static GLuint p_taa;
static GLuint p_sharp;
static GLuint p_battle;
static GLuint p_grass;
static GLuint p_focus;
static GLuint p_dof;
static GLuint p_dofmix;
static GLuint p_smoke;
static GLuint p_fogs;
static GLuint s_vao;
static GLuint s_cards;
static GLuint s_inst;
static GLuint s_inst_wet;
static GLuint s_shadow_sampler;
static GLuint s_nodepth_fbo;
static int s_card_n; ///< a sprite is a grid of s_card_n x s_card_n quads
static size_t s_inst_size;
static std::array<GLuint, 2> t_hgt;
static std::array<GLuint, 2> t_shore;
static GLuint t_cell;
static GLuint t_tiles;
static GLuint t_paint;
static GLuint t_hexes;
static GLuint t_fog;
static GLuint t_noise;
static GLuint t_rand;
static GLuint t_vol;
static GLuint t_atlas;
static GLuint t_shape;
static uint32_t s_map;
static int s_mapw;
static int s_maph;
static int s_level = -1;
static struct
{
	GLuint fbo;
	GLuint tex[2];
	int w;
	int h;
	int x;
	int y;
	uint32_t key;
} s_comp; ///< visible ground tiles, one texel per original pixel
static Target t_scene;
static Target t_mirror;
static Target t_shadow;
static Target t_ao;
static Target t_ao2;
static Target t_fogs;
static Target t_smoke;
static Target t_hdr;
static Target t_shaft;
static Target t_ldr;
static Target t_hist[2];
static Target t_out;
static Target t_focus[2];
static Target t_dofh;
static Target t_dof;
static Target t_bloom[6];
static int s_hist;
static int s_focus;
static int s_fno;
static bool s_hist_valid;
static bool s_focus_valid;
static bool s_prev_valid;
static bool s_shadow_ok;
static Camera s_cam;
struct Eye
{
	V3 e; ///< position
	float s; ///< sine of the pitch
	float c; ///< cosine of the pitch
	float f; ///< focal length in pixels
	float y; ///< yaw
	float ys; ///< sine of the yaw
	float yc; ///< cosine of the yaw
};
static Eye s_eye;
static Eye s_prev;
static float s_shadow_far;
static std::array<float, 16> s_lview; ///< from view space to the shadow map
static std::array<float, 16> s_lworld; ///< from world space to the shadow map
static std::array<V3, 4> s_shadow_axis;
static std::array<float, 4> s_shadow_shift;
static float s_meet; ///< how fast the sun rays converge, see fitShadowMap()
struct Drawn
{
	float x;
	float y;
	uint32_t pic;
};
static std::unordered_map<uint32_t, Drawn> s_drawn; ///< position and image of each object in the last frame, for motion vectors
struct Light
{
	V3 p;
	float r;
	V3 c;
};
static std::vector<Light> s_lights;
static std::vector<float> s_fog; ///< visibility of the tiles, as shown
static std::vector<float> s_fog_to; ///< visibility of the tiles, target
static bool s_fog_moves;
static float s_day = -1;
static double s_tide; ///< Time of the sea in seconds. Broader waves are slower, so it depends on water_scale

static GLuint program(const char * name, const std::string & fs)
{
	return gl_program(
		name,
		{
			{GL_VERTEX_SHADER,   FS_VS                   },
            {GL_FRAGMENT_SHADER, std::string(COMMON) + fs}
    }
	);
}

static void target(Target & t, int w, int h, std::initializer_list<GLenum> f, GLenum depth = 0)
{
	if(!t.n && !t.depth_fmt)
	{
		for(GLenum x : f)
			t.fmt[t.n++] = x;
		t.depth_fmt = depth;
	}
	t.resize(std::max(w, 1), std::max(h, 1));
}

static void bind_target(const Target & t)
{
	glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
	glViewport(0, 0, t.w, t.h);
}

void fs_pass()
{
	glBindVertexArray(s_vao);
	glDrawArrays(GL_TRIANGLES, 0, 3);
}

static void clear_target(const Target & t, float v)
{
	const std::array<float, 4> c = {v, v, v, v};
	for(int i = 0; i < t.n; i++)
		glClearNamedFramebufferfv(t.fbo, GL_COLOR, i, c.data());
}

static GLuint map_texture(GLenum fmt, int w, int h, GLenum filter, int levels = 1, GLenum wrap = GL_CLAMP_TO_EDGE)
{
	GLuint t;
	glCreateTextures(GL_TEXTURE_2D, 1, &t);
	glTextureStorage2D(t, levels, fmt, w, h);
	glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : filter);
	glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, filter);
	glTextureParameteri(t, GL_TEXTURE_WRAP_S, wrap);
	glTextureParameteri(t, GL_TEXTURE_WRAP_T, wrap);
	return t;
}

static GLuint map_array(GLenum fmt, int w, int h, int n, GLenum filter)
{
	GLuint t;
	glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &t);
	glTextureStorage3D(t, 1, fmt, w, h, n);
	glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, filter);
	glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, filter);
	glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return t;
}
/// Two channels of tileable value noise with 5 octaves, 256 x 256
static void make_noise()
{
	std::vector<uint8_t> o(256 * 256 * 2);
	for(int k = 0; k < 2; k++)
	{
		auto h = [k](int x, int y, int n)
		{
			uint32_t a = (x % n) * 374761393u + (y % n) * 668265263u + n * 2246822519u + k * 97531u;
			a = (a ^ a >> 13) * 1274126177u;
			return ((a ^ a >> 16) & 0xffff) / 65535.f;
		};
		for(int y = 0; y < 256; y++)
			for(int x = 0; x < 256; x++)
			{
				float s = 0;
				float amp = .5f;
				for(int n = 6; n <= 96; n *= 2, amp *= .5f)
				{
					const float fx = x * n / 256.f;
					const float fy = y * n / 256.f;
					const int a = (int)fx;
					const int b = (int)fy;
					float u = fx - a;
					float v = fy - b;
					u = u * u * (3 - 2 * u);
					v = v * v * (3 - 2 * v);
					s += amp * ((h(a, b, n) * (1 - u) + h(a + 1, b, n) * u) * (1 - v) + (h(a, b + 1, n) * (1 - u) + h(a + 1, b + 1, n) * u) * v);
				}
				o[(y * 256 + x) * 2 + k] = static_cast<uint8_t>(std::clamp((s - .484f) * 1.7f * 255 + 127.5f, 0.f, 255.f));
			}
	}
	t_noise = map_texture(GL_RG8, 256, 256, GL_LINEAR, 1, GL_REPEAT);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTextureSubImage2D(t_noise, 0, 0, 0, 256, 256, GL_RG, GL_UNSIGNED_BYTE, o.data());
	uint32_t r = 1;
	for(int i = 0; i < 65536; i++)
	{
		r = r * 1664525u + 1013904223u;
		o[i] = r >> 24;
	}
	t_rand = map_texture(GL_R8, 256, 256, GL_LINEAR, 1, GL_REPEAT);
	glTextureSubImage2D(t_rand, 0, 0, 0, 256, 256, GL_RED, GL_UNSIGNED_BYTE, o.data());
}

/// Tileable cellular noise, 64^3: large shapes (cells of 1/4, 1/8 and 1/16) and details
static void make_volume()
{
	const int N = 64;
	std::vector<uint8_t> o(static_cast<size_t>(N) * N * N * 2);
	auto cells = [](float x, float y, float z, int n)
	{
		// 1 at the feature points, 0 far from them
		x *= n;
		y *= n;
		z *= n;
		const int i = (int)x;
		const int j = (int)y;
		const int k = (int)z;
		float best = 9;
		for(int c = 0; c < 27; c++)
		{
			const int a = i + c % 3 - 1;
			const int b = j + c / 3 % 3 - 1;
			const int d = k + c / 9 - 1;
			uint32_t h = ((a + n) % n) * 374761393u + ((b + n) % n) * 668265263u + ((d + n) % n) * 2246822519u + n * 97531u;
			h = (h ^ h >> 13) * 1274126177u;
			h ^= h >> 16;
			const float u = a + (h & 1023) / 1023.f - x;
			const float v = b + (h >> 10 & 1023) / 1023.f - y;
			const float w = d + (h >> 20 & 1023) / 1023.f - z;
			best = std::min(best, u * u + v * v + w * w);
		}
		return std::max(1 - sqrtf(best), 0.f);
	};
	auto slab = [&](int z0, int z1)
	{
		for(int z = z0; z < z1; z++)
			for(int y = 0; y < N; y++)
				for(int x = 0; x < N; x++)
				{
					const float a = (x + .5f) / N;
					const float b = (y + .5f) / N;
					const float c = (z + .5f) / N;
					const float f8 = cells(a, b, c, 8);
					const float f16 = cells(a, b, c, 16);
					const float v[2] = {cells(a, b, c, 4) * .62f + f8 * .26f + f16 * .12f, f8 * .55f + f16 * .45f};
					for(int k = 0; k < 2; k++)
						o[((static_cast<size_t>(z) * N + y) * N + x) * 2 + k] = static_cast<uint8_t>(std::clamp((v[k] - .12f) * 1.5f * 255, 0.f, 255.f));
				}
	};
	std::vector<std::thread> th;
	for(int i = 0; i < 8; i++)
		th.emplace_back(slab, i * N / 8, (i + 1) * N / 8);
	for(auto & t : th)
		t.join();
	glCreateTextures(GL_TEXTURE_3D, 1, &t_vol);
	glTextureStorage3D(t_vol, 1, GL_RG8, N, N, N);
	for(GLenum e : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R})
		glTextureParameteri(t_vol, e, GL_REPEAT);
	glTextureParameteri(t_vol, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTextureParameteri(t_vol, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTextureSubImage3D(t_vol, 0, 0, 0, 0, N, N, N, GL_RG, GL_UNSIGNED_BYTE, o.data());
}

bool hd_init()
{
	s_card_n = g_mobile ? 6 : 12;
	const std::string card_vs = "#define CARD_N " + std::to_string(s_card_n) + "\n";
	const std::string sc = SCENE;
	const std::string sh = std::string("#define SHADOW\n") + SCENE;
	p_compose = gl_program(
		"ground tiles",
		{
			{GL_VERTEX_SHADER,   FS_VS     },
            {GL_FRAGMENT_SHADER, COMPOSE_FS}
    }
	);
	p_battle = gl_program(
		"battlefield",
		{
			{GL_VERTEX_SHADER,   FS_VS    },
            {GL_FRAGMENT_SHADER, BATTLE_FS}
    }
	);
	p_grass = gl_program(
		"grass",
		{
			{GL_VERTEX_SHADER,   sc + GROUND_LIB + GRASS_VS},
            {GL_FRAGMENT_SHADER, sc + GBUF + GRASS_FS      }
    }
	);
	p_ground = gl_program(
		"ground",
		{
			{GL_VERTEX_SHADER,   sc + GROUND_VS           },
			{GL_FRAGMENT_SHADER,
			 sc + "uniform sampler2D u_comp;\n#define ART(p) texelFetch(u_comp, clamp(p, ivec2(0), textureSize(u_comp, 0) - 1), 0)\n"
				 + ENLARGE + GROUND_LIB + GBUF + GROUND_FS}
    }
	);
	p_gshadow = gl_program(
		"ground shadow",
		{
			{GL_VERTEX_SHADER,   sh + GROUND_VS      },
            {GL_FRAGMENT_SHADER, "\nvoid main() {}\n"}
    }
	);
	p_sea = gl_program(
		"sea",
		{
			{GL_VERTEX_SHADER,   sc + SEA_VS                                     },
            {GL_FRAGMENT_SHADER, sc + GROUND_LIB + FFT_WAVES_GLSL + GBUF + SEA_FS}
    }
	);
	const std::string card = std::string(CARD_ART) + ENLARGE + CARD_FS;
	p_card = gl_program(
		"sprites",
		{
			{GL_VERTEX_SHADER,   card_vs + sc + CARD_VS},
            {GL_FRAGMENT_SHADER, sc + GBUF + card      }
    }
	);
	p_cshadow = gl_program(
		"sprite shadows",
		{
			{GL_VERTEX_SHADER,   card_vs + sc + CARD_VS},
            {GL_FRAGMENT_SHADER, sh + card             }
    }
	);
	p_ao = program("ao", AO_FS);
	p_blur = program("blur", BLUR_FS);
	p_light = program("light", LIGHT_FS);
	p_shaft = program("shafts", SHAFT_FS);
	p_down = program("bloom down", DOWN_FS);
	p_up = program("bloom up", UP_FS);
	p_tone = program("tone", TONE_FS);
	p_sharp = program("sharpen", SHARP_FS);
	p_taa = program("taa", std::string(REPROJ) + TAA_FS);
	p_focus = program("focus", FOCUS_FS);
	p_dof = program("depth of field", DOF_FS);
	p_dofmix = program("depth of field mix", DOFMIX_FS);
	p_smoke = program("smoke", SMOKE_FS);
	p_fogs = program("unexplored areas", FOG_FS);
	glGenVertexArrays(1, &s_vao);
	glGenVertexArrays(1, &s_cards);
	glGenBuffers(1, &s_inst);
	glGenBuffers(1, &s_inst_wet);
	glBindVertexArray(s_cards);
	for(int i = 0; i < 7; i++)
	{
		glEnableVertexAttribArray(i);
		glVertexAttribDivisor(i, 1);
	}
	glGenSamplers(1, &s_shadow_sampler);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	t_atlas = map_array(GL_RGBA8, ATLAS, ATLAS, ATLAS_LAYERS, GL_LINEAR);
	t_shape = map_array(GL_RGB8, SHAPE, SHAPE, MAX_SHAPES, GL_LINEAR);
	t_hexes = map_texture(GL_RGBA32F, 17, 11, GL_NEAREST);
	make_noise();
	make_volume();
	glGenFramebuffers(1, &s_nodepth_fbo);
	glGenFramebuffers(1, &s_comp.fbo);
	return !g_gl_failed;
}

/// Rotates a direction by the yaw of the camera
static V3 turn(V3 d)
{
	return {d.x * s_eye.yc + d.y * s_eye.ys, d.y * s_eye.yc - d.x * s_eye.ys, d.z};
}

/// Inverse of turn()
static V3 unturn(V3 d)
{
	return {d.x * s_eye.yc - d.y * s_eye.ys, d.y * s_eye.yc + d.x * s_eye.ys, d.z};
}

static V3 dir_view(V3 d)
{
	d = turn(d);
	return {d.x, -d.y * s_eye.s + d.z * s_eye.c, -d.y * s_eye.c - d.z * s_eye.s};
}

static V3 to_view(V3 w)
{
	return dir_view(w - s_eye.e);
}

static V3 from_view(V3 v)
{
	return s_eye.e + unturn({v.x, -v.y * s_eye.s - v.z * s_eye.c, v.y * s_eye.c - v.z * s_eye.s});
}

/// View space position of a point of a sprite: x and up are pixels of the image, back selects the rear surface. Must match CARD_VS
static V3 card_point(const Land & l, const Inst & s, float x, float up, int back)
{
	const Shape & q = g_shapes[static_cast<int>(s.c[3])];
	const float u = x / s.b[2];
	const float v = up / s.b[3];
	const float front = shape_at(q, u, v, 0);
	const float at_ = shape_at(q, u, v, 2);
	const float k = s.e[2];
	const float T = thing_height();
	const float px = (s.a[0] + ((int)s.d[2] & 128 ? s.b[2] - x : x) - s.e[0]) * k;
	const float foot = s.a[1] - s.e[1];
	const float py = (up - foot) * T * k;
	const float base = (at_ - foot) * T * k;
	const float depth = (front - at_) * k;
	const bool turns = s.e[3] > .5f;
	V3 A = to_view(V3{s.e[0] + (turns ? 0 : px), s.e[1], land_height(l, s.e[0], s.e[1]) + std::max(s.e[3] - 1, 0.f)});
	if(turns)
		A.x += px;
	const V3 N = {0, s_eye.s, s_eye.c};
	const V3 U = {0, s_eye.c, -s_eye.s}; // Must match stand()
	const float H = std::max(-dot(A, U), 1.f);
	const float g = H / std::max(H - std::min(py, base) * s_eye.c, H * .2f);
	V3 P = A + V3{0, py, 0};
	if(py <= base)
		P = P * g;
	else
	{
		const float over = std::max(atan2f(H, dot(A, N)) - 1.19f, 0.f);
		const float high = H - py * s_eye.c;
		const V3 n = N * cosf(over) - U * sinf(over);
		float m = (dot((A + V3{0, base, 0}) * g, n) + depth * cosf(over)) / std::max(dot(P, n), 1.f);
		if(high > H * .2f)
			m = std::min(m, H / high);
		P = P * m;
	}
	return back ? P + N * ((shape_at(q, u, v, 1) - front) * k) : P;
}

/// Blurs over about 4 tiles with running sums. Tiles outside the map count as 1
static void blur_fog(const std::vector<float> & f, int w, int h, std::vector<float> & o)
{
	const int R = 3;
	o = f;
	std::vector<float> l(std::max(w, h) + 2 * R + 1, 1.f);
	const auto line = [&](float * p, int n, int step)
	{
		for(int i = 0; i < n; i++)
			l[R + i] = p[i * step];
		std::fill(l.begin() + R + n, l.begin() + n + 2 * R + 1, 1.f);
		float sum = 0;
		for(int i = 0; i < 2 * R; i++)
			sum += l[i];
		for(int i = 0; i < n; i++)
		{
			sum += l[i + 2 * R];
			p[i * step] = sum / (2 * R + 1);
			sum -= l[i];
		}
	};
	for(int pass = 0; pass < 2; pass++)
	{
		for(int y = 0; y < h; y++)
			line(&o[static_cast<size_t>(y) * w], w, 1);
		for(int x = 0; x < w; x++)
			line(&o[x], h, w);
	}
}

static void upload_fog(float dt)
{
	if(!s_fog_moves)
		return;
	const float k = 1 - expf(-dt * 5);
	float most = 0;
	for(size_t i = 0; i < s_fog.size(); i++)
	{
		const float d = s_fog_to[i] - s_fog[i];
		s_fog[i] += d * k;
		most = std::max(most, fabsf(d));
	}
	if(most < .004f)
	{
		s_fog = s_fog_to;
		s_fog_moves = false;
	}
	static std::vector<float> wide;
	blur_fog(s_fog, s_mapw, s_maph, wide);
	std::vector<uint8_t> px(s_fog.size() * 2);
	for(size_t i = 0; i < s_fog.size(); i++)
	{
		px[i * 2] = static_cast<uint8_t>(s_fog[i] * 255 + .5f);
		px[i * 2 + 1] = static_cast<uint8_t>(std::clamp(wide[i], 0.f, 1.f) * 255 + .5f);
	}
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTextureSubImage2D(t_fog, 0, 0, 0, s_mapw, s_maph, GL_RG, GL_UNSIGNED_BYTE, px.data());
	target(t_fogs, (s_mapw + 4) * 4, (s_maph + 4) * 4, {GL_RG16F});
	bind_target(t_fogs);
	glUseProgram(p_fogs);
	glBindTextureUnit(0, t_fog);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	fs_pass();
}

static void upload_sprites(const std::vector<SprUpload> & up, const std::vector<std::pair<int, Shape>> & sh)
{
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	for(auto & u : up)
		glTextureSubImage3D(t_atlas, 0, u.u, u.v, u.layer, u.w, u.h, 1, GL_RGBA, GL_UNSIGNED_BYTE, u.px.data());
	for(auto & s : sh)
		glTextureSubImage3D(t_shape, 0, 0, 0, s.first, SHAPE, SHAPE, 1, GL_RGB, GL_UNSIGNED_BYTE, s.second.d);
}

void hd_upload(const World & f)
{
	std::vector<SprUpload> up;
	std::vector<std::pair<int, Shape>> sh;
	bool reset;
	scene_uploads(up, sh, reset);
	if(reset)
		poses_reset();
	upload_sprites(up, sh);
	const MapData & m = *f.map;
	bool fresh = false;
	if(m.id != s_map)
	{
		s_map = m.id;
		s_mapw = m.w;
		s_maph = m.h;
		fresh = true;
		glDeleteTextures(2, t_hgt.data());
		glDeleteTextures(2, t_shore.data());
		glDeleteTextures(1, &t_cell);
		glDeleteTextures(1, &t_tiles);
		glDeleteTextures(1, &t_fog);
		t_hgt[1] = t_shore[1] = 0;
		for(int l = 0; l < m.levels; l++)
		{
			const Land & d = m.land[l];
			t_hgt[l] = map_texture(GL_R16F, d.w, d.h, GL_LINEAR);
			t_shore[l] = map_texture(GL_R16F, d.sw, d.sh, GL_LINEAR);
			glTextureSubImage2D(t_hgt[l], 0, 0, 0, d.w, d.h, GL_RED, GL_FLOAT, d.z.data());
			glTextureSubImage2D(t_shore[l], 0, 0, 0, d.sw, d.sh, GL_RED, GL_FLOAT, d.shore.data());
		}
		t_cell = map_texture(GL_RGBA16UI, m.w, m.h * m.levels, GL_NEAREST);
		glTextureSubImage2D(t_cell, 0, 0, 0, m.w, m.h * m.levels, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT, m.cell.data());
		t_tiles = map_array(GL_RGBA8, 32, 32, std::max(m.n, 1), GL_NEAREST);
		if(m.n)
			glTextureSubImage3D(t_tiles, 0, 0, 0, 0, 32, 32, m.n, GL_RGBA, GL_UNSIGNED_BYTE, m.px.data());
		if(!m.paint.empty())
		{
			if(!t_paint)
				t_paint = map_texture(GL_RGBA8, PAINT_W, PAINT_H, GL_LINEAR);
			glTextureSubImage2D(t_paint, 0, 0, 0, PAINT_W, PAINT_H, GL_RGBA, GL_UNSIGNED_BYTE, m.paint.data());
		}
		t_fog = map_texture(GL_RG8, m.w, m.h, GL_LINEAR, 1, GL_CLAMP_TO_BORDER);
		const std::array<float, 4> one = {1, 1, 1, 1};
		glBindTexture(GL_TEXTURE_2D, t_fog);
		glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, one.data());
	}
	if(f.z != s_level)
	{
		s_level = f.z;
		fresh = true;
	}
	s_fog_to.resize(f.fog.size());
	for(size_t i = 0; i < f.fog.size(); i++)
	{
		const float v = f.fog[i] / 255.f;
		if(fabsf(v - s_fog_to[i]) > .001f)
		{
			s_fog_to[i] = v;
			s_fog_moves = true;
		}
	}
	if(fresh)
	{
		s_fog = s_fog_to;
		s_fog_moves = true;
		s_comp.key = 0;
		s_hist_valid = s_prev_valid = s_focus_valid = false;
	}
}

/// Draws the visible ground tiles into s_comp
static void compose(const World & f)
{
	const uint32_t key = static_cast<uint32_t>(f.wx + 64) | static_cast<uint32_t>(f.wy + 64) << 9 | static_cast<uint32_t>(f.z) << 18 | 1u << 31;
	const int w = f.wn * 32;
	const int h = f.wm * 32;
	if(w <= 0 || h <= 0 || (key == s_comp.key && w <= s_comp.w && h <= s_comp.h))
		return;
	s_comp.key = key;
	s_comp.x = f.wx * 32;
	s_comp.y = f.wy * 32;
	if(w > s_comp.w || h > s_comp.h)
	{
		s_comp.w = std::max(w, s_comp.w);
		s_comp.h = std::max(h, s_comp.h);
		glDeleteTextures(2, s_comp.tex);
		for(int i = 0; i < 2; i++)
		{
			s_comp.tex[i] = map_texture(GL_RGBA8, s_comp.w, s_comp.h, GL_LINEAR, 7);
			glTextureParameterf(s_comp.tex[i], GL_TEXTURE_MAX_ANISOTROPY, 8.f);
			glNamedFramebufferTexture(s_comp.fbo, GL_COLOR_ATTACHMENT0 + i, s_comp.tex[i]);
		}
		glNamedFramebufferDrawBuffers(s_comp.fbo, 2);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, s_comp.fbo);
	glViewport(0, 0, s_comp.w, s_comp.h);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	if(const MapData & m = *f.map; !m.paint.empty())
	{
		glUseProgram(p_battle);
		glUniform4f(
			L(p_battle, "u_arena"),
			static_cast<float>(m.ox),
			static_cast<float>(m.oy),
			static_cast<float>(m.ground),
			static_cast<float>((m.siege > 0) + (m.deck ? 2 : 0) + (m.deck == 2 ? 4 : 0))
		);
		glUniform1i(L(p_battle, "u_special"), m.special);
		glUniform1f(L(p_battle, "u_top"), static_cast<float>(m.top));
		glBindTextureUnit(0, t_paint);
	}
	else
	{
		glUseProgram(p_compose);
		glUniform4i(L(p_compose, "u_org"), s_comp.x, s_comp.y, s_mapw, s_maph);
		glUniform1i(L(p_compose, "u_level"), f.z);
		glBindTextureUnit(3, t_cell);
		glBindTextureUnit(1, t_tiles);
	}
	fs_pass();
	for(GLuint t : s_comp.tex)
		glGenerateTextureMipmap(t);
}

/// Reads the sprites from the given buffer, starting at sprite `first`; s_cards must be bound
static void card_source(GLuint buffer, int first)
{
	glBindBuffer(GL_ARRAY_BUFFER, buffer);
	for(int i = 0; i < 7; i++)
		glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, sizeof(Inst), reinterpret_cast<void *>(first * sizeof(Inst) + i * 16));
}

static float s_sea_level = -4;
static void scene_uniforms(GLuint p, int w, int h, float jx, float jy, float time)
{
	glUseProgram(p);
	glUniform4f(L(p, "u_eye"), s_eye.e.x, s_eye.e.y, s_eye.e.z, time);
	glUniform4f(L(p, "u_cam"), s_eye.s, s_eye.c, s_eye.f, s_eye.y);
	glUniform4f(L(p, "u_view"), static_cast<float>(w), static_cast<float>(h), jx, jy);
	glUniform4f(L(p, "u_peye"), s_prev.e.x, s_prev.e.y, s_prev.e.z, 0);
	glUniform4f(L(p, "u_pcam"), s_prev.s, s_prev.c, s_prev.f, s_prev.y);
	glUniform1f(L(p, "u_level"), s_sea_level);
	glUniform4f(L(p, "u_win"), static_cast<float>(s_comp.x), static_cast<float>(s_comp.y), 1.f / s_comp.w, 1.f / s_comp.h);
	glUniform4f(L(p, "u_lev"), static_cast<float>(s_mapw), static_cast<float>(s_maph), static_cast<float>(s_level), cfg.detail);
	glUniform1f(L(p, "u_tall"), thing_height());
	glUniform1f(L(p, "u_crisp"), cfg.sharpen * 1.6f);
	glBindTextureUnit(0, t_hgt[s_level]);
	glBindTextureUnit(1, s_comp.tex[0]);
	glBindTextureUnit(2, s_comp.tex[1]);
	glBindTextureUnit(3, t_cell);
	glBindTextureUnit(6, t_shore[s_level]);
}

static void set_common(GLuint p, int vw, int vh, int tw, int th)
{
	glUseProgram(p);
	glUniform4f(L(p, "u_proj"), vw / 2.f - .5f, vh / 2.f - .5f, s_eye.f, s_eye.f);
	glUniform4f(L(p, "u_game"), static_cast<float>(vw), static_cast<float>(vh), static_cast<float>(tw), static_cast<float>(th));
}

static void reprojection(GLuint p)
{
	glUniform4f(L(p, "u_peye"), s_prev.e.x, s_prev.e.y, s_prev.e.z, 0);
	glUniform4f(L(p, "u_pcam"), s_prev.s, s_prev.c, s_prev.f, s_prev.y);
	glUniform4f(L(p, "u_eye2"), s_eye.e.x, s_eye.e.y, s_eye.e.z, 0);
	glUniform4f(L(p, "u_cam2"), s_eye.s, s_eye.c, s_eye.f, s_eye.y);
}

static void tex(GLuint p, int unit, const char * name, GLuint t)
{
	glBindTextureUnit(unit, t);
	glUniform1i(L(p, name), unit);
}

static float halton(int i, int b)
{
	float f = 1;
	float r = 0;
	for(; i > 0; i /= b)
	{
		f /= b;
		r += f * (i % b);
	}
	return r;
}

static int scaled(int size)
{
	return std::max(64, static_cast<int>(size * std::clamp(cfg.render_scale, .25f, 2.f) + .5f));
}

/// Upper limit of the light arrays in the shaders
constexpr int MAX_LIGHTS = 48;

/// Renders one frame. The passes share the values that beginFrame() and setSun() compute
class FrameRenderer
{
	/// Smoke above a volcano
	struct Plume
	{
		V3 p;
		float distance;
		float seed;
		const Vent * vent;
	};

	const Config & h = cfg;
	const World & b;
	const double now;
	const Land & land;
	const Battle * const fight;
	const int sw; ///< width of the 3D view
	const int sh; ///< height of the 3D view
	const int aw; ///< width of the passes at half resolution
	const int ah; ///< height of the passes at half resolution
	const float time;
	float dt = 0;
	int fno = 0; ///< frame number, varies the noise and the jitter
	float jx = 0; ///< TAA jitter in clip space
	float jy = 0;
	int part = 0; ///< size of a smoke pixel, 0: no smoke
	float partx = 0; ///< offset of the smoke pixels in this frame. TAA combines them to the full detail
	float party = 0;
	bool reproj_ok = false; ///< the last frame can be reprojected

	bool under = false; ///< underground lighting
	V3 sunw = {}; ///< direction to the sun in world space
	V3 sun = {}; ///< direction to the sun in view space
	V3 sunc = {}; ///< colour of the direct light
	V3 ambient = {}; ///< colour of the ambient light
	V3 skyh = {}; ///< sky colour at the horizon
	V3 skyz = {}; ///< sky colour at the zenith
	float power = 0;
	float warm = 0;
	float daylight = 0;
	float sky = 0;
	float share = 0;
	float all = 0;
	float night = 0; ///< 0..1

	const int nd = b.flats; ///< sprites that lie flat
	const int nc = b.stands; ///< sprites that stand
	const int np = static_cast<int>(b.spr.size()) - nd - nc; ///< marks above the sprites
	const int card = s_card_n * s_card_n * 6; ///< vertices of a sprite
	std::vector<Inst> in;
	std::unordered_map<uint32_t, Drawn> drawn;
	std::vector<Plume> plumes;
	std::vector<Inst> wet; ///< sprites that are reflected in water
	inline static std::array<int, 4> shore_; ///< bounds of the visible water
	bool sea = false; ///< water is visible

	// Grid of the ground mesh: origin, cell size in pixels, number of cells
	static constexpr float step = 8;
	const float gx0 = b.wx * 32.f;
	const float gy0 = b.wy * 32.f;
	const int gcx = b.wn * 4;
	const int gcy = b.wm * 4;

	GLuint picture = 0; ///< result of the last pass
	bool shafts = false;

	void beginFrame();
	void setSun();
	void addLight(V3 p, float r, V3 c);
	void collectSprites();
	void addBattleLights();
	void limitLights();
	void uploadSprites();
	void fitShadowMap(int size);
	void drawShadowMap();
	void drawScene();
	void drawGround();
	void findSea();
	void drawSea();
	void drawCards(int mode, int base, int n, int verts, GLuint from = s_inst);
	void drawSprites();
	void drawReflections();
	void drawAmbientOcclusion();
	void lightUniforms(GLuint p);
	void drawSmoke();
	void drawLighting();
	void drawDepthOfField();
	void drawShafts();
	void drawBloom();
	void toneMap();
	void sharpen();
	void resolve();

public:
	FrameRenderer(const World & b, int width, int height, double now);
	GLuint render();
};

FrameRenderer::FrameRenderer(const World & b, int width, int height, double now)
	: b(b)
	, now(now)
	, land(b.map->land[b.z])
	, fight(b.battle.get())
	, sw(scaled(width))
	, sh(scaled(height))
	, aw(std::max(1, sw / 2))
	, ah(std::max(1, sh / 2))
	, time(static_cast<float>(fmod(now, 3600.0)))
{
}

GLuint FrameRenderer::render()
{
	beginFrame();
	setSun();
	collectSprites();
	if(fight && h.lights > 0)
		addBattleLights();
	limitLights();
	uploadSprites();
	compose(b);
	findSea();
	if(sea)
	{
		s_tide += dt / sqrtf(h.water_scale);
		fft_waves_update(s_tide);
	}
	drawShadowMap();
	drawScene();
	drawAmbientOcclusion();
	drawSmoke();
	drawLighting();
	drawDepthOfField();
	drawShafts();
	drawBloom();
	toneMap();
	resolve();
	return picture;
}

void FrameRenderer::beginFrame()
{
	static double before;
	dt = static_cast<float>(std::clamp(now - before, 0.0, .1));
	before = now;
	static float gr;
	const float g1 = land_height(land, b.cx, b.cy);
	gr = s_prev_valid ? gr + (g1 - gr) * (1 - expf(-dt * 4)) : g1;
	s_cam = fight ? battle_camera(b) : camera_for(b.cx, b.cy, gr, b.rw, b.rh);
	s_sea_level = b.map->deck ? -70.f : -4.f;
	s_eye.s = sinf(s_cam.pitch);
	s_eye.c = cosf(s_cam.pitch);
	s_eye.f = sh / 2.f / tanf(s_cam.fov / 2);
	s_eye.y = s_cam.yaw;
	s_eye.ys = sinf(s_cam.yaw);
	s_eye.yc = cosf(s_cam.yaw);
	s_eye.e = V3{s_cam.tx, s_cam.ty, s_cam.tz} + unturn({0, s_cam.dist * s_eye.c, s_cam.dist * s_eye.s});
	if(!s_prev_valid || fabsf(s_prev.e.x - s_eye.e.x) > 400 || fabsf(s_prev.e.y - s_eye.e.y) > 400 || fabsf(s_prev.f - s_eye.f) > .01f)
	{
		s_prev = s_eye;
		s_hist_valid = false;
		s_drawn.clear();
	}
	reproj_ok = s_prev_valid && s_hist_valid;

	glBindTextureUnit(15, t_rand);
	upload_fog(dt);
	fno = ++s_fno;
	const float jpx = h.taa ? halton(fno % 8 + 1, 2) - .5f : 0;
	const float jpy = h.taa ? halton(fno % 8 + 1, 3) - .5f : 0;
	jx = jpx * 2 / sw;
	jy = jpy * 2 / sh;
	partx = h.taa ? halton(fno % 16 + 1, 2) - .5f : 0;
	party = h.taa ? halton(fno % 16 + 1, 3) - .5f : 0;
}

void FrameRenderer::setSun()
{
	under = b.under || (fight && b.map->ground == T_CAVE);
	const float day = h.week ? std::clamp(static_cast<float>(b.day), 1.f, 7.f) : 4.f;
	s_day = s_day < 0 ? day : s_day + (day - s_day) * (1 - expf(-dt * 1.2f));
	const float d4 = (s_day - 4) / 3; // -1..1
	const float az = (h.sun_azimuth + d4 * 26) / 57.29578f;
	const float el = (under ? 76.f : std::clamp(h.sun_elevation + 6 - 16 * d4 * d4, 5.f, 89.f)) / 57.29578f;
	sunw = {sinf(az) * cosf(el), -cosf(az) * cosf(el), sinf(el)};
	sun = dir_view(sunw);
	power = h.sun * (under ? .45f : 1.f);
	warm = std::max(d4, 0.f);
	const float cool = std::max(-d4, 0.f);
	daylight = std::min(h.sun, 1.f);
	sky = std::max(h.sky, 0.f) * (.32f + .68f * daylight);
	share = std::max(.62f, h.shadow_strength);
	all = sky * (1 - share) + daylight * share;
	night = std::clamp(1 - all * 1.4f, 0.f, 1.f);
	sunc = under ? V3{.70f, .82f, 1.f} : V3{1.f, .95f - .17f * warm - .05f * cool, .86f - .36f * warm - .04f * cool};
	ambient = under ? V3{.74f, .78f, .92f} : V3{1.f + .05f * warm, 1.f - .04f * warm - .02f * cool, 1.f - .14f * warm + .03f * cool};
	ambient = {ambient.x * (1 - .42f * (1 - daylight)), ambient.y * (1 - .22f * (1 - daylight)), ambient.z * (1 + .2f * (1 - daylight))};
	if(under)
	{
		skyh = {.10f, .12f, .17f};
		skyz = {.05f, .06f, .09f};
	}
	else
	{
		skyh = {.62f + .22f * warm, .70f - .08f * warm, .76f - .22f * warm};
		skyz = {.26f + .10f * warm, .44f - .06f * warm, .66f - .10f * warm};
	}
	skyh = skyh * std::max(all, .05f);
	skyz = skyz * std::max(all, .05f);
}

/// Adds a point light. Lights close to each other are merged

void FrameRenderer::addLight(V3 p, float r, V3 c)
{
	Light l = {to_view(p), r, c};
	if(l.p.z <= 0)
		return;
	for(Light & o : s_lights)
		if(V3 d = o.p - l.p; dot(d, d) < .06f * (o.r + l.r) * (o.r + l.r))
		{
			o.c = o.c + l.c * .35f;
			o.r = std::max({o.r, l.r, std::min(o.r * 1.03f, l.r * 1.4f)});
			return;
		}
	s_lights.push_back(l);
}

void FrameRenderer::collectSprites()
{
	in.resize(b.spr.size());
	drawn.reserve(b.spr.size());
	s_lights.clear();
	for(size_t i = 0; i < b.spr.size(); i++)
	{
		const Spr & s = b.spr[i];
		const float X = s.x;
		const float Y = s.y;
		const float AX = s.ax;
		const float AY = s.ay;
		float mx = 0;
		float my = 0;
		float fresh = 0;
		const float px = fight ? AX : X;
		const float py = fight ? AY : Y;
		if(s.uid)
		{
			const uint32_t pic = pic_key(s.u, s.v, s.layer);
			if(auto it = s_drawn.find(s.uid); it != s_drawn.end())
			{
				mx = px - it->second.x;
				my = py - it->second.y;
				fresh = pic != it->second.pic && (fight || s.fx & FX_HERO); // Other objects blend into their next picture
				if(fabsf(mx) + fabsf(my) > 80)
				{
					mx = my = 0;
					fresh = 1;
				}
			}
			drawn[s.uid] = {px, py, pic};
		}
		const bool shaped = s.shape < MAX_SHAPES;
		const float W = shaped ? g_shapes[s.shape].w : 32;
		const float H = shaped ? g_shapes[s.shape].h : 32;
		in[i] = {
			{X,					   Y,						   static_cast<float>(s.ox),     static_cast<float>(s.oy)                   },
			{static_cast<float>(s.w), static_cast<float>(s.h),     W,                            H                                          },
			{static_cast<float>(s.u), static_cast<float>(s.v),     static_cast<float>(s.layer),  shaped ? static_cast<float>(s.shape) : -1.f},
			{mx,					  my,						  static_cast<float>(s.fx),     fresh * 2 + s.fade / 256.f                 },
			{AX,					  AY,						  s.scale ? s.scale : 1.f,      s.turn                                     },
			{(s.line & 255) / 255.f,  (s.line >> 8 & 255) / 255.f, (s.line >> 16 & 255) / 255.f, (s.line >> 24) / 255.f                     },
			{(s.tint & 255) / 255.f,  (s.tint >> 8 & 255) / 255.f, (s.tint >> 16 & 255) / 255.f, (s.tint >> 24) / 255.f                     }
		};
		if((s.fx & FX_GLOW || (s.fx & FX_LAMP && night > .1f)) && s.emit > 6 && shaped && h.lights > 0)
		{
			const float amp = std::min(sqrtf(s.emit) / 14.f, 1.5f) * (.88f + .08f * sinf(time * 11 + i) + .04f * sinf(time * 23 + i * 3))
							* (fight && !(s.fx & FX_SOFT) ? .55f : 1.f);
			V3 c = {(s.glow & 255) / 255.f, (s.glow >> 8 & 255) / 255.f, (s.glow >> 16 & 255) / 255.f};
			if(!(s.fx & FX_GLOW))
				c = V3{1.f, .66f, .30f} * night;
			addLight(
				(static_cast<int>(i) < nd ? V3{X + s.ex, Y - s.ey, land_height(land, X + s.ex, Y - s.ey)} : from_view(card_point(land, in[i], s.ex, s.ey, 0)))
					+ V3{0, 10, 6},
				80 + 130 * amp,
				c * (2.1f * amp)
			);
		}
		if(s.vent && shaped && static_cast<int>(i) >= nd)
		{
			const Vent & v = VENTS[s.vent - 1];
			const V3 q = card_point(land, in[i], v.x, H - v.y, 0);
			// Moved toward the camera, in front of the sprite
			plumes.push_back({from_view(q * (1 - (v.r0 + 4) / std::max(q.z, 100.f))), q.z, static_cast<float>(s.uid * 37 % 101) * .173f, &v});
			if(h.lights > 0 && h.volcano_glow > 0)
				addLight(
					from_view(q) + V3{0, 12, 10},
					60 + v.r0 * 12,
					V3{1.f, .36f, .10f} * (h.volcano_glow * (.9f + .35f * night) * (.9f + .1f * sinf(time * 7 + i)))
				);
		}
		if(s.fx & FX_ACTIVE && s.type == 0x22 && (under || night > .1f) && h.lights > 0 && !(s.uid & 1))
			addLight({X + 48, Y + 6, land_height(land, X + 48, Y) + 60}, 330, V3{1.f, .74f, .42f} * (under ? 1.5f : 1.5f * night)); // Lamp of a building
	}
}

void FrameRenderer::addBattleLights()
{
	for(const Plant & p : b.map->plants)
	{
		if(p.kind == M_CRYSTAL)
			addLight({p.x, p.y + 6, p.z + 40 * p.size}, 230, V3{p.r, p.g, p.b} * 1.3f);
		if((p.kind == M_TORCH || p.kind == M_LAMP) && night > .1f)
		{
			const float flicker = .92f + .06f * sinf(time * 9 + p.x) + .05f * sinf(time * 21 + p.y * 3);
			addLight({p.x, p.y + 8, p.z + (p.kind == M_TORCH ? 68 : 12)}, 460, V3{1.f, .66f, .34f} * (2.3f * night * flicker));
		}
	}
}

void FrameRenderer::limitLights()
{
	std::sort(
		s_lights.begin(),
		s_lights.end(),
		[](const Light & x, const Light & y)
		{
			return (x.c.x + x.c.y + x.c.z) * x.r / std::max(x.p.z, 1.f) > (y.c.x + y.c.y + y.c.z) * y.r / std::max(y.p.z, 1.f);
		}
	);
	if(s_lights.size() > MAX_LIGHTS)
		s_lights.resize(MAX_LIGHTS);
}

void FrameRenderer::uploadSprites()
{
	if(in.size() * sizeof(Inst) > s_inst_size)
	{
		s_inst_size = in.size() * sizeof(Inst) * 3 / 2;
		glNamedBufferData(s_inst, s_inst_size, nullptr, GL_STREAM_DRAW);
	}
	poses_begin(b.map->id, fight ? h.creature_interp : 0, dt);
	if(fight)
	{
		// Standing sprites are blended from far to near
		static std::vector<Inst> o;
		static std::vector<std::pair<float, int>> k;
		o = in;
		k.clear();
		for(int i = nd; i < nd + nc; i++)
			k.push_back({b.spr[i].fx & FX_PATH ? -1e9f : -(in[i].e[0] - s_eye.e.x) * s_eye.ys + (in[i].e[1] - s_eye.e.y) * s_eye.yc, i}); // Painted background first
		std::sort(k.begin(), k.end());
		for(size_t i = 0; i < k.size(); i++)
		{
			o[nd + i] = in[k[i].second];
			poses_apply(b.spr[k[i].second], o[nd + i], now, t_atlas);
		}
		if(!o.empty())
			glNamedBufferSubData(s_inst, 0, o.size() * sizeof(Inst), o.data());
	}
	else if(!in.empty())
		glNamedBufferSubData(s_inst, 0, in.size() * sizeof(Inst), in.data());
}

/// Projection along the sunlight that covers the visible ground and what can cast a shadow on it.
/// Sprites stand upright on the screen wherever they are, so parallel rays would throw all shadows toward one point of the picture.
/// These rays meet in the plane of the camera instead: shadows fall the same way everywhere on the screen.
/// In the middle of the view they have the direction of the sun
void FrameRenderer::fitShadowMap(int size)
{
	const V3 lf = sunw * -1.f;
	const V3 lr = norm(cross(V3{0, 0, 1}, lf));
	const V3 lu = cross(lf, lr);
	const V3 mid{s_cam.tx, s_cam.ty, s_cam.tz};
	const float tx = tanf(s_cam.fov / 2) * s_cam.aspect;
	const float ty = tanf(s_cam.fov / 2);
	std::array<V3, 8> seen; // Corners of the view frustum at the lowest and at the highest ground, relative to the middle
	float least = -1;
	float most = 1;
	for(int k = 0; k < 8; k++)
	{
		const float vx = k & 1 ? tx : -tx;
		const float vy = k & 2 ? ty : -ty;
		const V3 d = unturn({vx, -vy * s_eye.s - s_eye.c, vy * s_eye.c - s_eye.s});
		const float gz = s_cam.tz + (k & 4 ? 200.f : -40.f);
		const float q = d.z < -1e-3f ? (gz - s_eye.e.z) / d.z : s_shadow_far;
		seen[k] = s_eye.e + d * std::clamp(q, 0.f, s_shadow_far) - mid;
		least = std::min(least, dot(seen[k], sunw));
		most = std::max(most, dot(seen[k], sunw));
	}
	s_meet = std::clamp(-sun.z / s_cam.dist, .7f / least, .7f / most);

	float a0 = 1e9f;
	float a1 = -1e9f;
	float b0 = 1e9f;
	float b1 = -1e9f;
	for(const V3 & p : seen)
	{
		const float w = 1 - s_meet * dot(p, sunw);
		a0 = std::min(a0, dot(p, lr) / w);
		a1 = std::max(a1, dot(p, lr) / w);
		b0 = std::min(b0, dot(p, lu) / w);
		b1 = std::max(b1, dot(p, lu) / w);
	}
	// Aligned to whole texels to keep the shadow edges stable while the view scrolls
	const float ea = (a1 - a0) / size;
	const float eb = (b1 - b0) / size;
	const float ma = dot(mid, lr);
	const float mb = dot(mid, lu);
	a0 = floorf((a0 + ma) / ea) * ea - ma;
	a1 = a0 + ea * size;
	b0 = floorf((b0 + mb) / eb) * eb - mb;
	b1 = b0 + eb * size;

	// Rows of the matrix; the shift is the value in the middle first
	const V3 w = sunw * -s_meet;
	s_shadow_shift = {-(a0 + a1) / (a1 - a0), -(b0 + b1) / (b1 - b0), .5f, 1};
	s_shadow_axis = {lr * (2 / (a1 - a0)) + w * s_shadow_shift[0], lu * (2 / (b1 - b0)) + w * s_shadow_shift[1], lf * (1 / 6000.f) + w * .5f, w};
	for(int i = 0; i < 4; i++)
	{
		const V3 & row = s_shadow_axis[i];
		s_shadow_shift[i] -= dot(row, mid);
		s_lworld[i] = row.x;
		s_lworld[4 + i] = row.y;
		s_lworld[8 + i] = row.z;
		s_lworld[12 + i] = s_shadow_shift[i];
	}
	for(int i = 2; i < 16; i += 4)
		s_lworld[i] = s_lworld[i] * 2 - s_lworld[i + 1]; // Clip space depth is -1..1
}

void FrameRenderer::drawShadowMap()
{
	s_shadow_ok = h.shadows > 0 && h.sun > 0 && h.shadow_strength > 0;
	if(!s_shadow_ok)
		return;

	s_shadow_far = s_cam.dist * (fight ? 2.6f : 2.1f);
	const int size = g_mobile ? 1024 : h.shadows >= 2 ? 4096 : 2048;
	static uint32_t age;
	static uint32_t of;
	static int level;
	const uint32_t it = b.map->id;
	// Mobile devices redraw the shadow map only every few frames
	age++;
	const bool fresh = !g_mobile || age >= 3 || of != it || level != b.z;
	if(fresh)
	{
		age = 0;
		of = it;
		level = b.z;
		fitShadowMap(size);
	}

	// Matrix from view space to the shadow map
	const V3 vr = unturn({1, 0, 0});
	const V3 vu = unturn({0, -s_eye.s, s_eye.c});
	const V3 vf = unturn({0, -s_eye.c, -s_eye.s});
	for(int i = 0; i < 4; i++)
	{
		s_lview[i] = dot(s_shadow_axis[i], vr);
		s_lview[4 + i] = dot(s_shadow_axis[i], vu);
		s_lview[8 + i] = dot(s_shadow_axis[i], vf);
		s_lview[12 + i] = dot(s_shadow_axis[i], s_eye.e) + s_shadow_shift[i];
	}
	if(!fresh)
		return;

	target(t_shadow, size, size, {}, GL_DEPTH_COMPONENT32F);
	bind_target(t_shadow);
	glDepthMask(GL_TRUE);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LESS);
	glDisable(GL_CULL_FACE);
	glDisable(GL_BLEND);
	float one = 1;
	glClearBufferfv(GL_DEPTH, 0, &one);
	glEnable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(1.5f, 3.f);
	glBindVertexArray(s_vao);
	scene_uniforms(p_gshadow, size, size, 0, 0, time);
	glUniformMatrix4fv(L(p_gshadow, "u_lmat"), 1, GL_FALSE, s_lworld.data());
	glUniform4f(L(p_gshadow, "u_grid"), gx0, gy0, step, 0);
	glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 2 * (gcx + 1), gcy);
	scene_uniforms(p_cshadow, size, size, 0, 0, time);
	glUniformMatrix4fv(L(p_cshadow, "u_lmat"), 1, GL_FALSE, s_lworld.data());
	glBindVertexArray(s_cards);
	card_source(s_inst, nd);
	glBindTextureUnit(8, t_atlas);
	glBindTextureUnit(9, t_shape);
	poses_bind(t_atlas);
	for(int m = 2; m < 4 && nc > 0; m++)
	{
		glUniform1i(L(p_cshadow, "u_mode"), m);
		glDrawArraysInstanced(GL_TRIANGLES, 0, card, nc);
	}
	if(fight)
	{
		const GLuint p = nature_program(true);
		scene_uniforms(p, size, size, 0, 0, time);
		glUniformMatrix4fv(L(p, "u_lmat"), 1, GL_FALSE, s_lworld.data());
		nature_draw(*b.map, fight->siege, night);
	}
	glDisable(GL_POLYGON_OFFSET_FILL);
}

void FrameRenderer::drawScene()
{
	if(t_scene.w != sw || t_scene.h != sh)
	{
		// Releases the references to the textures that are about to be replaced
		glDeleteFramebuffers(1, &s_nodepth_fbo);
		glGenFramebuffers(1, &s_nodepth_fbo);
	}
	target(t_scene, sw, sh, {GL_RGBA8, GL_RGBA8, GL_RGBA16F, GL_RGBA16F, GL_RG32F, GL_RG16F, GL_R32F}, GL_DEPTH_COMPONENT32F);
	bind_target(t_scene);
	clear_target(t_scene, 0);
	float zero = 0;
	glClearBufferfv(GL_DEPTH, 0, &zero);
	glDisable(GL_CULL_FACE);
	glDisable(GL_BLEND);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_GREATER);
	glDepthMask(GL_TRUE);
	drawGround();

	// The remaining draws are blended in the order of the original graphics, without writing depth. Battles keep the depth test: trees can cover units
	for(int i = 0; i < t_scene.n; i++)
		glNamedFramebufferTexture(s_nodepth_fbo, GL_COLOR_ATTACHMENT0 + i, t_scene.tex[i]);
	glNamedFramebufferDrawBuffers(s_nodepth_fbo, t_scene.n);
	glNamedFramebufferTexture(s_nodepth_fbo, GL_DEPTH_ATTACHMENT, fight ? t_scene.depth : 0);
	// Mobile GPUs would have to store and reload the whole tile memory
	glBindFramebuffer(GL_FRAMEBUFFER, s_nodepth_fbo);
	glDepthMask(GL_FALSE);
	if(!fight)
		glDisable(GL_DEPTH_TEST);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	drawSea();
	drawSprites();
	drawReflections();
	glDisable(GL_BLEND);
	s_drawn.swap(drawn);
}

void FrameRenderer::drawGround()
{
	if(fight)
	{
		// Drawn first, the ground behind it is then rejected by the depth test
		scene_uniforms(nature_program(false), sw, sh, jx, jy, time);
		nature_draw(*b.map, fight->siege, night);
	}
	glBindVertexArray(s_vao);
	scene_uniforms(p_ground, sw, sh, jx, jy, time);
	glUniform4f(L(p_ground, "u_grid"), gx0, gy0, step, 0);
	glUniform3f(L(p_ground, "u_sunw"), sunw.x, sunw.y, sunw.z);
	glUniform4fv(L(p_ground, "u_rock"), 1, b.map->rock);
	glUniform4f(
		L(p_ground, "u_fight"),
		static_cast<float>(b.map->ox),
		static_cast<float>(b.map->oy),
		h.battle_hexes,
		!fight                ? 0.f
		: b.map->special == 6 ? 2.f
							  : 1.f
	);
	if(fight)
	{
		static std::array<std::array<float, 4>, 17 * 11> s;
		for(size_t i = 0; i < s.size(); i++)
			for(int k = 0; k < 4; k++)
			{
				const float to = k < 3 ? static_cast<float>(fight->hex[i] >> k & 1) : static_cast<float>(fight->grid);
				float & v = s[i][k];
				const float speed = to > v ? 16.f : 9.f;
				v = s_prev_valid ? v + (to - v) * (1 - expf(-dt * speed)) : to;
			}
		glTextureSubImage2D(t_hexes, 0, 0, 0, 17, 11, GL_RGBA, GL_FLOAT, s.data());
		glBindTextureUnit(4, t_hexes);
	}
	glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 2 * (gcx + 1), gcy);
	if(fight && h.battle_grass > 0)
	{
		static const std::array<float, 12> MUCH = {.30f, .03f, 1, 0, .7f, .4f, 0, 0, 0, 0, 1, .12f}; // By terrain, T_*
		const int sp = b.map->special;
		const int red = b.map->avg & 255;
		const int green = b.map->avg >> 8 & 255;
		const int blue = b.map->avg >> 16 & 255;
		const bool hall = !b.map->back.empty() && green < std::max(red, blue) * 1.03f; // Battlefield of a mod that is not green
		float much = 0;
		if(sp == 5 || sp == 3)
			much = .8f;
		else if(sp < 0 || sp == 6)
			much = MUCH[std::clamp(b.map->ground, 0, 11)];
		if(b.map->siege)
			much *= .5f;
		if(much > 0 && !hall)
		{
			scene_uniforms(p_grass, sw, sh, jx, jy, time);
			glUniform4f(L(p_grass, "u_grid"), b.map->ox - 520.f, b.map->oy - 420.f, 7, 262);
			glUniform4f(L(p_grass, "u_field"), static_cast<float>(b.map->ox), static_cast<float>(b.map->oy), h.battle_grass, much);
			glDrawArraysInstanced(GL_TRIANGLES, 0, 9, 262 * 170);
		}
	}
}

/// Bounds of the visible water in cells of 4 pixels
void FrameRenderer::findSea()
{
	static std::array<int, 6> of_;
	if(const std::array<int, 6> now_ = {static_cast<int>(b.map->id), b.z, b.wx, b.wy, b.wn, b.wm}; of_ != now_)
	{
		of_ = now_;
		shore_[0] = shore_[1] = 1 << 30;
		shore_[2] = shore_[3] = -1;
		for(int y = b.wy * 8; y < (b.wy + b.wm) * 8 && y < land.sh; y += 2)
			for(int x = b.wx * 8; x < (b.wx + b.wn) * 8 && x < land.sw; x += 2)
				if(land.shore[static_cast<size_t>(y) * land.sw + x] > 0)
				{
					shore_[0] = std::min(shore_[0], x);
					shore_[1] = std::min(shore_[1], y);
					shore_[2] = std::max(shore_[2], x);
					shore_[3] = std::max(shore_[3], y);
				}
	}
	sea = shore_[2] >= 0;
}

void FrameRenderer::drawSea()
{
	if(!sea)
		return;

	scene_uniforms(p_sea, sw, sh, jx, jy, time);
	glUniform4f(
		L(p_sea, "u_quad"),
		std::max(gx0, shore_[0] * 4 - 32.f),
		std::max(gy0, shore_[1] * 4 - 32.f),
		std::min(gx0 + gcx * step, shore_[2] * 4 + 32.f),
		std::min(gy0 + gcy * step, shore_[3] * 4 + 32.f)
	);
	glUniform4f(L(p_sea, "u_sea"), h.wave_height * (under ? .4f : 1.f), h.foam * (under ? .5f : 1.f), h.water_clarity, std::min(power, 1.5f));
	glUniform2f(L(p_sea, "u_tide"), 1 / h.water_scale, static_cast<float>(fmod(s_tide, 3600.0)));
	glUniform3f(L(p_sea, "u_deep"), .020f, .135f, .240f);
	glUniform3f(L(p_sea, "u_shallow"), .07f, .29f, .36f);
	glUniform3f(L(p_sea, "u_sunw"), sunw.x, sunw.y, sunw.z);
	fft_waves_bind(p_sea, 9);
	glBindVertexArray(s_vao);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void FrameRenderer::drawCards(int mode, int base, int n, int verts, GLuint from)
{
	glUniform1i(L(p_card, "u_mode"), mode);
	if(n > 0)
	{
		card_source(from, base);
		glDrawArraysInstanced(GL_TRIANGLES, 0, verts, n);
	}
}

void FrameRenderer::drawSprites()
{
	scene_uniforms(p_card, sw, sh, jx, jy, time);
	glUniform1f(L(p_card, "u_nearer"), fight ? 10.f : 0.f);
	glUniform4f(L(p_card, "u_cardp"), night, h.relief, h.contact, h.lights > 0 ? 1.f : 0.f);
	glBindTextureUnit(8, t_atlas);
	glBindTextureUnit(9, t_shape);
	poses_bind(t_atlas);
	glBindVertexArray(s_cards);
	drawCards(0, 0, nd, card);
	if(h.contact > 0)
		drawCards(4, nd, nc, 6);
	if(fight && fight->siege.town >= 0)
	{
		// Outlines of units behind the walls
		glDepthFunc(GL_LESS);
		glDepthMask(GL_FALSE);
		glUniform1f(L(p_card, "u_nearer"), 30.f);
		drawCards(5, nd, nc, card);
		glDepthFunc(GL_GREATER);
		glDepthMask(GL_TRUE);
		glUniform1f(L(p_card, "u_nearer"), 10.f);
	}
	drawCards(1, nd, nc, card);
	drawCards(0, nd + nc, np, card);
}

void FrameRenderer::drawReflections()
{
	// Sprites at the shore and on the water, mirrored. The lighting of the water reads the result
	if(sea && h.mirror > 0 && !b.map->deck)
		for(int i = 0; i < nd + nc; i++)
		{
			const Inst & s = in[i];
			// Reefs are the only flat objects that are reflected
			if(b.spr[i].fx & FX_SOFT || s.c[3] < 0 || (i < nd && b.spr[i].type != 147 && b.spr[i].type != 161))
				continue;
			bool near_ = false;
			for(int k = 0; k < 15 && !near_; k++)
			{
				const int x = (int)(s.a[0] + s.a[2] + s.b[0] * (k % 3) / 2) / 4;
				const int y = (int)(s.e[1] + s.b[1] * (k / 3 - .5f) / 3) / 4;
				near_ = x >= 0 && y >= 0 && x < land.sw && y < land.sh && land.shore[static_cast<size_t>(y) * land.sw + x] > -2;
			}
			if(near_)
				wet.push_back(s);
		}
	glDisable(GL_DEPTH_TEST);
	target(t_mirror, std::max(1, sw / 2), std::max(1, sh / 2), {GL_RGBA16F});
	clear_target(t_mirror, 0);
	if(!wet.empty())
	{
		glNamedBufferData(s_inst_wet, wet.size() * sizeof(Inst), wet.data(), GL_STREAM_DRAW);
		bind_target(t_mirror);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		drawCards(6, 0, static_cast<int>(wet.size()), card, s_inst_wet);
	}
}

void FrameRenderer::drawAmbientOcclusion()
{
	const GLuint depth = t_scene.tex[4];
	const GLuint normal = t_scene.tex[2];
	const int an = h.ao > 0 ? aw : 1;
	const int am = h.ao > 0 ? ah : 1;
	target(t_ao, an, am, {GL_R8});
	target(t_ao2, an, am, {GL_R8});
	if(h.ao > 0)
	{
		bind_target(t_ao);
		set_common(p_ao, sw, sh, aw, ah);
		tex(p_ao, 0, "u_depth", depth);
		tex(p_ao, 1, "u_normal", normal);
		glUniform4f(L(p_ao, "u_ao"), h.ao_radius, 1.f, static_cast<float>(fno % 64), 0);
		fs_pass();
		for(int pass = 0; pass < 2; pass++)
		{
			bind_target(pass ? t_ao : t_ao2);
			set_common(p_blur, sw, sh, aw, ah);
			tex(p_blur, 0, "u_src", pass ? t_ao2.tex[0] : t_ao.tex[0]);
			tex(p_blur, 1, "u_depth", depth);
			glUniform2f(L(p_blur, "u_dir"), pass ? 0.f : 1.f / aw, pass ? 1.f / ah : 0.f);
			fs_pass();
		}
	}
	else
		clear_target(t_ao, 1);
}

void FrameRenderer::lightUniforms(GLuint p)
{
	const int nl = static_cast<int>(s_lights.size());
	glUniform1i(L(p, "u_nlights"), nl);
	if(!nl)
		return;
	float lp[MAX_LIGHTS * 4];
	float lc[MAX_LIGHTS * 4];
	for(int i = 0; i < nl; i++)
	{
		const Light & l = s_lights[i];
		lp[i * 4] = l.p.x;
		lp[i * 4 + 1] = l.p.y;
		lp[i * 4 + 2] = l.p.z;
		lp[i * 4 + 3] = l.r;
		lc[i * 4] = l.c.x;
		lc[i * 4 + 1] = l.c.y;
		lc[i * 4 + 2] = l.c.z;
		lc[i * 4 + 3] = 0;
	}
	glUniform4fv(L(p, "u_lpos"), nl, lp);
	glUniform4fv(L(p, "u_lcol"), nl, lc);
}

void FrameRenderer::drawSmoke()
{
	static double drift;
	drift = fmod(drift + dt * std::max(h.cloud_speed, 0.f), 36000.);
	const bool explored = std::count(b.fog.begin(), b.fog.end(), 0) == (ptrdiff_t)b.fog.size();
	if((h.fog_smoke != 1 && plumes.empty()) || (fight && explored))
		return;
	part = g_mobile ? 4 : 3;
	const int mw = std::max(1, sw / part);
	const int mh = std::max(1, sh / part);
	target(t_smoke, mw, mh, {GL_RGBA16F});
	bind_target(t_smoke);

	const GLuint depth = t_scene.tex[4];
	set_common(p_smoke, sw, sh, mw, mh);
	glUniform3f(L(p_smoke, "u_part"), partx, party, static_cast<float>(part));
	glUniform1f(L(p_smoke, "u_time"), time);
	tex(p_smoke, 0, "u_depth", depth);
	tex(p_smoke, 1, "u_fog", t_fogs.tex[0]);
	tex(p_smoke, 2, "u_noise", t_noise);
	tex(p_smoke, 3, "u_vol", t_vol);
	glUniform4f(
		L(p_smoke, "u_cloud"),
		h.fog_smoke == 1 ? h.cloud_height : -1.f,
		h.cloud_light * (under ? .45f : 1.f),
		static_cast<float>(drift),
		static_cast<float>(fno % 64)
	);
	glUniform4f(L(p_smoke, "u_eye"), s_eye.e.x, s_eye.e.y, s_eye.e.z, s_eye.y);
	glUniform4f(L(p_smoke, "u_pitch"), s_eye.s, s_eye.c, static_cast<float>(s_mapw), static_cast<float>(s_maph));
	glUniform4f(L(p_smoke, "u_sunw"), sunw.x, sunw.y, sunw.z, power);
	glUniform3f(L(p_smoke, "u_sunc"), sunc.x, sunc.y, sunc.z);
	glUniform3f(L(p_smoke, "u_ambient"), ambient.x, ambient.y, ambient.z);
	glUniform1f(L(p_smoke, "u_all"), all);
	glUniform1f(L(p_smoke, "u_flat"), thing_height() / s_eye.c);
	lightUniforms(p_smoke);
	static double rise;
	rise = fmod(rise + dt * std::max(h.volcano_speed, 0.f), 36000.);
	std::sort(
		plumes.begin(),
		plumes.end(),
		[](const Plume & x, const Plume & y)
		{
			return x.distance < y.distance;
		}
	);
	if(plumes.size() > MAX_VENTS)
		plumes.resize(MAX_VENTS);
	float vp[MAX_VENTS * 4];
	float vs[MAX_VENTS * 4];
	for(size_t i = 0; i < plumes.size(); i++)
	{
		const Plume & c = plumes[i];
		const float q[] = {c.p.x, c.p.y, c.p.z, c.seed};
		const float r[] = {c.vent->h * h.volcano_height, c.vent->r0, std::max(c.vent->r1 * h.volcano_width, c.vent->r0), c.vent->thick * h.volcano};
		memcpy(vp + i * 4, q, 16);
		memcpy(vs + i * 4, r, 16);
	}
	glUniform1i(L(p_smoke, "u_nvents"), static_cast<int>(plumes.size()));
	if(!plumes.empty())
	{
		glUniform4fv(L(p_smoke, "u_vent"), static_cast<int>(plumes.size()), vp);
		glUniform4fv(L(p_smoke, "u_vsize"), static_cast<int>(plumes.size()), vs);
	}
	glUniform4f(L(p_smoke, "u_puff"), h.volcano_puffs, static_cast<float>(rise), h.volcano_wind, h.lights > 0 ? h.volcano_glow : 0);
	fs_pass();
}

void FrameRenderer::drawLighting()
{
	const GLuint depth = t_scene.tex[4];
	const GLuint normal = t_scene.tex[2];
	target(t_hdr, sw, sh, {GL_RGBA16F});
	bind_target(t_hdr);
	set_common(p_light, sw, sh, sw, sh);
	tex(p_light, 0, "u_color", t_scene.tex[0]);
	tex(p_light, 1, "u_albedo", t_scene.tex[1]);
	tex(p_light, 2, "u_normal", normal);
	tex(p_light, 3, "u_depth", depth);
	tex(p_light, 4, "u_aotex", t_ao.tex[0]);
	tex(p_light, 5, "u_shadow", s_shadow_ok ? t_shadow.depth : 0);
	glBindSampler(5, s_shadow_sampler);
	glUniformMatrix4fv(L(p_light, "u_lmat"), 1, GL_FALSE, s_lview.data());
	glUniform4f(L(p_light, "u_rays"), sun.x, sun.y, sun.z + s_meet * s_cam.dist, -s_meet);
	glUniform4f(L(p_light, "u_sun"), sun.x, sun.y, sun.z, power);
	glUniform3f(L(p_light, "u_sunc"), sunc.x, sunc.y, sunc.z);
	glUniform3f(L(p_light, "u_ambient"), ambient.x, ambient.y, ambient.z);
	glUniform4f(
		L(p_light, "u_shadowp"),
		s_shadow_ok ? h.shadow_strength : 0.f,
		1.5f * h.shadow_softness,
		s_shadow_far * .85f,
		s_shadow_far
	);
	glUniform1f(L(p_light, "u_smap"), s_shadow_ok);
	tex(p_light, 9, "u_fog", t_fogs.tex[0]);
	tex(p_light, 10, "u_noise", t_noise);
	glUniform4f(L(p_light, "u_day"), daylight, sky, all, share);
	tex(p_light, 11, "u_emit", t_scene.tex[3]);
	tex(p_light, 12, "u_smoke", part ? t_smoke.tex[0] : 0);
	glUniform3f(L(p_light, "u_part"), partx, party, static_cast<float>(part));
	glUniform4f(L(p_light, "u_light"), h.ao, h.lights, static_cast<float>(fno % 64), 0);
	const float * q0 = b.map->sky[0];
	const float * q1 = b.map->sky[1];
	const V3 sk0 = {q0[0], q0[1], q0[2]};
	const V3 sk1 = {q1[0], q1[1], q1[2]};
	glUniform4f(L(p_light, "u_sky0"), sk0.x, sk0.y, sk0.z, fight ? 1.f : 0.f);
	glUniform4f(L(p_light, "u_sky1"), sk1.x, sk1.y, sk1.z, under ? 1.f : 0.f);
	glUniform4f(L(p_light, "u_sunw"), sunw.x, sunw.y, sunw.z, power);
	glUniform4f(
		L(p_light, "u_haze"),
		fight   ? .9f
		: under ? 0.f
				: h.haze,
		s_cam.dist * (fight ? 1.25f : 1.05f),
		1.f / (fight ? 1500.f : 2200.f),
		!fight                     ? 0.f
		: b.map->special == 4      ? 1.f
		: b.map->special == 9      ? .8f
		: b.map->special == 2      ? .4f
		: b.map->ground == T_SWAMP ? .45f
								   : 0.f
	);
	glUniform4f(L(p_light, "u_water"), 1, under ? .3f : 1.f, 1, wet.empty() ? 0.f : h.mirror);
	tex(p_light, 13, "u_mirror", t_mirror.tex[0]);
	tex(p_light, 14, "u_more", t_scene.tex[6]);
	const V3 up = dir_view({0, 0, 1});
	glUniform3f(L(p_light, "u_up"), up.x, up.y, up.z);
	glUniform3f(L(p_light, "u_skyh"), skyh.x, skyh.y, skyh.z);
	glUniform3f(L(p_light, "u_skyz"), skyz.x, skyz.y, skyz.z);
	glUniform3f(L(p_light, "u_tint"), .10f, .34f, .42f);
	if(fight)
	{
		const float k = under ? .4f : 1.f;
		glUniform3f(L(p_light, "u_hazecol"), sk1.x * k, sk1.y * k, sk1.z * k);
	}
	else
		glUniform3f(L(p_light, "u_hazecol"), .60f + .22f * warm, .68f - .04f * warm, .74f - .18f * warm);
	glUniform4f(L(p_light, "u_eye"), s_eye.e.x, s_eye.e.y, s_eye.e.z, s_eye.y);
	glUniform4f(L(p_light, "u_pitch"), s_eye.s, s_eye.c, static_cast<float>(s_mapw), static_cast<float>(s_maph));
	glUniform4f(
		L(p_light, "u_cloud"),
		h.fog_smoke == 1 ? h.cloud_height : h.fog_smoke == 2 ? -2.f : -1.f,
		h.cloud_light * (under ? .45f : 1.f),
		time,
		thing_height() / s_eye.c
	);
	glUniform4f(L(p_light, "u_stars"), h.star_density, h.star_brightness, h.star_twinkle, h.star_motion);
	lightUniforms(p_light);
	fs_pass();
	glBindSampler(5, 0);
	picture = t_hdr.tex[0];
}

/// Focuses on the middle of the view. The blur is computed at half resolution and mixed with the sharp image

void FrameRenderer::drawDepthOfField()
{
	if(h.dof <= 0)
	{
		s_focus_valid = false;
		return;
	}

	const GLuint depth = t_scene.tex[4];
	static double last;
	const float dt = static_cast<float>(std::clamp(now - last, 0.0, .5));
	last = now;
	const int fc = s_focus ^ 1;
	target(t_focus[0], 1, 1, {GL_R32F});
	target(t_focus[1], 1, 1, {GL_R32F});
	bind_target(t_focus[fc]);
	set_common(p_focus, sw, sh, 1, 1);
	tex(p_focus, 0, "u_depth", depth);
	tex(p_focus, 1, "u_emit", t_scene.tex[3]);
	tex(p_focus, 2, "u_prev", t_focus[s_focus].tex[0]);
	glUniform2f(L(p_focus, "u_ease"), 1 - expf(-dt / .3f), s_focus_valid);
	fs_pass();
	s_focus = fc;
	s_focus_valid = true;
	target(t_dofh, aw, ah, {GL_RGBA16F});
	bind_target(t_dofh);
	set_common(p_dof, sw, sh, aw, ah);
	tex(p_dof, 0, "u_src", picture);
	tex(p_dof, 1, "u_depth", depth);
	tex(p_dof, 2, "u_emit", t_scene.tex[3]);
	tex(p_dof, 3, "u_focus", t_focus[fc].tex[0]);
	const float far_ = 6.f * h.dof * ah / 1080.f;
	// At most 80 samples
	glUniform4f(L(p_dof, "u_dof"), far_, std::min(3.f * far_, 32.f), std::max(.5f * std::max(1.f, ah / 540.f), std::min(9.f * far_ * far_, 1024.f) / 160), 0);
	// The whole battlefield is in focus, on the map only the middle of the view
	const float field = 285 * cosf(s_cam.pitch);
	if(fight)
		glUniform2f(L(p_dof, "u_sharp"), field / std::max(s_cam.dist - field, field), field / (s_cam.dist + field));
	else
		glUniform2f(L(p_dof, "u_sharp"), .13f, .13f);
	fs_pass();
	target(t_dof, sw, sh, {GL_RGBA16F});
	bind_target(t_dof);
	set_common(p_dofmix, sw, sh, sw, sh);
	tex(p_dofmix, 0, "u_src", picture);
	tex(p_dofmix, 1, "u_blur", t_dofh.tex[0]);
	tex(p_dofmix, 2, "u_emit", t_scene.tex[3]);
	fs_pass();
	picture = t_dof.tex[0];
}

void FrameRenderer::drawShafts()
{
	shafts = h.shafts > 0 && !under && s_shadow_ok;
	target(t_shaft, shafts ? aw : 1, shafts ? ah : 1, {GL_RGBA16F});
	if(!shafts)
	{
		clear_target(t_shaft, 0);
		return;
	}

	bind_target(t_shaft);
	set_common(p_shaft, sw, sh, aw, ah);
	tex(p_shaft, 0, "u_depth", t_scene.tex[4]);
	tex(p_shaft, 1, "u_shadow", t_shadow.depth);
	tex(p_shaft, 2, "u_lit", t_hdr.tex[0]);
	glUniform1f(L(p_shaft, "u_keep"), h.fog_smoke == 1 || fight);
	glBindSampler(1, s_shadow_sampler);
	glUniformMatrix4fv(L(p_shaft, "u_lmat"), 1, GL_FALSE, s_lview.data());
	glUniform4f(L(p_shaft, "u_sun"), sun.x, sun.y, sun.z, h.shafts);
	glUniform3f(L(p_shaft, "u_down"), s_eye.s, s_eye.c, fight ? 0.f : s_eye.e.z);
	glUniform4f(L(p_shaft, "u_march"), s_shadow_far, static_cast<float>(fno % 64), s_cam.dist * .5f, 0);
	fs_pass();
	glBindSampler(1, 0);
}

void FrameRenderer::drawBloom()
{
	for(int i = 0, bw = sw, bh = sh; i < 6; i++)
	{
		bw = std::max(1, bw / 2);
		bh = std::max(1, bh / 2);
		target(t_bloom[i], bw, bh, {static_cast<GLenum>(g_mobile ? GL_R11F_G11F_B10F : GL_RGBA16F)});
	}
	if(h.bloom <= 0)
	{
		clear_target(t_bloom[0], 0);
		return;
	}

	for(int i = 0; i < 6; i++)
	{
		bind_target(t_bloom[i]);
		set_common(p_down, sw, sh, t_bloom[i].w, t_bloom[i].h);
		tex(p_down, 0, "u_src", i ? t_bloom[i - 1].tex[0] : picture);
		tex(p_down, 1, "u_emit", t_scene.tex[3]);
		glUniform1i(L(p_down, "u_first"), i == 0);
		glUniform1f(L(p_down, "u_threshold"), .85f);
		glUniform2f(L(p_down, "u_texel"), 1.f / (i ? t_bloom[i - 1].w : sw), 1.f / (i ? t_bloom[i - 1].h : sh));
		fs_pass();
	}
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE);
	for(int i = 5; i > 0; i--)
	{
		bind_target(t_bloom[i - 1]);
		set_common(p_up, sw, sh, t_bloom[i - 1].w, t_bloom[i - 1].h);
		tex(p_up, 0, "u_src", t_bloom[i].tex[0]);
		glUniform2f(L(p_up, "u_texel"), 1.f / t_bloom[i].w, 1.f / t_bloom[i].h);
		fs_pass();
	}
	glDisable(GL_BLEND);
}

void FrameRenderer::toneMap()
{
	target(t_ldr, sw, sh, {static_cast<GLenum>(g_mobile ? GL_RGB10_A2 : GL_RGBA16F)});
	bind_target(t_ldr);
	set_common(p_tone, sw, sh, sw, sh);
	tex(p_tone, 0, "u_src", picture);
	tex(p_tone, 1, "u_bloom", t_bloom[0].tex[0]);
	tex(p_tone, 2, "u_shafts", t_shaft.tex[0]);
	glUniform4f(L(p_tone, "u_tone"), h.exposure, h.contrast, h.saturation, std::max(h.bloom, 0.f));
	const float sk = shafts ? h.shafts * .22f * daylight : 0.f;
	glUniform4f(L(p_tone, "u_shaftp"), sk, sunc.y * sk, sunc.z * sk, 0);
	glUniform1f(L(p_tone, "u_mid"), .5f * std::clamp(all * 1.3f, .08f, 1.f));
	fs_pass();
	picture = t_ldr.tex[0];
}

void FrameRenderer::sharpen()
{
	if(h.sharpen <= 0)
		return;
	target(t_out, sw, sh, {GL_RGBA8});
	bind_target(t_out);
	set_common(p_sharp, sw, sh, sw, sh);
	tex(p_sharp, 0, "u_src", picture);
	glUniform1f(L(p_sharp, "u_amount"), h.sharpen);
	fs_pass();
	picture = t_out.tex[0];
}

void FrameRenderer::resolve()
{
	if(h.taa)
	{
		target(t_hist[0], sw, sh, {GL_RGBA16F});
		target(t_hist[1], sw, sh, {GL_RGBA16F});
		const int cur = s_hist ^ 1;
		bind_target(t_hist[cur]);
		set_common(p_taa, sw, sh, sw, sh);
		tex(p_taa, 0, "u_src", picture);
		tex(p_taa, 1, "u_hist", t_hist[s_hist].tex[0]);
		tex(p_taa, 2, "u_depth", t_scene.tex[4]);
		tex(p_taa, 3, "u_motion", t_scene.tex[5]);
		reprojection(p_taa);
		glUniform4f(L(p_taa, "u_cur"), 0, 0, reproj_ok ? 1.f : 0.f, .1f);
		fs_pass();
		s_hist = cur;
		s_hist_valid = true;
		picture = t_hist[cur].tex[0];
		sharpen();
	}
	else
		s_hist_valid = false;
	s_prev = s_eye;
	s_prev_valid = true;
	glDepthMask(GL_TRUE);
}

GLuint hd_render(const World & world, int width, int height, double now)
{
	return FrameRenderer(world, width, height, now).render();
}

const Camera & hd_camera()
{
	return s_cam;
}
}
