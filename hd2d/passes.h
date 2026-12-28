/*
 * passes.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

// GLSL sources of the full-screen passes. View space: x right, y up, z forward, in map pixels
#pragma once
namespace hd
{
// Shader sources
inline constexpr const char * FS_VS = R"(
out vec2 v_uv;
void main()
{
	vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
	v_uv = p;
	gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

/// Shared by the full-screen passes: conversion between screen UV with depth and view space
inline constexpr const char * COMMON = R"(
in vec2 v_uv;
uniform vec4 u_proj; // xy: principal point, zw: focal lengths (game px)
uniform vec4 u_game; // x, y: game size, z, w: target size
// Depth at p; if empty (a gap between surfaces), depth of a neighbour 2 texels away
float depthAt(sampler2D d, ivec2 p)
{
	float z = texelFetch(d, p, 0).r;
	for (int i = 0; i < 4 && z <= 0.0; i++) z = texelFetch(d, p + ivec2(i < 2 ? i * 4 - 2 : 0, i < 2 ? 0 : i * 4 - 10), 0).r;
	return z;
}
vec3 viewPos(vec2 uv, float z)
{
	vec2 g = vec2(uv.x * u_game.x, (1.0 - uv.y) * u_game.y) - 0.5;
	return vec3((g.x - u_proj.x) * z / u_proj.z, (u_proj.y - g.y) * z / u_proj.w, z);
}
vec2 toUV(vec3 p)
{
	vec2 g = vec2(u_proj.x + u_proj.z * p.x / p.z, u_proj.y - u_proj.w * p.y / p.z);
	return vec2((g.x + 0.5) / u_game.x, 1.0 - (g.y + 0.5) / u_game.y);
}
float ign(vec2 px) { return fract(52.9829189 * fract(dot(px, vec2(0.06711056, 0.00583715)))); }
vec3 turn(vec3 d, float a) { float c = cos(a), s = sin(a); return vec3(d.x * c + d.y * s, d.y * c - d.x * s, d.z); }
float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
)";

/// Scalable ambient obscurance (McGuire et al.) on view depth, half resolution
inline constexpr const char * AO_FS = R"(
uniform sampler2D u_depth;
uniform sampler2D u_normal;
uniform vec4 u_ao; // x: radius (map px), y: strength, z: frame noise
out vec4 o;
void main()
{
	float z = texture(u_depth, v_uv).r;
	if (z <= 0.0) { o = vec4(1.0); return; }
	vec3 p = viewPos(v_uv, z);
	vec3 n = texture(u_normal, v_uv).xyz;
	float r = u_ao.x;
	float r_uv = r * u_proj.z / z / u_game.x; // Radius in screen UV
	if (r_uv < 0.0015) { o = vec4(1.0); return; }
	float aspect = u_game.x / u_game.y * u_proj.w / u_proj.z;
	float a0 = ign(gl_FragCoord.xy + u_ao.z * 5.588238) * 6.2831853;
	float sum = 0.0;
	const int N = 12;
	for (int i = 0; i < N; i++) {
		float t = (float(i) + 0.5) / float(N);
		float a = a0 + float(i) * 2.3999632; // Golden angle spiral
		vec2 uv = v_uv + vec2(cos(a), sin(a) * aspect) * r_uv * t;
		float zs = texture(u_depth, uv).r;
		if (zs <= 0.0) continue;
		// In units of the radius
		vec3 v = (viewPos(uv, zs) - p) / r;
		float vv = dot(v, v);
		float vn = dot(v, n);
		float f = max(1.0 - vv, 0.0);
		sum += f * f * f * max((vn - 0.03) / (vv + 0.05), 0.0);
	}
	float ao = max(0.0, 1.0 - sum * 2.5 / float(N) * u_ao.y);
	o = vec4(ao);
}
)";

/// Depth-aware blur, one direction per pass
inline constexpr const char * BLUR_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_depth;
uniform vec2 u_dir; // Texel step
out vec4 o;
void main()
{
	float z = texture(u_depth, v_uv).r;
	vec4 sum = vec4(0.0);
	float wsum = 0.0;
	for (int i = -4; i <= 4; i++) {
		vec2 uv = v_uv + u_dir * float(i);
		float zs = texture(u_depth, uv).r;
		float w = exp(-float(i * i) / 8.0) * exp(-abs(zs - z) / max(z * 0.02, 1.0));
		sum += texture(u_src, uv) * w;
		wsum += w;
	}
	o = sum / max(wsum, 1e-5);
}
)";

/// Lighting of the original graphics: sun shadows and relief, ambient occlusion, point lights, water, haze, unexplored areas
inline constexpr const char * LIGHT_FS = R"(
uniform sampler2D u_color;
uniform sampler2D u_albedo;
uniform sampler2D u_normal;
uniform sampler2D u_depth;
uniform sampler2D u_aotex;
uniform sampler2DShadow u_shadow;
uniform mat4 u_lmat;
uniform vec4 u_sun;     // xyz: direction toward the sun (view), w: strength
uniform vec4 u_rays;    // Direction toward the sun from p for shadows: xyz + w * p
uniform vec4 u_shadowp; // x: strength, y: softness (shadow texels), z, w: fade start and end (view depth)
uniform vec4 u_light;   // x: AO strength, y: point light strength, z: frame noise
uniform sampler2D u_more; // Ground: relief + 4 * gloss; standing sprites: shadow lookup offset toward the sun (map px)
uniform vec4 u_haze;    // x: strength, y: start depth, z: 1 / depth range, w: mist
uniform vec3 u_hazecol;
uniform int u_nlights;
uniform vec4 u_lpos[48]; // xyz: view position, w: radius
uniform vec4 u_lcol[48]; // rgb
uniform float u_smap;    // 1: the shadow map is valid
uniform vec4 u_water;    // x: water lighting on, y: sun glints, z: light through wave crests, w: reflection strength
uniform sampler2D u_mirror; // Mirrored sprites (CARD_VS, u_mode 6)
uniform vec3 u_up;       // World up, view space
uniform vec3 u_skyh, u_skyz; // Sky colour of the level: horizon, zenith
uniform vec3 u_tint;     // Water colour
uniform sampler2D u_fog;   // Output of FOG_FS
uniform sampler2D u_noise; // 256 x 256, tileable
uniform vec4 u_cloud;      // x: smoke height (-1: no smoke, unexplored is black, -2: stars), y: brightness, z: time, w: height of one sprite pixel
uniform vec4 u_stars;      // x: density, y: brightness, z: twinkling, w: movement
uniform vec4 u_eye;        // xyz: camera position (world), w: yaw
uniform vec4 u_sky0, u_sky1; // Sky colour overhead and at the horizon. u_sky0.w: 0 map, 1 battle; u_sky1.w: 1 underground
uniform vec4 u_sunw;
uniform vec4 u_pitch;      // x, y: sin, cos of the pitch, z, w: map size (tiles)
uniform vec3 u_ambient;    // 1 at noon under the open sky
uniform vec3 u_sunc;       // Sun colour
uniform vec4 u_day;        // x: sun, y: sky, z: both (1, 1, 1 by day), w: share of the sun
uniform sampler2D u_emit;  // Emission
uniform sampler2D u_smoke; // Output of SMOKE_FS
uniform vec3 u_part;       // xy: offset of its pixels in this frame (-0.5..0.5 pixels), z: its pixel size, 0: no smoke
out vec4 o;
const vec2 POISSON[12] = vec2[](vec2(-0.326, -0.406), vec2(-0.840, -0.074), vec2(-0.696, 0.457), vec2(-0.203, 0.621),
	vec2(0.962, -0.195), vec2(0.473, -0.480), vec2(0.519, 0.767), vec2(0.185, -0.893), vec2(0.507, 0.064),
	vec2(0.896, 0.412), vec2(-0.322, -0.933), vec2(-0.792, -0.598));
float sunShadow(vec3 p, vec3 n, float tag, float z)
{
	if (u_smap < 0.5) return 1.0;
	// Normal offset against shadow acne. Standing sprites are also offset toward the sun so they do not shadow themselves
	float texel = 1.0 / float(textureSize(u_shadow, 0).x);
	vec3 q = p + n * (z * 0.0025) + (tag > 1.5 && tag < 3.5 ? normalize(u_rays.xyz + u_rays.w * p) * texture(u_more, v_uv).r : vec3(0.0));
	vec4 lc = u_lmat * vec4(q, 1.0);
	lc /= lc.w;
	vec3 s = vec3(lc.xy * 0.5 + 0.5, lc.z);
	if (any(lessThan(s.xy, vec2(0.0))) || any(greaterThan(s.xy, vec2(1.0))) || s.z > 1.0) return 1.0;
	float a = ign(gl_FragCoord.xy + u_light.z * 7.0) * 6.2831853;
	mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));
	float lit = 0.0;
#ifdef MOBILE
	const int N = 4;
#else
	const int N = 12;
#endif
	for (int i = 0; i < N; i++)
		lit += texture(u_shadow, vec3(s.xy + rot * POISSON[i * 12 / N] * u_shadowp.y * texel, s.z - texel * 0.5));
	lit /= float(N);
	return mix(lit, 1.0, smoothstep(u_shadowp.z, u_shadowp.w, z));
}
vec2 fogAt(vec2 p) { return textureLod(u_fog, (p / 32.0 + 2.0) / (u_pitch.zw + 4.0), 0.0).rg; }
float cloudNoise(vec2 p, float t) { return textureLod(u_noise, p / 1700.0 + t * vec2(0.0016, 0.0007), 0.0).r * 0.7 + textureLod(u_noise, p / 610.0 - t * vec2(0.0024, -0.0019), 0.0).g * 0.3; }
vec3 skyAt(vec3 d)
{
	vec3 c = mix(u_sky1.rgb, u_sky0.rgb, sqrt(clamp(d.z * 1.8, 0.0, 1.0)));
	if (u_sky1.w > 0.5) return c * mix(0.5, 0.12, clamp(d.z * 3.0, 0.0, 1.0));
	vec2 q = d.xy / (max(d.z, 0.0) + 0.16), t = vec2(u_cloud.z * 0.0011, u_cloud.z * 0.0004);
	float n = texture(u_noise, q * 0.11 + t).r * 0.6 + texture(u_noise, q * 0.27 + t * 2.1).g * 0.28 + texture(u_noise, q * 0.71 + t * 3.0).r * 0.12;
	float m = texture(u_noise, (q + u_sunw.xy * 0.35) * 0.11 + t).r, k = smoothstep(0.44, 0.74, n) * smoothstep(0.0, 0.05, d.z);
	vec3 white = mix(vec3(0.60, 0.65, 0.74), vec3(1.02, 1.0, 0.96) * u_sunc, clamp(0.75 + (n - m) * 2.2, 0.0, 1.0));
	c = mix(c, white, k * 0.78);
	float mu = max(dot(d, u_sunw.xyz), 0.0);
	return c + u_sunc * (0.28 * pow(mu, 8.0) + 0.9 * pow(mu, 300.0)) * min(u_sun.w, 1.0);
}
float cloud(vec2 p) // Smoke density at p (0..1)
{
	float f = fogAt(p).r;
	return f < 0.12 ? 0.0 : smoothstep(0.40, 0.72, f + (cloudNoise(p, u_cloud.x < 0.0 ? 0.0 : u_cloud.z) - 0.5) * 0.45);
}
float starHash(vec2 p) { vec3 q = fract(p.xyx * vec3(0.1031, 0.1030, 0.0973)); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
// Stars over unexplored land: a layer of small and one of large stars on the ground plane, at most one star per grid cell
vec3 starField(vec2 p)
{
	vec3 c = vec3(0.004, 0.007, 0.026);
	for (int k = 0; k < 2; k++) {
		float size = k == 0 ? 6.0 : 17.0;
		vec2 q = p / size, cell = floor(q);
		float h = starHash(cell), phase = 6.2831853 * starHash(cell + 83.0);
		// A whole number of cycles per hour, because the clock restarts every hour
		float t = u_cloud.z * (6.2831853 / 3600.0) * floor(480.0 + 860.0 * starHash(cell + 53.0));
		float glow = 1.0 + u_stars.z * (0.38 * sin(t + phase) + 0.17 * sin(2.0 * t + 3.0 * phase));
		vec2 d = (fract(q) - 0.15 - 0.7 * vec2(starHash(cell + 7.0), starHash(cell - 31.0))) * size;
		d -= 0.21 * u_stars.w * vec2(sin(t + phase), cos(t + phase * 2.0));
		float r = dot(d, d);
		c += mix(vec3(0.31, 0.52, 1.0), vec3(1.0, 0.92, 0.8), starHash(cell + 19.0)) * step(1.0 - u_stars.x, starHash(cell + 117.0)) * u_stars.y * glow * pow(h, 4.0)
			 * (k == 0 ? 1.1 * exp(-2.2 * r) : 3.1 * exp(-1.15 * r) + 0.14 * exp(-0.15 * r));
	}
	return c;
}
void main()
{
	vec4 base = texture(u_color, v_uv);
	vec2 dz = texture(u_depth, v_uv).rg;
	base.rgb *= u_ambient;
	float z = dz.r;
	bool nothing = z <= 0.0;
	if (nothing) z = 9000.0;
	vec3 p = viewPos(v_uv, z);
	vec3 n = normalize(texture(u_normal, v_uv).xyz);
	vec3 alb = texture(u_albedo, v_uv).rgb;
	float ao = mix(1.0, texture(u_aotex, v_uv).r, u_light.x);
	vec3 c;
	float lit, ndl;
	vec3 add = vec3(0.0);
	// Point lights, with wrapped diffuse so that standing sprites, which face the camera, are lit too
	for (int i = 0; i < u_nlights; i++) {
		vec3 l = u_lpos[i].xyz - p;
		float d = length(l);
		float r = u_lpos[i].w;
		if (d >= r) continue;
		float x = d / r;
		float att = (1.0 - x * x) * (1.0 - x * x) / (1.0 + 16.0 * x * x);
		float wrap = dot(n, l / max(d, 1e-3));
		wrap = u_sky0.w > 0.5 && dz.g > 1.5 && dz.g < 3.5 ? 0.62 + 0.38 * wrap : clamp(wrap * 0.7 + 0.3, 0.0, 1.0);
		add += u_lcol[i].rgb * att * wrap;
	}
	if (u_water.x > 0.5 && abs(dz.g - 4.0) < 0.5) {
		// Water. The base colour is the light coming from below: the absorbed bed colour and the water's own
		lit = sunShadow(p, n, dz.g, z);
		lit = mix(1.0, lit, u_shadowp.x);
		vec3 V = -normalize(p), N = n, L = u_sun.xyz;
		float ndv = dot(N, V);
		if (ndv < 0.03) N = normalize(N + V * (0.03 - ndv)), ndv = 0.03;
		ndl = dot(N, L);
		// Sky reflection along the reflected direction
		vec3 R = reflect(-V, N);
		float el = dot(R, u_up);
		vec3 refl = el > 0.0 ? mix(u_skyh, u_skyz, sqrt(clamp(el, 0.0, 1.0))) : u_skyh * 0.75;
		float F = 0.02 + 0.98 * pow(1.0 - ndv, 5.0);
		// Sun glints (GGX, low roughness)
		vec3 H = normalize(V + L);
		float ndh = max(dot(N, H), 0.0), a2 = 0.0049 + 0.5 * alb.b * alb.b; // alb.b^2 / 2 = 2 * slope variance not resolved by the normals
		float dd = ndh * ndh * (a2 - 1.0) + 1.0;
		float Fh = 0.02 + 0.98 * pow(1.0 - max(dot(H, V), 0.0), 5.0);
		float spec = a2 / (3.14159 * dd * dd) * Fh / (4.0 * max(ndv, 0.1)) * step(0.0, ndl);
		vec3 sunc = u_sunc * u_sun.w;
		float high = max(dot(u_up, L), 0.0);
		vec3 body = base.rgb * u_day.z * mix(0.55, 1.0, lit) * (0.8 + 0.3 * u_sun.w * high);
		// Light through wave crests, strongest looking toward the sun
		float sss = alb.g * (0.3 + 2.0 * pow(max(dot(-V, L), 0.0), 4.0)) * lit * u_sun.w * u_water.z;
		vec3 hue = u_tint / max(max(u_tint.r, max(u_tint.g, u_tint.b)), 1e-3); // Water colour normalised to hue
		body += hue * sss * 0.25;
		body += base.rgb * add * u_light.y * 1.6;
		if (u_water.w > 0.0) {
			vec2 way = (n - u_up).xy * vec2(9.0, 15.0) * u_proj.z / z / u_game.xy;
			vec4 m = texture(u_mirror, v_uv + way) * 0.5 + texture(u_mirror, v_uv + way * 1.7 + vec2(0.0, 1.5 / u_game.y)) * 0.25 + texture(u_mirror, v_uv + way * 0.4 - vec2(0.0, 1.5 / u_game.y)) * 0.25;
			m *= clamp(0.72 * u_water.w, 0.0, 1.0);
			// Colour above alpha is added as glow
			vec3 own = min(m.rgb, vec3(m.a));
			body = body * (1.0 - m.a) + own * vec3(0.92, 0.98, 1.06) * (u_ambient * u_day.z * mix(0.8, 1.0, lit) + add * u_light.y * 2.0) + (m.rgb - own) * 0.45;
		}
		c = mix(body, refl, F) + sunc * spec * lit * u_water.y;
		// Foam: white, lit as a rough surface
		vec3 fc = vec3(0.92, 0.95, 0.97) * u_day.z * (0.5 + 0.5 * lit * clamp(ndl * 0.6 + 0.4, 0.0, 1.0)) * (0.75 + 0.3 * u_sun.w);
		c = mix(c, fc, clamp(alb.r, 0.0, 1.0));
	} else {

	// Sun: shadows only on surfaces facing it; surfaces are brighter toward the sun and darker away from it
	ndl = dot(n, u_sun.xyz);
	lit = sunShadow(p, n, dz.g, z);
	float shade = u_day.z - u_day.x * u_shadowp.x * (1.0 - lit) * smoothstep(-0.05, 0.25, ndl);
	shade *= 1.0 + 0.18 * (clamp(ndl, -1.0, 1.0) - 0.45);
	// Relief: bumps facing the sun are brighter, facing away darker, flat ground unchanged. About a third of the
	// effect remains in shadow, where the sky still lights them
	// u_more of the ground: relief + 4 * gloss level (0..63)
	float rb = dz.g < 1.5 ? texture(u_more, v_uv).r : 0.0, gloss = floor((rb + 2.0) / 4.0);
	rb -= 4.0 * gloss, gloss /= 63.0;
	shade *= clamp(1.0 + 3.0 * rb * mix(0.35, 1.0, lit), 0.25, 2.5);
	// Sun strength up to 1 blends in the shading; above 1 it brightens lit surfaces by their angle to the sun
	// Strength 3 doubles the brightness in full sun
	float s1 = min(u_sun.w, 1.0), s2 = max(u_sun.w - 1.0, 0.0) * 0.5;
	float direct = lit * smoothstep(0.0, 0.3, ndl) * (0.35 + 0.65 * clamp(ndl, 0.0, 1.0));
	c = base.rgb * mix(u_day.z, shade, s1) * (1.0 + s2 * direct * u_sunc) * ao;
	// Glossy ground (wet sand, snow): sun highlight (GGX, rougher with lower gloss)
	if (gloss > 0.0) {
		vec3 V = -normalize(p), H = normalize(V + u_sun.xyz);
		float ndh = max(dot(n, H), 0.0), a2 = mix(0.09, 0.0025, gloss), dd = ndh * ndh * (a2 - 1.0) + 1.0;
		float F = 0.02 + 0.98 * pow(1.0 - max(dot(H, V), 0.0), 5.0);
		float spec = min(a2 / (3.14159 * dd * dd) * F / (4.0 * max(dot(n, V), 0.1)), 40.0) * step(0.0, ndl);
		c += u_sunc * u_sun.w * spec * lit * gloss;
	}

	c += alb * add * u_light.y * ao;
	// Emissive surfaces do not darken at night
	vec3 self = texture(u_emit, v_uv).rgb;
	c += alb * clamp(max(self.r, max(self.g, self.b)) * 1.2, 0.0, 1.0) * (1.0 - min(u_day.z, 1.0));
	}

	// Distance haze toward u_hazecol
	float h = 1.0 - exp(-max(z - u_haze.y, 0.0) * u_haze.z);
	c = mix(c, u_hazecol * u_day.z, clamp(h * u_haze.x, 0.0, 0.85));

	// Unexplored areas, matching the original graphics, where a point at height Z is drawn Z farther north
	vec3 rel = turn(vec3(p.x, -p.y * u_pitch.x - p.z * u_pitch.y, p.y * u_pitch.y - p.z * u_pitch.x), -u_eye.w), wp = u_eye.xyz + rel;
	if (nothing) wp = u_eye.xyz + rel * (u_eye.z / max(-rel.z, 1.0)), c = vec3(0.0);
	vec2 flat_ = vec2(wp.x, wp.y - (dz.g > 1.5 && dz.g < 3.5 ? max(wp.z, 0.0) / u_cloud.w : 0.0));
	// Without smoke the minimum is used, so that no black shapes cover explored land
	float hidden = nothing ? 1.0 : u_cloud.x < 0.0 ? min(cloud(flat_), cloud(u_eye.xy + rel.xy * (u_eye.z / max(-rel.z, 1.0)))) : max(cloud(flat_), cloud(wp.xy));
	if (u_sky0.w > 0.5) {
		hidden = 0.0;
		if (nothing) c = skyAt(normalize(rel)) * u_day.z;
		// Ground mist, desaturated: orange mist looks like sand
		else if (u_haze.w > 0.0) {
			vec3 d = normalize(rel);
			float way = max(38.0 - wp.z, 0.0) / max(-d.z, 0.15), k = cloudNoise((wp.xy - d.xy * way * 0.5) * 5.0 + vec2(u_cloud.z * 26.0, 0.0), u_cloud.z);
			c = mix(c, mix(vec3(dot(u_hazecol, vec3(0.3, 0.6, 0.1))), u_hazecol, 0.35) * u_day.z * 1.15, clamp((1.0 - exp(-way * 0.016 * u_haze.w)) * smoothstep(0.30, 0.72, k) * 1.25, 0.0, 0.8));
		}
	}
	if (u_cloud.x < -1.5 && hidden > 0.0) c = mix(c, starField(u_eye.xy + rel.xy * (u_eye.z / max(-rel.z, 1.0))), hidden);
	else c = mix(c, u_cloud.x < 0.0 ? vec3(0.0) : mix(vec3(0.045, 0.056, 0.088), vec3(0.150, 0.162, 0.205), smoothstep(6.0, 40.0, wp.z)) * u_cloud.y * u_day.z, hidden);
	if (u_part.z > 0.0) {
		vec4 smoke = vec4(0.0); // Depth-aware upsampling of the smoke
		vec2 hp = gl_FragCoord.xy / u_part.z - 0.5 - u_part.xy, hf = fract(hp);
		float hw = 0.0, zs = depthAt(u_depth, ivec2(gl_FragCoord.xy));
		for (int i = 0; i < 4; i++) {
			ivec2 k = ivec2(i & 1, i >> 1), q = clamp(ivec2(floor(hp)) + k, ivec2(0), textureSize(u_smoke, 0) - 1);
			float zn = texelFetch(u_depth, ivec2((vec2(q) + 0.5 + u_part.xy) * u_part.z), 0).r;
			float w = (k.x == 0 ? 1.0 - hf.x : hf.x) * (k.y == 0 ? 1.0 - hf.y : hf.y) * (0.002 + (1.0 - smoothstep(12.0, 48.0, abs(zn - zs)))) + 1e-5;
			smoke += texelFetch(u_smoke, q, 0) * w, hw += w;
		}
		smoke /= hw;
		c = c * smoke.a + smoke.rgb;
		hidden = max(hidden, 1.0 - smoke.a);
	}

	if (nothing && u_sky0.w > 0.5) hidden = max(hidden, 0.75);
	o = vec4(c, 1.0 - hidden); // a: bloom mask
}
)";

/// r: unexplored, g: the same, widely blurred. Cubic B-spline interpolation between tiles, 4 x 4 texels per tile
/// and a margin of 2 tiles. Drawn when the explored area changes, because the smoke samples it at every step
inline constexpr const char * FOG_FS = R"(
uniform sampler2D u_fog; // One texel per tile, 1 outside the map
out vec2 o;
void main()
{
	vec2 sz = vec2(textureSize(u_fog, 0)), t = gl_FragCoord.xy / 4.0 - 2.0, i = floor(t - 0.5) + 0.5, f = t - i;
	vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
	vec2 w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3, g0 = w0 + w1, g1 = w2 + w3;
	vec2 a = (i - 1.0 + w1 / g0) / sz, b = (i + 1.0 + w3 / g1) / sz;
	o = (textureLod(u_fog, a, 0.0).rg * g0.x + textureLod(u_fog, vec2(b.x, a.y), 0.0).rg * g1.x) * g0.y + (textureLod(u_fog, vec2(a.x, b.y), 0.0).rg * g0.x + textureLod(u_fog, b, 0.0).rg * g1.x) * g1.y;
}
)";

/// Smoke over unexplored areas and volcano clouds, ray marched in a volume at a lower resolution.
/// Lit by the sun and by point lights. Output rgb: in-scattered light, a: transmittance
inline constexpr const char * SMOKE_FS = R"(
uniform sampler2D u_depth, u_fog, u_noise;
uniform sampler3D u_vol;   // 64^3, tileable; r: billows, g: finer billows
uniform vec4 u_cloud;      // x: height (< 0: none), y: brightness, z: time scaled by cloud speed, w: frame noise
uniform vec4 u_eye, u_pitch; // u_eye: camera position, yaw; u_pitch: sin, cos, map size (tiles)
uniform vec4 u_sunw;       // xyz: toward the sun (world), w: strength
uniform vec3 u_sunc, u_ambient;
uniform float u_all;       // Day: 1, night: 0
uniform float u_flat;      // Height that the original graphics draw as one pixel north
uniform float u_time;      // Clock of the light pass
uniform vec3 u_part;       // xy: offset of the pixels in this frame (-0.5..0.5 pixels), z: pixel size
uniform int u_nlights;
uniform vec4 u_lpos[48], u_lcol[48];
out vec4 o;
vec2 fogAt(vec2 p) { return textureLod(u_fog, (p / 32.0 + 2.0) / (u_pitch.zw + 4.0), 0.0).rg; }
// Same as in LIGHT_FS
float cloudNoise_(vec2 p) { return textureLod(u_noise, p / 1700.0 + u_time * vec2(0.0016, 0.0007), 0.0).r * 0.7 + textureLod(u_noise, p / 610.0 - u_time * vec2(0.0024, -0.0019), 0.0).g * 0.3; }
// Density at w, a point moved along with the wind (z: height above the ground). top: height of the smoke there
float body(vec3 w, vec2 f, out float top)
{
	float n = textureLod(u_vol, vec3(w.xy / 460.0, w.z / 330.0 - u_cloud.z * 0.021), 0.0).r;
	top = 8.0 + u_cloud.x * 1.75 * smoothstep(0.05, 0.95, f.g) * (0.18 + 1.05 * n);
	return w.z > top ? 0.0 : smoothstep(0.30, 0.72, f.r + (n - 0.5) * 0.7) * (1.0 - smoothstep(top * 0.45, top, w.z));
}

// Volcano clouds: puffs that leave the crater, rise, slow down and grow, with noise billows moving with them
uniform int u_nvents;
uniform vec4 u_vent[16], u_vsize[16]; // u_vent: crater position, seed; u_vsize: height, bottom radius, top radius, density
uniform vec4 u_puff;                  // x: puff amount, y: time, z: wind, w: crater glow
vec2 axis(int i, float h)
{
	vec4 s = u_vsize[i];
	float t = u_puff.y * 0.4, k = u_vent[i].w;
	return vec2(0.30, 0.13) * u_puff.z * s.x * h * h + vec2(sin(t * 0.9 - h * 4.0 + k), cos(t * 0.7 - h * 3.1 + k * 1.7)) * s.z * 0.28 * h;
}
const float PUFFS = 7.0; // Puffs along the height of a cloud
float g_fold;            // 1: on top of a billow, 0: between billows
float ventAt(vec3 q, int i, bool fine)
{
	vec4 s = u_vsize[i];
	vec3 p = q - u_vent[i].xyz;
	float h = p.z / s.x;
	if (h < -0.02 || h > 1.25) return 0.0;
	float hc = max(h, 0.0), R = mix(s.y, s.z, pow(hc, 0.62)), k = u_vent[i].w;
	vec2 d = p.xy - axis(i, hc);
	if (dot(d, d) > R * R * 3.2) return 0.0;
	float t = u_puff.y * 0.36 + k * 7.0, u = pow(hc, 0.72) * PUFFS - t, c0 = floor(u), f = -1.0; // u: height coordinate that rises with the smoke
	for (int j = -1; j <= 1; j++) {
		float id = c0 + float(j), a = id * 2.4 + k, n = fract(sin(id * 12.9898 + k) * 43758.5453), hb = pow(max(id + 0.5 + t, 0.0) / PUFFS, 1.0 / 0.72), rb = mix(s.y, s.z, pow(hb, 0.62));
		vec3 b = vec3(axis(i, hb), hb * s.x), side = vec3(cos(a), sin(a), 0.0);
		f = max(f, 1.0 - length(p - b - side * rb * 0.42) / (rb * (0.72 + 0.25 * n)));
		f = max(f, 1.0 - length(p - b + side * rb * (0.42 + 0.2 * n) - vec3(0.0, 0.0, rb * 0.60)) / (rb * (0.84 - 0.25 * n)));
	}
	// Without puffs the shape is a column
	f = mix(1.0 - length(d) / (R * 0.95), f, min(u_puff.x * 1.5, 1.0));
	vec3 w = vec3(d / R * 0.20, u * 0.17) + k;
	float b0 = textureLod(u_vol, w, 0.0).r;
	float rough = 0.35 + 0.65 * u_puff.x;
	f += (b0 - 0.50) * 1.25 * rough;
	if (f <= 0.0) return 0.0;
	if (fine) {
		float b1 = textureLod(u_vol, w * 1.9 + 0.31, 0.0).g;
		f -= ((1.0 - b1) * 0.30 + (1.0 - textureLod(u_vol, w.yxz * 4.3, 0.0).g) * 0.16) * rough;
		g_fold = mix(1.0, smoothstep(0.15, 0.75, b0 * 0.6 + b1 * 0.4), min(u_puff.x, 1.0));
	}
	return smoothstep(0.0, 0.16, f) * (1.0 - smoothstep(0.45, 1.22, h)) * smoothstep(-0.02, 0.03, h) * s.w;
}
vec2 box(vec3 e, vec3 inv, int i) // Entry and exit distances of a ray through the bounding box of cloud i
{
	vec4 s = u_vsize[i];
	vec2 w = vec2(0.30, 0.13) * u_puff.z * s.x * 1.5;
	vec3 a = (u_vent[i].xyz - vec3(s.zz * 2.1, 2.0) - e) * inv, b = (u_vent[i].xyz + vec3(s.zz * 2.1 + w, s.x * 1.25) - e) * inv, lo = min(a, b), hi = max(a, b);
	return vec2(max(max(lo.x, lo.y), max(lo.z, 0.0)), min(hi.x, min(hi.y, hi.z)));
}
void vents(vec3 dir, bool ground)
{
	// Cloud shadows on the ground
	if (ground) {
		vec3 g = u_eye.xyz + dir + vec3(0.0, 0.0, 1.0);
		float od = 0.0;
		for (int i = 0; i < u_nvents; i++) {
			vec2 c = box(g, 1.0 / u_sunw.xyz, i);
			if (c.y > c.x) for (int k = 0; k < 7; k++) od += ventAt(g + u_sunw.xyz * mix(c.x, c.y, (float(k) + 0.5) / 7.0), i, false) * (c.y - c.x) / 7.0;
		}
		o *= 1.0 - 0.5 * (1.0 - exp(-od * 0.035)) * min(u_sunw.w, 1.0);
	}
	float far_ = length(dir), T = 1.0, j = ign(gl_FragCoord.xy + u_cloud.w * 5.588238 + 17.0);
	vec3 n = dir / far_, S = vec3(0.0);
	float mu = max(dot(n, u_sunw.xyz), 0.0), phase = 0.85 + 0.9 * mu * mu * mu * mu;
	if (!ground) far_ = 1e6;
	// Clouds are sorted nearest first
	for (int i = 0; i < u_nvents && T > 0.02; i++) {
		vec2 c = box(u_eye.xyz, 1.0 / n, i);
		c.y = min(c.y, far_);
		if (c.y <= c.x) continue;
		vec4 s = u_vsize[i];
		const int N = 52;
		float st = (c.y - c.x) / float(N);
		for (int k = 0; k < N && T > 0.02; k++) {
			vec3 q = u_eye.xyz + n * (c.x + (float(k) + j) * st);
			float d = ventAt(q, i, true);
			if (d < 0.004) continue;
			float h = clamp((q.z - u_vent[i].z) / s.x, 0.0, 1.0), R = mix(s.y, s.z, pow(h, 0.62));
			float od = (ventAt(q + u_sunw.xyz * R * 0.16, i, false) * 0.24 + ventAt(q + u_sunw.xyz * R * 0.45, i, false) * 0.36 + ventAt(q + u_sunw.xyz * R * 0.95, i, false) * 0.6 + ventAt(q + u_sunw.xyz * R * 1.7, i, false) * 0.9) * R;
			float fold = g_fold, lit = (0.82 * exp(-od * 0.080) + 0.18 * exp(-od * 0.02)) * (0.55 + 0.45 * fold), up = (0.5 + 0.5 * clamp((q.z - u_vent[i].z) / (R * 2.0), 0.0, 1.0)) * (0.45 + 0.75 * fold);
			vec3 ash = mix(vec3(0.44, 0.40, 0.39), vec3(0.74, 0.73, 0.74), smoothstep(0.02, 0.55, h));
			vec3 col = ash * (mix(u_ambient, vec3(0.86), 0.5) * vec3(0.25, 0.27, 0.31) * up + mix(u_sunc, vec3(0.88), 0.4) * 1.30 * lit * phase * min(u_sunw.w, 1.4)) * u_all;
			// Crater fire lighting the cloud from inside
			float r = length(q - u_vent[i].xyz) / s.y;
			col += vec3(1.9, 0.46, 0.09) * u_puff.w * (0.8 + 0.2 * sin(u_puff.y * 9.0 + u_vent[i].w)) * (0.22 + 2.4 * (1.0 - fold) * (1.0 - fold)) * (exp(-r * 1.25) * 2.4 + 0.12 * exp(-r * 0.42));
			float a = 1.0 - exp(-d * st * 6.5 / max(R, 3.0));
			S += T * a * col, T *= 1.0 - a;
		}
	}
	T = smoothstep(0.02, 1.0, T);
	o = vec4(S + T * o.rgb, o.a * T);
}
void fog(float z, vec3 dir)
{
	float high = u_cloud.x * 1.75 * 1.2 + 8.0;
	if (dir.z > -1.0) return;
	float t0 = clamp((high - u_eye.z) / dir.z, 0.0, 1.0), t1 = z > 0.0 ? 1.0 : 1e9;
	float low = (-6.0 - u_eye.z) / dir.z;
	// Pixels hidden by the light pass are filled with smoke down to the bottom: no seam at the map edge,
	// no black treetops or mountains
	if (z > 0.0 && t1 < low) {
		vec3 g = u_eye.xyz + dir;
		vec2 dz = texelFetch(u_depth, ivec2((gl_FragCoord.xy + u_part.xy) * u_part.z), 0).rg;
		vec2 flat_ = vec2(g.x, g.y - (dz.g > 1.5 && dz.g < 3.5 ? max(g.z, 0.0) / u_flat : 0.0));
		t1 = dz.r <= 0.0 ? low : mix(t1, low, smoothstep(0.40, 0.72, max(fogAt(flat_).r, fogAt(g.xy).r) + (cloudNoise_(flat_) - 0.5) * 0.45));
	}
	t1 = min(t1, low);
	if (t1 <= t0) return;
	vec3 a = u_eye.xyz + dir * t0, b = u_eye.xyz + dir * t1;
	float near_ = 0.0;
	for (int i = 0; i < 4; i++) near_ += fogAt(mix(a.xy, b.xy, float(i) / 3.0)).g;
	if (near_ < 0.03) return;
	const int N = 30;
	float len = distance(a, b), st = max(len / 24.0, 5.0), s = st * ign(gl_FragCoord.xy + u_cloud.w * 5.588238), T = 1.0, t = u_cloud.z, lit = 0.0;
	vec3 n = dir / length(dir), S = vec3(0.0), mid = vec3(0.0);
	float mw = 0.0, phase = 0.75 + 0.9 * pow(max(dot(n, u_sunw.xyz), 0.0), 4.0);
	// The layers lean to and fro in the wind, so the smoke rolls over. The offset between them has to stay bounded:
	// if it grows with time, the smoke is stretched to streaks
	const vec2 WIND = vec2(11.0, 5.0);
	vec2 lean = WIND * 0.011 * (4.0 * sin(t * 0.11) + 2.5 * sin(t * 0.047));
	vec3 sun = vec3(u_sunw.xy + lean * u_sunw.z, u_sunw.z);
	for (int i = 0; i < N && s < len && T > 0.02; i++) {
		vec3 q = a + n * s;
		vec2 f = fogAt(q.xy);
		if (f.g < 0.03) { s += st * 2.0; continue; }
		vec2 sw = textureLod(u_noise, q.xy / 1500.0 + t * vec2(0.0021, -0.0013), 0.0).rg - 0.5; // Slow eddies
		vec3 w = vec3(q.xy + sw * 210.0 + WIND * t * 1.1 + lean * q.z, q.z);
		float top, d = body(w, f, top);
		if (d <= 0.0) { s += max(st, (q.z - top) * 0.5 / -n.z); continue; } // Skip the air above the smoke
		// Erode the edges with finer noise. Behind enough smoke, its average is sufficient
		float e = textureLod(u_vol, vec3((w.xy + sw.yx * 60.0) / 150.0 - t * vec2(0.018, 0.0), q.z / 120.0 - t * 0.055), 0.0).g;
		float g = T > 0.35 ? textureLod(u_vol, vec3((w.yx + sw * 90.0) / 61.0, q.z / 55.0 - t * 0.09), 0.0).g : 0.45;
		d = max(d - (e * 0.65 + g * 0.35) * 0.62 * (1.25 - d), 0.0) * 1.5;
		if (d >= 0.004) {
			if (T > 0.3 || lit == 0.0) { float x; lit = exp(-(body(w + sun * 14.0, f, x) * 30.0 + body(w + sun * 50.0, f, x) * 50.0) * 0.034); }
			float up = clamp(q.z / max(u_cloud.x * 1.25, 1.0), 0.0, 1.0), k = 1.0 - exp(-d * st * 0.075);
			vec3 c = mix(vec3(0.030, 0.040, 0.068), vec3(0.175, 0.205, 0.270), up * up * 0.75 + 0.25 * up) + u_sunc * 0.46 * lit * (1.0 - 0.55 * exp(-d * 5.0)) * phase * (0.18 + 0.82 * up) * min(u_sunw.w, 1.2);
			S += T * k * c, mid += T * k * q, mw += T * k, T *= 1.0 - k;
			st *= 1.1;
		}
		s += st;
	}
	S *= u_cloud.y * mix(u_ambient, vec3(1.0), 0.25) * u_all;
	if (mw > 0.01) { // Point lights
		mid /= mw;
		vec3 r = turn(mid - u_eye.xyz, u_eye.w), v = vec3(r.x, -r.y * u_pitch.x + r.z * u_pitch.y, -r.y * u_pitch.y - r.z * u_pitch.x);
		for (int i = 0; i < u_nlights; i++) {
			float x = distance(u_lpos[i].xyz, v) / (u_lpos[i].w * 1.25);
			if (x < 1.0) S += u_lcol[i].rgb * (1.0 - x * x) * (1.0 - x * x) / (1.0 + 10.0 * x * x) * 0.16 * mw;
		}
	}
	T = smoothstep(0.015, 1.0, T);
	o = vec4(S, T);
}
void main()
{
	o = vec4(0.0, 0.0, 0.0, 1.0);
	float z = depthAt(u_depth, ivec2((gl_FragCoord.xy + u_part.xy) * u_part.z));
	vec3 p = viewPos(v_uv + u_part.xy / u_game.zw, z > 0.0 ? z : 9000.0);
	vec3 dir = turn(vec3(p.x, -p.y * u_pitch.x - p.z * u_pitch.y, p.y * u_pitch.y - p.z * u_pitch.x), -u_eye.w);
	if (u_cloud.x >= 0.0) fog(z, dir);
	if (u_nvents > 0) vents(dir, z > 0.0);
}
)";

/// Volumetric sunlight: marches the view ray through the shadow map (half resolution, noise averaged by TAA)
inline constexpr const char * SHAFT_FS = R"(
uniform sampler2D u_depth;
uniform sampler2DShadow u_shadow;
uniform mat4 u_lmat;
uniform vec4 u_sun;   // xyz: toward the sun (view), w: strength
uniform vec4 u_march; // x: max distance, y: frame noise, z: start distance
uniform vec3 u_down;  // x, y: sin, cos of the pitch, z: camera height (0: no ground outside the map)
uniform sampler2D u_lit; // Output of LIGHT_FS; a: 0 where unexplored
uniform float u_keep; // 0: no shafts over unexplored areas
out vec4 o;
void main()
{
	// Unfiltered, to avoid mixing depth with empty pixels
	float z = texelFetch(u_depth, ivec2(v_uv * vec2(textureSize(u_depth, 0))), 0).r;
	vec3 dir = normalize(viewPos(v_uv, 1.0));
	float tmax = z > 0.0 ? length(viewPos(v_uv, z)) : u_down.z > 0.0 ? u_down.z / max(dir.z * u_down.x - dir.y * u_down.y, 0.01) : u_march.x;
	tmax = min(tmax, u_march.x);
	float t0 = u_march.z;
	const int N = 16;
	float j = ign(gl_FragCoord.xy + u_march.y * 3.1);
	float lit = 0.0;
	for (int i = 0; i < N; i++) {
		float t = mix(t0, tmax, (float(i) + j) / float(N));
		vec4 lc = u_lmat * vec4(dir * t, 1.0);
		lc /= lc.w;
		vec3 s = vec3(lc.xy * 0.5 + 0.5, lc.z);
		float v = (any(lessThan(s.xy, vec2(0.0))) || any(greaterThan(s.xy, vec2(1.0))) || s.z > 1.0) ? 1.0 : texture(u_shadow, s);
		lit += v;
	}
	lit /= float(N);
	// Forward scattering: brighter looking toward the sun
	float mu = dot(dir, u_sun.xyz);
	float phase = 0.35 + 0.65 * pow(max(mu, 0.0), 6.0);
	float amount = clamp((tmax - t0) / u_march.x, 0.0, 1.0);
	o = vec4(vec3(lit * phase * amount * max(u_keep, texelFetch(u_lit, ivec2(v_uv * vec2(textureSize(u_lit, 0))), 0).a)), amount);
}
)";

/// Bloom: bright pass and 13-tap downsample, tent upsample (Jimenez, CoD AW)
inline constexpr const char * DOWN_FS = R"(
uniform sampler2D u_src;
uniform vec2 u_texel; // Source texel size
uniform int u_first;  // 1: bright pass of the lit image plus emission
uniform sampler2D u_emit;
uniform float u_threshold;
out vec4 o;
vec3 tap(vec2 uv)
{
	vec3 c = texture(u_src, uv).rgb;
	if (u_first != 0) c = max(c - u_threshold, 0.0) + texture(u_emit, uv).rgb * texture(u_src, uv).a * 0.6;
	return c;
}
void main()
{
	vec2 t = u_texel;
	vec3 a = tap(v_uv + t * vec2(-2, 2)), b = tap(v_uv + t * vec2(0, 2)), c = tap(v_uv + t * vec2(2, 2));
	vec3 d = tap(v_uv + t * vec2(-2, 0)), e = tap(v_uv), f = tap(v_uv + t * vec2(2, 0));
	vec3 g = tap(v_uv + t * vec2(-2, -2)), h = tap(v_uv + t * vec2(0, -2)), i = tap(v_uv + t * vec2(2, -2));
	vec3 j = tap(v_uv + t * vec2(-1, 1)), k = tap(v_uv + t * vec2(1, 1)), l = tap(v_uv + t * vec2(-1, -1)), m = tap(v_uv + t * vec2(1, -1));
	vec3 r = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
	o = vec4(r, 1.0);
}
)";

inline constexpr const char * UP_FS = R"(
uniform sampler2D u_src;  // The smaller mip level
uniform vec2 u_texel;
out vec4 o;
void main()
{
	vec2 t = u_texel;
	vec3 r = texture(u_src, v_uv).rgb * 4.0;
	r += (texture(u_src, v_uv + vec2(t.x, 0)).rgb + texture(u_src, v_uv - vec2(t.x, 0)).rgb + texture(u_src, v_uv + vec2(0, t.y)).rgb + texture(u_src, v_uv - vec2(0, t.y)).rgb) * 2.0;
	r += texture(u_src, v_uv + t).rgb + texture(u_src, v_uv - t).rgb + texture(u_src, v_uv + vec2(t.x, -t.y)).rgb + texture(u_src, v_uv + vec2(-t.x, t.y)).rgb;
	o = vec4(r / 16.0, 1.0);
}
)";

/// Tone mapping and grading to the display image, before anti-aliasing
inline constexpr const char * TONE_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_bloom;
uniform sampler2D u_shafts;
uniform vec4 u_tone;    // x: exposure, y: contrast, z: saturation, w: bloom
uniform vec4 u_shaftp;  // rgb: sun colour * shaft strength
uniform float u_mid;    // Contrast pivot
out vec4 o;
vec3 shoulder(vec3 c)
{
	// Identity below the knee, long roll-off above, so sunlit snow and areas next to fires keep their shading
	const float k = 0.55;
	vec3 x = max(c - k, 0.0);
	return min(c, vec3(k)) + (1.0 - k) * x / (x + 1.0 - k);
}
void main()
{
	vec3 c = texture(u_src, v_uv).rgb;
	c += texture(u_bloom, v_uv).rgb * u_tone.w;
	vec4 sh = texture(u_shafts, v_uv);
	c += u_shaftp.rgb * sh.rgb;
	c *= u_tone.x;
	c = shoulder(c);
	float l = luma(c);
	c = mix(vec3(l), c, u_tone.z);
	// Below the pivot a power curve darkens without clipping to black
	c = clamp(mix(u_mid + (c - u_mid) * u_tone.y, u_mid * pow(max(c, vec3(1e-5)) / u_mid, vec3(u_tone.y)), step(c, vec3(u_mid))), 0.0, 1.0);
	o = vec4(c, 1.0);
}
)";

/// Temporal anti-aliasing: camera reprojection, history clipped to the neighbourhood (YCoCg). Appended to REPROJ
inline constexpr const char * TAA_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_hist;
uniform sampler2D u_depth;
out vec4 o;
vec3 ycocg(vec3 c) { return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b); }
vec3 rgb(vec3 y) { return vec3(y.x + y.y - y.z, y.x + y.z, y.x - y.y - y.z); }
void main()
{
	vec2 texel = 1.0 / u_game.zw;
	vec3 c = texture(u_src, v_uv).rgb;
	if (u_cur.z < 0.5) { o = vec4(c, 1.0); return; }
	// Nearest depth of the 3x3, so edges keep the motion of the foreground
	float z = texture(u_depth, v_uv).r;
	vec3 m1 = vec3(0.0), m2 = vec3(0.0);
	for (int y = -1; y <= 1; y++)
		for (int x = -1; x <= 1; x++) {
			vec2 uv = v_uv + vec2(x, y) * texel;
			vec3 s = ycocg(texture(u_src, uv).rgb);
			m1 += s, m2 += s * s;
			float zs = texture(u_depth, uv).r;
			if (zs > 0.0 && (z <= 0.0 || zs < z)) z = zs;
		}
	// Without the jitter of this frame: the history has none, so it would move a little in every frame
	vec2 puv = prevUV(v_uv, z);
	if (any(lessThan(puv, vec2(0.0))) || any(greaterThan(puv, vec2(1.0)))) { o = vec4(c, 1.0); return; }
	vec3 h = ycocg(texture(u_hist, puv).rgb);
	vec3 mu = m1 / 9.0, sigma = sqrt(max(m2 / 9.0 - mu * mu, 0.0));
	vec3 hi = mu + sigma * 1.25;
	// Clip toward the centre of the box (less flicker than clamping)
	vec3 d = h - mu;
	vec3 ext = max(hi - mu, vec3(1e-4));
	float k = max(max(abs(d.x) / ext.x, abs(d.y) / ext.y), abs(d.z) / ext.z);
	if (k > 1.0) h = mu + d / k;
	vec3 r = rgb(mix(h, ycocg(c), u_cur.w));
	o = vec4(max(r, 0.0), 1.0);
}
)";

/// Contrast-adaptive sharpening, after TAA
inline constexpr const char * SHARP_FS = R"(
uniform sampler2D u_src;
uniform float u_amount;
out vec4 o;
void main()
{
	vec2 t = 1.0 / u_game.zw;
	vec3 c = texture(u_src, v_uv).rgb;
	vec3 n = texture(u_src, v_uv + vec2(0, t.y)).rgb, s = texture(u_src, v_uv - vec2(0, t.y)).rgb;
	vec3 e = texture(u_src, v_uv + vec2(t.x, 0)).rgb, w = texture(u_src, v_uv - vec2(t.x, 0)).rgb;
	vec3 mn = min(c, min(min(n, s), min(e, w))), mx = max(c, max(max(n, s), max(e, w)));
	vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, 1e-4), 0.0, 1.0));
	vec3 wgt = -amp * mix(0.125, 0.2, u_amount);
	vec3 r = (c + (n + s + e + w) * wgt) / (1.0 + 4.0 * wgt);
	o = vec4(mix(c, clamp(r, 0.0, 1.0), clamp(u_amount * 2.0, 0.0, 1.0)), 1.0);
}
)";

/// Autofocus of the depth of field: median depth of a 5 x 5 grid in the middle of the screen, without sky and
/// interface, eased over time. Thin lens model with blur circle B * |1 - focus / z| (B: blur at infinity)
inline constexpr const char * FOCUS_FS = R"(
uniform sampler2D u_depth;
uniform sampler2D u_emit; // a: interface coverage
uniform sampler2D u_prev; // Focus of the last frame (1 x 1)
uniform vec2 u_ease;      // x: blend toward the new focus, y: 1 if the last focus is valid
out vec4 o;
void main()
{
	ivec2 sz = textureSize(u_depth, 0);
	float d[25];
	int n = 0;
	for (int y = 0; y < 5; y++)
		for (int x = 0; x < 5; x++) {
			ivec2 p = ivec2((vec2(0.38) + vec2(x, y) * 0.06) * vec2(sz));
			float z = texelFetch(u_depth, p, 0).r;
			if (z > 0.0 && texelFetch(u_emit, p, 0).a < 0.5) d[n++] = z;
		}
	for (int i = 1; i < n; i++) {
		float v = d[i];
		int j = i - 1;
		for (; j >= 0 && d[j] > v; j--) d[j + 1] = d[j];
		d[j + 1] = v;
	}
	float prev = texelFetch(u_prev, ivec2(0), 0).r, f = prev;
	if (n > 0) f = u_ease.y > 0.5 ? exp(mix(log(prev), log(d[n / 2]), u_ease.x)) : d[n / 2];
	else if (u_ease.y < 0.5) f = 1e6;
	o = vec4(f);
}
)";

/// Half resolution blur in one pass (D. Gustafsson, "Bokeh depth of field in a single pass"): golden angle spiral up
/// to the largest blur. A sample contributes if its blur circle reaches the centre; samples behind the centre are
/// limited to twice the centre's circle, so sharp foreground edges stay and blurred foreground spreads.
/// Output alpha: weight of the blurred image, from the pixel's own blur or a nearer one over it
inline constexpr const char * DOF_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_depth;
uniform sampler2D u_emit;
uniform sampler2D u_focus;
uniform vec4 u_dof; // x: blur at infinity (target px), y: max blur, z: spiral step
out vec4 o;
ivec2 full(vec2 uv) { ivec2 s = textureSize(u_depth, 0); return clamp(ivec2(uv * vec2(s)), ivec2(0), s - 1); }
// Sky counts as very far
float zAt(vec2 uv) { float z = texelFetch(u_depth, full(uv), 0).r; return z > 0.0 ? z : 1e7; }
uniform vec2 u_sharp; // x, y: sharp range nearer and farther than the focus, in units of focus / z - 1
float coc(float z, float zf) { float d = zf / z - 1.0; return min(u_dof.x * max(d - u_sharp.x, max(-d - u_sharp.y, 0.0)), u_dof.y); }
void main()
{
	float zf = texelFetch(u_focus, ivec2(0), 0).r;
	vec2 px = 1.0 / u_game.zw;
	float zc = zAt(v_uv), rc = coc(zc, zf);
	vec3 sum = texture(u_src, v_uv).rgb;
	// Early out: the pixel is sharp and no blurred neighbour reaches it
	if (rc < 0.25) {
		float any = 0.0;
		for (int i = 0; i < 8; i++) { float a = float(i) * 0.7853982; any = max(any, coc(zAt(v_uv + vec2(cos(a), sin(a)) * px * u_dof.y * ((i & 1) == 0 ? 0.95 : 0.45)), zf)); }
		if (any < 0.5) { o = vec4(sum, 0.0); return; }
	}
	float tot = 1.0, near = 0.0, r = u_dof.z;
	for (float a = 0.0; r < u_dof.y; a += 2.39996323) {
		vec2 uv = v_uv + vec2(cos(a), sin(a)) * px * r;
		float z = zAt(uv), rs = coc(z, zf);
		if (z > zc) rs = min(rs, rc * 2.0);
		float m = smoothstep(r - 0.5, r + 0.5, rs) * (1.0 - min(texelFetch(u_emit, full(uv), 0).a, 1.0)); // Skip the interface
		sum += mix(sum / tot, texture(u_src, uv).rgb, m);
		tot += 1.0;
		if (z < zc) near = max(near, rs * m);
		r += u_dof.z / r;
	}
	o = vec4(sum / tot, smoothstep(0.25, 1.0, max(rc, near)));
}
)";

/// Mixes the blur over the full resolution image; the interface stays sharp
inline constexpr const char * DOFMIX_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_blur;
uniform sampler2D u_emit;
out vec4 o;
void main()
{
	vec4 c = texture(u_src, v_uv), b = texture(u_blur, v_uv);
	o = vec4(mix(c.rgb, b.rgb, b.a * (1.0 - min(texture(u_emit, v_uv).a, 1.0))), c.a);
}
)";
}
