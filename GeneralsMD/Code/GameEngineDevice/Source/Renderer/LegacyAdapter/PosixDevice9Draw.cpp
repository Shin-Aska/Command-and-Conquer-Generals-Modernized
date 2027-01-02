#include "Platform/WaterLegacyHooks.h"
#include "Platform/RenderParticles.h"
#include "LegacyRenderDispatch.h"
#include "Common/Errors.h"
#include "Platform/OptionalAllocation.h"
#include "SdlSceneContext.h"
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
// Portions adapted from GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2/dx11backend.cpp by Olcay Seygan (upstream CnCGeneralsZH-Reforged), GPL-3.0-or-later.

// The draw's resolve (decision 7, phase A3c): the device's D3D9 state, as set, into D3's generator
// descriptions and the constants their programs read.  It reads the state the way dx11backend reads its
// mirror of the same state (Build_Combiner_Description, Build_Vertex_Description, Upload_Constants), so
// the two backends hand the generators the same thing; dx11backend's own additions (normal maps, the
// shadow map) are not A3's.  And D3D9's documented initial states, which the draw is the first to read.

#include "PosixDevice9.h"
#include "Platform/WaterUnderwaterClarity.h"
#include "Platform/WaterAircraftScissor.h"
#include "PosixResources9.h"
#include "SdlConstants.h"
#include "SdlWaterRayFilter.h"
#include <type_traits>
#include "Platform/HardwareRaySun.h"
#include "SdlRenderMatrix.h"
#include "SdlCreationLog.h"
#include "SdlGpuFrame.h"
#include "SdlGpuBackend.h"
#include "SdlLegacyPipeline.h"
#include "SdlProgramCache.h"
#include "Platform/RigidOrderedRanges.h"
#include "Platform/RigidOrderedShader.h"
#include "SdlResourceMirror.h"
#include "SdlGpuParticlesContext.h"

#include "engineshader.h"
#include "ffshader.h"
#include "ffvertex.h"
#include "Platform/WaterFftSampling.h"
#include "Platform/WaterPathTracingView.h"
#include "Platform/WaterMovementBehavior.h"
#include "Platform/WaterPerformanceSettings.h"
#include "Platform/WaterFoamHistory.h"
#include "Platform/WaterConstants.h"

#include <SDL3/SDL.h>

#include <math.h>
#include <cmath>
#include <cstring>
#include <set>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "SdlGpuDirectTerrain.inc"

bool PosixDevice9::Clean_Water_Bind(const WaterCleanPrecompute::Image *depth,const WaterCleanPrecompute::Image *rotation,bool mainLevel)
{
    CleanWaterMain=WaterCleanSpectrum::Enabled() && mainLevel;
    CleanWaterActive=depth && rotation && Gpu && Gpu->Prepare_Clean_Water(*depth,*rotation);
    return CleanWaterActive;
}

void PosixDevice9::Mark_Water_Timing_Mirror()
{
	if (!Gpu || !Gpu->Water_Gpu_Timing_Enabled()) return;
	SdlTarget target;
	std::string error;
	if (Resolve_Target(target, error))
		Gpu->Mark_Water_Timing_Mirror(target.Colour);
}

void PosixWaterMarkTimingMirror(IDirect3DDevice9 *device)
{
	if (device) static_cast<PosixDevice9 *>(device)->Mark_Water_Timing_Mirror();
}
void PosixDevice9::Clean_Water_Clear(){CleanWaterActive=false;CleanWaterMain=false;if(Gpu)Gpu->Clear_Clean_Water();}
bool PosixWaterCleanBind(IDirect3DDevice9 *d,const WaterCleanPrecompute::Image *depth,const WaterCleanPrecompute::Image *rotation,bool mainLevel)
{return d && static_cast<PosixDevice9*>(d)->Clean_Water_Bind(depth,rotation,mainLevel);}
void PosixWaterCleanClear(IDirect3DDevice9 *d){if(d)static_cast<PosixDevice9*>(d)->Clean_Water_Clear();}

bool PosixDevice9::Coastal_Bind(uint64_t revision,const WaterCoastalDomain::Domain &domain,
    const WaterShoreHistory::Mapping &mapping,double level,const std::vector<WaterCoastalSurf::Lookup> &lookup)
{
	Coastal_End();
	const char *option=getenv("ZH_WATER_SURF_GPU");
	if(!Gpu || !option || strcmp(option,"1")!=0 || !revision || domain.Nodes().empty())return false;
	if(CoastalRevision!=revision || !Gpu->Coastal_Surf_Domain(0,revision)) {
		if(!Gpu->Install_Coastal_Surf(revision,domain.Nodes(),domain.Grid().spacing))return false;
		CoastalRevision=revision;CoastalViewRevision=0;
	}
	if(CoastalViewRevision!=revision || CoastalLevel!=level || !WaterCoastalView::SameMapping(mapping,CoastalMapping)) {
		if(!Gpu->Set_Coastal_Surf_View(revision,mapping,level,lookup))return false;
		CoastalViewRevision=revision;CoastalMapping=mapping;CoastalLevel=level;
	}
	CoastalActive=true;return true;
}
bool PosixWaterCoastalBind(IDirect3DDevice9 *d,uint64_t r,const WaterCoastalDomain::Domain &domain,
    const WaterShoreHistory::Mapping &mapping,double level,const std::vector<WaterCoastalSurf::Lookup> &lookup)
{return d && static_cast<PosixDevice9*>(d)->Coastal_Bind(r,domain,mapping,level,lookup);}
void PosixWaterCoastalEnd(IDirect3DDevice9 *d){if(d)static_cast<PosixDevice9*>(d)->Coastal_End();}

void PosixDevice9::Shore_Begin(bool enabled)
{
	Shore_End();
	const char *option=getenv("ZH_WATER_SHORE_FOAM");
	ShoreActive=enabled && (!option || strcmp(option,"0")!=0);
}
void PosixDevice9::Shore_End()
{
	Coastal_End();
	ShoreActive=ShoreHasPatch=ShoreHasTrack=false;ShoreRegions.clear();
}
void PosixDevice9::Shore_Patch(const WaterShoreOverlay::Quad *patch)
{
	ShoreHasPatch=ShoreActive && patch && WaterShoreOverlay::Convex(*patch);
	if(ShoreHasPatch) ShorePatch=*patch;
}
void PosixDevice9::Shore_Track(const WaterShoreOverlay::Quad *track)
{
	ShoreHasTrack=ShoreActive && track && WaterShoreOverlay::Convex(*track);
	if(ShoreHasTrack) ShoreTrack=*track;
}
void PosixWaterShoreBegin(IDirect3DDevice9 *d,bool e) {if(d) static_cast<PosixDevice9*>(d)->Shore_Begin(e);}
void PosixWaterShoreEnd(IDirect3DDevice9 *d) {if(d) static_cast<PosixDevice9*>(d)->Shore_End();}
void PosixWaterShorePatch(IDirect3DDevice9 *d,const WaterShoreOverlay::Quad *q) {if(d) static_cast<PosixDevice9*>(d)->Shore_Patch(q);}
void PosixWaterOpenSea(IDirect3DDevice9 *d, bool enabled)
{
	if (d)
		static_cast<PosixDevice9 *>(d)->Water_Open_Sea(enabled);
}
void PosixWaterShoreTrack(IDirect3DDevice9 *d,const WaterShoreOverlay::Quad *q) {if(d) static_cast<PosixDevice9*>(d)->Shore_Track(q);}
uint64_t PosixWaterFftBegin(IDirect3DDevice9 *d) {return d ? static_cast<PosixDevice9*>(d)->Begin_Prepared_Water_Fft() : 0;}
void PosixWaterFftEnd(IDirect3DDevice9 *d,uint64_t token) {if(d) static_cast<PosixDevice9*>(d)->End_Prepared_Water_Fft(token);}

bool PosixDevice9::Water_Fft_Requested(int vertexEngine,int pixelEngine,const VertexPipelineDescription &vertex) const
{
	return !SunActive && pixelEngine==ENGINE_SHADER_WATER_TRAPEZOID
		&& vertexEngine==ENGINE_SHADER_NONE && !vertex.LightingEnabled
		&& PixelShaderConstants[6][2]>.5f && PixelShaderConstants[6][3]>.5f
		&& WaterFftSampling::Enabled();
}

bool PosixDevice9::Water_Movement_Compatibility() const
{
	return WaterMovementBehavior::Compatibility(PixelShaderConstants[WaterWaveHeading::PrevailingRegister][3]);
}

unsigned PosixDevice9::Water_Fft_Cascades(bool movementCompatibility) const
{
	// A bound heading is provisional until its mirror upload succeeds. Compatibility
	// movement and coastal draws always require the complete unheaded cascade set.
	// A/B experiment only: clean long waves require cascade zero even with the D atlas bound.
	if(WaterCleanSpectrum::Enabled() && WaterCleanProfile::Get().nolong)return WaterFftSpectrum::HeadedCascades;
	return !WaterCleanSpectrum::Enabled() && Textures[11] && !CoastalActive && !movementCompatibility
		? WaterFftSpectrum::HeadedCascades : WaterFftSpectrum::AllCascades;
}

uint64_t PosixDevice9::Begin_Prepared_Water_Fft()
{
	if(PreparedWaterFft.token || !Gpu || !Programs || !FVF || RenderStates[D3DRS_CLIPPLANEENABLE]) return 0;
	int vertexEngine=ENGINE_SHADER_NONE,pixelEngine=ENGINE_SHADER_NONE;
	if((VertexShader && !Engine_Program_Of(VertexShader,"vertex",vertexEngine))
		|| (PixelShader && !Engine_Program_Of(PixelShader,"pixel",pixelEngine))) return 0;
	VertexPipelineDescription vertex;
	if(!Build_Vertex_Description(vertex) || !Water_Fft_Requested(vertexEngine,pixelEngine,vertex)) return 0;
	const float phase=WaterFftSampling::PhaseTime(PixelShaderConstants[1][0]);
	// A bound heading is provisional until the mirror upload succeeds below in
	// Gpu_Draw. A late unheaded fallback completes the full field before recording.
	const bool movementCompatibility = Water_Movement_Compatibility();
	const unsigned cascades = Water_Fft_Cascades(movementCompatibility);
	if (!Gpu->Prepare_Ocean(phase, WaterPerformanceSettings::Applied().requestedFftResolution, cascades))
		return 0;
	WaterPerformanceSettings::Applied().activeFftResolution=Gpu->Ocean_Configuration().resolution;
	const SdlProgram &program=Programs->Water_Vertex_Program(vertex,Gpu->Ocean_Array_Output(),CleanWaterMain);
	if (!program.Shader || program.SamplerSlots > (WaterCleanSpectrum::Enabled()?7u:5u) || !Gpu->Ocean_Array() || !Gpu->Ocean_Sampler())
		return 0;
	for(unsigned i=0;i<3;++i) if(!Gpu->Ocean_Map(i*2)) return 0;
	PreparedWaterFftDraw &prepared=PreparedWaterFft;
	if(!++PreparedWaterFftSerial) ++PreparedWaterFftSerial;
	prepared.token = PreparedWaterFftSerial;
	prepared.movementCompatibility = movementCompatibility;
	prepared.cleanMain = CleanWaterMain;
	prepared.oceanGeneration = Gpu->Ocean_Generation();
	prepared.presents=PresentCount;prepared.phase=phase;prepared.gpu=Gpu;prepared.programs=Programs;
	prepared.vertex=&program;prepared.pixelShader=PixelShader;prepared.vertexShader=VertexShader;
	prepared.target=RenderTargets[0];prepared.depth=DepthStencil;
	prepared.arrayOutput=Gpu->Ocean_Array_Output();prepared.array=Gpu->Ocean_Array();prepared.sampler=Gpu->Ocean_Sampler();
	for(unsigned i=0;i<3;++i) prepared.maps[i]=Gpu->Ocean_Map(i*2);
	const uint8_t *bytes=reinterpret_cast<const uint8_t*>(&vertex);
	prepared.description.assign(bytes,bytes+sizeof(vertex));
	return PreparedWaterFft.token;
}

void PosixDevice9::End_Prepared_Water_Fft(uint64_t token)
{
	// A failed nested begin (zero), or a stale guard, must not end another patch's scope.
	if(token && token==PreparedWaterFft.token) {
		PreparedWaterFft.token=0;PreparedWaterFft.vertex=NULL;
		// Retain description capacity: this scope is entered once per visible water patch.
	}
}

bool PosixDevice9::Prepared_Water_Fft_Matches(const VertexPipelineDescription &vertex) const
{
	const PreparedWaterFftDraw &p=PreparedWaterFft;
	if (!p.token || p.token != PreparedWaterFftSerial || p.gpu != Gpu || p.programs != Programs
		|| p.presents != PresentCount
		|| p.pixelShader != PixelShader || p.vertexShader != VertexShader
		|| p.target != RenderTargets[0] || p.depth != DepthStencil
		|| p.movementCompatibility != Water_Movement_Compatibility() || p.cleanMain != CleanWaterMain
		|| p.phase != WaterFftSampling::PhaseTime(PixelShaderConstants[1][0])
		|| p.description.size() != sizeof(vertex) || memcmp(p.description.data(), &vertex, sizeof(vertex)) != 0
		|| p.oceanGeneration != Gpu->Ocean_Generation() || p.arrayOutput != Gpu->Ocean_Array_Output()
		|| p.array != Gpu->Ocean_Array() || p.sampler != Gpu->Ocean_Sampler())
		return false;
	for(unsigned i=0;i<3;++i) if(p.maps[i]!=Gpu->Ocean_Map(i*2)) return false;
	return p.vertex && p.vertex->Shader;
}

//-------------------------------------------------------------------------------------------------
// D3D9's initial state, from its documentation of each state.  A float state holds its float's bits.
//-------------------------------------------------------------------------------------------------

static RenderUInt32 float_bits(float value)
{
	RenderUInt32 bits;
	memcpy(&bits, &value, sizeof(bits));
	return bits;
}

