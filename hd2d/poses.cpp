/*
 * poses.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "poses.h"
#include "passes.h"
namespace hd
{

static constexpr int COUNT = 32; ///< Creatures that can change their pose at the same time; others keep their images
static constexpr int WIDTH = 464; ///< Image of an original creature is 450 x 400, plus a margin
static constexpr int HEIGHT = 416;
static constexpr int MARGIN = 4; ///< Empty pixels around a pose, for texture filtering
static constexpr int BLOCK = 8; ///< The motion is estimated once per 8 x 8 px

/// Both programs work on a canvas that contains the stored parts of both images
static const char * CANVAS = R"(
uniform sampler2DArray u_atlas;
uniform vec3 u_from[2]; // Position of the images in the atlas, layer
uniform vec4 u_crop[2]; // xy: upper left corner on the canvas, zw: size
uniform vec2 u_size;    // Size of the canvas
vec4 pixel(int i, vec2 p)
{
	vec2 q = p - u_crop[i].xy;
	if (any(lessThan(q, vec2(0.0))) || any(greaterThanEqual(q, u_crop[i].zw))) return vec4(0.0);
	return textureLod(u_atlas, vec3((u_from[i].xy + clamp(q, vec2(0.5), u_crop[i].zw - 0.5)) / 4096.0, u_from[i].z), 0.0);
}
)";

/// Searches for each block where its content is in the other image. xy: from the first to the second image, zw: back
static const char * MOTION_FS = R"(
out vec4 o;
vec2 motion(int i, vec2 p)
{
	vec4 block[25];
	for (int k = 0; k < 25; k++) block[k] = pixel(i, p + vec2(k % 5 - 2, k / 5 - 2) * 2.0);
	vec2 best = vec2(0.0);
	float error = 1e5;
	for (int stride = 4; stride > 0; stride /= 2) {
		vec2 center = best;
		for (int j = 0; j < 9; j++) {
			vec2 d = center + vec2(j % 3 - 1, j / 3 - 1) * float(stride);
			float cost = dot(d, d) * 0.014;
			for (int k = 0; k < 25; k++) cost += dot(abs(block[k] - pixel(1 - i, p + d + vec2(k % 5 - 2, k / 5 - 2) * 2.0)), vec4(0.3, 0.55, 0.15, 0.7));
			if (cost < error) error = cost, best = d;
		}
		if (error < 0.001) break;
	}
	return best;
}
void main()
{
	vec2 p = gl_FragCoord.xy * 8.0;
	o = vec4(motion(0, p), motion(1, p));
}
)";

/// Moves both images along the motion and blends them
static const char * POSE_FS = R"(
uniform sampler2DArray u_flow;
uniform float u_layer;
uniform float u_phase; // 0: first image, 1: second
out vec4 o;
void main()
{
	vec2 p = gl_FragCoord.xy - 4.0;
	o = vec4(0.0);
	if (any(lessThan(p, vec2(3.0))) || any(greaterThanEqual(p, u_size - 3.0))) return;
	vec2 blocks = floor((u_size + 7.0) / 8.0);
	vec4 v = textureLod(u_flow, vec3(clamp(p / 8.0, vec2(0.5), blocks - 0.5) / vec2(textureSize(u_flow, 0).xy), u_layer), 0.0);
	// Where the two directions disagree, the image that is closer in time is preferred
	float t = mix(u_phase, smoothstep(0.15, 0.85, u_phase), smoothstep(1.0, 6.0, length(v.xy + v.zw)));
	vec2 d = mix(v.xy, -v.zw, u_phase);
	o = mix(pixel(0, p - u_phase * d), pixel(1, p + (1.0 - u_phase) * d), t);
}
)";

static std::array<PoseTrack, COUNT> s_tracks;
static uint32_t s_map;
static int s_mode;
static double s_frame_time = 1. / 60;
static GLuint p_motion;
static GLuint p_pose;
static GLuint t_flow;
static GLuint t_poses;
static GLuint s_fbo;

int PoseTrack::advance(const Spr & s, int mode, double now, double frame_time)
{
	const bool same =
		s.anim == to.anim && s.frames == to.frames && !((s.fx ^ to.fx) & 128) && fabsf(s.ax - to.ax) + fabsf(s.ay - to.ay) < 90;
	const bool new_image = pic_key(s.u, s.v, s.layer) != pic_key(to.u, to.v, to.layer);
	if(!same || s.frame != to.frame || new_image)
	{
		const double interval = now - changed;
		const int gap = std::abs(static_cast<int>(s.frame) - to.frame);
		steps = 1;
		if(same && new_image && (gap == 1 || gap == s.frames - 1) && interval >= .005 && interval <= .25)
		{
			from = to;
			start = now;
			duration = std::min(interval, .12);
			steps = mode == 1 ? 2 : mode == 2 ? 4 : std::clamp(static_cast<int>(duration / std::max(frame_time, .001) + .5), 1, 8);
		}
		changed = now;
		rendered = 0;
	}
	to = s;
	if(steps == 1 || now < start || now >= start + duration)
		return steps;
	return std::min(steps, 1 + static_cast<int>((now - start) * steps / duration + 1e-6)); // Rounding must not repeat a step
}

void poses_reset()
{
	for(PoseTrack & t : s_tracks)
		t = {};
}

void poses_begin(uint32_t map, int mode, float dt)
{
	if(map != s_map || mode != s_mode)
		poses_reset();
	s_map = map;
	s_mode = mode;
	if(dt > 0)
		s_frame_time += .15 * (dt - s_frame_time);
	for(PoseTrack & t : s_tracks)
	{
		if(!t.seen)
			t = {};
		t.seen = false;
	}
}

static void init()
{
	p_motion = gl_program(
		"creature motion",
		{
			{GL_VERTEX_SHADER,   FS_VS                          },
			{GL_FRAGMENT_SHADER, std::string(CANVAS) + MOTION_FS}
    }
	);
	p_pose = gl_program(
		"creature pose",
		{
			{GL_VERTEX_SHADER,   FS_VS                        },
			{GL_FRAGMENT_SHADER, std::string(CANVAS) + POSE_FS}
    }
	);
	const auto array = [](GLuint & t, GLenum format, int w, int h)
	{
		glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &t);
		glTextureStorage3D(t, 1, format, w, h, COUNT);
		glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	};
	array(t_flow, GL_RGBA16F, WIDTH / BLOCK, HEIGHT / BLOCK);
	array(t_poses, GL_RGBA8, WIDTH, HEIGHT);
	glGenFramebuffers(1, &s_fbo);
}

/// Draws a pose to its layer of t_poses
static void render(int layer, const PoseTrack & t, int left, int top, int w, int h, int step, GLuint atlas)
{
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	glBindTextureUnit(8, atlas);
	glBindTextureUnit(1, t_flow);
	glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
	const auto pass = [&](GLuint program, GLuint to, int vw, int vh)
	{
		glUseProgram(program);
		glUniform3f(L(program, "u_from[0]"), t.from.u, t.from.v, t.from.layer);
		glUniform3f(L(program, "u_from[1]"), t.to.u, t.to.v, t.to.layer);
		glUniform4f(L(program, "u_crop[0]"), pose_left(t.from) - left, pose_top(t.from) - top, t.from.w, t.from.h);
		glUniform4f(L(program, "u_crop[1]"), pose_left(t.to) - left, pose_top(t.to) - top, t.to.w, t.to.h);
		glUniform2f(L(program, "u_size"), w, h);
		glUniform1f(L(program, "u_layer"), layer);
		glUniform1f(L(program, "u_phase"), static_cast<float>(step) / t.steps);
		glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, to, 0, layer);
		glViewport(0, 0, vw, vh);
		fs_pass();
	};
	if(!t.rendered)
		pass(p_motion, t_flow, (w + BLOCK - 1) / BLOCK, (h + BLOCK - 1) / BLOCK);
	pass(p_pose, t_poses, w + 2 * MARGIN, h + 2 * MARGIN);
}

void poses_apply(const Spr & s, Inst & card, double now, GLuint atlas)
{
	if(!s_mode || !s.anim || !s.uid)
		return;
	PoseTrack * t = nullptr;
	for(PoseTrack & o : s_tracks)
		if(o.uid == s.uid || (!o.uid && !t))
		{
			t = &o;
			if(o.uid)
				break;
		}
	if(!t)
		return;
	t->uid = s.uid;
	t->seen = true;
	const int step = t->advance(s, s_mode, now, s_frame_time);
	const auto changed = [&card]() // The last frame can't be used for anti-aliasing
	{
		if(card.d[3] < 2)
			card.d[3] += 2;
	};
	if(step == t->steps)
	{
		if(t->rendered)
			changed();
		t->rendered = 0;
		return;
	}
	const int left = std::min(pose_left(t->from), pose_left(s));
	const int top = std::min(pose_top(t->from), pose_top(s));
	const int w = std::max(pose_left(t->from) + t->from.w, pose_left(s) + s.w) - left;
	const int h = std::max(pose_top(t->from) + t->from.h, pose_top(s) + s.h) - top;
	if(w + 2 * MARGIN > WIDTH || h + 2 * MARGIN > HEIGHT) // Large images of mods
		return;
	if(!s_fbo)
		init();
	if(g_gl_failed)
		return;
	const int layer = static_cast<int>(t - s_tracks.data());
	if(t->rendered != step)
	{
		render(layer, *t, left, top, w, h, step, atlas);
		t->rendered = step;
		changed();
	}
	// The card grows around the same foot
	card.a[2] += left - pose_left(s);
	card.a[3] += pose_top(s) + s.h - top - h;
	card.b[0] = static_cast<float>(w);
	card.b[1] = static_cast<float>(h);
	card.c[0] = card.c[1] = MARGIN;
	card.c[2] = static_cast<float>(-1 - layer);
}

void poses_bind(GLuint atlas)
{
	glBindTextureUnit(10, t_poses ? t_poses : atlas); // Not used without poses, but some drivers warn about an empty unit
}
}
