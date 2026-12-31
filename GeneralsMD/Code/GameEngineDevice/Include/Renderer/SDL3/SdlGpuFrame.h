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
** The device's frame on SDL3 GPU (decision 7, phase A3a): the SDL_GPUDevice, C2's window claimed for it,
** the offscreen back buffer and depth-stencil the engine draws into, and Present, which takes the back
** buffer to the window through D3D9's gamma ramp.  Only a device with a window has one: -headless makes
** no SDL_GPUDevice at all (phase A3's design).
**
** Nothing is issued as the engine asks for it.  Clears and draws are recorded into a batch, with a copy
** of every byte a draw reads that can still change (the staging stream) and the uploads of the GPU
** copies it needs; Flush runs the batch as one copy pass and then render passes that replay the records
** in order, a clear being the load operation of the pass after it (A3c).  Only a clear of the whole target is taken here; a clear of part of it is a clear draw.
**
** Main thread only, as every SDL GPU call is.
*/

#pragma once

#ifndef SDLGPUFRAME_H
#define SDLGPUFRAME_H

#include "Platform/WaterCleanPrecompute.h"
#include "Platform/WaterFftSpectrum.h"

#include <stdint.h>
#include <string>
#include <vector>
#include "SdlGpuOrderedIndirect.h"

struct GraphicsAdapters;
struct SDL_GPUBuffer;
struct SDL_GPUDevice;
struct SDL_GPUGraphicsPipeline;
struct SDL_GPUSampler;
struct SDL_GPUShader;
struct SDL_GPUTexture;
struct SDL_Window;
struct SdlPipelineKey;
struct ZHR_SDLGpuTimer;
namespace WaterCoastalSurf { struct Node; struct Lookup; }
namespace WaterShoreHistory { struct Mapping; }
namespace WaterPathTracing { struct Triangle; struct View; struct PrimaryMaterialPacket; }

/// Where a pass draws: a colour texture of ColourFormat and a depth-stencil of DepthFormat, the
/// same size.  The back buffer is one; a render-target surface's GPU texture is another (A3d).  Either
/// attachment may be absent: the sun target is depth only, the cloud caches colour only.
struct SdlTarget
{
	SDL_GPUTexture * Colour;
	SDL_GPUTexture * Depth;
	uint32_t Width;
	uint32_t Height;
	// Zero retains the scene depth format for existing colour targets. A depth-only
	// target names its own format; it is independent of the window's stencil surface.
	uint32_t DepthFormat = 0;
	// Zero retains BGRA8 for existing scene/water/capture targets. SDL_GPUTextureFormat otherwise.
	uint32_t ColourFormat = 0;
};

// Independent scene consumer identity. Water snapshots retain their own first-water semantics.
// The first concrete scene consumer owns capture allocation/recording; a request alone captures nothing.
enum class SdlSceneCapturePhase { OpaqueScene, BeforeTransparent, BeforePost, TerrainOverlay, CloakScene };
struct SdlSceneCaptureRequest
{
	SdlTarget Source = {};
	uint64_t Frame = 0;
	SdlSceneCapturePhase Phase = SdlSceneCapturePhase::OpaqueScene;
	uint64_t Generation = 0; // owner increments on source replacement, resize, or device recreation
	uint64_t ViewKey = 0; // explicit main-view owner; nested mirror/camera-space draws do not replace it
	bool Colour = false;
	bool Depth = false;
	bool Same_Identity(const SdlSceneCaptureRequest &other) const;
};

// Consumed synchronously by Record_Native_Draw; no borrowed constant pointer survives the call.
// The current recorder supports VS slots 0..1 and PS slots 0..3.
struct SdlNativeUniformBlock
{
	unsigned Stage; // 0 vertex, 1 fragment
	unsigned Slot;
	const void *Bytes;
	uint32_t Size;
};

/// One draw as the flush replays it, everything by value.  The device's resolve fills it.
struct SdlRecordedDraw
{
	enum { MAXIMUM_SAMPLERS = 16, MAXIMUM_UNIFORM_SLOTS = 4, WATER_PIXEL_BLOCKS = 3, MAXIMUM_VERTEX_STORAGE_BUFFERS = 8 };
	SDL_GPUGraphicsPipeline * Pipeline;
	SDL_GPUBuffer * VertexBuffer;		///< a GPU copy, or null for the batch's staging stream
	uint32_t VertexOffset;				///< bytes into it
	SDL_GPUBuffer * IndexBuffer;		///< as VertexBuffer, when IndexSize is not 0
	uint32_t IndexOffset;
	uint32_t IndexSize;					///< 0 (not indexed), 2 or 4
	uint32_t InstanceCount;              ///< zero retains the existing single-instance draw
	uint32_t InstanceOffset;             ///< bytes into the batch's staging stream
	uint32_t InstanceStride;             ///< nonzero binds the staged instance vertices on slot 1
	uint32_t Count;						///< vertices, or indices
	uint32_t First;						///< the first vertex, or the first index
	int32_t BaseVertex;
	uint32_t VertexConstants;			///< offsets into the batch's constant bytes (Constants)
	uint32_t VertexConstantsSize;
	uint32_t VertexWaterConstants;		///< water-only b1; aliases this draw's immutable pixel constants
	uint32_t VertexWaterConstantsSize;
	uint32_t PixelConstants;
	uint32_t PixelConstantsSize;
	uint32_t PixelWaterConstants[WATER_PIXEL_BLOCKS]; ///< additional immutable PS blocks b1..b3
	uint32_t PixelWaterConstantsSize[WATER_PIXEL_BLOCKS];
	uint32_t SamplerCount;
	SDL_GPUTexture * Textures[MAXIMUM_SAMPLERS];
	SDL_GPUSampler * Samplers[MAXIMUM_SAMPLERS];
	uint32_t VertexSamplerCount;
	SDL_GPUTexture * VertexTextures[MAXIMUM_SAMPLERS];
	SDL_GPUSampler * VertexSamplers[MAXIMUM_SAMPLERS];
	uint32_t VertexStorageCount;
	SDL_GPUBuffer * VertexStorageBuffers[MAXIMUM_VERTEX_STORAGE_BUFFERS]; ///< readonly VS bindings, immutable handles
	float Viewport[6];					///< x, y, width, height, min depth, max depth: as the GPU takes it
	int32_t Scissor[4];					///< x, y, width, height
	uint32_t StencilReference;
	uint32_t BlendFactor;				///< D3DCOLOR
	bool FloatBlendFactor = false; ///< HDR additive gain cannot be represented by packed UNORM
	bool ModernWaterMaterial = false;
	uint8_t WaterShadingDivisor = 1, WaterDepthSlot = 0;
	float BlendConstants[4] = {};
	SDL_GPUGraphicsPipeline *MultisamplePipeline = nullptr;
	SDL_GPUGraphicsPipeline *DepthReplayPipeline = nullptr;
	SDL_GPUGraphicsPipeline *WaterCompositePipeline = nullptr;
};

struct SdlNativeDrawPacket
{
	SdlTarget Target;
	SdlRecordedDraw Draw;
	const SdlNativeUniformBlock *Blocks;
	unsigned Count;
};

struct SdlWaterGpuTiming
{
	enum Pass { Material, Planar, Fft, SceneColour, SceneDepth, Count };
	double Milliseconds[Count] = {};
	unsigned Scopes[Count] = {};
	unsigned Missing = 0;
	bool Available = false;
};

class SdlGpuFrame
{
public:
	/// A byte the batch's arenas grow by without clearing it: whatever is staged is written in full at
	/// once, so std::vector<uint8_t>'s value-initialising resize cleared every byte only for it to be
	/// overwritten (PERF1 measured the memset at about 1% of the main thread).  Alignment gaps between
	/// allocations keep what they held; they are uploaded and never read.
	struct ArenaByte
	{
		uint8_t Value;
		ArenaByte() {}
	};

	/// The device, with the window claimed when there is one.  A null window makes an offscreen frame,
	/// which is what the tests use: Present then needs a target of the caller's (Present_To).  Null, with
	/// the reason, when SDL has no GPU device to give.
	static SdlGpuFrame * Create(SDL_Window *window, unsigned int width, unsigned int height, std::string & error, bool optionalRayQuery = false);
	/// Distinguish device creation failures from subsequent window and target setup.
	static SdlGpuFrame * Create_With_Diagnostics(SDL_Window *window, unsigned int width, unsigned int height,
		std::string &error, bool optionalRayQuery, bool &driverFailed, GraphicsAdapters *adapters = nullptr);
	~SdlGpuFrame();

	/// A failed flush or allocation retains the old attachments and dimensions.
	/// Recording/submission failures still have Flush's batch-consumption semantics.
	enum ResizeFailure { RESIZE_NONE, RESIZE_INVALID_SIZE, RESIZE_FLUSH_FAILED, RESIZE_ALLOCATION_FAILED };
	bool Resize(unsigned int width, unsigned int height, ResizeFailure *failure = NULL);

	/// Where the clears and draws recorded from now on go (A3d); the back buffer until told otherwise.
	void Set_Target(const SdlTarget & target);
	SdlTarget Back_Buffer_Target() const;
	// Main world only. Changing the scale leaves the swapchain and UI attachments intact.
	void Set_Scene_Scale(int percent);
	SdlTarget Scene_Target() const { return ScaledScene.Colour ? ScaledScene : Back_Buffer_Target(); }
	// Only scene geometry is multisampled. Public targets remain readable by the post and capture passes.
	void Set_Scene_Samples(unsigned requested);
	unsigned Scene_Samples() const { return SceneSamples; }
	// Map warmup and live draws must use identical colour and depth replay keys.
	SdlPipelineKey Multisample_Key(const SdlPipelineKey &key, SDL_GPUShader *coveragePixel) const;
	static SdlPipelineKey Depth_Replay_Key(const SdlPipelineKey &key);
	// Shared by map loading and the first visible draw. Neither key depends on target size.
	bool Water_Shading_Keys(const SdlPipelineKey &key, SdlPipelineKey &shade, SdlPipelineKey &composite);
	// These resources live outside the general program and pipeline caches.
	unsigned Water_Shading_Programs() const { return (WaterDepthPixel != nullptr) + (WaterCompositePixel != nullptr); }
	unsigned Water_Depth_Pipelines() const { return (WaterDepthPipelines[0] != nullptr) + (WaterDepthPipelines[1] != nullptr); }
	void Prepare_Multisample_Draw(const SdlTarget &, class SdlPipelineCache &, const SdlPipelineKey &, SdlRecordedDraw &,
		SDL_GPUShader *coveragePixel = nullptr);
	// On success the material uses a smaller raster. Geometry and compositing stay at scene resolution.
	const SdlTarget *Prepare_Water_Shading(const SdlTarget &, SdlPipelineCache &, const SdlPipelineKey &,
		SdlRecordedDraw &, SDL_GPUTexture *sceneDepth, unsigned divisor);
	/// Scene capture owners use these independent identities, never the water snapshot serial.
	uint64_t Scene_Frame() const { return SceneFrame; }
	uint64_t Scene_Generation() const { return SceneGeneration; }
	uint64_t Device_Generation() const { return DeviceGeneration; }
	unsigned int Target_Depth_Format(const SdlTarget &target) const;
	static unsigned int Target_Colour_Format(const SdlTarget &target);
	/// Sampleable depth-only sun target. A replacement retires after all recorded users.
	/// Failure leaves the old allocation alive but returns no usable target.
	bool Sun_Shadow_Target(unsigned int size, SdlTarget &target, std::string &error);
	// The depth merge is shared by all ray-query scenes on this device.
	bool Prepare_Sun_Merge(unsigned format, SdlRecordedDraw &draw, std::string &error);
	void Prewarm_Sun_Smoke();
	// Flush readers before replacing this persistent map; submission order owns its lifetime.
	bool Fill_Sun_Smoke(const float *sun, const float *casters, unsigned count);
	SDL_GPUTexture *Sun_Smoke_Texture() const;
	SDL_GPUSampler *Sun_Smoke_Sampler() const;
	bool Read_Sun_Smoke(std::vector<float> &moments);
	unsigned Sun_Smoke_Count() const { return SmokeCount; }
	/// A depth-stencil of this size for a render target the back buffer's does not fit, made once and
	/// kept.  D3D9 lets a smaller target borrow the bigger depth surface; SDL3 GPU wants one size per pass.
	SDL_GPUTexture * Depth_For(unsigned int width, unsigned int height);
	/// A copy between two GPU textures of Target_Format(), rectangles as x, y, width, height, recorded in
	/// order between the passes (StretchRect).
	void Record_Blit(SDL_GPUTexture * source, const int32_t source_rect[4], SDL_GPUTexture * destination,
		const int32_t destination_rect[4], bool linear);

	/// Select colour, depth and stencil attachments with the independent boolean arguments. A clear is recorded for the next pass. A
	/// later clear of the same thing replaces an earlier one, as the second would overwrite the first.
	void Clear_Back_Buffer(bool colour, bool depth, bool stencil, uint32_t argb, float z, uint32_t stencil_value);
	/// The same over a rectangle of it, in pixels: recorded in order as a clear draw, a triangle over the
	/// target scissored to the rectangle, that writes the value whatever the depth and stencil hold.
	void Clear_Rect(int x, int y, int width, int height, bool colour, bool depth, bool stencil, uint32_t argb, float z,
		uint32_t stencil_value);

	/// Runs what is recorded into the back buffer.  False when the GPU refused the work.
	bool Flush();
	/// End a load-only pass on this queue without acquiring or presenting a swapchain image.
	bool Finish_Warmup_Frame();
	/// Monotonic proof that no consumed/retained Flush failure occurred during a capture.
	uint64_t Flush_Failure_Serial() const { return FlushFailureSerial; }
	/// CPU work or deferred retirements still owned by this batch, including uploads and copies.
	bool Has_Pending_Work() const;
	/// Owner-only final teardown: stop recording first, attempt Flush, then discard any remaining CPU
	/// packets before releasing borrowed resources. Never use this as an ordinary rendering fallback.
	void Discard_Pending_Work_For_Teardown();
	using OwnerReleaseHook = bool (*)(SdlGpuFrame *owner);
	/// Register before partial native-module preparation. Idempotent per owner/callback, bounded to
	/// eight modules. Callbacks must ignore other owners. Native resources require a proved GPU
	/// idle or terminal device loss even after CPU work is gone; ordinary wait errors retain ownership.
	bool Register_Owner_Release_Hook(OwnerReleaseHook hook);
	void Unregister_Owner_Release_Hook(OwnerReleaseHook hook);
	/// Final-owner operation: submit/discard readers, then consume callbacks while the device lives.
	void Release_Owner_Hooks_For_Teardown();
	/// Deterministic refusal hooks for real queued-record/replacement recovery tests.
	void Fail_Next_Native_Record_For_Test(unsigned count = 1) { NativeRecordRefusalsForTest = count; }
	void Fail_Next_Resize_For_Test() { FailNextResize = true; }
	/// Refuse after recording one capture upload, exercising cancellation and snapshot recovery.
	void Fail_Next_Water_Path_Upload_For_Test(unsigned slot) { WaterPathUploadRefusalForTest = slot < 4 ? int(slot) : -1; }

	// ---- The batch (A3c).  Offsets are into this batch only: a flush starts the next one empty.

	/// Room for `size` bytes in the staging stream, which the flush uploads into one GPU buffer that the
	/// records bind as vertices and as indices; 16-byte aligned.  The pointer is good until the next call.
	uint8_t * Stage(uint32_t size, uint32_t & offset);
	/// Where the next Stage() would put its bytes: the stream's end, aligned as Stage aligns it.
	uint32_t Stage_Offset_Next() const;
	/// Room for bytes going to a GPU copy, and the uploads that take them there in the copy pass.  A
	/// buffer or full-chain level-0 upload cycles its target, so submitted draws keep what they read.
	uint8_t * Upload_Space(uint32_t size, uint32_t & offset);
	uint64_t Pending_Upload_Bytes() const { return UploadBytes.size(); }
	void Queue_Buffer_Upload(SDL_GPUBuffer * buffer, uint32_t upload_offset, uint32_t size);
	void Queue_Texture_Upload(SDL_GPUTexture * texture, unsigned int level, unsigned int width, unsigned int height,
		uint32_t upload_offset);
	/// Partial mip updates must preserve the other levels and therefore must not cycle the texture.
	void Queue_Texture_Upload(SDL_GPUTexture * texture, unsigned int level, unsigned int width, unsigned int height,
		uint32_t upload_offset, bool cycle);
	/// A constant block's bytes, for stage 0 (vertex) or 1 (pixel); the same bytes as that stage's block
	/// before at the same slot share its offset, so the flush pushes only a change.
	uint32_t Constants(unsigned int stage, const void * bytes, uint32_t size, unsigned int slot=0);
	void Record_Draw(const SdlRecordedDraw & draw);
	/// Successive ranges share one immutable draw. Its index is valid only in this batch.
	uint32_t Record_Particle_Template(const SdlRecordedDraw &draw);
	void Record_Particle_Range(uint32_t source, uint32_t first, uint32_t count);
	uint64_t Particle_Bindings_Reused() const { return ParticleBindingsReused; }
	/// Native modules record complete, immutable draw packets, without changing engine render state.
	/// Copies bindings/flags by value and uniform bytes into this batch. On invalid input records nothing.
	/// Referenced texture/buffer contents must not be overwritten before submission; uploads must cycle
	/// or flush prior readers first. Replacements retire through Release_After_Batch. Borrowed sampler
	/// and pipeline objects must stay alive until Flush submits this batch (SDL owns GPU completion).
	bool Record_Native_Draw(const SdlTarget &target, const SdlRecordedDraw &draw,
		const SdlNativeUniformBlock *blocks, unsigned count);
	/// Validates every packet and reserves all CPU storage before committing any draw. False leaves
	/// the visible command stream unchanged, permitting an exactly-once legacy fallback. At most 4096
	/// packets per call; all constants are copied before return and resource lifetimes are as above.
	bool Record_Native_Draw_Batch(const SdlNativeDrawPacket *packets, unsigned count);
	// Private MDI factor: one shared immutable state, caller-validated real VB/IB ranges.
	// False appends nothing. Matrix bytes must be staged in expectedBatch/generation.
	// Prepared packets have null/zero Blocks/Count and retain validated current-batch constants.
	bool Record_Prepared_Native_Draw_Batch(const SdlNativeDrawPacket *packets, unsigned count,
		uint64_t expectedBatch, uint64_t expectedGeneration);
	bool Record_Native_Indexed_Indirect(const SdlTarget &target, const SdlRecordedDraw &common,
		const SdlNativeUniformBlock *blocks, unsigned blockCount, const SdlOrderedIndexedSubrun *entries,
		unsigned count, uint32_t matrixBase, uint64_t expectedBatch, uint64_t expectedGeneration);
	SdlOrderedIndirectLimits Ordered_Indirect_Limits() const;
	SdlOrderedIndirectStats Ordered_Indirect_Stats() const;
	void Ordered_Indirect_Draw_Limit_For_Test(uint32_t limit);
	void Ordered_Indirect_Arena_Limit_For_Test(uint32_t limit);
	/// A GPU object nothing will record again, released once the batch that may use it has gone.
	void Release_After_Batch(SDL_GPUTexture * texture, SDL_GPUBuffer * buffer);
	/// Counts flushes: what a GPU copy compares to know whether this batch has used it.
	uint64_t Batch() const { return BatchNumber; }
	/// Whether the batch has grown enough that the next draw should flush first: its staged and uploaded bytes,
	/// or its draws (BatchDrawLimit).  Counts the flushes the draw limit asks for.
	bool Batch_Is_Full();
	/// The scene depth-stencil format; colour-only passes omit that attachment.
	unsigned int Depth_Format() const { return DepthFormat; }
	/// Sampling is optional on older devices. The selected depth format supports this complete usage.
	unsigned int Depth_Usage() const;
	bool Supports_Scene_Depth() const { return DepthSampleable; }
	/// Independently resolves the complete source depth into a caller-owned same-size R32 texture.
	/// Submits prior readers/writers first. Destination must not alias either source attachment;
	/// only successful submission makes the result usable. Does not touch water snapshot identity.
	bool Capture_Scene_Depth(const SdlTarget &source, SDL_GPUTexture *destination);
    /// Same-format independent colour copy; submits older readers before overwriting.
    bool Capture_Scene_Colour(const SdlTarget &source, SDL_GPUTexture *destination);

	/// Flush, then the back buffer to the window through the gamma ramp (null: none, a straight blit).
	bool Present(const uint16_t (*ramp)[256]);
	/// Successful visible swapchain submissions; excludes offscreen, hidden and missing drawables.
	/// This is an API-return serial, not GPU completion or physical scanout timing.
	uint64_t Visible_Present_Submissions() const { return VisiblePresentSubmissions; }
	/// The claimed window's presentation policy. No window is a no-op, including
	/// -offscreen's independent pacer. Unsupported immediate mode falls back to VSYNC.
	bool Configure_Presentation(bool vsync);
	bool Presentation_Ready() const { return Window == NULL || PresentationKnown; }
	bool Using_VSync() const { return Window != NULL && VSync; }

	/// PERF1's timing aid (PosixDevice9's ZH_GPU_TIMING): with Serialize_Submits, every submit waits for
	/// its fence, so the waits add up to the GPU's time for the work (CPU and GPU no longer overlap, so a
	/// serialized run is a measurement, not a frame rate).  Take_Timing hands over, and zeroes, what was
	/// spent since the last call: in mid-frame flushes, the fence waits, and how many flushes there were.
	void Serialize_Submits(bool serialize) { SerializeSubmits = serialize; }
	bool Submits_Are_Serialized() const { return SerializeSubmits; }
	/// Two kinds of Present since the last call that the display did not pace, so their times are not the
	/// panel's: not_visible, made while SDL called the window hidden, occluded or minimised (macOS hands such a
	/// window drawables and does not wait for vsync: a -hiddenwindow run, a locked session); not_shown, whose
	/// swapchain gave no drawable at all, so nothing reached the display.
	void Take_Timing(double & flush_ms, double & fence_ms, unsigned int & flushes, double & acquire_ms,
		double & offscreen_ms, unsigned int & not_visible, unsigned int & not_shown);
	void Enable_Water_Gpu_Timing();
	SdlWaterGpuTiming Take_Water_Gpu_Timing();
	bool Water_Gpu_Timing_Enabled() const { return WaterGpuTimer && !WaterGpuTimingFailed; }
	void Mark_Water_Timing_Mirror(SDL_GPUTexture *texture);
	/// Every windowed Present so far made to a window that was not visible, and with no drawable.
	unsigned int Presents_Not_Visible() const { return NotVisibleTotal; }
	unsigned int Presents_Not_Shown() const { return NotShownTotal; }
	/// Mid-frame flushes (Flush) since the frame was made, the most that were ever submitted and not yet done
	/// at once, and how many times a flush waited because the ring was full (Flush_Limit).
	unsigned int Flushes_Total() const { return FlushesTotal; }
	unsigned int Flushes_In_Flight_Most() const { return FlushInFlightMost; }
	unsigned int Flush_Waits() const { return FlushWaits; }
	unsigned int Flush_Limit() const { return FlushLimit; }
	/// The flushes the draw limit asked for, and the limit.
	unsigned int Draw_Limit_Flushes() const { return DrawLimitFlushes; }
	unsigned int Batch_Draw_Limit() const { return BatchDrawLimit; }

	/// -offscreen, the game with no window: Present draws the gamma pass into a display texture of the back
	/// buffer's size, as it would into a swapchain's, and keeps at most two frames on the GPU, which a
	/// swapchain otherwise does (SDL frees what a submit left only as the GPU finishes it; a loop that
	/// never waits runs ahead without bound).  With hz, the frames are paced at hz a second, each on the
	/// next tick as vsync would put it.  Both waits add up in offscreen_ms, not acquire_ms.  The tests'
	/// offscreen frames never ask for this: their Present stays a flush and a copy to the front.
	void Set_Offscreen_Presents(unsigned int hz);
	bool Offscreen_Presents() const { return OffscreenPresents; }

	/// Present into a texture of the caller's, of Target_Format(), instead of the window: the test's
	/// window.  The back buffer's size must be the target's.
	bool Present_To(SDL_GPUTexture * target, unsigned int width, unsigned int height, const uint16_t (*ramp)[256]);

	/// The texture's pixels, B8G8R8A8 rows top first, width * 4 bytes each.  Flushes first.
	bool Read_Back(SDL_GPUTexture * texture, unsigned int width, unsigned int height, std::vector<uint8_t> & bgra);
	// Bank depth is already R32_FLOAT, not a depth attachment to resolve again.
	bool Read_Water_Depth(SDL_GPUTexture *texture, unsigned width, unsigned height, std::vector<float> &depth);
	// Preview only: replace this target's water inputs after drawing reconstructed occlusion.
	// The supplied images stay exact; the next clear or Present invalidates them normally.
	bool Inject_Water_Snapshot(const SdlTarget &target, const std::vector<uint8_t> &bgra, const std::vector<float> &depth);


	/// Diagnostic readback of a sampleable depth texture, resolved to R32_FLOAT first.
	bool Read_Depth(SDL_GPUTexture *texture, unsigned width, unsigned height, std::vector<float> &depth);

	/// Writes B8G8R8A8 pixels into the back buffer (the gamma test's input picture).
	bool Upload_Back_Buffer(const std::vector<uint8_t> & bgra);

	SDL_GPUDevice * Device() const { return GpuDevice; }
	SDL_GPUTexture * Back_Buffer() const { return BackBuffer; }
	/// What the last Present showed: the back buffer is copied here at each Present, so the front buffer
	/// (GetFrontBufferData) is the presented picture whenever it is asked for (A3d).
	SDL_GPUTexture * Front_Copy() const { return FrontCopy; }
	/// Opaque scene before the first water draw, cached per actual colour/depth target and frame.
	SDL_GPUTexture * Water_Background(const SdlTarget &source);
	/// Device depth (0..1), resolved into an independent R32_FLOAT texture between render passes.
	/// Null if sampled depth is unsupported. Never aliases the depth attachment used by water.
	SDL_GPUTexture * Water_Depth(const SdlTarget &source);
	SDL_GPUTexture * Scene_Depth(const SdlTarget &source);
	/// Read-only lookup; never captures after water/overlays have already changed the scene.
	SDL_GPUTexture * Ready_Water_Depth(const SdlTarget &source, uint64_t &serial) const;
	SDL_GPUTexture * Ready_Scene_Depth(const SdlTarget &source, uint64_t &serial) const { return Ready_Water_Depth(source, serial); }
	/// Allocate the immutable FFT inputs without choosing the first frame's time or cascades.
	void Prewarm_Ocean(unsigned resolution);
	/// Lazy, GPU-only Phillips spectrum/IFFT. Previous draws finish recording before maps change;
	/// repeated paused times reuse the same field. Failure leaves the analytic water fallback usable.
	/// HeadedCascades may omit broad fields; a later AllCascades request completes them at this phase.
	bool Prepare_Ocean(float time, unsigned resolution = WaterFftSpectrum::Resolution,
		unsigned cascades = WaterFftSpectrum::AllCascades);
	unsigned Ocean_Ready_Cascades() const {
		return OceanReady ? OceanReadyCascades : 0;
	}
	/// Changes with phase/resource replacement, but not same-phase completion of missing broad fields.
	uint64_t Ocean_Generation() const {
		return OceanGeneration;
	}
	WaterFftSpectrum::Configuration Ocean_Configuration() const;
	/// Deterministic allocation-failure regression hook; never used by ordinary rendering.
	void Fail_Next_Ocean_Rebuild_For_Test() { FailNextOceanRebuild=true; }
	void Fail_Next_Ocean_Array_For_Test() { FailNextOceanArray=true; }
	void Fail_Next_Ocean_Compute_Pass_For_Test();
	void Fail_Next_Ocean_Headed_For_Test() {
		FailNextOceanHeaded = true;
	}
	uint64_t Ocean_Passes() const { return OceanPasses; }
	uint64_t Ocean_Copies() const { return OceanCopies; }
	uint64_t Water_Colour_Captures() const { return WaterColourCaptures; }
	uint64_t Water_Depth_Captures() const { return WaterDepthCaptures; }
	/// Declare all scene consumers before water writes. Undemanded channels stay unavailable
	/// until a source clear or the next frame; late consumers cannot capture earlier water.
	void Prepare_Water_Snapshot(const SdlTarget &source, bool colour, bool depth);
	/// In direct-array mode each logical map returns the shared array; samplers must
	/// use Texture2DArray with the logical index as their layer.
	bool Ocean_Array_Output() const;
	bool Ocean_Uses_Compute_Fft() const;
	SDL_GPUTexture * Ocean_Map(unsigned int index) const;
	SDL_GPUTexture * Ocean_Array() const;
	SDL_GPUSampler * Ocean_Sampler() const;
	uint64_t Ocean_Updates() const { return OceanUpdates; }

	// Immutable clean depth/rotation fields. Replacements retire with recorded users.
	bool Prepare_Clean_Water(const WaterCleanPrecompute::Image &depth,const WaterCleanPrecompute::Image &rotation);
	void Clear_Clean_Water();
	SDL_GPUTexture *Clean_Water_Texture(unsigned index) const {return index<2?CleanWaterTextures[index]:nullptr;}
	SDL_GPUSampler *Clean_Water_Sampler(unsigned index) const {return index<2?CleanWaterSamplers[index]:nullptr;}
	uint64_t Clean_Water_Uploads(unsigned index) const {return index<2?CleanWaterUploads[index]:0;}

	// Allocated and dispatched only by the optional water path tracing mode.
	bool Prepare_Water_Path(const std::vector<WaterPathTracing::Triangle> &triangles,
		const WaterPathTracing::View &view, uint64_t revision = 0,
		const WaterPathTracing::PrimaryMaterialPacket *materials = nullptr, bool hardware = false, bool hardwarePath = false,
		size_t staticTriangleCount = 0);
	/// False retains resources when submission or native GPU retirement cannot be proved.
	bool Clear_Water_Path();
	SDL_GPUTexture *Water_Path_Texture() const;
	// Diagnostic only: raw RGBA32F {distance, packed triangle ID, baryU, baryV}.
	SDL_GPUTexture *Water_Hardware_Hits() const;
	bool Water_Hardware_Available(bool pathTracing = false) const;
	SDL_GPUTexture *Water_Hardware_Transport() const;
	SDL_GPUSampler *Water_Path_Sampler() const;
	std::string Water_Path_Report() const;

	/// Bounded GPU coastal history; callers install one immutable graph across all levels.
	/// Same revision with changed bytes is rejected. Empty graphs clear the feature.
	bool Install_Coastal_Surf(uint64_t revision,const std::vector<WaterCoastalSurf::Node> &nodes,double spacing);
	/// Known-format RGBA32F 256x256 target owned by this frame. The caller renders the current
	/// incident Field here, then supplies this exact target to Prepare. No arbitrary native
	/// texture metadata is trusted; SDL offers no public texture format/dimension query.
	SdlTarget Coastal_Surf_Field_Target(uint64_t revision) const;
	/// Render the incident Field only for Sample/GapDecay. First/reset Prepare clears to
	/// density=age=height=0, rate=-1; it consumes no field. Call Prepare even when not due
	/// to observe clock advances/rewinds without repeating GPU work at paused times.
	bool Coastal_Surf_Field_Due(uint64_t revision,double water_time) const;
	bool Prepare_Coastal_Surf(uint64_t revision,double water_time,const SdlTarget &field);
	/// Production path: when due, sample only an already prepared matching-phase ocean,
	/// then record incident/reaction/diffusion atomically. Never updates the FFT itself.
	/// On false, caller must disable coastal composition for this draw, not use stale data.
	bool Prepare_Coastal_Surf_From_Ocean(uint64_t revision,double water_time);
	bool Clear_Coastal_Surf();
	/// Borrowed handles remain valid until Clear or a different successful Install. Prepare
	/// can rotate the state handle; resolve it after Prepare for each immutable recorded draw.
	SDL_GPUTexture * Coastal_Surf_State(uint64_t revision) const;
	/// Domain indices: 0 world,1 coast,2 surface,3 admission,4 neighbour IDs (index+1).
	SDL_GPUTexture * Coastal_Surf_Domain(unsigned index,uint64_t revision) const;
	SDL_GPUSampler * Coastal_Surf_Sampler(uint64_t revision) const;
	double Coastal_Surf_Time(uint64_t revision) const;
	unsigned Coastal_Surf_Nodes(uint64_t revision) const;
	uint64_t Coastal_Surf_Updates() const { return CoastalSurfUpdates; }
	uint64_t Coastal_Surf_Installs() const { return CoastalSurfInstalls; }
	/// One active camera-view lookup across all water levels. Set caches/validates CPU
	/// IDs and weights; Prepare uploads changed lookup and composes density/age moments
	/// from the current history in one submission. Missing weights stay zero.
	bool Set_Coastal_Surf_View(uint64_t revision,const WaterShoreHistory::Mapping &mapping,
		double level,const std::vector<WaterCoastalSurf::Lookup> &lookups);
	bool Prepare_Coastal_Surf_View(uint64_t revision);
	bool Clear_Coastal_Surf_View();
	/// Only current-state, successfully submitted output is exposed; B/A are zero.
	SDL_GPUTexture *Coastal_Surf_View(uint64_t revision,double level) const;
	SDL_GPUSampler *Coastal_Surf_View_Sampler(uint64_t revision,double level) const;
	double Coastal_Surf_View_Time(uint64_t revision,double level) const;
	uint64_t Coastal_Surf_View_Sets() const { return CoastalSurfViewSets; }
	uint64_t Coastal_Surf_View_Updates() const { return CoastalSurfViewUpdates; }

	unsigned int Width() const { return BackWidth; }
	unsigned int Height() const { return BackHeight; }
	/// The back buffer's format, and so what a Present_To target has to be.
	static unsigned int Target_Format();

private:
	SDL_GPUTexture *CleanWaterTextures[2]={nullptr,nullptr};
	int CleanWaterWidth[2]={}, CleanWaterHeight[2]={};
	SDL_GPUSampler *CleanWaterSamplers[2]={nullptr,nullptr};
	uint64_t CleanWaterRevisions[2]={0,0},CleanWaterFailed[2]={0,0},CleanWaterUploads[2]={0,0};
	struct PathResources;
	PathResources *WaterPath = nullptr;
	int WaterPathUploadRefusalForTest = -1;
	/// Submits, and with SerializeSubmits waits for the fence, adding the wait to FenceMs.
	bool Submit(struct SDL_GPUCommandBuffer * commands);
	static constexpr unsigned NoWaterTimestamp = UINT32_MAX;
	void Release_Water_Timestamps();
	void Reset_Water_Timestamps(SDL_GPUCommandBuffer *);
	unsigned Begin_Water_Timestamps(SDL_GPUCommandBuffer *, SdlWaterGpuTiming::Pass);
	void End_Water_Timestamps(SDL_GPUCommandBuffer *, unsigned);
	void Collect_Water_Timestamps(SDL_GPUCommandBuffer *, bool completed);
	bool SerializeSubmits;
	double FlushMs;
	double FenceMs;
	unsigned int Flushes;
	double AcquireMs;		///< waiting in SDL_WaitAndAcquireGPUSwapchainTexture: the display's pacing, not work
	unsigned int NotVisible;		///< Presents to a hidden, occluded or minimised window since the last Take_Timing
	unsigned int NotVisibleTotal;	///< and since the frame was made
	unsigned int NotShown;			///< Presents with no drawable since the last Take_Timing
	unsigned int NotShownTotal;		///< and since the frame was made
	uint64_t VisiblePresentSubmissions;
	unsigned int ShownWidth;		///< the swapchain's size at the last Present that had one, which stderr gives
	unsigned int ShownHeight;		///< whenever it changes: the back buffer is scaled to it
	/// The mid-frame flushes still in flight, oldest first.  Each holds its command buffer, and on Direct3D 12
	/// the two descriptor heaps SDL gives every command buffer, until the GPU is done with it.  Unbounded, a
	/// slow GPU can let them pile up until the driver makes no more heaps; FlushLimit bounds them.
	std::vector<struct SDL_GPUFence *> FlushFences;
	unsigned int FlushLimit;			///< the most allowed in flight (ZH_GPU_FLUSH_LIMIT; 0: no limit)
	unsigned int FlushesTotal;
	uint64_t FlushFailureSerial = 0;
	unsigned int FlushInFlightMost;
	unsigned int FlushWaits;
	/// The most draws one batch records before the next draw flushes it.  A Direct3D 9 driver submits a full
	/// command buffer on its own, presented or not; a batch that only ended at Present grew without bound when
	/// the game drew and did not present (a campaign quickstart's movie: minutes, in one command buffer).
	/// ZH_GPU_BATCH_DRAWS=<n> (0: no limit).
	unsigned int BatchDrawLimit;
	unsigned int DrawLimitFlushes;
	double OffscreenMs;		///< -offscreen's waits: frames in flight, and the pacer
	bool OffscreenPresents;
	unsigned int OffscreenHz;
	SDL_GPUTexture * DisplayTexture;	///< -offscreen's stand-in for the swapchain's texture
	struct SDL_GPUFence * InFlight[2];
	unsigned int InFlightNext;
	uint64_t NextTickNs;
	bool Submit_Offscreen(struct SDL_GPUCommandBuffer * commands);
	bool Submit_Flush(struct SDL_GPUCommandBuffer * commands);

	SdlGpuFrame();
	bool Create_Targets(unsigned int width, unsigned int height);
	void Release_Targets();
	void Release_Scene_Targets();
	struct WaterShadingTarget {
		SdlTarget Surface = {};
		SDL_GPUGraphicsPipeline *LoadDepth = nullptr; // borrowed from WaterDepthPipelines
		uint64_t LastFrame = 0;
		bool Failed = false;
	};
	WaterShadingTarget &Water_Shading_Target(const SdlTarget &, unsigned divisor);
	bool Prepare_Water_Shading_Pipelines(unsigned format);
	bool Create_Water_Shading_Target(WaterShadingTarget &, unsigned format, unsigned divisor);
	void Release_Water_Shading_Target(WaterShadingTarget &);
	void Release_Multisample_Targets();
	bool Prepare_Multisample_Target(unsigned slot);
	struct SDL_GPURenderPass *Begin_Multisample_Pass(SDL_GPUCommandBuffer *, const SdlTarget &);
	bool Flush(const SdlTarget *colourSource, SDL_GPUTexture *colourDestination, bool *colourCopied);
	bool Record_Batch(struct SDL_GPUCommandBuffer * commands);
	bool Record_Passes(struct SDL_GPUCommandBuffer * commands, SDL_GPUBuffer * stream);
	bool Begin_Pass(struct SDL_GPUCommandBuffer * commands, const SdlTarget & target, bool clear_colour, bool clear_depth,
		bool clear_stencil, uint32_t argb, float z, uint32_t stencil_value, struct SDL_GPURenderPass ** pass);
	SDL_GPUGraphicsPipeline * Clear_Pipeline(unsigned int which, const SdlTarget &target);
	void End_Batch();
	unsigned NativeRecordRefusalsForTest = 0;
	bool FailNextResize = false;
	void Append_Native_Draw(const SdlTarget &, const SdlRecordedDraw &, const SdlNativeUniformBlock *, unsigned);
	bool Present_Into(struct SDL_GPUCommandBuffer * commands, SDL_GPUTexture * target, unsigned int width,
		unsigned int height, unsigned int format, const uint16_t (*ramp)[256]);
	SDL_GPUGraphicsPipeline * Gamma_Pipeline(unsigned int format);
	bool Upload_Ramp(struct SDL_GPUCommandBuffer * commands, const uint16_t (*ramp)[256]);
	void Finish_Ramp_Upload(bool submitted);

	SDL_GPUDevice * GpuDevice;
	SDL_Window * Window;				///< C2's, claimed; null for an offscreen frame
	bool VSync;					///< last confirmed swapchain mode; SDL claims a window with VSYNC
	bool PresentationKnown;		///< a failed backend change must be retried, never treated as a cache hit
	SDL_GPUTexture * BackBuffer;
	SDL_GPUTexture * DepthStencil;
	SdlTarget ScaledScene = {};
	int SceneScale = 100;
	SDL_GPUTexture * FrontCopy;			///< the last presented picture
	SDL_GPUTexture * SunShadowTexture = NULL;
	SDL_GPUGraphicsPipeline *SunMergePipeline = nullptr;
	unsigned SunMergeFormat = 0;
	struct SmokeResources;
	SmokeResources *Smoke = NULL;
	bool SmokeFailed = false;
	unsigned SmokeCount = 0;
	bool Create_Sun_Smoke();
	void Release_Sun_Smoke();
	void Release_Sun_Shadow();
	bool Fail_Sun_Smoke(const char *reason);
	unsigned int SunShadowSize = 0;
	struct WaterSnapshot
	{
		SdlTarget Source;
		SDL_GPUTexture *Colour, *Depth;
		bool ColourReady, DepthReady, Frozen;
		uint64_t UsedFrame;
		uint64_t CaptureSerial;
	};
	std::vector<WaterSnapshot> WaterSnapshots; // at most eight; replaced resources retire with their batch
	uint64_t SceneFrame = 0, SceneGeneration = 0, DeviceGeneration = 0;
	uint64_t WaterFrame = 0;
	bool TriedWaterGpuTiming = false, WaterGpuTimingFailed = false;
	ZHR_SDLGpuTimer *WaterGpuTimer = nullptr;
	std::vector<SDL_GPUTexture *> WaterTimingMirrors;
	SDL_GPUCommandBuffer *WaterTimerBatch = nullptr;
	SdlWaterGpuTiming WaterGpuTiming;
	SdlWaterGpuTiming::Pass WaterTimerPasses[64] = {};
	unsigned WaterTimerCount = 0;
	uint64_t WaterCaptureSerial = 0;
	uint64_t WaterColourCaptures = 0, WaterDepthCaptures = 0;
	bool DepthSampleable = false;
	SDL_GPUShader *SceneDepthVertex = NULL, *SceneDepthPixel = NULL;
	SDL_GPUGraphicsPipeline *SceneDepthPipeline = NULL;
	SDL_GPUSampler *SceneDepthSampler = NULL;
	SDL_GPUShader *WaterCompositePixel = nullptr, *WaterDepthPixel = nullptr;
	SDL_GPUGraphicsPipeline *WaterDepthPipelines[2] = {}; // BGRA8 and FP16, independent of resolution
	SDL_GPUSampler *WaterLinearSampler = nullptr;
	// Retain each size until its last batch is submitted, including mid-frame settings changes.
	WaterShadingTarget WaterShadingTargets[2][2]; // Full / 2 and Full / 4, BGRA8 and FP16
	unsigned RequestedSamples = 0, SceneSamples = 0;
	SDL_GPUTexture *MultisampleDepth = nullptr;
	SDL_GPUShader *MultisampleLoadPixel = nullptr;
	struct MultisampleTarget {
		SDL_GPUTexture *Colour = nullptr;
		SDL_GPUGraphicsPipeline *Load = nullptr;
		bool Failed = false;
	} MultisampleTargets[2]; // BGRA8 back buffer and FP16 post scene
	struct OceanResources;
	OceanResources *Ocean = NULL;
	bool OceanFailed = false, OceanReady = false;
	float OceanTime = 0;
	unsigned OceanReadyCascades = 0;
	uint64_t OceanGeneration = 0;
	uint64_t OceanUpdates = 0, OceanPasses = 0, OceanCopies = 0;
	uint64_t OceanPrepareFrame = UINT64_MAX;
	unsigned OceanFailedResolution = 0, OceanRequestedResolution = 0;
	bool FailNextOceanArray=false;
	bool FailNextOceanHeaded = false;
	bool FailNextOceanRebuild = false;
	bool Create_Ocean(WaterFftSpectrum::Configuration configuration);
	bool Upload_Ocean_Spectrum(bool cycle=false);
	bool Update_Ocean_Maps(float time, bool headedOnly, bool compute);
	void Release_Ocean();
	bool Fail_Ocean(const char *reason);

	struct CoastalSurfResources;
	CoastalSurfResources *CoastalSurf=NULL;
	uint64_t CoastalSurfUpdates=0,CoastalSurfInstalls=0;
	void Release_Coastal_Surf();
	bool Prepare_Coastal_Surf_Impl(uint64_t revision,double time,const SdlTarget &field,bool from_ocean);
	struct CoastalSurfViewResources;
	CoastalSurfViewResources *CoastalSurfView=NULL;
	uint64_t CoastalSurfViewSets=0,CoastalSurfViewUpdates=0;
	void Release_Coastal_Surf_View();

	WaterSnapshot *Water_Snapshot(const SdlTarget &source, bool colour, bool depth, bool capture = true);
	void Invalidate_Water_Snapshots(SDL_GPUTexture *colour, SDL_GPUTexture *depth);
	void Refresh_Water_Snapshots();
	bool Create_Scene_Depth_Pipeline();
	bool Resolve_Scene_Depth(struct SDL_GPUCommandBuffer *commands, SDL_GPUTexture *source,
		SDL_GPUTexture *destination, unsigned int width, unsigned int height);
	bool Copy_To_Front(struct SDL_GPUCommandBuffer * commands);
	unsigned int DepthFormat;			///< an SDL_GPUTextureFormat: D24S8 where there is one, else D32S8
	unsigned int BackWidth;
	unsigned int BackHeight;

	// The batch.  A command is a clear or a draw, in the order the engine asked for them.
	struct Command
	{
		bool IsDraw;
		uint32_t Draw;					///< into Draws
		uint32_t ParticleFirst, ParticleCount; ///< Zero count uses the draw's ordinary range.
		bool IsRect;					///< a clear draw over Rect, not a load operation
		int32_t Rect[4];				///< x, y, width, height
		uint32_t Target;				///< into Targets: where a clear or draw goes
		bool IsBlit;					///< a copy between textures, Rect to BlitRect
		bool IsWaterColourSnapshot;
		bool IsDepthSnapshot;		///< sampled depth to R32_FLOAT, with neither scene attachment bound
		SDL_GPUTexture * BlitSource;
		SDL_GPUTexture * BlitDestination;
		int32_t BlitRect[4];
		bool BlitLinear;
		bool Colour, Depth, Stencil;	///< a clear's
		uint32_t Argb;
		float Z;
		uint32_t StencilValue;
	};
	struct Upload
	{
		SDL_GPUBuffer * Buffer;			///< or
		SDL_GPUTexture * Texture;
		unsigned int Level, Width, Height;
		uint32_t Offset, Size;
		bool CycleTexture;
	};
	std::vector<Command> Commands;
	std::vector<SdlTarget> Targets;		///< this batch's, in first use order
	SdlTarget CurrentTarget;
	bool TargetSet;						///< CurrentTarget was given; the back buffer otherwise
	struct ScratchDepth { SDL_GPUTexture * Texture; uint32_t Width, Height; };
	std::vector<ScratchDepth> ScratchDepths;
	uint32_t Target_Index();
	std::vector<SdlRecordedDraw> Draws;
	size_t ParticleRepeats = 0;
	uint64_t ParticleBindingsReused = 0;
	std::vector<ArenaByte> StreamBytes;
	std::vector<ArenaByte> UploadBytes;
	std::vector<ArenaByte> ConstantBytes;
	uint32_t LastConstants[2][SdlRecordedDraw::MAXIMUM_UNIFORM_SLOTS], LastConstantsSize[2][SdlRecordedDraw::MAXIMUM_UNIFORM_SLOTS];
	std::vector<Upload> Uploads;
	std::vector<SDL_GPUTexture *> DeadTextures;
	std::vector<SDL_GPUBuffer *> DeadBuffers;
	uint64_t BatchNumber;
	SDL_GPUShader * ClearVertex;			///< the clear draw's programs, and its pipelines by what it clears
	SDL_GPUShader * ClearPixel;
	struct ClearPipelineEntry {
		unsigned Which, ColourFormat, DepthFormat;
		SDL_GPUGraphicsPipeline *Pipeline;
	};
	std::vector<ClearPipelineEntry> ClearPipelines;
	SDL_GPUBuffer * StreamBuffer;		///< the staging stream on the GPU, grown as needed
	uint32_t StreamBufferSize;
	struct SDL_GPUTransferBuffer * Transfer;
	uint32_t TransferSize;

	// The gamma pass, made the first time a ramp is not the identity.
	SDL_GPUShader * GammaVertex;
	SDL_GPUShader * GammaPixel;
	SDL_GPUGraphicsPipeline * GammaPipeline;
	unsigned int GammaPipelineFormat;
	SDL_GPUTexture * RampTexture;		///< 256 x 1, the three ramps in R, G and B
	SDL_GPUSampler * PointSampler;
	uint16_t UploadedRamp[3][256];	///< raw channels: compare before packing or allocating
	bool UploadedRampValid;			///< published only after its command buffer was submitted
	bool RampUploadPending;			///< recorded this frame; a failed frame must retry it
};

/// Whether the three ramps are D3D9's identity, value i as i * 257, which Present takes as a blit.
bool Sdl_Gamma_Is_Identity(const uint16_t (*ramp)[256]);

#endif // SDLGPUFRAME_H