void PosixDevice9::Set_Default_States()
{
	RenderUInt32 *rs = RenderStates;
	rs[D3DRS_ZENABLE] = Parameters.EnableAutoDepthStencil ? D3DZB_TRUE : D3DZB_FALSE;
	rs[D3DRS_FILLMODE] = D3DFILL_SOLID;
	rs[D3DRS_SHADEMODE] = D3DSHADE_GOURAUD;
	rs[D3DRS_ZWRITEENABLE] = 1;
	rs[D3DRS_ALPHATESTENABLE] = 0;
	rs[D3DRS_LASTPIXEL] = 1;
	rs[D3DRS_SRCBLEND] = D3DBLEND_ONE;
	rs[D3DRS_DESTBLEND] = D3DBLEND_ZERO;
	rs[D3DRS_CULLMODE] = D3DCULL_CCW;
	rs[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
	rs[D3DRS_ALPHAREF] = 0;
	rs[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
	rs[D3DRS_DITHERENABLE] = 0;
	rs[D3DRS_ALPHABLENDENABLE] = 0;
	rs[D3DRS_FOGENABLE] = 0;
	rs[D3DRS_SPECULARENABLE] = 0;
	rs[D3DRS_FOGCOLOR] = 0;
	rs[D3DRS_FOGTABLEMODE] = D3DFOG_NONE;
	rs[D3DRS_FOGSTART] = float_bits(0.0f);
	rs[D3DRS_FOGEND] = float_bits(1.0f);
	rs[D3DRS_FOGDENSITY] = float_bits(1.0f);
	rs[D3DRS_RANGEFOGENABLE] = 0;
	rs[D3DRS_STENCILENABLE] = 0;
	rs[D3DRS_STENCILFAIL] = D3DSTENCILOP_KEEP;
	rs[D3DRS_STENCILZFAIL] = D3DSTENCILOP_KEEP;
	rs[D3DRS_STENCILPASS] = D3DSTENCILOP_KEEP;
	rs[D3DRS_STENCILFUNC] = D3DCMP_ALWAYS;
	rs[D3DRS_STENCILREF] = 0;
	rs[D3DRS_STENCILMASK] = 0xFFFFFFFFu;
	rs[D3DRS_STENCILWRITEMASK] = 0xFFFFFFFFu;
	rs[D3DRS_TEXTUREFACTOR] = 0xFFFFFFFFu;
	rs[D3DRS_CLIPPING] = 1;
	rs[D3DRS_LIGHTING] = 1;
	rs[D3DRS_AMBIENT] = 0;
	rs[D3DRS_FOGVERTEXMODE] = D3DFOG_NONE;
	rs[D3DRS_COLORVERTEX] = 1;
	rs[D3DRS_LOCALVIEWER] = 1;
	rs[D3DRS_NORMALIZENORMALS] = 0;
	rs[D3DRS_DIFFUSEMATERIALSOURCE] = D3DMCS_COLOR1;
	rs[D3DRS_SPECULARMATERIALSOURCE] = D3DMCS_COLOR2;
	rs[D3DRS_AMBIENTMATERIALSOURCE] = D3DMCS_MATERIAL;
	rs[D3DRS_EMISSIVEMATERIALSOURCE] = D3DMCS_MATERIAL;
	rs[D3DRS_VERTEXBLEND] = D3DVBF_DISABLE;
	rs[D3DRS_CLIPPLANEENABLE] = 0;
	rs[D3DRS_POINTSIZE] = float_bits(1.0f);
	rs[D3DRS_POINTSIZE_MIN] = float_bits(1.0f);
	rs[D3DRS_POINTSPRITEENABLE] = 0;
	rs[D3DRS_POINTSCALEENABLE] = 0;
	rs[D3DRS_MULTISAMPLEANTIALIAS] = 1;
	rs[D3DRS_MULTISAMPLEMASK] = 0xFFFFFFFFu;
	rs[D3DRS_POINTSIZE_MAX] = float_bits(64.0f);
	rs[D3DRS_COLORWRITEENABLE] = 0x0000000Fu;
	rs[D3DRS_BLENDOP] = D3DBLENDOP_ADD;
	rs[D3DRS_SCISSORTESTENABLE] = 0;
	rs[D3DRS_SLOPESCALEDEPTHBIAS] = 0;
	rs[D3DRS_DEPTHBIAS] = 0;
	rs[D3DRS_TWOSIDEDSTENCILMODE] = 0;
	rs[D3DRS_CCW_STENCILFAIL] = D3DSTENCILOP_KEEP;
	rs[D3DRS_CCW_STENCILZFAIL] = D3DSTENCILOP_KEEP;
	rs[D3DRS_CCW_STENCILPASS] = D3DSTENCILOP_KEEP;
	rs[D3DRS_CCW_STENCILFUNC] = D3DCMP_ALWAYS;
	rs[D3DRS_SEPARATEALPHABLENDENABLE] = 0;
	rs[D3DRS_SRCBLENDALPHA] = D3DBLEND_ONE;
	rs[D3DRS_DESTBLENDALPHA] = D3DBLEND_ZERO;
	rs[D3DRS_BLENDOPALPHA] = D3DBLENDOP_ADD;
	rs[D3DRS_BLENDFACTOR] = 0xFFFFFFFFu;

	// Stage 0 modulates the texture with the diffuse colour and takes the texture's alpha; every other
	// stage is disabled.  Each stage reads the coordinate set of its own number.
	for (int stage = 0; stage < TEXTURE_STAGE_COUNT; ++stage) {
		RenderUInt32 *ts = TextureStageStates[stage];
		ts[D3DTSS_COLOROP] = stage == 0 ? D3DTOP_MODULATE : D3DTOP_DISABLE;
		ts[D3DTSS_COLORARG1] = D3DTA_TEXTURE;
		ts[D3DTSS_COLORARG2] = D3DTA_CURRENT;
		ts[D3DTSS_ALPHAOP] = stage == 0 ? D3DTOP_SELECTARG1 : D3DTOP_DISABLE;
		ts[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
		ts[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
		ts[D3DTSS_TEXCOORDINDEX] = (RenderUInt32)stage;
		ts[D3DTSS_TEXTURETRANSFORMFLAGS] = D3DTTFF_DISABLE;
		ts[D3DTSS_COLORARG0] = D3DTA_CURRENT;
		ts[D3DTSS_ALPHAARG0] = D3DTA_CURRENT;
		ts[D3DTSS_RESULTARG] = D3DTA_CURRENT;
	}
	for (int sampler = 0; sampler < SAMPLER_COUNT; ++sampler) {
		RenderUInt32 *ss = SamplerStates[sampler];
		ss[D3DSAMP_ADDRESSU] = D3DTADDRESS_WRAP;
		ss[D3DSAMP_ADDRESSV] = D3DTADDRESS_WRAP;
		ss[D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP;
		ss[D3DSAMP_BORDERCOLOR] = 0;
		ss[D3DSAMP_MAGFILTER] = D3DTEXF_POINT;
		ss[D3DSAMP_MINFILTER] = D3DTEXF_POINT;
		ss[D3DSAMP_MIPFILTER] = D3DTEXF_NONE;
		ss[D3DSAMP_MIPMAPLODBIAS] = 0;
		ss[D3DSAMP_MAXMIPLEVEL] = 0;
		ss[D3DSAMP_MAXANISOTROPY] = 1;
	}
}

//-------------------------------------------------------------------------------------------------
// The descriptions.
//-------------------------------------------------------------------------------------------------

bool PosixDevice9::Stage_Ends_Cascade(unsigned int stage) const
{
	// A disabled stage ends it; so does one whose COLORARG1 is the texture when none is bound.  That
	// second case is D3D9's documented one (FFReference's N20, from the D3DTA and texture blending
	// pages); ffshader's own answer for a stage with no texture is opaque white, which D3 left for a
	// Windows measurement to settle, and a stage that reads the texture only elsewhere still gets it.
	const RenderUInt32 *ts = TextureStageStates[stage];
	return ts[D3DTSS_COLOROP] == D3DTOP_DISABLE
		|| ((ts[D3DTSS_COLORARG1] & D3DTA_SELECTMASK) == D3DTA_TEXTURE && Textures[stage] == NULL);
}

// A previous draw can leave a texture factor in ARG0. Only the two
// three-input operations read it. Use the warmup default for the others
// so they share the same program without changing the device state.
static RenderUInt32 combiner_argument0(RenderUInt32 operation, RenderUInt32 argument)
{
	return operation == D3DTOP_MULTIPLYADD || operation == D3DTOP_LERP ? argument : D3DTA_CURRENT;
}

// Only paired fixed-function programs share the extended UV signature. Native
// engine shaders (including water) keep their existing float2 interface.
static bool project_per_pixel(RenderUInt32 flags)
{
	return flags == (D3DTTFF_PROJECTED | D3DTTFF_COUNT3) || flags == (D3DTTFF_PROJECTED | D3DTTFF_COUNT4);
}

void PosixDevice9::Build_Combiner_Description(CombinerDescription &description) const
{
	// memset first, as dx11backend's does: descriptions are compared with memcmp, padding included.
	memset(&description, 0, sizeof(description));

	// The alpha test and the fog are pipeline state under D3D9 and instructions in the program here.
	description.PixelPipeline.AlphaTestEnabled = RenderStates[D3DRS_ALPHATESTENABLE] != 0;
	description.PixelPipeline.AlphaFunction = RenderStates[D3DRS_ALPHAFUNC];
	if (SunActive && RenderStates[D3DRS_ALPHABLENDENABLE]) {
		description.PixelPipeline.AlphaTestEnabled = true;
		const bool addsLight = RenderStates[D3DRS_DESTBLEND] == D3DBLEND_ONE || RenderStates[D3DRS_SRCBLEND] == D3DBLEND_ONE;
		description.PixelPipeline.AlphaFunction = addsLight ? D3DCMP_NEVER : D3DCMP_GREATEREQUAL;
	}
	description.PixelPipeline.FogEnabled = RenderStates[D3DRS_FOGENABLE] != 0;
	description.SpecularAdd = RenderStates[D3DRS_SPECULARENABLE] != 0;

	if (Stage_Ends_Cascade(0)) {
		// No texturing: D3D9 draws the diffuse colour and its alpha.  The generator ends its chain at a
		// disabled stage and would refuse, so this is the one-stage combiner that means the same.
		CombinerStage &stage = description.Stages[0];
		stage.ColourOperation = D3DTOP_SELECTARG1;
		stage.ColourArgument1 = D3DTA_DIFFUSE;
		stage.ColourArgument2 = D3DTA_CURRENT;
		stage.ColourArgument0 = D3DTA_CURRENT;
		stage.AlphaOperation = D3DTOP_SELECTARG1;
		stage.AlphaArgument1 = D3DTA_DIFFUSE;
		stage.AlphaArgument2 = D3DTA_CURRENT;
		stage.AlphaArgument0 = D3DTA_CURRENT;
		stage.TextureCoordinateIndex = 0;
		stage.TextureBound = false;
		description.StageCount = 1;
		return;
	}

	for (unsigned index = 0; index < MAXIMUM_COMBINER_STAGES; ++index) {
		const RenderUInt32 *ts = TextureStageStates[index];
		if (Stage_Ends_Cascade(index)) {
			break;
		}
		CombinerStage &stage = description.Stages[index];
		stage.ColourOperation = ts[D3DTSS_COLOROP];
		stage.ColourArgument0 = combiner_argument0(stage.ColourOperation, ts[D3DTSS_COLORARG0]);
		stage.ColourArgument1 = ts[D3DTSS_COLORARG1];
		stage.ColourArgument2 = ts[D3DTSS_COLORARG2];
		stage.AlphaOperation = ts[D3DTSS_ALPHAOP];
		stage.AlphaArgument0 = combiner_argument0(stage.AlphaOperation, ts[D3DTSS_ALPHAARG0]);
		stage.AlphaArgument1 = ts[D3DTSS_ALPHAARG1];
		stage.AlphaArgument2 = ts[D3DTSS_ALPHAARG2];
		stage.TextureCoordinateIndex = ts[D3DTSS_TEXCOORDINDEX];
		stage.TextureBound = Textures[index] != NULL;
		if (!PixelShader && !VertexShader && !(FVF & D3DFVF_XYZRHW) && project_per_pixel(ts[D3DTSS_TEXTURETRANSFORMFLAGS]))
			description.ProjectedMask |= 1u << index;
		description.StageCount = index + 1;
	}
}

// A material source as D3D9 reads it: COLOR1 or COLOR2 names the vertex's diffuse or specular colour,
// and with COLORVERTEX off, or a vertex that has not got that colour, the material's own is used
// ("D3DMATERIALCOLORSOURCE").  The generator reads no vertex specular, so COLOR2 it can take only as that
// fallback.
static RenderUInt32 material_source(RenderUInt32 source, RenderUInt32 fvf, bool colour_vertex)
{
	if (source == D3DMCS_COLOR1 && (!colour_vertex || (fvf & D3DFVF_DIFFUSE) == 0)) {
		return D3DMCS_MATERIAL;
	}
	if (source == D3DMCS_COLOR2 && (!colour_vertex || (fvf & D3DFVF_SPECULAR) == 0)) {
		return D3DMCS_MATERIAL;
	}
	return source;
}

bool PosixDevice9::Build_Vertex_Description(VertexPipelineDescription &description, std::string *refusal, bool staticLights) const
{
	memset(&description, 0, sizeof(description));
	description.FVF = FVF;
	// Pretransformed vertices skip transform and lighting altogether.
	description.LightingEnabled = RenderStates[D3DRS_LIGHTING] != 0 && (FVF & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW;
	description.SpecularEnabled = RenderStates[D3DRS_SPECULARENABLE] != 0;
	description.LocalViewer = RenderStates[D3DRS_LOCALVIEWER] != 0;
	description.ColourVertexEnabled = RenderStates[D3DRS_COLORVERTEX] != 0;
	const bool colour_vertex = description.ColourVertexEnabled;
	description.DiffuseMaterialSource = material_source(RenderStates[D3DRS_DIFFUSEMATERIALSOURCE], FVF, colour_vertex);
	description.AmbientMaterialSource = material_source(RenderStates[D3DRS_AMBIENTMATERIALSOURCE], FVF, colour_vertex);
	description.EmissiveMaterialSource = material_source(RenderStates[D3DRS_EMISSIVEMATERIALSOURCE], FVF, colour_vertex);
	description.SpecularMaterialSource = material_source(RenderStates[D3DRS_SPECULARMATERIALSOURCE], FVF, colour_vertex);

	// The enabled lights, packed down in order: the program declares them contiguously, and
	// Build_Constants packs their fields the same way.  Unlit, the program has none.
	description.HemiAmbient = HemiAmbient && !SunActive && description.LightingEnabled;
	const bool tree = Is_Tree_Draw(ModelEffect) && !SunActive && !(FVF & D3DFVF_XYZRHW);
	description.TreeCanopy = tree && ModelEffect != DRAW_EFFECT_TREE_LEAVES;
	description.LeafLighting = tree && ModelEffect != DRAW_EFFECT_TREE_CANOPY && RenderStates[D3DRS_ALPHATESTENABLE];
	const bool *enabled = staticLights && Static_Lighting_Matches() ? StaticLightsEnabled : LightsEnabled;
	const D3DLIGHT9 *lights = staticLights && Static_Lighting_Matches() ? StaticLights : Lights;
	description.LightCount = 0;
	for (unsigned index = 0; index < LIGHT_COUNT && description.LightingEnabled; ++index) {
		if (!enabled[index]) {
			continue;
		}
		if (description.LightCount == MAXIMUM_VERTEX_LIGHTS) {
			if (refusal != NULL) *refusal = "more lights enabled than the generator carries";
			return false;
		}
		description.Lights[description.LightCount].Type = lights[index].Type;
		++description.LightCount;
	}

	// The same stages the combiner walk takes: the program only carries coordinates for those.  A
	// disabled stage 0 is the one-stage diffuse combiner, which reads no coordinates but has a stage.
	// With a pixel shader bound the cascade is the program's, and every stage still gets its coordinates
	// from its TEXCOORDINDEX: the engine's programs sample stages whose COLOROP is DISABLE (the terrain's
	// cloud and noise, the water's highlights and shroud), as dx11backend's every_stage has it (A3e-3:
	// without this they sampled at (0, 0), found against the tests' shader interpreter).
	const bool every_stage = PixelShader != NULL;
	description.StageCount = 0;
	for (unsigned index = 0; index < MAXIMUM_VERTEX_STAGES; ++index) {
		if (!every_stage && index > 0 && Stage_Ends_Cascade(index)) {
			break;
		}
		if (!every_stage && index == 0 && Stage_Ends_Cascade(0)) {
			description.StageCount = 1;
			break;
		}
		description.Stages[index].TextureCoordinateIndex = TextureStageStates[index][D3DTSS_TEXCOORDINDEX];
		description.Stages[index].TextureTransformFlags = TextureStageStates[index][D3DTSS_TEXTURETRANSFORMFLAGS];
		if (!every_stage && !VertexShader && !(FVF & D3DFVF_XYZRHW) && project_per_pixel(description.Stages[index].TextureTransformFlags))
			description.ProjectedMask |= 1u << index;
		description.StageCount = index + 1;
	}

	description.WaterOverlay = ModelEffect == DRAW_EFFECT_WATER_OVERLAY && !SunActive &&
		!VertexShader && !PixelShader && !(FVF & D3DFVF_XYZRHW) && description.StageCount <= 2;
	description.FogEnabled = RenderStates[D3DRS_FOGENABLE] != 0;
	description.FogVertexMode = RenderStates[D3DRS_FOGVERTEXMODE];
	// The engine fogs per vertex, LINEAR (dx8wrapper's defaults); the generator has no table fog, and no
	// fog factor taken from the specular alpha, which is D3D9's answer with both modes NONE.
	if (description.FogEnabled && RenderStates[D3DRS_FOGTABLEMODE] != D3DFOG_NONE) {
		if (refusal != NULL) *refusal = "table fog";
		return false;
	}
	if (description.FogEnabled && description.FogVertexMode == D3DFOG_NONE) {
		if (refusal != NULL) *refusal = "fog from the specular alpha (both fog modes NONE)";
		return false;
	}
	return true;
}

//-------------------------------------------------------------------------------------------------
// The constants.  Row major, D3D9's order, which is how the programs declare their matrices.
//-------------------------------------------------------------------------------------------------

// A light is set in world space and lit in camera space: its position and direction go through the
// view matrix once per light, as the fixed-function pipeline carries them.
static void transform_point(const float source[3], const float matrix[16], float result[4])
{
	for (unsigned column = 0; column < 4; ++column) {
		result[column] = source[0] * matrix[column] + source[1] * matrix[4 + column]
			+ source[2] * matrix[8 + column] + matrix[12 + column];
	}
}

// Visual-only inverse for reconstructing the water surface from depth. Double intermediates keep
// distant camera translations stable; this does not reach simulation or replay arithmetic.


static void transform_direction(const float source[3], const float matrix[16], float result[4])
{
	for (unsigned column = 0; column < 4; ++column) {
		result[column] = source[0] * matrix[column] + source[1] * matrix[4 + column] + source[2] * matrix[8 + column];
	}
}

// The inverse transpose of the upper three by three, for the normals: the cofactors over the
// determinant.  A singular matrix gives the identity, as dx11backend's does.
static void inverse_transpose(const float s[16], float result[16])
{
	const float a = s[0], b = s[1], c = s[2];
	const float d = s[4], e = s[5], f = s[6];
	const float g = s[8], h = s[9], i = s[10];
	const float determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
	memset(result, 0, 16 * sizeof(float));
	result[0] = result[5] = result[10] = result[15] = 1.0f;
	if (determinant == 0.0f) {
		return;
	}
	const float scale = 1.0f / determinant;
	result[0] = (e * i - f * h) * scale;
	result[1] = (f * g - d * i) * scale;
	result[2] = (d * h - e * g) * scale;
	result[4] = (c * h - b * i) * scale;
	result[5] = (a * i - c * g) * scale;
	result[6] = (b * g - a * h) * scale;
	result[8] = (b * f - c * e) * scale;
	result[9] = (c * d - a * f) * scale;
	result[10] = (a * e - b * d) * scale;
}

static void colour_of(RenderUInt32 argb, float out[4])
{
	out[0] = (float)((argb >> 16) & 0xFF) / 255.0f;
	out[1] = (float)((argb >> 8) & 0xFF) / 255.0f;
	out[2] = (float)(argb & 0xFF) / 255.0f;
	out[3] = (float)((argb >> 24) & 0xFF) / 255.0f;
}

static void colour_value(const D3DCOLORVALUE &colour, float out[4])
{
	out[0] = colour.r;
	out[1] = colour.g;
	out[2] = colour.b;
	out[3] = colour.a;
}

void PosixDevice9::Build_Constants(SdlVertexConstants &vertex, SdlPixelConstants &pixel, bool staticLights) const
{
	memset(&vertex, 0, sizeof(vertex));
	Build_Pixel_Constants(pixel);

	const float *world = &Transforms[D3DTS_WORLD]._11;
	const float *view = &Transforms[D3DTS_VIEW]._11;
	const float *projection = &Transforms[D3DTS_PROJECTION]._11;
	float world_view[16];
	multiply(world, view, world_view);
	multiply(world_view, projection, vertex.WorldViewProjection);
	memcpy(vertex.WorldView, world_view, sizeof(world_view));
	inverse_transpose(world_view, vertex.NormalTransform);
	for (unsigned stage = 0; stage < MAXIMUM_VERTEX_STAGES; ++stage) {
		memcpy(vertex.TextureMatrix[stage], &Transforms[D3DTS_TEXTURE0 + stage]._11, 16 * sizeof(float));
	}

	colour_value(Material.Ambient, vertex.MaterialAmbient);
	colour_value(Material.Diffuse, vertex.MaterialDiffuse);
	colour_value(Material.Specular, vertex.MaterialSpecular);
	colour_value(Material.Emissive, vertex.MaterialEmissive);
	vertex.MaterialPower[0] = Material.Power;
	if (HemiAmbient && !SunActive) std::memcpy(vertex.MaterialPower+1,view+8,3*sizeof(float));
	colour_of(staticLights && Static_Lighting_Matches() ? StaticAmbient : RenderStates[D3DRS_AMBIENT], vertex.GlobalAmbient);

	// Fog start, end and density are floats carried in DWORD states.
	memcpy(&vertex.FogParameters[0], &RenderStates[D3DRS_FOGSTART], sizeof(float));
	memcpy(&vertex.FogParameters[1], &RenderStates[D3DRS_FOGEND], sizeof(float));
	memcpy(&vertex.FogParameters[2], &RenderStates[D3DRS_FOGDENSITY], sizeof(float));
	// Pretransformed vertices are authored in the game's logical screen coordinates.
	vertex.ViewportInverse[0] = LogicalViewport.Width ? 1.0f / (float)LogicalViewport.Width : 0.0f;
	vertex.ViewportInverse[1] = LogicalViewport.Height ? 1.0f / (float)LogicalViewport.Height : 0.0f;

	// The enabled lights in the order Build_Vertex_Description packed them.  The attenuation and the
	// spot cone as DX8Wrapper hands them to the Direct3D 11 backend: {a0, a1, a2, range} and
	// {cos(theta / 2), cos(phi / 2), falloff, 0}.
	const bool *enabled = staticLights && Static_Lighting_Matches() ? StaticLightsEnabled : LightsEnabled;
	const D3DLIGHT9 *lights = staticLights && Static_Lighting_Matches() ? StaticLights : Lights;
	unsigned slot = 0;
	for (unsigned index = 0; index < LIGHT_COUNT && slot < MAXIMUM_VERTEX_LIGHTS; ++index) {
		if (!enabled[index]) {
			continue;
		}
		const D3DLIGHT9 &light = lights[index];
		const float position[3] = { light.Position.x, light.Position.y, light.Position.z };
		const float direction[3] = { light.Direction.x, light.Direction.y, light.Direction.z };
		float (*fields)[4] = vertex.LightFields[slot];
		transform_point(position, view, fields[0]);
		transform_direction(direction, view, fields[1]);
		colour_value(light.Diffuse, fields[2]);
		colour_value(light.Specular, fields[3]);
		fields[4][0] = light.Attenuation0;
		fields[4][1] = light.Attenuation1;
		fields[4][2] = light.Attenuation2;
		fields[4][3] = light.Range;
		fields[5][0] = cosf(light.Theta * 0.5f);
		fields[5][1] = cosf(light.Phi * 0.5f);
		fields[5][2] = light.Falloff;
		fields[5][3] = 0.0f;
		colour_value(light.Ambient, fields[6]);
		++slot;
	}
}

void PosixDevice9::Build_Pixel_Constants(SdlPixelConstants &pixel) const
{
	memset(&pixel, 0, sizeof(pixel));
	colour_of(RenderStates[D3DRS_TEXTUREFACTOR], pixel.TextureFactor);
	colour_of(RenderStates[D3DRS_FOGCOLOR], pixel.FogColour);
	// A whole level, as D3D9 compares it: the program rounds the pixel's alpha to a level first.
	pixel.AlphaReference[0] = SunActive && RenderStates[D3DRS_ALPHABLENDENABLE] ? 8.0f : (float)(RenderStates[D3DRS_ALPHAREF] & 0xFF);
}

bool PosixDevice9::Water_Foam_History_Available() const
{
	// History is an optional CPU-authored image. Never turn a stale stage binding, attachment,
	// invalid mapping or preceding ocean's atlas into a required input of another water draw.
	if (!WaterConstants::FoamHistoryRegisters(PixelShaderConstants)
		|| Textures[14] == NULL || Textures[14]->GetType() != D3DRTYPE_TEXTURE) return false;
	D3DSURFACE_DESC desc;
	if(static_cast<IDirect3DTexture9 *>(Textures[14])->GetLevelDesc(0,&desc)!=D3D_OK
		|| desc.Width==0 || desc.Height==0 || (desc.Usage&D3DUSAGE_RENDERTARGET)!=0) return false;
	// The packed format has two equal logical tiles; malformed/stale bindings must not
	// reinterpret a middle row as a history/direction boundary. Legacy atlases remain valid.
	return WaterConstants::FoamHistoryAtlas(PixelShaderConstants,desc.Width,desc.Height);
}

// Cache derived data by revision/tier; an unchanged frame only copies the accepted snapshot.
static const SdlWaterTuningConstants &Water_Tuning_Constants(unsigned resolution)
{
    struct Cache {unsigned revision=~0u,spectrumRevision=~0u;SdlWaterTuningConstants data{};};
    static Cache caches[3];auto &cache=caches[resolution==64?0:resolution==128?1:2];
    if(cache.revision!=WaterTuning::Revision()) {
        using namespace WaterTuning;const auto &v=Current();auto &d=cache.data;
        WaterCleanShader::SetDrawValues(d,v);
        if(cache.spectrumRevision!=SpectrumRevision()) {
            const auto configuration=WaterFftSpectrum::ForResolution(resolution);
            const auto rms=WaterFftSpectrum::SpectrumHeightRms(WaterFftSpectrum::InitialSpectrum(configuration,true));
            const auto &variance=WaterFftFiltering::SpectrumVariance(configuration,true);
            for(unsigned c=0;c<3;++c) {
                d.WaterTuningRms[c]=rms[c];
                for(unsigned l=0;l<9;++l)d.WaterTuningVariance[l][c]=variance[l][c];
            }
            cache.spectrumRevision=SpectrumRevision();
        }
        cache.revision=Revision();
    }
    return cache.data;
}

void PosixDevice9::Build_Water_Constants(const SdlPixelConstants &pixel_constants, SdlWaterPixelConstants &water) const
{
	memset(&water, 0, sizeof(water));
	water.Combiner = pixel_constants;
	float view_projection[16], inverse_view[16];
	multiply(&Transforms[D3DTS_VIEW]._11, &Transforms[D3DTS_PROJECTION]._11, view_projection);
	if (!render_inverse(view_projection, water.WorldFromClip)
		|| !render_inverse(&Transforms[D3DTS_VIEW]._11, inverse_view)) {
		memset(water.WorldFromClip, 0, sizeof(water.WorldFromClip));
		memset(inverse_view, 0, sizeof(inverse_view));
		for (unsigned i = 0; i < 4; ++i) water.WorldFromClip[i * 5] = inverse_view[i * 5] = 1.0f;
	}
	water.CameraPosition[0] = inverse_view[12];
	water.CameraPosition[1] = inverse_view[13];
	water.CameraPosition[2] = inverse_view[14];
	// Both SV_Position.z and sampled scene depth include the viewport's depth range. Compose its
	// inverse into the unprojection so custom MinZ/MaxZ use the same shader path as the normal range.
	const float depth_range = Viewport.MaxZ - Viewport.MinZ;
	if (depth_range > 1.0e-8f) {
		for (unsigned int column = 0; column < 4; ++column) {
			const float z_row = water.WorldFromClip[8 + column] / depth_range;
			water.WorldFromClip[12 + column] -= Viewport.MinZ * z_row;
			water.WorldFromClip[8 + column] = z_row;
		}
	}
	// SSR projects through the exact inverse of the depth-reconstruction matrix, including the
	// viewport range and invalid-transform fallback above. Invert once per draw on the CPU
	// instead of repeating a cofactor inverse for every water pixel.
	if (!render_inverse(water.WorldFromClip, water.ClipFromWorld)) {
		memset(water.ClipFromWorld, 0, sizeof(water.ClipFromWorld));
		for (unsigned i = 0; i < 4; ++i) water.ClipFromWorld[i * 5] = 1.0f;
	}
	water.Viewport[0] = (float)Viewport.X + 0.5f;
	water.Viewport[1] = (float)Viewport.Y + 0.5f;
	water.Viewport[2] = (float)Viewport.Width;
	water.Viewport[3] = (float)Viewport.Height;
	memcpy(water.WaterParameters, PixelShaderConstants[1], sizeof(water.WaterParameters));
	memcpy(water.ReflectionArea, PixelShaderConstants[2], sizeof(water.ReflectionArea));
	memcpy(water.SunDirection, PixelShaderConstants[3], sizeof(water.SunDirection));
	memcpy(water.SunColour, PixelShaderConstants[4], sizeof(water.SunColour));
	memcpy(water.TerrainParameters, PixelShaderConstants[5], sizeof(water.TerrainParameters));
	memcpy(water.OpticalParameters, PixelShaderConstants[6], sizeof(water.OpticalParameters));
	memcpy(water.HullParameters, PixelShaderConstants[7], sizeof(water.HullParameters));
	memcpy(water.HullData, PixelShaderConstants[8], sizeof(water.HullData));
	memcpy(water.ContactHullData, PixelShaderConstants[96], sizeof(water.ContactHullData));
	memcpy(water.FoamFillLights, PixelShaderConstants[90], sizeof(water.FoamFillLights));
	memcpy(water.MaterialColor, PixelShaderConstants[ModernWaterMaterial::RegisterColor], sizeof(water.MaterialColor));
	memcpy(water.MaterialParameters, PixelShaderConstants[ModernWaterMaterial::RegisterParameters], sizeof(water.MaterialParameters));
	memcpy(water.MaterialOptics, PixelShaderConstants[ModernWaterMaterial::RegisterOptics], sizeof(water.MaterialOptics));
	memcpy(water.MaterialSurface, PixelShaderConstants[ModernWaterMaterial::RegisterSurface], sizeof(water.MaterialSurface));
	if (Water_Foam_History_Available()) {
		memcpy(water.FoamHistoryArea, PixelShaderConstants[88], sizeof(water.FoamHistoryArea));
		memcpy(water.FoamHistoryParameters, PixelShaderConstants[89], sizeof(water.FoamHistoryParameters));
	}
	// River draws must never inherit a preceding ocean draw's hull field.
	if (water.WaterParameters[1] > 0.5f) water.HullParameters[0] = 0;
}

void PosixDevice9::Build_Water_Visual_Constants(const SdlWaterPixelConstants &water, SdlWaterVisualPixelConstants &visual) const
{
	visual.Water=water;
	memcpy(visual.VisualHullMeta,PixelShaderConstants[WaterHullVisualLayout::MetadataRegister],sizeof(visual.VisualHullMeta));
	// River and empty hull draws must not activate a preceding ocean's packet metadata.
	if(water.HullParameters[0]<=0) memset(visual.VisualHullMeta,0,sizeof(visual.VisualHullMeta));
}

//-------------------------------------------------------------------------------------------------
// The draws (A3c): recorded on the GPU with a window, nothing without one.
//-------------------------------------------------------------------------------------------------

// The vertices a primitive count reads; for an indexed draw, the indices.
static unsigned vertices_of(D3DPRIMITIVETYPE type, unsigned count)
{
	switch (type) {
		case D3DPT_POINTLIST:		return count;
		case D3DPT_LINELIST:		return count <= UINT32_MAX / 2 ? count * 2 : 0;
		case D3DPT_LINESTRIP:		return count + 1;
		case D3DPT_TRIANGLELIST:	return count <= UINT32_MAX / 3 ? count * 3 : 0;
		case D3DPT_TRIANGLESTRIP:	return count + 2;
		case D3DPT_TRIANGLEFAN:		return count <= UINT32_MAX / (3 * sizeof(uint32_t)) ? count + 2 : 0;
		default:					return 0;
	}
}

// A fan as a list: triangle k is (0, k + 1, k + 2) of the fan's vertices, D3D9's winding.
template <class Index>
static void expand_fan(const Index *fan, unsigned first, unsigned count, Index *list)
{
	for (unsigned k = 0; k < count; ++k) {
		list[k * 3] = fan != NULL ? fan[0] : (Index)first;
		list[k * 3 + 1] = fan != NULL ? fan[k + 1] : (Index)(first + k + 1);
		list[k * 3 + 2] = fan != NULL ? fan[k + 2] : (Index)(first + k + 2);
	}
}

static bool is_dynamic(IDirect3DVertexBuffer9 *buffer)
{
	D3DVERTEXBUFFER_DESC desc;
	return buffer->GetDesc(&desc) == D3D_OK && (desc.Usage & D3DUSAGE_DYNAMIC) != 0;
}

static bool is_dynamic(IDirect3DIndexBuffer9 *buffer)
{
	D3DINDEXBUFFER_DESC desc;
	return buffer->GetDesc(&desc) == D3D_OK && (desc.Usage & D3DUSAGE_DYNAMIC) != 0;
}

void PosixDevice9::Refuse_Draw(const std::string &reason)
{
	if (SunActive) SunFailed = true;
	unsigned int &count = DrawRefusals[reason];
	if (count++ == 0) {
		fprintf(stderr, "PosixDevice9: a draw refused: %s\n", reason.c_str());
	}
}

static const char *draw_trace()
{
	static const char *trace = std::getenv("ZH_GPU_TRACE");
	return trace;
}

// A development aid until A3d's capture: ZH_GPU_TRACE="1024x1024" prints the state of each draw whose
// stage-0 texture is that size, once per distinct program pair and texture, with its first vertices.
void PosixDevice9::Trace_Draw_If_Asked(const DrawCall &call, const std::string &programs,
	PosixVertexBuffer9 *vertex_buffer, unsigned int stride)
{
	const char *trace = draw_trace();
	if (trace == NULL || Textures[0] == NULL || Textures[0]->GetType() != D3DRTYPE_TEXTURE) {
		return;
	}
	if (strcmp(trace, "alphatest") == 0) {
		// Every alpha-tested draw: the trees, the foliage, the cut-out models.
		if (RenderStates[D3DRS_ALPHATESTENABLE] == 0) {
			return;
		}
	}
	else {
		unsigned int width = 0, height = 0;
		if (sscanf(trace, "%ux%u", &width, &height) != 2) {
			return;
		}
		D3DSURFACE_DESC desc;
		static_cast<IDirect3DTexture9 *>(Textures[0])->GetLevelDesc(0, &desc);
		if (desc.Width != width || desc.Height != height) {
			return;
		}
	}
	static std::set<std::string> seen;
	char texture_name[32];
	snprintf(texture_name, sizeof(texture_name), "%p", (void *)Textures[0]);
	if (!seen.insert(programs + " " + texture_name).second || seen.size() > 64) {
		return;
	}
	fprintf(stderr, "TRACE draw: type %u, %u primitives, FVF 0x%x, stride %u, programs %s\n", (unsigned)call.Type,
		call.PrimitiveCount, (unsigned)FVF, stride, programs.c_str());
	for (unsigned int stage = 0; stage < 3; ++stage) {
		const RenderUInt32 *ts = TextureStageStates[stage];
		unsigned int w = 0, h = 0, format = 0;
		if (Textures[stage] != NULL && Textures[stage]->GetType() == D3DRTYPE_TEXTURE) {
			D3DSURFACE_DESC d;
			static_cast<IDirect3DTexture9 *>(Textures[stage])->GetLevelDesc(0, &d);
			w = d.Width; h = d.Height; format = d.Format;
		}
		fprintf(stderr, "TRACE   stage %u: colour op %u (%x,%x,%x) alpha op %u (%x,%x,%x) tci 0x%x ttff %u; texture %ux%u fmt %u;"
			" sampler u%u v%u min%u mag%u mip%u\n", stage, (unsigned)ts[D3DTSS_COLOROP], (unsigned)ts[D3DTSS_COLORARG0],
			(unsigned)ts[D3DTSS_COLORARG1], (unsigned)ts[D3DTSS_COLORARG2], (unsigned)ts[D3DTSS_ALPHAOP],
			(unsigned)ts[D3DTSS_ALPHAARG0], (unsigned)ts[D3DTSS_ALPHAARG1], (unsigned)ts[D3DTSS_ALPHAARG2],
			(unsigned)ts[D3DTSS_TEXCOORDINDEX], (unsigned)ts[D3DTSS_TEXTURETRANSFORMFLAGS], w, h, format,
			(unsigned)SamplerStates[stage][D3DSAMP_ADDRESSU], (unsigned)SamplerStates[stage][D3DSAMP_ADDRESSV],
			(unsigned)SamplerStates[stage][D3DSAMP_MINFILTER], (unsigned)SamplerStates[stage][D3DSAMP_MAGFILTER],
			(unsigned)SamplerStates[stage][D3DSAMP_MIPFILTER]);
	}
	const RenderUInt32 *rs = RenderStates;
	fprintf(stderr, "TRACE   lighting %u colorvertex %u sources d%u a%u e%u s%u; blend %u %u/%u op %u; alphatest %u ref %u func %u;"
		" z %u/%u; cull %u; fog %u; tfactor 0x%08x; ambient 0x%08x; specular %u\n", (unsigned)rs[D3DRS_LIGHTING],
		(unsigned)rs[D3DRS_COLORVERTEX], (unsigned)rs[D3DRS_DIFFUSEMATERIALSOURCE], (unsigned)rs[D3DRS_AMBIENTMATERIALSOURCE],
		(unsigned)rs[D3DRS_EMISSIVEMATERIALSOURCE], (unsigned)rs[D3DRS_SPECULARMATERIALSOURCE], (unsigned)rs[D3DRS_ALPHABLENDENABLE],
		(unsigned)rs[D3DRS_SRCBLEND], (unsigned)rs[D3DRS_DESTBLEND], (unsigned)rs[D3DRS_BLENDOP], (unsigned)rs[D3DRS_ALPHATESTENABLE],
		(unsigned)rs[D3DRS_ALPHAREF], (unsigned)rs[D3DRS_ALPHAFUNC], (unsigned)rs[D3DRS_ZENABLE], (unsigned)rs[D3DRS_ZWRITEENABLE],
		(unsigned)rs[D3DRS_CULLMODE], (unsigned)rs[D3DRS_FOGENABLE], (unsigned)rs[D3DRS_TEXTUREFACTOR], (unsigned)rs[D3DRS_AMBIENT],
		(unsigned)rs[D3DRS_SPECULARENABLE]);
	fprintf(stderr, "TRACE   material diffuse %.2f %.2f %.2f %.2f ambient %.2f %.2f %.2f emissive %.2f %.2f %.2f; lights on:",
		Material.Diffuse.r, Material.Diffuse.g, Material.Diffuse.b, Material.Diffuse.a, Material.Ambient.r, Material.Ambient.g,
		Material.Ambient.b, Material.Emissive.r, Material.Emissive.g, Material.Emissive.b);
	for (unsigned int i = 0; i < LIGHT_COUNT; ++i) {
		if (LightsEnabled[i]) fprintf(stderr, " %u(type %u diffuse %.2f %.2f %.2f)", i, (unsigned)Lights[i].Type,
			Lights[i].Diffuse.r, Lights[i].Diffuse.g, Lights[i].Diffuse.b);
	}
	fprintf(stderr, "\n");
	const uint8_t *bytes = NULL;
	if (call.UserVertices != NULL) {
		bytes = (const uint8_t *)call.UserVertices;
	}
	else if (vertex_buffer != NULL) {
		const unsigned int first = call.Indexed ? (unsigned int)call.BaseVertex + call.MinVertex : call.StartVertex;
		bytes = vertex_buffer->storage().bytes() + StreamOffsets[0] + (size_t)first * stride;
	}
	for (unsigned int v = 0; bytes != NULL && v < 3; ++v) {
		fprintf(stderr, "TRACE   vertex %u:", v);
		for (unsigned int word = 0; word < stride / 4; ++word) {
			uint32_t bits;
			memcpy(&bits, bytes + (size_t)v * stride + word * 4, 4);
			float value;
			memcpy(&value, &bits, 4);
			fprintf(stderr, " %08x(%g)", bits, value);
		}
		fprintf(stderr, "\n");
	}
}

SDL_GPUTexture *PosixDevice9::Gpu_Texture_Of(IDirect3DSurface9 *surface, std::string &refusal)
{
	if (surface == BackBuffer) {
		return Gpu->Back_Buffer();
	}
	// A level of a render-target texture draws into that texture's GPU copy, which its draws then sample.
	IDirect3DTexture9 *texture = NULL;
	if (surface->GetContainer(IID_IDirect3DTexture9, (void **)&texture) == D3D_OK && texture != NULL) {
		IDirect3DSurface9 *level0 = NULL;
		texture->GetSurfaceLevel(0, &level0);
		const bool first_level = level0 == surface;
		if (level0 != NULL) {
			level0->Release();
		}
		SDL_GPUTexture *result = NULL;
		if (first_level) {
			result = Mirrors->Texture(texture, refusal);
		}
		else {
			refusal = "a texture level other than the first as a render target";
		}
		texture->Release();
		return result;
	}
	return Mirrors->Surface(surface, false, refusal);
}

bool PosixDevice9::Resolve_Target(SdlTarget &target, std::string &refusal)
{
	if (Sun_Target(target)) return true;
	if (RenderTargets[1] != NULL || RenderTargets[2] != NULL || RenderTargets[3] != NULL) {
		refusal = "more than one render target";
		return false;
	}
	IDirect3DSurface9 *colour = RenderTargets[0];
	if (colour == NULL) {
		refusal = "no render target";
		return false;
	}
	if (Post_Target(colour, target)) {
		// Explicit main post target; all texture mirrors retain their own formats and identity.
	}
	else if (colour == BackBuffer) {
		target = Gpu->Back_Buffer_Target();
	}
	else {
		D3DSURFACE_DESC desc;
		colour->GetDesc(&desc);
		target.Colour = Gpu_Texture_Of(colour, refusal);
		target.Width = desc.Width;
		target.Height = desc.Height;
		if (target.Colour == NULL) {
			return false;
		}
		target.Depth = NULL;
	}
	// The depth-stencil: the implicit one where it fits, a size-matched scratch one where it does not
	// (D3D9 lets a smaller target borrow the bigger surface; SDL3 GPU wants one size a pass), and a
	// created depth surface's own.  With none bound, the draw's depth state is off and any one serves.
	if (DepthStencil != NULL && DepthStencil != DepthSurface) {
		D3DSURFACE_DESC desc;
		DepthStencil->GetDesc(&desc);
		if (desc.Width == target.Width && desc.Height == target.Height) {
			target.Depth = Mirrors->Surface(DepthStencil, true, refusal);
			return target.Depth != NULL;
		}
	}
	// The main scene owns its depth even when an unrelated render target has the same size.
	if (!target.Depth) target.Depth = Gpu->Depth_For(target.Width, target.Height);
	if (target.Depth == NULL) {
		refusal = "no depth-stencil of the target's size";
		return false;
	}
	return true;
}

bool PosixDevice9::Engine_Program_Of(const void *shader, const char *stage, int &program)
{
	const std::string name = Engine_Name_Of(shader);
	program = EngineShader_From_File(name.c_str());
	if (program == ENGINE_SHADER_NONE) {
		Refuse_Draw(std::string("a ") + stage + " shader with no transcription: "
			+ (name.empty() ? std::string("one never registered") : name));
		return false;
	}
	return true;
}

RenderResult PosixDevice9::DrawPrimitive(D3DPRIMITIVETYPE type, unsigned int start_vertex, unsigned int primitive_count)
{
	DrawCall call;
	memset(&call, 0, sizeof(call));
	call.Type = type;
	call.PrimitiveCount = primitive_count;
	call.StartVertex = start_vertex;
	return Gpu_Draw(call);
}

RenderResult PosixDevice9::DrawIndexedPrimitive(D3DPRIMITIVETYPE type, int base_vertex, unsigned int min_vertex,
	unsigned int vertex_count, unsigned int start_index, unsigned int primitive_count)
{
	DrawCall call;
	memset(&call, 0, sizeof(call));
	call.Type = type;
	call.PrimitiveCount = primitive_count;
	call.Indexed = true;
	call.BaseVertex = base_vertex;
	call.MinVertex = min_vertex;
	call.VertexCount = vertex_count;
	call.StartIndex = start_index;
	return Gpu_Draw(call);
}

RenderResult PosixDevice9::DrawPrimitiveUP(D3DPRIMITIVETYPE type, unsigned int primitive_count, const void *vertices,
	unsigned int stride)
{
	if (vertices == NULL) {
		if (SunActive) SunFailed = true;
		return D3DERR_INVALIDCALL;
	}
	DrawCall call;
	memset(&call, 0, sizeof(call));
	call.Type = type;
	call.PrimitiveCount = primitive_count;
	call.UserVertices = vertices;
	call.UserStride = stride;
	const RenderResult result = Gpu_Draw(call);
	// D3D9: "After calling DrawPrimitiveUP, the stream 0 settings ... are set to NULL."
	Posix_Bind(Streams[0], (IDirect3DVertexBuffer9 *)NULL);
	StreamOffsets[0] = 0;
	StreamStrides[0] = 0;
	return result;
}

bool RigidOrderedRanges::Draw(IDirect3DDevice9 *device, const Range *ranges,
    const float *worlds, unsigned count)
{
    auto *native = dynamic_cast<PosixDevice9 *>(device);
    return native && native->Draw_Ordered_Rigid(ranges, worlds, count);
}

bool PosixDevice9::Draw_Ordered_Rigid(const RigidOrderedRanges::Range *ranges,
    const float *worlds, unsigned count)
{
    using namespace RigidOrderedRanges;
    if (!Enabled() || !ranges || !worlds || count < 2 || count > 256
        || SdlGpuDirectTerrain::ActiveOwner == this || Fault("prepare")) {
        return false;
    }
    Shared shared;
    if (!OptionalAllocation::Try<ErrorCode, ERROR_OUT_OF_MEMORY>([&] {
            return Inspect_Ordered_Rigid(shared);
        })) return false;
    BatchObserve(PresentCount);
    auto &metrics = BatchStats().Frame;
    metrics.Attempted[shared.Pass] += count;
    bool accepted = false;
    try {
        Range checked[256];
        unsigned checkedCount = 0;
        for (unsigned source = 0; source < count; ++source) {
            for (unsigned component = 0; component < 16; ++component) {
                if (!std::isfinite(worlds[source * 16 + component])) {
                    ++metrics.Refused[shared.Pass];
                    return false;
                }
            }
            bool known = false;
            for (unsigned i = 0; i < checkedCount; ++i) {
                if (Same(checked[i], ranges[source])) {
                    known = true;
                    break;
                }
            }
            if (!known) {
                if (!Validate_Ordered_Rigid(shared, ranges[source])) {
                    ++metrics.Refused[shared.Pass];
                    return false;
                }
                checked[checkedCount++] = ranges[source];
            }
        }
        // The caller applied the first source's complete state. Shared constants
        // must never come from a different world on direct native API calls.
        if (std::memcmp(&Transforms[D3DTS_WORLD], worlds, 64) != 0) {
            ++metrics.Refused[shared.Pass];
            return false;
        }
        DrawCall call = {};
        call.Type = D3DPT_TRIANGLELIST;
        call.Indexed = true;
        call.BaseVertex = ranges[0].BaseVertex;
        call.MinVertex = ranges[0].MinVertex;
        call.VertexCount = ranges[0].VertexCount;
        call.StartIndex = ranges[0].FirstIndex;
        call.PrimitiveCount = ranges[0].IndexCount / 3;
        call.OrderedRanges = ranges;
        call.OrderedWorlds = worlds;
        call.OrderedShared = &shared;
        call.OrderedCount = count;
        call.OrderedAccepted = &accepted;
        Gpu_Draw(call);
    } catch (const std::bad_alloc &) {
        // Every optional recorder reserves before publication. No source was
        // committed, so the caller can run the complete ordinary path below.
    } catch (ErrorCode error) {
        if (error != ERROR_OUT_OF_MEMORY) throw;
        // Every optional recorder reserves before publication. No source was
        // committed, so the caller can run the complete ordinary path below.
    }
    if (!accepted) {
        ++metrics.Refused[shared.Pass];
    }
    return accepted;
}

namespace {
// A depth-sorted volley can switch between the same few particle states thousands
// of times. Keep the order, but resolve each state and stage the two streams once.
// No resource is owned here. Both the sorter's scope and the GPU batch must match.
struct SortedParticleDraws {
	struct Source {
		PosixVertexBuffer9 *vb;
		PosixIndexBuffer9 *ib;
		unsigned vertexStart, indexStart, stride, fvf;
	};
	struct Slot {
		unsigned state;
		uint32_t source;
		bool receivesSun;
	};
	static constexpr unsigned Capacity = 64;
	Slot slots[Capacity];
	SdlGpuFrame *frame;
	uint64_t batch;
	Source source;
	unsigned vbVersion, ibVersion, vertexOffset, indexOffset;
	SdlTarget target;
	bool sunReady;

	Slot &slot(unsigned state) { return slots[state % Capacity]; }

	bool matches(SdlGpuFrame *gpu, const SdlTarget &to, bool sun, const Source &input) const
	{
		return frame == gpu && batch == gpu->Batch() && sunReady == sun
			&& target.Colour == to.Colour && target.Depth == to.Depth
			&& target.Width == to.Width && target.Height == to.Height
			&& source.vb == input.vb && source.ib == input.ib
			&& source.vertexStart == input.vertexStart && source.indexStart == input.indexStart
			&& source.fvf == input.fvf && source.stride == input.stride
			&& vbVersion == input.vb->storage().version() && ibVersion == input.ib->storage().version();
	}

	void stage(SdlGpuFrame *gpu, const SdlTarget &to, bool sun, const Source &input,
		const RenderParticles::SortedBatch &sorted)
	{
		for (auto &entry : slots) entry.state = RenderParticles::SortedBatch::Uncached;
		frame = gpu;
		batch = gpu->Batch();
		target = to;
		sunReady = sun;
		source = input;
		vbVersion = input.vb->storage().version();
		ibVersion = input.ib->storage().version();
		const unsigned vBytes = sorted.vertices * input.stride, iBytes = sorted.indices * 2;
		memcpy(gpu->Stage(vBytes, vertexOffset), input.vb->storage().bytes() + input.vertexStart, vBytes);
		memcpy(gpu->Stage(iBytes, indexOffset), input.ib->storage().bytes() + input.indexStart, iBytes);
	}
};
}

RenderResult PosixDevice9::Gpu_Draw(const DrawCall &call, bool allowTerrainRelief)
{
	const bool directTerrain = SdlGpuDirectTerrain::ActiveOwner == this;
    if (directTerrain && call.OrderedCount > 1) {
        return D3D_OK;
    }
	// PERF1: the CPU time spent here, added to the frame's when ZH_GPU_TIMING asks.
	struct DrawTimer
	{
		double *Into;
		Uint64 Start;
		explicit DrawTimer(double *into) : Into(into), Start(into != NULL ? SDL_GetTicksNS() : 0) {}
		~DrawTimer() { if (Into != NULL) *Into += (double)(SDL_GetTicksNS() - Start) / 1.0e6; }
	} timer(Timing_Is_Asked() ? &TimingDrawMs : NULL);
	// PERF1's hitch hunt: with ZH_GPU_CREATION_LOG, a draw over 20 ms says how long each of its phases took.
	struct PhaseClock
	{
		bool On;
		double Start, Last;
		double Took[8];
		const char *Names[8];
		int Count;
		double Parts[3];	// inside the copies: textures, samplers, buffers
		int Rounds;
		explicit PhaseClock(bool on) : On(on), Start(on ? Sdl_Now_Ms() : 0.0), Last(Start), Count(0), Rounds(0) { Parts[0] = Parts[1] = Parts[2] = 0.0; }
		double Now() const { return On ? Sdl_Now_Ms() : 0.0; }
		void Part(int which, double since) { if (On) Parts[which] += Sdl_Now_Ms() - since; }
		void Mark(const char *name)
		{
			if (!On || Count == 8) return;
			const double now = Sdl_Now_Ms();
			Names[Count] = name;
			Took[Count++] = now - Last;
			Last = now;
		}
		~PhaseClock()
		{
			if (!On) return;
			const double now = Sdl_Now_Ms();
			if (now - Start <= 20.0) return;
			char line[512];
			int used = snprintf(line, sizeof(line), "PosixDevice9 create: t %10.1f ms  SLOW DRAW %8.2f ms:", Start, now - Start);
			for (int i = 0; i < Count && used > 0 && (size_t)used < sizeof(line); ++i) {
				used += snprintf(line + used, sizeof(line) - used, " %s %.2f", Names[i], Took[i]);
			}
			if (used > 0 && (size_t)used < sizeof(line)) {
				snprintf(line + used, sizeof(line) - used, " rest %.2f (copies: textures %.2f samplers %.2f buffers %.2f rounds %d)",
					now - Last, Parts[0], Parts[1], Parts[2], Rounds);
			}
			Sdl_Creation_Log_Line(line);
		}
	} phases(Sdl_Creation_Log_Asked());

	const unsigned int reads = vertices_of(call.Type, call.PrimitiveCount);
	if (reads < call.PrimitiveCount
		|| (call.Indexed && uint64_t(call.MinVertex) + call.VertexCount > UINT32_MAX)) {
		if (SunActive) SunFailed = true;
		return D3DERR_INVALIDCALL;
	}
	if (Gpu == NULL || call.PrimitiveCount == 0) {
		return D3D_OK;		// -headless: drawn into a window nobody sees
	}

	// The engine's own programs (A3e).  The device never runs D3D bytecode: a bound shader is drawn from
	// D3's transcription of the program it was registered as (Platform/EngineShaderName.h), the other half
	// from the generators, as the Direct3D 11 backend draws them.  A shader that cannot be named is refused
	// by its name, never drawn as something close.
	int vertex_engine = ENGINE_SHADER_NONE;
	int pixel_engine = ENGINE_SHADER_NONE;
	if (VertexShader != NULL && !Engine_Program_Of(VertexShader, "vertex", vertex_engine)) {
		return D3D_OK;
	}
	if (PixelShader != NULL && !Engine_Program_Of(PixelShader, "pixel", pixel_engine)) {
		return D3D_OK;
	}
	if (vertex_engine != ENGINE_SHADER_NONE && pixel_engine != ENGINE_SHADER_NONE) {
		Refuse_Draw("an engine vertex program with an engine pixel program (a pair the game does not make)");
		return D3D_OK;
	}
	// The stream's layout is the FVF's with a transcribed program too: D3's Trees reads the tree buffer's
	// FVF slots, as the Direct3D 11 backend lays it out, and its D3D8 declaration only made the shader.
	if (FVF == 0) {
		Refuse_Draw("a vertex declaration and no FVF");
		return D3D_OK;
	}
	if (RenderStates[D3DRS_CLIPPLANEENABLE] != 0) {
		Refuse_Draw("user clip planes");
		return D3D_OK;
	}

	Mirrors->Collect_Dead();
	if (Gpu->Batch_Is_Full()) {
		if (!Gpu->Flush()) { Refuse_Draw("batch submission failed"); return D3D_OK; }
	}
	phases.Mark("dead+full");

	// Where it draws (A3d): the back buffer, or a render target's GPU texture.
	std::string target_refusal;
	SdlTarget target;
	if (!Resolve_Target(target, target_refusal)) {
		Refuse_Draw("the render target: " + target_refusal);
		return D3D_OK;
	}

	static thread_local SortedParticleDraws particles;
	auto *sorted = RenderParticles::SortedBatch::Current;
	SortedParticleDraws::Slot *particle = nullptr;
	SortedParticleDraws::Source particleSource;
	// Unlit particles use the vertex colours (including smoke glow). Lit meshes
	// can depend on the lights left enabled by intervening draws.
	if (sorted && sorted->state != RenderParticles::SortedBatch::Uncached && !directTerrain
		&& !SunActive && !RenderStates[D3DRS_LIGHTING] && !VertexShader && !PixelShader
		&& !SkinBinding.count && !call.OrderedCount
		&& !draw_trace() && !Capture_Is_Asked() && !ProfileVertexStaging && !FailNextVertexStage
		&& !SpriteRefusalForTest && !ModelRefusalForTest && !ModelEffect
		// Very small diagnostic limits would cause many uploads of the same geometry.
		&& (!Gpu->Batch_Draw_Limit() || Gpu->Batch_Draw_Limit() >= 512)
		&& call.Indexed && !call.UserVertices && call.Type == D3DPT_TRIANGLELIST
		&& call.BaseVertex >= 0 && call.StartIndex >= sorted->first && Streams[0] && Indices
		&& uint64_t(call.MinVertex) + call.VertexCount <= sorted->vertices
		&& uint64_t(sorted->first) + reads <= sorted->indices) {
		auto *vb = static_cast<PosixVertexBuffer9 *>(Streams[0]);
		auto *ib = static_cast<PosixIndexBuffer9 *>(Indices);
		const uint64_t start = StreamOffsets[0] + uint64_t(call.BaseVertex) * StreamStrides[0];
		const uint64_t first = uint64_t(call.StartIndex - sorted->first) * 2;
		if (is_dynamic(vb) && is_dynamic(ib) && ib->format() == D3DFMT_INDEX16
			&& !vb->storage().lockCount() && !ib->storage().lockCount()
			&& start + uint64_t(sorted->vertices) * StreamStrides[0] <= vb->storage().length()
			&& first + uint64_t(sorted->indices) * 2 <= ib->storage().length()) {
			particleSource = {vb, ib, unsigned(start), unsigned(first), StreamStrides[0], FVF};
			particle = &particles.slot(sorted->state);
			if (!sorted->fresh && particles.matches(Gpu, target, SunReady, particleSource)
				&& particle->state == sorted->state) {
				Gpu->Set_Target(target);
				Gpu->Record_Particle_Range(particle->source, sorted->first, reads);
				++DrawsRecorded;
				if (particle->receivesSun) {
					++SunSolidReceivers;
					if (Sun_Camera_Space()) ++SunCameraReceivers;
					if (RenderStates[D3DRS_ALPHABLENDENABLE]) ++SunAlphaReceivers;
				}
				return D3D_OK;
			}
		}
	}

    const bool foam_requested = EngineShader_Reads_Scene_Depth(static_cast<EngineShaderProgram>(pixel_engine));
    const int foam_plain = pixel_engine == ENGINE_SHADER_WATER_TRAPEZOID_FOAM ?
        ENGINE_SHADER_WATER_CLASSIC_TRAPEZOID : ENGINE_SHADER_WATER_CLASSIC_RIVER;
    bool classic_foam = false, foam_fallback = false;
    SDL_GPUTexture *foam_depth = nullptr, *foam_white = nullptr; SDL_GPUSampler *foam_sampler = nullptr;
    const unsigned foam_fault = foam_requested ? FoamRefusalForTest & 14u : 0;
    if (foam_requested) {
        FoamRefusalForTest &= ~14u;
        classic_foam = !(foam_fault & 8) && Prepare_Classic_Water_Foam() &&
            (foam_depth = Classic_Water_Depth()) && (foam_sampler = Samplers->Sampler(SamplerStates[0])) && (foam_white = Mirrors->White());
        if (!classic_foam) { pixel_engine = foam_plain; foam_fallback = true; }
    }
	// The programs and the pipeline.
	std::string refusal;
	SdlVertexLayout layout;
	if (!Sdl_Vertex_Layout(FVF, layout, refusal)) {
		Refuse_Draw("the vertex format: " + refusal);
		return D3D_OK;
	}
	CombinerDescription combiner;
	VertexPipelineDescription vertex;
	Build_Combiner_Description(combiner);
	// Cloud, light map and shroud can share slots. Follow the actual 2D resource,
	// including in fixed-function road, bridge and multipass terrain draws.
	float cloudFade[3] = {};
	const bool fixed = pixel_engine == ENGINE_SHADER_NONE;
	if (fixed || EngineShader_Paints_Ground(static_cast<EngineShaderProgram>(pixel_engine))) {
		for (unsigned stage = 0; stage < 3; ++stage) {
			if (fixed) {
				if (stage >= combiner.StageCount) break;
				if (combiner.Stages[stage].TextureCoordinateIndex != D3DTSS_TCI_CAMERASPACEPOSITION) continue;
			}
			auto *texture = Textures[stage];
			if (!texture || texture->GetType() != D3DRTYPE_TEXTURE) continue;
			const float fade = static_cast<PosixTexture9 *>(texture)->cloudShadowFade;
			if (fade < 0.0f) continue;
			cloudFade[stage] = fade;
			if (fixed) combiner.CloudShadowMask |= 1u << stage;
		}
	}
	const unsigned bump = fixed ? combiner.BumpMask() : 0;
	combiner.ShadowReceiving = Sun_Receiving(vertex_engine, pixel_engine, target);
	const bool terrain_lighting = vertex_engine == ENGINE_SHADER_NONE && Terrain_Lighting_Receives(pixel_engine,target);
	combiner.PixelPipeline.TerrainRelight = Terrain_Relight_Receives(vertex_engine,pixel_engine,target);
	if (allowTerrainRelief && combiner.PixelPipeline.TerrainRelight && TerrainReliefEnabled && TerrainReliefMap && Textures[0]) {
		combiner.PixelPipeline.TerrainRelief = pixel_engine == ENGINE_SHADER_NONE
			? combiner.StageCount && combiner.Stages[0].TextureBound
			: pixel_engine == ENGINE_SHADER_TERRAIN || pixel_engine == ENGINE_SHADER_TERRAIN_NOISE
				|| pixel_engine == ENGINE_SHADER_TERRAIN_NOISE_2 || pixel_engine == ENGINE_SHADER_ROAD_NOISE_2;
	}
	combiner.DrawEffect = SunActive ? SunCasterEffect :
        vertex_engine == ENGINE_SHADER_NONE && pixel_engine == ENGINE_SHADER_NONE ? Draw_Model_Effect() : DRAW_EFFECT_NONE;
    SDL_GPUTexture *model_colour = nullptr;
    SDL_GPUSampler *model_sampler = nullptr;
    if (combiner.DrawEffect && combiner.DrawEffect != DRAW_EFFECT_CLOAK_SHADOW) {
        model_colour = combiner.DrawEffect == DRAW_EFFECT_CLOAK ? Model_Colour() : Mirrors->White();
        model_sampler = Samplers->Sampler(SamplerStates[0]);
        if (!model_colour || !model_sampler) combiner.DrawEffect = DRAW_EFFECT_NONE;
    }
    combiner.TeamGlow = TeamGlowAllowed && TeamGlowDraw && ParticlesAllowed && !SunActive
        && vertex_engine == ENGINE_SHADER_NONE && pixel_engine == ENGINE_SHADER_NONE && !(FVF & D3DFVF_XYZRHW)
        && !RenderStates[D3DRS_ALPHABLENDENABLE] && combiner.DrawEffect == DRAW_EFFECT_NONE && ModelEffect == DRAW_EFFECT_NONE
        && Post_Additive_Gain(target) != 1;
    const unsigned model_fault = (combiner.DrawEffect && !SunActive) || combiner.TeamGlow ? ModelRefusalForTest & 12u : 0;
    if (model_fault) ModelRefusalForTest &= ~12u;
    SDL_GPUTexture *sprite_depth = nullptr;
    SDL_GPUSampler *sprite_sampler = nullptr;
    const bool sprite_format = ParticlesAllowed && !SunActive && vertex_engine == ENGINE_SHADER_NONE
        && pixel_engine == ENGINE_SHADER_NONE && !(FVF & D3DFVF_XYZRHW)
        && (FVF & D3DFVF_TEXCOUNT_MASK) >= D3DFVF_TEX2;
    const auto source_blend = RenderStates[D3DRS_SRCBLEND], destination_blend = RenderStates[D3DRS_DESTBLEND];
    const bool sprite_blend = RenderStates[D3DRS_ALPHABLENDENABLE] && source_blend != D3DBLEND_DESTCOLOR
        && source_blend != D3DBLEND_ZERO && destination_blend != D3DBLEND_SRCCOLOR;
    if (sprite_format && sprite_blend) {
        if (FireLookDraw && TextureStageStates[1][D3DTSS_COLOROP] == D3DTOP_DISABLE)
            combiner.FireLook = source_blend == D3DBLEND_ONE ? FIRE_LOOK_COLOUR : FIRE_LOOK_ALPHA;
        if (SoftParticlesDraw && Sun_Camera_Space()) {
            SdlGpuParticlesContext context;
            if (Read_Particle_Context(context) && context.SoftAllowed && context.SoftDepth &&
                (sprite_sampler = Samplers->Sampler(SamplerStates[0]))) {
                sprite_depth = context.SoftDepth;
                combiner.SoftParticle = source_blend == D3DBLEND_ONE ? SOFT_PARTICLE_COLOUR : SOFT_PARTICLE_ALPHA;
            }
        }
    }
    const unsigned sprite_fault = (combiner.SoftParticle || combiner.FireLook) ? SpriteRefusalForTest : 0;
    if (combiner.SoftParticle || combiner.FireLook) SpriteRefusalForTest = 0;

	// The alternate is selected per receiver, never by a global support flag. A failed optional
	// receiver below restores the full vertex environment and its matching program.
	bool static_lighting = combiner.ShadowReceiving && Static_Lighting_Matches() && BlastLightCount
		&& !Sun_Camera_Space() && vertex_engine == ENGINE_SHADER_NONE && pixel_engine == ENGINE_SHADER_NONE;
	combiner.SmokeGlow = !EmissiveDraw && SmokeGlow && vertex_engine==ENGINE_SHADER_NONE && pixel_engine==ENGINE_SHADER_NONE
		&& !RenderStates[D3DRS_LIGHTING] && (FVF&D3DFVF_NORMAL) && !(FVF&D3DFVF_XYZRHW);
	if (vertex_engine == ENGINE_SHADER_NONE && !Build_Vertex_Description(vertex, &refusal, static_lighting)) {
		Refuse_Draw(refusal);
		return D3D_OK;
	}
	combiner.WaterOverlay = vertex_engine == ENGINE_SHADER_NONE && vertex.WaterOverlay;
	float shroud_rect[4] = {};
	IDirect3DBaseTexture9 *overlay_shroud = combiner.WaterOverlay ? Overlay_Shroud(shroud_rect) : nullptr;
	// A grass batch can carry leaf weights for juniper. Ordinary grass,
	// the blade pass and all shadow casters leave this varying unused.
	const bool leafBatch = (vertex_engine == ENGINE_SHADER_TREES || vertex_engine == ENGINE_SHADER_GRASS)
		&& VertexShaderConstants[8][3] >= 2.f;
	combiner.LeafLighting = !SunActive && pixel_engine == ENGINE_SHADER_NONE &&
		(leafBatch || (vertex_engine == ENGINE_SHADER_NONE && vertex.LeafLighting));
    if (vertex_engine == ENGINE_SHADER_NONE) {
        vertex.SmokeGlow = combiner.SmokeGlow;
        vertex.SoftParticle = combiner.SoftParticle != SOFT_PARTICLE_NONE;
        vertex.FireLook = combiner.FireLook != FIRE_LOOK_NONE;
    }
	// The dedicated generated water vertex path deliberately avoids arbitrary engine-program
	// pairing. Only this path may bind native FFT textures to the vertex stage.
    const bool modernWaterProgram = !SunActive
        && (pixel_engine == ENGINE_SHADER_WATER_TRAPEZOID || pixel_engine == ENGINE_SHADER_WATER_RIVER);
    const bool traceWater = phases.On && modernWaterProgram && Timing_Is_Asked();
    const auto countPrograms = [&] { return Programs->Programs_Built() + Gpu->Water_Shading_Programs(); };
    const auto countPipelines = [&] { return Pipelines->Pipelines_Requested() + Gpu->Water_Depth_Pipelines(); };
    const unsigned waterPrograms = traceWater ? countPrograms() : 0;
    const unsigned waterPipelines = traceWater ? countPipelines() : 0;
	const bool fft_requested = Water_Fft_Requested(vertex_engine,pixel_engine,vertex);
	const bool river_fft = !SunActive && pixel_engine == ENGINE_SHADER_WATER_RIVER
		&& vertex_engine == ENGINE_SHADER_NONE && !vertex.LightingEnabled
		&& PixelShaderConstants[ModernWaterMaterial::RegisterOptics][3] > 0.5f
		&& WaterFftSampling::Enabled();
	// A prepared patch's CPU vertex heights can be absent. Reuse its actual FFT decision
	// for every index batch, and refuse a violated scope instead of silently flattening it.
	if(PreparedWaterFft.token && (!fft_requested || !Prepared_Water_Fft_Matches(vertex))) {
		Refuse_Draw("prepared water FFT scope changed before draw");return D3D_OK;
	}
	const bool movementCompatibility = Water_Movement_Compatibility();
	// River strips share the frame's medium and fine maps, including their
	// clock and resolution. They never need the offshore swell cascade.
	const unsigned oceanCascades = river_fft ? WaterFftSpectrum::HeadedCascades : Water_Fft_Cascades(movementCompatibility);
	bool fft_water = PreparedWaterFft.token || ((fft_requested || river_fft) && Gpu->Prepare_Ocean(
		WaterFftSampling::PhaseTime(PixelShaderConstants[1][0]),
		WaterPerformanceSettings::Applied().requestedFftResolution, oceanCascades));
	if (fft_water && !river_fft && !(WaterCleanSpectrum::Enabled() && WaterCleanProfile::Get().nolong) && CoastalActive &&Gpu->Ocean_Ready_Cascades() != WaterFftSpectrum::AllCascades) {
		const auto generation = Gpu->Ocean_Generation();
		if (!Gpu->Prepare_Ocean(WaterFftSampling::PhaseTime(PixelShaderConstants[1][0]),
			WaterPerformanceSettings::Applied().requestedFftResolution) || Gpu->Ocean_Generation() != generation) {
			Refuse_Draw("water FFT broad field unavailable");
			return D3D_OK;
		}
	}
	// The water pixel program below is keyed on the ocean this draw actually prepared.
	if (fft_water) WaterPerformanceSettings::Applied().activeFftResolution=Gpu->Ocean_Configuration().resolution;
	const SdlProgram *fft_vertex = PreparedWaterFft.token ? PreparedWaterFft.vertex
		: fft_water ? &Programs->Water_Vertex_Program(vertex,river_fft || Gpu->Ocean_Array_Output(),!river_fft && CleanWaterMain,river_fft) : NULL;
	if (fft_vertex && fft_vertex->Shader == NULL) fft_water = false;
	const SdlProgram *vertex_program = vertex_engine != ENGINE_SHADER_NONE
		? &Programs->Engine_Vertex_Program(vertex_engine)
		: fft_water ? fft_vertex : &Programs->Vertex_Program(vertex,static_lighting);
    if (directTerrain) {
        if (vertex_engine != ENGINE_SHADER_NONE || pixel_engine != ENGINE_SHADER_NONE
            || static_lighting || fft_water || combiner.ShadowReceiving || combiner.SoftParticle
            || combiner.FireLook || combiner.DrawEffect || combiner.SmokeGlow || combiner.TeamGlow
            || combiner.PixelPipeline.TerrainRelight) return D3D_OK;
        vertex_program = SdlGpuDirectTerrain::Program(vertex);
        if (!vertex_program) return D3D_OK;
    }
	const bool clean_main = fft_water && CleanWaterMain && !SunActive && pixel_engine==ENGINE_SHADER_WATER_TRAPEZOID;
	const bool open_sea = WaterOpenSea && !SunActive && pixel_engine == ENGINE_SHADER_WATER_TRAPEZOID;
    const bool waterReflectionQuery = !SunActive &&
        (pixel_engine == ENGINE_SHADER_WATER_TRAPEZOID || pixel_engine == ENGINE_SHADER_WATER_RIVER)
        && PixelShaderConstants[ModernWaterMaterial::RegisterParameters][3] > 0.5f
        && PixelShaderConstants[ModernWaterMaterial::RegisterParameters][3] < 1.5f
        && HardwareRayTracing::Requested() && HardwareRayTracing::Available(this);
    const char *waterDebug = modernWaterProgram ? getenv("ZH_WATER_DEBUG") : nullptr;
    const bool aircraftDiagnostic = WaterAircraftRipple::IsDiagnostic(waterDebug);
    bool effectiveOpenSea = open_sea;
	bool aircraftRipples = modernWaterProgram
        && (WaterAircraftRipple::HasAnalyticEvents(&PixelShaderConstants[WaterAircraftRipple::Register],
                PixelShaderConstants[6][3],PixelShaderConstants[1][1]) || aircraftDiagnostic);
    const bool hasAircraftEvents = aircraftRipples;
	const SdlProgram *pixel_program = SunActive ? &Programs->Sun_Pixel_Program(combiner, pixel_engine) : pixel_engine != ENGINE_SHADER_NONE
		? &Programs->Engine_Pixel_Program(pixel_engine, combiner.PixelPipeline, open_sea, clean_main, waterReflectionQuery, aircraftRipples) : &Programs->Pixel_Program(combiner);
	if (open_sea && !pixel_program->Shader) {
        effectiveOpenSea = false;
		pixel_program = &Programs->Engine_Pixel_Program(pixel_engine, combiner.PixelPipeline,false,clean_main,false,aircraftRipples);
    }
    // Aircraft disturbances are optional. A refused permutation must leave the
    // water surface visible, with constants matching the selected idle layout.
    if (aircraftRipples && !pixel_program->Shader) {
        aircraftRipples = false;
        effectiveOpenSea = open_sea;
        pixel_program = &Programs->Engine_Pixel_Program(pixel_engine, combiner.PixelPipeline,
            open_sea, clean_main, waterReflectionQuery, false);
        if (open_sea && !pixel_program->Shader) {
            effectiveOpenSea = false;
            pixel_program = &Programs->Engine_Pixel_Program(pixel_engine, combiner.PixelPipeline,
                false, clean_main, false, false);
        }
    }
	// Relief is optional. Keep the underlying terrain relight and shadow receiver
	// if this device cannot run the extra sampled-image permutation.
	if (combiner.PixelPipeline.TerrainRelief && (!pixel_program->Shader ||
	    pixel_program->SamplerSlots > SdlRecordedDraw::MAXIMUM_SAMPLERS)) return Gpu_Draw(call, false);
	const SdlProgram *legacy_pixel_program=pixel_program;
    const auto retry_without_foam = [&]() {
        if (!classic_foam) return false;
        classic_foam = false; foam_fallback = true; foam_depth = nullptr; foam_sampler = nullptr;
        pixel_engine = foam_plain; combiner.ShadowReceiving = false;
        pixel_program = &Programs->Engine_Pixel_Program(pixel_engine, combiner.PixelPipeline);
        legacy_pixel_program = pixel_program;
        return pixel_program->Shader != nullptr;
    };
    if (!pixel_program->Shader || (foam_fault & 2)) retry_without_foam();
    const auto retry_without_model_look = [&]() {
        if ((!combiner.DrawEffect || SunActive) && !combiner.TeamGlow) return false;
        combiner.DrawEffect = DRAW_EFFECT_NONE; combiner.TeamGlow = false;
        model_colour = nullptr; model_sampler = nullptr;
        pixel_program = &Programs->Pixel_Program(combiner); legacy_pixel_program = pixel_program;
        return pixel_program->Shader != nullptr && vertex_program->Shader != nullptr;
    };
    if (!pixel_program->Shader || (model_fault & 4)) retry_without_model_look();
    const auto retry_without_sprites = [&]() {
        if (!combiner.SoftParticle && !combiner.FireLook) return false;
        combiner.SoftParticle = SOFT_PARTICLE_NONE; combiner.FireLook = FIRE_LOOK_NONE;
        vertex.SoftParticle = vertex.FireLook = false; sprite_depth = nullptr;
        vertex_program = &Programs->Vertex_Program(vertex, static_lighting);
        pixel_program = &Programs->Pixel_Program(combiner);
        legacy_pixel_program = pixel_program;
        return vertex_program->Shader && pixel_program->Shader;
    };
    if ((!vertex_program->Shader || !pixel_program->Shader || (sprite_fault & 11)) &&
        (combiner.SoftParticle || combiner.FireLook)) retry_without_sprites();
	const auto retry_without_sun = [&](const char *reason) {
		// Engine ground programs are shared with legacy; only generated receiving
		// introduces optional shader/pipeline variants. Restore the entire legacy tuple.
		if (!combiner.ShadowReceiving || pixel_engine != ENGINE_SHADER_NONE || (!vertex_program->Shader && !static_lighting)) return false;
		Fail_Sun_Receiver(reason);
		combiner.ShadowReceiving = false;
		if (static_lighting) {
			static_lighting = false;
			if (!Build_Vertex_Description(vertex, &refusal)) return false;
            vertex.SmokeGlow = combiner.SmokeGlow;
            vertex.SoftParticle = combiner.SoftParticle != SOFT_PARTICLE_NONE;
            vertex.FireLook = combiner.FireLook != FIRE_LOOK_NONE;
			vertex_program = &Programs->Vertex_Program(vertex);
			if (!vertex_program->Shader) return false;
		}
		pixel_program = &Programs->Pixel_Program(combiner);
		legacy_pixel_program = pixel_program;
		return pixel_program->Shader != NULL;
	};
	if (!pixel_program->Shader) retry_without_sun("pixel program refused");
	if (!vertex_program->Shader && static_lighting) retry_without_sun("static vertex program refused");
	const ShoreRegion *shore_region=NULL;
	SDL_GPUTexture *shore_reach=NULL;
	bool shore_overlay=false;
	if(!bump && !combiner.WaterOverlay && !SunActive && ShoreActive && ShoreHasTrack && pixel_engine==ENGINE_SHADER_NONE && vertex_engine==ENGINE_SHADER_NONE
		&& RenderStates[D3DRS_FILLMODE]==D3DFILL_SOLID && !RenderStates[D3DRS_ZWRITEENABLE] && RenderStates[D3DRS_ALPHABLENDENABLE]
		&& RenderStates[D3DRS_SRCBLEND]==D3DBLEND_SRCALPHA && RenderStates[D3DRS_DESTBLEND]==D3DBLEND_INVSRCALPHA
		&& !combiner.ShadowReceiving && !combiner.SoftParticle && !combiner.FireLook && !combiner.DrawEffect && !combiner.SmokeGlow
		&& combiner.StageCount<=2) {
		WaterShoreOverlay::View view;
		view.colour=reinterpret_cast<std::uintptr_t>(target.Colour);view.depth=reinterpret_cast<std::uintptr_t>(target.Depth);
		view.width=target.Width;view.height=target.Height;
		shore_reach=Gpu->Ready_Water_Depth(target,view.capture);
		SdlPixelConstants unused={};SdlWaterPixelConstants water;Build_Water_Constants(unused,water);
		memcpy(view.worldFromClip,water.WorldFromClip,sizeof(view.worldFromClip));
		memcpy(view.viewport,water.Viewport,sizeof(view.viewport));
		if(shore_reach) for(const ShoreRegion &region:ShoreRegions) {
			if(WaterShoreOverlay::SameView(view,region.view) && WaterShoreOverlay::Contains(region.patch,ShoreTrack)) {
				// Upload failures are optional-feature failures. Keep the original .wak draw intact.
				SDL_GPUTexture *height=Mirrors->Texture(region.height.get(),refusal);
				SDL_GPUTexture *optical=Mirrors->Texture(region.optical.get(),refusal);
				if(height && optical && height!=target.Colour && height!=target.Depth && optical!=target.Colour && optical!=target.Depth) {
					const SdlProgram &candidate=Programs->Shore_Pixel_Program(combiner);
					if(candidate.Shader) {pixel_program=&candidate;shore_region=&region;shore_overlay=true;}
				}
				break;
			}
		}
	}
	if (vertex_program->Shader == NULL || pixel_program->Shader == NULL) {
		Refuse_Draw(vertex_program->Shader == NULL ? "a vertex program refused" : "a pixel program refused");
		return D3D_OK;
	}
    if (pixel_program->SamplerSlots > SdlRecordedDraw::MAXIMUM_SAMPLERS && !retry_without_sprites() && !retry_without_model_look() && !retry_without_foam())
        retry_without_sun("receiver sampler count");
	const bool grassFlow = vertex_engine == ENGINE_SHADER_GRASS && vertex_program->SamplerSlots == 1;
	if (pixel_program->SamplerSlots > SdlRecordedDraw::MAXIMUM_SAMPLERS
		|| vertex_program->SamplerSlots > (fft_water ? (WaterCleanSpectrum::Enabled()?7u:5u) : grassFlow ? 1u : 0u)) {
		Refuse_Draw("more sampler slots than a draw binds");
		return D3D_OK;
	}
	const bool modern_water_pixel=pixel_engine==ENGINE_SHADER_WATER_TRAPEZOID || pixel_engine==ENGINE_SHADER_WATER_RIVER;
    if(!Sdl_Draw_Uniform_Buffers_Supported(fft_water,modern_water_pixel,
        vertex_program->UniformBuffers,pixel_program->UniformBuffers,aircraftRipples) && !retry_without_sprites() && !retry_without_model_look() && !retry_without_foam())
        retry_without_sun("receiver uniform layout");
	if(pixel_program->Shader == NULL || !Sdl_Draw_Uniform_Buffers_Supported(fft_water,modern_water_pixel,
		vertex_program->UniformBuffers,pixel_program->UniformBuffers,aircraftRipples)) {
		Refuse_Draw("uniform blocks without an explicit draw binding");
		return D3D_OK;
	}
	// The native sun target has its own depth format and no color attachment.
	const RenderUInt32 *states = RenderStates;
	RenderUInt32 without_depth[RENDER_STATE_COUNT];
	if (DepthStencil == NULL && !SunActive) {
		memcpy(without_depth, RenderStates, sizeof(without_depth));
		without_depth[D3DRS_ZENABLE] = D3DZB_FALSE;
		without_depth[D3DRS_ZWRITEENABLE] = 0;
		without_depth[D3DRS_STENCILENABLE] = 0;
		states = without_depth;
	}
	RenderUInt32 caster_states[RENDER_STATE_COUNT];
	if (SunActive) {
		memcpy(caster_states, states, sizeof(caster_states));
		caster_states[D3DRS_ZENABLE] = D3DZB_TRUE;
		caster_states[D3DRS_ZWRITEENABLE] = 1;
		caster_states[D3DRS_STENCILENABLE] = 0;
		states = caster_states;
	}
	// The modern flat-water shader already refracts and attenuates the scene. The legacy
	// destination-alpha mask would blend the unattenuated riverbed into it a second time.
	RenderUInt32 water_states[RENDER_STATE_COUNT];
	if (pixel_engine == ENGINE_SHADER_WATER_TRAPEZOID && states[D3DRS_SRCBLEND] == D3DBLEND_DESTALPHA
		&& states[D3DRS_DESTBLEND] == D3DBLEND_INVDESTALPHA) {
		memcpy(water_states, states, sizeof(water_states));
		water_states[D3DRS_SRCBLEND] = D3DBLEND_SRCALPHA;
		water_states[D3DRS_DESTBLEND] = D3DBLEND_INVSRCALPHA;
		states = water_states;
	}
    RenderUInt32 foam_plain_states[RENDER_STATE_COUNT];
    const auto restore_plain_foam_blend = [&]() {
        // The CPU foam branch replaced the shoreline's destination-alpha feather
        // with depth-derived source alpha. A late optional refusal restores EA's pair.
        if (foam_fallback && (RenderStates[D3DRS_TEXTUREFACTOR] >> 24) != 0 &&
            RenderStates[D3DRS_SRCBLEND] == D3DBLEND_SRCALPHA && RenderStates[D3DRS_DESTBLEND] == D3DBLEND_INVSRCALPHA) {
            std::memcpy(foam_plain_states, states, sizeof(foam_plain_states));
            foam_plain_states[D3DRS_SRCBLEND] = D3DBLEND_DESTALPHA;
            foam_plain_states[D3DRS_DESTBLEND] = D3DBLEND_INVDESTALPHA;
            states = foam_plain_states;
        }
    };
    restore_plain_foam_blend();
	const float additive_gain = Post_Additive_Gain(target);
	const bool additive_glow = GlowDraw && additive_gain != 1.0f && !(FVF & D3DFVF_XYZRHW) &&
		states[D3DRS_ALPHABLENDENABLE] && states[D3DRS_SRCBLEND] == D3DBLEND_ONE &&
		states[D3DRS_DESTBLEND] == D3DBLEND_ONE && states[D3DRS_BLENDOP] == D3DBLENDOP_ADD;
	RenderUInt32 glow_states[RENDER_STATE_COUNT];
	if (additive_glow) {
		memcpy(glow_states, states, sizeof(glow_states));
		glow_states[D3DRS_SRCBLEND] = D3DBLEND_BLENDFACTOR;
		states = glow_states;
	}
	SdlPipelineKey key;
	const auto build_key = [&]() {
		return Sdl_Pipeline_Key(states, call.Type, vertex_program->Shader, pixel_program->Shader, layout,
			SdlGpuFrame::Target_Colour_Format(target), Gpu->Target_Depth_Format(target), key, refusal);
	};
	if (!build_key()) {
		Refuse_Draw("the pipeline: " + refusal);
		return D3D_OK;
	}
	phases.Mark("target+programs");
	SdlRecordedDraw draw;
	memset(&draw, 0, sizeof(draw));
    SDL_GPUGraphicsPipeline *waterPipeline = nullptr;
    const bool baseRipples = WaterBaselineRipples || hasAircraftEvents;
    if (modernWaterProgram && Pipelines->Supports_Background_Compilation() && !aircraftDiagnostic &&
        (effectiveOpenSea || aircraftRipples != baseRipples)) {
        waterPipeline = Pipelines->Ready(key);
        if (!waterPipeline) {
            // The full shoreline shader evaluates open water too. Its aircraft-capable
            // layout produces idle water with an empty packet, including the same ray filter.
            const auto &base = Programs->Engine_Pixel_Program(pixel_engine, combiner.PixelPipeline,
                false, clean_main, pixel_program->WaterRayFilter, baseRipples);
            if (base.Shader && base.Shader != key.PixelShader && base.WaterRayFilter == pixel_program->WaterRayFilter) {
                auto baseKey = key;
                baseKey.PixelShader = base.Shader;
                auto *basePipeline = Pipelines->Ready(baseKey);
                if (basePipeline && Pipelines->Queue(key)) {
                    key = baseKey;
                    pixel_program = legacy_pixel_program = &base;
                    effectiveOpenSea = false;
                    aircraftRipples = baseRipples;
                    waterPipeline = basePipeline;
                }
            }
        }
    }
    draw.Pipeline = ((sprite_fault & 4) && (combiner.SoftParticle || combiner.FireLook)) ||
        ((model_fault & 8) && (combiner.DrawEffect || combiner.TeamGlow)) ||
        ((foam_fault & 4) && classic_foam) ? nullptr :
        (directTerrain ? SdlGpuDirectTerrain::PipelineFor(key) : waterPipeline ? waterPipeline :
            Pipelines->Pipeline(key,combiner.ShadowReceiving && pixel_engine == ENGINE_SHADER_NONE));
	if (!draw.Pipeline && combiner.PixelPipeline.TerrainRelief) return Gpu_Draw(call, false);
    if (!draw.Pipeline && pixel_program->WaterRayFilter) {
        pixel_program = &Programs->Engine_Pixel_Program(pixel_engine, combiner.PixelPipeline, open_sea, clean_main, false, aircraftRipples);
        if (open_sea && !pixel_program->Shader) {
            effectiveOpenSea = false;
            pixel_program = &Programs->Engine_Pixel_Program(pixel_engine, combiner.PixelPipeline, false, clean_main, false, aircraftRipples);
        } else effectiveOpenSea = open_sea;
        legacy_pixel_program = pixel_program;
        if (pixel_program->Shader && build_key())
            draw.Pipeline = Pipelines->Pipeline(key);
    }
    if (!draw.Pipeline && aircraftRipples) {
        aircraftRipples = false;
        pixel_program = &Programs->Engine_Pixel_Program(pixel_engine, combiner.PixelPipeline,
            effectiveOpenSea, clean_main, false, false);
        if (effectiveOpenSea && !pixel_program->Shader) {
            effectiveOpenSea = false;
            pixel_program = &Programs->Engine_Pixel_Program(pixel_engine, combiner.PixelPipeline,
                false, clean_main, false, false);
        }
        legacy_pixel_program = pixel_program;
        if (pixel_program->Shader && build_key())
            draw.Pipeline = Pipelines->Pipeline(key);
    }
    if (!draw.Pipeline && retry_without_sprites()) {
        if (build_key())
            draw.Pipeline = Pipelines->Pipeline(key);
    }
    if (!draw.Pipeline && retry_without_foam()) {
        restore_plain_foam_blend();
        if (build_key())
            draw.Pipeline = Pipelines->Pipeline(key);
    }
    if (!draw.Pipeline && retry_without_model_look()) {
        if (build_key())
            draw.Pipeline = Pipelines->Pipeline(key);
    }
	if (!draw.Pipeline && retry_without_sun("pipeline refused")) {
		if (build_key())
			draw.Pipeline = Pipelines->Pipeline(key);
	}
	if(!draw.Pipeline && shore_overlay) {
		shore_overlay=false;pixel_program=legacy_pixel_program;
		if (build_key()) draw.Pipeline = Pipelines->Pipeline(key);
	}
	phases.Mark("pipeline");
	if (draw.Pipeline == NULL) {
		Refuse_Draw("the GPU refused a pipeline");
		return D3D_OK;
	}

	// The vertex and index sources.
	const bool user = call.UserVertices != NULL;
	const unsigned int stride = user ? call.UserStride : StreamStrides[0];
	PosixVertexBuffer9 *vertex_buffer = user ? NULL : static_cast<PosixVertexBuffer9 *>(Streams[0]);
	PosixIndexBuffer9 *index_buffer = call.Indexed ? static_cast<PosixIndexBuffer9 *>(Indices) : NULL;
	if ((!user && vertex_buffer == NULL) || (call.Indexed && index_buffer == NULL)) {
		if (SunActive) SunFailed = true;
		return D3DERR_INVALIDCALL;
	}
	if (stride != layout.Stride) {
		Refuse_Draw("a stream stride that is not the FVF's");
		return D3D_OK;
	}
	const bool fan = call.Type == D3DPT_TRIANGLEFAN;
	const bool stage_vertices = user || is_dynamic(vertex_buffer);
	const bool stage_indices = call.Indexed && (fan || is_dynamic(index_buffer));
	const unsigned int index_size = (call.Indexed && index_buffer->format() == D3DFMT_INDEX32) ? 4 : 2;
	const bool water_draw = pixel_engine == ENGINE_SHADER_WATER_TRAPEZOID || pixel_engine == ENGINE_SHADER_WATER_RIVER;
	const auto &water_settings=WaterPerformanceSettings::Applied();
	const bool ssr_colour=water_settings.sceneReflections && PixelShaderConstants[95][3]>.5f && PixelShaderConstants[95][3]<1.5f;
	const bool water_colour=WaterPerformanceSettings::SceneColourRequired(water_settings.refraction,ssr_colour);
	if(water_draw) Gpu->Prepare_Water_Snapshot(target,water_colour,true);
	SDL_GPUTexture *water_background = water_draw && water_colour ? Gpu->Water_Background(target) : NULL;
	SDL_GPUTexture *water_depth = water_draw ? Gpu->Water_Depth(target) : NULL;
    const bool waterRayLayout = water_draw && pixel_program->WaterRayFilter;
    uint32_t waterRayAddresses[4]={};
    uint64_t waterRayView=0;
    if(waterRayLayout && ssr_colour && water_background && water_depth && !SunActive) {
        // This optional first-use Flush is before ANY staging/constants for this
        // draw. The existing frozen depth resolve and every older AS reader must
        // be submitted before the native fixed slab/AS pair is overwritten.
        SdlMainViewSnapshot main;
        if(Read_Main_View(main,false,SdlSceneCapturePhase::OpaqueScene) && main.Frame==Gpu &&
            main.Target.Colour==target.Colour && main.Target.Depth==target.Depth &&
            main.Target.Width==target.Width && main.Target.Height==target.Height) {
            SdlPixelConstants unused={};
            SdlWaterPixelConstants view;
            Build_Water_Constants(unused,view);
            waterRayView=main.ViewKey;
            SdlPrepareWaterRayFilter(*Gpu,target,water_depth,waterRayView,view,waterRayAddresses);
        }
    }
	bool water_history = water_draw && Water_Foam_History_Available();
	bool coastal_view=water_draw && fft_water && CoastalActive && water_depth
		&& PixelShaderConstants[1][1]<.5f && PixelShaderConstants[6][3]>.5f
		&& Gpu->Prepare_Coastal_Surf_From_Ocean(CoastalRevision,PixelShaderConstants[1][0])
		&& Gpu->Prepare_Coastal_Surf_View(CoastalRevision);
	SDL_GPUTexture *coastal_texture=coastal_view?Gpu->Coastal_Surf_View(CoastalRevision,CoastalLevel):NULL;
	SDL_GPUSampler *coastal_sampler=coastal_view?Gpu->Coastal_Surf_View_Sampler(CoastalRevision,CoastalLevel):NULL;
	coastal_view=coastal_view && coastal_texture && coastal_sampler
		&& coastal_texture!=target.Colour && coastal_texture!=target.Depth;
	draw.VertexSamplerCount = vertex_program->SamplerSlots;
	for (unsigned int slot = 0; !grassFlow && slot < draw.VertexSamplerCount && slot < 3; ++slot) {
		draw.VertexTextures[slot] = river_fft ? Gpu->Ocean_Array() : Gpu->Ocean_Map(slot * 2);
		draw.VertexSamplers[slot] = Gpu->Ocean_Sampler();
	}

    // Vertex reflection is independent of the selected pixel diagnostic. Its
    // displacement shader may still consume both fields when the PS uses neither.
    if(WaterCleanSpectrum::Enabled())for(unsigned index=0;index<2;++index)if(draw.VertexSamplerCount>5+index) {
        const bool cached=fft_water && CleanWaterActive;
        draw.VertexTextures[5+index]=cached?Gpu->Clean_Water_Texture(index):Mirrors->White();
        draw.VertexSamplers[5+index]=cached?Gpu->Clean_Water_Sampler(index):Samplers->Sampler(SamplerStates[0]);
        if(!draw.VertexTextures[5+index] || !draw.VertexSamplers[5+index])return D3D_OK;
    }

	bool water_heading = false;
	// The GPU copies.  Bringing one up to date can flush the batch, which leaves the ones already asked
	// for marked as used by the batch before: so ask again until a round flushes nothing.
	for (int round = 0; round < 3; ++round) {
		const uint64_t batch = Gpu->Batch();
		++phases.Rounds;
		water_heading = false;
		SDL_GPUTexture *heading_texture = NULL;
		draw.SamplerCount = pixel_program->SamplerSlots;
		for (unsigned int slot = 0; slot < pixel_program->SamplerSlots; ++slot) {
			const int texture_stage = pixel_program->SlotTexture[slot];
			const int sampler_stage = pixel_program->SlotSampler[slot];
			if (combiner.PixelPipeline.TerrainRelight && texture_stage == 4) {
				draw.Textures[slot] = Mirrors->Texture(TerrainHeights,refusal);
				draw.Samplers[slot] = Samplers->Sampler(SamplerStates[0]); // Load ignores the sampler
				if (!draw.Textures[slot] || !draw.Samplers[slot]) {
					Refuse_Draw("terrain heights binding: "+refusal); return D3D_OK;
				}
				continue;
			}
			if (water_draw && texture_stage == 1 && PixelShaderConstants[95][3] > 1.5f
				&& Gpu->Water_Path_Texture()) {
				draw.Textures[slot] = Gpu->Water_Path_Texture();
				draw.Samplers[slot] = Gpu->Water_Path_Sampler();
				continue;
			}
            if (classic_foam && texture_stage == 7) {
                draw.Textures[slot] = foam_depth; draw.Samplers[slot] = foam_sampler; continue;
            }
            if (classic_foam && texture_stage == 4) {
                draw.Textures[slot] = foam_white; draw.Samplers[slot] = foam_sampler; continue;
            }
            if (combiner.DrawEffect && combiner.DrawEffect != DRAW_EFFECT_CLOAK_SHADOW && texture_stage == 8) {
                draw.Textures[slot] = model_colour; draw.Samplers[slot] = model_sampler;
                continue;
            }
            if (combiner.SoftParticle && texture_stage == 7) {
                draw.Textures[slot] = sprite_depth;
                draw.Samplers[slot] = sprite_sampler; // preflighted before shader selection; Load ignores it
                continue;
            }
			// The shared terrain programs declare t5 even with receiving disabled. Never
			// alias a material texture or the active depth attachment into that slot.
			if ((water_draw && texture_stage == 9) || (!water_draw && texture_stage == 5 && (combiner.ShadowReceiving || EngineShader_Uses_Extended_Pixel_Constants(static_cast<EngineShaderProgram>(pixel_engine))))) {
				draw.Textures[slot] = combiner.ShadowReceiving ? Sun_Texture() : Mirrors->White();
				draw.Samplers[slot] = combiner.ShadowReceiving ? Sun_Sampler() : Samplers->Sampler(SamplerStates[0]);
				if (!draw.Textures[slot] || !draw.Samplers[slot]) {
					if (combiner.ShadowReceiving) {
						Fail_Sun_Receiver("depth texture or sampler unavailable");
						return Gpu_Draw(call, allowTerrainRelief); // bounded retry: the latch disables all further receiving
					}
					Refuse_Draw("sun receiver binding"); return D3D_OK;
				}
				continue;
			}
			if ((water_draw && texture_stage == 10) || (!water_draw && texture_stage == 6 && (combiner.ShadowReceiving || EngineShader_Uses_Extended_Pixel_Constants(static_cast<EngineShaderProgram>(pixel_engine))))) {
				const bool smoke = combiner.ShadowReceiving && Gpu->Sun_Smoke_Texture();
				draw.Textures[slot] = smoke ? Gpu->Sun_Smoke_Texture() : Mirrors->White();
				draw.Samplers[slot] = smoke ? Gpu->Sun_Smoke_Sampler() : Samplers->Sampler(SamplerStates[0]);
				if (!draw.Textures[slot] || !draw.Samplers[slot]) { Refuse_Draw("smoke receiver binding"); return D3D_OK; }
				continue;
			}
			if (combiner.PixelPipeline.TerrainRelief && texture_stage >= 5 && texture_stage <= 10) {
				// SDL binds the entire range up to t10. The branches above supply any
				// live scene inputs. Unused slots get a dummy independent of material state.
				draw.Textures[slot] = texture_stage == 10 ? Mirrors->Texture(TerrainReliefMap, refusal) : Mirrors->White();
				draw.Samplers[slot] = Samplers->Sampler(SamplerStates[0]); // relief shares the colour atlas' filtering
				if (!draw.Textures[slot] || !draw.Samplers[slot]) return Gpu_Draw(call, false);
				continue;
			}
			if (water_draw && texture_stage==15) {
				draw.Textures[slot]=coastal_view?coastal_texture:Mirrors->White();
				draw.Samplers[slot]=coastal_view?coastal_sampler:Samplers->Sampler(SamplerStates[0]);
				if(!draw.Textures[slot] || !draw.Samplers[slot])return D3D_OK;
				continue;
			}
			if (water_draw && texture_stage == 8) {
				draw.Textures[slot] = fft_water ? Gpu->Ocean_Array() : Mirrors->White(true);
				draw.Samplers[slot] = fft_water ? Gpu->Ocean_Sampler() : Samplers->Sampler(SamplerStates[0]);
				if (!draw.Textures[slot] || !draw.Samplers[slot]) return D3D_OK;
				continue;
			}
			if ((water_draw || (shore_region && pixel_program != legacy_pixel_program)) && texture_stage == 11) {
				// t11 is free after the six ocean maps moved into the t8 array. A missing
				// optional heading must disable both stages, including failed mirror uploads.
				IDirect3DBaseTexture9 *heading = shore_region ? shore_region->heading.get()
				: fft_water && draw.VertexSamplerCount > 4 ? Textures[11] : NULL;
				heading_texture = heading ? Mirrors->Texture(heading, refusal) : NULL;
				if (heading_texture == target.Colour || heading_texture == target.Depth)
					heading_texture = NULL;
				water_heading = fft_water && heading_texture;
				draw.Textures[slot] = heading_texture ? heading_texture : Mirrors->White();
				RenderUInt32 heading_sampler[SAMPLER_STATE_COUNT];
				memcpy(heading_sampler, SamplerStates[4], sizeof(heading_sampler));
				heading_sampler[D3DSAMP_ADDRESSU] = heading_sampler[D3DSAMP_ADDRESSV] = D3DTADDRESS_CLAMP;
				heading_sampler[D3DSAMP_MINFILTER] = heading_sampler[D3DSAMP_MAGFILTER] =
					(shore_region ? shore_region->movementCompatibility : movementCompatibility)
					? D3DTEXF_LINEAR : D3DTEXF_POINT;
				heading_sampler[D3DSAMP_MIPFILTER] = D3DTEXF_NONE;
				draw.Samplers[slot] = Samplers->Sampler(heading_sampler);
				if (!draw.Textures[slot] || !draw.Samplers[slot])
					return D3D_OK;
				if (draw.VertexSamplerCount > 4) {
					draw.VertexTextures[4] = draw.Textures[slot];
					draw.VertexSamplers[4] = draw.Samplers[slot];
				}
				continue;
			}
			if (water_draw && texture_stage >= 12 && texture_stage < 14) {
				// Unused slots below the foam/coastal bindings still belong to SDL's contiguous
				// sampler range. Never mirror stale engine resources into these holes.
                const unsigned index=unsigned(texture_stage-12);
                const bool cached=WaterCleanSpectrum::Enabled() && fft_water && CleanWaterActive;
                draw.Textures[slot]=cached?Gpu->Clean_Water_Texture(index):Mirrors->White();
                draw.Samplers[slot]=cached?Gpu->Clean_Water_Sampler(index):Samplers->Sampler(SamplerStates[0]);
                if(draw.VertexSamplerCount>5+index) {
                    draw.VertexTextures[5+index]=draw.Textures[slot];
                    draw.VertexSamplers[5+index]=draw.Samplers[slot];
                }
                if(!draw.Textures[slot] || !draw.Samplers[slot])return D3D_OK;
                continue;
            }
            if (texture_stage < 0 || texture_stage >= SAMPLER_COUNT || sampler_stage < 0 || sampler_stage >= SAMPLER_COUNT) {
				Refuse_Draw("a program slot past the device's stages");
				return D3D_OK;
			}
			IDirect3DBaseTexture9 *texture = water_draw && texture_stage == 14 && !water_history ? NULL : Textures[texture_stage];
			if (combiner.WaterOverlay && texture_stage == 3) texture = overlay_shroud;
			if(shore_region && pixel_program!=legacy_pixel_program && texture_stage==2) texture=shore_region->height.get();
			if(shore_region && pixel_program!=legacy_pixel_program && texture_stage==4) texture=shore_region->optical.get();
			double since = phases.Now();
			draw.Textures[slot] = shore_region && pixel_program!=legacy_pixel_program && texture_stage==6
				? (shore_reach ? shore_reach : Mirrors->White())
				: water_draw && texture_stage == 5
				? (water_background ? water_background : Mirrors->White())
				: water_draw && texture_stage == 6
				? (water_depth ? water_depth : Mirrors->White())
				: (texture != NULL ? Mirrors->Texture(texture, refusal, (bump & (1u << texture_stage)) != 0) : Mirrors->White());
			if (texture) Post_Texture(texture, draw.Textures[slot]);
			phases.Part(0, since);
			if (water_draw && texture_stage == 14 && (draw.Textures[slot] == NULL
				|| draw.Textures[slot] == target.Colour || draw.Textures[slot] == target.Depth)) {
				// Failure of an optional history upload must retain the working water fallback.
				water_history = false;
				draw.Textures[slot] = Mirrors->White();
			}
			if(shore_region && pixel_program!=legacy_pixel_program && (texture_stage==2||texture_stage==4||texture_stage==6)
				&& (!draw.Textures[slot]||draw.Textures[slot]==target.Colour||draw.Textures[slot]==target.Depth)) {
				shore_overlay=false;draw.Textures[slot]=Mirrors->White();
			}
			if (draw.Textures[slot] != NULL && (draw.Textures[slot] == target.Colour || draw.Textures[slot] == target.Depth)) {
				// Metadata only, at the rejected draw; the refusal remains in force.
				// Four events/process maximum. Never use this evidence run for performance comparisons.
				const char *aliasTrace=getenv("ZH_GPU_TARGET_ALIAS_TRACE");
				static unsigned aliasTraceCount=0;
				if(aliasTrace && strcmp(aliasTrace,"1")==0 && aliasTraceCount<4) {
					++aliasTraceCount;
					D3DSURFACE_DESC td={},rt={},ds={};
					if(texture && texture->GetType()==D3DRTYPE_TEXTURE)
						static_cast<IDirect3DTexture9*>(texture)->GetLevelDesc(0,&td);
					if(RenderTargets[0]) RenderTargets[0]->GetDesc(&rt);
					if(DepthStencil) DepthStencil->GetDesc(&ds);
					IDirect3DTexture9 *targetContainer=NULL;
					if(RenderTargets[0]) RenderTargets[0]->GetContainer(IID_IDirect3DTexture9,(void**)&targetContainer);
					fprintf(stderr,"target-alias: event=%u present=%u recorded=%u batch=%llu round=%d role=%s slot=%u texture_stage=%d sampler_stage=%d fvf=0x%x primitive_type=%u primitives=%u indexed=%d user_vertices=%d stride=%u\n",
						aliasTraceCount,PresentCount,DrawsRecorded,(unsigned long long)Gpu->Batch(),round,
						water_draw?"water":(shore_overlay?"shore-overlay":"ordinary"),slot,texture_stage,sampler_stage,
						(unsigned)FVF,(unsigned)call.Type,call.PrimitiveCount,(int)call.Indexed,(int)user,stride);
					fprintf(stderr,"target-alias-program: vs=%.*s ps=%.*s vertex_engine=%d pixel_engine=%d fft=%d shore=%d\n",
						256,vertex_program->Key.c_str(),256,pixel_program->Key.c_str(),vertex_engine,pixel_engine,(int)fft_water,(int)shore_overlay);
					fprintf(stderr,"target-alias-gpu: sample=%p colour=%p depth=%p aliases_colour=%d aliases_depth=%d target_size=%ux%u background=%p water_depth=%p shore_reach=%p\n",
						(void*)draw.Textures[slot],(void*)target.Colour,(void*)target.Depth,
						(int)(draw.Textures[slot]==target.Colour),(int)(draw.Textures[slot]==target.Depth),target.Width,target.Height,
						(void*)water_background,(void*)water_depth,(void*)shore_reach);
					fprintf(stderr,"target-alias-d3d: texture=%p target=%p target_container=%p container_is_texture=%d backbuffer=%d depth_surface=%p texture_desc=%ux%u/%u/0x%x target_desc=%ux%u/%u/0x%x depth_desc=%ux%u/%u/0x%x\n",
						(void*)texture,(void*)RenderTargets[0],(void*)targetContainer,(int)(targetContainer && targetContainer==texture),
						(int)(RenderTargets[0]==BackBuffer),(void*)DepthStencil,
						td.Width,td.Height,(unsigned)td.Format,(unsigned)td.Usage,rt.Width,rt.Height,(unsigned)rt.Format,(unsigned)rt.Usage,
						ds.Width,ds.Height,(unsigned)ds.Format,(unsigned)ds.Usage);
					if(targetContainer) targetContainer->Release();
					const RenderUInt32 noStage[TEXTURE_STAGE_STATE_COUNT]={};
					const RenderUInt32 *ts=texture_stage<TEXTURE_STAGE_COUNT ? TextureStageStates[texture_stage] : noStage;
					fprintf(stderr,"target-alias-state: colour_op=%u args=%u,%u,%u alpha_op=%u args=%u,%u,%u z=%u/%u blend=%u/%u/%u colour_write=0x%x shadow=%d soft_particle=%d draw_effect=%d smoke_glow=%d\n",
						(unsigned)ts[D3DTSS_COLOROP],(unsigned)ts[D3DTSS_COLORARG0],(unsigned)ts[D3DTSS_COLORARG1],(unsigned)ts[D3DTSS_COLORARG2],
						(unsigned)ts[D3DTSS_ALPHAOP],(unsigned)ts[D3DTSS_ALPHAARG0],(unsigned)ts[D3DTSS_ALPHAARG1],(unsigned)ts[D3DTSS_ALPHAARG2],
						(unsigned)states[D3DRS_ZENABLE],(unsigned)states[D3DRS_ZWRITEENABLE],(unsigned)states[D3DRS_ALPHABLENDENABLE],
						(unsigned)states[D3DRS_SRCBLEND],(unsigned)states[D3DRS_DESTBLEND],(unsigned)states[D3DRS_COLORWRITEENABLE],
						(int)combiner.ShadowReceiving,(int)combiner.SoftParticle,(int)combiner.DrawEffect,(int)combiner.SmokeGlow);
					SdlGpuBackend::TraceTargetAlias(aliasTraceCount);
				}
				// Undefined in D3D9, and an error on SDL3 GPU: the pass would read what it writes.
				Refuse_Draw("sampling the render target it draws into");
				return D3D_OK;
			}
			if (draw.Textures[slot] == NULL) {
				Refuse_Draw("the texture: " + refusal);
				return D3D_OK;
			}
			since = phases.Now();
			RenderUInt32 water_sampler[SAMPLER_STATE_COUNT];
			const RenderUInt32 *sampler_states = SamplerStates[sampler_stage];
			if ((combiner.WaterOverlay && texture_stage == 3)
				|| (water_draw && (texture_stage == 2 || texture_stage == 4 || texture_stage == 5 || texture_stage == 6 || texture_stage == 7 || texture_stage == 14))
				|| (shore_region && pixel_program!=legacy_pixel_program && (texture_stage==2||texture_stage==4||texture_stage==6))) {
				memcpy(water_sampler, sampler_states, sizeof(water_sampler));
				sampler_states = water_sampler;
				water_sampler[D3DSAMP_ADDRESSU] = water_sampler[D3DSAMP_ADDRESSV]
					= texture_stage == 7 ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP;
				water_sampler[D3DSAMP_MINFILTER] = water_sampler[D3DSAMP_MAGFILTER]
					= texture_stage == 6 ? D3DTEXF_POINT : D3DTEXF_LINEAR;
				water_sampler[D3DSAMP_MIPFILTER] = texture_stage == 7 ? D3DTEXF_LINEAR : D3DTEXF_NONE;
			}
			draw.Samplers[slot] = Samplers->Sampler(sampler_states);
			phases.Part(1, since);
			if (draw.Samplers[slot] == NULL) {
				Refuse_Draw("the sampler: " + Samplers->Refusal());
				return D3D_OK;
			}
		}
		if (draw.VertexSamplerCount > 3 || grassFlow) {
			// Stage 2 holds the dam current for grass or terrain for the water cage. Resolve it
			// inside this retry loop: updating a mirror can flush the current batch.
			const unsigned slot=grassFlow ? 0 : 3;
			const double texture_since=phases.Now();
			draw.VertexTextures[slot]=Textures[2] ? Mirrors->Texture(Textures[2],refusal) : Mirrors->White();
			phases.Part(0,texture_since);
			if (!draw.VertexTextures[slot]) { Refuse_Draw("the vertex terrain texture: "+refusal);return D3D_OK; }
			if (draw.VertexTextures[slot]==target.Colour || draw.VertexTextures[slot]==target.Depth) {
				Refuse_Draw("sampling the render target as vertex terrain");return D3D_OK;
			}
			RenderUInt32 terrain_sampler[SAMPLER_STATE_COUNT];
			memcpy(terrain_sampler,SamplerStates[2],sizeof(terrain_sampler));
			terrain_sampler[D3DSAMP_ADDRESSU]=terrain_sampler[D3DSAMP_ADDRESSV]=D3DTADDRESS_CLAMP;
			terrain_sampler[D3DSAMP_MINFILTER]=terrain_sampler[D3DSAMP_MAGFILTER]=D3DTEXF_LINEAR;
			terrain_sampler[D3DSAMP_MIPFILTER]=D3DTEXF_NONE;
			const double sampler_since=phases.Now();
			draw.VertexSamplers[slot]=Samplers->Sampler(terrain_sampler);
			phases.Part(1,sampler_since);
			if (!draw.VertexSamplers[slot]) { Refuse_Draw("the vertex terrain sampler: "+Samplers->Refusal());return D3D_OK; }
		}
		const double buffers_since = phases.Now();
		if (!directTerrain && !stage_vertices) {
			draw.VertexBuffer = Mirrors->Buffer(vertex_buffer, vertex_buffer->storage(), refusal);
		}
		if (!directTerrain && call.Indexed && !stage_indices) {
			draw.IndexBuffer = Mirrors->Buffer(index_buffer, index_buffer->storage(), refusal);
		}
		phases.Part(2, buffers_since);
		if (!directTerrain && ((!stage_vertices && draw.VertexBuffer == NULL) || (call.Indexed && !stage_indices && draw.IndexBuffer == NULL))) {
			Refuse_Draw("the buffer: " + refusal);
			return D3D_OK;
		}
		// Heading admission depends on the uploaded resource, not the legacy pointer.
		// Completing the broad field flushes prior readers/uploads. Keep it inside
		// this retry loop so every mirror is resolved again if that changes the batch.
		if (fft_water && !river_fft && !(WaterCleanSpectrum::Enabled() && WaterCleanProfile::Get().nolong) && (!water_heading || movementCompatibility)
			&& Gpu->Ocean_Ready_Cascades() != WaterFftSpectrum::AllCascades) {
			const auto generation = Gpu->Ocean_Generation();
			if (!Gpu->Prepare_Ocean(WaterFftSampling::PhaseTime(PixelShaderConstants[1][0]),
				WaterPerformanceSettings::Applied().requestedFftResolution) || Gpu->Ocean_Generation() != generation) {
				Refuse_Draw("water FFT broad field unavailable");
				return D3D_OK;
			}
		}
		if (Gpu->Batch() == batch) {
			break;
		}
	}

	phases.Mark("copies");
    // Preparation is opt-in ONLY for a precollected source run. Ordinary and
    // singleton/fallback draws keep the exact normal shader/packet path.
    bool orderedInstanced = false;
    std::unique_ptr<RigidOrderedRanges::Plan> orderedPlan;
    unsigned orderedStage = 0;
    uint64_t orderedBatch = 0, orderedGeneration = 0;
    const unsigned orderedPass = call.OrderedShared ? call.OrderedShared->Pass : 0;
    if (call.OrderedCount > 1) {
        orderedPlan.reset(new (std::nothrow) RigidOrderedRanges::Plan);
        if (!orderedPlan) return D3D_OK;
        static const bool diagnostic = std::getenv("ZH_GPU_TRACE") || std::getenv("ZH_GPU_CAPTURE");
        if (diagnostic || directTerrain || !RigidOrderedRanges::Enabled()
            || !call.OrderedShared || !orderedPass
            || target.Colour != call.OrderedShared->Colour || target.Depth != call.OrderedShared->Depth
            || target.Width != call.OrderedShared->Width || target.Height != call.OrderedShared->Height
            || vertex_engine != ENGINE_SHADER_NONE || pixel_engine != ENGINE_SHADER_NONE
            || water_draw || shore_overlay || combiner.WaterOverlay || combiner.DrawEffect || combiner.TeamGlow
            || combiner.SmokeGlow || combiner.SoftParticle || combiner.FireLook
            || SunActive || GlowDraw || EmissiveDraw || stage_vertices || stage_indices
            || !call.Indexed || call.Type != D3DPT_TRIANGLELIST
            || !draw.VertexBuffer || !draw.IndexBuffer || stride != layout.Stride
            || vertex_program->SamplerSlots || vertex_program->UniformBuffers != 1
            || !Validate_Ordered_Rigid(*call.OrderedShared, call.OrderedRanges[0])
            || !RigidOrderedRanges::MakePlan(call.OrderedRanges, call.OrderedWorlds,
                call.OrderedCount, *orderedPlan)) {
            return D3D_OK;
        }
        if (RigidOrderedRanges::Fault("shader") || RigidOrderedRanges::Fault("pipeline")
            || !Pipelines->Rigid_Input_Supported(layout.AttributeCount)) {
            return D3D_OK;
        }
        const auto &instanced = Programs->Ordered_Rigid_Vertex_Program(vertex);
        if (!instanced.Shader || instanced.SamplerSlots || instanced.UniformBuffers != 1) {
            return D3D_OK;
        }
        SdlPipelineKey instanceKey = key;
        instanceKey.VertexShader = instanced.Shader;
        instanceKey.ShadowCasterStride = RigidOrderedShader::PipelineFlag | layout.Stride;
        auto *pipeline = Pipelines->Pipeline(instanceKey);
        if (!pipeline) {
            return D3D_OK;
        }
        draw.Pipeline = pipeline;
        key = instanceKey;
        orderedInstanced = true;
    }
	if (particle) {
		// Resolving a texture can flush the batch. Validate the offsets again here.
		if (sorted->fresh || !particles.matches(Gpu, target, SunReady, particleSource)) {
			particles.stage(Gpu, target, SunReady, particleSource, *sorted);
			sorted->fresh = false;
		}
		draw.VertexOffset = particles.vertexOffset;
		draw.IndexOffset = particles.indexOffset;
		draw.IndexSize = 2;
		draw.BaseVertex = 0;
		draw.First = sorted->first;
		draw.Count = reads;
	} else if (directTerrain) {
        if (!SdlGpuDirectTerrain::Stage(Gpu, draw)) return D3D_OK;
    } else {
	// The vertices: a static buffer's copy is bound where the stream points, and a dynamic buffer's or
	// the caller's bytes are staged.  An indexed draw reads vertices MinVertex to MinVertex + VertexCount - 1 past
	// its base, and only those are staged: the stream is then bound MinVertex vertices before them, so each index
	// still lands on its own vertex.  The engine's dynamic buffer is one buffer filled front to back through a
	// frame, and copying from the base instead (every vertex before MinVertex too) copied the whole buffer so far
	// on every draw: in a particle-heavy frame nine bytes in ten were never read, and a Steam Deck's frames went from
	// 15 to 60 ms and more.  The binding cannot start before the stream does, so a draw whose vertices would land
	// too near its start still stages from its base, as before.
	// Native skin outputs are already world-space XYZNDUV2 vertices. Keep
	// the same indices and pipeline, skipping the dynamic stream copy.
	Skinning::Stream skin;
	if (SkinBinding.count && stage_vertices && !user && call.Indexed &&
		call.BaseVertex >= 0 && StreamOffsets[0] == 0 && stride == Skinning::Stride) {
		skin = SkinBinding.find(vertex_buffer, unsigned(call.BaseVertex), call.MinVertex, call.VertexCount);
	}
	if (skin.buffer) {
		draw.VertexBuffer = static_cast<SDL_GPUBuffer *>(skin.buffer);
		draw.VertexOffset = skin.offset;
		draw.First = 0;
		draw.BaseVertex = 0;
	}
	else if (stage_vertices) {
		unsigned int first = 0;
		unsigned int count = reads;
		unsigned int skipped = 0;		// vertices before MinVertex, not staged
		if (!user) {
			if (call.Indexed && call.BaseVertex < 0) {
				Refuse_Draw("a negative base vertex into a dynamic buffer");
				return D3D_OK;
			}
			first = call.Indexed ? (unsigned int)call.BaseVertex : call.StartVertex;
			count = call.Indexed ? call.MinVertex + call.VertexCount : reads;
			if (call.Indexed) {
				skipped = call.MinVertex;
			}
		}
#ifndef NDEBUG
		// Debug builds check what the staging rests on: no index of the draw below MinVertex, none past its range.
		if (!user && call.Indexed) {
			const size_t index_start = (size_t)call.StartIndex * index_size;
			if (index_start + (size_t)reads * index_size <= index_buffer->storage().length()) {
				const uint8_t *indices = index_buffer->storage().bytes() + index_start;
				for (unsigned int k = 0; k < reads; ++k) {
					const unsigned int index = index_size == 4 ? ((const uint32_t *)indices)[k] : ((const uint16_t *)indices)[k];
					if (index < call.MinVertex || index >= call.MinVertex + call.VertexCount) {
						fprintf(stderr, "PosixDevice9: a draw reads index %u outside MinVertex %u + VertexCount %u (start index %u, "
							"%u primitives, base vertex %d, programs %s | %s)\n", index, call.MinVertex, call.VertexCount,
							call.StartIndex, call.PrimitiveCount, call.BaseVertex, vertex_program->Key.c_str(), pixel_program->Key.c_str());
						abort();
					}
				}
			}
		}
#endif
		const size_t start = user ? 0 : (size_t)StreamOffsets[0] + (size_t)first * stride;
		const size_t size = (size_t)count * stride;
		if (!user && start + size > vertex_buffer->storage().length()) {
			if (SunActive) SunFailed = true;
			return D3DERR_INVALIDCALL;
		}
		const uint8_t *source = user ? (const uint8_t *)call.UserVertices : vertex_buffer->storage().bytes() + start;
		const size_t shift = (size_t)skipped * stride;
		const bool compact = shift != 0 && Gpu->Stage_Offset_Next() >= shift;
		const size_t copiedBytes = compact ? size - shift : size;
		// Consecutive water index chunks read one unchanged dynamic VB range.
		// Reuse only after all mirror/FFT retries have settled the native batch.
		// An open lock can change bytes without another storage-version increment.
		const bool cacheable = !user && vertex_buffer->storage().lockCount() == 0;
		if (cacheable && StagedVertex.Matches(Gpu, Gpu->Batch(), vertex_buffer,
			vertex_buffer->storage().version(), start, size, shift, stride)) {
			draw.VertexOffset = StagedVertex.offset;
			if (ProfileVertexStaging) {
				++VertexStagingStats.hits;
				VertexStagingStats.reusedBytes += copiedBytes;
			}
		}
		else {
			if (FailNextVertexStage) {
				FailNextVertexStage = false;
				return D3DERR_OUTOFVIDEOMEMORY;
			}
			uint32_t staged = 0;
			uint8_t *destination = Gpu->Stage((uint32_t) copiedBytes, staged);
			if (copiedBytes && !destination)
				return D3DERR_OUTOFVIDEOMEMORY;
			if (copiedBytes)
				memcpy(destination, source + (compact ? shift : 0), copiedBytes);
			draw.VertexOffset = compact ? staged - (uint32_t) shift : staged;
			if (!user && ProfileVertexStaging) {
				++VertexStagingStats.copies;
				VertexStagingStats.copiedBytes += copiedBytes;
			}
			if (cacheable) {
				Posix_Bind(StagedVertex.owner, static_cast<IDirect3DVertexBuffer9 *>(vertex_buffer));
				StagedVertex.gpu = Gpu;
				StagedVertex.batch = Gpu->Batch();
				StagedVertex.version = vertex_buffer->storage().version();
				StagedVertex.start = start;
				StagedVertex.size = size;
				StagedVertex.shift = shift;
				StagedVertex.stride = stride;
				StagedVertex.offset = draw.VertexOffset;
			}
		}
		draw.First = 0;
		draw.BaseVertex = 0;
	}
	else {
		draw.VertexOffset = StreamOffsets[0];
		draw.First = call.StartVertex;
		draw.BaseVertex = call.BaseVertex;
	}

	// The indices.
	if (call.Indexed) {
		const size_t start = (size_t)call.StartIndex * index_size;
		if (start + (size_t)reads * index_size > index_buffer->storage().length()) {
			if (SunActive) SunFailed = true;
			return D3DERR_INVALIDCALL;
		}
		const uint8_t *source = index_buffer->storage().bytes() + start;
		draw.IndexSize = index_size;
		if (fan) {
			draw.Count = call.PrimitiveCount * 3;
			uint8_t *list = Gpu->Stage(draw.Count * index_size, draw.IndexOffset);
			if (index_size == 4) {
				expand_fan((const uint32_t *)source, 0, call.PrimitiveCount, (uint32_t *)list);
			}
			else {
				expand_fan((const uint16_t *)source, 0, call.PrimitiveCount, (uint16_t *)list);
			}
			draw.First = 0;
		}
		else if (stage_indices) {
			draw.Count = reads;
			memcpy(Gpu->Stage(reads * index_size, draw.IndexOffset), source, (size_t)reads * index_size);
			draw.First = 0;
		}
		else {
			draw.Count = reads;
			draw.IndexOffset = 0;
			draw.First = call.StartIndex;
		}
	}
	else if (fan) {
		// Staged vertices start at the fan's first; a static buffer's copy is indexed from its start.
		const unsigned int first = stage_vertices ? 0 : call.StartVertex;
		draw.Count = call.PrimitiveCount * 3;
		if (first + reads > 0xFFFF) {
			draw.IndexSize = 4;
			expand_fan((const uint32_t *)NULL, first, call.PrimitiveCount, (uint32_t *)Gpu->Stage(draw.Count * 4, draw.IndexOffset));
		}
		else {
			draw.IndexSize = 2;
			expand_fan((const uint16_t *)NULL, first, call.PrimitiveCount, (uint16_t *)Gpu->Stage(draw.Count * 2, draw.IndexOffset));
		}
		draw.First = 0;
	}
	else {
		draw.Count = reads;
	}

	} // ordinary geometry staging
	if (draw_trace()) Trace_Draw_If_Asked(call, vertex_program->Key + " | " + pixel_program->Key,
		vertex_buffer, stride);
	if (Capture_Is_Asked()) {
		// The signature: both programs' keys, and the pipeline key's bytes (the pipeline's states, formats
		// and target format), so every pipeline the game makes has a draw to replay.  The key's shaders are
		// left out of the hash: they are the programs already named, and their addresses change run to run.
		SdlPipelineKey stable = key;
		stable.VertexShader = NULL;
		stable.PixelShader = NULL;
		uint64_t hash = 14695981039346656037ull;
		const uint8_t *key_bytes = (const uint8_t *)&stable;
		for (size_t i = 0; i < sizeof(stable); ++i) {
			hash = (hash ^ key_bytes[i]) * 1099511628211ull;
		}
		char pipeline[40];
		snprintf(pipeline, sizeof(pipeline), " | pipeline %016llx", (unsigned long long)hash);
		unsigned int sampled = 0;
		for (unsigned int slot = 0; slot < pixel_program->SamplerSlots; ++slot) {
			sampled |= 1u << pixel_program->SlotTexture[slot];
		}
		Capture_Draw(call, vertex_program->Key + " | " + pixel_program->Key + pipeline, stride, reads, sampled,
			target.Width, target.Height);
	}

	phases.Mark("staging");
	// The constants, pushed only when they change.
	SdlVertexConstants vertex_constants;
	SdlPixelConstants pixel_constants;
	if (vertex_program->UniformBuffers != 0 && vertex_engine == ENGINE_SHADER_NONE) {
		Build_Constants(vertex_constants, pixel_constants, static_lighting);
		if (combiner.WaterOverlay) {
			// Map and shroud origins and sizes differ (border ring, texture padding).
			// Set these only on this draw, leaving the authored stage state intact.
			const auto project = [&](unsigned stage, const float rect[4]) {
				const float uv[16] = {rect[2],0,0,0, 0,rect[3],0,0, 0,0,1,0,
					-rect[0]*rect[2],-rect[1]*rect[3],0,1};
				multiply(&Transforms[D3DTS_WORLD]._11, uv, vertex_constants.TextureMatrix[stage]);
			};
			project(2, ModelEffectParameters);
			project(3, shroud_rect);
		}
		if (vertex.TreeCanopy || vertex.LeafLighting) {
			const float inverseHeight = ModelEffectParameters[1];
			vertex_constants.ViewportInverse[0] = (Transforms[D3DTS_WORLD]._43 - ModelEffectParameters[0]) * inverseHeight;
			vertex_constants.ViewportInverse[1] = Transforms[D3DTS_WORLD]._33 * inverseHeight;
			vertex_constants.ViewportInverse[2] = ModelEffectParameters[2];
			vertex_constants.ViewportInverse[3] = ModelEffectParameters[3];
		}
	} else {
		// Engine programs read their register bank; empty vertex layouts need no block.
		Build_Pixel_Constants(pixel_constants);
	}
	memcpy(&pixel_constants.AlphaReference[1], cloudFade, sizeof(cloudFade));
	if (vertex_program->UniformBuffers != 0 && vertex_engine != ENGINE_SHADER_NONE) {
		// A transcribed vertex program reads the engine's own register bank, c0 to c95, as its b0.
		const uint32_t size = ENGINE_SHADER_CONSTANTS * sizeof(VertexShaderConstants[0]);
		draw.VertexConstants = Gpu->Constants(0, VertexShaderConstants, size);
		draw.VertexConstantsSize = size;
	}
	else if (vertex_program->UniformBuffers != 0) {
        if (orderedInstanced) {
            static_assert(offsetof(SdlVertexConstants, TextureMatrix) == RigidOrderedShader::MatrixBytes,
                "exact existing matrix prefix");
            if (RigidOrderedRanges::Fault("stage")) {
                return D3D_OK;
            }
            auto *matrices = Gpu->Stage(orderedPlan->MatrixCount * RigidOrderedShader::MatrixBytes,
                orderedStage);
            if (!matrices) {
                return D3D_OK;
            }
            orderedBatch = Gpu->Batch();
            orderedGeneration = Gpu->Device_Generation();
            for (unsigned slot = 0; slot < orderedPlan->MatrixCount; ++slot) {
                const auto &entry = orderedPlan->Matrices[slot];
                auto *destination = matrices + slot * RigidOrderedShader::MatrixBytes;
                if (entry.Reuse != ~0u) {
                    std::memcpy(destination, matrices + entry.Reuse * RigidOrderedShader::MatrixBytes,
                        RigidOrderedShader::MatrixBytes);
                } else if (entry.Source == 0) {
                    std::memcpy(destination, &vertex_constants, RigidOrderedShader::MatrixBytes);
                } else {
                    float values[48], worldView[16];
                    multiply(call.OrderedWorlds + entry.Source * 16, &Transforms[D3DTS_VIEW]._11, worldView);
                    multiply(worldView, &Transforms[D3DTS_PROJECTION]._11, values);
                    std::memcpy(values + 16, worldView, 64);
                    inverse_transpose(worldView, values + 32);
                    std::memcpy(destination, values, sizeof(values));
                }
            }
            // Lighting/material/texgen remain one common block. Exact matrix
            // rows are per-instance and singleton submeshes reuse palette slots.
            std::memset(&vertex_constants, 0, RigidOrderedShader::MatrixBytes);
        }

		draw.VertexConstants = Gpu->Constants(0, &vertex_constants, sizeof(vertex_constants));
		draw.VertexConstantsSize = sizeof(vertex_constants);
	}
    float aircraftClipFromWorld[16] = {};
    const SdlTarget *scaledWater = water_draw && !SunActive && water_settings.shadingDivisor > 1
        && pixel_program->UniformBuffers != 0
        ? Gpu->Prepare_Water_Shading(target, *Pipelines, key, draw, water_depth, water_settings.shadingDivisor)
        : nullptr;
    // River strips are too short to benefit from the aircraft scissor partition. On the
    // reduced grid its rounded rectangles would overlap, so use the regular ripple shader.
    const bool aircraftSplitEligible = !scaledWater && aircraftRipples && hasAircraftEvents && !aircraftDiagnostic
        && pixel_engine == ENGINE_SHADER_WATER_TRAPEZOID;
	if (pixel_program->UniformBuffers != 0 &&
		(pixel_engine == ENGINE_SHADER_WATER_TRAPEZOID || pixel_engine == ENGINE_SHADER_WATER_RIVER)) {
		SdlWaterPixelConstants water;
		Build_Water_Constants(pixel_constants, water);
        if (scaledWater) {
            // The final row/column must remain aligned even for odd scene dimensions.
            water.CameraPosition[3] = float(target.Width) / scaledWater->Width;
            water.SunDirection[3] = float(target.Height) / scaledWater->Height;
        }
        if (aircraftSplitEligible)
            std::memcpy(aircraftClipFromWorld, water.ClipFromWorld, sizeof(aircraftClipFromWorld));
        if (waterRayLayout)
            SdlValidateWaterRayFilter(*Gpu, target, water_depth, waterRayView, water, waterRayAddresses);
        const auto uploadWaterConstants = [&](const auto &waterConstants) {
            using Layout = std::decay_t<decltype(waterConstants)>;
            // Active and idle draws now share the same common block.
            struct Constants {
                Layout Water;
                WaterPathTracing::ProjectionRows HeldPathProjection;
                uint32_t Addresses[4];
            } constants{};
            static_assert(offsetof(Constants, HeldPathProjection) == sizeof(Layout), "water projection packing");
            static_assert(sizeof(Constants) <= 4096, "SDL Vulkan uniform range");
            constants.Water = waterConstants;
            if (water.MaterialParameters[3] > 2.5f)
                std::memcpy(constants.HeldPathProjection, PixelShaderConstants[WaterPathTracing::HeldProjectionRegister],
                    sizeof(constants.HeldPathProjection));
            if (waterRayLayout) std::memcpy(constants.Addresses, waterRayAddresses, sizeof(constants.Addresses));
            const size_t bytes = waterRayLayout ? sizeof(constants) : offsetof(Constants, Addresses);
            draw.PixelConstants = Gpu->Constants(1, &constants, bytes);
            draw.PixelConstantsSize = bytes;
        };
		if (combiner.ShadowReceiving) {
			SdlEnginePixelConstants sun={};Build_Sun_Constants(sun);
			memcpy(water.ShadowFromClip,sun.ShadowFromClip,sizeof(water.ShadowFromClip));
			memcpy(water.ShadowParameters,sun.ShadowParameters,sizeof(water.ShadowParameters));
			memcpy(water.ShadowViewport,sun.ShadowViewport,sizeof(water.ShadowViewport));
			memcpy(water.ShadowSoftness,sun.ShadowSoftness,sizeof(water.ShadowSoftness));
			memcpy(water.VolumeParameters,sun.VolumeParameters,sizeof(water.VolumeParameters));
		}
		if (fft_water && !Textures[2]) water.TerrainParameters[3]=0.0f;
		water.SceneParameters[0] = water_background ? 1.0f : 0.0f;
		water.SceneParameters[1] = 1.0f / (float)target.Width;
		water.SceneParameters[2] = 1.0f / (float)target.Height;
		water.SceneParameters[3] = water_depth ? 1.0f : 0.0f;
		water.FftParameters[0] = fft_water ? 1.0f : 0.0f;
		water.FftParameters[1] = fft_water && WaterVesselWaves::Enabled() ? 1.0f : 0.0f;
		// Snapshot the selected map movement into the accepted draw. Missing
		// heading resources use the ordinary all-cascade fallback in either mode.
		water.FftParameters[2] = WaterMovementBehavior::HeadingParameter(water_heading, movementCompatibility,
			PixelShaderConstants[WaterWaveHeading::PrevailingRegister][2]);
		water.FftParameters[3] = water_heading ? PixelShaderConstants[WaterWaveHeading::PrevailingRegister][0] : 0.0f;
        // Clean shore uses the existing rotation slot for the spectrum's heading
        // offset from 45 degrees. No extra binding or tuning tail in nonlive mode.
        if(WaterCleanSpectrum::Enabled() && WaterCleanShore::Enabled() && !WaterTuning::Enabled())
            water.FftParameters[3]=float((WaterTuning::WindAngle(WaterTuning::Configured())-45)*WaterFftSpectrum::Pi/180);
		water.MaterialOptics[3] = river_fft && fft_water ? 1.0f : 0.0f;
		if (river_fft) {
			// The projected ocean and vessel paths stay off. Rotate the river's
			// increasing V onto the spectrum's direction of travel in both stages.
			const double travel = WaterCleanSpectrum::Enabled()
				? WaterTuning::EffectiveTravelAngle(WaterTuning::Configured()) : 225.0;
			const double angle = travel * WaterFftSpectrum::Pi / 180.0;
			water.FftParameters[0] = water.FftParameters[1] = 0.0f;
			water.FftParameters[2] = float(std::cos(angle));
			water.FftParameters[3] = float(std::sin(angle));
		}
		// Production lighting never reads this fill-light W; the swell's packed-U scale rides in it, only
		// while the field is bound, so the water preview's colour there survives every other draw.
		if (water_heading)
			water.FoamFillLights[3][3] = PixelShaderConstants[WaterWaveHeading::PrevailingRegister][1];
		if (!water_history) water.FoamHistoryParameters[0] = 0.0f;
		if(coastal_view) {
			water.CoastalArea[0]=float(CoastalMapping.originX);water.CoastalArea[1]=float(CoastalMapping.originY);
			water.CoastalArea[2]=float(CoastalMapping.widthWorld);water.CoastalArea[3]=float(CoastalMapping.heightWorld);
			water.CoastalParams[0]=1;water.CoastalParams[1]=float(CoastalLevel);
			water.CoastalParams[2]=float(Gpu->Coastal_Surf_View_Time(CoastalRevision,CoastalLevel));
			water.CoastalParams[3]=PixelShaderConstants[1][0];
			if(getenv("ZH_WATER_SURF_TRACE")) {
				static double last=-1;
				if(floor(last)!=floor(water.CoastalParams[3])) {
					last=water.CoastalParams[3];
					fprintf(stderr,"water-surf-draw: time=%.3f sampled=%.3f revision=%llu nodes=%u history=%llu views=%llu sets=%llu level=%.3f area=(%.1f,%.1f,%.1f,%.1f)\n",
						last,water.CoastalParams[2],(unsigned long long)CoastalRevision,Gpu->Coastal_Surf_Nodes(CoastalRevision),
						(unsigned long long)Gpu->Coastal_Surf_Updates(),(unsigned long long)Gpu->Coastal_Surf_View_Updates(),
						(unsigned long long)Gpu->Coastal_Surf_View_Sets(),CoastalLevel,CoastalMapping.originX,CoastalMapping.originY,
						CoastalMapping.widthWorld,CoastalMapping.heightWorld);
				}
			}
		}
        // The ripple registers already follow the hulls in the emulated bank.
        // Upload them together in b3, or alone in b1 when meshes are disabled.
        static_assert(WaterHullVisualLayout::PixelRegisterCount == WaterAircraftRipple::Register,
            "ripples follow the last hull");
        static_assert(WaterHullVisualLayout::Block2Registers + WaterAircraftRipple::Registers <= 256,
            "hulls and ripples must fit one SDL Vulkan uniform range");
        const bool hullMeshes = pixel_program->UniformBuffers == 4;
        const auto uploadBlock = [&](unsigned block, unsigned first, unsigned registers, bool withRipples) {
            const unsigned hullBytes = registers * 16;
            if (withRipples) registers += WaterAircraftRipple::Registers;
            const unsigned bytes = registers * 16;
            if (withRipples && !hasAircraftEvents) {
                // While the idle pipeline compiles, the active shader can
                // draw empty water. Leave its event count at zero.
                float idle[WaterHullVisualLayout::Block2Registers + WaterAircraftRipple::Registers][4]{};
                std::memcpy(idle, PixelShaderConstants[first], hullBytes);
                draw.PixelWaterConstants[block] = Gpu->Constants(1, idle, bytes, block + 1);
            } else {
                draw.PixelWaterConstants[block] = Gpu->Constants(1, PixelShaderConstants[first], bytes, block + 1);
            }
            draw.PixelWaterConstantsSize[block] = bytes;
        };
        if (hullMeshes) {
            for (unsigned block = 0; block < WaterHullVisualLayout::BlockCount; ++block) {
                const unsigned first = WaterHullVisualLayout::PacketRegister + WaterHullVisualLayout::BlockOffset(block);
                uploadBlock(block, first, WaterHullVisualLayout::BlockRegisters(block),
                    aircraftRipples && block + 1 == WaterHullVisualLayout::BlockCount);
            }
        } else if (aircraftRipples && pixel_program->UniformBuffers == 2) {
            uploadBlock(0, WaterAircraftRipple::Register, 0, true);
        }
        if(WaterTuning::Enabled()) {
            SdlWaterTunedVisualPixelConstants tuned{};
            tuned.Water.Water=water;
            tuned.Water.Tuning=Water_Tuning_Constants(WaterPerformanceSettings::Applied().activeFftResolution);
            if(water.HullParameters[0]>0)
                memcpy(tuned.VisualHullMeta,PixelShaderConstants[WaterHullVisualLayout::MetadataRegister],sizeof(tuned.VisualHullMeta));
            if (hullMeshes) uploadWaterConstants(tuned);
            else uploadWaterConstants(tuned.Water);
        } else if (hullMeshes) {
            SdlWaterVisualPixelConstants visual;
            Build_Water_Visual_Constants(water,visual);
            uploadWaterConstants(visual);
        } else {
            uploadWaterConstants(water);
        }
		if (fft_water) {
			// The generated water vertex program reads precisely the same per-draw hulls and
			// water time as its pixel program. Alias the recorded bytes so a later object's
			// constants cannot change already queued displacement or its matching normals.
			draw.VertexWaterConstants = draw.PixelConstants;
			draw.VertexWaterConstantsSize = WaterTuning::Enabled()?sizeof(SdlWaterTunedPixelConstants):sizeof(SdlWaterPixelConstants);
		}
	}
	else if(pixel_program->UniformBuffers!=0 && shore_region && pixel_program!=legacy_pixel_program) {
		SdlShorePixelConstants shore={};shore.Combiner=pixel_constants;
		memcpy(shore.WorldFromClip,shore_region->view.worldFromClip,sizeof(shore.WorldFromClip));
		memcpy(shore.Viewport,shore_region->view.viewport,sizeof(shore.Viewport));
		memcpy(shore.Terrain,shore_region->terrain,sizeof(shore.Terrain));
		shore.Scene[1]=1.0f/target.Width;shore.Scene[2]=1.0f/target.Height;shore.Scene[3]=shore_overlay?1.0f:0.0f;
		shore.Surface[0]=ShoreTrack.level;shore.Surface[1]=ShoreTrack.level+1.5f;shore.Surface[2]=1;
		draw.PixelConstants=Gpu->Constants(1,&shore,sizeof(shore));draw.PixelConstantsSize=sizeof(shore);
	}
	else if (pixel_program->UniformBuffers != 0 && (bump || pixel_engine != ENGINE_SHADER_NONE || combiner.ShadowReceiving || combiner.PixelPipeline.TerrainRelight || combiner.SoftParticle || combiner.DrawEffect)) {
		struct {
			SdlEnginePixelConstants engine;
			float matrix[MAXIMUM_COMBINER_STAGES][4];
			float light[MAXIMUM_COMBINER_STAGES][4];
		} constants;
		auto &engine_constants = constants.engine;
		memset(&engine_constants, 0, sizeof(engine_constants));
		engine_constants.Combiner = pixel_constants;
		if (combiner.ShadowReceiving) Build_Sun_Constants(engine_constants);
		if (combiner.PixelPipeline.TerrainRelight) Build_Terrain_Sun_Constants(engine_constants);
		if (terrain_lighting) {
			// The CPU already left these base vertices static. A late optional sun failure
			// disables its shade, while the committed light packet remains exactly once.
			if (!combiner.ShadowReceiving && !combiner.PixelPipeline.TerrainRelight) Build_Terrain_Light_View(engine_constants);
			Build_Light_Constants(engine_constants);
		} else if (combiner.ShadowReceiving) {
			if (EngineShader_Paints_Ground(static_cast<EngineShaderProgram>(pixel_engine)))
				Build_Light_Constants(engine_constants,false); // CPU-lit ground still takes lamps, never duplicate points
			else if (vertex_engine == ENGINE_SHADER_NONE && pixel_engine == ENGINE_SHADER_NONE && Static_Lighting_Matches())
				Build_Light_Constants(engine_constants);
		}
        if (classic_foam) Build_Main_View_Constants(engine_constants, combiner.ShadowReceiving);
        if (combiner.SoftParticle) {
            const D3DMATRIX &projection = Transforms[D3DTS_PROJECTION];
            engine_constants.SoftParticleDepth[0] = projection._34 * projection._43;
            engine_constants.SoftParticleDepth[1] = projection._34;
            engine_constants.SoftParticleDepth[2] = projection._33;
            engine_constants.SoftParticleDepth[3] = 1.0f / 12.0f;
        }
        if (combiner.DrawEffect) {
            if (SunActive) {
                engine_constants.DrawEffectParameters[0] = SunCasterCorner[0];
                engine_constants.DrawEffectParameters[1] = SunCasterCorner[1];
                engine_constants.DrawEffectParameters[3] = SunCasterOpacity;
            }
            else {
                Build_Main_View_Constants(engine_constants, combiner.ShadowReceiving);
                std::memcpy(engine_constants.DrawEffectParameters, ModelEffectParameters, sizeof(ModelEffectParameters));
                // Fade additive lights to black without drawing sparks on their transparent quads.
                if (combiner.DrawEffect == DRAW_EFFECT_OUTAGE && RenderStates[D3DRS_ALPHABLENDENABLE]
                    && destination_blend == D3DBLEND_ONE)
                    engine_constants.DrawEffectParameters[3] = 0.0f;
            }
        }
		if (bump) {
			// The mapper rotates this matrix every frame. Capture its bits with the
			// draw, keeping both the program key and the shared engine block stable.
			memset(constants.matrix, 0, sizeof(constants.matrix));
			memset(constants.light, 0, sizeof(constants.light));
			for (unsigned i = 0; i < combiner.StageCount; ++i) {
				if (!(bump & (1u << i))) continue;
				memcpy(constants.matrix[i], &TextureStageStates[i][D3DTSS_BUMPENVMAT00], 4 * sizeof(float));
				memcpy(constants.light[i], &TextureStageStates[i][D3DTSS_BUMPENVLSCALE], 2 * sizeof(float));
			}
		}
		draw.PixelConstantsSize = bump ? sizeof(constants) : sizeof(engine_constants);
		draw.PixelConstants = Gpu->Constants(1, &constants, draw.PixelConstantsSize);
	}
	else if (pixel_program->UniformBuffers != 0) {
		draw.PixelConstants = Gpu->Constants(1, &pixel_constants, sizeof(pixel_constants));
		draw.PixelConstantsSize = sizeof(pixel_constants);
	}

	// D3D9's pixel centres are at integer coordinates, SDL3 GPU's (Metal's, Vulkan's) at half-integers:
	// the viewport moves half a pixel right and down, as dx11backend's Set_Viewport does.  The scissor
	// keeps the draw inside the viewport D3D9 would have clipped it to.
	draw.Viewport[0] = (float)Viewport.X + 0.5f;
	draw.Viewport[1] = (float)Viewport.Y + 0.5f;
	draw.Viewport[2] = (float)Viewport.Width;
	draw.Viewport[3] = (float)Viewport.Height;
	draw.Viewport[4] = Viewport.MinZ;
	draw.Viewport[5] = Viewport.MaxZ;
	// The scissor is the viewport cut to the target: SDL3 GPU validates it against the attachment, and
	// D3D9 draws nothing outside the target either.
	const int32_t right = (int32_t)(Viewport.X + Viewport.Width) < (int32_t)target.Width
		? (int32_t)(Viewport.X + Viewport.Width) : (int32_t)target.Width;
	const int32_t bottom = (int32_t)(Viewport.Y + Viewport.Height) < (int32_t)target.Height
		? (int32_t)(Viewport.Y + Viewport.Height) : (int32_t)target.Height;
	draw.Scissor[0] = (int32_t)Viewport.X;
	draw.Scissor[1] = (int32_t)Viewport.Y;
	draw.Scissor[2] = right > draw.Scissor[0] ? right - draw.Scissor[0] : 0;
	draw.Scissor[3] = bottom > draw.Scissor[1] ? bottom - draw.Scissor[1] : 0;
	if (draw.Scissor[2] == 0 || draw.Scissor[3] == 0) {
		return D3D_OK;		// the viewport is off the target: nothing to draw
	}
	phases.Mark("constants");
	Gpu->Set_Target(target);
	draw.ModernWaterMaterial = water_draw;
	if (Gpu->Scene_Samples() && !SunActive && !directTerrain && !water_draw) {
		SdlTarget scene = {};
		if (RenderTargets[0] == BackBuffer || Post_Target(RenderTargets[0], scene)) {
			// Batched trees flag the colour draw in the still wind vector. Object
			// trees carry the same intent on their fixed-function vertex program.
			const float treeFlags = VertexShaderConstants[8][3];
			const bool canopy = vertex_engine == ENGINE_SHADER_TREES ? (treeFlags == 1.f || treeFlags == 3.f)
				: vertex_engine == ENGINE_SHADER_GRASS ? treeFlags == 1.f
				: vertex_engine == ENGINE_SHADER_NONE && vertex.TreeCanopy;
			SDL_GPUShader *coverage = nullptr;
			const auto &pixel = combiner.PixelPipeline;
			if (canopy && !key.BlendEnable && key.DepthWrite && pixel_engine == ENGINE_SHADER_NONE &&
					pixel.AlphaTestEnabled && (pixel.AlphaFunction == D3DCMP_GREATER || pixel.AlphaFunction == D3DCMP_GREATEREQUAL)) {
				CombinerDescription leaves = combiner;
				leaves.PixelPipeline.AlphaToCoverage = true;
				coverage = Programs->Pixel_Program(leaves).Shader;
			}
			Gpu->Prepare_Multisample_Draw(target, *Pipelines, key, draw, coverage);
		}
	}
	draw.StencilReference = RenderStates[D3DRS_STENCILREF] & 0xFF;
	draw.BlendFactor = RenderStates[D3DRS_BLENDFACTOR];
	if (additive_glow) {
		draw.FloatBlendFactor = true;
		draw.BlendConstants[0] = draw.BlendConstants[1] = draw.BlendConstants[2] = additive_gain;
		draw.BlendConstants[3] = 1.0f;
	}
    bool splitAircraft = false;
    if (aircraftSplitEligible && draw.PixelConstantsSize) {
        using WaterAircraftScissor::Rect;
        const Rect full = {draw.Scissor[0], draw.Scissor[1], draw.Scissor[2], draw.Scissor[3]};
        Rect affected{};
        if (WaterAircraftScissor::Project(&PixelShaderConstants[WaterAircraftRipple::Register],
                aircraftClipFromWorld, draw.Viewport, full, affected)
            && (affected.w < full.w || affected.h < full.h)) {
            const SdlProgram &idleProgram = Programs->Engine_Pixel_Program(pixel_engine, combiner.PixelPipeline,
                effectiveOpenSea, clean_main, waterRayLayout, false);
            // Ray-query fallback must match the texture/address layout already captured above.
            if (idleProgram.Shader && idleProgram.WaterRayFilter == waterRayLayout
                && idleProgram.SamplerSlots == pixel_program->SamplerSlots
                && idleProgram.UniformBuffers == (pixel_program->UniformBuffers == 2 ? 1u : pixel_program->UniformBuffers)) {
                SdlPipelineKey idleKey = key;
                idleKey.PixelShader = idleProgram.Shader;
                SDL_GPUGraphicsPipeline *idlePipeline = Pipelines->Supports_Background_Compilation() ?
                    Pipelines->Ready(idleKey) : Pipelines->Pipeline(idleKey);
                if (!idlePipeline && Pipelines->Supports_Background_Compilation()) Pipelines->Queue(idleKey);
                if (idlePipeline) {
                    SdlRecordedDraw idle = draw;
                    idle.Pipeline = idlePipeline;
                    if (idleProgram.UniformBuffers == 1) idle.PixelWaterConstantsSize[0] = 0;
                    const auto recordRect = [&](int x, int y, int w, int h) {
                        if (w <= 0 || h <= 0) return;
                        idle.Scissor[0] = x;
                        idle.Scissor[1] = y;
                        idle.Scissor[2] = w;
                        idle.Scissor[3] = h;
                        Gpu->Record_Draw(idle);
                    };
                    if (affected.w <= 0 || affected.h <= 0) recordRect(full.x, full.y, full.w, full.h);
                    else {
                        // These four rectangles partition the remainder of the viewport:
                        // blended water must be drawn exactly once at every covered pixel.
                        const int fullRight = full.x + full.w, fullBottom = full.y + full.h;
                        const int affectedRight = affected.x + affected.w, affectedBottom = affected.y + affected.h;
                        recordRect(full.x, full.y, full.w, affected.y - full.y);
                        recordRect(full.x, affectedBottom, full.w, fullBottom - affectedBottom);
                        recordRect(full.x, affected.y, affected.x - full.x, affected.h);
                        recordRect(affectedRight, affected.y, fullRight - affectedRight, affected.h);
                        SdlRecordedDraw active = draw;
                        active.Scissor[0] = affected.x;
                        active.Scissor[1] = affected.y;
                        active.Scissor[2] = affected.w;
                        active.Scissor[3] = affected.h;
                        Gpu->Record_Draw(active);
                    }
                    splitAircraft = true;
                }
            }
        }
    }
    // Include the idle pipeline selected by the optional aircraft scissor pass.
    if (traceWater)
        Timing_Water_Draw(pixel_engine == ENGINE_SHADER_WATER_RIVER, clean_main, scaledWater != nullptr,
            hasAircraftEvents, countPrograms() - waterPrograms, countPipelines() - waterPipelines);
    if (orderedInstanced) {
        // Only proven ordered subruns enter MDI. Every refusal keeps the same
        // ordered prepared-packet fallback; a committed MDI run is never replayed.
        static const bool indirectAsked = [] {
            const char *value = std::getenv("ZH_RIGID_ORDERED_INDIRECT");
            return !value || std::strcmp(value, "0") != 0;
        }();
        bool indirectRecorded = false;
        if (indirectAsked && orderedPlan->RunCount > 1 && !RigidOrderedRanges::Fault("record")) {
            SdlOrderedIndexedSubrun entries[256];
            for (unsigned i = 0; i < orderedPlan->RunCount; ++i) {
                const auto &run = orderedPlan->Runs[i];
                entries[i] = {run.Geometry.FirstIndex, run.Geometry.IndexCount,
                    run.Geometry.BaseVertex, run.Count, run.FirstMatrixSlot};
            }
            SdlRecordedDraw common = draw;
            common.InstanceStride = RigidOrderedShader::MatrixBytes;
            indirectRecorded = Gpu->Record_Native_Indexed_Indirect(target, common, nullptr, 0,
                entries, orderedPlan->RunCount, orderedStage, orderedBatch, orderedGeneration);
        }
        if (!indirectRecorded) {
            std::vector<SdlNativeDrawPacket> packets;
            packets.reserve(orderedPlan->RunCount);
            for (unsigned i = 0; i < orderedPlan->RunCount; ++i) {
                const auto &run = orderedPlan->Runs[i];
                SdlRecordedDraw part = draw;
                part.First = run.Geometry.FirstIndex;
                part.Count = run.Geometry.IndexCount;
                part.BaseVertex = run.Geometry.BaseVertex;
                part.InstanceStride = RigidOrderedShader::MatrixBytes;
                part.InstanceOffset = orderedStage + run.FirstMatrixSlot * RigidOrderedShader::MatrixBytes;
                part.InstanceCount = run.Count;
                packets.push_back({target, part, nullptr, 0});
            }
            if (RigidOrderedRanges::Fault("record")) {
                Gpu->Fail_Next_Native_Record_For_Test();
            }
            if (!Gpu->Record_Prepared_Native_Draw_Batch(packets.data(), unsigned(packets.size()),
                    orderedBatch, orderedGeneration)) {
                return D3D_OK;
            }
        }
        const unsigned kind = RenderStates[D3DRS_ALPHABLENDENABLE] ? RigidOrderedRanges::Alpha
            : RigidOrderedRanges::ActiveCategory() == RigidOrderedRanges::Environment
                ? RigidOrderedRanges::Environment : RigidOrderedRanges::Opaque;
        RigidOrderedRanges::BatchCommit(orderedPass, call.OrderedCount,
            indirectRecorded ? 1 : orderedPlan->RunCount, orderedPlan->MatrixCount,
            orderedPlan->UniqueWorlds, kind, indirectRecorded, orderedPlan->RunCount);
        DrawsRecorded += call.OrderedCount;
        if (combiner.ShadowReceiving) {
            SunSolidReceivers += call.OrderedCount;
            if (Sun_Camera_Space()) {
                SunCameraReceivers += call.OrderedCount;
            }
            if (RenderStates[D3DRS_ALPHABLENDENABLE]) {
                SunAlphaReceivers += call.OrderedCount;
            }
        }
        if (call.OrderedAccepted) {
            *call.OrderedAccepted = true;
        }
        return D3D_OK;
    }
    if (directTerrain) {
        SdlNativeUniformBlock blocks[2];
        unsigned count = 0;
        if (vertex_program->UniformBuffers)
            blocks[count++] = {0, 0, &vertex_constants, sizeof(vertex_constants)};
        if (pixel_program->UniformBuffers)
            blocks[count++] = {1, 0, &pixel_constants, sizeof(pixel_constants)};
        if (!Gpu->Record_Native_Draw(target, draw, blocks, count)) return D3D_OK;
    } else if (!splitAircraft) {
		if (particle)
			*particle = {sorted->state, Gpu->Record_Particle_Template(draw), combiner.ShadowReceiving};
		else
			Gpu->Record_Draw(draw);
	}
	if (water_draw) Post_Water_Surface(target, draw, key);
	if (water_draw && Water_Bank_Is_Asked())
		Water_Bank_Draw(call, pixel_engine, stride, reads, target, water_background, water_depth);
	if (combiner.ShadowReceiving) {
		if (pixel_engine == ENGINE_SHADER_NONE) ++SunSolidReceivers; else ++SunGroundReceivers;
		if (Sun_Camera_Space()) ++SunCameraReceivers;
		if (RenderStates[D3DRS_ALPHABLENDENABLE]) ++SunAlphaReceivers;
	}
	if (SunActive && combiner.DrawEffect == DRAW_EFFECT_CLOAK_SHADOW) ++SunCloakCasters;
	// Latch only a genuinely accepted modern flat-water draw with the actual scene snapshot.
	// The ledger lasts one WaterRender call, includes actual targets, and owns texture references.
	if(ShoreActive && ShoreHasPatch && pixel_engine==ENGINE_SHADER_WATER_TRAPEZOID && water_depth
		&& PixelShaderConstants[6][2]>.5f && PixelShaderConstants[6][3]>.5f && PixelShaderConstants[5][3]>.5f
		&& PixelShaderConstants[1][1]<.5f && RenderStates[D3DRS_FILLMODE]==D3DFILL_SOLID && Textures[2] && Textures[4]) {
		ShoreRegion region;region.patch=ShorePatch;
		region.movementCompatibility = movementCompatibility;
		region.view.colour=reinterpret_cast<std::uintptr_t>(target.Colour);region.view.depth=reinterpret_cast<std::uintptr_t>(target.Depth);
		region.view.width=target.Width;region.view.height=target.Height;
		if(Gpu->Ready_Water_Depth(target,region.view.capture)==water_depth) {
			SdlWaterPixelConstants water;Build_Water_Constants(pixel_constants,water);
			memcpy(region.view.worldFromClip,water.WorldFromClip,sizeof(region.view.worldFromClip));
			memcpy(region.view.viewport,water.Viewport,sizeof(region.view.viewport));
			memcpy(region.terrain,water.TerrainParameters,sizeof(region.terrain));
			bool found=false;
			for(const ShoreRegion &old:ShoreRegions) if(WaterShoreOverlay::SameView(old.view,region.view)
				&& old.patch.level==region.patch.level && memcmp(old.patch.xy,region.patch.xy,sizeof(old.patch.xy))==0) {found=true;break;}
			if(!found && ShoreRegions.size()<WaterShoreOverlay::MaxRegions) {
				Textures[2]->AddRef();Textures[4]->AddRef();
				region.height=std::shared_ptr<IDirect3DBaseTexture9>(Textures[2],[](IDirect3DBaseTexture9 *t){t->Release();});
				region.optical=std::shared_ptr<IDirect3DBaseTexture9>(Textures[4],[](IDirect3DBaseTexture9 *t){t->Release();});
				if (Textures[11]) {
					Textures[11]->AddRef();
					region.heading = std::shared_ptr<IDirect3DBaseTexture9>(Textures[11], [](IDirect3DBaseTexture9 *t) {
						t->Release();
					});
				}
				ShoreRegions.push_back(region);
			}
		}
	}
	++DrawsRecorded;
	if(clean_main) ++MainWaterDrawsRecorded;
	if (vertex_engine != ENGINE_SHADER_NONE || pixel_engine != ENGINE_SHADER_NONE) {
		++EngineProgramDraws[EngineShader_Name((EngineShaderProgram)(vertex_engine != ENGINE_SHADER_NONE
			? vertex_engine : pixel_engine))];
	}
	return D3D_OK;
}

// A successful admission consumes exactly one complete legacy batch. All state
// resolution, program/pipeline creation and staging precede the atomic recorder.
bool PosixDevice9::Draw_Projected_Shadow_Geometry(
    const ProjectedShadowGpu::Descriptor *descriptors,
    unsigned count, unsigned vertices, unsigned indices)
{
    using namespace SdlGpuDirectTerrain;
    if (!Gpu || SunActive || Capture_Is_Asked() || VertexShader || PixelShader
        || FVF != (D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1)
        || RenderStates[D3DRS_FILLMODE] != D3DFILL_SOLID) return false;

    struct OwnerScope {
        const PosixDevice9 *Previous;
        explicit OwnerScope(const PosixDevice9 *owner) : Previous(ActiveOwner) { ActiveOwner = owner; }
        ~OwnerScope() { ActiveOwner = Previous; }
    };
    try {
        if (!Patches(Gpu, descriptors, count, vertices, indices)) return false;
        DrawCall call = {};
        call.Type = D3DPT_TRIANGLELIST;
        call.Indexed = true;
        call.PrimitiveCount = indices / 3;
        call.VertexCount = vertices;
        const unsigned before = DrawsRecorded;
        const OwnerScope owner(this);
        const RenderResult result = Gpu_Draw(call);
        return result == D3D_OK && DrawsRecorded != before;
    } catch (const std::bad_alloc &) {
        return false;
    } catch (ErrorCode error) {
        if (error != ERROR_OUT_OF_MEMORY) throw;
        return false;
    }
}

namespace ProjectedShadowGpu {

// Alternate/mock implementations must retain their own virtual draw dispatch.
// Even a PosixDevice9 subclass may override that behavior, so native admission
// belongs only to the concrete device created by PosixDirect3D9::CreateDevice.
static PosixDevice9 *NativeDevice(IDirect3DDevice9 *device)
{
    auto *native = dynamic_cast<PosixDevice9 *>(device);
    return native && typeid(*native) == typeid(PosixDevice9) ? native : nullptr;
}

bool Supported(IDirect3DDevice9 *device, uint64_t *generation)
{
    if (generation) *generation = 0;
    PosixDevice9 *native = NativeDevice(device);
    if (!native) return false;
    try {
        SdlGpuFrame *frame = native->Get_Gpu();
        if (!SdlGpuDirectTerrain::Prepare(frame)) return false;
        if (generation) *generation = frame->Device_Generation();
        return true;
    } catch (const std::bad_alloc &) {
        return false;
    } catch (ErrorCode error) {
        if (error != ERROR_OUT_OF_MEMORY) throw;
        return false;
    }
}

void InvalidateTerrain(IDirect3DDevice9 *device)
{
    PosixDevice9 *native = NativeDevice(device);
    if (!native || native->Get_Gpu() != SdlGpuDirectTerrain::state.Frame) return;
    // Retain storage while queued draws read it. The next installation submits
    // those readers before replacing samples, even if map addresses are reused.
    SdlGpuDirectTerrain::state.Terrain = SdlGpuDirectTerrain::state.Map = nullptr;
}

bool TerrainReady(IDirect3DDevice9 *device, const void *terrain, const void *map,
    unsigned revision, unsigned width, unsigned height)
{
    PosixDevice9 *native = NativeDevice(device);
    if (!native) return false;
    try {
        return SdlGpuDirectTerrain::Ready(native->Get_Gpu(), terrain, map, revision, width, height);
    } catch (const std::bad_alloc &) {
        return false;
    } catch (ErrorCode error) {
        if (error != ERROR_OUT_OF_MEMORY) throw;
        return false;
    }
}

bool InstallTerrain(IDirect3DDevice9 *device, const void *terrain, const void *map,
    unsigned revision, unsigned width, unsigned height,
    const float *heights, const unsigned *flips)
{
    PosixDevice9 *native = NativeDevice(device);
    if (!native) return false;
    try {
        return SdlGpuDirectTerrain::Install(native->Get_Gpu(),
            terrain, map, revision, width, height, heights, flips);
    } catch (const std::bad_alloc &) {
        // No old key can become ready after a partial allocation or write.
        SdlGpuDirectTerrain::state.Terrain = SdlGpuDirectTerrain::state.Map = nullptr;
        return false;
    } catch (ErrorCode error) {
        if (error != ERROR_OUT_OF_MEMORY) throw;
        // No old key can become ready after a partial allocation or write.
        SdlGpuDirectTerrain::state.Terrain = SdlGpuDirectTerrain::state.Map = nullptr;
        return false;
    }
}

bool Draw(IDirect3DDevice9 *device, const Descriptor *descriptors,
    unsigned count, unsigned vertices, unsigned indices)
{
    PosixDevice9 *native = NativeDevice(device);
    return native && native->Draw_Projected_Shadow_Geometry(descriptors, count, vertices, indices);
}

} // namespace ProjectedShadowGpu
