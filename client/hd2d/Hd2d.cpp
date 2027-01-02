/*
 * Hd2d.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "Hd2d.h"

#include "../lib/hd2d/gfx.h"
#include "../../lib/CConfigHandler.h"
#include "../GameEngine.h"

namespace hd2d
{

static bool failed;
static bool enabledAtStart;

bool available()
{
	return true;
}

void start()
{
	hd::g_log = [](const char * line)
	{
		logGlobal->info("3D graphics: %s", line);
	};
#ifdef VCMI_MOBILE
	hd::g_mobile = true;
#endif
	hd::cfg = hd::config_defaults();
	for(const auto & [key, value] : persistentStorage["hd2d"].Struct())
		hd::config_set(key.c_str(), value.Float());

	hd::cfg.on = settings["video"]["graphics3D"].Bool(); // Also in the launcher
	enabledAtStart = hd::cfg.on;
}

void saveSettings()
{
	const hd::Config defaults = hd::config_defaults();
	JsonNode changed;
	for(int i = 0; i < hd::N_OPTS; i++)
		if(const hd::Opt & o = hd::OPTS[i]; o.key && o.i != &hd::Config::on && hd::config_shown(o) && std::abs(hd::config_get(o) - hd::config_get(o, defaults)) > .0001f)
			changed[o.key].Float() = hd::config_get(o);

	Settings storage = persistentStorage.write["hd2d"];
	storage->Struct() = changed.Struct();

	if(settings["video"]["graphics3D"].Bool() != static_cast<bool>(hd::cfg.on))
	{
		Settings on = settings.write["video"]["graphics3D"];
		on->Bool() = hd::cfg.on;
	}
}

bool requested()
{
	return hd::cfg.on;
}

bool enabled()
{
	return hd::cfg.on && !failed && ENGINE->screenHandler().isGpuRenderingEnabled();
}

bool unable()
{
	return failed || !ENGINE->screenHandler().isGpuRenderingEnabled();
}

bool needsRestart()
{
	return failed && !enabledAtStart;
}

bool saving()
{
	return hd::g_mobile && enabled();
}

static bool prepare()
{
	static bool ready;
	if(ready)
		return true;

	const double begin = hd::now();
	ready = hd::gl_init(
				[](const char * name)
				{
					return ENGINE->screenHandler().glFunction(name);
				}
			)
		 && hd::hd_init() && !hd::g_gl_failed;
	failed = !ready;
	if(ready)
		logGlobal->info("3D graphics: ready in %d ms", static_cast<int>((hd::now() - begin) * 1000));
	else
		logGlobal->warn("3D graphics: not supported by this device or driver, using the original graphics");
	return ready;
}

bool draw(GpuRenderLayer layer, const hd::World & world, const Rect & target)
{
	IScreenHandler & screen = ENGINE->screenHandler();
	if(!enabled())
		return false;
	if(!screen.enterGl())
	{
		logGlobal->warn("3D graphics: no OpenGL context available, using the original graphics");
		failed = true;
		return false;
	}

	GLuint texture = 0;
	Point size;
	if(prepare())
	{
		// Render at the size of the target on screen; the interface can have a lower, upscaled resolution
		const Point shown = screen.getRenderResolution();
		const Point logical = screen.getLogicalResolution();
		const double scale = std::min(static_cast<double>(shown.x) / logical.x, static_cast<double>(shown.y) / logical.y);
		size = Point(std::max<int>(std::lround(target.w * scale), 64), std::max<int>(std::lround(target.h * scale), 64));

		hd::g_zoom = hd::cfg.zoom;
		hd::g_battle_shown = world.battle != nullptr;
		hd::hd_upload(world);
		texture = hd::hd_render(world, size.x, size.y, world.t);

		GLint w = 0;
		GLint h = 0;
		hd::glBindTextureUnit(0, texture);
		{
			using namespace hd;
			glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
			glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
			if(const GLenum e = glGetError(); e != GL_NO_ERROR)
				LOGONCE("OpenGL error %x", e);
		}
		size = Point(w, h);
		failed = failed || hd::g_gl_failed;
	}
	screen.leaveGl();

	if(failed || !texture || size.x < 1 || size.y < 1)
		return false;
	screen.presentTexture(layer, texture, size, target);
	return true;
}

}
