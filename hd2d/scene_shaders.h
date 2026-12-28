/*
 * scene_shaders.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

// GLSL sources of the scene: ground, grass, water, sprites. World space: X east, Y south, Z up, in map pixels
#pragma once
namespace hd
{
inline constexpr const char * SCENE = R"(
uniform vec4 u_eye;    // xyz: camera position (world), w: time
uniform vec4 u_cam;    // x, y: sin, cos of the pitch, z: focal length (px), w: yaw
uniform vec4 u_view;   // xy: target size, zw: jitter (NDC)
vec3 turn(vec3 d, float a) { float c = cos(a), s = sin(a); return vec3(d.x * c + d.y * s, d.y * c - d.x * s, d.z); }
vec3 toView(vec3 w, vec3 eye, vec3 sc)
{
	vec3 d = turn(w - eye, sc.z);
	return vec3(d.x, -d.y * sc.x + d.z * sc.y, -d.y * sc.y - d.z * sc.x);
}
vec3 toView(vec3 w) { return toView(w, u_eye.xyz, u_cam.xyw); }
vec3 dirView(vec3 d) { d = turn(d, u_cam.w); return vec3(d.x, -d.y * u_cam.x + d.z * u_cam.y, -d.y * u_cam.y - d.z * u_cam.x); }
// Reverse depth: 16 / z
vec4 clip(vec3 v) { return vec4(v.xy * u_cam.z * 2.0 / u_view.xy + u_view.zw * v.z, 32.0 - v.z, v.z); }
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
#ifdef MOBILE
uniform sampler2D u_rand; // 256 x 256, one texture fetch instead of four hashes
float vnoise(vec2 p) { vec2 f = fract(p); return textureLod(u_rand, (floor(p) + f * f * (3.0 - 2.0 * f) + 0.5) / 256.0, 0.0).r; }
#else
float vnoise(vec2 p)
{
	vec2 i = floor(p), f = fract(p), u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}
#endif
float fbm(vec2 p)
{
	float s = 0.0, a = 0.5;
	for (int k = 0; k < 4; k++) s += a * vnoise(p), p = p * 2.03 + vec2(17.1, 5.3), a *= 0.5;
	return s;
}
uniform sampler2D u_hgt;   // Ground height, one value every 8 px
uniform sampler2D u_shore; // Distance into water (px, negative on land), one value every 4 px
float landHeight(vec2 p) { return texture(u_hgt, (p / 8.0 + 0.5) / vec2(textureSize(u_hgt, 0))).r; }
float shoreAt(vec2 p) // Cubic B-spline interpolation between values
{
	vec2 sz = vec2(textureSize(u_shore, 0)), t = p / 4.0, i = floor(t - 0.5) + 0.5, f = t - i;
	vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
	vec2 w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3, g0 = w0 + w1, g1 = w2 + w3;
	vec2 a = (i - 1.0 + w1 / g0) / sz, b = (i + 1.0 + w3 / g1) / sz;
	return (texture(u_shore, a).r * g0.x + texture(u_shore, vec2(b.x, a.y)).r * g1.x) * g0.y + (texture(u_shore, vec2(a.x, b.y)).r * g0.x + texture(u_shore, b).r * g1.x) * g1.y;
}
uniform float u_level;    // Water surface height
)";

/// Composes the visible ground from the terrain tiles, one texel per map pixel: land, rivers over it, roads
inline constexpr const char * COMPOSE_FS = R"(
uniform usampler2D u_cell;     // Per tile: land, river, road (image + 1, bits 14, 15: mirrored), terrain; levels stacked in y
uniform sampler2DArray u_tiles; // a: liquid type (LIQ_*)
uniform ivec4 u_org;  // xy: origin (px), zw: map size (tiles)
uniform int u_level;
layout(location = 0) out vec4 o_col;  // rgb premultiplied by a; a: 0 for water, else 1
layout(location = 1) out vec4 o_kind; // lava, mud, ice, void
vec4 tile(uint c, ivec2 q)
{
	if ((c & 0x3fffu) == 0u) return vec4(0.0);
	if ((c & 0x4000u) != 0u) q.x = 31 - q.x;
	if ((c & 0x8000u) != 0u) q.y = 31 - q.y;
	return texelFetch(u_tiles, ivec3(q, int(c & 0x3fffu) - 1), 0);
}
void main()
{
	ivec2 p = clamp(ivec2(gl_FragCoord.xy) + u_org.xy, ivec2(0), u_org.zw * 32 - 1);
	uvec4 c = texelFetch(u_cell, (p >> 5) + ivec2(0, u_level * u_org.w), 0);
	vec4 t = tile(c.r, p & 31), r = tile(c.g, p & 31);
	if (r.a > 0.0) t = r;
	// Roads are drawn half a tile lower
	ivec2 q = p - ivec2(0, 16);
	if (q.y >= 0) {
		vec4 d = tile(texelFetch(u_cell, (q >> 5) + ivec2(0, u_level * u_org.w), 0).b, q & 31);
		if (d.a > 0.0) t = d;
	}
	int a = int(t.a * 255.0 + 0.5);
	float dry = a == 64 ? 0.0 : 1.0;
	o_col = vec4(t.rgb * dry, dry);
	o_kind = vec4(a == 96, a == 128, a == 160, c.a == 9u && dot(t.rgb, vec3(1.0)) < 0.01);
}
)";

/// Ground of a battlefield: the background image inside the field, random patches of it outside, blended
inline constexpr const char * BATTLE_FS = R"(
uniform sampler2D u_paint;
uniform vec4 u_arena; // xy: field origin, z: terrain (T_*), w: bits 1 siege, 2 ship, 4 two ships
uniform float u_top;   // Row where the ground begins
uniform int u_special; // Special battlefield, -1: none
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_kind; // lava, mud, ice
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float vnoise(vec2 p)
{
	vec2 i = floor(p), f = fract(p), u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}
float ship_gap(float y) { return 13.0 + 24.0 * smoothstep(0.0, 1.0, (230.0 - y) / 330.0); }
// Tiling after Heitz and Neyret: blends three patches per point, chosen on a triangle grid
vec3 pieces(vec2 p)
{
	const float R = 150.0;
	vec2 q = p / R, s = vec2(q.x - 0.57735 * q.y, 1.1547 * q.y), i = floor(s), f = s - i;
	vec3 b = f.x + f.y < 1.0 ? vec3(1.0 - f.x - f.y, f.x, f.y) : vec3(f.x + f.y - 1.0, 1.0 - f.y, 1.0 - f.x);
	vec2 v[3];
	if (f.x + f.y < 1.0) v[0] = i, v[1] = i + vec2(1, 0), v[2] = i + vec2(0, 1);
	else v[0] = i + vec2(1, 1), v[1] = i + vec2(1, 0), v[2] = i + vec2(0, 1);
	bool siege = (int(u_arena.w) & 1) != 0;
	vec3 sum = vec3(0.0);
	float all = 0.0;
	for (int k = 0; k < 3; k++) {
		vec2 at = vec2(v[k].x + 0.5 * v[k].y, 0.866 * v[k].y) * R, h = vec2(hash(v[k]), hash(v[k] + 57.3));
		vec2 c = mix(vec2(160.0, 270.0), vec2(siege ? 260.0 : 640.0, 396.0), h), d = p - at;
		if (hash(v[k] + 11.1) > 0.5) d.x = -d.x;
		vec3 t = textureLod(u_paint, clamp((c + d) / vec2(800.0, 556.0), 0.002, 0.998), 0.0).rgb;
		float w = pow(b[k], 5.0) * (0.25 + dot(t, vec3(0.3, 0.6, 0.1)));
		sum += t * w, all += w;
	}
	return sum / max(all, 1e-5);
}
void main()
{
	vec2 p = gl_FragCoord.xy - u_arena.xy;
	int bits = int(u_arena.w), kind = int(u_arena.z);
	float n = vnoise(p / 23.0) * 0.6 + vnoise(p / 9.0) * 0.4;
	vec2 e = min(p - vec2(0.0, u_top + 2.0), vec2(800.0, 556.0) - p);
	bool ship = (bits & 2) != 0, two = (bits & 4) != 0;
	float top = two ? 0.0 : u_top, a = two ? 0.0 : ship ? step(0.0, min(e.x, e.y)) : smoothstep(0.0, 46.0, min(e.x, e.y) - n * 26.0);
	vec3 c = pieces(p);
	if (ship) { // The deck continues, mirrored
		float h = 554.0 - top, y = abs(mod(p.y - top, 2.0 * h) - h);
		vec2 q = vec2(p.x, top + h - y);
		// Two ships: fill with planks from a part without the painted railings
		if (two) {
			vec2 k = p.x < 396.0 ? vec2(792.0 - p.x, 640.0 - p.y) : p;
			q = vec2(510.0 + abs(mod(k.x - 396.0, 580.0) - 290.0), 72.0 + abs(mod(k.y - 72.0, 964.0) - 482.0));
		}
		if (!two) q.x = abs(fract(p.x / 1600.0 + 0.5) * 2.0 - 1.0) * 800.0;
		c = textureLod(u_paint, q / vec2(800.0, 556.0), 0.0).rgb;
	}
	// The image is dithered: smooth it, except across edges
	if (a > 0.0) {
		vec3 m = texelFetch(u_paint, clamp(ivec2(p), ivec2(0, int(top)), ivec2(799, 555)), 0).rgb, sum = vec3(0.0);
		float all = 0.0;
		for (int i = 0; i < 9; i++) {
			vec3 q = texelFetch(u_paint, clamp(ivec2(p) + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0, int(top)), ivec2(799, 555)), 0).rgb, d = q - m;
			float w = exp(-dot(d, d) * 26.0) * (i == 4 ? 1.0 : 0.62);
			sum += q * w, all += w;
		}
		c = mix(c, sum / all, a);
	}
	float l = dot(c, vec3(0.3, 0.6, 0.1));
	float hi = max(c.r, max(c.g, c.b)), sat = (hi - min(c.r, min(c.g, c.b))) / max(hi, 0.01);
	// Tone down oversaturated green
	if (!ship && c.g > c.r && c.g > c.b) c = mix(c, vec3(l), 0.55 * smoothstep(0.50, 0.95, sat)) * mix(vec3(1.0), vec3(1.10, 0.90, 0.90), smoothstep(0.6, 0.9, sat));
	if (kind == 3) c *= 0.80;
	if (u_special == 9) c *= 0.76;
	if (u_special == 7) c *= 0.72;
	if (u_special == 6) c = mix(vec3(0.24, 0.31, 0.10), vec3(0.50, 0.44, 0.28), smoothstep(0.35, 0.7, n + 0.25 * vnoise(p / 61.0))) * (0.8 + 0.4 * vnoise(p / 3.0)); // SPECIAL_POOLS: replaces the ground colour
	if (kind == 10) c = mix(vec3(l), c, 0.74) * vec3(1.02, 0.94, 0.90);
	if (kind == 11) c = mix(vec3(l), c, 0.80) * 0.94;
	if (ship) {
		c = mix(vec3(l), c, 0.62) * vec3(0.98, 0.95, 0.94);
		// Sea bed between and beside the ships, island above
		if (two ? abs(p.x - 396.0) < ship_gap(p.y) || p.y < -432.0 : abs(p.y - 262.0) > 352.0) c = p.y < -700.0 ? mix(vec3(0.50, 0.43, 0.29), vec3(0.24, 0.30, 0.12), smoothstep(0.35, 0.6, vnoise(p / 60.0))) : vec3(0.05, 0.12, 0.15);
	}
	o_col = vec4(c, 1.0);
	o_kind = vec4(0.0);
	if (kind == 7) o_kind.r = smoothstep(0.12, 0.45, c.r - max(c.g, c.b)) * 0.45;
	if (u_special == 7) o_kind.r = smoothstep(0.42, 0.72, c.r) * 0.22;
	if (kind == 3) o_kind.b = 0.16;
	if (kind == 4) o_kind.g = 0.35 * (1.0 - smoothstep(0.16, 0.30, dot(c, vec3(0.3, 0.6, 0.1))));
}
)";

/// Grass tufts of three blades, instanced on a grid where the ground has grass
inline constexpr const char * GRASS_VS = R"(
uniform vec4 u_grid; // xy: origin, z: step, w: instances per row
uniform vec4 u_field; // xy: field origin, z: height, w: density
out vec3 v_col, v_n;
out float v_z;
void main()
{
	vec2 cell = vec2(gl_InstanceID % int(u_grid.w), gl_InstanceID / int(u_grid.w));
	int blade = gl_VertexID / 3, k = gl_VertexID % 3;
	vec2 r = vec2(hash(cell + float(blade) * 7.7), hash(cell.yx + 31.7 + float(blade) * 3.1));
	vec2 p = u_grid.xy + (cell + r) * u_grid.z;
	vec3 c = textureLod(u_comp, (p - u_win.xy) * u_win.zw, 1.0).rgb;
	float lum = dot(c, vec3(0.3, 0.6, 0.1)), patches = smoothstep(0.32, 0.62, fbm(p / 95.0 + 3.0));
	vec2 f = p - u_field.xy, o = max(max(vec2(40.0, 86.0) - f, f - vec2(760.0, 556.0)), 0.0);
	float away = smoothstep(0.0, 90.0, length(o));
	float h = u_field.z * (5.0 + 11.0 * hash(cell + 5.5)) * mix(0.55, 1.35, away) * (0.55 + 0.75 * patches);
	if (hash(cell + 77.0) > u_field.w * mix(0.35, 1.0, patches) || shoreAt(p) > -3.0) h = 0.0;
	float t = u_eye.w, wind = sin(t * 1.7 + p.x * 0.021 + p.y * 0.013) * 0.5 + sin(t * 3.9 + p.x * 0.06) * 0.22 + (r.x - 0.5) * 1.6;
	vec3 right = vec3(cos(u_cam.w), sin(u_cam.w), 0.0);
	vec3 w = vec3(p, landHeight(p) - 0.5);
	if (k == 2) w += vec3(wind * h * 0.45, (r.y - 0.5) * h * 0.5, h); else w += right * (k == 0 ? -1.0 : 1.0) * (0.55 + 0.05 * h);
	if (h <= 0.0) w = vec3(0.0, 0.0, -1e5);
	v_col = c * (k == 2 ? 1.32 + 0.35 * r.y : 0.74) * mix(vec3(1.0), vec3(1.06, 1.04, 0.86), r.x);
	v_n = dirView(normalize(vec3(wind * 0.25, 0.25, 1.0)));
	vec3 v = toView(w);
	v_z = v.z;
	gl_Position = clip(v);
}
)";
inline constexpr const char * GRASS_FS = R"(
in vec3 v_col, v_n;
in float v_z;
void main()
{
	o_color = o_albedo = vec4(v_col, 1.0), o_normal = vec4(v_n, 1.0), o_emit = vec4(0.0), o_depth = vec4(v_z, 1.0, 0.0, 1.0), o_more = vec4(0.0, 0.0, 0.0, 1.0), o_motion = vec4(0.0);
}
)";

inline constexpr const char * GROUND_VS = R"(
uniform vec4 u_grid; // xy: origin, z: step
#ifdef SHADOW
uniform mat4 u_lmat;
#else
out vec3 v_w;
out vec3 v_n;
#endif
void main()
{
	vec2 p = u_grid.xy + vec2(gl_VertexID >> 1, gl_InstanceID + (gl_VertexID & 1)) * u_grid.z;
	float h = landHeight(p);
#ifdef SHADOW
	gl_Position = u_lmat * vec4(p, h, 1.0);
#else
	v_n = vec3(landHeight(p - vec2(8, 0)) - landHeight(p + vec2(8, 0)), landHeight(p - vec2(0, 8)) - landHeight(p + vec2(0, 8)), 16.0);
	v_w = vec3(p, h);
	gl_Position = clip(toView(v_w));
#endif
}
)";

/// Upscaling of the original graphics: Lanczos kernel rotated and stretched along detected edges (AMD FSR 1, applied to
/// source texels), then sharpened by u_crisp at source scale, because the final sharpening pass only covers single screen
/// pixels and a source texel spans two or three. ART(ivec2) must return a premultiplied texel
inline constexpr const char * ENLARGE = R"(
#ifdef MOBILE
// Texels per screen pixel below which the upscaling is used; lower on mobile, so it only applies when zoomed in
const float FINE = 0.65;
#else
const float FINE = 1.0;
#endif
uniform float u_crisp;
void edge(inout vec2 dir, inout float len, float w, float A, float B, float C, float D, float E)
{
	vec2 d = vec2(D - B, E - A), l = clamp(abs(d) / max(max(abs(vec2(D, E) - C), abs(C - vec2(B, A))), 1e-5), 0.0, 1.0);
	dir += d * w, len += dot(l * l, vec2(w));
}
vec4 enlarge(vec2 t)
{
	vec2 pp = t - 0.5, fp = floor(pp);
	pp -= fp;
	ivec2 i = ivec2(fp);
	const ivec2 O[12] = ivec2[](ivec2(0, -1), ivec2(1, -1), ivec2(-1, 0), ivec2(0, 0), ivec2(1, 0), ivec2(2, 0), ivec2(-1, 1), ivec2(0, 1), ivec2(1, 1), ivec2(2, 1), ivec2(0, 2), ivec2(1, 2));
	vec4 c[12];
	float l[12];
	for (int k = 0; k < 12; k++) c[k] = ART(i + O[k]), l[k] = dot(c[k], vec4(0.3, 0.6, 0.1, 0.5));
	vec2 dir = vec2(0.0);
	float len = 0.0;
	edge(dir, len, (1.0 - pp.x) * (1.0 - pp.y), l[0], l[2], l[3], l[4], l[7]);
	edge(dir, len, pp.x * (1.0 - pp.y), l[1], l[3], l[4], l[5], l[8]);
	edge(dir, len, (1.0 - pp.x) * pp.y, l[3], l[6], l[7], l[8], l[10]);
	edge(dir, len, pp.x * pp.y, l[4], l[7], l[8], l[9], l[11]);
	float r = dot(dir, dir);
	dir = r < 3e-5 ? vec2(1.0, 0.0) : dir * inversesqrt(r);
	len = len * 0.5, len *= len;
	float stretch = 1.0 / max(abs(dir.x), abs(dir.y)), lob = 0.5 - 0.29 * len, clp = 1.0 / lob;
	vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
	vec4 sum = vec4(0.0), low = vec4(0.0);
	float all = 0.0, lall = 0.0;
	for (int k = 0; k < 12; k++) {
		vec2 o = vec2(O[k]) - pp, v = vec2(dot(o, dir), dot(o, vec2(-dir.y, dir.x))) * len2;
		float d2 = min(dot(v, v), clp), wb = 0.4 * d2 - 1.0, wa = lob * d2 - 1.0, w = (1.5625 * wb * wb - 0.5625) * wa * wa, g = exp(-0.8 * dot(o, o));
		sum += c[k] * w, all += w, low += c[k] * g, lall += g;
	}
	vec4 mn = min(min(c[3], c[4]), min(c[7], c[8])), mx = max(max(c[3], c[4]), max(c[7], c[8]));
	sum = clamp(sum / all, mn, mx);
	// No sharpening at the transparent border of the image
	vec3 more = (sum.rgb - low.rgb / lall) * u_crisp * smoothstep(0.6, 1.0, low.a / lall);
	return vec4(clamp(sum.rgb + more, mn.rgb * 0.8, mix(mx.rgb, vec3(sum.a), 0.2)), sum.a);
}
)";

inline constexpr const char * GROUND_LIB = R"(
#ifndef ART
uniform sampler2D u_comp;  // Output of COMPOSE_FS
#endif
uniform sampler2D u_ckind;
uniform usampler2D u_cell;
uniform vec4 u_win;    // Composed ground: xy: origin, zw: 1 / size
uniform vec4 u_lev;    // xy: map size (tiles), z: level, w: detail
vec4 cubicComp(vec2 t, vec2 sz) // Catmull-Rom with 9 bilinear fetches: keeps edges when magnified, without visible texels
{
	vec2 c = floor(t - 0.5) + 0.5, f = t - c;
	vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);
	vec2 w12 = w1 + w2, t0 = (c - 1.0) / sz, t3 = (c + 2.0) / sz, t12 = (c + w2 / w12) / sz;
#define C(X, Y) textureLod(u_comp, vec2(X, Y), 0.0)
	vec4 r = (C(t0.x, t0.y) * w0.x + C(t12.x, t0.y) * w12.x + C(t3.x, t0.y) * w3.x) * w0.y + (C(t0.x, t12.y) * w0.x + C(t12.x, t12.y) * w12.x + C(t3.x, t12.y) * w3.x) * w12.y +
	         (C(t0.x, t3.y) * w0.x + C(t12.x, t3.y) * w12.x + C(t3.x, t3.y) * w3.x) * w3.y;
	return clamp(r, 0.0, 1.0);
}
vec3 bedAt(vec2 p) // Colour of the sand and stones under water
{
	float n = fbm(p * 0.06), m = vnoise(p * 0.55);
	return mix(vec3(0.42, 0.34, 0.22), vec3(0.62, 0.52, 0.35), n) * (0.75 + 0.5 * m);
}
// Ground colour at p; bump: height derived from the colour and noise
vec3 groundAt(vec2 p, vec2 dx, vec2 dy, bool fine, out float bump)
{
	vec2 sz = vec2(textureSize(u_comp, 0)), t = p - u_win.xy;
	float px = max(length(dx), length(dy));
#ifdef MOBILE
	bool soft = !fine;
#else
	bool soft = false;
#endif
	vec4 c = px < 0.95 && !soft ? cubicComp(t, sz) : textureGrad(u_comp, t / sz, dx / sz, dy / sz);
	vec3 bed = c.a < 0.6 ? bedAt(p) : vec3(0.0), col = mix(bed, c.rgb / max(c.a, 0.02), smoothstep(0.02, 0.6, c.a));
	float g = 0.0, l = dot(col, vec3(0.3, 0.6, 0.1));
#ifdef ART
	if (fine && px < FINE) c = mix(enlarge(t), c, smoothstep(0.8 * FINE, FINE, px)), col = mix(c.a < 0.6 ? bedAt(p) : bed, c.rgb / max(c.a, 0.02), smoothstep(0.02, 0.6, c.a));
#endif
	// Detail finer than the source texels, faded out below one screen pixel
	for (int k = 0; k < 3; k++) {
		float f = 0.5 * pow(2.1, float(k)), fade = clamp(1.6 - f * px * 1.6, 0.0, 1.0);
		g += (vnoise(p * vec2(f, f * 0.8) + float(k) * 13.7) - 0.5) * fade * (0.5 - 0.1 * float(k));
	}
	col *= 1.0 + g * 0.5 * u_lev.w;
	// Large scale variation, also hides tile repetition
	col *= 1.0 + (fbm(p / 340.0 + 9.0) - 0.47) * 0.45 * min(u_lev.w, 1.0);
	bump = g * 0.5 * u_lev.w + (l - 0.3) * 0.7;
	return col;
}
)";

inline constexpr const char * GBUF = R"(
layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_albedo;
layout(location = 2) out vec4 o_normal;
layout(location = 3) out vec4 o_emit;
layout(location = 4) out vec4 o_depth;  // r: view z, g: class (1 ground, 3 standing, 4 water)
layout(location = 5) out vec4 o_motion;
layout(location = 6) out vec4 o_more;    // Ground: relief + 4 * gloss; standing: shadow lookup offset
)";

inline constexpr const char * GROUND_FS = R"(
in vec3 v_w;
in vec3 v_n;
uniform vec3 u_sunw;
uniform vec4 u_rock;
uniform vec4 u_fight; // xy: field origin, z: hex brightness, w: 0 not a battle, 1 battle, 2 battle with hexes over water
uniform sampler2D u_hexes; // 17 x 11; r: reachable, g: hovered, b: marked, a: grid
void hexes(vec2 p, float px, inout vec3 c, inout vec3 e)
{
	float best = -1e3;
	vec2 cell = vec2(0.0), at_ = vec2(0.0);
	int row = int(floor((p.y - 86.0) / 42.0));
	for (int r = row - 1; r <= row; r++) {
		if (r < 0 || r > 10) continue;
		float left = 14.0 + ((r & 1) == 0 ? 22.0 : 0.0), col = floor((p.x - left) / 44.0);
		if (col < 0.0 || col > 16.0) continue;
		vec2 q = p - vec2(left + col * 44.0 + 22.0, 86.0 + float(r) * 42.0 + 26.0), d = abs(q);
		float i = min(22.0 - d.x, (26.0 - d.y - d.x * 0.4545) * 0.9104);
		if (i > best) best = i, cell = vec2(col, r), at_ = q;
	}
	if (best < -1.5 || (u_fight.w < 1.5 && shoreAt(p + u_fight.xy) > 0.0)) return;
	vec4 s = texelFetch(u_hexes, ivec2(cell), 0);
	float slant = (26.0 - abs(at_.y) - abs(at_.x) * 0.4545) * 0.9104;
	vec2 side = sign(at_ + 1e-4), nb = cell + (22.0 - abs(at_.x) < slant ? vec2(side.x, 0.0) : vec2((int(cell.y) & 1) == 0 ? max(side.x, 0.0) : min(side.x, 0.0), side.y));
	bool there = nb.x >= 0.0 && nb.x < 17.0 && nb.y >= 0.0 && nb.y < 11.0;
	vec4 ns = there ? texelFetch(u_hexes, ivec2(nb), 0) : vec4(0.0);
	float rim = s.r * (1.0 - ns.r), over = s.g * (1.0 - ns.g);
	float inner = cell.x > 0.5 && cell.x < 15.5 ? 1.0 : 0.0;
	float line = (1.0 - smoothstep(0.35, 0.35 + max(px * 1.2, 0.5), best)) * s.a * inner, glow = exp(-max(best, 0.0) / 4.5), in_ = smoothstep(0.0, 1.0, best);
	vec3 gold = vec3(1.0, 0.86, 0.52), pale = vec3(0.86, 0.92, 0.66);
	c = mix(c, pale * (0.35 + 0.65 * dot(c, vec3(0.35))) * 1.25, line * 0.34 * u_fight.z);
	c = mix(c, c * 1.10 + gold * 0.012, s.r * in_ * min(u_fight.z, 1.0)), e += gold * in_ * u_fight.z * (rim * (0.55 * exp(-max(best, 0.0) / 1.1) + 0.22 * exp(-max(best, 0.0) / 6.0)) + s.r * 0.012);
	c = mix(c, c * 1.18 + 0.02, s.g * in_), e += vec3(1.0, 0.93, 0.74) * in_ * (over * (0.9 * exp(-max(best, 0.0) / 1.3) + 0.42 * exp(-max(best, 0.0) / 7.0)) + s.g * 0.05);
	e += vec3(0.35, 0.6, 1.0) * s.b * in_ * (0.06 + 0.4 * glow);
}
void main()
{
	vec2 dx = dFdx(v_w.xy), dy = dFdy(v_w.xy);
	float b, bs;
	vec3 c = groundAt(v_w.xy, dx, dy, true, b);
	// bs: height one step toward the sun
	groundAt(v_w.xy + normalize(u_sunw.xy + 1e-5) * max(1.0, 0.8 * length(dx)), dx, dy, false, bs);
	float relief = clamp((b - bs) * 0.28, -0.15, 0.15);
	vec4 k = texture(u_ckind, (v_w.xy - u_win.xy) * u_win.zw);
	vec3 e = vec3(0.0);
	float t = u_eye.w, gloss = 0.0;
	if (k.r > 0.02) { // Lava: drifting crust over glow
		vec2 q = v_w.xy * 0.05;
		float n = fbm(q + vec2(t * 0.06, t * 0.03) + fbm(q * 1.7 - t * 0.04)), hot = smoothstep(0.35, 0.62, n);
		vec3 glow = mix(vec3(0.95, 0.16, 0.02), vec3(1.0, 0.72, 0.22), hot);
		float w = smoothstep(0.1, 0.6, k.r);
		c = mix(c, mix(vec3(0.12, 0.03, 0.02), glow, 0.35 + 0.65 * hot), w);
		e = glow * w * (0.55 + 1.1 * hot) * (0.9 + 0.1 * sin(t * 1.3 + v_w.x * 0.02));
	}
	gloss = max(k.b * 0.8, k.g * 0.6);
	if (u_fight.w > 0.5) hexes(v_w.xy - u_fight.xy, max(length(dx), length(dy)), c, e);
	vec3 n = normalize(v_n);
	if (u_fight.w > 0.5) { // Mountains around a battlefield
		float r = fbm(v_w.xy / 46.0), s = fbm(vec2(v_w.x * 0.7 + v_w.y * 0.4, v_w.z * 2.2 + r * 30.0) / 17.0), g = fbm(v_w.xy / 9.0), steep = 1.0 - n.z;
		c = mix(c, u_rock.rgb * (0.30 + 0.75 * s + 0.65 * g), smoothstep(0.05, 0.17, steep + (r - 0.5) * 0.16) * smoothstep(20.0, 90.0, v_w.z));
		c = mix(c, vec3(0.90, 0.94, 1.0) * (0.8 + 0.3 * g), clamp(u_rock.a, 0.0, 1.0) * smoothstep(330.0, 450.0, v_w.z * max(u_rock.a, 1.0) + (r - 0.5) * 240.0) * (1.0 - smoothstep(0.30, 0.62, steep)));
	}
	float wet = shoreAt(v_w.xy);
	c *= 1.0 - 0.3 * smoothstep(-9.0, -1.0, wet); // Damp bank
	o_color = o_albedo = vec4(c, 1.0);
	o_normal = vec4(dirView(n), 1.0);
	o_emit = vec4(e, 0.0);
	o_depth = vec4(toView(v_w).z, 1.0, 0.0, 1.0), o_more = vec4(relief + 4.0 * floor(gloss * 63.0), 0.0, 0.0, 1.0);
	o_motion = vec4(0.0);
}
)";

/// Sea and rivers: one flat quad over the water tiles; waves only affect the normals
inline constexpr const char * SEA_VS = R"(
uniform vec4 u_quad;
out vec3 v_w;
void main()
{
	v_w = vec3(mix(u_quad.xy, u_quad.zw, vec2(gl_VertexID & 1, gl_VertexID >> 1)), u_level);
	gl_Position = clip(toView(v_w));
}
)";
inline constexpr const char * SEA_FS = R"(
in vec3 v_w;
uniform vec4 u_sea;   // x: wave height, y: foam, z: clarity, w: sun strength
uniform vec2 u_tide;  // x: 1 / water_scale, y: time of the sea
uniform vec3 u_deep, u_shallow, u_sunw;
float caustic(vec2 p, float t)
{
	float c = 0.0;
	for (int k = 0; k < 2; k++) {
		vec2 q = p * (k == 0 ? 1.0 : 1.7) + vec2(t * 0.13, -t * 0.09) * (k == 0 ? 1.0 : -1.3);
		float n = fbm(q + fbm(q * 0.7 + t * 0.05) * 1.3);
		c += pow(1.0 - abs(n * 2.0 - 1.0), 6.0);
	}
	return c * 0.5;
}
void main()
{
	vec2 p = v_w.xy, w = p * u_tide.x, dx = dFdx(w), dy = dFdy(w);
	float t = u_tide.y, d = shoreAt(p) + (vnoise(p * 0.21) - 0.5) * 1.6;
	if (d < -1.2) discard;
	vec4 kind = texture(u_ckind, (p - u_win.xy) * u_win.zw);
	if (kind.r > 0.25) discard; // lava
	float mud = smoothstep(0.1, 0.5, kind.g);
	vec3 v = toView(v_w);
	vec2 slope;
	float var;
	vec3 chop;
	fftWaves(w * 1.6, dx * 1.6, dy * 1.6, slope, var, chop);
	float wide = smoothstep(8.0, 60.0, d);  // Narrow water (rivers) only ripples
	float gust = mix(0.5, 1.3, smoothstep(0.25, 0.75, fbm(w / 420.0 + t * vec2(0.012, 0.006))));
	float rip = smoothstep(-1.0, 9.0, d) * u_sea.x * gust * mix(0.35, 0.95, wide) * (1.0 - 0.6 * mud);
	slope *= rip;
	vec3 nw = normalize(vec3(-slope, 1.0)), V = -normalize(v);
	float cosv = max(dot(V, dirView(vec3(0, 0, 1))), 0.15), bedd = clamp(d * 0.62, 0.0, 30.0) * mix(1.6, 1.0, wide);
	vec3 bed = bedAt(p + nw.xy * min(d, 16.0) * 1.2) * mix(0.8, 0.55, smoothstep(0.0, 6.0, d));
	bed *= 1.0 + u_sea.w * exp(-bedd / 30.0) * (caustic(w * 0.05, t) * 1.2 - 0.2);
	vec3 T = exp(-vec3(0.16, 0.075, 0.058) / max(u_sea.z, 0.05) * bedd / cosv);
	vec3 deep = mix(u_shallow, u_deep, smoothstep(4.0, 70.0, d));
	vec3 body = bed * T + deep * (1.0 - T);
	body = mix(body, vec3(0.20, 0.13, 0.07) * (0.7 + 0.6 * fbm(w * 0.07 + t * 0.05)), mud);
	body = mix(body, vec3(0.085, 0.215, 0.33) * (0.8 + 0.5 * fbm(w * 0.09 - t * vec2(0.05, 0.08))), 0.72 * (1.0 - wide) * (1.0 - mud)); // Bluer tint so rivers do not look like wet ground
	body *= clamp(1.0 + dot(nw.xy, u_sunw.xy) * 0.75 * u_sea.w, 0.78, 1.45); // Swell shading toward and away from the sun
	vec3 cj = chop * rip * 1.2;
	float fold = (1.0 - cj.x) * (1.0 - cj.y) - cj.z * cj.z, crest = (1.0 - smoothstep(0.05, 0.45, fold)) * 0.6 * wide;
	float pattern = fbm(w * 0.07 + vec2(t * 0.07, t * 0.05)), lace = fbm(w * 0.19 - vec2(t * 0.11, t * 0.08));
	float open_ = smoothstep(14.0, 40.0, shoreAt(p + 26.0 * normalize(vec2(shoreAt(p + vec2(6, 0)) - shoreAt(p - vec2(6, 0)), shoreAt(p + vec2(0, 6)) - shoreAt(p - vec2(0, 6))) + 1e-4)));
	float swash = 3.0 + 2.2 * sin(t * 0.8 + pattern * 7.0), shore = 1.0 - smoothstep(0.0, swash, d);
	float bands = (1.0 - smoothstep(8.0, 34.0, d)) * smoothstep(0.6, 0.95, sin(d * 0.42 + t * 0.9 + pattern * 3.0) * 0.5 + 0.5);
	float cover = clamp(crest * 1.2 + (shore * 0.95 + bands * 0.6) * mix(0.25, 1.0, open_), 0.0, 1.5) * (1.0 - mud);
	float foam = smoothstep(0.45, 0.95, cover * (0.25 + 1.5 * mix(pattern, lace, 0.6))) * u_sea.y;
	float edge = smoothstep(-1.2, 0.8, d);
	o_color = vec4(body, edge);
	o_albedo = vec4(foam, clamp(crest + dot(slope, slope) * 2.0, 0.0, 1.0) * (1.0 - mud), sqrt(clamp(var * rip * rip / 0.25, 0.0, 1.0)), step(0.5, edge));
	o_normal = vec4(dirView(nw), step(0.5, edge));
	o_emit = vec4(0.0);
	o_depth = vec4(v.z, 4.0, 0.0, step(0.5, edge)), o_more = vec4(0.0, 0.0, 0.0, step(0.5, edge));
	o_motion = vec4(0.0);
}
)";

/// Sprites: each is a grid of small quads that follows the depth of the object (shape_make in atlas.cpp)
inline constexpr const char * CARD_VS = R"(
layout(location = 0) in vec4 a_a; // xy: left and lower edge of the full image on the map, zw: offset of the trimmed part in it
layout(location = 1) in vec4 a_b; // xy: size of the trimmed part, zw: of the full image
layout(location = 2) in vec4 a_c; // xy: atlas position, z: layer, w: shape (-1: flat)
layout(location = 3) in vec4 a_d; // xy: motion since last frame, z: FX_* bits, w: 2 if the image changed, plus transparency
layout(location = 4) in vec4 a_e; // xy: ground anchor and scaling centre, z: scale, w: >= 1 faces the camera, w - 1: extra height
layout(location = 5) in vec4 a_f; // Outline colour, a: 0 for none
layout(location = 6) in vec4 a_g; // Spell tint: rgb colour, a: amount
uniform sampler2DArray u_shape; // SHAPE x SHAPE; r: front, g: back, b: ground contact, in px north of the lower edge of the image
uniform int u_mode;          // 0 flat, 1 standing, 2 front and 3 back shadow casters, 4 contact shadows, 5 seen through walls, 6 water reflection
uniform mat4 u_lmat;
uniform float u_tall;        // Height of one sprite pixel
uniform float u_nearer;      // Depth bias toward the camera against clipping by the ground (battles)
uniform vec4 u_peye, u_pcam; // Camera of the last frame
out vec3 v_uvw;              // Atlas texel coordinates multiplied by w, and w: affine interpolation in screen space
flat out vec4 v_c, v_rect;
flat out int v_fx;
flat out vec4 v_line, v_tint;
flat out float v_fade;
out vec3 v_view, v_n;
out vec2 v_motion, v_q;
flat out float v_lift;
out float v_h;                // Height above the ground contact (u_mode 6)
out vec2 v_pic;               // Position on the full image from its lower left corner in px, multiplied by w like v_uvw
flat out vec3 v_whole;        // xy: size of the full image, z: shape
// View position of a point of a standing sprite. The sprite keeps its painted outline from any view angle: upright, size
// given by the distance of its foot. The shape only moves each point along its line of sight to the right depth.
// A: foot (view space); p: offset on the image from the foot (right, up); base: part of p.y that is ground in front of
// the foot; depth: distance behind the ground contact; back: additional shift north; cam: sin, cos of the pitch
vec3 stand(vec3 A, vec2 p, float base, float depth, float back, vec2 cam)
{
	vec3 N = vec3(0.0, cam.x, cam.y), U = vec3(0.0, cam.y, -cam.x), B = A + vec3(p, 0.0); // N: north, U: up
	float H = max(-dot(A, U), 1.0), g = H / max(H - min(p.y, base) * cam.y, H * 0.2); // H: eye height above the foot, g: distance factor of the ground
	if (p.y <= base) return B * g + N * back;
	float over = max(atan(H, dot(A, N)) - 1.19, 0.0), high = H - p.y * cam.y; // Leans back when seen steeply from above
	vec3 n = N * cos(over) - U * sin(over);
	float k = (dot((A + vec3(p.x, base, 0.0)) * g, n) + depth * cos(over)) / max(dot(B, n), 1.0);
	// Not below the ground
	if (high > H * 0.2) k = min(k, H / high);
	return B * k + N * back;
}
vec3 toWorld(vec3 v) { return u_eye.xyz + turn(vec3(v.x, -v.y * u_cam.x - v.z * u_cam.y, v.y * u_cam.y - v.z * u_cam.x), -u_cam.w); }
vec2 place(vec2 p, vec4 e)
{
	vec2 r = (p - e.xy) * e.z;
	return e.xy + (e.w > 0.5 ? turn(vec3(r, 0.0), -u_cam.w).xy : r);
}
const vec2 Q[6] = vec2[](vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(0, 1), vec2(1, 0), vec2(1, 1));
void main()
{
	int cell = gl_VertexID / 6, fx = int(a_d.z);
	vec2 q = u_mode == 4 ? Q[gl_VertexID % 6] : (Q[gl_VertexID % 6] + vec2(cell % CARD_N, cell / CARD_N)) / float(CARD_N);
	if ((u_mode == 2 || u_mode == 3) && (fx & 16) != 0) { gl_Position = vec4(0.0, 0.0, -2.0, 1.0); return; } // The painted background of a battlefield casts no shadow
	bool flip = (fx & 128) != 0;
	v_c = a_c, v_rect = vec4(a_c.xy, a_b.xy), v_q = q * 2.0 - 1.0, v_fx = fx, v_line = a_f, v_lift = a_e.w, v_tint = a_g, v_fade = fract(a_d.w);
	vec2 full = a_a.zw + vec2(q.x, 1.0 - q.y) * a_b.xy; // From the left and from below
	vec2 at_ = vec2(a_a.x + (flip ? a_b.z - full.x : full.x), full.y) - vec2(a_e.x, a_a.y - a_e.y); // Relative to the foot
	vec3 w, ground = vec3(a_e.xy, landHeight(a_e.xy) + max(a_e.w - 1.0, 0.0)), before = vec3(0.0);
	bool up = u_mode != 0 && u_mode != 4 && a_c.w >= 0.0;
	v_n = vec3(0, 0, 1), v_h = 0.0, v_pic = full, v_whole = vec3(a_b.zw, a_c.w);
	if (up) {
		vec2 t = full / a_b.zw, e = vec2(1.0 / 32.0, 0.0), r = at_ * vec2(1.0, u_tall) * a_e.z, side = a_e.w > 0.5 ? vec2(0.0) : vec2(r.x, 0.0);
		vec3 f = texture(u_shape, vec3(t, a_c.w)).rgb * 255.0;
		r.x -= side.x;
		float gx = (texture(u_shape, vec3(t + 2.0 * e, a_c.w)).r - texture(u_shape, vec3(t - 2.0 * e, a_c.w)).r) * 255.0 / (a_b.z / 8.0);
		// Limit steep steps in depth (a porch) from tilting the normal above them
		gx /= 1.0 + 0.7 * abs(gx);
		float gu = clamp((texture(u_shape, vec3(t + e.yx, a_c.w)).r - texture(u_shape, vec3(t - e.yx, a_c.w)).r) * 255.0 / (a_b.w / 16.0), 0.0, 1.0);
		v_n = normalize(vec3((flip ? -gx : gx) * u_tall, (1.0 - gu) * u_tall, gu + 0.25));
		if (a_e.w > 0.5) v_n = turn(v_n, -u_cam.w);
		// Reflection: each column is mirrored at its ground contact
		if (u_mode == 6) {
			// Objects on land are mirrored as one piece
			bool lies = (fx & 4) != 0, floats = lies || shoreAt(a_e.xy) > 0.0;
			float foot = (f.b - a_a.y + a_e.y) * a_e.z * (lies ? u_cam.x : floats ? u_tall : 0.25 * u_tall);
			v_h = r.y - (f.b - a_a.y + a_e.y) * u_tall * a_e.z, gl_Position = clip(toView(ground + vec3(side, 0.0)) + vec3(r.x, foot - v_h - 2.0 * max(ground.z - u_level, 0.0) * u_cam.y, 0.0));
			v_uvw = vec3((a_c.xy + q * a_b.xy) * gl_Position.w, gl_Position.w), v_pic *= gl_Position.w;
			return;
		}
		v_view = stand(toView(ground + vec3(side, 0.0)), r, (f.b - a_a.y + a_e.y) * u_tall * a_e.z, (f.r - f.b) * a_e.z, u_mode == 3 ? (f.g - f.r) * a_e.z : 0.0, u_cam.xy);
		w = toWorld(v_view), before = toView(ground + vec3(side - a_d.xy, 0.0), u_peye.xyz, u_pcam.xyw) + vec3(r, 0.0);
	} else {
		if (u_mode == 4 && u_nearer == 0.0) { // Contact shadow on the map: around the lower part of the image, with a margin of 14 px
			vec2 size = vec2(a_b.x, min(a_b.y, 150.0)) + 28.0, p = vec2(q.x, 1.0 - q.y) * size - 14.0;
			v_pic = a_a.zw + p, v_uvw = vec3(a_c.xy + vec2(p.x, a_b.y - p.y), 1.0);
			p = vec2(a_a.x + (flip ? a_b.z - v_pic.x : v_pic.x) - a_e.x, v_pic.y - a_a.y + a_e.y) * vec2(1.0, u_tall) * a_e.z;
			gl_Position = clip(toView(ground + (a_e.w > 0.5 ? vec3(0.0) : vec3(p.x, 0.0, 0.0))) + vec3(a_e.w > 0.5 ? p.x : 0.0, p.y, 0.0));
			v_pic *= gl_Position.w, v_uvw *= gl_Position.w;
			return;
		}
		if (u_mode == 4) { // Contact shadow in battles: placed at the foot of the object
			float t = (a_a.z + a_b.x * 0.5) / a_b.z, f = (texture(u_shape, vec3(t, 0.5, a_c.w)).b * 255.0 - a_a.y + a_e.y) * u_tall * a_e.z;
			vec3 mid = vec3((a_a.x + (flip ? 1.0 - t : t) * a_b.z - a_e.x) * a_e.z, 0.0, 0.0), c = toWorld(stand(toView(ground + (a_e.w > 0.5 ? turn(mid, -u_cam.w) : mid)), vec2(0.0, f), f, 0.0, 0.0, u_cam.xy));
			w.xy = c.xy + turn(vec3((q * 2.0 - 1.0) * vec2(a_b.x * 0.5, clamp(a_b.x * 0.22, 6.0, 40.0)) * a_e.z, 0.0), -u_cam.w).xy;
		} else w.xy = place(vec2(at_.x + a_e.x, a_a.y - full.y), a_e);
		w.z = landHeight(w.xy) + (u_mode == 0 ? 0.6 : 0.0);
		v_view = toView(w), before = toView(w - vec3(a_d.xy, 0.0), u_peye.xyz, u_pcam.xyw);
	}
	v_uvw = vec3(a_c.xy + q * a_b.xy, 1.0);
	if (u_mode == 2 || u_mode == 3) { gl_Position = u_lmat * vec4(w, 1.0); return; }
	gl_Position = clip(v_view);
	v_uvw *= v_view.z, v_pic *= v_view.z;
	gl_Position.z = 32.0 * v_view.z / max(v_view.z - u_nearer, 1.0) - v_view.z;
	// Motion of the object itself, without camera motion
	vec3 e = toView(w, u_peye.xyz, u_pcam.xyw), f = before;
	v_motion = (f.xy / max(f.z, 1.0) - e.xy / max(e.z, 1.0)) * u_pcam.z / u_view.xy;
	// The image changed: large motion to discard the TAA history
	if (a_d.w > 1.5) v_motion = vec2(8.0);
}
)";
/// Pixels of a sprite, premultiplied. Negative layers are poses made by poses.cpp
inline constexpr const char * CARD_ART = R"(
uniform sampler2DArray u_atlas;
uniform sampler2DArray u_pose;
flat in vec4 v_c;
vec4 ART(ivec2 p)
{
	if (v_c.z < 0.0) return texelFetch(u_pose, ivec3(p, int(-v_c.z - 0.5)), 0);
	return texelFetch(u_atlas, ivec3(p, int(v_c.z + 0.5)), 0);
}
vec4 atlas(vec2 t)
{
	if (v_c.z < 0.0) return textureLod(u_pose, vec3(t / vec2(textureSize(u_pose, 0).xy), -v_c.z - 1.0), 0.0);
	return textureLod(u_atlas, vec3(t / 4096.0, v_c.z), 0.0);
}
)";
inline constexpr const char * CARD_FS = R"(
in vec3 v_uvw;
flat in vec4 v_rect;
flat in int v_fx;
flat in vec4 v_line, v_tint;
flat in float v_fade;
in vec3 v_view, v_n;
in vec2 v_motion, v_q;
flat in float v_lift;
in float v_h;
in vec2 v_pic;
flat in vec3 v_whole;
uniform sampler2DArray u_shape;
uniform int u_mode;
uniform float u_nearer;
uniform vec4 u_cardp; // x: night, y: relief, z: contact shadow strength, w: glow
float opacity(vec2 t) { return any(lessThan(t, v_rect.xy)) || any(greaterThan(t, v_rect.xy + v_rect.zw)) ? 0.0 : atlas(t).a; }
float aboveGround(vec2 p) { return p.y - texture(u_shape, vec3(p / v_whole.xy, v_whole.z)).b * 255.0; } // Pixels above the ground contact of this column
#ifdef SHADOW
void main() { if (atlas(v_uvw.xy / v_uvw.z).a < 0.5 || v_fade > 0.6 || (v_fx & 64) != 0) discard; }
#else
void main()
{
	if (u_mode == 4 && u_nearer == 0.0) { // Contact shadow on the map: the blurred outline of the lowest part
		vec2 at_ = v_pic / v_uvw.z;
		if ((v_fx & 64) != 0 || aboveGround(at_) > 44.0) discard;
		float dark = 0.0, all = 0.0, turned = hash(gl_FragCoord.xy) * 6.2832;
		for (int k = 0; k < 28; k++) {
			float f = (float(k) + 0.5) / 28.0, w = (1.0 - f) * (1.0 - f);
			vec2 o = vec2(cos(turned + float(k) * 2.4), sin(turned + float(k) * 2.4)) * f * 14.0;
			all += w;
			dark += w * opacity(v_uvw.xy / v_uvw.z + vec2(o.x, -o.y)) * (1.0 - smoothstep(8.0, 24.0, aboveGround(at_ + o)));
		}
		dark = min(1.6 * dark / all, 0.72) * (1.0 - v_fade);
		if (dark < 0.004) discard;
		o_color = o_albedo = vec4(0.0, 0.0, 0.0, dark * u_cardp.z);
		o_normal = o_emit = o_depth = o_more = o_motion = vec4(0.0);
		return;
	}
	if (u_mode == 4) { // Contact shadow in battles
		float r = dot(v_q, v_q);
		if (r >= 1.0 || (v_fx & 64) != 0) discard;
		o_color = o_albedo = vec4(0.0, 0.0, 0.0, (1.0 - r) * (1.0 - r) * u_cardp.z * (1.0 - v_fade));
		o_normal = o_emit = o_depth = o_more = o_motion = vec4(0.0);
		return;
	}
	vec2 v_uv = v_uvw.xy / v_uvw.z, t = clamp(v_uv, v_rect.xy - 0.5, v_rect.xy + v_rect.zw + 0.5);
	float mag = max(length(dFdx(v_uv)), length(dFdy(v_uv)));
	vec4 c = mag < FINE ? mix(enlarge(t), atlas(t), smoothstep(0.8 * FINE, FINE, mag)) : atlas(t);
	// Minified: average over the pixel footprint
	if (mag > 1.3) {
		vec2 a = dFdx(v_uv) * 0.25, b = dFdy(v_uv) * 0.25;
		c = 0.25 * (atlas(t + a + b) + atlas(t + a - b) + atlas(t - a + b) + atlas(t - a - b));
	}
	c.rgb = mix(c.rgb, dot(c.rgb, vec3(0.299, 0.587, 0.114)) * (v_tint.rgb * 0.75 + 0.25), v_tint.a);
	if (u_mode == 6) {
		float a = (1.0 - v_fade) * smoothstep(0.35, 0.65, c.a) * smoothstep(-2.0, 1.0, v_h) * exp(-max(v_h, 0.0) / 75.0);
		if (a < 0.004 || (v_fx & 64) != 0) discard;
		vec3 q = c.rgb / max(c.a, 1e-3);
		float hi = max(q.r, max(q.g, q.b)), lo = min(q.r, min(q.g, q.b)), glow = smoothstep(0.6, 0.85, hi) * smoothstep(0.25, 0.5, hi - lo) * u_cardp.w;
		// Values above 1 glow in the reflection
		o_color = vec4(q * (1.0 + 4.0 * ((v_fx & 2) != 0 ? glow : (v_fx & 32) != 0 ? glow * u_cardp.x : 0.0)), a);
		o_albedo = o_normal = o_emit = o_depth = o_more = o_motion = vec4(0.0);
		return;
	}
	if (u_mode == 5) {
		if (c.a < 0.5 || (v_fx & 64) != 0 || v_lift > 1.5) discard;
		vec3 q = c.rgb / max(c.a, 1e-3);
		float seen = 0.55 * (1.0 - v_fade);
		o_color = o_albedo = vec4(q, seen), o_emit = vec4(q * 0.12, seen), o_normal = o_depth = o_more = o_motion = vec4(0.0);
		return;
	}
	if ((v_fx & 64) != 0) { // FX_SOFT (magic, fire, arrows): keeps the painted transparency, FX_GLOW ones are emissive
		if (c.a < 0.004) discard;
		vec3 q = c.rgb / max(c.a, 1e-3);
		float hi = max(q.r, max(q.g, q.b)), lo = min(q.r, min(q.g, q.b));
		c.a *= 1.0 - v_fade;
		o_color = o_albedo = vec4(q, c.a);
		o_emit = vec4((v_fx & 2) != 0 ? q * (0.25 + 1.1 * smoothstep(0.45, 0.85, hi)) * u_cardp.w : vec3(0.0), c.a);
		o_normal = o_depth = o_more = o_motion = vec4(0.0);
		return;
	}
	// Edge softness of one screen pixel at any magnification
	float a = clamp((c.a - 0.5) / clamp(mag * 0.8, 0.12, 1.0) + 0.5, 0.0, 1.0) * (1.0 - v_fade);
	if (v_line.a > 0.0 && a < 0.996 && v_fade == 0.0) { // Outline of a selected or hovered object
		float near_ = 0.0;
		for (int k = 0; k < 12; k++) { float an = float(k) * 0.5235988; near_ = max(near_, atlas(t + vec2(cos(an), sin(an)) * 1.7).a); }
		near_ = smoothstep(0.25, 0.75, near_);
		if (near_ > a) {
			if (near_ < 0.01) discard;
			vec3 q = mix(v_line.rgb, c.rgb / max(c.a, 1e-3), a);
			o_color = vec4(q, near_), o_albedo = vec4(q, step(0.5, near_)), o_normal = vec4(dirView(v_n), step(0.5, near_)), o_emit = vec4(v_line.rgb * 0.8 * (1.0 - a), near_);
			o_depth = vec4(v_view.z - 0.5, 3.0, 0.0, step(0.5, near_)), o_more = vec4(10.0, 0.0, 0.0, step(0.5, near_)), o_motion = vec4(v_motion, 0.0, step(0.5, near_));
			return;
		}
	}
	vec3 rgb = c.rgb / max(c.a, 1e-3);
	bool flat_ = u_mode == 0;
	if (!flat_ && u_nearer == 0.0 && a > 0.0) { // Map: the lowest edge gets darker and, where it is wide, blends into the ground
		float low = 1.0 - smoothstep(8.0, 24.0, aboveGround(v_pic / v_uvw.z)), rim = 0.0;
		if (low > 0.0) {
			for (int k = 1; k <= 6; k++) rim += 1.0 - opacity(t + vec2(0.0, float(k) * 1.2));
			rim *= low / 6.0;
			float wide = min(opacity(t - vec2(7.0, 0.0)), opacity(t + vec2(7.0, 0.0))), n = vnoise(t * 0.8) * 0.6 + vnoise(t * 0.27) * 0.4;
			a *= 1.0 - wide * max(smoothstep(n - 0.12, n + 0.12, rim * 0.95 - 0.08), 0.4 * rim);
			rgb *= 1.0 - 0.45 * rim;
		}
	}
	if (a < 0.004) discard;
	vec3 n = v_n;
	float relief = 0.0;
	// Relief from the image: rounded at the outline, brighter is higher
	vec2 g = vec2(0.0);
#ifdef MOBILE
	const int EVERY = 2;
#else
	const int EVERY = 1;
#endif
	for (int k = 0; k < 8; k += EVERY) {
		float an = float(k) * 0.7853982;
		vec2 o = vec2(cos(an), sin(an)) * float(EVERY);
		vec4 s = atlas(t + o * (1.6 / float(EVERY))), s2 = atlas(t + o * (4.0 / float(EVERY)));
		g += o * ((s.a * 0.35 + s2.a * 0.5) * (flat_ ? 0.0 : 1.0) + dot(s.rgb + rgb * (1.0 - s.a), vec3(0.3, 0.6, 0.1)) * 1.2);
	}
	g *= 0.5 * u_cardp.y;
	if ((v_fx & 128) != 0) g.x = -g.x;
	n = flat_ ? normalize(vec3(-g.x * 0.5, -g.y * 0.5, 1.0)) : normalize(normalize(n) + turn(vec3(-g.x, 0.0, g.y), -u_cam.w) * 0.9);
	vec3 e = vec3(0.0);
	if ((v_fx & 34) != 0) { // FX_GLOW and FX_LAMP, similar rule to glows() in atlas.cpp
		float hi = max(rgb.r, max(rgb.g, rgb.b)), lo = min(rgb.r, min(rgb.g, rgb.b));
		e = rgb * smoothstep(0.6, 0.85, hi) * smoothstep(0.25, 0.5, hi - lo) * 1.6 * u_cardp.w * ((v_fx & 2) != 0 ? 1.0 : u_cardp.x);
	}
	if ((v_fx & 16) != 0) e = rgb * (flat_ ? 0.35 : 0.08); // Path and range marks, painted background of a battlefield
	float d = step(0.5, a);
	o_color = vec4(rgb, a), o_albedo = vec4(rgb, d); // Of water, the albedo is the foam: soft edges must not change it
	o_normal = vec4(dirView(n), d);
	o_emit = vec4(e, a);
	o_depth = vec4(v_view.z - (flat_ ? 0.0 : 0.5), flat_ ? 1.0 : 3.0, 0.0, d), o_more = vec4(flat_ ? 0.0 : 10.0, 0.0, 0.0, d);
	o_motion = vec4(v_motion, 0.0, d);
}
#endif
)";

/// Reprojection: UV of a point in the last frame
inline constexpr const char * REPROJ = R"(
uniform vec4 u_cur;   // z: history valid, w: blend
uniform vec4 u_peye, u_pcam, u_eye2, u_cam2; // Last and current camera: position; sin, cos, focal length, yaw
uniform sampler2D u_motion; // Motion of the objects themselves
vec2 prevUV(vec2 uv, float z)
{
	vec3 p = viewPos(uv, z > 0.0 ? z : 20000.0);
	vec3 w = turn(u_eye2.xyz + turn(vec3(p.x, -p.y * u_cam2.x - p.z * u_cam2.y, p.y * u_cam2.y - p.z * u_cam2.x), -u_cam2.w) - u_peye.xyz, u_pcam.w);
	vec3 e = vec3(w.x, -w.y * u_pcam.x + w.z * u_pcam.y, -w.y * u_pcam.y - w.z * u_pcam.x);
	if (e.z <= 1.0) return vec2(-1.0);
	return e.xy / e.z * u_pcam.z / u_game.xy + 0.5 + texture(u_motion, uv).xy;
}
)";
}
