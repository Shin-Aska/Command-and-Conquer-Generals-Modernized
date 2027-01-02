namespace RigidOrderedRanges {struct Shared;struct Range;}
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
** The Direct3D 9-shaped device off Windows (decision 7): what d3d9.dll is on Windows, behind the same
** interfaces (Platform/D3D9Posix.h), so WW3D2 and W3DDevice keep every D3D9 call they make.
**
** The device's files, and what each holds:
**   - this header; PosixDirect3D9.cpp (the adapter, its modes, CreateDevice and Reset);
**     PosixDevice9.cpp (the device's state, bindings, scenes, presentation, shaders and draws);
**   - phase A2: PosixDevice9Resources.cpp (every resource-creating and surface method, Clear,
**     and Create_Implicit_Surfaces); PosixD3D9Caps.cpp (the caps, the Check* answers and the adapter
**     identifier); the resource classes, in files of their own.
**
** No window is a real case, not an error: -headless starts no video, so the device is made with a null
** RenderWindow and must work as Windows' -headless device on its hidden window does - resources and
** state for real, and draws that are never seen.  So with no window a draw succeeds and does nothing;
** with a window, a fixed-function draw is recorded on SDL3 GPU (A3c), and what A3c cannot draw yet is
** refused: counted by reason, logged once, and D3D_OK, as dx11backend does.
**
** Reference counting is COM's: every object is born with one reference, Release deletes at zero, a Get
** method AddRefs what it hands out, and binding an object (SetTexture, SetStreamSource, ...) holds a
** reference until something else is bound or the device goes.  Counts are atomic: WW3D2's texture
** loader thread creates textures while the main thread draws.
*/

#pragma once
#include "LegacyRenderDispatch.h"

#ifndef POSIXDEVICE9_H
#define POSIXDEVICE9_H
#include "Platform/Skinning.h"

#include "Platform/RendererCapabilities.h"
#include "Platform/RenderLighting.h"
#include "Platform/RenderPost.h"
#include "Platform/RenderTypes.h"
#include "Platform/D3D9Posix.h"
#include "Platform/WaterShoreOverlay.h"
#include "Platform/WaterCoastalRender.h"
#include "Platform/WaterCleanRender.h"
#include "Platform/WaterHullVisualLayout.h"
#include "Platform/WaterAircraftRipple.h"
#include "Platform/RenderWarmup.h"
#include <memory>

#include <atomic>
#include <map>
#include <string>
#include <vector>
enum class SdlSceneCapturePhase;

namespace ProjectedShadowGpu { struct Descriptor; }
struct SdlGpuParticlesContext;
class SdlGpuFrame;
class SdlPipelineCache;
class SdlProgramCache;
namespace veg { class SceneRenderer; }
class SdlResourceMirrors;
class SdlSamplerCache;
namespace SunShadow { struct InstancedCasterRun; }
struct CombinerDescription;
struct VertexPipelineDescription;
struct SdlVertexConstants;
struct SdlPixelConstants;
struct SdlWaterPixelConstants;
struct SdlWaterVisualPixelConstants;
struct SdlProgram;
struct SdlMainViewSnapshot;
enum class SdlSceneCapturePhase;

/// AddRef and Release for one of the interfaces, counted as COM counts.
template <class Interface>
class PosixRefCounted : public Interface
{
public:
	uint32_t AddRef() override { return ++References; }
	uint32_t Release() override
	{
		const uint32_t left = --References;
		if (left == 0) {
			delete this;
		}
		return left;
	}

protected:
	PosixRefCounted() : References(1) {}
	virtual ~PosixRefCounted() {}

private:
	std::atomic<uint32_t> References;
};

/// Holds a reference to whatever it is given, dropping the one it held: a binding slot.
template <class Object>
inline void Posix_Bind(Object *&slot, Object *object)
{
	if (object != NULL) {
		object->AddRef();
	}
	if (slot != NULL) {
		slot->Release();
	}
	slot = object;
}

/// Hands out what a slot holds, with a reference of the caller's own, as D3D9's Get methods do.
template <class Object>
inline RenderResult Posix_Hand_Out(Object *slot, Object **out)
{
	if (out == NULL) {
		return D3DERR_INVALIDCALL;
	}
	*out = slot;
	if (slot != NULL) {
		slot->AddRef();
	}
	return D3D_OK;
}

//-------------------------------------------------------------------------------------------------
// The adapter: Direct3DCreate9's object.
//-------------------------------------------------------------------------------------------------

class PosixDirect3D9 : public PosixRefCounted<IDirect3D9>
{
public:
	PosixDirect3D9();

	unsigned int GetAdapterCount() override;
	RenderResult GetAdapterIdentifier(unsigned int adapter, RenderUInt32 flags, D3DADAPTER_IDENTIFIER9 *identifier) override;
	unsigned int GetAdapterModeCount(unsigned int adapter, D3DFORMAT format) override;
	RenderResult EnumAdapterModes(unsigned int adapter, D3DFORMAT format, unsigned int mode, D3DDISPLAYMODE *display_mode) override;
	RenderResult GetAdapterDisplayMode(unsigned int adapter, D3DDISPLAYMODE *mode) override;
	RenderResult CheckDeviceType(unsigned int adapter, D3DDEVTYPE type, D3DFORMAT display_format,
		D3DFORMAT back_buffer_format, int windowed) override;
	RenderResult CheckDeviceFormat(unsigned int adapter, D3DDEVTYPE type, D3DFORMAT adapter_format, RenderUInt32 usage,
		D3DRESOURCETYPE resource_type, D3DFORMAT check_format) override;
	RenderResult CheckDeviceMultiSampleType(unsigned int adapter, D3DDEVTYPE type, D3DFORMAT surface_format,
		int windowed, D3DMULTISAMPLE_TYPE multisample, RenderUInt32 *quality_levels) override;
	RenderResult CheckDepthStencilMatch(unsigned int adapter, D3DDEVTYPE type, D3DFORMAT adapter_format,
		D3DFORMAT render_target_format, D3DFORMAT depth_stencil_format) override;
	RenderResult GetDeviceCaps(unsigned int adapter, D3DDEVTYPE type, D3DCAPS9 *caps) override;
	RenderResult CreateDevice(unsigned int adapter, D3DDEVTYPE type, RenderWindow focus_window,
		RenderUInt32 behaviour_flags, D3DPRESENT_PARAMETERS *parameters, IDirect3DDevice9 **device) override;
};

//-------------------------------------------------------------------------------------------------
// The device.
//-------------------------------------------------------------------------------------------------

class PosixDevice9 : public PosixRefCounted<IDirect3DDevice9>
{
public:
	enum
	{
		RENDER_STATE_COUNT = 256,		// D3DRENDERSTATETYPE's values are all below this
		TEXTURE_STAGE_COUNT = 8,
		TEXTURE_STAGE_STATE_COUNT = 33,	// D3DTEXTURESTAGESTATETYPE's values are all below this
		SAMPLER_COUNT = 16,
		SAMPLER_STATE_COUNT = 14,		// D3DSAMPLERSTATETYPE's values are all below this
		TRANSFORM_COUNT = 512,			// D3DTS_WORLDMATRIX(255) is 511
		LIGHT_COUNT = 8,
		CLIP_PLANE_COUNT = 6,
		STREAM_COUNT = 16,
		RENDER_TARGET_COUNT = 4,
		VERTEX_SHADER_CONSTANT_COUNT = 256,
		// Existing water uses c0-c175; exact mesh metadata is c176-c183 and material
		// optics uses c190. c192-c895 supplies the three bounded fragment packet blocks.
		// The SDL-only aircraft packet follows the unchanged common hull bank.
		PIXEL_SHADER_CONSTANT_COUNT = WaterAircraftRipple::EndRegister
	};
	static_assert(WaterAircraftRipple::Register == WaterHullVisualLayout::PixelRegisterCount,
		"aircraft packet must follow the common hull bank");

	PosixDevice9(PosixDirect3D9 *adapter, RenderWindow window, const D3DPRESENT_PARAMETERS &parameters);

	bool Fill_Sun_Smoke(const float *casters, unsigned count, float strength);
	void Set_Sun_Caster_Effect(unsigned effect, const float parameters[4]);
	void Get_Sun_Caster_Effect(unsigned &effect, float parameters[4]) const;
	void Set_Smoke_Glow(bool glow) { SmokeGlow = glow; }
    bool Hardware_Sun_Available() const;
    bool Prepare_Hardware_Sun(const float *positions, uint32_t vertexCount, uint64_t revision,
        const float towardsSun[3], float strength, const std::vector<uint32_t> &meshTriangleEnds,
        const std::vector<uint32_t> &buildingTriangleEnds);
    bool Hardware_Sun_Owns();
    bool Commit_Hardware_Sun_Depth();
    bool Hardware_Sun_Owns_Target(const struct SdlTarget &target) const;
    void Clear_Hardware_Sun(bool release = false);
	bool Begin_Sun_Shadow(unsigned size);
	bool Prove_Redundant_Sun_Geometry(const SunShadow::InstancedCasterRun *primary, unsigned primaryCount,
        const SunShadow::InstancedCasterRun *secondary, unsigned secondaryCount, unsigned *reason = nullptr);
	bool Draw_Instanced_Sun_Casters(const SunShadow::InstancedCasterRun *runs, unsigned runCount,
		const float *const *worlds, unsigned instanceCount);
	// Optional submission status is independent of whether the shadow image can be used.
	bool End_Sun_Shadow(bool *submission_ok = NULL);
	bool Set_Sun_Shadow_Parameters(float bias, float strength, float widest, float narrowest,
		float texelsPerGap, float unitsPerDepth, float skyFill);
	bool Sun_Receives_View();
	bool Sun_Owns_Scene_Shadows();
	bool Enter_Sun_Scene(bool eligible);
	void Leave_Sun_Scene(bool eligible);
	void Exclude_Sun_Receivers(bool exclude);
	bool Sun_Receivers_Excluded() const { return SunExclusions != 0 || SunSceneExclusions != 0; }
	bool Sun_Scene_Excluded() const { return SunSceneExclusions != 0; }
	void Clear_Sun_Shadow();
	std::string Sun_Shadow_Report();
	bool Read_Sun_Shadow(std::vector<float> &depth);

	// Render-only explicit metadata: never infers .wak ownership from texture names.
	bool Clean_Water_Bind(const WaterCleanPrecompute::Image *,const WaterCleanPrecompute::Image *,bool);
	void Mark_Water_Timing_Mirror();
	void Clean_Water_Clear();
	bool Coastal_Bind(uint64_t revision,const WaterCoastalDomain::Domain &domain,
		const WaterShoreHistory::Mapping &mapping,double level,const std::vector<WaterCoastalSurf::Lookup> &lookup);
	void Coastal_End() { CoastalActive=false; }
	void Shore_Begin(bool enabled);
	void Shore_End();
	void Shore_Patch(const WaterShoreOverlay::Quad *patch);
	void Water_Open_Sea(bool enabled) { WaterOpenSea = enabled; }
	void Shore_Track(const WaterShoreOverlay::Quad *track);
	// A synchronous water-patch scope may omit fully replaced analytic vertex heights only
	// after this succeeds. Index, cull, blend and fill changes are allowed inside the scope;
	// changing the FFT/vertex inputs is a contract violation, never an analytic fallback.
	uint64_t Begin_Prepared_Water_Fft();
	void End_Prepared_Water_Fft(uint64_t token);

	// What the resource code (PosixDevice9Resources.cpp) reads.
	const D3DPRESENT_PARAMETERS & Get_Present_Parameters() const { return Parameters; }
	RenderWindow Get_Window() const { return Window; }

	/// With a window, the SDL3 GPU frame the device draws and presents through (A3); without one, none.
	/// CreateDevice calls it; a window whose GPU device cannot be made fails the device, loudly.  A test
	/// asks for an offscreen frame on a device made without a window: it draws, and Present only flushes.
	RenderResult Create_Gpu_Frame(bool offscreen = false);
	/// -offscreen's presents, paced at hz a second (0: unpaced); SdlGpuFrame::Set_Offscreen_Presents.
	void Present_Offscreen(unsigned int hz);
	SdlGpuFrame * Get_Gpu() const { return Gpu; }
    // Private read-only census queries; no renderer object or packet fields.
    bool Supports_Ordered_Rigid(unsigned fvf) const;
    bool Inspect_Ordered_Rigid(RigidOrderedRanges::Shared &);
    bool Draw_Ordered_Rigid(const RigidOrderedRanges::Range *,const float *worlds,unsigned count);
    bool Validate_Ordered_Rigid(const RigidOrderedRanges::Shared &,const RigidOrderedRanges::Range &) const;
    // Retains the existing experimental archive symbol when layering the census.
	/// Complete native terrain projection, or no recorded draw on refusal.
	bool Draw_Projected_Shadow_Geometry(const ProjectedShadowGpu::Descriptor *,
		unsigned count, unsigned vertices, unsigned indices);
	void Begin_Post(const RenderPost::Settings &settings);
	void Set_Post_Environment(const LegacyPostEnvironment &environment);
	void Set_Post_Shroud(IDirect3DBaseTexture9 *, float seconds, bool written, float fogLight, bool fogged);
	bool Read_Sun_Post_View(struct SDL_GPUTexture *&, float sunFromWorld[16], float &bias, float &strength);
	bool Merge_Hardware_Sun_Depth(const struct SdlTarget &, const float *viewProjection, bool submit = true);
	void Set_Post_Warps(const RenderPost::Warp *, unsigned);
	void Set_Post_Heat(const float *, unsigned);
	bool Current_Gpu_Target(struct SdlTarget &target, std::string &error) { return Gpu && Resolve_Target(target, error); }
	unsigned Begin_Post_View(bool eligible, float nearPlane, float farPlane, bool reflection = false);
	bool Read_Main_View(SdlMainViewSnapshot &, bool capture, SdlSceneCapturePhase phase);
	bool Read_Particle_Context(SdlGpuParticlesContext &);
	void End_Post_View(unsigned previous);
	void Post_Sky(bool drawSky = true);
	void Post_Opaque(bool allowWorldAO);
	void Post_Before_Transparent();
	void Post_Water_Surface(const struct SdlTarget &, const struct SdlRecordedDraw &, const struct SdlPipelineKey &);
	void Finish_Post(bool fallback);
	bool Post_Replaces_Bloom() const;
	bool Post_Active() const;
	void Post_Stand_In(IDirect3DBaseTexture9 *, IDirect3DSurface9 *);
	bool Post_Target(IDirect3DSurface9 *, struct SdlTarget &) const;
	bool Post_Texture(IDirect3DBaseTexture9 *, struct SDL_GPUTexture *&);
	IDirect3DBaseTexture9 *Overlay_Shroud(float rect[4]) const;
	float Post_Additive_Gain(const struct SdlTarget &) const;
	void Release_Post();
	void Invalidate_Post_Route(); // called only after a successful device attachment replacement
	void Set_Headlights(const float *lights, unsigned count, const float gain[3]);
	void Set_Blast_Lights(const float *lights, unsigned count);
	bool Lights_Per_Pixel();
	void Set_Hemi_Ambient(bool enabled) { HemiAmbient = enabled; }
	void Set_Emissive(bool enabled) { EmissiveDraw = enabled; }
	void Set_Team_Glow(bool enabled) { TeamGlowDraw = enabled; }
	void Set_Glow_Draw(bool enabled) { GlowDraw = enabled; }
    void Allow_Particle_Enhancements(bool enabled) { ParticlesAllowed = enabled; }
    void Set_Soft_Particles(bool enabled) { SoftParticlesDraw = enabled; }
    void Set_Fire_Look(bool enabled) { FireLookDraw = enabled; }
    void Take_Particle_Depth();
    void Allow_Model_Effects(bool enabled) { ModelEffectsAllowed = enabled; }
    bool Model_Effects_Available() const { return Gpu && ModelEffectsAllowed; }
    bool Takes_Model_Effect(unsigned effect);
    void Set_Model_Effect(unsigned effect, const float parameters[4]);
    unsigned Requested_Model_Effect(float parameters[4]) const;
    unsigned Draw_Model_Effect();
    bool Effect_Main_View(SdlMainViewSnapshot &);
    bool Prepare_Classic_Water_Foam();
    SDL_GPUTexture *Classic_Water_Depth();
    void Refuse_Next_Foam_For_Test(unsigned flags) { FoamRefusalForTest = flags; }
    SDL_GPUTexture *Model_Colour();
    bool Build_Main_View_Constants(struct SdlEnginePixelConstants &, bool receiving);
    void Allow_Team_Glow(bool enabled) { TeamGlowAllowed = enabled; }
    void Refuse_Next_Model_For_Test(unsigned flags) { ModelRefusalForTest = flags; }
    void Refuse_Next_Team_Glow_For_Test(unsigned flags) { ModelRefusalForTest |= flags; }
    // One eligible draw only: vertex/pixel/pipeline/resource refusal regressions.
    void Refuse_Next_Sprite_For_Test(unsigned flags) { SpriteRefusalForTest = flags; }
	void Set_Light_Environments(const RenderLighting::VertexEnvironment &full, const RenderLighting::VertexEnvironment *staticOnly);
	bool Static_Lighting_Matches() const;
	void Build_Light_Constants(struct SdlEnginePixelConstants &constants, bool pointLights = true) const;
	bool Commit_Terrain_Lighting();
	void Use_Terrain_Cpu_Lighting() { TerrainLighting.Pixel = false; }
	bool Terrain_Lighting_Receives(int pixelProgram, const struct SdlTarget &target) const;
	void Build_Terrain_Light_View(struct SdlEnginePixelConstants &constants) const;
	bool Set_Terrain_Heights(const unsigned char *, unsigned, unsigned);
	bool Set_Terrain_Relief_Map(const unsigned char *rgba, unsigned width, unsigned height);
	bool Holds_Terrain_Relief() const { return TerrainReliefMap != nullptr; }
	void Set_Terrain_Relief(bool enabled) { TerrainReliefEnabled = enabled; }
	bool Holds_Terrain_Heights() const { return TerrainHeights != nullptr; }
	void Set_Terrain_Sun(const float *);
	void Set_Terrain_Relight(bool enabled) { TerrainRelight = enabled && Holds_Terrain_Heights(); }
	bool Terrain_Relight_Receives(int vertexProgram, int pixelProgram, const struct SdlTarget &) const;
	bool Build_Terrain_Sun_Constants(struct SdlEnginePixelConstants &) const;
	RenderWarmupStats Warm_Up_Render_Pipelines(bool modernWater, unsigned pipelineLimit = 192, unsigned budgetMS = 3000,
		const RenderWarmupOptions &options = {});
	// Standalone preview only; injects exact sampled inputs for the currently bound target.
	bool Inject_Water_Snapshot(const std::vector<uint8_t> &bgra, const std::vector<float> &depth);
	SdlResourceMirrors * Get_Mirrors() const { return Mirrors; }
	const D3DVIEWPORT9 &Raster_Viewport() const { return Viewport; }
	std::shared_ptr<veg::SceneRenderer> Vegetation;
	std::shared_ptr<Skinning::GpuCache> Skins;
	Skinning::Binding SkinBinding;
	/// Draws recorded on the GPU, and the draws refused, by reason.
	unsigned int Draws_Recorded() const { return DrawsRecorded; }
	unsigned int Main_Water_Draws_Recorded() const { return MainWaterDrawsRecorded; }
	struct VertexStagingStatistics {
		uint64_t copies = 0, hits = 0, copiedBytes = 0, reusedBytes = 0;
	};
	/// Opt-in with ZH_GPU_VERTEX_STAGING_PROFILE=1 when this device is constructed.
	const VertexStagingStatistics &Vertex_Staging_Statistics() const {
		return VertexStagingStats;
	}
	/// Deterministic regression hooks; ordinary rendering never calls these.
	void Fail_Next_Vertex_Stage_For_Test() {
		FailNextVertexStage = true;
	}
	bool Has_Staged_Vertex_For_Test() const {
		return StagedVertex.owner != NULL;
	}
	const std::map<std::string, unsigned int> & Draw_Refusals() const { return DrawRefusals; }

	/// Clear with a window, where the back buffer's pixels are the GPU's (the A3 design's render-target
	/// seam): Clear calls this when Get_Gpu() is not null.  Each rectangle is cut to the viewport, as
	/// D3D9's are; one covering the whole target is a load operation, a smaller one a clear draw.  A
	/// colour clear of another render target is refused until A3d.
	RenderResult Gpu_Clear(RenderUInt32 count, const D3DRECT *rects, RenderUInt32 flags, D3DCOLOR color, float z,
		RenderUInt32 stencil);

	// ---- The render-target seam (A3d), agreed 2026-09-26.  With a window, the pixels of every
	// surface a render target or depth-stencil can be - the back buffer, the depth surfaces, CreateRenderTarget
	// surfaces and the levels of D3DUSAGE_RENDERTARGET textures - are the GPU's; A2's CPU image is stale
	// until downloaded.  The surface code (PosixDevice9Resources.cpp) calls these:
	//   - Clear: colour to the GPU when Gpu_Owns(RenderTargets[0]), depth and stencil when
	//     Gpu_Owns(DepthStencil), each decided on its own.
	//   - GetRenderTargetData, and LockRect on a GPU-owned surface: Gpu_Download first.
	//   - StretchRect with both sides GPU-owned: Gpu_StretchRect.  A GPU-owned source only: Gpu_Download it.
	//   - Any CPU write into a GPU-owned image that does not cover the whole image (StretchRect, UpdateSurface
	//     or UpdateTexture into it, a writing lock of part of it): Gpu_Download it first, so the version bump
	//     after the write uploads a whole image that is current everywhere.
	//   - GetFrontBufferData: Gpu_Download_Front.

	/// Whether the surface's pixels are the GPU's: with a GPU frame, for the surfaces listed above.
	bool Gpu_Owns(IDirect3DSurface9 *surface) const;
	/// Flushes the batch and reads the surface's GPU pixels back into its image with posixWriteFromBgra, which
	/// does not bump version().  D3DERR_INVALIDCALL for a depth surface or a surface the GPU does not own.
	RenderResult Gpu_Download(IDirect3DSurface9 *surface);
	/// The last presented frame into dest's image (GetFrontBufferData).  The frame keeps a copy of what each
	/// Present showed, so this is the presented picture whenever it is called, not the back buffer's
	/// current, half-drawn or cleared, state.
	RenderResult Gpu_Download_Front(IDirect3DSurface9 *dest);
	/// A GPU copy between two GPU-owned surfaces (StretchRect), recorded in order with the draws.  NULL
	/// rectangles are the whole surfaces.
	RenderResult Gpu_StretchRect(IDirect3DSurface9 *source, const RenderRect *source_rect, IDirect3DSurface9 *dest,
		const RenderRect *dest_rect, D3DTEXTUREFILTERTYPE filter);

	// ---- The draw's resolve (A3c, PosixDevice9Draw.cpp): the state as set, read the way dx11backend
	// reads it, into D3's generator descriptions and the constants their programs read.

	/// The texture stages, walked until one ends the cascade (Stage_Ends_Cascade).  Ended at stage 0 means
	/// no texturing, which D3D9 defines as the diffuse colour and alpha: one SELECTARG1(DIFFUSE) stage.
	void Build_Combiner_Description(CombinerDescription &description) const;
	/// COLOROP DISABLE, or a COLORARG1 of D3DTA_TEXTURE with no texture bound.
	bool Stage_Ends_Cascade(unsigned int stage) const;
	/// Lighting, material sources, the enabled lights packed down, fog and each stage's coordinates,
	/// with D3D9's own simplifications made first: no lighting for pretransformed vertices, and a
	/// material source naming a colour the vertex does not supply reads the material.  False, with the
	/// reason, for what the generator does not carry: more lights than it has, table fog, fog from the
	/// specular alpha.
	bool Build_Vertex_Description(VertexPipelineDescription &description, std::string *refusal = NULL, bool staticLights = false) const;
	/// The two constant blocks, packed to match the descriptions above.
	void Build_Constants(SdlVertexConstants &vertex, SdlPixelConstants &pixel, bool staticLights = false) const;
	void Build_Pixel_Constants(SdlPixelConstants &pixel) const;
	void Build_Water_Constants(const SdlPixelConstants &pixel, SdlWaterPixelConstants &water) const;
	void Build_Water_Visual_Constants(const SdlWaterPixelConstants &water, SdlWaterVisualPixelConstants &visual) const;
	bool Water_Foam_History_Available() const;

	/// Makes the implicit back buffer (and depth surface, when the present parameters ask for one) from
	/// the present parameters, and binds them as render target 0 and the depth surface.  CreateDevice and
	/// Reset call it, with every implicit surface already released.  In PosixDevice9Resources.cpp.
	RenderResult Create_Implicit_Surfaces();

	RenderResult TestCooperativeLevel() override;
	unsigned int GetAvailableTextureMem() override;
	RenderResult EvictManagedResources() override;
	RenderResult GetDeviceCaps(D3DCAPS9 *caps) override;
	RenderResult GetDisplayMode(unsigned int swap_chain, D3DDISPLAYMODE *mode) override;
	RenderResult SetCursorProperties(unsigned int hotspot_x, unsigned int hotspot_y, IDirect3DSurface9 *bitmap) override;
	void SetCursorPosition(int x, int y, RenderUInt32 flags) override;
	int ShowCursor(int show) override;
	RenderResult CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS *parameters, IDirect3DSwapChain9 **swap_chain) override;
	RenderResult Reset(D3DPRESENT_PARAMETERS *parameters) override;
	RenderResult Present(const RenderRect *source, const RenderRect *dest, RenderWindow override_window,
		const void *dirty_region) override;
	RenderResult GetBackBuffer(unsigned int swap_chain, unsigned int index, D3DBACKBUFFER_TYPE type,
		IDirect3DSurface9 **surface) override;
	void SetGammaRamp(unsigned int swap_chain, RenderUInt32 flags, const D3DGAMMARAMP *ramp) override;

	// Resources and surfaces (PosixDevice9Resources.cpp).
	RenderResult CreateTexture(unsigned int width, unsigned int height, unsigned int levels, RenderUInt32 usage,
		D3DFORMAT format, D3DPOOL pool, IDirect3DTexture9 **texture, void **shared) override;
	RenderResult CreateVolumeTexture(unsigned int width, unsigned int height, unsigned int depth, unsigned int levels,
		RenderUInt32 usage, D3DFORMAT format, D3DPOOL pool, IDirect3DVolumeTexture9 **texture, void **shared) override;
	RenderResult CreateCubeTexture(unsigned int edge, unsigned int levels, RenderUInt32 usage, D3DFORMAT format,
		D3DPOOL pool, IDirect3DCubeTexture9 **texture, void **shared) override;
	RenderResult CreateVertexBuffer(unsigned int length, RenderUInt32 usage, RenderUInt32 fvf, D3DPOOL pool,
		IDirect3DVertexBuffer9 **buffer, void **shared) override;
	RenderResult CreateIndexBuffer(unsigned int length, RenderUInt32 usage, D3DFORMAT format, D3DPOOL pool,
		IDirect3DIndexBuffer9 **buffer, void **shared) override;
	RenderResult CreateRenderTarget(unsigned int width, unsigned int height, D3DFORMAT format,
		D3DMULTISAMPLE_TYPE multisample, RenderUInt32 quality, int lockable, IDirect3DSurface9 **surface, void **shared) override;
	RenderResult CreateDepthStencilSurface(unsigned int width, unsigned int height, D3DFORMAT format,
		D3DMULTISAMPLE_TYPE multisample, RenderUInt32 quality, int discard, IDirect3DSurface9 **surface, void **shared) override;
	RenderResult UpdateSurface(IDirect3DSurface9 *source, const RenderRect *source_rect, IDirect3DSurface9 *dest,
		const RenderPoint *dest_point) override;
	RenderResult UpdateTexture(IDirect3DBaseTexture9 *source, IDirect3DBaseTexture9 *dest) override;
	RenderResult GetRenderTargetData(IDirect3DSurface9 *render_target, IDirect3DSurface9 *dest) override;
	RenderResult GetFrontBufferData(unsigned int swap_chain, IDirect3DSurface9 *dest) override;
	RenderResult StretchRect(IDirect3DSurface9 *source, const RenderRect *source_rect, IDirect3DSurface9 *dest,
		const RenderRect *dest_rect, D3DTEXTUREFILTERTYPE filter) override;
	RenderResult CreateOffscreenPlainSurface(unsigned int width, unsigned int height, D3DFORMAT format, D3DPOOL pool,
		IDirect3DSurface9 **surface, void **shared) override;
	RenderResult SetRenderTarget(RenderUInt32 index, IDirect3DSurface9 *surface) override;
	RenderResult GetRenderTarget(RenderUInt32 index, IDirect3DSurface9 **surface) override;
	RenderResult SetDepthStencilSurface(IDirect3DSurface9 *surface) override;
	RenderResult GetDepthStencilSurface(IDirect3DSurface9 **surface) override;
	RenderResult Clear(RenderUInt32 count, const D3DRECT *rects, RenderUInt32 flags, D3DCOLOR color, float z,
		RenderUInt32 stencil) override;

	RenderResult BeginScene() override;
	RenderResult EndScene() override;
	RenderResult SetTransform(D3DTRANSFORMSTATETYPE state, const D3DMATRIX *matrix) override;
	RenderResult GetTransform(D3DTRANSFORMSTATETYPE state, D3DMATRIX *matrix) override;
	RenderResult SetViewport(const D3DVIEWPORT9 *viewport) override;
	RenderResult GetViewport(D3DVIEWPORT9 *viewport) override;
	RenderResult SetMaterial(const D3DMATERIAL9 *material) override;
	RenderResult SetLight(RenderUInt32 index, const D3DLIGHT9 *light) override;
	RenderResult LightEnable(RenderUInt32 index, int enable) override;
	RenderResult SetClipPlane(RenderUInt32 index, const float *plane) override;
	RenderResult SetRenderState(D3DRENDERSTATETYPE state, RenderUInt32 value) override;
	RenderResult GetRenderState(D3DRENDERSTATETYPE state, RenderUInt32 *value) override;
	RenderResult GetTexture(RenderUInt32 stage, IDirect3DBaseTexture9 **texture) override;
	RenderResult SetTexture(RenderUInt32 stage, IDirect3DBaseTexture9 *texture) override;
	RenderResult GetTextureStageState(RenderUInt32 stage, D3DTEXTURESTAGESTATETYPE type, RenderUInt32 *value) override;
	RenderResult SetTextureStageState(RenderUInt32 stage, D3DTEXTURESTAGESTATETYPE type, RenderUInt32 value) override;
	RenderResult SetSamplerState(RenderUInt32 sampler, D3DSAMPLERSTATETYPE type, RenderUInt32 value) override;
	RenderResult ValidateDevice(RenderUInt32 *passes) override;
	RenderResult SetSoftwareVertexProcessing(int software) override;
	RenderResult DrawPrimitive(D3DPRIMITIVETYPE type, unsigned int start_vertex, unsigned int primitive_count) override;
	RenderResult DrawIndexedPrimitive(D3DPRIMITIVETYPE type, int base_vertex, unsigned int min_vertex,
		unsigned int vertex_count, unsigned int start_index, unsigned int primitive_count) override;
	RenderResult DrawPrimitiveUP(D3DPRIMITIVETYPE type, unsigned int primitive_count, const void *vertices,
		unsigned int stride) override;
	RenderResult ProcessVertices(unsigned int source_start, unsigned int dest_index, unsigned int vertex_count,
		IDirect3DVertexBuffer9 *dest, IDirect3DVertexDeclaration9 *declaration, RenderUInt32 flags) override;
	RenderResult CreateVertexDeclaration(const D3DVERTEXELEMENT9 *elements, IDirect3DVertexDeclaration9 **declaration) override;
	RenderResult SetVertexDeclaration(IDirect3DVertexDeclaration9 *declaration) override;
	RenderResult SetFVF(RenderUInt32 fvf) override;
	RenderResult CreateVertexShader(const RenderUInt32 *function, IDirect3DVertexShader9 **shader) override;
	RenderResult SetVertexShader(IDirect3DVertexShader9 *shader) override;
	RenderResult GetVertexShader(IDirect3DVertexShader9 **shader) override;
	RenderResult SetVertexShaderConstantF(unsigned int start, const float *data, unsigned int count) override;
	RenderResult SetStreamSource(unsigned int stream, IDirect3DVertexBuffer9 *buffer, unsigned int offset,
		unsigned int stride) override;
	RenderResult SetIndices(IDirect3DIndexBuffer9 *buffer) override;
	RenderResult GetIndices(IDirect3DIndexBuffer9 **buffer) override;
	RenderResult CreatePixelShader(const RenderUInt32 *function, IDirect3DPixelShader9 **shader) override;
	RenderResult SetPixelShader(IDirect3DPixelShader9 *shader) override;
	RenderResult GetPixelShader(IDirect3DPixelShader9 **shader) override;
	RenderResult SetPixelShaderConstantF(unsigned int start, const float *data, unsigned int count) override;

protected:
	struct SunCapture;
	std::shared_ptr<SunCapture> Sun;
	bool SunActive = false, SunFailed = false, SunReady = false;
	bool SmokeGlow = false;
	unsigned SunCasterEffect = 0;
	float SunCasterOpacity = 1;
	float SunCasterCorner[2] = {0, 0};	///< the sun map's corner texel, so the cloak's noise stays on the world
	bool Sun_Camera_Space() const;
	bool Sun_Target(struct SdlTarget &target) const;
	void Update_Sun_Shadow_Matrix();
	unsigned SunExclusions = 0;
	unsigned SunSceneDepth = 0, SunSceneExclusions = 0;
	uint64_t SunSceneGeneration = 0;
	uint64_t SunSolidReceivers = 0, SunGroundReceivers = 0;
	uint64_t SunCameraReceivers = 0, SunAlphaReceivers = 0, SunCloakCasters = 0;
	uint64_t SunReceiversAtSceneStart = 0;
	std::string SunReceiverFailure, SunCaptureFailure;
	void Fail_Sun_Receiver(const char *reason);
	bool Sun_Receives_Target(const struct SdlTarget &target) const;
	bool Sun_Receiving(int vertexProgram, int pixelProgram, const struct SdlTarget &target) const;
	void Build_Sun_Constants(struct SdlEnginePixelConstants &constants) const;
	struct SDL_GPUTexture *Sun_Texture() const;
	struct SDL_GPUSampler *Sun_Sampler() const;
	bool CleanWaterActive=false, CleanWaterMain=false;
	bool WaterBaselineRipples = false;
	bool CoastalActive=false;
	uint64_t CoastalRevision=0,CoastalViewRevision=0;
	WaterShoreHistory::Mapping CoastalMapping={};
	double CoastalLevel=0;
	struct ShoreRegion {
		WaterShoreOverlay::Quad patch;
		WaterShoreOverlay::View view;
		float terrain[4];
		bool movementCompatibility = false;
		std::shared_ptr<IDirect3DBaseTexture9> height, optical, heading;
	};
	bool ShoreActive=false, ShoreHasPatch=false, ShoreHasTrack=false;
	bool WaterOpenSea = false;
	WaterShoreOverlay::Quad ShorePatch, ShoreTrack;
	std::vector<ShoreRegion> ShoreRegions; // <=128; COM refs released at scope end/reset/destruction

	~PosixDevice9() override;

	/// Drops every implicit surface and every render target and depth binding.  Reset and the destructor.
	void Release_Surfaces();
	/// D3D9's documented initial render, texture-stage and sampler states (PosixDevice9Draw.cpp).
	void Set_Default_States();
	/// A draw's answer where there is no draw yet: nothing to show with no window, so success; with one,
	/// a loud failure.  ProcessVertices.
	RenderResult Draw_Unavailable(const char *what);

	/// One Draw* call, as the recording reads it (PosixDevice9Draw.cpp).
	struct DrawCall
	{
		D3DPRIMITIVETYPE Type;
		unsigned int PrimitiveCount;
		bool Indexed;
		unsigned int StartVertex;		///< DrawPrimitive's
		int BaseVertex;					///< DrawIndexedPrimitive's
		unsigned int MinVertex;
		unsigned int VertexCount;
		unsigned int StartIndex;
		const void *UserVertices;		///< DrawPrimitiveUP's
		unsigned int UserStride;
        const RigidOrderedRanges::Range *OrderedRanges=nullptr;
        const float *OrderedWorlds=nullptr;
        const RigidOrderedRanges::Shared *OrderedShared=nullptr;
        unsigned OrderedCount=0;
        bool *OrderedAccepted=nullptr;
	};
	/// Records a fixed-function draw on the GPU: the state resolved, the GPU copies brought up to date, and
	/// what can still change staged.  Headless, nothing.
	RenderResult Gpu_Draw(const DrawCall &call, bool allowTerrainRelief = true);
	void Refuse_Draw(const std::string &reason);
	/// The current render target and depth-stencil as the frame's target (A3d).  False, with the reason,
	/// for what cannot be drawn into.
	bool Resolve_Target(struct SdlTarget &target, std::string &refusal);
	/// A render-target surface's GPU texture: the back buffer's, a render-target texture's first level,
	/// or a standalone render target's.
	struct SDL_GPUTexture *Gpu_Texture_Of(IDirect3DSurface9 *surface, std::string &refusal);
	/// ZH_GPU_TRACE's draws: their state and first vertices, a development aid until A3d's capture.
	void Trace_Draw_If_Asked(const DrawCall &call, const std::string &programs, class PosixVertexBuffer9 *vertex_buffer,
		unsigned int stride);
	/// ZH_GPU_DUMP_FRAMES' frames to ZH_GPU_DUMP_DIR, a development aid until A3d's capture.
	void Dump_Frame_If_Asked();
	// ZH_WATER_BANK records one presented water frame, including GPU-owned scene inputs.
	struct WaterBankCapture;
	std::shared_ptr<WaterBankCapture> WaterBank;
	static bool Water_Bank_Is_Asked();
	void Water_Bank_Draw(const DrawCall &call, int program, unsigned stride, unsigned reads,
		const struct SdlTarget &target, struct SDL_GPUTexture *background, struct SDL_GPUTexture *depth);
	void Water_Bank_Present(bool presented);
	/// ZH_GPU_CAPTURE (DrawCapture.h, PosixDevice9Capture.cpp): whether it is set, the first draw of each
	/// signature written there, and at teardown what was written and what was not, and why.
	static bool Capture_Is_Asked();
	void Capture_Draw(const DrawCall &call, const std::string &signature, unsigned int stride, unsigned int reads,
		unsigned int sampled_stages, unsigned int target_width, unsigned int target_height);
	static void Capture_Report();
	/// PERF1's timing aid (PosixDevice9Timing.cpp): ZH_GPU_TIMING="delay,count", ZH_GPU_TIMING_SYNC=1.
	static bool Timing_Is_Asked();
	static bool Timing_Defers_Log();
	static void Timing_Water_Draw(bool river, bool mainLevel, bool scaled, bool events,
		unsigned programs, unsigned pipelines);
	void Timing_Frame_Start();
	void Timing_Present(double present_ms, unsigned int draws);
	static void Timing_Report();
	double TimingDrawMs = 0.0;				///< CPU time in Gpu_Draw since the last Present, when timing
	unsigned int TimingDrawsAtPresent = 0;
	/// Capture version 2's draw_<n>.prog for the draw being captured (DrawCapture.h), with the draw's own
	/// stride; the bytes written.
	uint64_t Write_Programs(const std::string &path, unsigned int stride);
	/// The name the engine registered a shader of this device's under (Platform/EngineShaderName.h), or
	/// empty for one it never named (A3e).
	static std::string Engine_Name_Of(const void *shader);
	/// A shader of this device's tokens, as it was made with them; false for one it did not make.
	static bool Shader_Tokens_Of(const void *shader, std::vector<RenderUInt32> &tokens);
	/// A declaration of this device's elements, without the end element.
	static void Declaration_Elements_Of(IDirect3DVertexDeclaration9 *declaration, std::vector<D3DVERTEXELEMENT9> &elements);
	/// The engine's D3D8 declaration tokens a declaration was made from (PosixDevice_Keep_D3D8_Declaration);
	/// empty for one made otherwise.
	static void Declaration_D3D8_Tokens_Of(IDirect3DVertexDeclaration9 *declaration, std::vector<RenderUInt32> &tokens);
	/// The engineshader program a bound shader is (EngineShaderProgram), from its registered name; false,
	/// with the draw refused by that name, for one that has no transcription.
	bool Engine_Program_Of(const void *shader, const char *stage, int &program);

	PosixDirect3D9 *Adapter;			///< held, as D3D9's device holds its IDirect3D9
	SdlGpuFrame *Gpu;					///< the SDL3 GPU frame, with a window only
	uint64_t GpuDeviceGeneration = 0; ///< stable through attachment resize, unique for device recreation
	SdlProgramCache *Programs;			///< the draw's caches and GPU copies, with the frame
	SdlPipelineCache *Pipelines;
	SdlSamplerCache *Samplers;
	SdlResourceMirrors *Mirrors;
	struct PostSession;
	void Prewarm_Post(const RenderWarmupOptions &options);
	std::shared_ptr<PostSession> Post;
	struct PreparedWaterFftDraw {
		uint64_t token = 0, oceanGeneration = 0;
		unsigned int presents=0;
		float phase=0;
		SdlGpuFrame *gpu=NULL;
		SdlProgramCache *programs=NULL;
		const SdlProgram *vertex=NULL;
		const void *pixelShader=NULL, *vertexShader=NULL, *maps[3]={}, *array=NULL, *sampler=NULL;
		IDirect3DSurface9 *target=NULL, *depth=NULL;
		bool arrayOutput = false, movementCompatibility = false, cleanMain = false;
		std::vector<uint8_t> description;
	} PreparedWaterFft;
	uint64_t PreparedWaterFftSerial=0;
	bool Water_Fft_Requested(int vertexEngine,int pixelEngine,const VertexPipelineDescription &vertex) const;
	bool Prepared_Water_Fft_Matches(const VertexPipelineDescription &vertex) const;
	struct StagedVertexRange {
		IDirect3DVertexBuffer9 *owner = NULL;
		SdlGpuFrame *gpu = NULL;
		uint64_t batch = 0;
		uint32_t version = 0, offset = 0;
		size_t start = 0, size = 0, shift = 0;
		unsigned stride = 0;
		bool Matches(SdlGpuFrame *frame, uint64_t nativeBatch, IDirect3DVertexBuffer9 *buffer,
			uint32_t storageVersion,
			size_t byteStart, size_t byteSize, size_t prefix, unsigned vertexStride) const {
			return owner == buffer && gpu == frame && batch == nativeBatch && version == storageVersion
				&& start == byteStart && size == byteSize && shift == prefix && stride == vertexStride;
		}
	} StagedVertex;
	VertexStagingStatistics VertexStagingStats;
	bool ProfileVertexStaging = false, FailNextVertexStage = false;
	void Clear_Staged_Vertex() {
		Posix_Bind(StagedVertex.owner, (IDirect3DVertexBuffer9 *) NULL);
		StagedVertex = StagedVertexRange();
	}
	unsigned int DrawsRecorded;
	unsigned int MainWaterDrawsRecorded=0;
	unsigned int PresentCount;
	std::map<std::string, unsigned int> DrawRefusals;
	std::map<std::string, unsigned int> EngineProgramDraws;	///< draws recorded with a transcribed half, by its name (A3e)
	RenderWindow Window;				///< null under -headless
	D3DPRESENT_PARAMETERS Parameters;

	// The surfaces: the implicit ones CreateDevice makes, and what is bound.  The resource code fills them; all of
	// them are references this device holds, released by Release_Surfaces.
	IDirect3DSurface9 *BackBuffer;
	IDirect3DSurface9 *DepthSurface;
	IDirect3DSurface9 *RenderTargets[RENDER_TARGET_COUNT];
	IDirect3DSurface9 *DepthStencil;

	// The state, as set.  A3 reads it at the draw.
	bool InScene;
	RenderUInt32 RenderStates[RENDER_STATE_COUNT];
	RenderUInt32 TextureStageStates[TEXTURE_STAGE_COUNT][TEXTURE_STAGE_STATE_COUNT];
	RenderUInt32 SamplerStates[SAMPLER_COUNT][SAMPLER_STATE_COUNT];
	D3DMATRIX Transforms[TRANSFORM_COUNT];
	D3DVIEWPORT9 Viewport;		// physical raster used by draws, depth and scene captures
	D3DVIEWPORT9 LogicalViewport = {};	// unchanged coordinates reported to game and UI
	void Update_Raster_Viewport();
	D3DMATERIAL9 Material;
	struct TerrainLightPolicy {
		bool Committed = false, Pixel = false;
		uint64_t Scene = 0, Frame = 0, Generation = 0;
		struct SDL_GPUTexture *Colour = nullptr, *Depth = nullptr;
		unsigned Width = 0, Height = 0;
		D3DMATRIX View = {}, Projection = {};
		D3DVIEWPORT9 Viewport = {};
		float WorldFromClip[16] = {}, ShadowViewport[4] = {};
	} TerrainLighting;
	IDirect3DTexture9 *TerrainHeights = nullptr; // private managed source, never a material stage
	IDirect3DTexture9 *TerrainReliefMap = nullptr;
	bool TerrainReliefEnabled = false;
	float TerrainSun[40] = {};
	bool TerrainRelight = false;
	float Headlights[16][8] = {}, HeadlightGain[3] = {};
	unsigned HeadlightCount = 0;
	float BlastLights[32][12] = {};
	unsigned BlastLightCount = 0;
	bool HemiAmbient = false, EmissiveDraw = false, TeamGlowDraw = false, GlowDraw = false;
    bool ParticlesAllowed = true, SoftParticlesDraw = false, FireLookDraw = false;
    unsigned SpriteRefusalForTest = 0;
    bool ModelEffectsAllowed = true, TeamGlowAllowed = false;
    unsigned ModelEffect = 0, ModelRefusalForTest = 0, FoamRefusalForTest = 0;
    float ModelEffectParameters[4] = {};
	bool StaticLightingAvailable = false;
	D3DLIGHT9 FullEnvironmentLights[LIGHT_COUNT] = {};
	unsigned FullEnvironmentCount = 0;
	RenderUInt32 FullEnvironmentAmbient = 0;
	D3DLIGHT9 StaticLights[LIGHT_COUNT] = {};
	bool StaticLightsEnabled[LIGHT_COUNT] = {};
	RenderUInt32 StaticAmbient = 0;
	D3DLIGHT9 Lights[LIGHT_COUNT];
	bool LightsEnabled[LIGHT_COUNT];
	float ClipPlanes[CLIP_PLANE_COUNT][4];
	IDirect3DBaseTexture9 *Textures[SAMPLER_COUNT];
	IDirect3DVertexBuffer9 *Streams[STREAM_COUNT];
	unsigned int StreamOffsets[STREAM_COUNT];
	unsigned int StreamStrides[STREAM_COUNT];
	IDirect3DIndexBuffer9 *Indices;
	IDirect3DVertexDeclaration9 *Declaration;
	/// D3D9's one current vertex format is whichever of SetFVF and SetVertexDeclaration came last.  The draw
	/// always lays out by the FVF (A3e); capture version 2 records the declaration only while it is current.
	bool DeclarationIsCurrent;
	RenderUInt32 FVF;
	IDirect3DVertexShader9 *VertexShader;
	IDirect3DPixelShader9 *PixelShader;
	float VertexShaderConstants[VERTEX_SHADER_CONSTANT_COUNT][4];
	float PixelShaderConstants[PIXEL_SHADER_CONSTANT_COUNT][4];
	D3DGAMMARAMP GammaRamp;

private:
	bool Water_Movement_Compatibility() const;
	unsigned Water_Fft_Cascades(bool movementCompatibility) const;
};

#endif // POSIXDEVICE9_H

// SDL water features require a live native GPU device.
bool PosixWaterGpuAvailable(IDirect3DDevice9 *device);

bool PosixPerPixelLightingAvailable(IDirect3DDevice9 *device);

bool PosixHemisphericAmbientAvailable(IDirect3DDevice9 *device);
