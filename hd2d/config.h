/*
 * config.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once
#include <string>
namespace hd
{
/// Renderer settings
struct Config
{
	int on = 0; ///< 3D rendering; 0: original graphics
	float render_scale = 1; ///< 3D resolution relative to the window
	float pitch = 67, fov = 57, zoom = 1.06f; ///< Camera: downward angle and vertical field of view in degrees, zoom factor
	float tall = 1.09f; ///< Height scale of standing sprites; 1: as drawn
	int smooth = 1; ///< Interpolate movement and scrolling between game updates
	float sky = 0.79f; ///< Ambient light; scales with sun, so sun 0 gives night
	float sun = 1.27f, sun_elevation = 56, sun_azimuth = 177; ///< Intensity; degrees; degrees clockwise from north
	int shadows = 2; ///< Sun shadow map size: 0 off, 1 2048, 2 4096
	float shadow_strength = 0.46f, shadow_softness = 3.33f;
	float ao = 0.42f, ao_radius = 124, contact = 0.8f;
	float lights = 1.39f, bloom = 0.5f, shafts = 1.25f, haze = 1.5f;
	float exposure = 0.94f, contrast = 1.12f, saturation = 1.1f, dof = 0;
	int taa = 1;
	float sharpen = 0.27f;
	float detail = 1.71f; // fine structure added to the ground
	float wave_height = 2.34f, foam = 2, water_clarity = 1.93f, mirror = 1.01f;
	float relief = 1.41f;
	int fog_smoke = 1; ///< Unexplored terrain: 0 black, 1 clouds, 2 stars
	float cloud_height = 70, cloud_light = 1, cloud_speed = 1;
	float star_density = .5f, star_brightness = 1, star_twinkle = 1, star_motion = 1;
	/// Smoke from volcano craters
	float volcano = 1.1f, volcano_height = 1.27f, volcano_width = 0.64f, volcano_puffs = 1.11f, volcano_speed = 0.92f, volcano_wind = 1.52f,
		  volcano_glow = 1.77f;
	int battle = 1; ///< Battles in 3D
	float battle_pitch = 47, battle_fov = 66, battle_zoom = 0.82f, battle_tall = 1, battle_grass = 0.99f, battle_hexes = 2;
	int creature_interp = 0; ///< Poses between the images of creature animations: 0 none, 1 one, 2 three, 3 depending on the frame rate
	int mod_fields = 1; ///< Battlefields of mods: 1 with their painted background, 0 with generated land
	int week = 1; ///< The sun follows the day of the week
};
extern Config cfg;

/// A setting, or the start of a page of settings (key is null then)
struct Opt
{
	const char * key;
	float lo;
	float hi;
	int Config::* i; ///< One of i and f is set
	float Config::* f;
	int names; ///< Number of named values, 0: a number or a switch
	const char * page;
};
extern const Opt OPTS[];
extern const int N_OPTS;
/// Whether the setting has an effect on this device; for a page heading, whether any of its settings has
bool config_shown(const Opt & o);
Config config_defaults();
float config_get(const Opt & o, const Config & c = cfg);
/// Clamps v to the range of the setting. False if there is no such setting
bool config_set(const char * key, float v);
}
