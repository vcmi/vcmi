/*
 * MetalGl.mm, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "MetalGl.h"
#include "../gl.h"
#include "MetalShader.h"
#include <array>
#include <cstring>
#include <map>
#import <CoreVideo/CoreVideo.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

namespace hd
{
namespace metal
{
// Objects are entries of these lists, their OpenGL names are the indices. 0 is never used
struct Texture
{
	id<MTLTexture> texture;
	id<MTLSamplerState> sampler; ///< Created on first use
	id pixels; ///< The CVPixelBuffer of metal_texture()
	GLenum format = 0;
	GLint filter[2] = {GL_NEAREST_MIPMAP_LINEAR, GL_LINEAR}, wrap[3] = {GL_REPEAT, GL_REPEAT, GL_REPEAT}; ///< min, mag; s, t, r
	GLint compare = 0; ///< Comparison function, only for sampler objects
	float anisotropy = 1;
	bool used = false;
};
struct Attachment
{
	GLuint texture = 0;
	int layer = 0;
	bool clear = false; ///< Before the next draw call
	float value[4] = {};
};
struct Framebuffer
{
	Attachment color[8], depth;
	int n = 1; ///< Enabled color attachments
	bool used = false;
};
struct Buffer
{
	id<MTLBuffer> buffer;
	bool used = false;
};
struct VertexArray
{
	struct Attribute
	{
		bool enabled = false;
		int size = 4, stride = 0, divisor = 0;
		size_t at = 0;
		GLuint buffer = 0;
	} attributes[16];
	GLuint elements = 0;
	bool used = false;
};
struct Shader
{
	std::string source;
	bool vertex = false, used = false;
};
struct Program
{
	GLuint shaders[2] = {}; ///< Vertex, fragment
	id<MTLFunction> functions[2];
	MetalLayout layout;
	std::vector<std::array<float, 4>> values; ///< Of the uniforms
	std::vector<int> units; ///< Of the samplers
	std::map<std::vector<uint32_t>, id<MTLRenderPipelineState>> pipelines;
	std::string log;
	bool used = false;
};

static id<MTLDevice> s_device;
static id<MTLCommandQueue> s_queue;
static id<MTLCommandBuffer> s_commands;
static id<MTLRenderCommandEncoder> s_pass;
static id<MTLBlitCommandEncoder> s_copies;
static id<MTLRenderPipelineState> s_show; ///< See metal_copy()
static id<MTLTexture> s_empty[5]; ///< For samplers without a texture: 2D, array, 3D, integers, depth
static std::map<int, id<MTLDepthStencilState>> s_depth_states;
static std::vector<std::string> s_extensions;
static bool s_wide; ///< More than 64 bytes per pixel for all color attachments together
static size_t s_staged; ///< Bytes in buffers that wait for the current commands

static std::vector<Texture> s_textures, s_samplers;
static std::vector<Framebuffer> s_framebuffers;
static std::vector<Buffer> s_buffers;
static std::vector<VertexArray> s_arrays;
static std::vector<Shader> s_shaders;
static std::vector<Program> s_programs;

// State of the context
static GLuint s_units[32], s_unit_samplers[32], s_framebuffer, s_array, s_program, s_array_buffer, s_copy_buffer;
static int s_unit;
static GLsizei s_viewport[2];
static bool s_blend, s_depth_test, s_depth_write = true, s_offset;
static GLenum s_blend_func[4] = {GL_ONE, GL_ZERO, GL_ONE, GL_ZERO}, s_depth_func = GL_LESS;
static float s_offset_values[2];
static GLenum s_error;

template<class T>
static void create(std::vector<T> & list, GLsizei n, GLuint * names)
{
	for(int i = 0; i < n; i++)
	{
		size_t at = 1;
		while(at < list.size() && list[at].used)
			at++;
		if(at >= list.size())
			list.resize(at + 1);
		list[at] = T();
		list[at].used = true;
		names[i] = at;
	}
}
template<class T>
static void destroy(std::vector<T> & list, GLsizei n, const GLuint * names) // Commands keep what they need
{
	for(int i = 0; i < n; i++)
		if(names[i] && names[i] < list.size())
			list[names[i]] = T();
}

static id<MTLCommandBuffer> commands()
{
	if(!s_commands)
		s_commands = [s_queue commandBuffer];
	return s_commands;
}
static void end_encoder()
{
	[s_pass endEncoding];
	[s_copies endEncoding];
	s_pass = nil;
	s_copies = nil;
}
static id<MTLBlitCommandEncoder> copies()
{
	if(!s_copies)
	{
		end_encoder();
		s_copies = [commands() blitCommandEncoder];
	}
	return s_copies;
}
static id<MTLBuffer> staging(const void * data, size_t size)
{
	if((s_staged += size) > 64 << 20) // Limits the memory while a map is loaded
	{
		end_encoder();
		[s_commands commit];
		s_commands = nil;
		s_staged = size;
	}
	return [s_device newBufferWithBytes:data length:size options:MTLResourceStorageModeShared];
}

// Formats
struct Format
{
	MTLPixelFormat metal;
	int bytes; ///< Of a pixel
};
static Format pixel_format(GLenum f)
{
	switch(f)
	{
		case GL_R8: return {MTLPixelFormatR8Unorm, 1};
		case GL_RG8: return {MTLPixelFormatRG8Unorm, 2};
		case GL_RGB8: // There is none with three channels
		case GL_RGBA8: return {MTLPixelFormatRGBA8Unorm, 4};
		case GL_RGB10_A2: return {MTLPixelFormatRGB10A2Unorm, 4};
		case GL_R11F_G11F_B10F: return {MTLPixelFormatRG11B10Float, 4};
		case GL_R16F: return {MTLPixelFormatR16Float, 2};
		case GL_RG16F: return {MTLPixelFormatRG16Float, 4};
		case GL_RGBA16F: return {MTLPixelFormatRGBA16Float, 8};
		case GL_RGBA16UI: return {MTLPixelFormatRGBA16Uint, 8};
		case GL_R32F: return {MTLPixelFormatR32Float, 4};
		case GL_RG32F: return {MTLPixelFormatRG32Float, 8};
		case GL_RGBA32F: return {MTLPixelFormatRGBA32Float, 16};
		case GL_DEPTH_COMPONENT32F: return {MTLPixelFormatDepth32Float, 4};
	}
	return {MTLPixelFormatInvalid, 0};
}
/// Pixels as the texture needs them; data itself or converted in place of tmp
static const void * convert(GLenum format, const void * data, size_t pixels, std::vector<uint8_t> & tmp)
{
	if(format == GL_RGB8)
	{
		tmp.resize(pixels * 4);
		const auto * from = static_cast<const uint8_t *>(data);
		for(size_t i = 0; i < pixels; i++)
		{
			std::memcpy(&tmp[i * 4], from + i * 3, 3);
			tmp[i * 4 + 3] = 255;
		}
		return tmp.data();
	}
	if(format == GL_R16F || format == GL_RGBA16F) // Always from 32 bit
	{
		const size_t n = pixels * (format == GL_R16F ? 1 : 4);
		tmp.resize(n * 2);
		for(size_t i = 0; i < n; i++)
		{
			const __fp16 half = static_cast<const float *>(data)[i];
			std::memcpy(&tmp[i * 2], &half, 2);
		}
		return tmp.data();
	}
	return data;
}

static MTLSamplerAddressMode address_mode(GLint wrap)
{
	return wrap == GL_REPEAT ? MTLSamplerAddressModeRepeat : MTLSamplerAddressModeClampToEdge; // GL_CLAMP_TO_BORDER: see sampler2DBorder
}
static id<MTLSamplerState> sampler_state(Texture & t)
{
	if(!t.sampler)
	{
		MTLSamplerDescriptor * d = [MTLSamplerDescriptor new];
		const bool nearest = t.filter[0] == GL_NEAREST || t.filter[0] == GL_NEAREST_MIPMAP_NEAREST || t.filter[0] == GL_NEAREST_MIPMAP_LINEAR;
		d.minFilter = nearest ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
		d.magFilter = t.filter[1] == GL_NEAREST ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
		d.mipFilter = t.filter[0] == GL_NEAREST || t.filter[0] == GL_LINEAR ? MTLSamplerMipFilterNotMipmapped
					: t.filter[0] == GL_LINEAR_MIPMAP_LINEAR || t.filter[0] == GL_NEAREST_MIPMAP_LINEAR ? MTLSamplerMipFilterLinear : MTLSamplerMipFilterNearest;
		d.sAddressMode = address_mode(t.wrap[0]);
		d.tAddressMode = address_mode(t.wrap[1]);
		d.rAddressMode = address_mode(t.wrap[2]);
		d.maxAnisotropy = std::max(1, std::min(16, (int)t.anisotropy));
		if(t.compare) // The shader filters, see sampler2DShadow
		{
			d.compareFunction = MTLCompareFunctionLessEqual;
			d.minFilter = d.magFilter = MTLSamplerMinMagFilterNearest;
		}
		t.sampler = [s_device newSamplerStateWithDescriptor:d];
	}
	return t.sampler;
}

// Render passes. They start with the first draw call and end when something else is needed
static Framebuffer & framebuffer()
{
	return s_framebuffers[s_framebuffer];
}
/// covered: the old colors don't have to be loaded
static bool begin_pass(bool covered)
{
	if(s_pass)
		return true;
	end_encoder();
	@autoreleasepool
	{
		Framebuffer & f = framebuffer();
		MTLRenderPassDescriptor * d = [MTLRenderPassDescriptor renderPassDescriptor];
		const auto attach = [&](MTLRenderPassAttachmentDescriptor * to, Attachment & a)
		{
			to.texture = s_textures[a.texture].texture;
			to.slice = a.layer;
			to.loadAction = a.clear ? MTLLoadActionClear : covered && &a != &f.depth ? MTLLoadActionDontCare : MTLLoadActionLoad;
			to.storeAction = MTLStoreActionStore;
			a.clear = false;
		};
		bool any = false;
		for(int i = 0; i < f.n; i++)
			if(Attachment & a = f.color[i]; a.texture)
			{
				d.colorAttachments[i].clearColor = MTLClearColorMake(a.value[0], a.value[1], a.value[2], a.value[3]);
				attach(d.colorAttachments[i], a);
				any = true;
			}
		if(f.depth.texture)
		{
			d.depthAttachment.clearDepth = f.depth.value[0];
			attach(d.depthAttachment, f.depth);
			any = true;
		}
		if(any)
			s_pass = [commands() renderCommandEncoderWithDescriptor:d];
	}
	return s_pass != nil;
}
/// Call before the framebuffer or its attachments change
static void end_pass()
{
	if(s_framebuffer)
	{
		const Framebuffer & f = framebuffer();
		bool clear = f.depth.clear && f.depth.texture;
		for(int i = 0; i < f.n; i++)
			clear = clear || (f.color[i].clear && f.color[i].texture);
		if(clear) // Without any draw calls
		{
			end_encoder();
			begin_pass(false);
		}
	}
	[s_pass endEncoding];
	s_pass = nil;
}

static MTLBlendFactor blend_factor(GLenum f)
{
	switch(f)
	{
		case GL_ONE: return MTLBlendFactorOne;
		case GL_SRC_ALPHA: return MTLBlendFactorSourceAlpha;
		case GL_ONE_MINUS_SRC_ALPHA: return MTLBlendFactorOneMinusSourceAlpha;
		default: return MTLBlendFactorZero;
	}
}
static MTLPixelFormat attached_format(const Attachment & a)
{
	return a.texture ? s_textures[a.texture].texture.pixelFormat : MTLPixelFormatInvalid;
}

static id<MTLRenderPipelineState> pipeline(Program & p)
{
	const Framebuffer & f = framebuffer();
	const VertexArray & v = s_arrays[s_array];
	std::vector<uint32_t> key = {(uint32_t)attached_format(f.depth), (uint32_t)s_blend};
	for(int i = 0; i < f.n; i++)
		key.push_back((uint32_t)attached_format(f.color[i]));
	if(s_blend)
		key.insert(key.end(), s_blend_func, s_blend_func + 4);
	for(int i = 0; i < 16; i++)
		if(p.layout.attributes >> i & 1)
			key.insert(key.end(), {(uint32_t)v.attributes[i].size, (uint32_t)v.attributes[i].stride, (uint32_t)(v.attributes[i].at % v.attributes[i].stride), (uint32_t)v.attributes[i].divisor});
	if(const auto it = p.pipelines.find(key); it != p.pipelines.end())
		return it->second;

	auto & made = p.pipelines[key];
	@autoreleasepool
	{
		MTLRenderPipelineDescriptor * d = [MTLRenderPipelineDescriptor new];
		d.vertexFunction = p.functions[0];
		d.fragmentFunction = p.functions[1];
		d.depthAttachmentPixelFormat = attached_format(f.depth);
		for(int i = 0; i < f.n; i++)
		{
			MTLRenderPipelineColorAttachmentDescriptor * c = d.colorAttachments[i];
			c.pixelFormat = attached_format(f.color[i]);
			c.blendingEnabled = s_blend && c.pixelFormat != MTLPixelFormatInvalid;
			c.sourceRGBBlendFactor = blend_factor(s_blend_func[0]);
			c.destinationRGBBlendFactor = blend_factor(s_blend_func[1]);
			c.sourceAlphaBlendFactor = blend_factor(s_blend_func[2]);
			c.destinationAlphaBlendFactor = blend_factor(s_blend_func[3]);
		}
		if(p.layout.attributes)
		{
			MTLVertexDescriptor * w = [MTLVertexDescriptor vertexDescriptor];
			for(int i = 0; i < 16; i++)
				if(p.layout.attributes >> i & 1)
				{
					const VertexArray::Attribute & a = v.attributes[i];
					w.attributes[i].format = static_cast<MTLVertexFormat>(MTLVertexFormatFloat + a.size - 1);
					w.attributes[i].offset = a.at % a.stride;
					w.attributes[i].bufferIndex = i + 1;
					w.layouts[i + 1].stride = a.stride;
					w.layouts[i + 1].stepFunction = a.divisor ? MTLVertexStepFunctionPerInstance : MTLVertexStepFunctionPerVertex;
					w.layouts[i + 1].stepRate = std::max(1, a.divisor);
				}
			d.vertexDescriptor = w;
		}
		NSError * error = nil;
		made = [s_device newRenderPipelineStateWithDescriptor:d error:&error];
		if(!made)
		{
			hdlog("Metal: no pipeline: %s", error.localizedDescription.UTF8String);
			g_gl_failed = true;
		}
	}
	return made;
}

/// Whether a texture can be bound to a sampler of the given kind, see s_empty
static bool fits(id<MTLTexture> t, int kind)
{
	const MTLTextureType type = kind == 1 ? MTLTextureType2DArray : kind == 2 ? MTLTextureType3D : MTLTextureType2D;
	return t && t.textureType == type && (t.pixelFormat == MTLPixelFormatRGBA16Uint) == (kind == 3) && (t.pixelFormat == MTLPixelFormatDepth32Float) == (kind == 4);
}

/// Everything before a draw call. covered: the whole viewport is drawn
static bool prepare(bool covered)
{
	if(!s_program || !s_framebuffer)
		return false;
	Program & p = s_programs[s_program];
	const id<MTLRenderPipelineState> state = pipeline(p);
	const id<MTLTexture> first = s_textures[framebuffer().color[0].texture].texture;
	covered = covered && !s_blend && !s_depth_test && first.width == (NSUInteger)s_viewport[0] && first.height == (NSUInteger)s_viewport[1];
	if(!state || !begin_pass(covered))
		return false;
	[s_pass setRenderPipelineState:state];
	[s_pass setViewport:MTLViewport{0, 0, (double)s_viewport[0], (double)s_viewport[1], 0, 1}];

	const bool test = s_depth_test && framebuffer().depth.texture;
	const MTLCompareFunction compare = !test ? MTLCompareFunctionAlways : s_depth_func == GL_GREATER ? MTLCompareFunctionGreater : MTLCompareFunctionLess;
	const bool write = test && s_depth_write;
	auto & depth = s_depth_states[(int)compare * 2 + write];
	if(!depth)
	{
		MTLDepthStencilDescriptor * d = [MTLDepthStencilDescriptor new];
		d.depthCompareFunction = compare;
		d.depthWriteEnabled = write;
		depth = [s_device newDepthStencilStateWithDescriptor:d];
	}
	[s_pass setDepthStencilState:depth];
	[s_pass setDepthBias:s_offset ? s_offset_values[1] : 0 slopeScale:s_offset ? s_offset_values[0] : 0 clamp:0];

	if(const size_t size = p.values.size() * 16; size && size <= 4096)
	{
		[s_pass setVertexBytes:p.values.data() length:size atIndex:0];
		[s_pass setFragmentBytes:p.values.data() length:size atIndex:0];
	}
	else if(size)
	{
		const id<MTLBuffer> b = [s_device newBufferWithBytes:p.values.data() length:size options:MTLResourceStorageModeShared];
		[s_pass setVertexBuffer:b offset:0 atIndex:0];
		[s_pass setFragmentBuffer:b offset:0 atIndex:0];
	}

	for(const auto & s : p.layout.samplers)
		for(int i = s.at; i < s.at + s.count; i++)
		{
			const int unit = p.units[i], kind = s.type == "sampler2DArray" ? 1 : s.type == "sampler3D" ? 2 : s.type == "usampler2D" ? 3 : s.type == "sampler2DShadow" ? 4 : 0;
			Texture & t = s_textures[s_units[unit]];
			Texture & how = s_unit_samplers[unit] ? s_samplers[s_unit_samplers[unit]] : t;
			const id<MTLTexture> texture = fits(t.texture, kind) ? t.texture : s_empty[kind];
			const id<MTLSamplerState> sampler = sampler_state(how);
			[s_pass setVertexTexture:texture atIndex:i];
			[s_pass setFragmentTexture:texture atIndex:i];
			[s_pass setVertexSamplerState:sampler atIndex:i];
			[s_pass setFragmentSamplerState:sampler atIndex:i];
		}

	for(int i = 0; i < 16; i++)
		if(p.layout.attributes >> i & 1)
		{
			const VertexArray::Attribute & a = s_arrays[s_array].attributes[i];
			if(!a.enabled || !s_buffers[a.buffer].buffer)
				return false;
			[s_pass setVertexBuffer:s_buffers[a.buffer].buffer offset:a.at - a.at % a.stride atIndex:i + 1];
		}
	return true;
}
static MTLPrimitiveType primitive(GLenum mode)
{
	return mode == GL_TRIANGLE_STRIP ? MTLPrimitiveTypeTriangleStrip : MTLPrimitiveTypeTriangle;
}

// OpenGL functions
static void ActiveTexture(GLenum unit)
{
	s_unit = unit - GL_TEXTURE0;
}
static void BindTexture(GLenum, GLuint t)
{
	s_units[s_unit] = t;
}
static void BindSampler(GLuint unit, GLuint s)
{
	s_unit_samplers[unit] = s;
}
static void BindFramebuffer(GLenum, GLuint f)
{
	if(f == s_framebuffer)
		return;
	end_pass();
	s_framebuffer = f;
}
static void BindVertexArray(GLuint a)
{
	s_array = a;
}
static void BindBuffer(GLenum target, GLuint b)
{
	(target == GL_ELEMENT_ARRAY_BUFFER ? s_arrays[s_array].elements : target == GL_ARRAY_BUFFER ? s_array_buffer : s_copy_buffer) = b;
}
static Buffer & bound_buffer(GLenum target)
{
	return s_buffers[target == GL_ELEMENT_ARRAY_BUFFER ? s_arrays[s_array].elements : target == GL_ARRAY_BUFFER ? s_array_buffer : s_copy_buffer];
}
static void BufferSubData(GLenum target, GLintptr at, GLsizeiptr n, const void * data)
{
	if(n < 1)
		return;
	const id<MTLBuffer> from = staging(data, n); // Can start new commands
	[copies() copyFromBuffer:from sourceOffset:0 toBuffer:bound_buffer(target).buffer destinationOffset:at size:n];
}
static void BufferData(GLenum target, GLsizeiptr n, const void * data, GLenum)
{
	bound_buffer(target).buffer = [s_device newBufferWithLength:std::max<GLsizeiptr>(n, 4) options:MTLResourceStorageModePrivate];
	if(data)
		BufferSubData(target, 0, n, data);
}
static void GenBuffers(GLsizei n, GLuint * b)
{
	create(s_buffers, n, b);
}
static void GenFramebuffers(GLsizei n, GLuint * f)
{
	create(s_framebuffers, n, f);
}
static void GenSamplers(GLsizei n, GLuint * s)
{
	create(s_samplers, n, s);
}
static void GenTextures(GLsizei n, GLuint * t)
{
	create(s_textures, n, t);
}
static void GenVertexArrays(GLsizei n, GLuint * a)
{
	create(s_arrays, n, a);
}
static void DeleteFramebuffers(GLsizei n, const GLuint * f)
{
	for(int i = 0; i < n; i++)
		if(f[i] && f[i] == s_framebuffer)
			BindFramebuffer(GL_FRAMEBUFFER, 0);
	destroy(s_framebuffers, n, f);
}
static void DeleteTextures(GLsizei n, const GLuint * t)
{
	for(int i = 0; i < n; i++)
		if(t[i])
		{
			for(Framebuffer & f : s_framebuffers)
			{
				bool attached = f.depth.texture == t[i];
				for(const Attachment & a : f.color)
					attached = attached || a.texture == t[i];
				if(!attached)
					continue;
				if(&f == &framebuffer())
					end_pass();
				for(Attachment & a : f.color)
					if(a.texture == t[i])
						a = Attachment();
				if(f.depth.texture == t[i])
					f.depth = Attachment();
			}
			for(GLuint & u : s_units)
				if(u == t[i])
					u = 0;
		}
	destroy(s_textures, n, t);
}

static Texture & bound_texture()
{
	return s_textures[s_units[s_unit]];
}
static void storage(MTLTextureType type, GLsizei levels, GLenum format, GLsizei w, GLsizei h, GLsizei depth, GLsizei layers)
{
	Texture & t = bound_texture();
	if(format == GL_RGBA32F && type == MTLTextureType2D && !s_wide)
		format = GL_RGBA16F; // Six of them are used as color attachments together, see waves.cpp
	t.format = format;
	MTLTextureDescriptor * d = [MTLTextureDescriptor new];
	d.textureType = type;
	d.pixelFormat = pixel_format(format).metal;
	d.width = w;
	d.height = h;
	d.depth = depth;
	d.arrayLength = layers;
	d.mipmapLevelCount = levels;
	d.storageMode = MTLStorageModePrivate;
	d.usage = MTLTextureUsageShaderRead | (type == MTLTextureType3D ? 0 : MTLTextureUsageRenderTarget);
	t.texture = [s_device newTextureWithDescriptor:d];
	if(!t.texture)
		s_error = GL_OUT_OF_MEMORY;
}
static void TexStorage2D(GLenum, GLsizei levels, GLenum format, GLsizei w, GLsizei h)
{
	storage(MTLTextureType2D, levels, format, w, h, 1, 1);
}
static void TexStorage3D(GLenum target, GLsizei levels, GLenum format, GLsizei w, GLsizei h, GLsizei d)
{
	const bool array = target == GL_TEXTURE_2D_ARRAY;
	storage(array ? MTLTextureType2DArray : MTLTextureType3D, levels, format, w, h, array ? 1 : d, array ? d : 1);
}
static void TexSubImage3D(GLenum target, GLint level, GLint x, GLint y, GLint z, GLsizei w, GLsizei h, GLsizei d, GLenum, GLenum, const void * data)
{
	const Texture & t = bound_texture();
	if(!t.texture || w < 1 || h < 1 || d < 1)
		return;
	const size_t row = (size_t)w * pixel_format(t.format).bytes, image = row * h;
	std::vector<uint8_t> tmp;
	const id<MTLBuffer> from = staging(convert(t.format, data, (size_t)w * h * d, tmp), image * d);
	const bool array = target != GL_TEXTURE_3D;
	for(int i = 0; i < (array ? d : 1); i++)
		[copies() copyFromBuffer:from
					sourceOffset:image * i
			   sourceBytesPerRow:row
			 sourceBytesPerImage:image
					  sourceSize:MTLSizeMake(w, h, array ? 1 : d)
					   toTexture:t.texture
				destinationSlice:array ? z + i : 0
				destinationLevel:level
			   destinationOrigin:MTLOriginMake(x, y, array ? 0 : z)];
}
static void TexSubImage2D(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum type, const void * data)
{
	TexSubImage3D(target, level, x, y, 0, w, h, 1, f, type, data);
}
static void parameter(Texture & t, GLenum name, float value)
{
	t.sampler = nil;
	switch(name)
	{
		case GL_TEXTURE_MIN_FILTER: t.filter[0] = value; break;
		case GL_TEXTURE_MAG_FILTER: t.filter[1] = value; break;
		case GL_TEXTURE_WRAP_S: t.wrap[0] = value; break;
		case GL_TEXTURE_WRAP_T: t.wrap[1] = value; break;
		case GL_TEXTURE_WRAP_R: t.wrap[2] = value; break;
		case GL_TEXTURE_MAX_ANISOTROPY: t.anisotropy = value; break;
		case GL_TEXTURE_COMPARE_FUNC: t.compare = value; break;
	}
}
static void TexParameteri(GLenum, GLenum name, GLint value)
{
	parameter(bound_texture(), name, value);
}
static void TexParameterf(GLenum, GLenum name, GLfloat value)
{
	parameter(bound_texture(), name, value);
}
static void TexParameterfv(GLenum, GLenum, const GLfloat *) {} // Border color, always white
static void SamplerParameteri(GLuint s, GLenum name, GLint value)
{
	parameter(s_samplers[s], name, value);
}
static void GenerateMipmap(GLenum)
{
	end_pass();
	if(const id<MTLTexture> t = bound_texture().texture; t.mipmapLevelCount > 1)
		[copies() generateMipmapsForTexture:t];
}
static void GetTexLevelParameteriv(GLenum, GLint level, GLenum name, GLint * value)
{
	const id<MTLTexture> t = bound_texture().texture;
	*value = std::max<int>(1, (int)(name == GL_TEXTURE_WIDTH ? t.width : t.height) >> level) * (t != nil);
}
static void PixelStorei(GLenum, GLint) {} // Rows always follow each other without gaps

static Attachment & attachment(GLenum at)
{
	return at == GL_DEPTH_ATTACHMENT || at == GL_DEPTH ? framebuffer().depth : framebuffer().color[at - GL_COLOR_ATTACHMENT0];
}
static void FramebufferTextureLayer(GLenum, GLenum at, GLuint texture, GLint, GLint layer)
{
	Attachment & a = attachment(at);
	if(a.texture == texture && a.layer == layer)
		return;
	end_pass();
	a = Attachment();
	a.texture = texture;
	a.layer = layer;
}
static void FramebufferTexture2D(GLenum f, GLenum at, GLenum, GLuint texture, GLint level)
{
	FramebufferTextureLayer(f, at, texture, level, 0);
}
static void DrawBuffers(GLsizei n, const GLenum *)
{
	if(framebuffer().n != n)
		end_pass();
	framebuffer().n = n;
}
static GLenum CheckFramebufferStatus(GLenum)
{
	return GL_FRAMEBUFFER_COMPLETE; // pipeline() checks the formats
}
static void ClearBufferfv(GLenum what, GLint i, const GLfloat * value)
{
	if(s_pass)
		end_pass();
	Attachment & a = attachment(what == GL_DEPTH ? GL_DEPTH : GL_COLOR_ATTACHMENT0 + i);
	a.clear = true;
	std::copy_n(value, what == GL_DEPTH ? 1 : 4, a.value);
}

static void set_state(GLenum what, bool on)
{
	switch(what)
	{
		case GL_BLEND: s_blend = on; break;
		case GL_DEPTH_TEST: s_depth_test = on; break;
		case GL_POLYGON_OFFSET_FILL: s_offset = on; break;
	}
}
static void Enable(GLenum what)
{
	set_state(what, true);
}
static void Disable(GLenum what)
{
	set_state(what, false);
}
static void BlendFuncSeparate(GLenum source, GLenum target, GLenum source_alpha, GLenum target_alpha)
{
	const GLenum f[4] = {source, target, source_alpha, target_alpha};
	std::copy_n(f, 4, s_blend_func);
}
static void BlendFunc(GLenum source, GLenum target)
{
	BlendFuncSeparate(source, target, source, target);
}
static void DepthFunc(GLenum f)
{
	s_depth_func = f;
}
static void DepthMask(GLboolean on)
{
	s_depth_write = on;
}
static void PolygonOffset(GLfloat factor, GLfloat units)
{
	s_offset_values[0] = factor;
	s_offset_values[1] = units;
}
static void Viewport(GLint, GLint, GLsizei w, GLsizei h) // Always starts at 0, 0
{
	s_viewport[0] = w;
	s_viewport[1] = h;
}

static void EnableVertexAttribArray(GLuint i)
{
	s_arrays[s_array].attributes[i].enabled = true;
}
static void VertexAttribDivisor(GLuint i, GLuint divisor)
{
	s_arrays[s_array].attributes[i].divisor = divisor;
}
static void VertexAttribPointer(GLuint i, GLint size, GLenum, GLboolean, GLsizei stride, const void * at) // Always floats
{
	VertexArray::Attribute & a = s_arrays[s_array].attributes[i];
	a.size = size;
	a.stride = stride;
	a.at = reinterpret_cast<size_t>(at);
	a.buffer = s_array_buffer;
}
static void DrawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei n)
{
	// Three vertices without attributes are the triangle of fs_pass()
	if(count > 0 && n > 0 && prepare(count == 3 && n == 1 && !s_programs[s_program].layout.attributes))
		[s_pass drawPrimitives:primitive(mode) vertexStart:first vertexCount:count instanceCount:n];
}
static void DrawArrays(GLenum mode, GLint first, GLsizei count)
{
	DrawArraysInstanced(mode, first, count, 1);
}
static void DrawElementsInstanced(GLenum mode, GLsizei count, GLenum, const void * at, GLsizei n) // Always 32 bit
{
	if(count > 0 && n > 0 && prepare(false))
		[s_pass drawIndexedPrimitives:primitive(mode)
						   indexCount:count
							indexType:MTLIndexTypeUInt32
						  indexBuffer:s_buffers[s_arrays[s_array].elements].buffer
					indexBufferOffset:reinterpret_cast<size_t>(at)
						instanceCount:n];
}

static GLuint CreateShader(GLenum type)
{
	GLuint s = 0;
	create(s_shaders, 1, &s);
	s_shaders[s].vertex = type == GL_VERTEX_SHADER;
	return s;
}
static void ShaderSource(GLuint s, GLsizei n, const GLchar * const * text, const GLint *)
{
	for(int i = 0; i < n; i++)
		s_shaders[s].source += text[i];
}
static void CompileShader(GLuint) {} // LinkProgram() does it, both stages have to know their common inputs
static void GetShaderiv(GLuint, GLenum, GLint * value)
{
	*value = GL_TRUE;
}
static void GetShaderInfoLog(GLuint, GLsizei size, GLsizei *, GLchar * log)
{
	if(size > 0)
		*log = 0;
}
static void DeleteShader(GLuint s)
{
	destroy(s_shaders, 1, &s);
}
static GLuint CreateProgram()
{
	GLuint p = 0;
	create(s_programs, 1, &p);
	return p;
}
static void DeleteProgram(GLuint p)
{
	destroy(s_programs, 1, &p);
}
static void AttachShader(GLuint p, GLuint s)
{
	s_programs[p].shaders[s_shaders[s].vertex ? 0 : 1] = s;
}
static void LinkProgram(GLuint program)
{
	Program & p = s_programs[program];
	for(int i = 0; i < 2; i++)
		@autoreleasepool
		{
			NSError * error = nil;
			const std::string source = metal_shader(s_shaders[p.shaders[i]].source, i == 0, p.layout);
			MTLCompileOptions * options = [MTLCompileOptions new];
			if(@available(iOS 12.0, macOS 10.14, *))
				options.languageVersion = MTLLanguageVersion2_1; // The same on all devices
			const id<MTLLibrary> library = [s_device newLibraryWithSource:@(source.c_str()) options:options error:&error];
			p.functions[i] = [library newFunctionWithName:i ? @"fragmentMain" : @"vertexMain"];
			if(!p.functions[i])
				p.log += error ? error.localizedDescription.UTF8String : "No entry point";
		}
	p.values.resize(std::max(p.layout.slots, 1)); // Metal expects the buffer even if there are no uniforms
	p.units.resize(p.layout.textures);
}
static void GetProgramiv(GLuint p, GLenum, GLint * value)
{
	*value = s_programs[p].functions[0] && s_programs[p].functions[1];
}
static void GetProgramInfoLog(GLuint p, GLsizei size, GLsizei *, GLchar * log)
{
	snprintf(log, size, "%s", s_programs[p].log.c_str());
}
static void UseProgram(GLuint p)
{
	s_program = p;
}

constexpr int SAMPLER = 1 << 16; ///< Locations of samplers start here, below are the slots of the other uniforms
static GLint GetUniformLocation(GLuint p, const GLchar * name)
{
	std::string base = name;
	int i = 0;
	if(const size_t at = base.find('['); at != std::string::npos)
	{
		i = atoi(name + at + 1);
		base.resize(at);
	}
	for(const auto & u : s_programs[p].layout.uniforms)
		if(u.name == base && i < u.count)
			return u.at + i;
	for(const auto & u : s_programs[p].layout.samplers)
		if(u.name == base && i < u.count)
			return SAMPLER + u.at + i;
	return -1;
}
static void set(GLint at, const void * data, size_t bytes)
{
	std::vector<std::array<float, 4>> & v = s_programs[s_program].values;
	if(at >= 0 && at < (int)v.size())
		std::memcpy(&v[at], data, std::min(bytes, (v.size() - at) * 16));
}
static void Uniform1i(GLint at, GLint x)
{
	if(at >= SAMPLER)
		s_programs[s_program].units[at - SAMPLER] = x;
	else
		set(at, &x, 4);
}
static void Uniform4i(GLint at, GLint x, GLint y, GLint z, GLint w)
{
	const GLint v[4] = {x, y, z, w};
	set(at, v, 16);
}
static void Uniform4f(GLint at, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
	const float v[4] = {x, y, z, w};
	set(at, v, 16);
}
static void Uniform1f(GLint at, GLfloat x)
{
	Uniform4f(at, x, 0, 0, 0);
}
static void Uniform2f(GLint at, GLfloat x, GLfloat y)
{
	Uniform4f(at, x, y, 0, 0);
}
static void Uniform3f(GLint at, GLfloat x, GLfloat y, GLfloat z)
{
	Uniform4f(at, x, y, z, 0);
}
static void Uniform4fv(GLint at, GLsizei n, const GLfloat * v)
{
	set(at, v, (size_t)n * 16);
}
static void UniformMatrix4fv(GLint at, GLsizei n, GLboolean transpose, const GLfloat * v)
{
	float turned[16];
	for(int i = 0; i < 16; i++)
		turned[i] = v[i % 4 * 4 + i / 4];
	set(at, transpose ? turned : v, (size_t)n * 64);
}

static GLenum GetError()
{
	const GLenum e = s_error;
	s_error = GL_NO_ERROR;
	return e;
}
static void GetIntegerv(GLenum what, GLint * value)
{
	switch(what)
	{
		case GL_MAJOR_VERSION: *value = 3; break;
		case GL_MINOR_VERSION: *value = 2; break;
		case GL_MAX_DRAW_BUFFERS: *value = 8; break;
		case GL_NUM_EXTENSIONS: *value = (GLint)s_extensions.size(); break;
		case GL_CURRENT_PROGRAM: *value = s_program; break;
		default: *value = 0;
	}
}
static const GLubyte * GetString(GLenum what)
{
	return reinterpret_cast<const GLubyte *>(what == GL_VERSION ? "OpenGL ES 3.2 with Metal" : s_device.name.UTF8String);
}
static const GLubyte * GetStringi(GLenum, GLuint i)
{
	return reinterpret_cast<const GLubyte *>(s_extensions[i].c_str());
}
}

bool metal_start(void * layer)
{
	using namespace metal;
	const id<MTLDevice> d = ((__bridge CAMetalLayer *)layer).device;
	if(s_device)
		return d == s_device;
	bool sufficient = false; // 40 bytes per pixel for all color attachments together, from the A11 on
	bool linear = false; // Filtering of 32 bit textures
#if TARGET_OS_IPHONE
	if(@available(iOS 13.0, *))
	{
		sufficient = [d supportsFamily:MTLGPUFamilyApple4];
		s_wide = [d supportsFamily:MTLGPUFamilyApple7];
	}
#else // Every Mac
	sufficient = s_wide = linear = true;
#endif
	if(@available(iOS 14.0, macOS 11.0, *))
		linear = d.supports32BitFloatFiltering;
	if(!d || !sufficient)
	{
		hdlog("Metal: %s is not sufficient", d ? d.name.UTF8String : "the device");
		return false;
	}

	s_device = d;
	s_queue = [d newCommandQueue];
	s_extensions = {"GL_EXT_float_blend", "GL_EXT_texture_filter_anisotropic"};
	if(linear)
		s_extensions.push_back("GL_OES_texture_float_linear");
	s_textures.resize(1);
	s_samplers.resize(1);
	s_framebuffers.resize(1);
	s_buffers.resize(1);
	s_arrays.resize(1);

	const MTLTextureType types[5] = {MTLTextureType2D, MTLTextureType2DArray, MTLTextureType3D, MTLTextureType2D, MTLTextureType2D};
	const MTLPixelFormat formats[5] = {MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA16Uint, MTLPixelFormatDepth32Float};
	for(int i = 0; i < 5; i++)
	{
		MTLTextureDescriptor * t = [MTLTextureDescriptor new];
		t.textureType = types[i];
		t.pixelFormat = formats[i];
		t.storageMode = MTLStorageModePrivate;
		s_empty[i] = [d newTextureWithDescriptor:t];
	}
	return true;
}

void * metal_function(const char * name)
{
	static const std::map<std::string, void *> functions = {
#define X(TYPE, NAME) {"gl" #NAME, reinterpret_cast<void *>(static_cast<PFNGL##TYPE##PROC>(metal::NAME))},
		HD_GL(X)
#undef X
	};
	const auto it = functions.find(name);
	return it == functions.end() ? nullptr : it->second;
}

void * metal_texture(int width, int height, uint32_t & name)
{
	using namespace metal;
	name = 0;
	NSDictionary * options = @{(id)kCVPixelBufferIOSurfacePropertiesKey: @{}, (id)kCVPixelBufferMetalCompatibilityKey: @YES};
	CVPixelBufferRef buffer = nullptr;
	CVPixelBufferCreate(nullptr, width, height, kCVPixelFormatType_32BGRA, (__bridge CFDictionaryRef)options, &buffer);
	const id pixels = CFBridgingRelease(buffer);
	if(!s_device || !pixels)
		return nullptr;

	MTLTextureDescriptor * d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:width height:height mipmapped:NO];
	d.usage = MTLTextureUsageRenderTarget;
	const id<MTLTexture> texture = [s_device newTextureWithDescriptor:d iosurface:CVPixelBufferGetIOSurface(buffer) plane:0];
	if(!texture)
		return nullptr;
	GenTextures(1, &name);
	s_textures[name].texture = texture;
	s_textures[name].pixels = pixels;
	return buffer;
}

void metal_delete(uint32_t texture)
{
	if(metal::s_device)
		metal::DeleteTextures(1, &texture);
}

bool metal_copy(uint32_t from, uint32_t to)
{
	using namespace metal;
	const auto exists = [](uint32_t t) { return t < s_textures.size() && s_textures[t].texture; };
	if(!s_device || !exists(from) || !exists(to))
		return false;
	end_pass();
	end_encoder();
	@autoreleasepool
	{
		if(!s_show) // A draw call because copies can't change the order of the channels
		{
			NSString * source = @"#include <metal_stdlib>\nusing namespace metal;\n"
								 "vertex float4 v(uint i [[vertex_id]]) { return float4(i == 1 ? 3.0 : -1.0, i == 2 ? 3.0 : -1.0, 0.0, 1.0); }\n"
								 "fragment float4 f(float4 p [[position]], texture2d<float> t [[texture(0)]]) { return t.read(uint2(p.xy)); }\n";
			const id<MTLLibrary> library = [s_device newLibraryWithSource:source options:nil error:nil];
			MTLRenderPipelineDescriptor * d = [MTLRenderPipelineDescriptor new];
			d.vertexFunction = [library newFunctionWithName:@"v"];
			d.fragmentFunction = [library newFunctionWithName:@"f"];
			d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
			s_show = [s_device newRenderPipelineStateWithDescriptor:d error:nil];
		}
		if(!s_show)
			return false;

		MTLRenderPassDescriptor * pass = [MTLRenderPassDescriptor renderPassDescriptor];
		pass.colorAttachments[0].texture = s_textures[to].texture;
		pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		pass.colorAttachments[0].storeAction = MTLStoreActionStore;
		const id<MTLRenderCommandEncoder> e = [commands() renderCommandEncoderWithDescriptor:pass];
		[e setRenderPipelineState:s_show];
		[e setFragmentTexture:s_textures[from].texture atIndex:0];
		[e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[e endEncoding];

		// The renderer of SDL has its own queue, which doesn't wait for this one.
		// ponytail: the processor is idle meanwhile; alternate between several surfaces if that costs too much
		const id<MTLCommandBuffer> last = s_commands;
		[last commit];
		s_commands = nil;
		s_staged = 0;
		[last waitUntilCompleted];
		if(last.error)
			hdlog("Metal: %s", last.error.localizedDescription.UTF8String);
		return !last.error;
	}
}
}
