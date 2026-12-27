/*
 * MetalShader.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once
#include <string>
#include <vector>

namespace hd
{
/// Inputs of a shader program, shared by its two stages
struct MetalLayout
{
	struct Uniform
	{
		std::string name;
		std::string type;
		int at; ///< First 16 byte slot; for samplers the first texture index
		int count; ///< Number of array elements
	};
	std::vector<Uniform> uniforms;
	std::vector<Uniform> samplers;
	unsigned attributes = 0; ///< Bit mask of the vertex attributes in use
	int slots = 0;
	int textures = 0;
};

/// Translates a GLSL stage of the renderer to the Metal shading language. Both are C-like and Metal is C++, so that types and
/// functions of GLSL can be declared there. Only the declarations of inputs and outputs are rewritten: they become members of
/// a struct that contains the whole shader. Supports what the shaders here use, not all of GLSL.
/// The entry points are called vertexMain and fragmentMain. Uniforms are in buffer 0, vertex attribute n is in buffer n + 1
std::string metal_shader(const std::string & glsl, bool vertex, MetalLayout & layout);
}
