/*
 * MetalShader.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "MetalShader.h"
#include <algorithm>
#include <regex>
#include <set>
#include <sstream>

namespace hd
{
static const char * const PRELUDE = R"(#include <metal_stdlib>
using namespace metal;
typedef float2 vec2; typedef float3 vec3; typedef float4 vec4;
typedef int2 ivec2; typedef int3 ivec3; typedef int4 ivec4;
typedef uint2 uvec2; typedef uint3 uvec3; typedef uint4 uvec4;
typedef float2x2 mat2; typedef float3x3 mat3; typedef float4x4 mat4;
struct sampler2D { texture2d<float> t; sampler s; };
struct sampler2DBorder { texture2d<float> t; sampler s; };
struct sampler2DArray { texture2d_array<float> t; sampler s; };
struct sampler3D { texture3d<float> t; sampler s; };
struct usampler2D { texture2d<uint> t; sampler s; };
struct sampler2DShadow { depth2d<float> t; sampler s; };
struct vec3Array { constant float4 * p; vec3 operator[](int i) const thread { return p[i].xyz; } };
#define main shaderMain
#define discard discard_fragment()
#define inversesqrt rsqrt
#define dFdx dfdx
#define dFdy dfdy
template<class T> T mod(T x, T y) { return x - y * floor(x / y); }
template<class T> T mod(T x, float y) { return x - y * floor(x / y); }
inline float mod(float x, float y) { return x - y * floor(x / y); }
inline float atan(float y, float x) { return atan2(y, x); }
template<class T> auto lessThan(T a, T b) { return a < b; }
template<class T> auto greaterThan(T a, T b) { return a > b; }
template<class T> auto greaterThanEqual(T a, T b) { return a >= b; }
template<class S> ivec2 textureSize(S x, int l) { return ivec2(x.t.get_width(l), x.t.get_height(l)); }
template<class S> auto texelFetch(S x, ivec2 p, int l) { return x.t.read(uvec2(p), l); }
inline vec4 texelFetch(sampler2DArray x, ivec3 p, int l) { return x.t.read(uvec2(p.xy), p.z, l); }
inline vec4 textureLod(sampler2D x, vec2 p, float l) { return x.t.sample(x.s, p, level(l)); }
inline vec4 textureLod(sampler2DArray x, vec3 p, float l) { return x.t.sample(x.s, p.xy, uint(rint(p.z)), level(l)); }
inline vec4 textureLod(sampler3D x, vec3 p, float l) { return x.t.sample(x.s, p, level(l)); }
inline vec4 textureGrad(sampler2D x, vec2 p, vec2 a, vec2 b) { return x.t.sample(x.s, p, gradient2d(a, b)); }
inline vec4 textureGrad(sampler2DArray x, vec3 p, vec2 a, vec2 b) { return x.t.sample(x.s, p.xy, uint(rint(p.z)), gradient2d(a, b)); }
// Not all devices have samplers with a border, so it is blended in here. All textures with one have a single level and a white border
inline vec4 textureLod(sampler2DBorder x, vec2 p, float l)
{
	vec2 size = vec2(textureSize(x, 0)), in = clamp(p * size + 0.5, 0.0, 1.0) * clamp((1.0 - p) * size + 0.5, 0.0, 1.0);
	return mix(vec4(1.0), x.t.sample(x.s, p, level(0.0)), in.x * in.y);
}
inline vec4 texture(sampler2DBorder x, vec2 p) { return textureLod(x, p, 0.0); }
// Many devices can't filter 32 bit depth. The offset avoids that rounding selects other texels than gather_compare()
inline float texture(sampler2DShadow x, vec3 p)
{
	vec2 f = fract(p.xy * vec2(textureSize(x, 0)) - 0.5 + 1.0 / 512.0);
	vec4 c = x.t.gather_compare(x.s, p.xy, p.z);
	return mix(mix(c.w, c.z, f.x), mix(c.x, c.y, f.x), f.y);
}
)";
/// Vertex shaders have no derivatives and read the first level, as in GLSL
static const char * const IMPLICIT_LEVEL = R"(inline vec4 texture(sampler2D x, vec2 p) { return x.t.sample(x.s, p LEVEL); }
inline vec4 texture(sampler2DArray x, vec3 p) { return x.t.sample(x.s, p.xy, uint(rint(p.z)) LEVEL); }
inline vec4 texture(sampler3D x, vec3 p) { return x.t.sample(x.s, p LEVEL); }
)";

/// Removes comments, #version, precision and what #ifdef and #ifndef exclude. The shaders have no other conditions
static std::vector<std::string> preprocess(const std::string & glsl)
{
	static const std::regex directive(R"(^\s*#\s*(\w+)\s*(\w*).*)");
	static const std::regex precision(R"(^\s*precision\s.*)");
	std::vector<std::string> lines;
	std::vector<bool> active;
	std::set<std::string> defined;
	std::istringstream in(glsl);
	for(std::string line; std::getline(in, line);)
	{
		line = line.substr(0, line.find("//"));
		const bool on = std::find(active.begin(), active.end(), false) == active.end();
		std::smatch m;
		if(!std::regex_match(line, m, directive))
		{
			if(on && !std::regex_match(line, precision))
				lines.push_back(line);
			continue;
		}
		if(m[1] == "ifdef" || m[1] == "ifndef")
			active.push_back(defined.contains(m[2]) == (m[1] == "ifdef"));
		else if(m[1] == "else")
			active.back() = !active.back();
		else if(m[1] == "endif")
			active.pop_back();
		else if(on && m[1] == "define")
		{
			defined.insert(m[2]);
			lines.push_back(line);
		}
	}
	return lines;
}

/// vec2[](a, b) and vec2[2](a, b) to {a, b}
static std::string arrays(std::string s)
{
	static const std::regex constructor(R"(\b\w+\[\d*\]\()");
	for(std::smatch m; std::regex_search(s, m, constructor);)
	{
		const size_t begin = m.position();
		size_t end = begin + m.length();
		for(int depth = 1; end < s.size(); end++)
			if((depth += (s[end] == '(') - (s[end] == ')')) == 0)
				break;
		if(end >= s.size())
			break;
		s[end] = '}';
		s.replace(begin, m.length(), "{");
	}
	return s;
}

static int find_or_add(std::vector<MetalLayout::Uniform> & list, int & used, const std::string & name, const std::string & type, int count)
{
	for(const auto & u : list)
		if(u.name == name)
			return u.at;
	const int at = used;
	used += count * (type == "mat4" ? 4 : 1);
	list.push_back({name, type, at, count});
	return at;
}

/// Initial value of the member for a uniform in the given slot
static std::string uniform_value(const std::string & type, const std::string & slot)
{
	const std::string u = "uniforms[" + slot + "]";
	const size_t digit = type.find_first_of("234");
	const std::string swizzle = type == "float" || type == "int" ? ".x" : type == "vec2" ? ".xy" : type == "vec3" ? ".xyz" : "";
	if(type[0] == 'i')
		return "as_type<" + (digit == std::string::npos ? std::string("int") : "ivec" + type.substr(digit)) + ">(" + u + swizzle + ")";
	return u + swizzle;
}

std::string metal_shader(const std::string & glsl, bool vertex, MetalLayout & layout)
{
	static const std::regex declaration(R"(^\s*(?:layout\s*\(\s*location\s*=\s*(\d+)\s*\)\s*)?(flat\s+)?(in|out|uniform)\s+(\w+)\s+([^;]+);\s*$)");
	static const std::regex declarator(R"(\s*(\w+)\s*(?:\[(\d+)\])?\s*)");
	static const std::regex reference(R"(\b(?:inout|out)\s+(\w+)\s+)");
	const std::vector<std::string> lines = preprocess(glsl);

	std::string all;
	for(const std::string & line : lines)
		all += line + "\n";
	all = arrays(all);

	std::string constants;
	std::string members;
	std::string body;
	std::string attributes;
	std::string varyings;
	std::string targets;
	std::string before;
	std::string after;
	std::istringstream in(all);
	int depth = 0;
	bool constant = false; ///< In a global constant, which can have several lines
	for(std::string line; std::getline(in, line);)
	{
		std::smatch m;
		if(depth == 0 && std::regex_match(line, m, declaration))
		{
			const std::string location = m[1];
			const std::string kind = m[3];
			const std::string type = m[4];
			const std::string names = m[5];
			const bool flat = m[2].matched;
			for(std::sregex_iterator d(names.begin(), names.end(), declarator), end; d != end; ++d)
			{
				const std::string name = (*d)[1];
				if(name.empty())
					continue;
				const int count = (*d)[2].matched ? std::stoi((*d)[2]) : 1;
				const std::string size = (*d)[2].matched ? "[" + std::to_string(count) + "]" : "";
				if(kind == "uniform" && type.find("sampler") != std::string::npos)
				{
					// The only texture with a border, see hd_upload()
					const std::string kept = name == "u_fog" ? "sampler2DBorder" : type;
					const int at = find_or_add(layout.samplers, layout.textures, name, kept, count);
					std::string value;
					for(int i = 0; i < count; i++)
						value += (i ? ", " : "") + std::string("{textures.t") + std::to_string(at + i) + ", textures.s" + std::to_string(at + i) + "}";
					members += kept + " " + name + size + " = " + (count > 1 ? "{" + value + "}" : value) + ";\n";
				}
				else if(kind == "uniform")
				{
					const int at = find_or_add(layout.uniforms, layout.slots, name, type, count);
					const std::string slot = std::to_string(at);
					if(!size.empty())
						members += type == "vec3" ? "vec3Array " + name + " = {uniforms + " + slot + "};\n"
												  : "constant float4 * " + name + " = uniforms + " + slot + ";\n";
					else if(type == "mat4")
						members += "mat4 " + name + " = mat4(uniforms[" + slot + "], uniforms[" + slot + " + 1], uniforms[" + slot + " + 2], uniforms[" + slot
								 + " + 3]);\n";
					else
						members += type + " " + name + " = " + uniform_value(type, slot) + ";\n";
				}
				else
				{
					members += type + " " + name + size + " = {};\n";
					if(vertex && kind == "in")
					{
						layout.attributes |= 1u << std::stoi(location);
						attributes += "\t" + type + " " + name + " [[attribute(" + location + ")]];\n";
						before += "\ts." + name + " = in." + name + ";\n";
					}
					else if(vertex || kind == "in")
					{
						varyings += "\t" + type + " " + name + " [[user(" + name + ")]]" + (flat ? " [[flat]]" : "") + ";\n";
						(vertex ? after : before) += vertex ? "\to." + name + " = s." + name + ";\n" : "\ts." + name + " = in." + name + ";\n";
					}
					else
						for(int i = 0; i < count; i++)
						{
							const std::string target = "c" + std::to_string((location.empty() ? 0 : std::stoi(location)) + i);
							targets += "\t" + type + " " + target + " [[color(" + target.substr(1) + ")]];\n";
							after += "\to." + target + " = s." + name + (size.empty() ? "" : "[" + std::to_string(i) + "]") + ";\n";
						}
				}
			}
			continue;
		}
		if(depth == 0 && line.compare(0, 6, "const ") == 0)
		{
			constant = true;
			line.replace(0, 5, "constant");
		}
		for(char c : line)
			depth += (c == '{') - (c == '}');
		(constant ? constants : body) += std::regex_replace(line, reference, "thread $1 & ") + "\n";
		if(constant && depth == 0 && line.find(';') != std::string::npos)
			constant = false;
	}

	// Metal has no global variables, so the resources are passed on to the struct that contains the shader
	std::string resources;
	std::string arguments;
	std::string values;
	for(const auto & s : layout.samplers)
		for(int i = s.at; i < s.at + s.count; i++)
		{
			const std::string n = std::to_string(i);
			const std::string type = s.type == "sampler2DArray"  ? "texture2d_array<float>"
								   : s.type == "sampler3D"       ? "texture3d<float>"
								   : s.type == "usampler2D"      ? "texture2d<uint>"
								   : s.type == "sampler2DShadow" ? "depth2d<float>"
																 : "texture2d<float>";
			resources += "\t" + type + " t" + n + ";\n\tsampler s" + n + ";\n";
			arguments += ", " + type + " t" + n + " [[texture(" + n + ")]], sampler s" + n + " [[sampler(" + n + ")]]";
			values += (values.empty() ? "" : ", ") + ("t" + n) + ", s" + n;
		}

	std::string level = IMPLICIT_LEVEL;
	for(size_t at; (at = level.find(" LEVEL")) != std::string::npos;)
		level.replace(at, 6, vertex ? ", level(0.0)" : "");
	std::string out =
		PRELUDE + level + constants + "struct Textures\n{\n" + resources + "};\nstruct Shader\n{\nconstant float4 * uniforms;\nTextures textures;\n";
	out += vertex ? "int gl_VertexID, gl_InstanceID;\nvec4 gl_Position;\n" : "vec4 gl_FragCoord;\n";
	out += members + "Shader(constant float4 * u, Textures t) : uniforms(u), textures(t) {}\n" + body + "};\n";
	out += "struct Varyings\n{\n\tfloat4 position [[position]];\n" + varyings + "};\n";
	const std::string create = "{\n\tShader s(uniforms, Textures{" + values + "});\n" + before;
	if(vertex)
	{
		if(!attributes.empty())
			out += "struct Attributes\n{\n" + attributes + "};\n";
		out += std::string("vertex Varyings vertexMain(") + (attributes.empty() ? "" : "Attributes in [[stage_in]], ")
			 + "uint id [[vertex_id]], uint instance [[instance_id]], constant float4 * uniforms [[buffer(0)]]" + arguments + ")\n" + create;
		// Rows are stored from the bottom in OpenGL and from the top in Metal, and the depth in clip space starts at -1 and at 0
		out +=
			"\ts.gl_VertexID = int(id);\n\ts.gl_InstanceID = int(instance);\n\ts.main();\n\tVaryings o;\n"
			"\to.position = float4(s.gl_Position.x, -s.gl_Position.y, (s.gl_Position.z + s.gl_Position.w) * 0.5, s.gl_Position.w);\n"
			+ after + "\treturn o;\n}\n";
		return out;
	}
	if(!targets.empty())
		out += "struct Targets\n{\n" + targets + "};\n";
	out += std::string("fragment ") + (targets.empty() ? "void" : "Targets")
		 + " fragmentMain(Varyings in [[stage_in]], constant float4 * uniforms [[buffer(0)]]" + arguments + ")\n" + create
		 + "\ts.gl_FragCoord = in.position;\n\ts.main();\n";
	return out + (targets.empty() ? "}\n" : "\tTargets o;\n" + after + "\treturn o;\n}\n");
}
}
