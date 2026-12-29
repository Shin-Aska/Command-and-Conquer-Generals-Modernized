#include "Platform/RigidOrderedShader.h"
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

// Pipelines and samplers on SDL3 GPU (decision 7, phase A3c).  See SdlPipelineCache.h.

#include "SdlPipelineCache.h"
#include "SdlSunShadowDebug.h"
#include "SdlCreationLog.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <string.h>
#include <string_view>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <unordered_set>

//-------------------------------------------------------------------------------------------------
// The pipeline key.
//-------------------------------------------------------------------------------------------------

size_t SdlPipelineKeyHash::operator()(const SdlPipelineKey &key) const
{
	// Hash the same zero-initialized bytes that equality compares, including the vertex layout.
	const std::string_view bytes(reinterpret_cast<const char *>(&key), sizeof(key));
	return std::hash<std::string_view>{}(bytes);
}

bool SdlPipelineKeyEqual::operator()(const SdlPipelineKey &left, const SdlPipelineKey &right) const
{
	return memcmp(&left, &right, sizeof(left)) == 0;
}

//-------------------------------------------------------------------------------------------------
// The pipeline cache.
//-------------------------------------------------------------------------------------------------

// Only the owner thread touches the cache, its shaders and the future map. Workers
// receive value copies of keys and return native pipelines for the owner to adopt.
struct SdlPipelineCache::Compiler
{
	struct Job {
		SdlPipelineKey Key;
		std::promise<SDL_GPUGraphicsPipeline *> Result;
		bool Manual;
	};
	SdlPipelineCache &Owner;
	std::mutex Lock;
	std::condition_variable Wake;
	std::deque<Job> Jobs;
	std::unordered_map<SdlPipelineKey, std::future<SDL_GPUGraphicsPipeline *>, SdlPipelineKeyHash, SdlPipelineKeyEqual> Pending;
	std::unordered_set<SdlPipelineKey, SdlPipelineKeyHash, SdlPipelineKeyEqual> Maps;
	static constexpr int MaxWorkers = 4;
	SDL_Thread *Threads[MaxWorkers] = {};
	bool Stopping = false;

	explicit Compiler(SdlPipelineCache &owner) : Owner(owner)
	{
		const int workers = std::clamp(SDL_GetNumLogicalCPUCores() / 2, 1, MaxWorkers);
		for (int i = 0; i < workers; ++i) {
			Threads[i] = SDL_CreateThread(Run, "graphics pipeline", this);
			if (!Threads[i]) break;
		}
	}

	static int SDLCALL Run(void *data)
	{
		auto &self = *static_cast<Compiler *>(data);
		for (;;) {
			std::unique_lock<std::mutex> lock(self.Lock);
			self.Wake.wait(lock, [&] { return self.Stopping || !self.Jobs.empty(); });
			if (self.Stopping) return 0;
			Job job = std::move(self.Jobs.front());
			self.Jobs.pop_front();
			lock.unlock();
			job.Result.set_value(self.Owner.Create(job.Key, false, true));
		}
	}

	void BuildIfQueued(const SdlPipelineKey &key, bool sunReceiver)
	{
		std::unique_lock<std::mutex> lock(Lock);
		const auto it = std::find_if(Jobs.begin(), Jobs.end(), [&](const Job &job) {
			return SdlPipelineKeyEqual{}(job.Key, key);
		});
		if (it == Jobs.end()) return; // A worker already owns this job.
		Job job = std::move(*it);
		Jobs.erase(it);
		lock.unlock();
		job.Result.set_value(Owner.Create(job.Key, sunReceiver, false));
	}

	~Compiler()
	{
		{
			std::lock_guard<std::mutex> lock(Lock);
			Stopping = true;
			for (auto &job : Jobs) job.Result.set_value(nullptr);
			Jobs.clear();
		}
		Wake.notify_all();
		for (auto *thread : Threads) if (thread) SDL_WaitThread(thread, nullptr);
		for (auto &entry : Pending)
			if (auto *pipeline = entry.second.get()) SDL_ReleaseGPUGraphicsPipeline(Owner.Device, pipeline);
	}
};

