/*
 * camera.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
// The perspective camera looks north and down at the centre of the original view, from the distance at which objects
// there keep their size on screen.
#include "config.h"
#include "scene.h"
#include <algorithm>
#include <cmath>
namespace hd
{

float g_zoom = 1;

BattleCam g_bcam = {0, 0, 1, 0, 0};
BattleCam g_bcam_to = {0, 0, 1, 0, 0};
/// The distance is chosen so that the battlefield fills the view between the side panels and above the bottom bar
Camera battle_camera(const World & w)
{
	Camera c;
	c.pitch = std::clamp(cfg.battle_pitch / 57.29578f + (w.battle && w.battle->siege.town >= 0 ? .13f : 0.f) + g_bcam.pitch, .17f, 1.4f);
	c.fov = std::clamp(cfg.battle_fov, 5.f, 70.f) / 57.29578f;
	c.aspect = static_cast<float>(w.rw) / w.rh;
	c.tx = w.cx + g_bcam.x;
	c.ty = w.cy + g_bcam.y;
	c.tz = 0;
	c.dist = std::max(478 / (tanf(c.fov / 2) * c.aspect), 268 * sinf(c.pitch) / tanf(c.fov / 2) + 120) / (g_bcam.zoom * std::clamp(cfg.battle_zoom, .3f, 4.f));
	c.yaw = g_bcam.yaw;
	return c;
}
bool camera_project(const Camera & c, float x, float y, float z, float & u, float & v, float & far_)
{
	const float s = sinf(c.pitch);
	const float k = cosf(c.pitch);
	const float a = cosf(c.yaw);
	const float b = sinf(c.yaw);
	const float dx = x - c.tx;
	const float dy = y - c.ty;
	const float X = dx * a + dy * b;
	const float Y = -dx * b + dy * a - c.dist * k;
	const float Z = z - c.tz - c.dist * s;
	far_ = -Y * k - Z * s;
	if(far_ < 1)
		return false;
	const float t = tanf(c.fov / 2) * far_;
	u = .5f + X / (t * c.aspect) / 2;
	v = .5f - (-Y * s + Z * k) / t / 2;
	return true;
}

Camera camera_for(float cx, float cy, float ground, int rw, int rh)
{
	Camera c;
	c.yaw = 0;
	c.pitch = std::clamp(cfg.pitch, 25.f, 80.f) / 57.29578f;
	c.fov = std::clamp(cfg.fov, 5.f, 70.f) / 57.29578f;
	c.aspect = static_cast<float>(rw) / rh;
	c.tx = cx;
	c.ty = cy;
	c.tz = ground;
	c.dist = rh / 2.f / tanf(c.fov / 2) / g_zoom;
	return c;
}

/// Camera centre on one axis. v: centre of the original view, g1: map size, c0, c1: range allowed for the camera,
/// mid: centre to approach if the range is empty because the whole map is in view, all in px.
/// Keeps the view from extending far past the map edge: near the range limits the camera moves at half the scroll speed,
/// so it never stops while the original view scrolls
static float edge(float v, float g1, float c0, float c1, float mid)
{
	if(c0 > c1)
		c0 = c1 = std::clamp(mid, c1, c0);
	c0 = std::clamp(c0, 0.f, g1);
	c1 = std::clamp(c1, 0.f, g1);
	const float e0 = c0;
	const float e1 = g1 - c1;
	if(2 * (e0 + e1) >= g1)
		return c0 + (c1 - c0) * std::clamp(v / g1, 0.f, 1.f);
	if(v < 2 * e0)
		return std::max(e0 + v / 2, e0);
	if(v > g1 - 2 * e1)
		return std::min(g1 - e1 - (g1 - v) / 2, g1 - e1);
	return v;
}
void camera_edges(Camera & c, int w, int h)
{
	// All limits must be continuous in pitch, field of view and zoom, otherwise the view jumps when these change
	const float width = w * 32.f;
	const float height = h * 32.f;
	const float t = tanf(c.fov / 2);
	const float k = cosf(c.pitch);
	const float eye = c.dist * sinf(c.pitch);
	const float back = c.dist * k;
	const float x = c.dist * t * c.aspect;
	const float s = back - eye / tanf(std::min(c.pitch + c.fov / 2, 3.f)); // Visible ground south of the centre

	// The northern map edge stays above 0.7 of the way from the centre of the screen to its top, less at low angles, where
	// the visible ground reaches the horizon. At steep angles, at most 420 px beyond the edge are visible
	const float up = std::min(.7f * t, .5f * tanf(c.pitch));
	float n = up / (sinf(c.pitch) - up * k) * c.dist;
	if(c.pitch - c.fov / 2 > .001f)
		n = std::min(n, eye / tanf(c.pitch - c.fov / 2) - back - 420);

	const float side = std::min(x - 160, x * (1 - s * k / c.dist) - 32); // Less is visible at the bottom of the screen
	c.tx = edge(c.tx, width, side, width - side, width / 2);

	const float m = c.dist - height * k;
	const float mid = (sqrtf(m * m + 2 * k * height * c.dist) - m) / (2 * k); // Both edges equally far from the centre on screen
	c.ty = edge(c.ty, height, n, height + 110 - s, mid);
}

void camera_window(const Camera & c, int & x0, int & y0, int & x1, int & y1)
{
	const float h = c.dist * sinf(c.pitch) + 40;
	const float back = c.dist * cosf(c.pitch); // + 40: depth of the lowest ground
	const float top = std::max(c.pitch - c.fov / 2, 4 / 57.29578f);
	const float bot = c.pitch + c.fov / 2;
	const float far_ = std::min(h / tanf(top), 5000.f);
	const float near_ = h / tanf(std::min(bot, 1.55f));
	const float half = sqrtf(h * h + far_ * far_) * cosf(c.pitch - top) * tanf(c.fov / 2) * c.aspect;
	const float eye = c.ty + back;
	x0 = static_cast<int>(floorf((c.tx - half) / 32)) - 2;
	x1 = static_cast<int>(ceilf((c.tx + half) / 32)) + 2;
	y0 = static_cast<int>(floorf((eye - far_) / 32)) - 2;
	y1 = static_cast<int>(ceilf((eye - near_) / 32)) + 9; // Extra rows: tall objects below the view reach into it
}

bool g_battle_shown;
float thing_height()
{
	return g_battle_shown ? cfg.battle_tall : cfg.tall;
}
// Standing sprites are drawn upright, scaled by the distance of their foot, at any camera angle.
// Must match stand() in scene_shaders.h
bool camera_on_thing(const Camera & c, float x, float y, float z, float u, float v, float & right, float & up, float & far_)
{
	float fu;
	float fv;
	if(!camera_project(c, x, y, z, fu, fv, far_))
		return false;
	const float t = tanf(c.fov / 2) * far_ * 2;
	right = (u - fu) * t * c.aspect;
	up = (fv - v) * t / thing_height();
	return true;
}

void camera_ray(const Camera & c, float u, float v, float e[3], float d[3])
{
	const float s = sinf(c.pitch);
	const float k = cosf(c.pitch);
	const float ty = tanf(c.fov / 2);
	const float vx = (u * 2 - 1) * ty * c.aspect;
	const float vy = (1 - v * 2) * ty;
	const float a = cosf(c.yaw);
	const float b = sinf(c.yaw);
	const float n = -vy * s - k;
	d[0] = vx * a - n * b;
	d[1] = vx * b + n * a;
	d[2] = vy * k - s;
	e[0] = c.tx - c.dist * k * b;
	e[1] = c.ty + c.dist * k * a;
	e[2] = c.tz + c.dist * s;
}
bool camera_pick(const Camera & c, const Land & l, float u, float v, float & x, float & y)
{
	float e[3];
	float d[3];
	camera_ray(c, u, v, e, d);
	if(d[2] > -1e-3f)
		return false;
	float t = (e[2] - c.tz) / -d[2];
	for(int i = 0; i < 6; i++)
		t = (e[2] - land_height(l, e[0] + d[0] * t, e[1] + d[1] * t)) / -d[2]; // Iteration converges because slopes are small
	x = e[0] + d[0] * t;
	y = e[1] + d[1] * t;
	return true;
}
}
