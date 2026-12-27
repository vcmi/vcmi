/*
 * waves.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

// Short waves of the sea: an FFT ocean (Tessendorf 2001).
//
// Three cascades of 256 x 256 waves with tiles of 449, 112 and 28 game units (30 units per metre). Each tile fits a whole
// number of times into the map (a torus of 32768 units), so there is no seam, and the three sizes have no common period
// shorter than the map. Each cascade holds one band of a JONSWAP wind sea spectrum (6 m/s wind, cos^2s spreading) below
// the 12 long Gerstner waves that move the surface (terrain.cpp): 449 to 56 units, 56 to 14, and below 14. Every frame
// the spectrum is advanced in time (deep water dispersion, frequencies rounded so that the sea loops every hour), and
// inverse FFTs give the surface slopes and the derivatives of the horizontal displacement (folding there marks whitecaps).
// The sea samples them with stochastic tiling. Slopes are stored with their squares and mip-mapped: far away the averaged
// slope flattens and its variance turns into roughness (LEAN mapping), which prevents shimmering.
#include "gfx.h"
#include "passes.h"
#include <algorithm>
#include <cmath>
#include <vector>
namespace hd
{

namespace
{
	const int FN = 256;
	const int FC = 3;
	const std::array<float, FC> FLEN = {32768.f / 73, 32768.f / 293, 32768.f / 1171}; // Tile sizes: 448.9, 111.8, 27.98 game units
	const std::array<float, FC + 1> BAND = {1e9f, 56.f, 14.f, 0.f}; // Wavelength bounds of the cascades, game units
	const std::array<float, FC> FCELLS = {109, 437, 1725}; // Stochastic tiling cells across the map per cascade; a cell is 2/3 of a tile
	const float LOOP = 3600.f; // Period of the whole animation, seconds
}

static GLuint t_h0;
static GLuint t_slope;
static GLuint t_aux;
static GLuint p_spec;
static GLuint p_fft;
static GLuint p_finish;
static GLuint s_fbo;
static std::array<Target, 2> s_work; ///< Per cascade: (slope x + i slope z, Dxx + i Dzz), (Dxz + i h, 0)

static const char * SPECTRUM_FS = R"(
uniform sampler2DArray u_h0; // h0(k), conj h0(-k)
uniform vec4 u_len; // Tile sizes of the cascades
uniform float u_loop; // Time / loop period, 0..1
layout(location = 0) out vec4 o_f[6];
vec2 cm(vec2 a, vec2 b) { return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x); }
void cascade(int c, out vec4 f0, out vec4 f1)
{
	ivec2 p = ivec2(gl_FragCoord.xy);
	vec4 h0 = texelFetch(u_h0, ivec3(p, c), 0);
	ivec2 n = p - 256 * ivec2(greaterThanEqual(p, ivec2(128)));
	vec2 k = 6.2831853 * vec2(n) / u_len[c];
	float kl = length(k);
	// Deep water dispersion, 30 units per metre; the frequency is rounded to whole cycles per loop
	float m = floor(sqrt(9.81 * 30.0 * kl) * 3600.0 / 6.2831853);
	float ph = 6.2831853 * fract(m * u_loop);
	vec2 e = vec2(cos(ph), sin(ph));
	vec2 H = cm(h0.xy, e) + cm(h0.zw, vec2(e.x, -e.y));
	vec2 iH = vec2(-H.y, H.x);
	float ik = kl > 0.0 ? 1.0 / kl : 0.0;
	f0.xy = k.x * iH - k.y * H; // Slope x + i slope z
	f0.zw = k.x * k.x * ik * H + k.y * k.y * ik * iH; // dDx/dx + i dDz/dz
	f1 = vec4(k.x * k.y * ik * H + iH, 0.0, 0.0); // dDx/dz + i height
}
void main() { cascade(0, o_f[0], o_f[1]); cascade(1, o_f[2], o_f[3]); cascade(2, o_f[4], o_f[5]); }
)";

/// One pass of an inverse FFT of size 256 along rows or columns, two complex numbers per texel: Stockham, radix 4
static const char * FFT_FS = R"(
uniform sampler2D u_from[6];
uniform int u_vertical;
uniform int u_done; // Size of the transforms that are already complete: 1, 4, 16, 64
layout(location = 0) out vec4 o_f[6];
vec4 cm(vec4 a, vec2 w) { return vec4(a.x * w.x - a.y * w.y, a.x * w.y + a.y * w.x, a.z * w.x - a.w * w.y, a.z * w.y + a.w * w.x); }
void main()
{
	ivec2 p = ivec2(gl_FragCoord.xy);
	int i = u_vertical != 0 ? p.y : p.x, size = u_done * 4, from = i / size * u_done + i % u_done;
	vec4 f[6] = vec4[6](vec4(0.0), vec4(0.0), vec4(0.0), vec4(0.0), vec4(0.0), vec4(0.0));
	for (int m = 0; m < 4; m++) {
		int j = from + 64 * m;
		ivec2 q = u_vertical != 0 ? ivec2(p.x, j) : ivec2(j, p.y);
		float a = 6.2831853 * float(m * (i % size)) / float(size);
		vec2 w = vec2(cos(a), sin(a));
		for (int c = 0; c < 6; c++) f[c] += cm(texelFetch(u_from[c], q, 0), w);
	}
	o_f[0] = f[0], o_f[1] = f[1], o_f[2] = f[2], o_f[3] = f[3], o_f[4] = f[4], o_f[5] = f[5];
}
)";

/// Converts the transformed fields into the textures the sea samples: slopes with their squares, derivatives of the horizontal displacement
static const char * FINISH_FS = R"(
uniform sampler2D u_from[6];
layout(location = 0) out vec4 o_f[6]; // Per cascade: (sx, sz, sx^2, sz^2), (Dxx, Dzz, Dxz)
void main()
{
	ivec2 p = ivec2(gl_FragCoord.xy);
	const float AMP[3] = float[3](0.75, 0.7, 0.45); // The finest cascade gets the smallest amplitude
	vec4 f[6];
	for (int c = 0; c < 3; c++) {
		vec4 a = texelFetch(u_from[c * 2], p, 0) * AMP[c], b = texelFetch(u_from[c * 2 + 1], p, 0) * AMP[c];
		f[c * 2] = vec4(a.xy, a.xy * a.xy), f[c * 2 + 1] = vec4(a.zw, b.x, 0.0);
	}
	o_f[0] = f[0], o_f[1] = f[1], o_f[2] = f[2], o_f[3] = f[3], o_f[4] = f[4], o_f[5] = f[5];
}
)";

/// GLSL that samples the wave textures, included in the sea's fragment shader
const char * FFT_WAVES_GLSL = R"(
uniform sampler2DArray u_fslope;
uniform sampler2DArray u_faux;
uniform vec4 u_finv; // 1 / tile size per cascade
uniform vec4 u_fcell; // Stochastic cells across the map per cascade
vec3 pcg3(uvec3 x)
{
	x = x * 1664525u + 1013904223u;
	x.x += x.y * x.z, x.y += x.z * x.x, x.z += x.x * x.y;
	x ^= x >> 16u;
	x.x += x.y * x.z, x.y += x.z * x.x, x.z += x.x * x.y;
	return vec3(x) * (1.0 / 4294967295.0);
}
// One cascade with stochastic tiling (Heitz and Neyret 2018). The map is divided into triangles, and the tile gets a random
// offset and rotation at each corner. The three samples are blended with weights w / |w|, which keeps the variance of a
// Gaussian field, so blended areas are as rough as the others and the tile period is not visible. A whole number of
// cells covers the map, so there is no seam where the world wraps. Gradients come from the map position, so the mip
// level does not jump where neighbouring pixels fall into different triangles.
void cascade(int c, vec2 p, vec2 dx, vec2 dy, inout vec2 slope, inout float var, inout vec3 chop)
{
	float n = u_fcell[c];
	vec2 st = p * (n / 32768.0), id = floor(st), f = fract(st);
	vec2 v[3];
	vec3 w;
	if (f.x + f.y < 1.0) v[0] = id, v[1] = id + vec2(1, 0), v[2] = id + vec2(0, 1), w = vec3(1.0 - f.x - f.y, f.x, f.y);
	else v[0] = id + vec2(1, 1), v[1] = id + vec2(0, 1), v[2] = id + vec2(1, 0), w = vec3(f.x + f.y - 1.0, 1.0 - f.x, 1.0 - f.y);
	w = w * w * w;
	w /= w.x + w.y + w.z;
	float norm = inversesqrt(dot(w, w));
	vec2 s = vec2(0.0);
	vec3 d = vec3(0.0);
	for (int k = 0; k < 3; k++) {
		vec3 h = pcg3(uvec3(ivec3(ivec2(mod(v[k], n)), c)));
		float a = (h.z - 0.5) * 0.8, ca = cos(a), sa = sin(a);
		mat2 R = mat2(ca, sa, -sa, ca);
		vec3 uvw = vec3(R * (p * u_finv[c]) + h.xy, float(c));
		vec2 gx = R * (dx * u_finv[c]), gy = R * (dy * u_finv[c]);
		vec4 A = textureGrad(u_fslope, uvw, gx, gy), B = textureGrad(u_faux, uvw, gx, gy);
		// Rotate back into map space: the slope as R^T s, the displacement derivative tensor as R^T D R
		s += w[k] * (transpose(R) * A.xy);
		var += w[k] * (max(A.z - A.x * A.x, 0.0) + max(A.w - A.y * A.y, 0.0));
		float cc = ca * ca, ss = sa * sa, cs = ca * sa;
		d += w[k] * vec3(cc * B.x + 2.0 * cs * B.z + ss * B.y, ss * B.x - 2.0 * cs * B.z + cc * B.y, -cs * B.x + (cc - ss) * B.z + cs * B.y);
	}
	slope += s * norm;
	chop += d * norm;
}
// p: world position in game units, dx, dy: its screen derivatives. slope: sum of all cascades, var: slope variance lost to
// mip-mapping, chop: derivatives of the horizontal displacement (Dxx, Dzz, Dxz)
void fftWaves(vec2 p, vec2 dx, vec2 dy, out vec2 slope, out float var, out vec3 chop)
{
	slope = vec2(0.0), var = 0.0, chop = vec3(0.0);
	for (int c = 0; c < 3; c++) cascade(c, p, dx, dy, slope, var, chop);
}
)";

static void init()
{
	p_spec = gl_program(
		"ocean spectrum",
		{
			{GL_VERTEX_SHADER,   FS_VS      },
            {GL_FRAGMENT_SHADER, SPECTRUM_FS}
    }
	);
	p_fft = gl_program(
		"ocean fft",
		{
			{GL_VERTEX_SHADER,   FS_VS },
            {GL_FRAGMENT_SHADER, FFT_FS}
    }
	);
	p_finish = gl_program(
		"ocean finish",
		{
			{GL_VERTEX_SHADER,   FS_VS    },
            {GL_FRAGMENT_SHADER, FINISH_FS}
    }
	);
	for(GLuint p : {p_fft, p_finish})
	{
		glUseProgram(p);
		for(int i = 0; i < 6; i++)
			glUniform1i(L(p, ("u_from[" + std::to_string(i) + "]").c_str()), i);
	}

	// Initial spectrum h0(k), seeded the same on every run
	std::vector<float> h0((size_t)FC * FN * FN * 4);
	std::vector<float> amp2((size_t)FC * FN * FN * 2);
	uint32_t seed = 0x2545f491u;
	auto rnd = [&]
	{
		seed ^= seed << 13;
		seed ^= seed >> 17;
		seed ^= seed << 5;
		return ((seed & 0xffffff) + 0.5f) / 16777216.f;
	};
	const float PI = 3.14159265f;
	const float G = 9.81f;
	const float U = 6.f;
	const float FETCH = 50000.f;
	const float GAMMA = 3.3f;
	const float WIND = 0.6f;
	const float SPREAD = 5.f;
	const float alpha = 0.076f * powf(U * U / (FETCH * G), 0.22f);
	const float wp = 22.f * powf(G * G / (U * FETCH), 1.f / 3);
	auto gauss = [&]
	{
		const float u = rnd();
		const float v = rnd(); // In this order with every compiler
		return sqrtf(-2 * logf(u)) * cosf(2 * PI * v);
	};
	float norm = 0; // Integral of the cos^2s spreading over the circle, for normalization
	for(int i = 0; i < 720; i++)
		norm += powf(fabsf(cosf((i + 0.5f) / 720 * PI - PI / 2)), 2 * SPREAD) * (2 * PI / 720);
	for(int c = 0; c < FC; c++)
	{
		float dk = 2 * PI / FLEN[c];
		for(int v = 0; v < FN; v++)
			for(int u = 0; u < FN; u++)
			{
				const float g1 = gauss();
				const float g2 = gauss();
				int nx = u < FN / 2 ? u : u - FN;
				int nz = v < FN / 2 ? v : v - FN;
				float kx = nx * dk;
				float kz = nz * dk;
				float k = sqrtf(kx * kx + kz * kz);
				float lambda = k > 0 ? 2 * PI / k : 1e9f;
				float a = 0;
				if(k > 0 && nx != -FN / 2 && nz != -FN / 2 && lambda < BAND[c] && lambda >= BAND[c + 1])
				{
					float km = k * 30;
					float w = sqrtf(G * km); // Wavenumber per metre and angular frequency
					float sigma = w <= wp ? 0.07f : 0.09f;
					float r = expf(-(w - wp) * (w - wp) / (2 * sigma * sigma * wp * wp));
					float sw = alpha * G * G / powf(w, 5) * expf(-1.25f * powf(wp / w, 4)) * powf(GAMMA, r);
					float sk = sw * G / (2 * w); // Spectrum per unit wavenumber
					float th = atan2f(kz, kx) - WIND;
					float d = 0.85f * powf(fabsf(cosf(th / 2)), 2 * SPREAD) / norm + 0.15f / (2 * PI);
					float s = sk * d / km; // Per unit area of wavenumber space
					a = sqrtf(2 * s * (dk * 30) * (dk * 30)) * 30; // Metres to game units
				}
				size_t i = ((static_cast<size_t>(c) * FN + v) * FN + u);
				amp2[i * 2] = g1 * a / sqrtf(2.f);
				amp2[i * 2 + 1] = g2 * a / sqrtf(2.f);
			}
		for(int v = 0; v < FN; v++)
			for(int u = 0; u < FN; u++)
			{
				size_t i = (static_cast<size_t>(c) * FN + v) * FN + u;
				size_t j = (((size_t)c * FN + (FN - v) % FN) * FN + (FN - u) % FN);
				h0[i * 4] = amp2[i * 2];
				h0[i * 4 + 1] = amp2[i * 2 + 1];
				h0[i * 4 + 2] = amp2[j * 2];
				h0[i * 4 + 3] = -amp2[j * 2 + 1];
			}
	}
	glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &t_h0);
	glTextureStorage3D(t_h0, 1, GL_RGBA32F, FN, FN, FC);
	glTextureParameteri(t_h0, GL_TEXTURE_MIN_FILTER, GL_NEAREST); // OpenGL ES can't read 32 bit float textures with other filters
	glTextureParameteri(t_h0, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTextureSubImage3D(t_h0, 0, 0, 0, 0, FN, FN, FC, GL_RGBA, GL_FLOAT, h0.data());
	int levels = 9; // Mip levels for 256 down to 1
	for(GLuint * t : {&t_slope, &t_aux})
	{
		glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, t);
		glTextureStorage3D(*t, levels, GL_RGBA16F, FN, FN, FC);
		glTextureParameteri(*t, GL_TEXTURE_WRAP_S, GL_REPEAT);
		glTextureParameteri(*t, GL_TEXTURE_WRAP_T, GL_REPEAT);
		glTextureParameteri(*t, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glTextureParameteri(*t, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTextureParameterf(*t, GL_TEXTURE_MAX_ANISOTROPY, 16.f);
	}
	glGenFramebuffers(1, &s_fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
	for(int i = 0; i < FC * 2; i++)
		glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, i % 2 ? t_aux : t_slope, 0, i / 2);
	glNamedFramebufferDrawBuffers(s_fbo, FC * 2);
	for(Target & t : s_work)
	{
		t.n = FC * 2;
		std::fill_n(t.fmt, t.n, GL_RGBA32F);
		t.resize(FN, FN);
	}
}

/// Computes the wave textures for the time in seconds. Changes the framebuffer and the viewport
void fft_waves_update(double time)
{
	if(!s_fbo)
		init();
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	glViewport(0, 0, FN, FN);
	glUseProgram(p_spec);
	glUniform4f(L(p_spec, "u_len"), FLEN[0], FLEN[1], FLEN[2], 0);
	glUniform1f(L(p_spec, "u_loop"), static_cast<float>(fmod(time, LOOP) / LOOP));
	glBindTextureUnit(0, t_h0);
	glBindFramebuffer(GL_FRAMEBUFFER, s_work[0].fbo);
	fs_pass();

	int now = 0; ///< Work texture with the latest result
	const auto pass = [&now](GLuint to)
	{
		for(int i = 0; i < FC * 2; i++)
			glBindTextureUnit(i, s_work[now].tex[i]);
		glBindFramebuffer(GL_FRAMEBUFFER, to);
		fs_pass();
		now ^= 1;
	};
	glUseProgram(p_fft);
	for(int vertical = 0; vertical < 2; vertical++)
		for(int done = 1; done < FN; done *= 4)
		{
			glUniform1i(L(p_fft, "u_vertical"), vertical);
			glUniform1i(L(p_fft, "u_done"), done);
			pass(s_work[now ^ 1].fbo);
		}
	glUseProgram(p_finish);
	pass(s_fbo);
	glGenerateTextureMipmap(t_slope);
	glGenerateTextureMipmap(t_aux);
}

/// Binds the wave textures to the texture units unit and unit + 1 and sets the uniforms of prog, which must be current
void fft_waves_bind(GLuint prog, int unit)
{
	glBindTextureUnit(unit, t_slope);
	glBindTextureUnit(unit + 1, t_aux);
	glUniform1i(glGetUniformLocation(prog, "u_fslope"), unit);
	glUniform1i(glGetUniformLocation(prog, "u_faux"), unit + 1);
	glUniform4f(glGetUniformLocation(prog, "u_finv"), 1 / FLEN[0], 1 / FLEN[1], 1 / FLEN[2], 0);
	glUniform4f(glGetUniformLocation(prog, "u_fcell"), FCELLS[0], FCELLS[1], FCELLS[2], 0);
}
}
