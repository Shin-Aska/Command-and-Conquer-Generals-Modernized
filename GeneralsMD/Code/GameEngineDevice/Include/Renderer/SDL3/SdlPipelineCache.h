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

/*
** Native SDL graphics pipeline cache. Descriptions contain explicit vertex attributes,
** shader handles, attachment formats and SDL raster/blend/depth/stencil values.
** The stencil reference, viewport, scissor and blend constant remain dynamic.
** Legacy packed-state decoding and sampler-state translation belong to LegacyAdapter.
*/

#pragma once

#ifndef SDLPIPELINECACHE_H
#define SDLPIPELINECACHE_H


#include <stdint.h>
#include <string.h>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>

struct SDL_GPUDevice;
struct SDL_GPUGraphicsPipeline;
struct SDL_GPUSampler;
struct SDL_GPUShader;

/// Explicit SDL3 vertex attributes at the shared shader locations (sdl3target.h): position 0,
/// normal 1, the diffuse colour 2 (bytes B, G, R, A, read as UBYTE4_NORM and swapped by the program),
/// the specular colour 3, texture coordinate set n at 4 + n.  Only what the generated program declares
/// is an attribute: the point size is skipped over, and sets past the fourth.
struct SdlVertexLayout
{
	enum { MAXIMUM_ATTRIBUTES = 8 };
	unsigned int AttributeCount;
	unsigned int Location[MAXIMUM_ATTRIBUTES];
	unsigned int Format[MAXIMUM_ATTRIBUTES];	///< SDL_GPUVertexElementFormat
	unsigned int Offset[MAXIMUM_ATTRIBUTES];
	unsigned int Stride;
};


/// Everything a pipeline is made from.  Built with memset first, so the padding is zero and two keys
/// compare equal exactly when their bytes do.
struct SdlPipelineKey
{
	SDL_GPUShader *VertexShader;
	SDL_GPUShader *PixelShader;
	SdlVertexLayout Layout;
	uint32_t ShadowCasterStride;		///< position-only vertices plus a staged matrix per instance
	uint32_t ColourFormat;			///< SDL_GPUTextureFormat of the target
	uint32_t DepthFormat;			///< SDL_GPUTextureFormat of the depth-stencil, or 0 for none
	float DepthBias;				///< in the depth buffer's units, as SDL takes it
	float SlopeBias;
	uint8_t Primitive;				///< SDL_GPUPrimitiveType
	uint8_t Fill;					///< SDL_GPUFillMode
	uint8_t Cull;					///< SDL_GPUCullMode, with clockwise triangles facing front
	uint8_t BlendEnable;
	uint8_t SourceColour, DestinationColour, ColourOperation;	///< SDL_GPUBlendFactor / SDL_GPUBlendOp
	uint8_t SourceAlpha, DestinationAlpha, AlphaOperation;
	uint8_t WriteMask;				///< SDL_GPUColorComponentFlags, which are D3D9's bits
	uint8_t DepthTest, DepthWrite, DepthCompare;
	uint8_t StencilEnable, StencilRead, StencilWrite;
	uint8_t FrontFail, FrontDepthFail, FrontPass, FrontCompare;
	uint8_t BackFail, BackDepthFail, BackPass, BackCompare;
	uint8_t SampleCount;				///< SDL_GPUSampleCount, zero for ordinary single-sample passes
	uint8_t AlphaToCoverage;			///< only on multisampled colour draws with coverage alpha
	uint8_t Reserved;					///< keep the final byte zero when copying a key into a worker job
};

struct SdlPipelineKeyHash
{
	size_t operator()(const SdlPipelineKey &key) const;
};
struct SdlPipelineKeyEqual
{
	bool operator()(const SdlPipelineKey &left, const SdlPipelineKey &right) const;
};

class SdlPipelineCache
{
public:
	explicit SdlPipelineCache(SDL_GPUDevice *device);
	~SdlPipelineCache();
	/// Null when the device refuses it; logged once per key.
    bool Rigid_Input_Supported(unsigned ordinaryAttributes) const;
	SDL_GPUGraphicsPipeline *Pipeline(const SdlPipelineKey &key, bool sunReceiver = false);
	/// A manual batch also tracks pending keys from an earlier run. In this
	/// mode a cached key is a success, with no further work to poll.
	bool Queue(const SdlPipelineKey &key, bool manual = false);
	unsigned Map_Request_Count() const;
	unsigned Poll_Maps(bool cancel, unsigned &failed);
	bool Supports_Background_Compilation() const { return BackgroundSupported; }
	/// Poll without waiting or creating a pipeline on the caller's thread.
	SDL_GPUGraphicsPipeline *Ready(const SdlPipelineKey &key);
	unsigned Pending_Count() const;
	/// Adopt every submitted job on the owner thread. Returns the number the device refused.
	unsigned Finish_Queued(void (*refresh)() = nullptr);
	unsigned int Pipelines_Built() const { return Built; }
	/// Count a new key at submission, including a background request that finishes on a later frame.
	unsigned int Pipelines_Requested() const { return static_cast<unsigned>(Pipelines.size()) + Pending_Count(); }
	/// Names a program for a refusal's log line (the device points it at SdlProgramCache::Key_Of).
	std::function<std::string(const SDL_GPUShader *)> Describe_Shader;

private:
	struct Compiler;
	std::unique_ptr<Compiler> Background;
	SDL_GPUGraphicsPipeline *Create(const SdlPipelineKey &key, bool sunReceiver, bool background);
	SDL_GPUGraphicsPipeline *Store(const SdlPipelineKey &key, SDL_GPUGraphicsPipeline *pipeline);
	SDL_GPUDevice *Device;
	bool BackgroundSupported;
	std::unordered_map<SdlPipelineKey, SDL_GPUGraphicsPipeline *, SdlPipelineKeyHash, SdlPipelineKeyEqual> Pipelines;
	SdlPipelineKey LastKey;
	SDL_GPUGraphicsPipeline *LastPipeline;
	unsigned int Built;
};

#endif // SDLPIPELINECACHE_H
