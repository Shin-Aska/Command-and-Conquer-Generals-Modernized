/*
**	Copyright 2026 İlyas Akın
**	Additional terms under GNU GPL section 7 apply: see LICENSE.md.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
#include "LegacyRenderDispatch.h"
#include "SdlLegacyPipeline.h"
#include "SdlCreationLog.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
static void add_attribute(SdlVertexLayout &layout, unsigned int location, SDL_GPUVertexElementFormat format, unsigned int offset)
{
	const unsigned int at = layout.AttributeCount++;
	layout.Location[at] = location;
	layout.Format[at] = format;
	layout.Offset[at] = offset;
}

bool Sdl_Vertex_Layout(RenderUInt32 fvf, SdlVertexLayout &layout, std::string &refusal)
{
	memset(&layout, 0, sizeof(layout));
	unsigned int offset = 0;
	const RenderUInt32 position = fvf & D3DFVF_POSITION_MASK;
	if (position == D3DFVF_XYZ) {
		add_attribute(layout, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offset);
		offset += 12;
	}
	else if (position == D3DFVF_XYZRHW) {
		// Four floats, all read: the pretransformed program takes w from the vertex's RHW, which is
		// what makes its colours and coordinates interpolate with perspective.
		add_attribute(layout, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offset);
		offset += 16;
	}
	else {
		refusal = "a blend-weighted position (vertex blending)";
		return false;
	}
	if (fvf & D3DFVF_NORMAL) {
		add_attribute(layout, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offset);
		offset += 12;
	}
	if (fvf & D3DFVF_PSIZE) {
		offset += 4;	// not read: point sizes are refused elsewhere
	}
	if (fvf & D3DFVF_DIFFUSE) {
		add_attribute(layout, 2, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offset);
		offset += 4;
	}
	if (fvf & D3DFVF_SPECULAR) {
		// COLOR1, a D3DCOLOR like the diffuse, which the program swaps the same way.
		add_attribute(layout, 3, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offset);
		offset += 4;
	}
	const unsigned int sets = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
	static const SDL_GPUVertexElementFormat FLOATS[4] = { SDL_GPU_VERTEXELEMENTFORMAT_FLOAT,
		SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4 };
	for (unsigned int set = 0; set < sets; ++set) {
		// D3DFVF_TEXCOORDSIZEn: two bits per set, 0 two floats, 1 three, 2 four, 3 one.
		static const unsigned int COUNT_OF_BITS[4] = { 2, 3, 4, 1 };
		const unsigned int floats = COUNT_OF_BITS[(fvf >> (16 + set * 2)) & 3];
		// The program declares the first four sets, as two floats: a wider set gives its first two, a
		// one-float set its first and a zero.
		if (set < 4) {
			add_attribute(layout, 4 + set, FLOATS[floats - 1], offset);
		}
		offset += floats * 4;
	}
	layout.Stride = offset;
	return true;
}

//-------------------------------------------------------------------------------------------------
// The pipeline key.
//-------------------------------------------------------------------------------------------------

static bool blend_factor(RenderUInt32 value, uint8_t &out)
{
	switch (value) {
		case D3DBLEND_ZERO:				out = SDL_GPU_BLENDFACTOR_ZERO; return true;
		case D3DBLEND_ONE:				out = SDL_GPU_BLENDFACTOR_ONE; return true;
		case D3DBLEND_SRCCOLOR:			out = SDL_GPU_BLENDFACTOR_SRC_COLOR; return true;
		case D3DBLEND_INVSRCCOLOR:		out = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR; return true;
		case D3DBLEND_SRCALPHA:			out = SDL_GPU_BLENDFACTOR_SRC_ALPHA; return true;
		case D3DBLEND_INVSRCALPHA:		out = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA; return true;
		case D3DBLEND_DESTALPHA:		out = SDL_GPU_BLENDFACTOR_DST_ALPHA; return true;
		case D3DBLEND_INVDESTALPHA:		out = SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA; return true;
		case D3DBLEND_DESTCOLOR:		out = SDL_GPU_BLENDFACTOR_DST_COLOR; return true;
		case D3DBLEND_INVDESTCOLOR:		out = SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR; return true;
		case D3DBLEND_SRCALPHASAT:		out = SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE; return true;
		case D3DBLEND_BLENDFACTOR:		out = SDL_GPU_BLENDFACTOR_CONSTANT_COLOR; return true;
		case D3DBLEND_INVBLENDFACTOR:	out = SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR; return true;
		default: return false;
	}
}

static bool blend_operation(RenderUInt32 value, uint8_t &out)
{
	switch (value) {
		case D3DBLENDOP_ADD:			out = SDL_GPU_BLENDOP_ADD; return true;
		case D3DBLENDOP_SUBTRACT:		out = SDL_GPU_BLENDOP_SUBTRACT; return true;
		case D3DBLENDOP_REVSUBTRACT:	out = SDL_GPU_BLENDOP_REVERSE_SUBTRACT; return true;
		case D3DBLENDOP_MIN:			out = SDL_GPU_BLENDOP_MIN; return true;
		case D3DBLENDOP_MAX:			out = SDL_GPU_BLENDOP_MAX; return true;
		default: return false;
	}
}

// A source and destination pair, with D3D9's two shorthands that set both from the source state.
static bool blend_pair(RenderUInt32 source, RenderUInt32 destination, uint8_t &source_out, uint8_t &destination_out)
{
	if (source == D3DBLEND_BOTHSRCALPHA) {
		source_out = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
		destination_out = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
		return true;
	}
	if (source == D3DBLEND_BOTHINVSRCALPHA) {
		source_out = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
		destination_out = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
		return true;
	}
	return blend_factor(source, source_out) && blend_factor(destination, destination_out);
}

static bool compare_operation(RenderUInt32 value, uint8_t &out)
{
	switch (value) {
		case D3DCMP_NEVER:			out = SDL_GPU_COMPAREOP_NEVER; return true;
		case D3DCMP_LESS:			out = SDL_GPU_COMPAREOP_LESS; return true;
		case D3DCMP_EQUAL:			out = SDL_GPU_COMPAREOP_EQUAL; return true;
		case D3DCMP_LESSEQUAL:		out = SDL_GPU_COMPAREOP_LESS_OR_EQUAL; return true;
		case D3DCMP_GREATER:		out = SDL_GPU_COMPAREOP_GREATER; return true;
		case D3DCMP_NOTEQUAL:		out = SDL_GPU_COMPAREOP_NOT_EQUAL; return true;
		case D3DCMP_GREATEREQUAL:	out = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL; return true;
		case D3DCMP_ALWAYS:			out = SDL_GPU_COMPAREOP_ALWAYS; return true;
		default: return false;
	}
}

static bool stencil_operation(RenderUInt32 value, uint8_t &out)
{
	switch (value) {
		case D3DSTENCILOP_KEEP:		out = SDL_GPU_STENCILOP_KEEP; return true;
		case D3DSTENCILOP_ZERO:		out = SDL_GPU_STENCILOP_ZERO; return true;
		case D3DSTENCILOP_REPLACE:	out = SDL_GPU_STENCILOP_REPLACE; return true;
		case D3DSTENCILOP_INCRSAT:	out = SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP; return true;
		case D3DSTENCILOP_DECRSAT:	out = SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP; return true;
		case D3DSTENCILOP_INVERT:	out = SDL_GPU_STENCILOP_INVERT; return true;
		case D3DSTENCILOP_INCR:		out = SDL_GPU_STENCILOP_INCREMENT_AND_WRAP; return true;
		case D3DSTENCILOP_DECR:		out = SDL_GPU_STENCILOP_DECREMENT_AND_WRAP; return true;
		default: return false;
	}
}

static float float_of(RenderUInt32 bits)
{
	float value;
	memcpy(&value, &bits, sizeof(value));
	return value;
}

// D3D9 measures the depth bias in depth values and SDL, as D3D11, in units of the depth buffer's
// resolution: 2^-24 for D24, and for D32F the same wherever the depth is in [0.5, 1), which is where
// a perspective scene's depths are.  dx11state.cpp scales the same way.
static const float DEPTH_BIAS_UNIT_SCALE = 16777216.0f;

bool Sdl_Pipeline_Key(const RenderUInt32 rs[256], D3DPRIMITIVETYPE primitive, SDL_GPUShader *vertex_shader,
	SDL_GPUShader *pixel_shader, RenderUInt32 fvf, uint32_t colour_format, uint32_t depth_format, SdlPipelineKey &key,
	std::string &refusal)
{
	SdlVertexLayout layout;
	return Sdl_Vertex_Layout(fvf, layout, refusal)
		&& Sdl_Pipeline_Key(rs, primitive, vertex_shader, pixel_shader, layout, colour_format, depth_format, key, refusal);
}

bool Sdl_Pipeline_Key(const RenderUInt32 rs[256], D3DPRIMITIVETYPE primitive, SDL_GPUShader *vertex_shader,
	SDL_GPUShader *pixel_shader, const SdlVertexLayout &layout, uint32_t colour_format, uint32_t depth_format,
	SdlPipelineKey &key, std::string &refusal)
{
	memset(&key, 0, sizeof(key));
	key.VertexShader = vertex_shader;
	key.PixelShader = pixel_shader;
	key.Layout = layout;
	key.ColourFormat = colour_format;
	key.DepthFormat = depth_format;

	switch (primitive) {
		case D3DPT_POINTLIST:		key.Primitive = SDL_GPU_PRIMITIVETYPE_POINTLIST; break;
		case D3DPT_LINELIST:		key.Primitive = SDL_GPU_PRIMITIVETYPE_LINELIST; break;
		case D3DPT_LINESTRIP:		key.Primitive = SDL_GPU_PRIMITIVETYPE_LINESTRIP; break;
		case D3DPT_TRIANGLELIST:	key.Primitive = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST; break;
		case D3DPT_TRIANGLESTRIP:	key.Primitive = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP; break;
		case D3DPT_TRIANGLEFAN:		key.Primitive = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST; break;	// expanded by the draw
		default: refusal = "an unknown primitive type"; return false;
	}

	switch (rs[D3DRS_FILLMODE]) {
		case D3DFILL_SOLID:			key.Fill = SDL_GPU_FILLMODE_FILL; break;
		case D3DFILL_WIREFRAME:		key.Fill = SDL_GPU_FILLMODE_LINE; break;
		default: refusal = "point fill mode"; return false;
	}
	// Clockwise triangles face front (SdlPipelineCache::Pipeline), so D3D9's cull modes are these.
	switch (rs[D3DRS_CULLMODE]) {
		case D3DCULL_NONE:	key.Cull = SDL_GPU_CULLMODE_NONE; break;
		case D3DCULL_CW:	key.Cull = SDL_GPU_CULLMODE_FRONT; break;
		case D3DCULL_CCW:	key.Cull = SDL_GPU_CULLMODE_BACK; break;
		default: refusal = "an unknown cull mode"; return false;
	}
	// DX8 can submit negative zero when it resets the bias. The GPU treats both
	// signs alike, and the bytewise cache key must match the loading-screen key.
	const float depthBias = float_of(rs[D3DRS_DEPTHBIAS]);
	const float slopeBias = float_of(rs[D3DRS_SLOPESCALEDEPTHBIAS]);
	key.DepthBias = depthBias == 0.0f ? 0.0f : depthBias * DEPTH_BIAS_UNIT_SCALE;
	key.SlopeBias = slopeBias == 0.0f ? 0.0f : slopeBias;

	// Blending.  Disabled, the factors are left at zero so every disabled blend is one key.
	key.BlendEnable = rs[D3DRS_ALPHABLENDENABLE] != 0;
	if (key.BlendEnable) {
		if (!blend_pair(rs[D3DRS_SRCBLEND], rs[D3DRS_DESTBLEND], key.SourceColour, key.DestinationColour)
			|| !blend_operation(rs[D3DRS_BLENDOP], key.ColourOperation)) {
			refusal = "an unknown blend factor or operation";
			return false;
		}
		if (rs[D3DRS_SEPARATEALPHABLENDENABLE] != 0) {
			if (!blend_pair(rs[D3DRS_SRCBLENDALPHA], rs[D3DRS_DESTBLENDALPHA], key.SourceAlpha, key.DestinationAlpha)
				|| !blend_operation(rs[D3DRS_BLENDOPALPHA], key.AlphaOperation)) {
				refusal = "an unknown alpha blend factor or operation";
				return false;
			}
		}
		else {
			key.SourceAlpha = key.SourceColour;
			key.DestinationAlpha = key.DestinationColour;
			key.AlphaOperation = key.ColourOperation;
		}
	}
	key.WriteMask = (uint8_t)(rs[D3DRS_COLORWRITEENABLE] & 0xF);

	// Depth: only with a depth-stencil to test against.
	key.DepthTest = depth_format != 0 && rs[D3DRS_ZENABLE] != D3DZB_FALSE;
	if (key.DepthTest) {
		key.DepthWrite = rs[D3DRS_ZWRITEENABLE] != 0;
		if (!compare_operation(rs[D3DRS_ZFUNC], key.DepthCompare)) {
			refusal = "an unknown depth compare function";
			return false;
		}
	}

	// Stencil: front is the clockwise face; the CCW_ states are the other face's when two-sided.
	key.StencilEnable = depth_format != 0 && rs[D3DRS_STENCILENABLE] != 0;
	if (key.StencilEnable) {
		key.StencilRead = (uint8_t)(rs[D3DRS_STENCILMASK] & 0xFF);
		key.StencilWrite = (uint8_t)(rs[D3DRS_STENCILWRITEMASK] & 0xFF);
		const bool two_sided = rs[D3DRS_TWOSIDEDSTENCILMODE] != 0;
		if (!stencil_operation(rs[D3DRS_STENCILFAIL], key.FrontFail)
			|| !stencil_operation(rs[D3DRS_STENCILZFAIL], key.FrontDepthFail)
			|| !stencil_operation(rs[D3DRS_STENCILPASS], key.FrontPass)
			|| !compare_operation(rs[D3DRS_STENCILFUNC], key.FrontCompare)
			|| !stencil_operation(rs[two_sided ? D3DRS_CCW_STENCILFAIL : D3DRS_STENCILFAIL], key.BackFail)
			|| !stencil_operation(rs[two_sided ? D3DRS_CCW_STENCILZFAIL : D3DRS_STENCILZFAIL], key.BackDepthFail)
			|| !stencil_operation(rs[two_sided ? D3DRS_CCW_STENCILPASS : D3DRS_STENCILPASS], key.BackPass)
			|| !compare_operation(rs[two_sided ? D3DRS_CCW_STENCILFUNC : D3DRS_STENCILFUNC], key.BackCompare)) {
			refusal = "an unknown stencil operation or function";
			return false;
		}
	}
	return true;
}

static bool address_mode(RenderUInt32 value, SDL_GPUSamplerAddressMode &out)
{
	switch (value) {
		case D3DTADDRESS_WRAP:		out = SDL_GPU_SAMPLERADDRESSMODE_REPEAT; return true;
		case D3DTADDRESS_MIRROR:	out = SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT; return true;
		case D3DTADDRESS_CLAMP:		out = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE; return true;
		default: return false;		// BORDER and MIRRORONCE: SDL3 GPU has neither
	}
}

bool Sdl_Sampler_Description(const RenderUInt32 ss[14], void *create_info, std::string &refusal)
{
	SDL_GPUSamplerCreateInfo &info = *static_cast<SDL_GPUSamplerCreateInfo *>(create_info);
	SDL_zero(info);
	const RenderUInt32 minification = ss[D3DSAMP_MINFILTER];
	const RenderUInt32 magnification = ss[D3DSAMP_MAGFILTER];
	const RenderUInt32 mip = ss[D3DSAMP_MIPFILTER];
	if (minification > D3DTEXF_ANISOTROPIC || magnification > D3DTEXF_ANISOTROPIC || mip > D3DTEXF_ANISOTROPIC) {
		refusal = "a pyramidal or gaussian filter";
		return false;
	}
	const bool anisotropic = minification == D3DTEXF_ANISOTROPIC || magnification == D3DTEXF_ANISOTROPIC;
	info.min_filter = (minification == D3DTEXF_LINEAR || anisotropic) ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
	info.mag_filter = (magnification == D3DTEXF_LINEAR || anisotropic) ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
	info.mipmap_mode = (mip == D3DTEXF_LINEAR || mip == D3DTEXF_ANISOTROPIC)
		? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
	if (!address_mode(ss[D3DSAMP_ADDRESSU], info.address_mode_u)
		|| !address_mode(ss[D3DSAMP_ADDRESSV], info.address_mode_v)
		|| !address_mode(ss[D3DSAMP_ADDRESSW], info.address_mode_w)) {
		refusal = "border or mirror-once addressing";
		return false;
	}
	info.mip_lod_bias = float_of(ss[D3DSAMP_MIPMAPLODBIAS]);
	// D3DSAMP_MAXMIPLEVEL is the most detailed level the sampler may use.  With no mip filter the
	// sampler reads that level and no other, and still magnifies or minifies by the LOD: SDL3 GPU's
	// backends (Metal, Vulkan) choose between the two filters on the LOD after this clamp, so pinning
	// both ends to the level would magnify everywhere.  A quarter level of room keeps the nearest level
	// the same one and leaves a minified pixel's LOD above zero.
	info.min_lod = (float)ss[D3DSAMP_MAXMIPLEVEL];
	info.max_lod = mip == D3DTEXF_NONE ? info.min_lod + 0.25f : 1000.0f;
	// MAXANISOTROPY held to 1..16: the caps' MaxAnisotropy (PosixD3D9Caps.cpp), and the range Metal's
	// maxAnisotropy takes (SDL3 passes the value through as it is).
	const RenderUInt32 anisotropy = ss[D3DSAMP_MAXANISOTROPY];
	info.enable_anisotropy = anisotropic;
	info.max_anisotropy = anisotropic ? (float)(anisotropy < 1 ? 1 : anisotropy > 16 ? 16 : anisotropy) : 1.0f;
	return true;
}

SdlSamplerCache::SdlSamplerCache(SDL_GPUDevice *device) :
	Device(device),
	RecentSize(0), LastRecent(0), NextRecent(0), TableLookups(0)
{
}

SdlSamplerCache::~SdlSamplerCache()
{
	for (auto it = Samplers.begin(); it != Samplers.end(); ++it) {
		if (it->second != NULL) {
			SDL_ReleaseGPUSampler(Device, it->second);
		}
	}
}

size_t SdlSamplerCache::KeyHash::operator()(const Key &key) const
{
	// This is an in-process hash, not a persisted identifier. Mix whole state words
	// instead of a 56-byte multiply chain; equality still checks every state bit.
	uint64_t hash = 1469598103934665603ull;
	for (RenderUInt32 state : key.States) {
		hash = (hash ^ state) * 1099511628211ull;
	}
	return (size_t)hash;
}

void SdlSamplerCache::Remember(const Key &key, SDL_GPUSampler *sampler)
{
	Recent[NextRecent] = {key, sampler};
	LastRecent = NextRecent;
	NextRecent = (NextRecent + 1) % RecentCount;
	if (RecentSize<RecentCount)
		++RecentSize;
}

SDL_GPUSampler *SdlSamplerCache::Sampler(const RenderUInt32 sampler_states[14])
{
	Key key;
	memcpy(key.States, sampler_states, sizeof(key.States));
	if (RecentSize &&key == Recent[LastRecent].key) {
		return Recent[LastRecent].sampler;
	}
	for (unsigned i = 0; i < RecentSize; ++i) {
		if (i != LastRecent &&key == Recent[i].key) {
			LastRecent = i;
			return Recent[i].sampler;
		}
	}
	++TableLookups;
	auto existing = Samplers.find(key);
	if (existing != Samplers.end()) {
		Remember(key, existing->second);
		return existing->second;
	}
	SDL_GPUSamplerCreateInfo info;
	std::string refusal;
	SDL_GPUSampler *sampler = NULL;
	if (Sdl_Sampler_Description(sampler_states, &info, refusal)) {
		const double started = Sdl_Creation_Log_Asked() ? Sdl_Now_Ms() : 0.0;
		sampler = SDL_CreateGPUSampler(Device, &info);
		if (Sdl_Creation_Log_Asked()) {
			Sdl_Creation_Log("sampler", started, Sdl_Now_Ms() - started, "");
		}
		if (sampler == NULL) {
			refusal = std::string("the device: ") + SDL_GetError();
		}
	}
	if (sampler == NULL) {
		LastRefusal = refusal;
		fprintf(stderr, "SdlSamplerCache: a sampler refused: %s\n", refusal.c_str());
	}
	Samplers[key] = sampler;
	Remember(key, sampler);
	return sampler;
}
