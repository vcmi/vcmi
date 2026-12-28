/*
 * config.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "config.h"
#include "hd.h"
#include <algorithm>
#include <iterator>
namespace hd
{

Config cfg;
#define I(k, lo, hi, names) {#k, lo, hi, &Config::k, nullptr, names, nullptr}
#define F(k, lo, hi) {#k, lo, hi, nullptr, &Config::k, 0, nullptr}
#define H(page) {nullptr, 0, 0, nullptr, nullptr, 0, page}
const Opt OPTS[] = {
	H("picture"),
	I(on, 0, 1, 0),
	F(render_scale, .5f, 2),
	I(taa, 0, 1, 0),
	F(sharpen, 0, 1),
	I(smooth, 0, 1, 0),
	H("camera"),
	F(pitch, 28, 75),
	F(fov, 10, 60),
	F(zoom, .6f, 3),
	F(tall, .6f, 1.4f),
	H("battles"),
	I(battle, 0, 1, 0),
	F(battle_pitch, 15, 75),
	F(battle_fov, 15, 70),
	F(battle_zoom, .6f, 3),
	F(battle_tall, .6f, 1.6f),
	F(battle_hexes, 0, 2),
	F(battle_grass, 0, 2),
	I(creature_interp, 0, 3, 4),
	I(mod_fields, 0, 1, 0),
	H("light"),
	F(sun, 0, 2),
	F(sky, 0, 3),
	F(sun_elevation, 10, 85),
	F(sun_azimuth, 0, 360),
	I(shadows, 0, 2, 3),
	F(shadow_strength, 0, 1),
	F(shadow_softness, .3f, 4),
	F(contact, 0, 1),
	F(ao, 0, 2),
	F(ao_radius, 10, 200),
	F(lights, 0, 3),
	F(relief, 0, 2),
	H("ground"),
	F(detail, 0, 2),
	F(wave_height, 0, 2.5f),
	F(water_scale, .4f, 4),
	F(foam, 0, 2),
	F(water_clarity, .2f, 3),
	F(mirror, 0, 2),
	H("atmosphere"),
	F(exposure, .5f, 2),
	F(contrast, .7f, 1.5f),
	F(saturation, 0, 2),
	F(bloom, 0, 1.5f),
	F(shafts, 0, 1.5f),
	F(haze, 0, 1.5f),
	I(week, 0, 1, 0),
	F(dof, 0, 2),
	H("smoke"),
	I(fog_smoke, 0, 2, 3),
	F(cloud_height, 0, 160),
	F(cloud_light, .2f, 2),
	F(cloud_speed, 0, 4),
	F(star_density, 0, 1),
	F(star_brightness, 0, 3),
	F(star_twinkle, 0, 1.75f),
	F(star_motion, 0, 3),
	H("volcano"),
	F(volcano, 0, 2),
	F(volcano_height, .3f, 2.5f),
	F(volcano_width, .4f, 2.5f),
	F(volcano_puffs, 0, 2),
	F(volcano_speed, 0, 4),
	F(volcano_wind, 0, 3),
	F(volcano_glow, 0, 3),
};
const int N_OPTS = std::size(OPTS);

float config_get(const Opt & o, const Config & c)
{
	return o.i ? static_cast<float>(c.*o.i) : c.*o.f;
}
bool config_set(const char * key, float v)
{
	for(const Opt & o : OPTS)
		if(o.key && !strcmp(o.key, key))
		{
			if(std::isnan(v))
				return false;
			v = std::clamp(v, o.lo, o.hi);
			if(o.i)
				cfg.*o.i = static_cast<int>(v);
			else
				cfg.*o.f = v;
			return true;
		}
	return false;
}
bool config_shown(const Opt & o)
{
	if(!o.key)
	{
		for(const Opt * p = &o + 1; p < OPTS + N_OPTS && p->key; p++)
			if(config_shown(*p))
				return true;
		return false;
	}
	return !g_mobile || strncmp(o.key, "volcano", 7);
}
Config config_defaults()
{
	Config c;
	if(g_mobile)
	{
		c.render_scale = .5f;
		c.shadows = 1;
		c.ao = 0;
		c.contact = 0;
		c.shafts = 0;
		c.fog_smoke = 0;
		c.volcano = 0;
	}
	return c;
}
}