SdlPipelineCache::SdlPipelineCache(SDL_GPUDevice *device) :
	Device(device),
	BackgroundSupported(device && strcmp(SDL_GetGPUDeviceDriver(device), "vulkan") == 0),
	LastPipeline(NULL),
	Built(0)
{
	memset(&LastKey, 0, sizeof(LastKey));
}

SdlPipelineCache::~SdlPipelineCache()
{
	Background.reset();
	for (auto it = Pipelines.begin(); it != Pipelines.end(); ++it) {
		if (it->second != NULL) {
			SDL_ReleaseGPUGraphicsPipeline(Device, it->second);
		}
	}
}

bool SdlPipelineCache::Rigid_Input_Supported(unsigned ordinaryAttributes) const
{
    if(!Device || strcmp(SDL_GetGPUDeviceDriver(Device),"vulkan"))return false;
    const Sint64 locations=SDL_GetNumberProperty(SDL_GetGPUDeviceProperties(Device),RigidOrderedShader::VertexAttributesProperty,0);
    return locations>=0 && RigidOrderedShader::SupportsInput(ordinaryAttributes,uint64_t(locations));
}

bool SdlPipelineCache::Queue(const SdlPipelineKey &key, bool manual)
{
	if (const auto it = Pipelines.find(key); it != Pipelines.end()) return manual && it->second;
	if (!BackgroundSupported) return false;
	if (!Background) Background = std::make_unique<Compiler>(*this);
	if (!Background->Threads[0]) return false;
	if (manual) Background->Maps.insert(key);
	if (Background->Pending.count(key)) return true;
	Compiler::Job job{key, {}, manual};
	Background->Pending.emplace(key, job.Result.get_future());
	{
		std::lock_guard<std::mutex> lock(Background->Lock);
		Background->Jobs.push_back(std::move(job));
	}
	Background->Wake.notify_one();
	return true;
}

unsigned SdlPipelineCache::Map_Request_Count() const
{
	return Background ? unsigned(Background->Maps.size()) : 0;
}

unsigned SdlPipelineCache::Poll_Maps(bool cancel, unsigned &failed)
{
	if (!Background) return 0;
	auto &work = *Background;
	if (cancel) {
		std::lock_guard<std::mutex> lock(work.Lock);
		for (auto it = work.Jobs.begin(); it != work.Jobs.end();) {
			if (!it->Manual) { ++it; continue; }
			work.Pending.erase(it->Key);
			it = work.Jobs.erase(it);
		}
		// A worker may still own a job. Leave its future available for a
		// later draw or preload, without waiting for the driver on Cancel.
		work.Maps.clear();
		return 0;
	}
	for (auto it = work.Maps.begin(); it != work.Maps.end();) {
		const auto pending = work.Pending.find(*it);
		if (pending != work.Pending.end() &&
		    pending->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
			++it;
			continue;
		}
		if (!Pipeline(*it)) ++failed;
		it = work.Maps.erase(it);
	}
	return unsigned(work.Maps.size());
}

