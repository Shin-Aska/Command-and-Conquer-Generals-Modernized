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
// Legacy packed state translation. Native pipeline descriptions use explicit SDL layouts.
#pragma once
#include "SdlPipelineCache.h"
#include "Platform/RenderTypes.h"
#include "Platform/D3D9Posix.h"
bool Sdl_Vertex_Layout(RenderUInt32 fvf, SdlVertexLayout &layout, std::string &refusal);
/// The key for the render states, programs, vertex format, primitive and target.  False, with the
/// reason, for what SDL3 GPU cannot draw.
bool Sdl_Pipeline_Key(const RenderUInt32 render_states[256], D3DPRIMITIVETYPE primitive, SDL_GPUShader *vertex_shader,
	SDL_GPUShader *pixel_shader, RenderUInt32 fvf, uint32_t colour_format, uint32_t depth_format, SdlPipelineKey &key,
	std::string &refusal);
bool Sdl_Pipeline_Key(const RenderUInt32 render_states[256], D3DPRIMITIVETYPE primitive, SDL_GPUShader *vertex_shader,
	SDL_GPUShader *pixel_shader, const SdlVertexLayout &layout, uint32_t colour_format, uint32_t depth_format,
	SdlPipelineKey &key, std::string &refusal);

// Uses the same instanced descriptor layout as the projected-terrain draw.
class SdlGpuFrame;
struct VertexPipelineDescription;
bool Sdl_Prewarm_Projected_Terrain(SdlGpuFrame &frame, const VertexPipelineDescription &vertex, SdlPipelineKey key);

/// A sampler's description from D3D9's sampler states (the device's SamplerStates row).  False, with
/// the reason, for an address mode or filter SDL3 GPU has not got.  The description is an
/// SDL_GPUSamplerCreateInfo; void * keeps SDL's header out of this one.
bool Sdl_Sampler_Description(const RenderUInt32 sampler_states[14], void *create_info, std::string &refusal);

class SdlSamplerCache
{
public:
	explicit SdlSamplerCache(SDL_GPUDevice *device);
	~SdlSamplerCache();
	/// Null for a refusal (Refusal() says why) or when the device refuses it.
	SDL_GPUSampler *Sampler(const RenderUInt32 sampler_states[14]);
	const std::string &Refusal() const { return LastRefusal; }
	size_t Table_Lookups() const {
		return TableLookups;
	}

private:
	/// A stage's 14 sampler states, compared exactly: PERF1 found the std::string key
	/// this replaced (56 bytes, past the string's inline buffer) allocating on every lookup, 8 slots a draw.
	struct Key
	{
		RenderUInt32 States[14];
		bool operator==(const Key &other) const { return memcmp(States, other.States, sizeof(States)) == 0; }
	};
	struct KeyHash
	{
		size_t operator()(const Key &key) const;
	};
	SDL_GPUDevice *Device;
	std::unordered_map<Key, SDL_GPUSampler *, KeyHash> Samplers;
	// Consecutive stages often alternate a few settings. Retain the last-hit shortcut,
	// with a bounded ring for the other recent keys, including cached refusals.
	static constexpr unsigned RecentCount = 4;
	struct RecentEntry {
		Key key;
		SDL_GPUSampler *sampler;
	};
	RecentEntry Recent[RecentCount];
	unsigned RecentSize, LastRecent, NextRecent;
	size_t TableLookups;
	void Remember(const Key &key, SDL_GPUSampler *sampler);
	std::string LastRefusal;
};