SDL_GPUGraphicsPipeline *SdlPipelineCache::Ready(const SdlPipelineKey &key)
{
	if (LastPipeline && SdlPipelineKeyEqual{}(key, LastKey)) return LastPipeline;
	const auto existing = Pipelines.find(key);
	if (existing != Pipelines.end()) return existing->second;
	if (!Background) return nullptr;
	const auto pending = Background->Pending.find(key);
	if (pending == Background->Pending.end() ||
		pending->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return nullptr;
	return Pipeline(key);
}

unsigned SdlPipelineCache::Pending_Count() const
{
	return Background ? static_cast<unsigned>(Background->Pending.size()) : 0;
}

unsigned SdlPipelineCache::Finish_Queued(void (*refresh)())
{
	unsigned failed = 0;
	const auto interval = std::chrono::milliseconds(50);
	auto nextRefresh = std::chrono::steady_clock::now() + interval;
	while (Pending_Count()) {
		const auto pending = Background->Pending.begin();
		if (refresh) {
			if (std::chrono::steady_clock::now() >= nextRefresh || pending->second.wait_until(nextRefresh) != std::future_status::ready) {
				// Drawing the loading screen can itself consume a job. Look it up again afterwards.
				refresh();
				nextRefresh = std::chrono::steady_clock::now() + interval;
				continue;
			}
		} else {
			pending->second.wait();
		}
		const SdlPipelineKey key = pending->first;
		if (!Pipeline(key)) ++failed;
	}
	return failed;
}

SDL_GPUGraphicsPipeline *SdlPipelineCache::Pipeline(const SdlPipelineKey &key, bool sunReceiver)
{
	if (LastPipeline != NULL && memcmp(&key, &LastKey, sizeof(key)) == 0) {
		return LastPipeline;
	}
	auto existing = Pipelines.find(key);
	if (existing != Pipelines.end()) {
		LastKey = key;
		LastPipeline = existing->second;
		return existing->second;
	}

	if (Background) {
		const auto pending = Background->Pending.find(key);
		if (pending != Background->Pending.end()) {
			// A loading-screen draw may need a cheap pipeline behind expensive world materials.
			// Claim its job immediately if no worker has started it.
			if (pending->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
				Background->BuildIfQueued(key, sunReceiver);
			auto *pipeline = pending->second.get();
			Background->Pending.erase(pending);
			return Store(key, pipeline);
		}
	}
	return Store(key, Create(key, sunReceiver, false));
}

SDL_GPUGraphicsPipeline *SdlPipelineCache::Create(const SdlPipelineKey &key, bool sunReceiver, bool background)
{
	SdlVertexLayout layout = key.Layout;
	std::string refusal;
	SDL_GPUGraphicsPipeline *pipeline = NULL;
	if (layout.AttributeCount > 0 && layout.AttributeCount <= SdlVertexLayout::MAXIMUM_ATTRIBUTES) {
		SDL_GPUVertexBufferDescription buffers[2] = {};
		const bool rigid=(key.ShadowCasterStride & RigidOrderedShader::PipelineFlag)!=0;
		const bool instanced=key.ShadowCasterStride!=0;
        // SDL caps total attributes at16, while the rigid shader uses locations8..19.
        // Refuse before pipeline creation on an unknown/lower-limit device.
        if(rigid && !Rigid_Input_Supported(layout.AttributeCount)) {
            return nullptr;
        }

		buffers[0].pitch = instanced ? (key.ShadowCasterStride & ~RigidOrderedShader::PipelineFlag) : layout.Stride;
		buffers[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
		SDL_GPUVertexAttribute attributes[SdlVertexLayout::MAXIMUM_ATTRIBUTES + RigidOrderedShader::Rows];
		for (unsigned int i = 0; i < layout.AttributeCount; ++i) {
			attributes[i].location = layout.Location[i];
			attributes[i].buffer_slot = 0;
			attributes[i].format = (SDL_GPUVertexElementFormat)layout.Format[i];
			attributes[i].offset = layout.Offset[i];
		}
		if (instanced) {
			buffers[1].slot = 1;
			buffers[1].pitch = rigid ? RigidOrderedShader::MatrixBytes : 16 * sizeof(float);
			buffers[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
			for (unsigned row = 0; row < (rigid ? RigidOrderedShader::Rows : 4); ++row) {
				attributes[layout.AttributeCount + row] = { row + (rigid ? RigidOrderedShader::FirstLocation : 1), 1,
					SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, row * 16 };
			}
		}

		SDL_GPUColorTargetDescription target;
		SDL_zero(target);
		target.format = (SDL_GPUTextureFormat)key.ColourFormat;
		target.blend_state.enable_blend = key.BlendEnable != 0;
		target.blend_state.src_color_blendfactor = (SDL_GPUBlendFactor)(key.BlendEnable ? key.SourceColour : SDL_GPU_BLENDFACTOR_ONE);
		target.blend_state.dst_color_blendfactor = (SDL_GPUBlendFactor)(key.BlendEnable ? key.DestinationColour : SDL_GPU_BLENDFACTOR_ZERO);
		target.blend_state.color_blend_op = (SDL_GPUBlendOp)(key.BlendEnable ? key.ColourOperation : SDL_GPU_BLENDOP_ADD);
		target.blend_state.src_alpha_blendfactor = (SDL_GPUBlendFactor)(key.BlendEnable ? key.SourceAlpha : SDL_GPU_BLENDFACTOR_ONE);
		target.blend_state.dst_alpha_blendfactor = (SDL_GPUBlendFactor)(key.BlendEnable ? key.DestinationAlpha : SDL_GPU_BLENDFACTOR_ZERO);
		target.blend_state.alpha_blend_op = (SDL_GPUBlendOp)(key.BlendEnable ? key.AlphaOperation : SDL_GPU_BLENDOP_ADD);
		target.blend_state.color_write_mask = (SDL_GPUColorComponentFlags)key.WriteMask;
		target.blend_state.enable_color_write_mask = true;

		SDL_GPUGraphicsPipelineCreateInfo info;
		SDL_zero(info);
		info.vertex_shader = key.VertexShader;
		info.fragment_shader = key.PixelShader;
		info.vertex_input_state.vertex_buffer_descriptions = buffers;
		info.vertex_input_state.num_vertex_buffers = instanced ? 2 : 1;
		info.vertex_input_state.vertex_attributes = attributes;
		info.vertex_input_state.num_vertex_attributes = layout.AttributeCount + (instanced ? (rigid ? RigidOrderedShader::Rows : 4) : 0);
		info.primitive_type = (SDL_GPUPrimitiveType)key.Primitive;
		info.rasterizer_state.fill_mode = (SDL_GPUFillMode)key.Fill;
		info.rasterizer_state.cull_mode = (SDL_GPUCullMode)key.Cull;
		info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_CLOCKWISE;
		info.rasterizer_state.enable_depth_bias = key.DepthBias != 0.0f || key.SlopeBias != 0.0f;
		info.rasterizer_state.depth_bias_constant_factor = key.DepthBias;
		info.rasterizer_state.depth_bias_slope_factor = key.SlopeBias;
		info.rasterizer_state.enable_depth_clip = true;
		info.multisample_state.sample_count = (SDL_GPUSampleCount)key.SampleCount;
		info.multisample_state.enable_alpha_to_coverage = key.AlphaToCoverage != 0;
		info.depth_stencil_state.enable_depth_test = key.DepthTest != 0;
		info.depth_stencil_state.enable_depth_write = key.DepthWrite != 0;
		info.depth_stencil_state.compare_op = key.DepthTest ? (SDL_GPUCompareOp)key.DepthCompare : SDL_GPU_COMPAREOP_ALWAYS;
		info.depth_stencil_state.enable_stencil_test = key.StencilEnable != 0;
		if (key.StencilEnable) {
			info.depth_stencil_state.front_stencil_state.fail_op = (SDL_GPUStencilOp)key.FrontFail;
			info.depth_stencil_state.front_stencil_state.depth_fail_op = (SDL_GPUStencilOp)key.FrontDepthFail;
			info.depth_stencil_state.front_stencil_state.pass_op = (SDL_GPUStencilOp)key.FrontPass;
			info.depth_stencil_state.front_stencil_state.compare_op = (SDL_GPUCompareOp)key.FrontCompare;
			info.depth_stencil_state.back_stencil_state.fail_op = (SDL_GPUStencilOp)key.BackFail;
			info.depth_stencil_state.back_stencil_state.depth_fail_op = (SDL_GPUStencilOp)key.BackDepthFail;
			info.depth_stencil_state.back_stencil_state.pass_op = (SDL_GPUStencilOp)key.BackPass;
			info.depth_stencil_state.back_stencil_state.compare_op = (SDL_GPUCompareOp)key.BackCompare;
			info.depth_stencil_state.compare_mask = key.StencilRead;
			info.depth_stencil_state.write_mask = key.StencilWrite;
		}
		info.target_info.color_target_descriptions = key.ColourFormat ? &target : NULL;
		info.target_info.num_color_targets = key.ColourFormat ? 1 : 0;
		info.target_info.has_depth_stencil_target = key.DepthFormat != 0;
		info.target_info.depth_stencil_format = (SDL_GPUTextureFormat)key.DepthFormat;
		const double started = Sdl_Creation_Log_Asked() ? Sdl_Now_Ms() : 0.0;
		if (sunReceiver && Sdl_Sun_Shadow_Fault("receiver-pipeline"))
			SDL_SetError("injected sun receiver pipeline failure");
		else pipeline = SDL_CreateGPUGraphicsPipeline(Device, &info);
		if (Sdl_Creation_Log_Asked()) {
			char detail[96];
			snprintf(detail, sizeof(detail), "%s, %u attributes, blend %u, depth %u/%u", background ? "worker" : "render", layout.AttributeCount,
				(unsigned)key.BlendEnable, (unsigned)key.DepthTest, (unsigned)key.DepthWrite);
			Sdl_Creation_Log("pipeline", started, Sdl_Now_Ms() - started, detail);
		}
		if (pipeline == NULL) {
			refusal = std::string("the device: ") + SDL_GetError();
		}
	}
	if (pipeline == NULL) {
		// Once per key, with what the key holds: a driver's refusal names no field, and the one that differs
		// from a built pipeline's is what it refused (X1: Direct3D 12 refuses what Metal and Vulkan build).
		fprintf(stderr, "SdlPipelineCache: a pipeline refused: %s\n", refusal.c_str());
		fprintf(stderr, "SdlPipelineCache:   stride %u, %u attributes", layout.Stride, layout.AttributeCount);
		for (unsigned int i = 0; i < layout.AttributeCount; ++i) {
			fprintf(stderr, " [loc %u fmt %u off %u]", (unsigned)layout.Location[i], (unsigned)layout.Format[i],
				(unsigned)layout.Offset[i]);
		}
		fprintf(stderr, "; colour %u depth %u, primitive %u fill %u cull %u, blend %u (%u %u %u / %u %u %u) mask 0x%x,"
			" depth test %u write %u compare %u, stencil %u, bias %g/%g\n", (unsigned)key.ColourFormat,
			(unsigned)key.DepthFormat, (unsigned)key.Primitive, (unsigned)key.Fill, (unsigned)key.Cull,
			(unsigned)key.BlendEnable, (unsigned)key.SourceColour, (unsigned)key.DestinationColour,
			(unsigned)key.ColourOperation, (unsigned)key.SourceAlpha, (unsigned)key.DestinationAlpha,
			(unsigned)key.AlphaOperation, (unsigned)key.WriteMask, (unsigned)key.DepthTest, (unsigned)key.DepthWrite,
			(unsigned)key.DepthCompare, (unsigned)key.StencilEnable, key.DepthBias, key.SlopeBias);
	}
	return pipeline;
}

SDL_GPUGraphicsPipeline *SdlPipelineCache::Store(const SdlPipelineKey &key, SDL_GPUGraphicsPipeline *pipeline)
{
	if (!pipeline) {
		if (Describe_Shader) {
			fprintf(stderr, "SdlPipelineCache:   vertex program %s\nSdlPipelineCache:   pixel program %s\n",
				Describe_Shader(key.VertexShader).c_str(), Describe_Shader(key.PixelShader).c_str());
		}
	}
	else {
		++Built;
	}
	Pipelines[key] = pipeline;
	LastKey = key;
	LastPipeline = pipeline;
	return pipeline;
}
