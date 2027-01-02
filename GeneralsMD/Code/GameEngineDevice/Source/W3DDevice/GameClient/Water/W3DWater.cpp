#include "Platform/WaterLegacyHooks.h"
#include "Platform/WaterCleanShore.h"
#include "Platform/WaterCleanRender.h"
/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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
// Modified 2025-2026 by Olcay Seygan for Zero Hour Reforged; see the git history.
// Modified 2026 by İlyas Akın for the macOS/Linux port; see NOTICE.md and the git history.

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: W3DWater.cpp /////////////////////////////////////////////////////////////////////////////
// Created:   Mark Wilczynski, June 2001
// Desc:      Draw reflective water surface.  Also handles drawing of waves/ripples
//			  on the surface.
///////////////////////////////////////////////////////////////////////////////////////////////////

#define SCROLL_UV

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "Common/ModManager.h"
#include "Common/ModProfile.h"
#include "Platform/SunShadow.h"
#include "Platform/RenderWaterFoam.h"
#include "Platform/ModernWaterBuild.h"
#include "GameClient/AircraftEffects.h"
#include "GameClient/WaterInteractions.h"
#include "GameClient/AircraftWaterSurface.h"
#if ZH_VULKAN_WATER
#include "Common/LogicThread.h"
#include "Common/OptionsCatalog.h"
#include "Platform/WaterFlood.h"
#include "Platform/WaterReservoir.h"
#include <future>
#include <system_error>
#include "W3DDevice/GameClient/FloodPhysics.h"
#include "W3DDevice/GameClient/W3DGrassBuffer.h"
#include "Platform/RenderTiming.h"
#endif
#include "Platform/WaterAircraftRipple.h"
#include "stdio.h"
#include <cstdlib>
#include <chrono>
#include <string>
#include "Lib/Clock.h"
#include "Platform/WaterSurfaceModel.h"
#include "Platform/ModernWaterMaterial.h"
#include "Platform/WaterRiverFlow.h"
#include "Platform/WaterPerformanceSettings.h"
#include "Platform/WaterUnderwaterClarity.h"
#include "Platform/WaterCoastalCrest.h"
#include "Platform/WaterShoreOverlay.h"
#include "Platform/WaterRotorPreparedReuse.h"
#include "Common/Errors.h"
#include "Platform/WaterShoreWork.h"
#include "Platform/WaterFoamWindow.h"
#include "Platform/WaterFoamParticlePolicy.h"
#include "Platform/WaterHullContact.h"
#include "Platform/WaterHullSections.h"
#include "Platform/WaterVesselBuoyancy.h"
#include "Platform/WaterBedMaterial.h"
#include "Platform/WaterFftGeometry.h"
#include "Platform/WaterFftSampling.h"
#include "Platform/WaterScreenReflection.h"
#if ZH_VULKAN_WATER
#include "Platform/HardwareRaySun.h"
#endif
#if ZH_VULKAN_WATER
#include "Platform/WaterPathTracing.h"
#include "Platform/WaterCaptureVisibility.h"
#include "W3DWaterPathScene.h"
#include "Platform/WaterWaveHeading.h"
#include "Platform/WaterLocalWaveField.h"
#include "Platform/WaterMovementCompatibility.h"
#include "Platform/WaterBridgeConnections.h"
#endif
#include "Platform/WaterTerrainCulling.h"
#include "Platform/WaterWaveCage.h"
#include "Platform/WaterWaveCageMesh.h"
#include "Common/ThingTemplate.h"
#include "Common/NameKeyGenerator.h"
#include "GameLogic/Object.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableInfo.h"
#include "GameClient/ParticleSys.h"
#include "W3DDevice/GameClient/Module/W3DModelDraw.h"
#include "W3DDevice/GameClient/W3DWater.h"
#include "Platform/RenderWarmup.h"
#include "W3DDevice/GameClient/HeightMap.h"
#include "W3DDevice/GameClient/TerrainSkirt.h"
#include "W3DDevice/GameClient/W3DShroud.h"
#include "W3DDevice/GameClient/WeatherParticleMath.h"
#include "W3DDevice/GameClient/W3DWaterTracks.h"
#include "W3DDevice/GameClient/W3DAssetManager.h"
#include "texture.h"
#include "assetmgr.h"
#include "rinfo.h"
#include "camera.h"
#include "scene.h"
#include "dx8wrapper.h"
#include "Platform/EngineShaderName.h"
#include "light.h"
#include "d3dx9math.h"
#include "d3d8shadertranslate.h"
#include "dx11twin.h"
#include "simplevec.h"
#include "mesh.h"
#include "meshmdl.h"
#include "hlod.h"
#include "matinfo.h"

#include "Common/GameState.h"
#include "Common/GameEngine.h"
#include "Common/GlobalData.h"
#include "Common/JobSystem.h"
#include "Common/PerfTimer.h"
#include "Common/Xfer.h"
#include "Common/GameLOD.h"

#include "GameClient/Water.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/PolygonTrigger.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/TerrainLogic.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "W3DDevice/GameClient/W3DSmoothMotion.h"
#include "W3DDevice/GameClient/W3DPoly.h"
#include "W3DDevice/GameClient/W3DScene.h"
#include "W3DDevice/GameClient/W3DCustomScene.h"

#ifdef _INTERNAL
// for occasional debugging...
//#pragma optimize("", off)
//#pragma MESSAGE("************************************** WARNING, optimization disabled for debugging purposes")
#endif

#define MIPMAP_BUMP_TEXTURE

// DEFINES ////////////////////////////////////////////////////////////////////////////////////////
#define SKYPLANE_SIZE	(384.0f*MAP_XY_FACTOR)
#define SKYPLANE_HEIGHT	(30.0f)

#define SKYBODY_TEXTURE	"TSMoonLarg.tga"
#define SKYBODY_SIZE	45.0f		//extent or radius of sky body

#define SKYBODY_X	150.0f	//location of skybody
#define SKYBODY_Y	550.0f	//location of skybody

/* in the bay
#define SKYBODY_X	120.0f			//location of skybody
#define SKYBODY_Y	75.0f			//location of skybody
*/

#define SKYBODY_HEIGHT	SKYPLANE_HEIGHT	//altitude of sky body (z-buffer disabled, so can equal sky height).

//GeForce3 water system defines
#define PATCH_SIZE 15		//number of vertices on patch edge.  Large patches may waste vertices off edge of screen.
#define PATCH_UV_TILES	42	//number of times the bump map texture is tiled across patch (must be integer!).
#define PATCH_SCALE (4.0f * MAP_XY_FACTOR)	//horizontal scale factor. Adjust this and size to get desired vertex density.
#define SEA_REFLECTION_SIZE 256		//dimensions of reflection texture
#define WATER_REFLECTION_AREA_MARGIN 0.05f	//slack around the water's screen area, so filtering at its edge reads inside it
#define SEA_BUMP_SCALE		(0.06f)		//scales the du/dv offsets stored in bump map (~ amount to perturb)
#define BUMP_SIZE (50.f)
#define REFLECTION_FACTOR 0.1f

#define PATCH_WIDTH (PATCH_SIZE-1)	//internal defines
#define PATCH_UV_SCALE	((Real)PATCH_UV_TILES/(Real)PATCH_WIDTH)	

//3D Grid Mesh Water defines.
#define WATER_MESH_OPACITY		0.5f
#define WATER_MESH_X_VERTICES	128
#define WATER_MESH_Y_VERTICES	128
#define WATER_MESH_SPACING	MAP_XY_FACTOR	//same as terrain

#ifdef USE_MESH_NORMALS
#define WATER_MESH_FVF	DX8_FVF_XYZNDUV2
typedef VertexFormatXYZNDUV2 MaterMeshVertexFormat;
#else
#define WATER_MESH_FVF	DX8_FVF_XYZDUV2
typedef VertexFormatXYZDUV2 MaterMeshVertexFormat;
#endif

#if ZH_MODERN_WATER
#if ZH_VULKAN_WATER
// Match the displayed models between simulation samples, including captures
// with several pictures per tick. The saved clock stays on integer ticks.
static float waterPictureDelay()
{
	return TheSmoothMotionActive ? (1.0f-TheSmoothMotionAlpha)/LOGICFRAMES_PER_GAME_SECOND_REAL : 0.0f;
}

static bool impactTouchesQuad(const Vector3 points[4])
{
	const auto &frame=WaterInteractions::published();
	if (!frame.crestCount) return false;
	Real x0=points[0].X,x1=x0,y0=points[0].Y,y1=y0;
	for (int i=1;i<4;++i) {
		if (points[i].Z!=points[0].Z) return false;
		x0=min(x0,points[i].X); x1=max(x1,points[i].X);
		y0=min(y0,points[i].Y); y1=max(y1,points[i].Y);
	}
	return frame.intersects(points[0].Z,x0,y0,x1,y1);
}

// Projected patches are convex, including the repeated corner of an authored triangle.
// Test actual sparse bilinear tile support, so distant tile islands cannot opt an
// unrelated polygon into the physical payload or spend its refinement budget.
static bool modernWaterRotorTouchesQuad(const AircraftWaterSurface::Snapshot &surface,
	const Vector3 points[4], uint64_t *tileMask=NULL, bool jetsOnly=false)
{
	if (tileMask) *tileMask=0;
	if (!surface.count) return false;
	const float levels[4]={points[0].Z,points[1].Z,points[2].Z,points[3].Z};
	if (!WaterProjectedMesh::HasSingleLevel(levels)) return false;
	Real minX=points[0].X,maxX=minX,minY=points[0].Y,maxY=minY;
	for (Int i=1;i<4;++i) {
		minX=min(minX,points[i].X);maxX=max(maxX,points[i].X);
		minY=min(minY,points[i].Y);maxY=max(maxY,points[i].Y);
	}
	Real fieldMinX=0,fieldMinY=0,fieldMaxX=0,fieldMaxY=0;
	if (!surface.HasBounds(points[0].Z,fieldMinX,fieldMinY,fieldMaxX,fieldMaxY)
		|| fieldMaxX<minX || fieldMinX>maxX || fieldMaxY<minY || fieldMinY>maxY) return false;
	bool touched=false;
	for (unsigned i=0;i<surface.count;++i) {
		const auto &tile=surface.tiles[i];
		if (jetsOnly && !tile.jetWake) continue;
		if (fabsf(tile.level-points[0].Z)>=.25f) continue;
		const Real halo=AircraftWaterSurface::CellSpacing*.5f;
		const Real x0=max(fieldMinX,tile.tileX*AircraftWaterSurface::TileWidth-halo);
		const Real y0=max(fieldMinY,tile.tileY*AircraftWaterSurface::TileWidth-halo);
		const Real x1=min(fieldMaxX,(tile.tileX+1)*AircraftWaterSurface::TileWidth+halo);
		const Real y1=min(fieldMaxY,(tile.tileY+1)*AircraftWaterSurface::TileWidth+halo);
		if (x1<minX || x0>maxX || y1<minY || y0>maxY) continue;
		bool separated=false;
		for (Int edge=0;edge<4;++edge) {
			const Real nx=points[edge].Y-points[(edge+1)%4].Y,ny=points[(edge+1)%4].X-points[edge].X;
			double lo=double(nx)*points[0].X+double(ny)*points[0].Y,hi=lo;
			for (Int j=1;j<4;++j) {
				const double d=double(nx)*points[j].X+double(ny)*points[j].Y;
				lo=min(lo,d);hi=max(hi,d);
			}
			const double centre=double(nx)*(x0+x1)*.5+double(ny)*(y0+y1)*.5;
			const double radius=fabs(double(nx))*(x1-x0)*.5+fabs(double(ny))*(y1-y0)*.5;
			if (centre+radius<lo || centre-radius>hi) { separated=true;break; }
		}
		if (separated) continue;
		touched=true;
		if (!tileMask) return true;
		*tileMask|=uint64_t(1)<<i;
	}
	return touched;
}
#endif
static double modernWaterProfileMilliseconds()
{
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
#endif

#if ZH_MODERN_WATER
// CPU elapsed time only: texture Lock/Unlock may wait on the driver, but these
// measurements do not isolate GPU execution. Read the opt-in once per process.
static bool modernWaterMotionProfileRequested()
{
	static const bool enabled = []() {
		const char *v = getenv("ZH_WATER_MOTION_PROFILE");
		return v && strcmp(v, "0") != 0;
	}();
	return enabled;
}
static bool modernWaterMotionProfileFrameEnabled()
{
	if (!modernWaterMotionProfileRequested())
		return false;
	struct Window {
		unsigned first = 0, last = ~0u;
		Window() {
			const char *v = getenv("ZH_WATER_MOTION_PROFILE_LOGIC");
			if (v)
				sscanf(v, "%u,%u", &first, &last);
		}
	};
	static const Window window;
	const unsigned logic = TheGameLogic ? TheGameLogic->getFrame() : 0;
	return logic >= window.first && logic <= window.last;
}
struct ModernWaterFoamProfile {
	bool enabled;
	double begin = 0, stamp = 0, mapping = 0, diagnostic = 0, vessel = 0, preview = 0, prepare = 0,
		breakup = 0, raster = 0, merge = 0, allocate = 0, lock = 0, copy = 0, unlock = 0, finalize = 0, bind = 0;
	unsigned updates = 0, uploaded = 0, allocations = 0, invalid = 0, origin = 0, scale = 0, channel = 0,
		interval = 0, rewind = 0, revision = 0, level = 0, dependencies = 0;
	unsigned lookupBuilds = 0, breakupBuilds = 0, overlapEligible = 0;
	size_t pixels = 0, samples = 0, supported = 0, overlapArea = 0, overlapSupported = 0, breakupPixels = 0,
		stagingBytes = 0, uploadBytes = 0, lockBytes = 0;
	WaterFoamHistory::Mapping requested, published;
	WaterShoreHistory::Mapping lookup;
	uint64_t lookupBuildBefore = 0, lookupBuildAfter = 0;
	explicit ModernWaterFoamProfile(bool on) : enabled(on) {
		if (on)
			begin = stamp = modernWaterProfileMilliseconds();
	}
	void Mark(double &phase) {
		if (enabled) {
			const double now = modernWaterProfileMilliseconds();
			phase += now - stamp;
			stamp = now;
		}
	}
};
#endif

// Converts a FLOAT to a DWORD for use in SetRenderState() calls
static inline UnsignedInt F2DW( float f ) { return *((UnsignedInt*)&f); }

//The Direct3D 11 copies of m_vertexBufferD3D and m_indexBufferD3D, null on a run without -dx11.
//Both members are created with CreateVertexBuffer/CreateIndexBuffer straight on the device rather
//than through DX8VertexBufferClass, so they get none of the mirroring that class does.  The wave
//grid and the mesh water share the two members and so share these two twins; whichever of the pair
//is built last owns them.
static DX11BufferTwinClass *waterVertexTwin=NULL;
static DX11BufferTwinClass *waterIndexTwin=NULL;

static void releaseWaterTwins(void)
{
#if !defined(ZH_RENDERER_SDL_GPU)
	delete waterVertexTwin;
	waterVertexTwin=NULL;
	delete waterIndexTwin;
	waterIndexTwin=NULL;
#endif
}

#define DRAW_WATER_WAKES
/// @todo: Fix clipping of objects that intersect the mirror surface
//#define CLIP_GEOMETRY_TO_PLANE	// this enables clipping of objects that intersect the mirror surfaces

// Some shader combinations that can be useful in rendering water:

// Modulate stage0 with stage1 texture.  Also modulate stage 0 with vertex color.
#define SC_DETAIL_BLEND ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE,\
	ShaderClass::SRCBLEND_SRC_ALPHA,ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_ENABLE, 	ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_ENABLE, ShaderClass::DETAILCOLOR_DETAILBLEND, ShaderClass::DETAILALPHA_DISABLE) )

// Just a z-buffer fill, nothing is written to the color buffer.
#define SC_ZFILL_BLEND ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_DISABLE, ShaderClass::SRCBLEND_ZERO, \
	ShaderClass::DSTBLEND_ONE, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::DETAILCOLOR_SCALE, ShaderClass::DETAILALPHA_DISABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_ENABLE, \
	ShaderClass::DETAILCOLOR_SCALE, ShaderClass::DETAILALPHA_DISABLE) )

// No texturing, just vertex color with vertex alpha
#define SC_ZFILL_BLENDx ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE, \
	ShaderClass::SRCBLEND_ZERO, ShaderClass::DSTBLEND_SRC_COLOR, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_DISABLE, ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_ENABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

// Modulate blended with vertex alpha modulation
#define SC_ZFILL_MODULATE_TEX ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE,\
	ShaderClass::SRCBLEND_ZERO, ShaderClass::DSTBLEND_SRC_COLOR, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_ENABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_DISABLE, ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

// Alpha blended with vertex alpha modulation
#define SC_ZFILL_ALPHA_TEX ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE,\
	ShaderClass::SRCBLEND_SRC_ALPHA, ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_DISABLE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_ENABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_DISABLE, ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

// Alpha blended with vertex alpha modulation
#define SC_OPAQUE_TEXONLY ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE,\
	ShaderClass::SRCBLEND_ONE, ShaderClass::DSTBLEND_ZERO, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_DISABLE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_ENABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_DISABLE, ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

// Alpha blended with vertex alpha modulation
#define SC_ZFILL_BLEND3 ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE,\
	ShaderClass::SRCBLEND_SRC_ALPHA, ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_ENABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_DISABLE, ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

static ShaderClass zFillAlphaShader(SC_ZFILL_BLEND3);
static ShaderClass blendStagesShader(SC_DETAIL_BLEND);

WaterRenderObjClass *TheWaterRenderObj=NULL; ///<global water rendering object

#define SAFE_RELEASE(p)      { if(p) { (p)->Release(); (p)=NULL; } }

void doSkyBoxSet(Bool startDraw)
{
	if (TheWritableGlobalData)
		TheWritableGlobalData->m_drawSkyBox = startDraw;
}

#define DONUT_SIDES	90
#define INNER_RADIUS 200.0f
#define OUTER_RADIUS 250.0f
#define TEXTURE_REPEAT_COUNT 16
#define DONUT_HEIGHT	15.0f
//#define DO_FLAT_DONUT
#define AMP_SCALE	(30.0f/120.0f)
#define WAVE_FREQ	0.3f
#define AMP_SCALE2	(10.0f/120.0f)
#define NOISE_FREQ	(2.0f*PI/WAVE_FREQ)

#define NOISE_REPEAT_FACTOR ((float)(1.0f/(16.0f)))
static const Real WATER_SCROLL_SPEED = 0.2f;
static const Real AUTHORED_FPS = 30.0f;

static Bool wireframeForDebug = 0;

//
// The Water Foam option (WaterFoam): whitecap flecks, a foam band and a soft blend where the
// water gets shallow, and the sun's shadow on the surface.  It is the D3D11 water program under a
// second name (engineshader.cpp, "water foam"); the D3D9 bytecode is the same, so -d3d9 and the
// Classic setting, which has no sun's map to take the pixel back to the world through, keep the
// plain water and its destination alpha feather.  It dresses the Classic water only: the Modern
// style draws the plain names with a text of its own, which the foam program would replace.
//
#define WATER_FOAM_CYCLE 10.0f	//swell cycles per unit of m_riverVOrigin: about eight seconds a cycle

static Bool waterFoam(void)
{
    return TheGlobalData->m_waterFoam && !ModernWater::UsesOriginalGraphics() && TheGlobalData->m_waterStyle == 0
#if ZH_VULKAN_WATER
        && DX8Wrapper::Supports_Renderer_Feature(RendererFeature::WaterFoam) && RenderWaterFoam::Ready();
#else
        && LegacyNativeRendererPresents();
#endif
}

// What the foam programs read out of the texture factor: green is the swell's phase, alpha the
// opacity deep water reaches and red the depth that reaches it over 32.  Alpha zero keeps the
// water's own alpha, which is every water body that is not feathered.
static UnsignedInt waterFoamFactor(Real riverVOrigin, Real opaqueDepth, Real deepOpacity)
{
	const Real phase = fmodf(riverVOrigin * WATER_FOAM_CYCLE, 1.0f);
	const Int depth = REAL_TO_INT(WWMath::Clamp(opaqueDepth / 32.0f, 0.0f, 1.0f) * 255.0f);
	const Int opacity = REAL_TO_INT(WWMath::Clamp(deepOpacity, 0.0f, 1.0f) * 255.0f);
	return ((UnsignedInt)opacity << 24) | ((UnsignedInt)depth << 16) | ((UnsignedInt)REAL_TO_INT(phase * 255.0f) << 8);
}

//
// The river used to get its shroud from a second pass that redrew the whole quad through
// ST_SHROUD_TEXTURE.  That pass multiplies the frame buffer by the shroud and knows nothing about
// the river's own edge alpha (m_riverAlphaEdge, stage 3), so along the banks - where the river is
// nearly transparent and the terrain underneath has already been shrouded once by the terrain pass
// - the shroud landed twice and the shore came out as a dark stripe.  In full black shroud the
// opposite showed: the river's alpha blend let a little brightness through where there should be
// none.
//
// So the shroud goes into the vertex colour instead, and the second pass goes away.  Both the
// colour and the alpha are scaled: the pixel shader multiplies the water texture by the colour and
// the additive terms (sparkles, edge glow) by the alpha, so a fully shrouded river is black rather
// than transparent.  One sample per river vertex is coarser than per-pixel, but the shroud is a
// low-resolution grid to begin with and a river carries a vertex pair per waypoint.
//
static Int applyShroudToRiverDiffuse(W3DShroud *shroud, Real x, Real y, Int diffuse)
{
	if (shroud == NULL)
		return diffuse;

	const Int cellX = REAL_TO_INT_FLOOR( x / shroud->getCellWidth() );
	const Int cellY = REAL_TO_INT_FLOOR( y / shroud->getCellHeight() );
	const Int level = shroud->getShroudLevel( cellX, cellY );	// 0 = black, 255 = clear

	if (level >= 255)
		return diffuse;

	return ((((diffuse >> 24) & 0xff) * level / 255) << 24) |
				 ((((diffuse >> 16) & 0xff) * level / 255) << 16) |
				 ((((diffuse >>  8) & 0xff) * level / 255) <<  8) |
				 (  ((diffuse        & 0xff) * level / 255)       );
}

void WaterRenderObjClass::setupJbaWaterShader(Bool aircraftHeight)
{
	if (!TheWaterTransparency->m_additiveBlend)
		DX8Wrapper::Set_Shader(ShaderClass::_PresetAlphaShader);
	else
		DX8Wrapper::Set_Shader(ShaderClass::_PresetAdditiveShader);

	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);
	m_riverTexture->Get_Filter().Set_Mag_Filter(TextureFilterClass::FILTER_TYPE_BEST);
	m_riverTexture->Get_Filter().Set_Min_Filter(TextureFilterClass::FILTER_TYPE_BEST);
	m_riverTexture->Get_Filter().Set_Mip_Mapping(TextureFilterClass::FILTER_TYPE_BEST);

//	Setting *setting=&m_settings[m_tod];	

	DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_ADD );
	if (!m_riverAlphaEdge->Is_Initialized())
		m_riverAlphaEdge->Init();
	DX8Wrapper::Set_DX8_Texture(3,m_riverAlphaEdge->Peek_D3D_Texture());	
	DX8Wrapper::Set_DX8_Texture_Stage_State(3,  D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3,  D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXCOORDINDEX, 0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXCOORDINDEX, 0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3,  D3DTSS_TEXCOORDINDEX, 1);

	Bool doSparkles = true;

	if (m_riverWaterPixelShader && doSparkles) {
		if (!m_waterSparklesTexture->Is_Initialized())
			m_waterSparklesTexture->Init();
		DX8Wrapper::Set_DX8_Texture(1,m_waterSparklesTexture->Peek_D3D_Texture());	

		if (!m_waterNoiseTexture->Is_Initialized())
			m_waterNoiseTexture->Init();
		DX8Wrapper::Set_DX8_Texture(2,m_waterNoiseTexture->Peek_D3D_Texture());	

		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);

		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
		// Two output coordinates are used.
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);	
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
		D3DXMATRIX inv;
		float det;

		Matrix4x4 curView;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);
		D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);
		D3DXMATRIX scale;

		D3DXMatrixScaling(&scale, NOISE_REPEAT_FACTOR, NOISE_REPEAT_FACTOR,1);
		D3DXMATRIX destMatrix = inv * scale;
		D3DXMatrixTranslation(&scale, m_riverVOrigin, m_riverVOrigin,0);
		destMatrix = destMatrix*scale;
		DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE2, *(Matrix4x4*)&destMatrix);

	}
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DSAMP_MINFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DSAMP_MINFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DSAMP_MINFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR );
	if (m_riverWaterPixelShader){
		DX8Wrapper::_Get_D3D_Device()->SetPixelShaderConstantF(0,   D3DXVECTOR4(REFLECTION_FACTOR, REFLECTION_FACTOR, REFLECTION_FACTOR, 1.0f), 1);
		DX8Wrapper::Set_Pixel_Shader(m_riverWaterPixelShader);
		if (waterFoam()) {
			DX8Wrapper::Set_DX8_Render_State(D3DRS_TEXTUREFACTOR, waterFoamFactor(m_riverVOrigin, 0.0f, 0.0f));
			DX8Wrapper::Set_Pixel_Shader(m_riverWaterFoamPixelShader);
		}
		setupModernWaterShader(TRUE,FALSE,FALSE,aircraftHeight);
	}
}

namespace {
struct WaterHullMesh : WaterHullPoseCache::Mesh {
	MeshModelClass *model;
};
static_assert(WaterHullPoseCache::MaxMeshes==WaterHullModel::MaxMeshes,"Hull pose snapshots share the collector bound");
static Bool CollectWaterHullMeshes(RenderObjClass *object,const Vector3 &origin,float axisX,float axisY,
	float level,float crestRise,std::vector<WaterHullMesh> &meshes,unsigned &visited,unsigned depth=0)
{
	if (!object || object->Is_Hidden() || object->Is_Animation_Hidden()) return TRUE;
	if (depth>6 || ++visited>WaterHullModel::MaxMeshes) return FALSE;
	if (object->Class_ID()==RenderObjClass::CLASSID_MESH) {
		MeshModelClass *model=static_cast<MeshClass*>(object)->Peek_Model();
		if (!model || model->Get_Flag(MeshGeometryClass::SKIN) || object->Is_Additive()) return TRUE;
		const AABoxClass &bounds=object->Get_Bounding_Box();
		if (level+crestRise<bounds.Center.Z-bounds.Extent.Z-0.01f || level>bounds.Center.Z+bounds.Extent.Z+0.01f) return TRUE;
		if (model->Get_Vertex_Count()<=0 || model->Get_Polygon_Count()<=0) return TRUE;
		const Matrix3D &matrix=object->Get_Transform();
		WaterHullMesh mesh;mesh.model=model;
		mesh.crossesMean=level>=bounds.Center.Z-bounds.Extent.Z-0.01f && level<=bounds.Center.Z+bounds.Extent.Z+0.01f;
		mesh.identity=model;mesh.vertexArray=model->Get_Vertex_Array();mesh.triangleArray=model->Get_Polygon_Array();
		mesh.vertexCount=model->Get_Vertex_Count();mesh.triangleCount=model->Get_Polygon_Count();
		AABoxClass localBounds;model->Get_Bounding_Box(&localBounds);
		const float localCenter[3]={localBounds.Center.X,localBounds.Center.Y,localBounds.Center.Z};
		const float localExtent[3]={localBounds.Extent.X,localBounds.Extent.Y,localBounds.Extent.Z};
		mesh.supportRadius=WaterHullPoseCache::SupportRadius(localCenter,localExtent);
		if(!std::isfinite(mesh.supportRadius)) return FALSE;
		for (unsigned column=0;column<4;++column) {
			const float x=matrix[0][column]-(column==3?origin.X:0.0f);
			const float y=matrix[1][column]-(column==3?origin.Y:0.0f);
			mesh.transform[0][column]=x*axisX+y*axisY;
			mesh.transform[1][column]=-x*axisY+y*axisX;
			mesh.transform[2][column]=matrix[2][column]-(column==3?level:0.0f);
			for (unsigned row=0;row<3;++row) {
				if (!std::isfinite(mesh.transform[row][column]) || std::abs(mesh.transform[row][column])>1.0e6f) return FALSE;
			}
		}
		if(!WaterHullPoseCache::Valid(mesh)) return FALSE;
		meshes.push_back(mesh);
		return TRUE;
	}
	if (object->Class_ID()==RenderObjClass::CLASSID_HLOD) {
		HLodClass *hlod=static_cast<HLodClass*>(object);
		// Retain the most detailed authored contour as visual LODs change. It is independent
		// of deck/superstructure bounds and is never used for collision or pathfinding.
		const int lod=hlod->Get_Lod_Count()-1;
		if (lod>=0) for (int i=0;i<hlod->Get_Lod_Model_Count(lod);++i)
			if (!CollectWaterHullMeshes(hlod->Peek_Lod_Model(lod,i),origin,axisX,axisY,level,crestRise,meshes,visited,depth+1)) return FALSE;
		for (int i=0;i<hlod->Get_Additional_Model_Count();++i)
			if (!CollectWaterHullMeshes(hlod->Peek_Additional_Model(i),origin,axisX,axisY,level,crestRise,meshes,visited,depth+1)) return FALSE;
		return TRUE;
	}
	const int children=object->Get_Num_Sub_Objects();
	if (children>(int)WaterHullModel::MaxMeshes) return FALSE;
	for(int i=0;i<children;++i) {
		RenderObjClass *child=object->Get_Sub_Object(i);
		const Bool ok=CollectWaterHullMeshes(child,origin,axisX,axisY,level,crestRise,meshes,visited,depth+1);
		REF_PTR_RELEASE(child);
		if (!ok) return FALSE;
	}
	return TRUE;
}
static Real WaterTerrainDepth(WorldHeightMap *map,Real x,Real y,Real level)
{
	if(!map || map->getXExtent()<2 || map->getYExtent()<2) return 0.0f;
	const Real mx=clamp(x/MAP_XY_FACTOR+map->getBorderSize(),0.0f,(Real)map->getXExtent()-1.001f);
	const Real my=clamp(y/MAP_XY_FACTOR+map->getBorderSize(),0.0f,(Real)map->getYExtent()-1.001f);
	const Int ix=(Int)mx,iy=(Int)my;const Real fx=mx-ix,fy=my-iy;
	const Real a=map->getHeight(ix,iy)*(1-fx)+map->getHeight(ix+1,iy)*fx;
	const Real b=map->getHeight(ix,iy+1)*(1-fx)+map->getHeight(ix+1,iy+1)*fx;
	return level-(a*(1-fy)+b*fy)*MAP_HEIGHT_SCALE;
}
static WaterHullModel::Point3 WaterHullPoint(const WaterHullMesh &mesh,const Vector3 &p)
{
	WaterHullModel::Point3 out;
	out.x=mesh.transform[0][0]*p.X+mesh.transform[0][1]*p.Y+mesh.transform[0][2]*p.Z+mesh.transform[0][3];
	out.y=mesh.transform[1][0]*p.X+mesh.transform[1][1]*p.Y+mesh.transform[1][2]*p.Z+mesh.transform[1][3];
	out.z=mesh.transform[2][0]*p.X+mesh.transform[2][1]*p.Y+mesh.transform[2][2]*p.Z+mesh.transform[2][3];
	return out;
}
}

void WaterRenderObjClass::clearModernWaterHulls(Bool admissions)
{
	if (admissions)
		m_modernBowAdmissions.Clear();
	for (ModernHullCache &cache : m_modernHullCache) {
		for (MeshModelClass *mesh : cache.slicedModels)
			REF_PTR_RELEASE(mesh);
		for (MeshModelClass *mesh : cache.visualModels)
			REF_PTR_RELEASE(mesh);
		REF_PTR_RELEASE(cache.model);
	}
	m_modernHullCache.clear();
	m_modernHulls.clear();
	m_modernContactHulls.clear();
	m_modernVisualHulls.clear();
	m_modernHullObjectIDs.clear();
	m_modernFoamOwners.clear();
	m_modernFoamDrawLevels.clear();
	m_modernHullSerial = 0;
	m_modernHullTraceLines = 0;
	m_modernVesselStateTraceFrame = ~0u;
	m_modernVesselStateTraceLines = 0;
	m_modernVisualHullTraceLines = 0;
}

Bool WaterRenderObjClass::modernHasHull(UnsignedInt objectID) const
{
	return std::find(m_modernHullObjectIDs.begin(), m_modernHullObjectIDs.end(), objectID)
		!= m_modernHullObjectIDs.end();
}

Bool WaterRenderObjClass::isModernFullMirror() const
{
#if ZH_VULKAN_WATER
	// The original reflection mode keeps the selective, object-only mirror. Hybrid,
	// also used if path tracing fails, admits ordinary scene models and terrain.
	return m_renderingMirror && usesModernMapWater()
		&& (m_waterReflectionMode==WaterScreenReflection::Hybrid
			|| WaterScreenReflection::IsPathTraced(m_waterReflectionMode));
#else
	return FALSE;
#endif
}

WaterFoamParticlePolicy::Vessel WaterRenderObjClass::vesselEffect(UnsignedInt objectID) const
{
#if ZH_MODERN_WATER
	if(m_modernReadsReady && usesModernMapWater() && m_trapezoidWaterPixelShader) {
		const auto found=m_modernObjectsForDraw.find(objectID);
		if(found!=m_modernObjectsForDraw.end()) return found->second.effect;
	}
#endif
	return WaterFoamParticlePolicy::Vessel::Surface;
}

void WaterRenderObjClass::markModernFoamDrawn(Real level)
{
	m_modernFoamDrawFrame=WW3D::Get_Frame_Count();
	if(std::find(m_modernFoamDrawLevels.begin(),m_modernFoamDrawLevels.end(),level)==m_modernFoamDrawLevels.end())
		m_modernFoamDrawLevels.push_back(level);
	for(ModernFoamOwner& owner:m_modernFoamOwners)
		if(owner.level==level) owner.drawn=TRUE;
}

// A landing or a change of draw state retires the emitter before its old
// particles die. Do not bring the entire classic wake back for those frames
// if the same vessel's wake is still being drawn on that plane.
Bool WaterRenderObjClass::hasModernVesselTrail(UnsignedInt objectID,Bool mirror,Bool retiring) const
{
#if ZH_MODERN_WATER
	if(!m_modernReadsReady || !usesModernMapWater() || !m_trapezoidWaterPixelShader || mirror!=m_renderingMirror)
		return FALSE;
	if(mirror) return m_pReflectionTexture && m_modernFoamHistory.HasTrail(objectID,m_reflectionLevel,retiring);
	if(m_modernFoamDrawFrame!=WW3D::Get_Frame_Count()) return FALSE;
	for(Real level:m_modernFoamDrawLevels)
		if(m_modernFoamHistory.HasTrail(objectID,level,retiring)) return TRUE;
#endif
	return FALSE;
}

Bool WaterRenderObjClass::hasModernVesselFoam(UnsignedInt objectID) const
{
#if ZH_MODERN_WATER
	return m_useModernWater && !m_renderingMirror && m_trapezoidWaterPixelShader
		&& m_modernFoamDrawFrame == WW3D::Get_Frame_Count()
		&& std::any_of(m_modernFoamOwners.begin(),m_modernFoamOwners.end(),
			[objectID](const ModernFoamOwner& owner){return owner.drawn && owner.id==objectID;});
#else
	return FALSE;
#endif
}

// The scene, its mirror and projected shadows must agree on which decorative
// surfaces to hide. Keep their simulation and collision active.
bool WaterRenderObjClass::replacesWaterOverlay(RenderObjClass *model, const Mods::Mount &mod) const
{
	if (!model) return false;
	const bool modern = usesModernMapWater();
	const char *name = model->Get_Name();
	if (mod.hideWaterModel(name, modern)) return true;
#if ZH_MODERN_WATER
	// Also suppress a second sun reflection at a ford we actually render.
	if (!modern || !m_modernFordsReady || !m_trapezoidWaterPixelShader || !m_riverWaterPixelShader) return false;
	if (!name || name[0] != 'W') return FALSE;
	const int size = WaterFord::ReflectionSize(name);
	if (!size) return FALSE;
	const DrawableInfo *info = static_cast<const DrawableInfo *>(model->Get_User_Data());
	const Drawable *draw = info ? info->m_drawable : NULL;
	if (!draw || !draw->getTemplate() || !draw->isKindOf(KINDOF_INERT) || !draw->isKindOf(KINDOF_IMMOBILE) ||
		!draw->getTemplate()->getName().startsWith("WaterPlane")) return FALSE;
	const Vector3 center = model->Get_Position();
	for (const auto &d : m_modernFords) {
		const Real x = d.centerX(), y = d.centerY();
		Real level;
		if (fabsf(center.X-x) <= size*.5f && fabsf(center.Y-y) <= size*.5f &&
			getWeatherSurfaceHeight(x,y,&level) && fabsf(level-center.Z) <= 2.f &&
			fabsf(level-.5f*(d.z+d.endZ)) <= 4.f) return TRUE;
	}
#endif
	return FALSE;
}

#if ZH_MODERN_WATER
void WaterRenderObjClass::takeWaterPolygonsForDraw(void)
{
    LOGIC_WINDOW_READ( WINDOW_TERRAIN );
    // Authored polygons and generated skirt seas share the draw vector. Retain
    // the prior synthetic tail for exact weather-cache invalidation after rebuilding it.
    const size_t oldAuthored=std::min(m_skirtSeasFirst,m_waterPolygonsForDraw.size());
    const std::vector<WaterPolygonForDraw> oldSkirtSeas(m_waterPolygonsForDraw.begin()+oldAuthored,
        m_waterPolygonsForDraw.end());
    size_t index=0;
    Bool geometryChanged=FALSE;
    for (PolygonTrigger *trigger=PolygonTrigger::getFirstPolygonTrigger();trigger;trigger=trigger->getNext()) {
        if (!trigger->isWaterArea() || trigger->getNumPoints()<1) continue;
        WaterPolygonForDraw polygon;
        polygon.center.z=0.0f;
        polygon.river=trigger->isRiver(); polygon.riverStart=trigger->getRiverStart();
        polygon.owner=reinterpret_cast<uintptr_t>(trigger);
        trigger->getCenterXY(&polygon.center); polygon.radius=trigger->getRadius();
        polygon.points.reserve(trigger->getNumPoints());
        for (Int i=0;i<trigger->getNumPoints();++i) polygon.points.push_back(*trigger->getPoint(i));
        // Exact geometry comparison: a hash collision must never leave newly flooded dust visible.
        // Replace authored entries in place, reusing the outer vector without copying their geometry.
        if (index<m_waterPolygonsForDraw.size()) {
            const WaterPolygonForDraw &old=m_waterPolygonsForDraw[index];
            polygon.riverAlong=old.riverAlong;
            if (old.river!=polygon.river || old.riverStart!=polygon.riverStart || old.points.size()!=polygon.points.size())
                geometryChanged=TRUE;
            else for (size_t i=0;i<old.points.size();++i) {
                const ICoord3D &a=old.points[i],&b=polygon.points[i];
                if (a.x!=b.x || a.y!=b.y || a.z!=b.z) { geometryChanged=TRUE; break; }
            }
            m_waterPolygonsForDraw[index]=std::move(polygon);
        } else {
            m_waterPolygonsForDraw.push_back(std::move(polygon)); geometryChanged=TRUE;
        }
        ++index;
    }
    if (index!=oldAuthored) geometryChanged=TRUE;
    m_waterPolygonsForDraw.resize(index);
#if ZH_VULKAN_WATER
    if (geometryChanged && Mods::current().family == Mods::ModFamily::ZeroHourEnhanced && WaterFftSampling::Enabled())
        WaterRiverFlow::Link(m_waterPolygonsForDraw);
#endif
    addSkirtSeas();
    const size_t skirtCount=m_waterPolygonsForDraw.size()-m_skirtSeasFirst;
    if (skirtCount!=oldSkirtSeas.size()) geometryChanged=TRUE;
    else for (size_t p=0;p<skirtCount && !geometryChanged;++p) {
        const auto &a=oldSkirtSeas[p].points;
        const auto &b=m_waterPolygonsForDraw[m_skirtSeasFirst+p].points;
        if (a.size()!=b.size()) {geometryChanged=TRUE;break;}
        for (size_t i=0;i<a.size();++i)
            if (a[i].x!=b[i].x || a[i].y!=b[i].y || a[i].z!=b[i].z) {geometryChanged=TRUE;break;}
    }
    if (geometryChanged) ++m_weatherSurfaceRevision;

	// Take bridge reads in the same logic window as the polygons. A failed
	// pathfinding layer or collapsed deck no longer represents a crossing.
	size_t count = 0;
	bool changed = false;
	if (usesModernMapWater() && TheTerrainLogic && index) {
		for (Bridge *bridge = TheTerrainLogic->getFirstBridge(); bridge; bridge = bridge->getNext()) {
			const BridgeInfo &b = *bridge->peekBridgeInfo();
			if (bridge->getLayer() <= LAYER_GROUND || bridge->getLayer() >= LAYER_WALL ||
				b.curDamageState == BODY_RUBBLE ||
				!WaterFord::InvisibleBridge(bridge->getBridgeTemplateName().str())) continue;
			WaterFord::Deck deck;
			if (!WaterFord::MakeDeck(b.fromLeft,b.fromRight,b.toLeft,deck)) continue;
			if (count == m_modernFords.size()) {
				m_modernFords.push_back(deck);
				changed = true;
			} else if (!(m_modernFords[count] == deck)) {
				m_modernFords[count] = deck;
				changed = true;
			}
			++count;
		}
	}
	if (changed || count != m_modernFords.size()) {
		m_modernFords.resize(count);
		m_modernFordsReady = FALSE;
		m_modernFordsChanged = TRUE;
	}
}


enum { SKIRT_SEA_LEFT, SKIRT_SEA_RIGHT, SKIRT_SEA_BOTTOM, SKIRT_SEA_TOP };

/** The sea past the heightmap's edge, over the land drawn there (TerrainSkirt).  Every side of a
	sea's polygon that runs along the map's border band (anywhere from the playable edge out) and faces
	out of it, of a polygon that reaches the heightmap's edge, gets strips out to the skirt's rim at the
	side's own level, only where the heightmap's edge lies under that level (addSkirtSeaRuns), and a
	corner of the heightmap with sea on past both its edges a square (addSkirtSeaCorners), as polygons
	of their own after the authored ones.  The water stopped dead in a ruler line along the edge on
	Tournament Island.  Nothing moves an authored point, so the water inside the map is the polygon's
	exactly; rivers keep their banks.  The skirt takes its sea floor from these strips alone
	(getSkirtSeaLevel), so no sea floor lies dry, and is built again when they change. */
void WaterRenderObjClass::addSkirtSeas(void)
{
	m_skirtSeasFirst = m_waterPolygonsForDraw.size();
	m_skirtRiversFirst = m_skirtSeasFirst;
	m_skirtSeaRuns.clear();
	m_skirtRivers.clear();
	if (TheGlobalData == NULL || !TheGlobalData->m_terrainSkirt)
		return;
	WorldHeightMap *map = TheTerrainRenderObject ? TheTerrainRenderObject->getMap() : NULL;
	if (map == NULL || map->getXExtent() < 2 || map->getYExtent() < 2)
		return;
	const Int SNAP = (map->getBorderSize() + 2)*MAP_XY_FACTOR;	// a point this near the heightmap's edge is in the border band
	const Int lowX = -map->getBorderSize()*MAP_XY_FACTOR, highX = (map->getXExtent() - 1 - map->getBorderSize())*MAP_XY_FACTOR;
	const Int lowY = -map->getBorderSize()*MAP_XY_FACTOR, highY = (map->getYExtent() - 1 - map->getBorderSize())*MAP_XY_FACTOR;
	const size_t authored = m_waterPolygonsForDraw.size();
	uintptr_t added = 0;
	for (size_t p = 0; p < authored; ++p) {
		if (m_waterPolygonsForDraw[p].river || m_waterPolygonsForDraw[p].points.size() < 3)
			continue;
		const std::vector<ICoord3D> points = m_waterPolygonsForDraw[p].points;
		const uintptr_t owner = m_waterPolygonsForDraw[p].owner;
		double area = 0.0;	// the strips wind the way their polygon does
		Int minX = points[0].x, maxX = points[0].x, minY = points[0].y, maxY = points[0].y;
		for (size_t i = 0; i < points.size(); ++i) {
			const ICoord3D &a = points[i], &b = points[(i + 1) % points.size()];
			area += (double)a.x*b.y - (double)b.x*a.y;
			minX = min(minX, a.x); maxX = max(maxX, a.x);
			minY = min(minY, a.y); maxY = max(maxY, a.y);
		}
		// Only a sea that reaches the heightmap's edge itself goes on past it: a lake in the border band
		// sent channels of water out through the land.
		const Bool reachesLeft = minX <= lowX + MAP_XY_FACTOR, reachesRight = maxX >= highX - MAP_XY_FACTOR;
		const Bool reachesBottom = minY <= lowY + MAP_XY_FACTOR, reachesTop = maxY >= highY - MAP_XY_FACTOR;
		const Int winding = area > 0.0 ? 1 : -1;
		for (size_t i = 0; i < points.size(); ++i) {
			const ICoord3D &a = points[i], &b = points[(i + 1) % points.size()];
			// the side's outward normal: a side facing back into the polygon (the far shore of a sea
			// along the edge) would lay a strip over the water it already has
			const Int normalX = winding*(b.y - a.y), normalY = -winding*(b.x - a.x);
			Int edge;
			if (reachesLeft && normalX < 0 && a.x <= lowX + SNAP && b.x <= lowX + SNAP) edge = SKIRT_SEA_LEFT;
			else if (reachesRight && normalX > 0 && a.x >= highX - SNAP && b.x >= highX - SNAP) edge = SKIRT_SEA_RIGHT;
			else if (reachesBottom && normalY < 0 && a.y <= lowY + SNAP && b.y <= lowY + SNAP) edge = SKIRT_SEA_BOTTOM;
			else if (reachesTop && normalY > 0 && a.y >= highY - SNAP && b.y >= highY - SNAP) edge = SKIRT_SEA_TOP;
			else continue;
			addSkirtSeaRuns(a, b, edge, winding, owner, &added);
		}
	}
	addSkirtSeaCorners(&added);
	m_skirtRiversFirst = m_waterPolygonsForDraw.size();
	if (TerrainSkirt::trailsWanted())
		addSkirtRivers(&added);
	double sum = 0.0;
	for (size_t p = m_skirtSeasFirst; p < m_waterPolygonsForDraw.size(); ++p)
		for (const ICoord3D &point : m_waterPolygonsForDraw[p].points)
			sum = sum*1.000003 + point.x*3.0 + point.y*7.0 + point.z*11.0;
	if (sum != m_skirtSeasSum) {
		m_skirtSeasSum = sum;
		TheTerrainRenderObject->invalidateSkirt();
	}
}

/** A side's strips past the heightmap's edge: one for each stretch of it over edge samples lower than
	the water, so a polygon drawn wide under dry ground (Golden Oasis' south, 7% of it wet) carries no
	sea out over the land. */
void WaterRenderObjClass::addSkirtSeaRuns(const ICoord3D &a, const ICoord3D &b, Int edge, Int winding, uintptr_t owner, uintptr_t *added)
{
	WorldHeightMap *map = TheTerrainRenderObject->getMap();
	const UnsignedByte *data = map->getDataPtr();
	if (data == NULL)
		return;
	const Int w = map->getXExtent(), h = map->getYExtent(), border = map->getBorderSize();
	const Bool alongX = edge == SKIRT_SEA_BOTTOM || edge == SKIRT_SEA_TOP;
	const Int ua = alongX ? a.x : a.y, ub = alongX ? b.x : b.y;
	if (ua == ub)
		return;
	const Int REACH = (Int)TerrainSkirt::REACH;
	const Int CELL = (Int)MAP_XY_FACTOR;
	const Int HALF_CELL = CELL/2;
	const Int lowU = min(ua, ub), highU = max(ua, ub);
	const Int first = (Int)ceilf((Real)lowU/CELL), last = (Int)floorf((Real)highU/CELL);
	const Int samples = alongX ? w : h;
	auto pointAt = [&](Int u) {
		const Real t = (Real)(u - ua)/(Real)(ub - ua);
		ICoord3D p;
		p.x = REAL_TO_INT_FLOOR(a.x + (b.x - a.x)*t + 0.5f);
		p.y = REAL_TO_INT_FLOOR(a.y + (b.y - a.y)*t + 0.5f);
		p.z = REAL_TO_INT_FLOOR(a.z + (b.z - a.z)*t + 0.5f);
		return p;
	};
	Int runStart = 0;
	Bool inRun = FALSE;
	for (Int s = first; s <= last + 1; ++s) {
		Bool wet = FALSE;
		if (s <= last) {
			const Int cell = max(0, min(samples - 1, s + border));
			const Int index = edge == SKIRT_SEA_BOTTOM ? cell : (edge == SKIRT_SEA_TOP ? (h - 1)*w + cell
				: (edge == SKIRT_SEA_LEFT ? cell*w : cell*w + w - 1));
			wet = data[index]*MAP_HEIGHT_SCALE < (Real)pointAt(s*CELL).z;
		}
		if (wet && !inRun) {
			runStart = s;
			inRun = TRUE;
		} else if (!wet && inRun) {
			inRun = FALSE;
			const Int start = max(lowU, runStart*CELL - HALF_CELL), end = min(highU, (s - 1)*CELL + HALF_CELL);
			if (end <= start)
				continue;
			const ICoord3D near0 = pointAt(start), near1 = pointAt(end);
			ICoord3D quad[4] = { near0, near1, near1, near0 };
			if (edge == SKIRT_SEA_LEFT) quad[2].x = quad[3].x = -border*CELL - REACH;
			else if (edge == SKIRT_SEA_RIGHT) quad[2].x = quad[3].x = (w - 1 - border)*CELL + REACH;
			else if (edge == SKIRT_SEA_BOTTOM) quad[2].y = quad[3].y = -border*CELL - REACH;
			else quad[2].y = quad[3].y = (h - 1 - border)*CELL + REACH;
			addSkirtSeaQuad(quad, winding, owner, added);
			SkirtSeaRun run = { edge, start, end, near0.z, near1.z, winding, owner };
			m_skirtSeaRuns.push_back(run);
		}
	}
}

/** A square past each corner of the heightmap whose two edges both carry sea on to it, at the level of
	the run along the lower edge.  Tournament Island's corners stood bare between two seas. */
void WaterRenderObjClass::addSkirtSeaCorners(uintptr_t *added)
{
	WorldHeightMap *map = TheTerrainRenderObject->getMap();
	const Int border = map->getBorderSize();
	const Int REACH = (Int)TerrainSkirt::REACH;
	const Int CELL = (Int)MAP_XY_FACTOR;
	const Int SNAP = (border + 2)*CELL;
	const Int lowX = -border*CELL, highX = (map->getXExtent() - 1 - border)*CELL;
	const Int lowY = -border*CELL, highY = (map->getYExtent() - 1 - border)*CELL;
	for (Int corner = 0; corner < 4; ++corner) {
		const Bool right = (corner & 1) != 0, top = (corner & 2) != 0;
		const SkirtSeaRun *across = NULL, *beside = NULL;	// along the bottom or top edge, and the left or right
		for (const SkirtSeaRun &run : m_skirtSeaRuns) {
			if (run.edge == (top ? SKIRT_SEA_TOP : SKIRT_SEA_BOTTOM) && (right ? run.end >= highX - SNAP : run.start <= lowX + SNAP))
				across = &run;
			if (run.edge == (right ? SKIRT_SEA_RIGHT : SKIRT_SEA_LEFT) && (top ? run.end >= highY - SNAP : run.start <= lowY + SNAP))
				beside = &run;
		}
		if (across == NULL || beside == NULL)
			continue;
		ICoord3D quad[4];
		const Int x = right ? across->end : across->start, y = top ? beside->end : beside->start;
		const Int farX = right ? highX + REACH : lowX - REACH, farY = top ? highY + REACH : lowY - REACH;
		const Int z = right ? across->endZ : across->startZ;
		quad[0].x = x;    quad[0].y = y;    quad[0].z = z;
		quad[1].x = farX; quad[1].y = y;    quad[1].z = z;
		quad[2].x = farX; quad[2].y = farY; quad[2].z = z;
		quad[3].x = x;    quad[3].y = farY; quad[3].z = z;
		addSkirtSeaQuad(quad, across->winding, across->owner, added);
	}
}

/** One strip or square as a polygon of the draw copy, wound as the polygon it came from. */
void WaterRenderObjClass::addSkirtSeaQuad(const ICoord3D quad[4], Int winding, uintptr_t owner, uintptr_t *added)
{
	WaterPolygonForDraw sea;
	sea.river = FALSE;
	sea.riverStart = 0;
	sea.owner = ~owner - (*added)++;	// no polygon's address: the bow foam keys its patches by owner
	sea.points.assign(quad, quad + 4);
	double quadArea = 0.0;
	for (Int i = 0; i < 4; ++i) {
		const ICoord3D &a = sea.points[i], &b = sea.points[(i + 1) % 4];
		quadArea += (double)a.x*b.y - (double)b.x*a.y;
	}
	if (quadArea == 0.0)
		return;
	if ((quadArea > 0.0) != (winding > 0))
		std::swap(sea.points[1], sea.points[3]);
	Real minX = 1.0e9f, minY = 1.0e9f, maxX = -1.0e9f, maxY = -1.0e9f;
	for (Int i = 0; i < 4; ++i) {
		minX = min(minX, (Real)sea.points[i].x); maxX = max(maxX, (Real)sea.points[i].x);
		minY = min(minY, (Real)sea.points[i].y); maxY = max(maxY, (Real)sea.points[i].y);
	}
	sea.center.x = 0.5f*(minX + maxX);
	sea.center.y = 0.5f*(minY + maxY);
	sea.center.z = 0.0f;
	sea.radius = 0.5f*sqrtf((maxX - minX)*(maxX - minX) + (maxY - minY)*(maxY - minY));
	m_waterPolygonsForDraw.push_back(std::move(sea));
}

/** A river whose end lies in the map's border band or past the heightmap's edge, heading out, goes on
	past the edge as a river of its own: its end row moved along its last heading out to the skirt's
	rim, turned out of the map to at least TerrainSkirt::TRAIL_LEAST_OUT, at its end's level, its flow
	texture going on from the river's own.  The water stopped dead at the heightmap's edge and the
	ground past it covered the bed.  Each is also a trail the skirt digs its bed out for (getSkirtRivers);
	the sea floor (getSkirtSeaLevel) does not read them, as it would lay its strips straight out. */
void WaterRenderObjClass::addSkirtRivers(uintptr_t *added)
{
	WorldHeightMap *map = TheTerrainRenderObject->getMap();
	const Int border = map->getBorderSize();
	const Real CELL = MAP_XY_FACTOR;
	const Real SNAP = (border + 2)*CELL;
	const Real lowX = -border*CELL, highX = (map->getXExtent() - 1 - border)*CELL;
	const Real lowY = -border*CELL, highY = (map->getYExtent() - 1 - border)*CELL;
	const size_t authored = m_skirtSeasFirst;
	for (size_t p = 0; p < authored; ++p) {
		const Int n = m_waterPolygonsForDraw[p].getNumPoints();
		const Int start = m_waterPolygonsForDraw[p].riverStart;
		// as drawRiverWater refuses a start on the last point, so a river the map never draws goes on nowhere
		if (!m_waterPolygonsForDraw[p].river || n < 4 || start < 0 || start >= n - 1)
			continue;
		const std::vector<ICoord3D> points = m_waterPolygonsForDraw[p].points;	// the vector grows below
		const uintptr_t owner = m_waterPolygonsForDraw[p].owner;
		// the flow texture's run over the river, as drawRiverWater lays it, and the Classic water's
		const Real along = WaterRiverFlow::EndPhase(m_waterPolygonsForDraw[p]);
		Real perimeter = 0.0f;
		for (Int i = 0; i < n - 1; ++i)
			perimeter += Vector2((Real)(points[i].x - points[i + 1].x), (Real)(points[i].y - points[i + 1].y)).Length();
		const Real cap = max(Vector2((Real)(points[start].x - points[start + 1].x), (Real)(points[start].y - points[start + 1].y)).Length(), 1.0f);
		const Real classicAlong = (perimeter/2 - cap)/cap;
		for (Int end = 0; end < 2; ++end) {
			Int outer, inner, nextOuter, nextInner;
			if (!TerrainSkirt::riverEndRows(n, start, end, &outer, &inner, &nextOuter, &nextInner))
				continue;
			const ICoord3D a = points[outer], b = points[inner];
			const Real cx = 0.5f*(a.x + b.x), cy = 0.5f*(a.y + b.y);
			float dx = cx - 0.5f*(points[nextOuter].x + points[nextInner].x);
			float dy = cy - 0.5f*(points[nextOuter].y + points[nextInner].y);
			float nx, ny, inside;
			TerrainSkirt::nearestSide(cx, cy, lowX, highX, lowY, highY, &nx, &ny, &inside);
			if (inside > SNAP || !TerrainSkirt::trailHeading(&dx, &dy, nx, ny))
				continue;
			const Real width = Vector2((Real)(b.x - a.x), (Real)(b.y - a.y)).Length();
			if (width < 1.0f)
				continue;
			// a river running into a sea that already goes on past the edge: its strips carry it
			if (getSkirtSeaLevel(cx + dx*2*CELL, cy + dy*2*CELL) > INVALID_WATER_HEIGHT)
				continue;
			// out to the rim past the side it leaves by
			const Real length = (inside + TerrainSkirt::REACH)/(dx*nx + dy*ny);
			ICoord3D farA = a, farB = b;
			farA.x = REAL_TO_INT_FLOOR(a.x + dx*length + 0.5f);
			farA.y = REAL_TO_INT_FLOOR(a.y + dy*length + 0.5f);
			farB.x = REAL_TO_INT_FLOOR(b.x + dx*length + 0.5f);
			farB.y = REAL_TO_INT_FLOOR(b.y + dy*length + 0.5f);
			// rows in the river's own order: from its end on out past its far end, from the rim in to its start
			WaterPolygonForDraw carried;
			carried.river = TRUE;
			carried.riverStart = 0;
			carried.owner = ~owner - (*added)++;
			carried.riverRepeat = length/width;
			if (end == 1) {
				const ICoord3D rows[4] = { b, a, farA, farB };
				carried.points.assign(rows, rows + 4);
				carried.riverAlong = along;
				carried.riverClassicAlong = classicAlong;
			} else {
				const ICoord3D rows[4] = { farB, farA, a, b };
				carried.points.assign(rows, rows + 4);
				carried.riverAlong = m_waterPolygonsForDraw[p].riverAlong-length/width;
				carried.riverClassicAlong = -length/width;
			}
			Real minX = 1.0e9f, minY = 1.0e9f, maxX = -1.0e9f, maxY = -1.0e9f;
			for (const ICoord3D &point : carried.points) {
				minX = min(minX, (Real)point.x); maxX = max(maxX, (Real)point.x);
				minY = min(minY, (Real)point.y); maxY = max(maxY, (Real)point.y);
			}
			carried.center.x = 0.5f*(minX + maxX);
			carried.center.y = 0.5f*(minY + maxY);
			carried.center.z = 0.0f;
			carried.radius = 0.5f*sqrtf((maxX - minX)*(maxX - minX) + (maxY - minY)*(maxY - minY));
			m_waterPolygonsForDraw.push_back(std::move(carried));
			TerrainSkirt::Trail trail;
			trail.x = cx;
			trail.y = cy;
			trail.dx = dx;
			trail.dy = dy;
			trail.halfWidth = 0.5f*width;
			trail.z = 0.5f*(a.z + b.z);
			trail.water = true;
			m_skirtRivers.push_back(trail);
		}
	}
}

Real WaterRenderObjClass::getSkirtSeaLevel(Real x, Real y) const
{
	Real level = INVALID_WATER_HEIGHT;
	for (size_t p = m_skirtSeasFirst; p < m_skirtRiversFirst && p < m_waterPolygonsForDraw.size(); ++p) {
		const std::vector<ICoord3D> &points = m_waterPolygonsForDraw[p].points;
		Bool inside = FALSE;	// even-odd over the strip's four sides
		for (size_t i = 0, j = points.size() - 1; i < points.size(); j = i++) {
			const Real xi = (Real)points[i].x, yi = (Real)points[i].y, xj = (Real)points[j].x, yj = (Real)points[j].y;
			if ((yi > y) != (yj > y) && x < xi + (xj - xi)*(y - yi)/(yj - yi))
				inside = !inside;
		}
		if (inside && (Real)points[0].z > level)
			level = (Real)points[0].z;
	}
	return level;
}

Real WaterRenderObjClass::getDrawnWaterLevel(Real x, Real y)
{
	Real level = INVALID_WATER_HEIGHT;
	for (size_t p = 0; p < authoredWaterPolygonCount(); ++p) {
		const WaterPolygonForDraw &polygon = m_waterPolygonsForDraw[p];
		const Real dx = x - polygon.center.x, dy = y - polygon.center.y;
		if (dx*dx + dy*dy > (polygon.radius + 1.0f)*(polygon.radius + 1.0f) || (Real)polygon.getPoint(0)->z <= level)
			continue;
		const std::vector<ICoord3D> &points = polygon.points;
		Bool inside = FALSE;	// even-odd, as getSkirtSeaLevel
		for (size_t i = 0, j = points.size() - 1; i < points.size(); j = i++) {
			const Real xi = (Real)points[i].x, yi = (Real)points[i].y, xj = (Real)points[j].x, yj = (Real)points[j].y;
			if ((yi > y) != (yj > y) && x < xi + (xj - xi)*(y - yi)/(yj - yi))
				inside = !inside;
		}
		if (inside)
			level = (Real)points[0].z;
	}
	return level;
}

void WaterRenderObjClass::takeMotionReadsForRender(void)
{
	m_modernMotionFrame=TheGameLogic ? TheGameLogic->getFrame() : 0;
	m_modernGameplayForDraw=TheGameLogic && TheGameLogic->isInGame() && !TheGameLogic->isInShellGame();
	m_modernMotionFrozen=(TheGameLogic && TheGameLogic->isGamePaused()) || (TheScriptEngine &&
		(TheScriptEngine->isTimeFrozenScript() || TheScriptEngine->isTimeFrozenDebug()));
}

// Read the active model's declarations at the render sync point. Waiting for
// a live particle would miss the first frame after a load or a state change.
static const RenderObjClass *findDeclaredHull(const Object *object, Drawable *drawable,
	WaterFoamParticlePolicy::Vessel &effect)
{
	const auto role=WaterInteractions::vesselRole(*object);
	if(role==WaterFoamParticlePolicy::Vessel::Surface) return nullptr;
	for(DrawModule **modules=drawable->getDrawModules();modules && *modules;++modules) {
		auto *draw=static_cast<W3DModelDraw*>((*modules)->getObjectDrawInterface());
		RenderObjClass *model=draw ? draw->getRenderObject() : nullptr;
		if(!model || model->Is_Hidden() || model->Is_Animation_Hidden()) continue;
		const auto *bones=draw->getCurrentParticleSysBones();
		if(!bones) continue;
		for(const auto &bone:*bones) {
			const auto *fx=bone.particleSystemTemplate;
			if(!fx || !fx->isGroundParticle()) continue;
			if(WaterFoamParticlePolicy::MatchesHull(role,fx->getName().str(),fx->getParticleTypeName().str())) {
				effect=role;
				return model;
			}
		}
	}
	return nullptr;
}

// Sample halfway to the bow and stern before the centre runs dry, so
// crossing the last wet cell doesn't cause a jump in the displayed draft.
static WaterHullContact::HullSupport hoverHullSupport(const RenderObjClass &hull,
	const Vector3 &origin,bool wet,Real level)
{
	WorldHeightMap *map=TheTerrainRenderObject->getMap();
	WaterHullContact::HullSupport support{level,wet ? WaterTerrainDepth(map,origin.X,origin.Y,level) : 0.f};
	if(support.depth>=2*WaterVesselBuoyancy::MaxHeave) return support;
	AABoxClass local;
	hull.Get_Obj_Space_Bounding_Box(local);
	for(float fraction:{-.5f,.5f}) {
		Vector3 sample;
		Matrix3D::Transform_Vector(hull.Get_Transform(),Vector3(local.Center.X+fraction*local.Extent.X,
			local.Center.Y,local.Center.Z-local.Extent.Z),&sample);
		Real water;
		if(std::isfinite(sample.X) && std::isfinite(sample.Y) &&
			TheTerrainLogic->isUnderwater(sample.X,sample.Y,&water))
			support.consider(origin.Z,water,WaterTerrainDepth(map,sample.X,sample.Y,water));
	}
	return support;
}

bool WaterRenderObjClass::ModernWaterObject::contactPlane(RenderObjClass *model,Real &plane) const
{
	plane=level;
	if(declaredHull && model!=declaredHull) return false;
	if(effect!=WaterFoamParticlePolicy::Vessel::LandingCraft) return true;
	// The ramp and cargo are separate draws. Only project the skirt.
	return (declaredHull || WaterFoamParticlePolicy::SameResource(model->Get_Name(),"AVAMPHIB")) &&
		WaterHullContact::SkirtPlane(model->Get_Transform().Get_Translation().Z,level,plane);
}

void WaterRenderObjClass::takeReadsForRender(void)
{
	// Logic owns the water tables and object values; model transforms stay on the render side
	// so the hull slice follows the same interpolated pose as the displayed vessel.
	synchronizeWaterStyle();

#if ZH_VULKAN_WATER
	synchronizeWaterReflection();
#endif
	takeWaterPolygonsForDraw();
	takeMotionReadsForRender();
	m_modernObjectsForDraw.clear();m_modernObstacles.clear();m_modernObstacleObjectIDs.clear();
	m_modernReadsReady=m_useModernWater && TheGameLogic && TheTerrainLogic &&
		TheTerrainRenderObject && TheTerrainRenderObject->getMap();

if (WaterScreenReflection::Supported() && m_waterTrackSystem) m_waterTrackSystem->takeReadsForRender();
	if (!m_modernReadsReady) {
#if ZH_VULKAN_WATER
		m_riverWakes.Clear();
		WaterInteractions::riverFords(nullptr,0);
#endif
		return;
	}
	const auto &mod = Mods::current();
	const bool modernWater = usesModernMapWater();
	const bool replaceWater = mod.replaceWaterOverlays(modernWater);
	const bool skipPlanes = replaceWater || mod.waterSummary().hide(mod.water,modernWater);
	const bool stockWater = !Mods::active() && modernWater;
	const bool enhancedWater = modernWater && mod.family == Mods::ModFamily::ZeroHourEnhanced;
#if ZH_VULKAN_WATER
	const bool riverWakes=enhancedWater && m_modernGameplayForDraw && !m_modernFords.empty() && WaterFftSampling::Enabled();
	WaterInteractions::riverFords(m_modernFords.data(),riverWakes ? unsigned(m_modernFords.size()) : 0);
	const bool sampleWakes=m_riverWakes.Begin(m_modernMotionFrame,m_modernWaveTime,riverWakes,m_modernMotionFrozen);
#endif
	for (const Object *object=TheGameLogic->getFirstObject();object;object=object->getNextObject()) {
		if (object->isDestroyed() || object->getTemplate()->isMapEffectPlane()) continue;
		// Reused reflection planes can flatten the waves even after being hidden.
		// Recognizing one does not opt another mod into Redux ship effects.
		if (skipPlanes && object->isKindOf(KINDOF_INERT) && object->isKindOf(KINDOF_IMMOBILE) &&
			!object->isKindOf(KINDOF_BRIDGE) && !object->isKindOf(KINDOF_STRUCTURE)) {
			if (Mods::isReduxWaterPlane(object->getTemplate()->getName().str())) continue;
			// Match the visibility check for renamed planes. Never drop a mixed
			// object's footprint just because one draw module is decorative.
			Drawable *drawable = object->getDrawable();
			bool overlay = false;
			for (DrawModule **modules = drawable ? drawable->getDrawModules() : nullptr; modules && *modules; ++modules) {
				auto *draw = static_cast<W3DModelDraw *>((*modules)->getObjectDrawInterface());
				auto *model = draw ? draw->getRenderObject() : nullptr;
				if (!model) continue;
				overlay = mod.hideWaterModel(model->Get_Name(),modernWater);
				if (!overlay) break;
			}
			if (overlay) continue;
		}
		if (enhancedWater && object->isKindOf(KINDOF_INERT) && object->isKindOf(KINDOF_IMMOBILE) &&
			WaterFord::EnhancedWaterHelper(object->getTemplate()->getName().str())) continue;
		const Coord3D &position=*object->getPosition();
		if (object->isKindOf(KINDOF_STRUCTURE) || object->isKindOf(KINDOF_BRIDGE) || object->isKindOf(KINDOF_IMMOBILE)) {
			const GeometryInfo &geometry=object->getGeometryInfo();
			ModernWaterObstacle obstacle;
			obstacle.position.Set(position.x,position.y,position.z);
			obstacle.radius=geometry.getBoundingCircleRadius();
			obstacle.height=geometry.getMaxHeightAbovePosition();
			obstacle.box=geometry.getGeomType()==GEOMETRY_BOX;
			obstacle.major=geometry.getMajorRadius();obstacle.minor=geometry.getMinorRadius();
			obstacle.cosine=cosf(object->getOrientation());obstacle.sine=sinf(object->getOrientation());
			if (obstacle.radius>1.0f) {
				m_modernObstacles.push_back(obstacle);
				m_modernObstacleObjectIDs.push_back((UnsignedInt)object->getID());
			}
		}
		Drawable *drawable=object->getDrawable();
		if (!drawable || drawable->isDrawableEffectivelyHidden() || drawable->getFullyObscuredByShroud()) continue;
		Real level=0.0f;
		const bool wet=TheTerrainLogic->isUnderwater(position.x,position.y,&level);
		if(!wet && !(modernWater && object->isKindOf(KINDOF_BOAT))) continue;
		ModernWaterObject read={drawable,Vector3(position.x,position.y,position.z),level,{},FALSE};
		read.boat=object->isKindOf(KINDOF_AIRCRAFT_CARRIER) || object->isKindOf(KINDOF_BOAT);
		read.vessel=!object->isKindOf(KINDOF_AIRCRAFT) && (read.boat || object->isKindOf(KINDOF_VEHICLE));
		if(read.vessel) {
			static const NameKeyType floatUpdate=NAMEKEY("FloatUpdate");
			const char *name=object->getTemplate()->getName().str();
			if(stockWater) read.effect=WaterFoamParticlePolicy::StockVessel(name);
			if(read.effect==WaterFoamParticlePolicy::Vessel::Battleship) read.boat=TRUE;
			const bool vehicle=modernWater && object->isKindOf(KINDOF_VEHICLE) && !object->isEffectivelyDead();
			const bool floats=read.boat && object->findUpdateModule(floatUpdate)!=NULL;
			if(!stockWater)
				read.effect=WaterFoamParticlePolicy::VesselFor(replaceWater,read.boat,
					object->testStatus(OBJECT_STATUS_STEALTHED),name,vehicle && floats);
			read.floating=floats && read.effect!=WaterFoamParticlePolicy::Vessel::Submerged;
			if(vehicle && !read.floating && read.effect==WaterFoamParticlePolicy::Vessel::Surface)
				read.declaredHull=findDeclaredHull(object,drawable,read.effect);
		}
		if(read.declaredHull && read.effect==WaterFoamParticlePolicy::Vessel::Battleship) {
			const auto support=hoverHullSupport(*read.declaredHull,read.position,wet,level);
			read.level=support.level;
			read.hoverDepth=support.depth;
		}
		if(!wet && !(read.hoverDepth>0)) continue;
#if ZH_VULKAN_WATER
		if (sampleWakes && wet && !read.boat && !read.floating && !read.declaredHull &&
			(read.vessel || object->isKindOf(KINDOF_INFANTRY)) && !object->isKindOf(KINDOF_AIRCRAFT) &&
			!object->getContainedBy() && !object->isEffectivelyDead() && drawable->getStealthLook()!=STEALTHLOOK_INVISIBLE &&
			WaterRiverWake::AtCrossing(m_modernFords,position.x,position.y,position.z,level)) {
			const auto &geometry=object->getGeometryInfo();
			const float width=read.vessel?std::clamp(geometry.getMinorRadius(),4.f,9.f):0.f;
			const float front=read.vessel?std::clamp(geometry.getMajorRadius()-.65f*width,0.f,14.f):0.f;
			m_riverWakes.Observe(unsigned(object->getID()),position.x,position.y,level,width,front);
		}
#endif
		const PhysicsBehavior *physics=read.vessel?object->getPhysics():NULL;
		if (physics) {
			const Coord3D &velocity=*physics->getVelocity();
			read.initialVelocity={velocity.x*LOGICFRAMES_PER_SECOND,velocity.y*LOGICFRAMES_PER_SECOND};
		}
		m_modernObjectsForDraw.emplace((UnsignedInt)object->getID(),read);
	}

#if ZH_VULKAN_WATER
	if (WaterScreenReflection::IsPathTraced(m_waterReflectionMode) ||
        (WaterPathTracing::HardwareRequested() && WaterPerformanceSettings::Applied().sceneReflections &&
            WaterPathTracing::HardwareAvailable(DX8Wrapper::_Get_D3D_Device()))) {
		if (!m_waterPathScene) {
			m_waterPathScene=new W3DWaterPathScene;
			m_waterPathSchedule.Reset();m_waterPathHasView=FALSE;
			m_waterPathCadence = {};
		}
		m_waterPathScene->takeReadsForRender(TheTerrainRenderObject);
	}
#endif
}

Real WaterRenderObjClass::vesselOffshore(const ModernWaterObject& object) const
{
	const Vector3& p=object.position;
	Real offshore=0;
	for(const auto& texture:m_modernOpticalTextures)
		if(texture.level==object.level && !texture.ocean.empty())
			offshore=max(offshore,WaterSurfaceModel::SampleOffshore(texture.ocean.data(),m_modernHeightWidth,m_modernHeightHeight,
				p.X/MAP_XY_FACTOR+m_modernHeightBorder,p.Y/MAP_XY_FACTOR+m_modernHeightBorder,MAP_XY_FACTOR).height);
	return offshore;
}

void WaterRenderObjClass::applyVesselBuoyancy()
{
	if(!m_modernReadsReady || !usesModernMapWater() || !m_trapezoidWaterPixelShader ||
		!TheTerrainRenderObject || !TheTerrainRenderObject->getMap()) return;
	const auto& swell=WaterVesselBuoyancy::RenderSwell();
	for(const auto& entry:m_modernObjectsForDraw) {
		const ModernWaterObject& object=entry.second;
		const bool carrier=object.effect==WaterFoamParticlePolicy::Vessel::Carrier;
		const bool capital=carrier || object.effect==WaterFoamParticlePolicy::Vessel::Battleship;
		const auto *list=WaterInteractions::published().listFor(entry.first);
		if(!list && !object.floating && !capital) continue;
		const Real offshore=vesselOffshore(object);
		if(!list && offshore<=.001f && !object.declaredHull) continue;
		const Real depth=WaterTerrainDepth(TheTerrainRenderObject->getMap(),object.position.X,object.position.Y,object.level);
		const Real damping=offshore*WaterSurfaceModel::TerrainDamping(depth,offshore);
		for(DrawModule **modules=object.drawable->getDrawModules();modules && *modules;++modules) {
			const auto draw=(*modules)->getObjectDrawInterface();
			if(!draw) continue;
			RenderObjClass *model=static_cast<W3DModelDraw*>(draw)->getRenderObject();
			if(!model || model->Is_Hidden() || model->Is_Animation_Hidden() ||
				(object.declaredHull && object.declaredHull!=model)) continue;
			Matrix3D shown=model->Get_Transform();
			const Vector3 pos=shown.Get_Translation(),x=shown.Get_X_Vector(),y=shown.Get_Y_Vector(),z=shown.Get_Z_Vector();
			const Real horizontal=sqrtf(x.X*x.X+x.Y*x.Y);
			// FloatUpdate's small instance rotations are Y then X. Keep heading,
			// scale and translation. Leave scripted sinking and capsizing alone.
			if(horizontal<.001f || z.Z<=0 || fabsf(x.Z)>.1f*horizontal || fabsf(y.Z)>.1f*z.Z) continue;
			if(list) {
				// Keep the module's actual descent. Only the timed fall
				// without a seabed impact needs a render-only drop.
				m_vesselTransforms.push_back({model,shown});
				shown.Rotate_Y(list->pitch);
				shown.Rotate_X(list->roll);
				shown.Adjust_Z_Translation(-list->drop);
				model->Set_Transform(shown);
				continue;
			}
			AABoxClass local;
			model->Get_Obj_Space_Bounding_Box(local);
			// Measure the level keel before the crest test. A raised hull would
			// otherwise fail that test before it could be seated in the water.
			const Real hoverDraft=object.declaredHull ? WaterVesselBuoyancy::HoverDraftCorrection(
				pos.Z-object.level+(local.Center.Z-local.Extent.Z)*z.Length(),object.hoverDepth) : 0.f;
			const AABoxClass& box=model->Get_Bounding_Box();
			if(object.level+WaterHullContact::ContactCrestCap<box.Center.Z-box.Extent.Z-hoverDraft ||
				object.level>box.Center.Z+box.Extent.Z-hoverDraft) continue;
			const Real halfLength=max(2.f,local.Extent.X*x.Length()),halfBeam=max(1.f,local.Extent.Y*y.Length());
			const Real cx=x.X/horizontal,cy=x.Y/horizontal;
			WaterSurfaceModel::Sample wave{};
			if(WaterFftSampling::Enabled()) {
				wave=swell.Sample(pos.X,pos.Y,WaterFftSampling::PhaseTime(m_modernWaveTime),cx,cy,halfLength,halfBeam);
			} else {
				wave=WaterSurfaceModel::EvaluateBlended(pos.X,pos.Y,m_modernWaveTime,{offshore,0,0});
			}
			// The immobile carrier is also an airfield. Keep its deck close to
			// the authored height and leave its independently animated parts in place.
			const auto pose=WaterVesselBuoyancy::Response(wave,cx,cy,halfLength,halfBeam,carrier ? .2f*damping : damping);
			m_vesselTransforms.push_back({model,shown});
			if(object.floating) shown.Rotate_X(-atan2f(y.Z,z.Z));
			shown.Rotate_Y((object.floating ? atan2f(x.Z,horizontal) : 0.f)+pose.pitch);
			shown.Rotate_X(pose.roll);
			shown.Adjust_Z_Translation(pose.heave-(object.floating?WaterVesselBuoyancy::DraftCorrection(pos.Z-object.level):hoverDraft));
			model->Set_Transform(shown);
		}
	}
}

void WaterRenderObjClass::restoreVesselTransforms()
{
	for(const auto& saved:m_vesselTransforms) saved.model->Set_Transform(saved.transform);
	m_vesselTransforms.clear();
}
#else
Real WaterRenderObjClass::getSkirtSeaLevel(Real, Real) const
{
	return INVALID_WATER_HEIGHT;	// no draw copy of the polygons to extend: the skirt stays land
}

Real WaterRenderObjClass::getDrawnWaterLevel(Real x, Real y)
{
	return getWaterHeight(x, y);	// no draw copy here: logic's list, as the skirt's shore read takes it
}
#endif

Bool WaterRenderObjClass::isModernWaterMirrorForOwner(UnsignedInt objectID) const
{
#if ZH_MODERN_WATER
	if(!m_useModernWater || !m_renderingMirror || m_waterType!=WATER_TYPE_0_TRANSLUCENT || !m_trapezoidWaterPixelShader ||
		!m_pReflectionTexture || !m_modernReadsReady) return FALSE;
	const auto found=m_modernObjectsForDraw.find(objectID);
	if(found==m_modernObjectsForDraw.end()) return FALSE;
	Drawable *drawable=found->second.drawable;
	const Real level=found->second.level;
	if(drawable->isDrawableEffectivelyHidden() || drawable->getFullyObscuredByShroud() ||
		!WaterFoamParticlePolicy::SameMirrorSurface(true,true,level,m_reflectionLevel)) return FALSE;
	for(DrawModule **modules=drawable->getDrawModules();modules && *modules;++modules) {
		const ObjectDrawInterface *draw=(*modules)->getObjectDrawInterface();
		if(!draw) continue;
		RenderObjClass *model=((W3DModelDraw*)draw)->getRenderObject();
		if(!model || model->Is_Hidden() || model->Is_Animation_Hidden()) continue;
		const AABoxClass &bounds=model->Get_Bounding_Box();
		float plane;
		if(!found->second.contactPlane(model,plane)) continue;
		const float reach=found->second.boat?WaterHullContact::ContactCrestCap:0.f;
		if(plane+reach>=bounds.Center.Z-bounds.Extent.Z-0.1f && plane<=bounds.Center.Z+bounds.Extent.Z+0.1f) return TRUE;
	}
#endif
	return FALSE;
}

Real WaterRenderObjClass::modernHullDamping(Real x,Real y,Real level) const
{
	Real damping=1.0f;
	for (size_t i=0;i<m_modernHulls.size();++i) damping=min(damping,WaterHullModel::Damping(m_modernHulls[i],x,y,level));
	return damping;
}

void WaterRenderObjClass::updateModernWaterHulls(void)
{
#if ZH_MODERN_WATER
	m_modernHulls.clear();
	m_modernContactHulls.clear();
	m_modernVisualHulls.clear();
	m_modernHullObjectIDs.clear();
	m_modernFoamOwners.clear();
	if (!m_modernReadsReady || !TheTerrainRenderObject || !TheTerrainRenderObject->getMap()) {
		clearModernWaterHulls();clearModernWaterFoam();return;
	}
	++m_modernHullSerial;
	const Bool visualContact=WaterHullVisual::Enabled();
	const UnsignedInt motionFrame=m_modernMotionFrame;
	const Bool motionFrozen=m_modernMotionFrozen;
	// Opt-in evidence of the actual displayed transform; never drives water or simulation.
	const char *stateTraceOption=getenv("ZH_WATER_VESSEL_STATE_TRACE");
	const UnsignedInt renderFrame=WW3D::Get_Frame_Count();
	const Bool traceWakes=WaterFoamParticlePolicy::SameResource(stateTraceOption,"wakes");
	const Bool traceVesselState=(traceWakes || WaterFoamParticlePolicy::SameResource(stateTraceOption,"1")) &&
		!m_renderingMirror && m_modernVesselStateTraceLines<4096 && m_modernVesselStateTraceFrame!=renderFrame;
	if(traceVesselState) m_modernVesselStateTraceFrame=renderFrame;
	unsigned stateTraceRows=0;
	struct Candidate { UnsignedInt objectID; const ModernWaterObject *object; RenderObjClass *model; Real level,score,samplePhase,crestRise,contactPlane; Bool influenceVisible; };
	m_modernFoamHistory.Advance(m_modernWaveTime);
	std::vector<Candidate> candidates;
	for (const auto &entry:m_modernObjectsForDraw) {
		const ModernWaterObject &object=entry.second;
		if (!object.vessel) continue;
		if(object.effect==WaterFoamParticlePolicy::Vessel::Submerged) {
			// Retire the emitter but keep its deposited foam. The mod's submerged
			// bubble trail is independent of the surface replacement.
			m_modernFoamHistory.Observe(entry.first,{},m_modernWaveTime,false);
			if(traceVesselState && !traceWakes && stateTraceRows<8 && m_modernVesselStateTraceLines<4096) {
				fprintf(stderr,"water-vessel-submerged: frame=%u object=%u\n",unsigned(motionFrame),unsigned(entry.first));
				++stateTraceRows;++m_modernVesselStateTraceLines;
			}
			continue;
		}
		Drawable *drawable=object.drawable;
		if (drawable->isDrawableEffectivelyHidden() || drawable->getFullyObscuredByShroud()) continue;
		const Vector3 &position=object.position;
		const Real level=object.level;
		const Real localOffshore=vesselOffshore(object);
		// Swell fades out before the shoreline. A wet hover hull still
		// displaces water there even when its wave response reaches zero.
		const bool skirt=object.effect==WaterFoamParticlePolicy::Vessel::LandingCraft;
		if (localOffshore<=0.001f && !skirt && !object.declaredHull) continue;
		const Real terrainDepth=WaterTerrainDepth(TheTerrainRenderObject->getMap(),position.X,position.Y,level);
		const Real crestRise=WaterHullContact::ReachableCrest(terrainDepth,WaterSurfaceModel::TerrainDamping(terrainDepth,localOffshore));
		for (DrawModule **modules=drawable->getDrawModules();modules && *modules;++modules) {
			const ObjectDrawInterface *draw=(*modules)->getObjectDrawInterface();
			if (!draw) continue;
			// All W3D object draw interfaces are W3DModelDraw implementations (also used by
			// projected shadows and ghost snapshots); use the displayed, interpolated transform.
			W3DModelDraw *modelDraw=(W3DModelDraw*)draw;
			RenderObjClass *model=modelDraw->getRenderObject();
			// Scene visibility culls the hull itself, but an offscreen vessel can still disturb
			// visible water. Keep explicit visibility/shroud exclusions, then cull its influence.
			if (!model || model->Is_Hidden() || model->Is_Animation_Hidden()) continue;
			const AABoxClass &bounds=model->Get_Bounding_Box();
			float plane;
			if(!object.contactPlane(model,plane)) continue;
			if (plane+((object.boat||skirt)?crestRise:0.0f)<bounds.Center.Z-bounds.Extent.Z-0.01f ||
				plane>bounds.Center.Z+bounds.Extent.Z+0.01f) continue;
			AABoxClass influence=bounds;
			influence.Extent.X+=122.0f;influence.Extent.Y+=122.0f;
			influence.Extent.Z+=WaterSurfaceModel::MaxDisplacement;
			const Bool influenceVisible=!m_modernRenderCamera || !m_modernRenderCamera->Cull_Box(influence);
			const Real dx=bounds.Center.X-m_modernCamera.X,dy=bounds.Center.Y-m_modernCamera.Y;
			const Real radius=sqrtf(bounds.Extent.X*bounds.Extent.X+bounds.Extent.Y*bounds.Extent.Y);
			const Real score=max(0.0f,sqrtf(dx*dx+dy*dy)-radius);
			Candidate candidate={entry.first,&object,model,level,score,modelDraw->clientOnly_getRenderMotionSamplePhase(),crestRise,plane,influenceVisible};
			size_t insert=0;
			while(insert<candidates.size() && (candidates[insert].score<score ||
				(candidates[insert].score==score && candidates[insert].objectID<entry.first))) ++insert;
			if (insert<WaterFoamHistory::MaxEmitters) {
				candidates.insert(candidates.begin()+insert,candidate);
				if(candidates.size()>WaterFoamHistory::MaxEmitters) candidates.pop_back();
			}
			break;
		}
	}
	for (const Candidate &candidate:candidates) {
		const Matrix3D &matrix=candidate.model->Get_Transform();
		const Vector3 origin=matrix.Get_Translation();
		float axisX=matrix[0][0],axisY=matrix[1][0],axisLength=sqrtf(axisX*axisX+axisY*axisY);
		if (!(axisLength>0.0001f)) continue;
		axisX/=axisLength;axisY/=axisLength;
		std::vector<WaterHullMesh> meshes;unsigned visited=0;
		if (!CollectWaterHullMeshes(candidate.model,origin,axisX,axisY,candidate.contactPlane,candidate.crestRise,meshes,visited)) continue;
		size_t slot=0;
		for (;slot<m_modernHullCache.size();++slot)
			if(m_modernHullCache[slot].model==candidate.model && m_modernHullCache[slot].objectID==(UnsignedInt)candidate.objectID) break;
		if (slot==m_modernHullCache.size()) {
			if (slot==WaterHullModel::MaxCacheEntries) {
				slot=0;
				for(size_t i=1;i<m_modernHullCache.size();++i) if(m_modernHullCache[i].lastUse<m_modernHullCache[slot].lastUse) slot=i;
				for(MeshModelClass *mesh:m_modernHullCache[slot].slicedModels) REF_PTR_RELEASE(mesh);
				for(MeshModelClass *mesh:m_modernHullCache[slot].visualModels) REF_PTR_RELEASE(mesh);
				REF_PTR_RELEASE(m_modernHullCache[slot].model);
				m_modernHullCache[slot]=ModernHullCache();
			} else m_modernHullCache.push_back(ModernHullCache());
			m_modernHullCache[slot].model=candidate.model;candidate.model->Add_Ref();
			m_modernHullCache[slot].objectID=(UnsignedInt)candidate.objectID;
		}
		ModernHullCache &cache=m_modernHullCache[slot];cache.lastUse=m_modernHullSerial;
		if(!cache.poses.Reusable(meshes,candidate.crestRise)) {
			cache.polygon=WaterHullModel::Polygon();cache.contact=WaterHullModel::Polygon();
			std::vector<WaterHullModel::Point> points,contactPoints;unsigned triangles=0,contactTriangles=0;Bool valid=TRUE,contactValid=TRUE;
			for(const WaterHullMesh &mesh:meshes) {
				const unsigned count=mesh.model->Get_Polygon_Count();
				// Contact-only meshes cannot consume the independent mean-waterline budget.
				if(mesh.crossesMean && valid) {
					if(count>WaterHullModel::MaxSliceTriangles-triangles) valid=FALSE;
					else triangles+=count;
				}
				if(contactValid) {
					if(count>WaterHullModel::MaxSliceTriangles-contactTriangles) contactValid=FALSE;
					else contactTriangles+=count;
				}
				if(!valid && !contactValid) break;
				if((!mesh.crossesMean || !valid) && !contactValid) continue;
				const Vector3 *vertices=mesh.model->Get_Vertex_Array();
				const TriIndex *indices=mesh.model->Get_Polygon_Array();
				for(unsigned i=0;i<count;++i) {
					const TriIndex &t=indices[i];
					if(t[0]>=mesh.model->Get_Vertex_Count() || t[1]>=mesh.model->Get_Vertex_Count() || t[2]>=mesh.model->Get_Vertex_Count()) {
						if(mesh.crossesMean) valid=FALSE;
						contactValid=FALSE;break;
					}
					const WaterHullModel::Point3 a=WaterHullPoint(mesh,vertices[t[0]]),b=WaterHullPoint(mesh,vertices[t[1]]),c=WaterHullPoint(mesh,vertices[t[2]]);
					if(mesh.crossesMean && valid && !WaterHullModel::SliceTriangle(a,b,c,points)) valid=FALSE;
					if(contactValid && !WaterHullContact::ProjectTriangle(a,b,c,candidate.crestRise,contactPoints)) contactValid=FALSE;
				}
				if(!valid && !contactValid) break;
			}
			if(valid) cache.polygon=WaterHullModel::BuildPolygon(points);
			if(contactValid) cache.contact=WaterHullModel::BuildPolygon(contactPoints);
			// Keep exactly the poses that produced these contours, including an empty result.
			// Retained children prevent identity reuse when an HLOD replaces its mesh assets.
			for(MeshModelClass *mesh:cache.slicedModels) REF_PTR_RELEASE(mesh);
			cache.slicedModels.clear();
			if(cache.slicedModels.capacity()<meshes.size()) cache.slicedModels.reserve(meshes.size());
			for(const WaterHullMesh &mesh:meshes) { mesh.model->Add_Ref();cache.slicedModels.push_back(mesh.model); }
			cache.poses.Store(meshes,candidate.crestRise);
			if (getenv("ZH_WATER_HULL_TRACE") && m_modernHullTraceLines<64) {
				if(m_modernHullTraceLines==0) {
					const Coord3D &sun=TheGlobalData->m_terrainLightPos[0];const RGBColor &colour=TheGlobalData->m_terrainDiffuse[0];
					const RGBColor &ambient=TheGlobalData->m_terrainAmbient[0];
					fprintf(stderr,"water-hull-light: sun=(%.5f,%.5f,%.5f) colour=(%.5f,%.5f,%.5f) ambient=(%.5f,%.5f,%.5f) camera=(%.2f,%.2f,%.2f)\n",
						-sun.x,-sun.y,-sun.z,colour.red,colour.green,colour.blue,ambient.red,ambient.green,ambient.blue,m_modernCamera.X,m_modernCamera.Y,m_modernCamera.Z);
					for(Int lightIndex=1;lightIndex<min(3,TheGlobalData->m_numGlobalLights);++lightIndex) {
						const Coord3D &fill=TheGlobalData->m_terrainLightPos[lightIndex];
						const RGBColor &diffuse=TheGlobalData->m_terrainDiffuse[lightIndex];
						fprintf(stderr,"water-hull-fill: index=%d count=%d direction=(%.5f,%.5f,%.5f) colour=(%.5f,%.5f,%.5f)\n",
							lightIndex,TheGlobalData->m_numGlobalLights,-fill.x,-fill.y,-fill.z,diffuse.red,diffuse.green,diffuse.blue);
					}
				}
				fprintf(stderr,"water-hull: object=%u model=%s meshes=%u triangles=%u vertices=%u error=%.4f level=%.3f origin=(%.2f,%.2f,%.2f)\n",
					unsigned(candidate.objectID),candidate.model->Get_Name(),unsigned(meshes.size()),triangles,
					cache.polygon.count,cache.polygon.error,candidate.level,origin.X,origin.Y,origin.Z);
				++m_modernHullTraceLines;
			}
			cache.forwardSign=1.0f;
			const int bow=candidate.model->Get_Bone_Index("BOWWAKE"),stern=candidate.model->Get_Bone_Index("PROPELLERWAKE");
			if(bow>0 && stern>0) {
				const Vector3 direction=candidate.model->Get_Bone_Transform(bow).Get_Translation()-candidate.model->Get_Bone_Transform(stern).Get_Translation();
				cache.forwardSign=direction.X*axisX+direction.Y*axisY<0.0f?-1.0f:1.0f;
			} else if(cache.polygon.count>=3) {
				// Assets without wake bones use the narrower end of their actual waterline.
				float minX=1.0e30f,maxX=-1.0e30f;
				for(unsigned i=0;i<cache.polygon.count;++i) {minX=min(minX,cache.polygon.points[i].x);maxX=max(maxX,cache.polygon.points[i].x);}
				float leftMin=1.0e30f,leftMax=-1.0e30f,rightMin=1.0e30f,rightMax=-1.0e30f;
				const float band=(maxX-minX)*0.2f;
				for(unsigned i=0;i<cache.polygon.count;++i) {
					const WaterHullModel::Point p=cache.polygon.points[i];
					if(p.x<minX+band) {leftMin=min(leftMin,p.y);leftMax=max(leftMax,p.y);}
					if(p.x>maxX-band) {rightMin=min(rightMin,p.y);rightMax=max(rightMax,p.y);}
				}
				if(leftMax-leftMin<rightMax-rightMin) cache.forwardSign=-1.0f;
			}
		}
		const bool skirt=candidate.object->effect==WaterFoamParticlePolicy::Vessel::LandingCraft;
		const auto *waterline=WaterHullContact::Waterline(cache.polygon,cache.contact,candidate.object->boat || skirt);
		if(traceVesselState && (!traceWakes || skirt) && stateTraceRows<8 && m_modernVesselStateTraceLines<4096) {
			const AABoxClass &bounds=candidate.model->Get_Bounding_Box();
			// Model names normally contain only asset identifiers. Bound and sanitize the
			// diagnostic string so malformed names cannot create JSON/log injection.
			char modelName[129];unsigned nameLength=0;const char *sourceName=candidate.model->Get_Name();
			while(sourceName && nameLength<128 && sourceName[nameLength]) {
				const unsigned char c=(unsigned char)sourceName[nameLength];
				modelName[nameLength++]=(c>=32 && c<127 && c!='"' && c!='\\')?char(c):'_';
			}
			modelName[nameLength]='\0';
			fprintf(stderr,"water-vessel-state: {\"render\":%u,\"frame\":%u,\"object\":%u,\"model\":\"%s\",\"level\":%.6g,\"origin\":[%.6g,%.6g,%.6g],\"bounds\":[[%.6g,%.6g,%.6g],[%.6g,%.6g,%.6g]],\"axis\":[%.6g,%.6g],\"mean\":[",
				unsigned(renderFrame),unsigned(motionFrame),unsigned(candidate.objectID),modelName,candidate.level,
				origin.X,origin.Y,origin.Z,bounds.Center.X-bounds.Extent.X,bounds.Center.Y-bounds.Extent.Y,bounds.Center.Z-bounds.Extent.Z,
				bounds.Center.X+bounds.Extent.X,bounds.Center.Y+bounds.Extent.Y,bounds.Center.Z+bounds.Extent.Z,axisX,axisY);
			for(unsigned i=0;i<cache.polygon.count && i<WaterHullModel::MaxVertices;++i)
				fprintf(stderr,"%s[%.6g,%.6g]",i?",":"",cache.polygon.points[i].x,cache.polygon.points[i].y);
			fprintf(stderr,"],\"contact\":[");
			for(unsigned i=0;i<cache.contact.count && i<WaterHullModel::MaxVertices;++i)
				fprintf(stderr,"%s[%.6g,%.6g]",i?",":"",cache.contact.points[i].x,cache.contact.points[i].y);
			fprintf(stderr,"],\"waterline\":\"%s\"}\n",!waterline?"none":waterline==&cache.contact?"contact":"mean");
			++stateTraceRows;++m_modernVesselStateTraceLines;
		}
		if(!waterline) continue;
		const WaterVesselMotion::Point initialVelocity=candidate.object->initialVelocity;
		const WaterVesselMotion::State previousMotion=cache.motion;
		const WaterVesselMotion::Point velocity=WaterVesselMotion::Update(cache.motion,{origin.X,origin.Y},
			candidate.level,motionFrame,motionFrozen,initialVelocity,float(LOGICFRAMES_PER_SECOND),candidate.samplePhase);
		auto packHull=[&](const WaterHullModel::Polygon &polygon,WaterHullModel::Hull &hull,float sign)->Bool {
			if(polygon.count<3) return FALSE;
			float minX=1.0e30f,maxX=-1.0e30f,minY=1.0e30f,maxY=-1.0e30f;
			for(unsigned i=0;i<polygon.count;++i) {
				const WaterHullModel::Point p=polygon.points[i];
				minX=min(minX,p.x);maxX=max(maxX,p.x);minY=min(minY,p.y);maxY=max(maxY,p.y);
			}
			if(maxX-minX<2.0f || maxY-minY<1.0f) return FALSE;
			const float centerX=(minX+maxX)*0.5f,centerY=(minY+maxY)*0.5f;
			hull.data[0][0]=origin.X+axisX*centerX-axisY*centerY;hull.data[0][1]=origin.Y+axisY*centerX+axisX*centerY;
			hull.data[0][2]=candidate.level;hull.data[0][3]=float(polygon.count);
			hull.data[1][0]=axisX*sign;hull.data[1][1]=axisY*sign;
			hull.data[1][2]=(maxX-minX)*0.5f;hull.data[1][3]=(maxY-minY)*0.5f;
			hull.data[2][0]=velocity.x;hull.data[2][1]=velocity.y;
			hull.data[2][2]=float((unsigned(candidate.objectID)*2654435761U)&65535U)/65535.0f;
			hull.data[2][3]=sqrtf(hull.data[1][2]*hull.data[1][2]+hull.data[1][3]*hull.data[1][3]);
			hull.data[3][0]=-hull.data[1][2];hull.data[3][2]=hull.data[1][2];
			float sternY=0.0f,bowY=0.0f;unsigned sternCount=0,bowCount=0;
			for(unsigned i=0;i<WaterHullModel::MaxVertices;++i) {
				const WaterHullModel::Point p=polygon.points[min(i,polygon.count-1)];
				hull.data[4+i/2][(i%2)*2]=(p.x-centerX)*sign;
				hull.data[4+i/2][(i%2)*2+1]=(p.y-centerY)*sign;
				if(i<polygon.count) {
					const float localX=(p.x-centerX)*sign,localY=(p.y-centerY)*sign;
					if(localX<-hull.data[1][2]+0.5f) {sternY+=localY;++sternCount;}
					if(localX>hull.data[1][2]-0.5f) {bowY+=localY;++bowCount;}
				}
			}
			hull.data[3][1]=sternCount?sternY/sternCount:0.0f;
			hull.data[3][3]=bowCount?bowY/bowCount:0.0f;
			return TRUE;
		};
		WaterHullModel::Hull hull,contactHull;
		if(!packHull(*waterline,hull,cache.forwardSign)) continue;
		// The displayed model axis is stable through pitch/roll. A sliced narrow-end
		// heuristic can reverse on a keel sliver; actual velocity selects contact ends.
		if(!packHull(cache.contact,contactHull,1.0f)) packHull(*waterline,contactHull,1.0f);
		// Keep deposition independent of the eight nearest hulls sent to the shader. Visible
		// vessels outside the camera still leave history in world space, subject to a fixed bound.
		const double motionDt=(double(motionFrame)-previousMotion.frame+candidate.samplePhase-previousMotion.phase)/LOGICFRAMES_PER_SECOND;
		const double motionDx=origin.X-previousMotion.position.x,motionDy=origin.Y-previousMotion.position.y;
		const Bool resetMotion=!previousMotion.initialized || (motionFrame<previousMotion.frame || candidate.level!=previousMotion.level ||
			motionDx*motionDx+motionDy*motionDy>pow(max(32.0,250.0*max(0.0,motionDt)),2.0));
		const WaterFoamHistory::Point motionPosition={origin.X,origin.Y};
		m_modernFoamHistory.Observe((UnsignedInt)candidate.objectID,contactHull,m_modernWaveTime,TRUE,resetMotion,&motionPosition);
		if(!candidate.influenceVisible) continue;
		// A visible boat still contributes its wake outside the eight detailed
		// slots. Changing camera priority must not re-enable its legacy rings.
		const bool detailed=m_modernHulls.size()<WaterHullModel::MaxHulls;
		if(detailed || candidate.object->boat || skirt)
			m_modernFoamOwners.push_back({candidate.objectID,candidate.level,FALSE});
		if(detailed) {
			WaterHullVisual::Packet visualPacket={};
			if(visualContact && !skirt) {
				// A separate cache keeps the mean-water clearance, pressure and history unchanged.
				// Only the eight admitted shader hulls collect full reachable visual geometry.
				const float bound=WaterFftGeometry::MaxVerticalDisplacement;
				std::vector<WaterHullMesh> visualMeshes;unsigned visualVisited=0;
				const Bool complete=CollectWaterHullMeshes(candidate.model,origin,axisX,axisY,
					candidate.level-bound,2.0f*bound,visualMeshes,visualVisited);
				const Bool reusable=complete && cache.visualPoses.Reusable(visualMeshes,2.0f*bound,0.0);
				if(!complete) {
					cache.visual=WaterHullVisual::Packet();cache.visualPoses.Clear();
					for(MeshModelClass *mesh:cache.visualModels) REF_PTR_RELEASE(mesh);
					cache.visualModels.clear();
				} else if(!reusable) {
					WaterHullSections::Builder builder(bound,candidate.object->boat);
					Bool valid=TRUE;unsigned inspected=0;
					for(const WaterHullMesh &mesh:visualMeshes) {
						const unsigned count=mesh.model->Get_Polygon_Count();
						if(count>WaterHullModel::MaxSliceTriangles-inspected) {valid=FALSE;break;}
						inspected+=count;
						const Vector3 *vertices=mesh.model->Get_Vertex_Array();
						const TriIndex *indices=mesh.model->Get_Polygon_Array();
						for(unsigned ti=0;ti<count;++ti) {
							const TriIndex &triangle=indices[ti];
							if(triangle[0]>=mesh.vertexCount || triangle[1]>=mesh.vertexCount || triangle[2]>=mesh.vertexCount) {valid=FALSE;break;}
							WaterHullVisual::Point3 p[3];
							for(unsigned vi=0;vi<3;++vi) {
								const auto q=WaterHullPoint(mesh,vertices[triangle[vi]]);
								p[vi]={q.x,q.y,q.z-bound};
							}
							if(!builder.AddTriangle(p[0],p[1],p[2])) {valid=FALSE;break;}
						}
						if(!valid) break;
					}
					cache.visual=WaterHullVisual::Packet();
					if(valid) builder.Finish(cache.visual);
					// Keep the exact packet or its complete set of lower-hull sections.
					// Exact poses are required because nearly tangent slices amplify small motion.
					for(MeshModelClass *mesh:cache.visualModels) REF_PTR_RELEASE(mesh);
					cache.visualModels.clear();cache.visualModels.reserve(visualMeshes.size());
					for(const WaterHullMesh &mesh:visualMeshes) {mesh.model->Add_Ref();cache.visualModels.push_back(mesh.model);}
					cache.visualPoses.Store(visualMeshes,2.0f*bound);
				}
				const float deltaX=contactHull.data[0][0]-origin.X,deltaY=contactHull.data[0][1]-origin.Y;
				WaterHullVisual::Reframe(cache.visual,deltaX*axisX+deltaY*axisY,
					-deltaX*axisY+deltaY*axisX,visualPacket);
				if(getenv("ZH_WATER_HULL_TRACE") && !m_renderingMirror && m_modernVisualHullTraceLines<128 &&
					cache.visualTraceFrame!=motionFrame && (m_modernVisualHullTraceLines<8 || motionFrame%30==0)) {
					fprintf(stderr,"water-hull-visual: frame=%u object=%u slot=%u complete=%d reused=%d vertices=%.0f triangles=%.0f radius=%.5f valid=%.0f\n",
						unsigned(motionFrame),unsigned(candidate.objectID),unsigned(m_modernHulls.size()),int(complete),int(reusable),
						visualPacket.metadata[0],visualPacket.metadata[1],visualPacket.metadata[2],visualPacket.metadata[3]);
					++m_modernVisualHullTraceLines;
					cache.visualTraceFrame=motionFrame;
				}
			}
			if(visualContact) m_modernVisualHulls.push_back(visualPacket);
			// Diagnostic only. Insert inside the selected-hull branch, before m_modernHulls.push_back.
			// Every traversal and output is opt-in and bounded. No rendering/simulation data is mutated.
			const char *meshTraceOption=getenv("ZH_WATER_CONTACT_MESH_DUMP");
			if(meshTraceOption && meshTraceOption[0]=='1' && meshTraceOption[1]=='\0' && !m_renderingMirror) {
			    auto auditUnsigned=[](const char *&s,unsigned &value)->bool {
			        if(!s || *s<'0' || *s>'9') return false;
			        value=0;
			        while(*s>='0' && *s<='9') {
			            if(value>100000000U) return false;
			            value=value*10+unsigned(*s++-'0');
			        }
			        return true;
			    };
			    const char *frameList=getenv("ZH_WATER_CONTACT_MESH_FRAMES");
			    if(!frameList) frameList="201,381";
			    bool wantedFrame=false,validOptions=true;unsigned frameCount=0;
			    while(*frameList && validOptions) {
			        unsigned requested=0;
			        validOptions=++frameCount<=8 && auditUnsigned(frameList,requested);
			        wantedFrame=wantedFrame || (validOptions && requested==motionFrame);
			        if(validOptions && *frameList==',') { ++frameList;if(!*frameList) validOptions=false; }
			        else if(*frameList) validOptions=false;
			    }
			    const char *objectOption=getenv("ZH_WATER_CONTACT_MESH_OBJECT");
			    unsigned requestedObject=0;bool wantedObject=true;
			    if(objectOption) {
			        validOptions=validOptions && auditUnsigned(objectOption,requestedObject) && !*objectOption;
			        wantedObject=requestedObject==unsigned(candidate.objectID);
			    }
			    struct AuditKey { unsigned frame,object; };
			    static AuditKey emitted[64];static unsigned emittedCount=0;
			    bool seen=false;
			    for(unsigned i=0;i<emittedCount;++i)
			        seen=seen || (emitted[i].frame==motionFrame && emitted[i].object==unsigned(candidate.objectID));
			    if(validOptions && wantedFrame && wantedObject && !seen && emittedCount<64) {
			        emitted[emittedCount++]={unsigned(motionFrame),unsigned(candidate.objectID)};
			        // This diagnostic collector's temporary Z origin is mean-V. Restore mean-relative Z
			        // explicitly below. The existing cached collector and every production packet stay intact.
			        const float auditV=WaterFftGeometry::MaxVerticalDisplacement;
			        std::vector<WaterHullMesh> auditMeshes;unsigned auditVisited=0;
			        bool complete=CollectWaterHullMeshes(candidate.model,origin,axisX,axisY,
			            candidate.level-auditV,2.0f*auditV,auditMeshes,auditVisited);
			        const char *reason=complete?"ok":"collector_limit_or_invalid_pose";
			        struct AuditTriangle { WaterHullModel::Point3 p[3]; };
			        std::vector<AuditTriangle> auditTriangles;
			        if(complete) for(const WaterHullMesh &mesh:auditMeshes) {
			            const unsigned count=mesh.model->Get_Polygon_Count();
			            if(count>WaterHullModel::MaxSliceTriangles-auditTriangles.size()) {
			                complete=false;reason="triangle_limit";break;
			            }
			            const Vector3 *vertices=mesh.model->Get_Vertex_Array();
			            const TriIndex *indices=mesh.model->Get_Polygon_Array();
			            if(!vertices || !indices) { complete=false;reason="missing_arrays";break; }
			            for(unsigned ti=0;ti<count;++ti) {
			                AuditTriangle triangle;
			                for(unsigned vi=0;vi<3;++vi) {
			                    if(indices[ti][vi]>=mesh.model->Get_Vertex_Count()) {
			                        complete=false;reason="invalid_index";break;
			                    }
			                    triangle.p[vi]=WaterHullPoint(mesh,vertices[indices[ti][vi]]);
			                    triangle.p[vi].z-=auditV;
			                    const auto &p=triangle.p[vi];
			                    if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||
			                        fabs(p.x)>1.0e6f||fabs(p.y)>1.0e6f||fabs(p.z)>1.0e6f) {
			                        complete=false;reason="invalid_vertex";break;
			                    }
			                }
			                if(!complete) break;
			                auditTriangles.push_back(triangle);
			            }
			            if(!complete) break;
			        }
			        if(!complete) auditTriangles.clear(); // never present a partial soup as complete
			        char auditName[129];unsigned auditNameLength=0;const char *auditSourceName=candidate.model->Get_Name();
			        while(auditSourceName && auditNameLength<128 && auditSourceName[auditNameLength]) {
			            const unsigned char c=(unsigned char)auditSourceName[auditNameLength];
			            auditName[auditNameLength++]=(c>=32 && c<127 && c!='"' && c!='\\')?char(c):'_';
			        }
			        auditName[auditNameLength]='\0';
			        fprintf(stderr,"water-contact-mesh: {\"version\":1,\"frame\":%u,\"render\":%u,\"time\":%.9g,\"object\":%u,\"model\":\"%s\",\"complete\":%s,\"reason\":\"%s\",\"level\":%.9g,\"range\":[%.9g,%.9g],\"origin\":[%.9g,%.9g,%.9g],\"axis\":[%.9g,%.9g],\"crestCap\":%.9g,\"meshes\":%u,\"visited\":%u,\"frameSize\":[%d,%d],\"contactFrame\":[%.9g,%.9g,%.9g,%.9g],\"mean\":[",
			            unsigned(motionFrame),unsigned(renderFrame),double(m_modernWaveTime),unsigned(candidate.objectID),auditName,
			            complete?"true":"false",reason,double(candidate.level),double(-auditV),double(auditV),
			            double(origin.X),double(origin.Y),double(origin.Z),double(axisX),double(axisY),double(candidate.crestRise),
			            unsigned(auditMeshes.size()),auditVisited,m_modernProjectedWidth,m_modernProjectedHeight,
			            double((contactHull.data[0][0]-origin.X)*axisX+(contactHull.data[0][1]-origin.Y)*axisY),
			            double(-(contactHull.data[0][0]-origin.X)*axisY+(contactHull.data[0][1]-origin.Y)*axisX),
			            double(contactHull.data[1][2]),double(contactHull.data[1][3]));
			        for(unsigned i=0;i<cache.polygon.count;++i)
			            fprintf(stderr,"%s[%.9g,%.9g]",i?",":"",double(cache.polygon.points[i].x),double(cache.polygon.points[i].y));
			        fprintf(stderr,"],\"slab\":[");
			        for(unsigned i=0;i<cache.contact.count;++i)
			            fprintf(stderr,"%s[%.9g,%.9g]",i?",":"",double(cache.contact.points[i].x),double(cache.contact.points[i].y));
			        fprintf(stderr,"],\"camera\":");
			        if(m_modernRenderCamera) {
			            Matrix3D auditView;m_modernRenderCamera->Get_View_Matrix(&auditView);
			            const Matrix4x4 &auditProjection=m_modernRenderCamera->Get_Projection_Matrix();
			            Vector2 auditViewportMin,auditViewportMax;m_modernRenderCamera->Get_Viewport(auditViewportMin,auditViewportMax);
			            fprintf(stderr,"{\"convention\":\"column_vector\",\"viewport\":[%.9g,%.9g,%.9g,%.9g],\"view\":[",
			                double(auditViewportMin.X),double(auditViewportMin.Y),double(auditViewportMax.X),double(auditViewportMax.Y));
			            for(unsigned r=0;r<3;++r) for(unsigned c=0;c<4;++c)
			                fprintf(stderr,"%s%.9g",r||c?",":"",double(auditView[r][c]));
			            fprintf(stderr,"],\"projection\":[");
			            for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c)
			                fprintf(stderr,"%s%.9g",r||c?",":"",double(auditProjection[r][c]));
			            fprintf(stderr,"]}");
			        } else fprintf(stderr,"null");
			        fprintf(stderr,",\"triangles\":[");
			        for(size_t ti=0;ti<auditTriangles.size();++ti) {
			            fprintf(stderr,"%s[",ti?",":"");
			            for(unsigned vi=0;vi<3;++vi) {
			                const auto &p=auditTriangles[ti].p[vi];
			                fprintf(stderr,"%s[%.9g,%.9g,%.9g]",vi?",":"",double(p.x),double(p.y),double(p.z));
			            }
			            fprintf(stderr,"]");
			        }
			        fprintf(stderr,"]}\n");
			    }
			}
			m_modernHulls.push_back(hull);
			m_modernContactHulls.push_back(contactHull);
			m_modernHullObjectIDs.push_back((UnsignedInt)candidate.objectID);
		}
	}
#if ZH_VULKAN_WATER
	updateTurnWaves();
#endif
#endif
}

#if ZH_VULKAN_WATER
void WaterRenderObjClass::updateTurnWaves()
{
	using namespace AircraftWaterSurface;
	if (!WaterVesselWaves::Enabled() || !std::isfinite(m_modernWaveTime) || m_modernWaveTime<0) return;
	const unsigned tick=unsigned(std::floor(double(m_modernWaveTime)/Tick+.01));
	if (m_turnWaveTick==tick) return;
	m_turnWaveTick=tick;
	// The waterline is measured in picture seconds. The shared field integrates
	// game seconds, including the extra substeps at faster game speeds.
	const double toGameSpeed=double(LOGICFRAMES_PER_GAME_SECOND)/LOGICFRAMES_PER_SECOND;
	TurnBatch turns;
	m_modernFoamHistory.ConsumeTurns([&](std::uint64_t owner,WaterFoamHistory::Point centre,WaterFoamHistory::Point normal,
		double level,double halfLength,double halfBeam,double speed) {
		// Spread the sideways pressure over the swept part of the hull. The
		// minimum width keeps even a narrow bow resolved on the wet grid.
		turns.Add(unsigned(owner),{float(centre.x),float(centre.y),float(level),float(normal.x),float(normal.y),
			float(WaterFoamHistory::Clamp(.24*halfLength,CellSpacing,40)),
			float(WaterFoamHistory::Clamp(.8*halfBeam+4,CellSpacing,24)),
			float(WaterFoamHistory::Clamp(speed*toGameSpeed,-250,250))});
	});
	if(turns.count) AircraftEffects_queueWaterTurns(m_modernMotionFrame,turns);
}
#endif

// Foam is stored in world-space path sections. The sampled window only controls raster cost;
// moving the camera reconstructs the same history instead of moving or forgetting that history.
void WaterRenderObjClass::clearModernWaterFoam(Bool history)
{
#if ZH_MODERN_WATER
	if (m_useModernWater && modernWaterMotionProfileFrameEnabled())
		fprintf(stderr, "water-motion-profile: {\"version\":1,\"kind\":\"invalidation\",\"render\":%llu,\"picture\":%u,\"logic\":%u,\"water_time\":%.9g,\"reason\":\"clear_foam\",\"textures\":%zu}\n",
			(unsigned long long)(m_modernMotionProfileActive ? m_modernMotionProfileSerial : 0),
			unsigned(WW3D::Get_Frame_Count()), unsigned(TheGameLogic ? TheGameLogic->getFrame() : 0),
			double(m_modernWaveTime), m_modernFoamTextures.size());
#endif
	m_modernFoamDrawFrame = ~0u;
	m_modernFoamOwners.clear();
	for (ModernFoamTexture &field : m_modernFoamTextures) REF_PTR_RELEASE(field.texture);
	m_modernFoamTextures.clear();
	if (history) m_modernFoamHistory.Clear();
#if ZH_VULKAN_WATER
	if (history) m_turnWaveTick=~0u;
#endif
}

void WaterRenderObjClass::invalidateModernWaterShore(void)
{
	m_modernShoreHistory.Clear();
	m_modernShoreLevelCount = 0;
	m_modernShoreSource.Clear();
	m_modernShorePreparation = ModernShorePreparation();
	m_modernShoreReady = FALSE;
	m_modernCoastalDomain = WaterCoastalDomain::Domain();
	m_modernCoastalRevision = 0;
	m_modernCoastalReady = m_modernCoastalViewReady = FALSE;
	m_modernCoastalLookup.clear();
	if (++m_modernShoreRevision == 0) m_modernShoreRevision = 1;
	m_modernShoreAttempted = 0;
#if ZH_MODERN_WATER
	if (m_useModernWater && modernWaterMotionProfileFrameEnabled())
		fprintf(stderr, "water-motion-profile: {\"version\":1,\"kind\":\"invalidation\",\"render\":%llu,\"picture\":%u,\"logic\":%u,\"water_time\":%.9g,\"reason\":\"shore_revision\",\"textures\":%zu,\"revision\":%llu}\n",
			(unsigned long long)(m_modernMotionProfileActive ? m_modernMotionProfileSerial : 0),
			unsigned(WW3D::Get_Frame_Count()), unsigned(TheGameLogic ? TheGameLogic->getFrame() : 0),
			double(m_modernWaveTime), m_modernFoamTextures.size(), (unsigned long long) m_modernShoreRevision);
#endif

	for (ModernFoamTexture &field : m_modernFoamTextures) {
		field.valid = FALSE;
		field.shoreLookup.Clear();
		field.shoreBreakup.clear();
		field.shoreBreakupBuild = 0;
	}
}

#if ZH_VULKAN_WATER
static WaterReservoir::Bridges waterBridgesAt(Real level)
{
	WaterReservoir::Bridges bridges;
	if (TheTerrainLogic)
		for (Bridge *bridge = TheTerrainLogic->getFirstBridge(); bridge; bridge = bridge->getNext()) {
			const BridgeInfo *info = bridge->peekBridgeInfo();
			if (level >= min(info->from.z, info->to.z))
				continue;
			if (bridges.size() >= WaterBridgeConnections::MaxBridges)
				break;
			bridges.push_back({{info->from.x, info->from.y}, {info->to.x, info->to.y}, info->bridgeWidth});
		}
	return bridges;
}

struct WaterRenderObjClass::ReservoirWork
{
	std::future<std::unique_ptr<WaterReservoir::Level>> job;
	std::unique_ptr<WaterReservoir::Level> completed;
	TextureClass *heading = nullptr;

	// Storage from the previous elevation, never a prediction or valid pixels.
	TextureClass *spareHeading = nullptr;

	~ReservoirWork() { REF_PTR_RELEASE(heading); REF_PTR_RELEASE(spareHeading); }

	bool poll()
	{
		if (!job.valid()) return true;
		if (job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
		REF_PTR_RELEASE(heading);
		completed = job.get();
		return true;
	}

	void preloadHeading(Int side);
};

std::unique_ptr<WaterReservoir::Level> WaterRenderObjClass::prepareReservoirLevel(Real level)
{
	// A draw can reach here before the first client update. Snapshot the
	// live grid and bridges only while no simulation tick is running beside us.
	if (LogicThread::isInsideWindow()) return nullptr;
	// Flat dam reservoirs can fall in whole map units. Only speculate on one
	// step, and never wait for it or use a prediction to advance simulation.
	using Level = WaterReservoir::Level;
	if (!m_modernClean || !m_waterMovement.Current() || !WaterFftSampling::Enabled() ||
		WaterTuning::Configured()[WaterTuning::TravelMode] || !TheGlobalData || !TheGlobalData->m_assetPreloading ||
		!TheTerrainLogic || !TheTerrainLogic->getWaterGrid()->isMotionEnabled() ||
		m_modernHeights.size() > Level::CellLimit || !WaterReservoir::SingleLevel(m_modernOpticalPolygons, level))
		return nullptr;
	std::unique_ptr<Level> ready;
	try {
		if (!m_reservoirWork) m_reservoirWork = std::make_unique<ReservoirWork>();
		auto &work = *m_reservoirWork;
		if (!work.poll()) return nullptr;
		auto solved = std::move(work.completed);
		if (solved && !m_modernWaveSourceReady && solved->Matches(m_modernHeightWidth, m_modernHeightHeight,
			m_modernHeightBorder, m_modernHeights, m_modernOpticalPolygons, waterBridgesAt(level)))
			ready = std::move(solved);
		if (!ready) REF_PTR_RELEASE(work.heading);
		if (level >= 1) {
			// Initialize the shared spectrum constant on the render thread.
			WaterWaveHeading::ReferenceWavelength();
			auto input = std::make_unique<Level>();
			input->width = m_modernHeightWidth;
			input->height = m_modernHeightHeight;
			input->border = m_modernHeightBorder;
			input->heights = m_modernHeights;
			input->elevation = level - 1;
			input->polygons = m_modernOpticalPolygons;
			for (auto &point : input->polygons.front().points) point.z = input->elevation;
			input->bridges = waterBridgesAt(input->elevation);
			work.job = std::async(std::launch::async, [input = std::move(input)]() mutable -> std::unique_ptr<Level> {
				if (!input->Build(MAP_XY_FACTOR, MAP_HEIGHT_SCALE)) return nullptr;
				return std::move(input);
			});
		}
	} catch (const std::system_error &) {
		// No worker available. The synchronous solve still applies.
	} catch (const std::bad_alloc &) {
		// The speculative copy or its solve could not be allocated.
	} catch (ErrorCode error) {
		// Engine allocations can signal exhaustion with an ErrorCode.
		if (error != ERROR_OUT_OF_MEMORY) throw;
	}
	return ready;
}
#endif

void WaterRenderObjClass::prepareModernWaterShore(void)
{
#if ZH_MODERN_WATER
	if (m_modernShorePreparation.revision == m_modernShoreRevision)
		return;
	ModernShorePreparation prepared;
	prepared.revision = m_modernShoreRevision;
	std::vector<double> levels;
	for (const auto &polygon : m_modernOpticalPolygons) {
		if (polygon.points.size() < 3)
			continue;
		const double level = polygon.points[0].z;
		Bool flat = TRUE;
		for (const auto &p : polygon.points)
			flat = flat && fabs(double(p.z) - level) < .01;
		if (flat && std::find(levels.begin(), levels.end(), level) == levels.end())
			levels.push_back(level);
	}
	std::sort(levels.begin(), levels.end());
	prepared.levels = levels.size();
	if (m_modernOpticalPolygonsValid && !m_modernHeights.empty()
		&& levels.size() <= WaterShoreHistory::MaxLevels) {
		const char *surf = getenv("ZH_WATER_SURF_GPU");
		const bool coastal = surf && strcmp(surf, "1") == 0;
#if ZH_VULKAN_WATER
		if (levels.size() == 1 && !coastal) {
			if (auto ready = prepareReservoirLevel(Real(levels.front()))) {
				modernWaterOpticalTexture(ready->elevation, ready.get());
				prepared.source = std::move(ready->shore);
				prepared.topology = std::move(ready->topology);
				prepared.result = WaterShoreHistory::BuildResult::Ready;
				m_modernShorePreparation = std::move(prepared);
				return;
			}
		}
#endif
		// Complete all levels before collecting pointers; the prepared payload owns
		// its source contexts and topology and retains no optical-field pointers.
		for (double level : levels)
			modernWaterOpticalTexture(Real(level));
		std::vector<WaterShoreSource::Level> fields;
		for (double level : levels)
			for (const auto &field : m_modernOpticalTextures)
				if (field.level == level) {
					fields.push_back({level, &field.shoreContext});
					break;
				}
		if (coastal && fields.size() == levels.size()) {
			prepared.coastalAttempted = TRUE;
			prepared.coastalResult = prepared.coastal.Build(m_modernHeights.data(), m_modernHeightWidth,
				m_modernHeightHeight,
				m_modernHeightBorder, MAP_XY_FACTOR, MAP_HEIGHT_SCALE, m_modernOpticalPolygons, fields);
		}
		if (fields.size() == levels.size())
			prepared.result = prepared.source.Build(m_modernHeights.data(), m_modernHeightWidth,
				m_modernHeightHeight, m_modernHeightBorder, MAP_XY_FACTOR, MAP_HEIGHT_SCALE, m_modernOpticalPolygons, fields);
		if (prepared.result == WaterShoreHistory::BuildResult::Ready)
			prepared.result = prepared.topology.Build(prepared.source.Grid(), prepared.source.Cells());
	} else if (levels.size() > WaterShoreHistory::MaxLevels)
		prepared.result = WaterShoreHistory::BuildResult::TooManyLevels;
	m_modernShorePreparation = std::move(prepared);
#endif
}

static WaterShoreWork::Source modernWaterShoreWork(const WaterShoreSource::Batch &batch)
{
    const char *option=std::getenv("ZH_WATER_SHORE_JOBS");
    const char *verify=std::getenv("ZH_WATER_SHORE_JOBS_VERIFY");
#if ZH_VULKAN_WATER
    const bool parallel = !option || std::strcmp(option, "0") != 0;
#else
    const bool parallel = option && std::strcmp(option, "1") == 0;
#endif
    return WaterShoreWork::Source(batch, parallel ? &JobSystem::parallel_for : nullptr,
        verify && std::strcmp(verify,"1")==0);
}

void WaterRenderObjClass::updateModernWaterShore(void)
{
#if ZH_MODERN_WATER
	const bool motionProfile = m_useModernWater && modernWaterMotionProfileFrameEnabled();
	const double motionStart = motionProfile ? modernWaterProfileMilliseconds() : 0;
	double advanceCpu = 0;
	int advanceResult = -1;
	size_t invalidated = 0;
	if (m_modernShoreAttempted != m_modernShoreRevision) {
		m_modernShoreAttempted = m_modernShoreRevision;
		m_modernShoreReady = FALSE;
		prepareModernWaterShore();
		ModernShorePreparation &prepared = m_modernShorePreparation;
		WaterShoreHistory::BuildResult result = prepared.result;
		if (prepared.coastalAttempted) {
			if (prepared.coastalResult == WaterShoreHistory::BuildResult::Ready && !prepared.coastal.Nodes().empty()) {
				// Publish the GPU identity at the original live-update boundary.
				static uint64_t nextCoastalRevision = 0;
				if (++nextCoastalRevision == 0)
					++nextCoastalRevision;
				m_modernCoastalRevision = nextCoastalRevision;
				m_modernCoastalDomain = std::move(prepared.coastal);
				m_modernCoastalReady = TRUE;
				m_modernCoastalViewReady = FALSE;
			}
			fprintf(stderr, "water-surf-domain: revision=%llu result=%u nodes=%u levels=%u spacing=%.3f\n",
				(unsigned long long) m_modernCoastalRevision, unsigned(prepared.coastalResult),
				unsigned(m_modernCoastalDomain.Nodes().size()),
				unsigned(prepared.levels), m_modernCoastalDomain.Grid().spacing);
		}
		if (result == WaterShoreHistory::BuildResult::Ready) {
			WaterShoreHistory::Parameters settings;
			settings.maximumRate = WaterShoreFoam::MaximumRate;
			result = m_modernShoreHistory.InstallPrepared(std::move(prepared.topology), m_modernShoreRevision,
				m_modernWaveTime, settings);
			if (result == WaterShoreHistory::BuildResult::Ready) {
				m_modernShoreSource = std::move(prepared.source);
				m_modernShoreLevelCount = prepared.levels;
				m_modernShoreReady = TRUE;
			}
		}
		if (getenv("ZH_WATER_SHORE_TRACE") || !m_modernShoreReady)
			fprintf(stderr, "water-shore-domain: revision=%llu result=%u cells=%u edges=%u levels=%u tiles=%u support_vertices=%u support_work=%u\n",
				(unsigned long long) m_modernShoreRevision, unsigned(result),
				unsigned(m_modernShoreHistory.Domain().Cells().size()),
				unsigned(m_modernShoreHistory.Domain().Edges().size()), unsigned(prepared.levels),
				unsigned(m_modernShoreSource.Support().TileCount()), unsigned(m_modernShoreSource.Support().VertexCount()),
				unsigned(m_modernShoreSource.Support().Work()));
		m_modernShorePreparation = ModernShorePreparation();
	}
	if (m_modernShoreReady && m_modernShoreHistory.ValidFor(m_modernShoreRevision)) {
		const double advanceStart = motionProfile ? modernWaterProfileMilliseconds() : 0;
		auto sourceWork=modernWaterShoreWork(m_modernShoreSource);
		const auto result = m_modernShoreHistory.Advance(m_modernWaveTime, sourceWork);
		if (motionProfile) {
			advanceCpu = modernWaterProfileMilliseconds() - advanceStart;
			advanceResult = int(result);
		}
		if (result == WaterShoreHistory::AdvanceResult::Invalid) m_modernShoreReady = FALSE;
		if (result == WaterShoreHistory::AdvanceResult::Rewound)
			for (ModernFoamTexture &field : m_modernFoamTextures) {
				if (motionProfile)
					invalidated += field.valid;
				field.valid = FALSE;
			}
	}
	if (motionProfile) {
		if (m_modernMotionProfileActive && advanceResult >= 0) {
			m_modernMotionAdvanceCpu += advanceCpu;
			++m_modernMotionAdvanceCalls;
		}
		fprintf(stderr, "water-motion-profile: {\"version\":1,\"kind\":\"shore\",\"render\":%llu,\"picture\":%u,\"logic\":%u,\"water_time\":%.9g,\"cpu_ms\":%.6f,\"advance_ms\":%.6f,\"advance_result\":%d,\"invalidations\":%zu,\"source_levels\":%zu,\"shore_cells\":%zu,\"revision\":%llu}\n",
			(unsigned long long)(m_modernMotionProfileActive ? m_modernMotionProfileSerial : 0),
			unsigned(WW3D::Get_Frame_Count()), unsigned(TheGameLogic ? TheGameLogic->getFrame() : 0),
			double(m_modernWaveTime),
			modernWaterProfileMilliseconds() - motionStart, advanceCpu, advanceResult, invalidated,
			m_modernShoreLevelCount, m_modernShoreHistory.Domain().Cells().size(),
			(unsigned long long) m_modernShoreRevision);
	}
#endif
}

namespace ModernWater {
bool Supported()
{
#if defined(ZH_RENDERER_SDL_GPU)
    return PosixWaterGpuAvailable(DX8Wrapper::_Get_D3D_Device());
#elif defined(_WIN32)
    return Direct3D11_Is_Active() && LegacyNativeRendererPresents();
#else
    return false;
#endif
}
}
#if ZH_VULKAN_WATER
namespace HardwareRayTracing {
namespace { bool noticePending=false; }
void QueueUnavailableNotice() { noticePending=true; }
bool TakeUnavailableNotice() { const bool pending=noticePending; noticePending=false; return pending; }
bool Probe(std::string &error) {
#if ZH_VULKAN_WATER
    return Probe(DX8Wrapper::_Get_D3D_Device(),error);
#else
    error="hardware ray tracing requires the SDL Vulkan device"; return false;
#endif
}
}
#endif
// The SDL water's reflections, tiers and Water page: Linux only, the one SDL host that draws Modern water.
namespace WaterScreenReflection {
bool Supported()
{
#if ZH_VULKAN_WATER
	return PosixWaterGpuAvailable(DX8Wrapper::_Get_D3D_Device());
#else
	return false;
#endif
}
}

#if ZH_MODERN_WATER
/** The Modern style is asked for and a device draws it.  Classic graphics is the 2003 picture, so it
		keeps EA's water whatever WaterStyle says, as it keeps the old clouds and drops the foam.  The
		quality slider and its presets leave WaterStyle alone: Modern is the player's own pick. */
static Bool wantsModernWater(void)
{
	return TheGlobalData && TheGlobalData->m_waterStyle != 0 && !ModernWater::UsesOriginalGraphics()
		&& ModernWater::Supported();
}

/** The Modern water's hull registers run to c895, past any Direct3D 9 device; on Windows they go to the
		Direct3D 11 backend's own bank, which is the only device that draws with them. */
static void setModernWaterConstants(UnsignedInt first, const float *values, size_t count)
{
#if !defined(ZH_RENDERER_SDL_GPU)
    Direct3D11_Set_Water_Constants(first, values, (UnsignedInt)count);
#else
    DX8Wrapper::_Get_D3D_Device()->SetPixelShaderConstantF(first, values, (UnsignedInt)count);
#endif
}
#endif

void WaterRenderObjClass::bindModernWaterFoam(Real level, Bool river)
{
#if ZH_MODERN_WATER
	ModernWaterFoamProfile profile(m_modernMotionProfileEnabled && m_modernMotionProfileActive);
	D3DXVECTOR4 area(0, 0, 0, 0), parameters(0, level, 0, m_modernWaveTime);
	TextureClass *texture = NULL;
	const char *enabled = getenv("ZH_WATER_FOAM_HISTORY");
	const char *shoreEnabled = getenv("ZH_WATER_SHORE_HISTORY"), *shoreSource = getenv("ZH_WATER_SHORE_FOAM");
	const Bool vessel = !river && (!enabled || strcmp(enabled, "0") != 0) && m_modernFoamHistory.HasFoam();
	const Bool coast = !river && (!shoreEnabled || strcmp(shoreEnabled, "0") != 0) && (!shoreSource || strcmp(shoreSource, "0") != 0)
		&& m_modernShoreReady && m_modernShoreHistory.ValidFor(m_modernShoreRevision)
		&& !m_modernShoreHistory.Domain().Cells().empty();
	const auto &aircraftSurface = AircraftEffects_waterSurface();
	const auto &aircraftFoam = aircraftSurface.foamSurface;
	const int aircraftPhysicalLevel=aircraftSurface.Level(level);
#if ZH_VULKAN_WATER
	const Bool rotorAtlasOnly=m_modernFoamFixedGrid && aircraftFoam.HasJetFoam();
	const Bool aircraft = (!river || m_modernFoamPlanar) && aircraftFoam.HasFoam(level,river,rotorAtlasOnly);
#else
	// The original D3D11 shader retains the legacy direction-alpha layout.
	const Bool aircraft = FALSE,rotorAtlasOnly=FALSE;
#endif
	const unsigned aircraftKind=river?1:rotorAtlasOnly?2:0;
	const unsigned channels = ((vessel ? 1 : 0)|(coast ? 2 : 0)|(aircraft ? 8 : 0))|((vessel || coast || aircraft) ? 4 : 0);
	profile.Mark(profile.mapping);
	if ((!river || aircraft) && channels && m_modernRenderCamera) {
		size_t index = 0;
		for (; index < m_modernFoamTextures.size(); ++index) if (m_modernFoamTextures[index].level == level && m_modernFoamTextures[index].aircraftKind == aircraftKind) break;
		const auto kindCount=std::count_if(m_modernFoamTextures.begin(),m_modernFoamTextures.end(),
            [=](const ModernFoamTexture &field) {return field.aircraftKind==aircraftKind;});
        if (index == m_modernFoamTextures.size() && kindCount < WaterOpticalContext::MaxLevels) {
			m_modernFoamTextures.push_back(ModernFoamTexture());
			m_modernFoamTextures.back().level = level;
			m_modernFoamTextures.back().jetsOnly = river;
			m_modernFoamTextures.back().aircraftKind = aircraftKind;
		}
		if (index < m_modernFoamTextures.size()) {
			ModernFoamTexture &field = m_modernFoamTextures[index];
			const Vector2 ndc[5] = {Vector2(0, 0), Vector2(-1, -1), Vector2(1, -1), Vector2(1, 1), Vector2(-1, 1)};
			WaterFoamWindow::Point rays[5];
			for (unsigned i = 0; i < 5; ++i) {
				Vector3 target;
				m_modernRenderCamera->Un_Project(target, ndc[i]);
				const Vector3 d = target - m_modernCamera;
				rays[i] = {d.X, d.Y, d.Z};
			}
			const WaterFoamHistory::Mapping map = WaterFoamWindow::Choose({m_modernCamera.X, m_modernCamera.Y, m_modernCamera.Z}, rays, level);
			const Bool remap = map.originX != field.mapping.originX || map.originY != field.mapping.originY ||
				map.widthWorld != field.mapping.widthWorld || map.heightWorld != field.mapping.heightWorld
				|| map.widthPixels != field.mapping.widthPixels || map.heightPixels != field.mapping.heightPixels;
			profile.Mark(profile.mapping);
			if (profile.enabled) {
				profile.requested = map;
				profile.published = field.mapping;
				profile.lookup = field.shoreLookup.DiagnosticMapping();
				profile.lookupBuildBefore = profile.lookupBuildAfter = field.shoreLookup.BuildCount();
				profile.invalid = !field.valid;
				profile.origin = map.originX != field.mapping.originX || map.originY != field.mapping.originY;
				profile.scale = map.widthWorld != field.mapping.widthWorld || map.heightWorld != field.mapping.heightWorld
					|| map.widthPixels != field.mapping.widthPixels || map.heightPixels != field.mapping.heightPixels;
				profile.channel = field.channels != channels;
				profile.interval = m_modernWaveTime - field.timestamp >= 0.1f;
				profile.rewind = m_modernWaveTime < field.timestamp;
				profile.level = coast && (field.shoreLookup.BuildCount() == 0
					|| field.shoreLookup.DiagnosticLevel() != level);
				profile.revision = coast && field.shoreLookup.DiagnosticRevision() != m_modernShoreRevision;
				profile.dependencies = coast && !field.shoreLookup.DiagnosticDependenciesMatch(m_modernShoreHistory.Domain(), level,
					m_modernShoreRevision, &m_modernShoreSource.Support());
			}
			profile.Mark(profile.diagnostic);
			// At most ten uploads per elapsed water second for a stable camera. The shader ages
			// coverage between uploads, and pause freezes both fields. Camera changes may reproject.
			if (!field.valid || field.channels != channels || remap || m_modernWaveTime - field.timestamp >= 0.1f
				|| m_modernWaveTime < field.timestamp) {
				if (profile.enabled) {
					profile.updates = 1;
					profile.pixels = size_t(map.widthPixels) * map.heightPixels;
				}
				profile.Mark(profile.diagnostic);
				std::vector<std::uint32_t> pixels, direction;
				Bool atlas = TRUE;
				if (vessel) atlas = m_modernFoamHistory.BuildAtlas(map, level, pixels, &direction,
					JobSystem::workerCount() > 0 ? &JobSystem::parallel_for : nullptr);
				else {
					pixels.assign(size_t(map.widthPixels) * map.heightPixels, 0);
					direction.assign(pixels.size(), 0);
				}
				profile.Mark(profile.vessel);
				if (atlas && coast) {
					auto sourceWork=modernWaterShoreWork(m_modernShoreSource);
					const auto &states = m_modernShoreHistory.Preview(sourceWork);
					profile.Mark(profile.preview);
					const WaterShoreHistory::Mapping shoreMap = {map.originX, map.originY, map.widthWorld, map.heightWorld,
						map.widthPixels, map.heightPixels};
					if (profile.enabled) {
						const auto &old = field.shoreLookup.DiagnosticMapping();
						profile.overlapEligible = !profile.dependencies && !profile.channel && !profile.rewind
							&& old.widthWorld == shoreMap.widthWorld && old.heightWorld == shoreMap.heightWorld
							&& old.widthPixels == shoreMap.widthPixels && old.heightPixels == shoreMap.heightPixels;
						const auto overlap = field.shoreLookup.DiagnosticExactOverlap(shoreMap);
						profile.supported = overlap.supportedTotal;
						if (profile.overlapEligible) {
							profile.overlapArea = overlap.areaPixels;
							profile.overlapSupported = overlap.supportedPixels;
						}
					}
					profile.Mark(profile.diagnostic);
					atlas = field.shoreLookup.Prepare(m_modernShoreHistory.Domain(), shoreMap, level,
						m_modernShoreRevision, m_modernShoreSource.Support());
					profile.Mark(profile.prepare);
					if (profile.enabled) {
						profile.lookupBuildAfter = field.shoreLookup.BuildCount();
						profile.lookupBuilds = profile.lookupBuildAfter != profile.lookupBuildBefore;
						profile.samples = field.shoreLookup.SampleCount();
					}
					profile.Mark(profile.diagnostic);
					if (atlas) {
						if (field.shoreBreakupBuild != field.shoreLookup.BuildCount()) {
							if (profile.enabled) {
								profile.breakupBuilds = 1;
								profile.breakupPixels = field.shoreLookup.SampleCount();
							}
							field.shoreBreakup.assign(pixels.size(), 0);
							field.shoreLookup.ForEachSample([&](size_t n, double x, double y) {
								// SpatialBreakup returns a promoted float. Store that exact
								// value; density and age coverage remain live on every upload.
								field.shoreBreakup[n] = float(WaterShoreSource::SpatialBreakup(x, y));
							});
							field.shoreBreakupBuild = field.shoreLookup.BuildCount();
						}
						profile.Mark(profile.breakup);
						auto coverage = [&](const WaterShoreHistory::State &s, double, double, double, size_t n) {
							return WaterShoreSource::CoverageFromBreakup(s, field.shoreBreakup[n]);
						};
						atlas = field.shoreLookup.Rasterize(states, m_modernWaveTime, coverage, pixels);
						profile.Mark(profile.raster);
					}
				}
				if (atlas) {
					// Flag 8 reuses direction A; its redundant vessel weight remains
					// available in first-tile R. Legacy atlases are byte-identical.
					const unsigned aircraftPixels = aircraft ? aircraftFoam.MergeAtlas(map, level, direction,[&](float x,float y) {
                            return river?aircraftSurface.SampleJetFoamAtLevel(x,y,aircraftPhysicalLevel)
                                :aircraftSurface.SampleSurfaceAtLevel(x,y,aircraftPhysicalLevel).foam;
                        },river,rotorAtlasOnly) : 0;
					if (getenv("ZH_AIRCRAFT_WATER_FOAM_TRACE") && floor(field.timestamp) != floor(m_modernWaveTime))
						fprintf(stderr,"aircraft-water-foam-atlas: time=%.3f level=%.3f pixels=%u tiles=%zu channels=%u jet_tiles=%u jet_pieces=%u\n",
							m_modernWaveTime,level,aircraftPixels,aircraftFoam.Tiles().size(),channels,aircraftFoam.JetTileCount(),aircraftFoam.JetWakeCount());
					// Optional native capture evidence: report elapsed water time and the actual
					// uploaded coverage, without reading any GPU resource back to the CPU.
					if (getenv("ZH_WATER_FOAM_TRACE") && floor(field.timestamp) != floor(m_modernWaveTime)) {
						unsigned covered = 0, peak = 0;
						double total = 0;
						for (std::uint32_t pixel : pixels) {
							const unsigned r = (pixel >> 16) & 255;
							covered += r > 0;
							peak = max(peak, r);
							total += r;
						}
						fprintf(stderr, "water-foam: time=%.3f level=%.3f segments=%u emitters=%u covered=%u peak=%u sum=%.0f area=(%.1f,%.1f,%.1f,%.1f)\n",
							m_modernWaveTime, level, unsigned(m_modernFoamHistory.SegmentCount()), unsigned(m_modernFoamHistory.TrackedCount()),
							covered, peak, total, map.originX, map.originY, map.widthWorld, map.heightWorld);
						for (size_t h = 0; h < m_modernHulls.size(); ++h) {
							const WaterHullModel::Hull &hull = m_modernHulls[h];
							fprintf(stderr, "water-foam-hull: time=%.3f object=%u center=(%.2f,%.2f) half-size=(%.2f,%.2f) velocity=(%.2f,%.2f) ends=(%.2f,%.2f,%.2f,%.2f)\n",
								m_modernWaveTime, m_modernHullObjectIDs[h], hull.data[0][0], hull.data[0][1], hull.data[1][2], hull.data[1][3],
								hull.data[2][0], hull.data[2][1], hull.data[3][0], hull.data[3][1], hull.data[3][2], hull.data[3][3]);
							const WaterHullModel::Hull &contact = m_modernContactHulls[h];
							fprintf(stderr, "water-foam-contact: time=%.3f object=%u center=(%.2f,%.2f) half-size=(%.2f,%.2f) ends=(%.2f,%.2f,%.2f,%.2f)\n",
								m_modernWaveTime, m_modernHullObjectIDs[h], contact.data[0][0], contact.data[0][1], contact.data[1][2],
									contact.data[1][3],
								contact.data[3][0], contact.data[3][1], contact.data[3][2], contact.data[3][3]);
						}
					}
					profile.Mark(profile.diagnostic); // optional trace scanning/logging above
					// Merge coastal alpha before appending the direction tile: its rasterizer
					// owns exactly the original logical window. Both tiles share one upload/lifetime.
					pixels.insert(pixels.end(), direction.begin(), direction.end());
					profile.Mark(profile.merge);
					if (profile.enabled)
						profile.stagingBytes = (pixels.size() + direction.size()) * sizeof(pixels[0]);
					profile.Mark(profile.diagnostic);
					const unsigned physicalHeight = map.heightPixels * 2;
					if (field.texture && (field.textureWidth != map.widthPixels || field.textureHeight != physicalHeight)) {
						REF_PTR_RELEASE(field.texture);
						field.valid = FALSE;
					}
					if (!field.texture) {
						field.texture = NEW_REF(TextureClass, (map.widthPixels, physicalHeight, WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_1));
						if (profile.enabled)
							++profile.allocations;
						field.textureWidth = map.widthPixels;
						field.textureHeight = physicalHeight;
					}
					profile.Mark(profile.allocate);
					SurfaceClass *surface = field.texture ? field.texture->Get_Surface_Level() : NULL;
					Int pitch = 0;
					void * bits = surface ? surface->Lock(&pitch) : NULL;
					profile.Mark(profile.lock);
					const Bool uploaded = bits && pitch >= Int(map.widthPixels * 4);
					if (uploaded)
						for (unsigned y = 0; y < physicalHeight; ++y) memcpy((char*) bits + y * pitch,
							pixels.data() + size_t(y) * map.widthPixels, map.widthPixels * 4);
					profile.Mark(profile.copy);
					if (bits) surface->Unlock();
					profile.Mark(profile.unlock);
					if (profile.enabled) {
						profile.uploaded = uploaded;
						if (uploaded) {
							profile.uploadBytes = size_t(map.widthPixels) * physicalHeight * 4;
							profile.lockBytes = size_t(pitch) * physicalHeight;
						}
					}
					if (uploaded) {
						field.mapping = map;
						field.timestamp = m_modernWaveTime;
						field.channels = channels;
						field.valid = TRUE;
					}
					else field.valid = FALSE; // missing surface/lock must not expose a stale or partial pair
					REF_PTR_RELEASE(surface);
				} else field.valid = FALSE;
			}
			if (field.valid) {
				texture = field.texture;
				area = D3DXVECTOR4(float(field.mapping.originX), float(field.mapping.originY), float(1.0 / field.mapping.widthWorld),
					float(1.0 / field.mapping.heightWorld));
				parameters = D3DXVECTOR4(float(field.channels), level, float(max(field.mapping.widthWorld / field.mapping.widthPixels,
					field.mapping.heightWorld / field.mapping.heightPixels)), field.timestamp);
			}
		}
	}
	profile.Mark(profile.finalize);
	setModernWaterConstants(88, area, 1);
	setModernWaterConstants(89, parameters, 1);
	DX8Wrapper::Set_DX8_Texture(14, texture ? texture->Peek_D3D_Texture() : NULL);
	profile.Mark(profile.bind);
	if (profile.enabled) {
		const double elapsed = modernWaterProfileMilliseconds() - profile.begin;
		m_modernMotionFoamCpu += elapsed;
		++m_modernMotionFoamCalls;
		fprintf(stderr, "water-motion-profile: {\"version\":1,\"kind\":\"foam\",\"render\":%llu,\"picture\":%u,\"logic\":%u,\"water_time\":%.9g,\"level\":%.9g,\"river\":%u,\"channels\":%u,\"cpu_ms\":%.6f,\"mapping_ms\":%.6f,\"vessel_ms\":%.6f,\"preview_ms\":%.6f,\"prepare_ms\":%.6f,\"breakup_ms\":%.6f,\"raster_ms\":%.6f,\"merge_ms\":%.6f,\"allocate_ms\":%.6f,\"lock_ms\":%.6f,\"copy_ms\":%.6f,\"unlock_ms\":%.6f,\"finalize_ms\":%.6f,\"bind_ms\":%.6f,\"diagnostic_ms\":%.6f,"
			"\"updates\":%u,\"uploaded\":%u,\"allocations\":%u,\"reason_invalid\":%u,\"reason_origin\":%u,\"reason_scale\":%u,\"reason_channel\":%u,\"reason_interval\":%u,\"reason_rewind\":%u,\"reason_level\":%u,\"reason_revision\":%u,\"reason_dependencies\":%u,\"origin_only_remap\":%u,\"lookup_builds\":%u,\"breakup_builds\":%u,"
			"\"pixels\":%zu,\"lookup_samples\":%zu,\"old_supported_pixels\":%zu,\"overlap_eligible\":%u,\"overlap_area_pixels\":%zu,\"overlap_supported_pixels\":%zu,\"breakup_pixels\":%zu,\"staging_bytes\":%zu,\"upload_logical_bytes\":%zu,\"lock_pitch_bytes\":%zu,\"source_levels\":%zu,\"shore_cells\":%zu,\"revision\":%llu,\"lookup_build_before\":%llu,\"lookup_build_after\":%llu,"
			"\"mapping\":[%.9g,%.9g,%.9g,%.9g,%u,%u],\"published_mapping\":[%.9g,%.9g,%.9g,%.9g,%u,%u],\"lookup_mapping\":[%.9g,%.9g,%.9g,%.9g,%u,%u]}\n",
			(unsigned long long) m_modernMotionProfileSerial, unsigned(WW3D::Get_Frame_Count()),
			unsigned(TheGameLogic ? TheGameLogic->getFrame() : 0), double(m_modernWaveTime), double(level),
			unsigned(river), channels,
			elapsed, profile.mapping, profile.vessel, profile.preview, profile.prepare, profile.breakup,
			profile.raster, profile.merge, profile.allocate, profile.lock, profile.copy, profile.unlock,
			profile.finalize, profile.bind, profile.diagnostic,
			profile.updates, profile.uploaded, profile.allocations, profile.invalid, profile.origin, profile.scale,
			profile.channel, profile.interval, profile.rewind, profile.level, profile.revision, profile.dependencies,
			unsigned(profile.updates && profile.origin && !profile.invalid && !profile.scale && !profile.channel
			&& !profile.level && !profile.revision && !profile.dependencies && !profile.rewind),
			profile.lookupBuilds, profile.breakupBuilds,
			profile.pixels, profile.samples, profile.supported, profile.overlapEligible, profile.overlapArea,
			profile.overlapSupported, profile.breakupPixels, profile.stagingBytes, profile.uploadBytes, profile.lockBytes,
			m_modernShoreLevelCount, m_modernShoreHistory.Domain().Cells().size(),
			(unsigned long long) m_modernShoreRevision, (unsigned long long) profile.lookupBuildBefore,
			(unsigned long long) profile.lookupBuildAfter,
			profile.requested.originX, profile.requested.originY, profile.requested.widthWorld,
			profile.requested.heightWorld, profile.requested.widthPixels, profile.requested.heightPixels,
			profile.published.originX, profile.published.originY, profile.published.widthWorld,
			profile.published.heightWorld, profile.published.widthPixels, profile.published.heightPixels,
			profile.lookup.originX, profile.lookup.originY, profile.lookup.widthWorld, profile.lookup.heightWorld,
			profile.lookup.widthPixels, profile.lookup.heightPixels);
	}

#endif
}

void WaterRenderObjClass::bindModernWaterCoastal(Real level, Bool river)
{
#if ZH_VULKAN_WATER
	auto *device = DX8Wrapper::_Get_D3D_Device();
	PosixWaterCoastalEnd(device);
	const char *option = getenv("ZH_WATER_SURF_GPU");
	if (river || !option || strcmp(option, "1") != 0
		|| !m_modernCoastalReady || !m_modernRenderCamera)
		return;

	const Vector2 ndc[5] = {
		Vector2(0, 0), Vector2(-1, -1), Vector2(1, -1), Vector2(1, 1), Vector2(-1, 1)
	};
	WaterFoamWindow::Point rays[5];
	for (unsigned i = 0; i < 5; ++i) {
		Vector3 target;
		m_modernRenderCamera->Un_Project(target, ndc[i]);
		const Vector3 direction = target - m_modernCamera;
		rays[i] = {direction.X, direction.Y, direction.Z};
	}
	const auto window = WaterFoamWindow::Choose(
		{
			m_modernCamera.X, m_modernCamera.Y, m_modernCamera.Z
		}, rays, level);
	const WaterShoreHistory::Mapping mapping = {
		window.originX, window.originY, window.widthWorld, window.heightWorld,
		window.widthPixels, window.heightPixels
	};
	if (!m_modernCoastalViewReady || m_modernCoastalViewLevel != level
		|| !WaterCoastalView::SameMapping(mapping, m_modernCoastalMapping)) {
		m_modernCoastalViewReady = WaterCoastalView::Build(
			m_modernCoastalDomain, mapping, level, m_modernCoastalLookup);
		if (m_modernCoastalViewReady) {
			m_modernCoastalMapping = mapping;
			m_modernCoastalViewLevel = level;
		}
	}
	if (m_modernCoastalViewReady)
		PosixWaterCoastalBind(device, m_modernCoastalRevision, m_modernCoastalDomain,
			m_modernCoastalMapping, level, m_modernCoastalLookup);
#endif
}

void WaterRenderObjClass::registerWaterStyleShaders(void)
{
#if ZH_MODERN_WATER
    const Bool modern = wantsModernWater();
#else
    const Bool modern = FALSE;
#endif
	if (m_riverWaterPixelShader)
	Register_Engine_Shader(m_riverWaterPixelShader, modern
	? "river water ps.1.1" : "classic river water ps.1.1");
	if (m_trapezoidWaterPixelShader)
	Register_Engine_Shader(m_trapezoidWaterPixelShader, modern
	? "trapezoid water ps.1.1" : "classic trapezoid water ps.1.1");
}

void WaterRenderObjClass::synchronizeWaterStyle(void)
{
#if ZH_MODERN_WATER
	const Bool modern = wantsModernWater();
	if (modern == m_useModernWater) return;

	// Apply before any reflected or main-scene water draw. Existing recorded draws keep
	// their immutable GPU programs; both styles have separate program/pipeline cache keys.
	m_useModernWater = modern;
	registerWaterStyleShaders();
	clearModernWaterFoam();
	clearModernWaterHulls();
	invalidateModernWaterShore();
	m_modernProjectedSamples.Clear();
#if ZH_VULKAN_WATER
	m_modernTopologyCache.Clear();
    m_modernRotorSubdivision.Clear();
    m_modernRotorCollection.Clear();
	m_modernPreparedMeshCache.Clear();
    m_modernStaticPreparation.Clear();
	m_modernTerrainProofCache.Clear();
	m_modernStaticSamples.Clear();
	m_modernCacheSettingsValid = FALSE;
#endif
	m_modernObstacles.clear();
	m_modernPatchObstacles.clear();
	m_modernObstacleIndex.Clear();
	m_modernProfile = ModernWaterProfile();
	m_modernProfileEnabled = FALSE;

	// Classic draws the surface directly. Release the previous capture without
	// changing the player's reflection settings, and refresh on return to Modern.
	if (!modern && m_waterType == WATER_TYPE_0_TRANSLUCENT)
	{
		releaseMapReflectionTarget();
#if ZH_VULKAN_WATER
		invalidateWaterPathCapture();
#endif
	}
	m_reflectionReused = TRUE;
	// Keep wave time, capture/pause clock, gameplay levels and water-grid motion intact.
#endif
}

void WaterRenderObjClass::releaseMapReflectionTarget(void)
{
	REF_PTR_RELEASE(m_pReflectionTexture);
	m_reflectionTargetRequestSize = 0;
	m_reflectionAreaMin.Set(0.0f,0.0f);
	m_reflectionAreaMax.Set(0.0f,0.0f);
}

Int WaterRenderObjClass::mapReflectionTargetSize() const
{
#if ZH_VULKAN_WATER
	return WaterScreenReflection::MirrorSize(m_waterReflectionMode,
		WaterPerformanceSettings::Applied().reflectionDetail);
#else
	return WaterScreenReflection::LegacyMirrorSize;
#endif
}

void WaterRenderObjClass::ensureMapReflectionTarget(void)
{
	if (!usesModernMapWater())
		return;
#if ZH_VULKAN_WATER
	if (!WaterScreenReflection::UsesMirror(m_waterReflectionMode)
		&& !WaterScreenReflection::IsPathTraced(m_waterReflectionMode))
		return;
#endif
	const Int size=mapReflectionTargetSize();
	if (m_reflectionTargetRequestSize==size)
		return;
	m_reflectionTargetRequestSize=size;

	// Keep the old target alive until its replacement exists. A low-memory device keeps
	// that usable reflection; initial Hybrid allocation can fall back to the original size.
	Int fallbackSize=WaterScreenReflection::LegacyMirrorSize;
#if ZH_VULKAN_WATER
	fallbackSize=WaterScreenReflection::MirrorSize(WaterScreenReflection::Mirror,
		WaterPerformanceSettings::Applied().reflectionDetail);
#endif
	TextureClass *replacement=DX8Wrapper::Create_Render_Target(size,size);
	if (!replacement && !m_pReflectionTexture && size!=fallbackSize)
		replacement=DX8Wrapper::Create_Render_Target(fallbackSize,fallbackSize);
	if (!replacement)
		return;
	REF_PTR_RELEASE(m_pReflectionTexture);
	m_pReflectionTexture=replacement;
	m_reflectionReused=TRUE; // a newly allocated target must be rendered even at a stationary camera
}

#if ZH_VULKAN_WATER
static bool usesRiverFft()
{
	return Mods::current().family == Mods::ModFamily::ZeroHourEnhanced;
}
#endif

void WaterRenderObjClass::setupModernWaterShader(Bool river, Bool heightCorrection, Bool waveCage, Bool rotorHeight, Bool turnFlow)
{
#if ZH_MODERN_WATER
	if (!m_useModernWater) return;
	updateModernWaterTextures();
#if ZH_VULKAN_WATER
	const WaterScreenReflection::Mode mode = WaterScreenReflection::ResolveRuntime(
		TheGlobalData ? TheGlobalData->m_waterReflection : 2,
		WaterPerformanceSettings::Applied().sceneReflections);
	const Bool pathReady = m_waterPathReady;
	const Bool reflection = (m_pReflectionTexture || pathReady) && !m_renderingMirror &&
		m_reflectionAreaMax.X > m_reflectionAreaMin.X && m_reflectionAreaMax.Y > m_reflectionAreaMin.Y &&
		(WaterScreenReflection::UsesMirror(mode) || WaterScreenReflection::IsPathTraced(mode) || pathReady);
#else
    const Bool reflection = m_pReflectionTexture && !m_renderingMirror &&
        m_reflectionAreaMax.X > m_reflectionAreaMin.X && m_reflectionAreaMax.Y > m_reflectionAreaMin.Y;
#endif
	TextureClass *mirror = reflection && m_pReflectionTexture ? m_pReflectionTexture : m_whiteTexture;
	if (!mirror->Is_Initialized()) mirror->Init();
	DX8Wrapper::Set_DX8_Texture(1, mirror->Peek_D3D_Texture());
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
	const D3DXVECTOR4 parameters(m_modernWaveTime,
		river ? 1.0f : 0.0f, reflection ? 1.0f : 0.0f, m_reflectionLevel);
	const D3DXVECTOR4 area(m_reflectionAreaMin.X, m_reflectionAreaMin.Y,
		m_reflectionAreaMax.X, m_reflectionAreaMax.Y);
	const Coord3D &sun = TheGlobalData->m_terrainLightPos[0];
	const RGBColor &colour = TheGlobalData->m_terrainDiffuse[0];
	const D3DXVECTOR4 direction(-sun.x, -sun.y, -sun.z, 0.0f);
	// Projected water has uniform opacity. Move it out of the vertex while
	// blue/alpha carry signed current, preserving obstacle red and foam green.
	const Real opacity=Real((m_settings[m_tod].waterDiffuse>>24)&255)/255.f;
	D3DXVECTOR4 light(colour.red, colour.green, colour.blue, turnFlow ? 2.f+opacity : 0.f);
#if ZH_VULKAN_WATER
	// On the moving grid, alpha is the second component of the smooth
	// gradient. Preserve the same uniform opacity as the original mesh.
	if(m_drawingFlood) light.w=Real(((m_settings[m_tod].waterDiffuse>>24)-0x20)&255)/255.f;
#endif
	setModernWaterConstants(1, parameters, 1);
	setModernWaterConstants(2, area, 1);
	setModernWaterConstants(3, direction, 1);
	setModernWaterConstants(4, light, 1);
#if ZH_VULKAN_WATER
	// Refresh the packet for every Modern water draw, including rivers.
	static_assert(unsigned(WaterAircraftRipple::MaxEvents) == unsigned(AircraftWaterRippleCapacity),
		"aircraft producer and shader packet capacities must agree");
	float ripplePacket[WaterAircraftRipple::Registers][4] = {};
	AircraftWaterRipple ripples[WaterAircraftRipple::MaxEvents];
	const unsigned aircraftCount = AircraftEffects_copyWaterRipples(ripples, WaterAircraftRipple::MaxEvents);
	for (unsigned i=0; i<aircraftCount; ++i) {
		const AircraftWaterRipple &r=ripples[i];
		const unsigned first=WaterAircraftRipple::HeaderRegisters+i*WaterAircraftRipple::EventRegisters;
		float *a=ripplePacket[first], *b=ripplePacket[first+1], *c=ripplePacket[first+2];
		const float reach=r.radius;
		a[0]=r.x; a[1]=r.y; a[2]=r.level; a[3]=reach;
		b[0]=r.directionX; b[1]=r.directionY; b[2]=r.strength; b[3]=r.age;
		c[0]=float(r.kind);
		float *bounds=ripplePacket[1];
		if (!i) {
			bounds[0]=r.x-reach; bounds[1]=r.y-reach;
			bounds[2]=r.x+reach; bounds[3]=r.y+reach;
		} else {
			bounds[0]=min(bounds[0],r.x-reach); bounds[1]=min(bounds[1],r.y-reach);
			bounds[2]=max(bounds[2],r.x+reach); bounds[3]=max(bounds[3],r.y+reach);
		}
	}
	const unsigned rippleCount=WaterInteractions::published().append(ripplePacket,aircraftCount,
		river ? nullptr : &m_modernOpticalLevel,m_modernFoamFixedGrid,waterPictureDelay());
	setModernWaterConstants(WaterAircraftRipple::Register, &ripplePacket[0][0],
		rippleCount ? WaterAircraftRipple::HeaderRegisters+rippleCount*WaterAircraftRipple::EventRegisters : 1);
#endif
	WorldHeightMap *map = TheTerrainRenderObject ? TheTerrainRenderObject->getMap() : NULL;
	const D3DXVECTOR4 terrain(map ? map->getBorderSize() * MAP_XY_FACTOR : 0.0f,
		m_modernHeightSide * MAP_XY_FACTOR, 255.0f * MAP_HEIGHT_SCALE, m_modernHeightTexture ? 1.0f : 0.0f);
	setModernWaterConstants(5, terrain, 1);
	TextureClass *optical = river ? NULL : modernWaterOpticalTexture(m_modernOpticalLevel);
	D3DXVECTOR4 optics(TheWaterTransparency->m_transparentWaterDepth,
		TheWaterTransparency->m_minWaterOpacity, optical ? 1.0f : 0.0f,
		heightCorrection && !river ? (rotorHeight ? 3.0f : 1.0f) : (rotorHeight ? -1.0f : 0.0f));
#if ZH_VULKAN_WATER
	// The fixed flood grid carries flow coordinates, with or without aircraft wakes.
	if(m_drawingFlood) optics.w=rotorHeight ? -3.f : -2.f;
#endif
	setModernWaterConstants(6, optics, 1);
	D3DXVECTOR4 materialColor, materialParameters, materialOptics, materialSurface;
	getModernWaterMaterial(&materialColor.x, &materialParameters.x, &materialOptics.x, &materialSurface.x);
#if ZH_VULKAN_WATER
	// The checkbox also gates the clarity supplied by material rules.
	if (!TheGlobalData->m_underwaterClarity)
		materialOptics.x = 0.0f;
	else if (!ModernWater::UsesOriginalGraphics() && !river && WaterUnderwaterClarity::Supported())
		materialOptics.x = max(materialOptics.x, WaterUnderwaterClarity::Strength);
	materialParameters.w = pathReady ? 2.0f
		: (WaterScreenReflection::Traces(mode) || WaterScreenReflection::IsPathTraced(mode) ? 1.0f : 0.0f);
	if (pathReady && m_waterPathReproject) {
		WaterPathTracing::ProjectionRows rows;
		if (WaterPathTracing::HeldProjection(m_waterPathView,rows)) {
			setModernWaterConstants(WaterPathTracing::HeldProjectionRegister,rows[0],3);
			materialParameters.w = 3.0f;
		}
	}
#endif
	setModernWaterConstants(ModernWaterMaterial::RegisterColor, materialColor, 1);
	setModernWaterConstants(ModernWaterMaterial::RegisterParameters, materialParameters, 1);
	materialOptics.z = m_modernFordsReady ? 1.f : 0.f;
#if ZH_VULKAN_WATER
	// Request one shared current over the entire Enhanced river, even on
	// patches that have no crossing. The backend confirms FFT availability.
	materialOptics.w = river && usesRiverFft() ? 1.f : 0.f;
#endif
	setModernWaterConstants(ModernWaterMaterial::RegisterOptics, materialOptics, 1);
	setModernWaterConstants(ModernWaterMaterial::RegisterSurface, materialSurface, 1);
	const RGBColor &ambient = TheGlobalData->m_terrainAmbient[0];
	const D3DXVECTOR4 hullParameters(river ? 0.0f : float(m_modernHulls.size()), ambient.red, ambient.green, ambient.blue);
	setModernWaterConstants(7, hullParameters, 1);
	// Match the terrain's authored ambient + up to three directional lights. Reset all
	// fill slots on every draw so a later one-light map cannot inherit old illumination.
	D3DXVECTOR4 foamFillLights[4] = {D3DXVECTOR4(0, 0, 0, 0), D3DXVECTOR4(0, 0, 0, 0),
		D3DXVECTOR4(0, 0, 0, 0), D3DXVECTOR4(0, 0, 0, 0)};
	foamFillLights[0].w = TheGlobalData->m_numGlobalLights > 0 ? 1.0f : 0.0f;
	for (Int lightIndex = 1; lightIndex < min(3, TheGlobalData->m_numGlobalLights); ++lightIndex) {
		const Coord3D &position = TheGlobalData->m_terrainLightPos[lightIndex];
		const RGBColor &diffuse = TheGlobalData->m_terrainDiffuse[lightIndex];
		Vector3 fillDirection(-position.x, -position.y, -position.z);
		const float magnitude = fillDirection.Length();
		if (magnitude > 0.000001f) fillDirection /= magnitude;
		else fillDirection = Vector3(0, 0, 0);
		const Int slot = (lightIndex - 1) * 2;
		foamFillLights[slot].x = fillDirection.X;
		foamFillLights[slot].y = fillDirection.Y;
		foamFillLights[slot].z = fillDirection.Z;
		foamFillLights[slot + 1] = D3DXVECTOR4(diffuse.red, diffuse.green, diffuse.blue, 0);
	}
	setModernWaterConstants(90, &foamFillLights[0].x, 4);
	if (!river && !m_modernHulls.empty()) {
		setModernWaterConstants(8, &m_modernHulls[0].data[0][0],
			m_modernHulls.size() * WaterHullModel::RegistersPerHull);
		setModernWaterConstants(96, &m_modernContactHulls[0].data[0][0],
			m_modernContactHulls.size() * WaterHullModel::RegistersPerHull);
	}
	if (WaterHullVisual::Enabled()) {
		// Every slot is initialized, including absent hulls and river draws. The backend takes
		// immutable draw snapshots before a different surface can replace these registers.
		float metadata[WaterHullVisualLayout::MaxHulls][4] = {};
		float packets[WaterHullVisualLayout::PacketRegisters][4] = {};
		if (!river) for (unsigned h = 0; h < m_modernVisualHulls.size() && h < WaterHullVisualLayout::MaxHulls; ++h) {
			memcpy(metadata[h], m_modernVisualHulls[h].metadata, sizeof(metadata[h]));
			memcpy(packets[h * WaterHullVisualLayout::RegistersPerHull], m_modernVisualHulls[h].data, sizeof(m_modernVisualHulls[h].data));
		}
		setModernWaterConstants(WaterHullVisualLayout::MetadataRegister,
			&metadata[0][0], WaterHullVisualLayout::MaxHulls);
		setModernWaterConstants(WaterHullVisualLayout::PacketRegister,
			&packets[0][0], WaterHullVisualLayout::PacketRegisters);
	}
	DX8Wrapper::Set_DX8_Texture(4, optical ? optical->Peek_D3D_Texture() : NULL);
#if ZH_VULKAN_WATER
	TextureClass *heading = NULL;
	PosixWaterCleanBind(DX8Wrapper::_Get_D3D_Device(),NULL,NULL,
        m_modernClean && modernWaterMediumApplies(m_modernOpticalLevel, river));
	// A/B experiment only: wind selects the map-aware one-medium evaluator in either movement setting.
	D3DXVECTOR4 prevailing(0, 0, 0, (m_waterMovement.Current() || m_modernWindRequested || ((m_modernShared || m_modernClean) && modernWaterMediumApplies(m_modernOpticalLevel, river))) ? 0.0f : 1.0f);
	if (!river && optical && WaterFftSampling::Enabled())
		for (const ModernOpticalTexture &cached : m_modernOpticalTextures)
			if (cached.level == m_modernOpticalLevel) {
                if(m_modernClean && modernWaterMediumApplies(m_modernOpticalLevel, river)
                    && cached.cleanRotation.keyed && cached.headingTravelAngle==WaterTuning::EffectiveTravelAngle(WaterTuning::Configured())
                    && cached.headingManual==(WaterTuning::Configured()[WaterTuning::TravelMode]!=0))
                    PosixWaterCleanBind(DX8Wrapper::_Get_D3D_Device(),&m_modernCleanDepth,&cached.cleanRotation.image,true);
				heading = cached.heading;
				prevailing.x = cached.prevailingRotation;
				prevailing.y = cached.swellStep;
				prevailing.z = cached.localStep;
				break;
			}
	if(m_modernClean && WaterCleanProfile::Get().nodepth && heading && !river && modernWaterMediumApplies(m_modernOpticalLevel, river))prevailing.x+=16;
	DX8Wrapper::Set_DX8_Texture(11, heading ? heading->Peek_D3D_Texture() : NULL);
	setModernWaterConstants(WaterWaveHeading::PrevailingRegister, prevailing, 1);
#endif
	bindModernWaterFoam(m_modernOpticalLevel, river);
	bindModernWaterCoastal(m_modernOpticalLevel, river);
	TextureClass *heightTexture = m_modernHeightTexture;
	if (waveCage && !river && heightCorrection)
		for (const ModernOpticalTexture &cached : m_modernOpticalTextures)
			if (cached.level == m_modernOpticalLevel && cached.waveCage) {
				heightTexture = cached.waveCage;
				break;
			}
	DX8Wrapper::Set_DX8_Texture(2, heightTexture ? heightTexture->Peek_D3D_Texture() : NULL);
	if (m_modernBedTexture) {
		DX8Wrapper::Set_DX8_Texture(7, m_modernBedTexture->Peek_D3D_Texture());
		// Sampling policy is local to the POSIX water draw, leaving the device's stage-7 state intact.
	}
	// The modern surface carries displacement damping and its original elevation in UV1.
	// Only the new flat-patch mesh uses UV0 for a geometric height correction. Legacy grids
	// and rivers retain their authored base UVs; stale texture matrices must not transform metadata.
	if (heightCorrection && !river) {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|0);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	}
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_TEXCOORDINDEX, 1);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
	// The optical field covers the heightmap; the sea past its edge (addSkirtSeas) reads the edge's texels
	// on, as Direct3D 11's linear clamp sampler gives them.  Direct3D 9 left the stage on its wrap, which laid
	// the far side's field over it, and on the device's point filter.
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
#endif
}

#if ZH_MODERN_WATER
Bool WaterRenderObjClass::uploadFordField(TextureClass *texture) const
{
	if (!texture || m_modernFordField.empty() || texture->Get_Mip_Level_Count() < 2) return FALSE;
	SurfaceClass *surface = texture->Get_Surface_Level(1);
	if (!surface) return FALSE;
	const Int side = m_modernHeightSide / 2;
	Int pitch = 0;
	void *bits = surface->Lock(&pitch);
	const Bool uploaded = bits && pitch >= side * 4;
	if (uploaded) for (Int y = 0; y < side; ++y)
		memcpy(static_cast<char *>(bits) + y*pitch, &m_modernFordField[size_t(y)*side], side*4);
	if (bits) surface->Unlock();
	REF_PTR_RELEASE(surface);
	return uploaded;
}
#endif

// Bed material detail and its mip chain are generated once and ship with the executable.
// The terrain fallback refreshes when the map heights or dimensions change.
#if ZH_VULKAN_WATER
Bool WaterRenderObjClass::updateDistantWaterHeights(const UnsignedByte *heights)
{
	if (!m_modernHeightTexture || !m_modernOpticalPolygonsValid || m_modernFordsChanged ||
		m_modernCoastalReady || m_modernShared || !m_modernWaveSourceReady) return FALSE;
	std::vector<float> levels;
	for (const auto &entry : m_modernOpticalTextures) {
		if (!entry.texture) return FALSE;
		levels.push_back(entry.level);
	}
	const Int width=m_modernHeightWidth, height=m_modernHeightHeight, side=m_modernHeightSide;
	if (!WaterOpticalContext::DistantHeightEdit(m_modernHeights.data(), heights, width, height,
		m_modernHeightBorder, MAP_XY_FACTOR, MAP_HEIGHT_SCALE, m_modernOpticalPolygons, levels)) return FALSE;

	// The shader samples terrain even outside authored water. Keep the cage
	// radii and support, the medium's depth and the separate ford mip intact.
	auto patch = [&](TextureClass *texture, Bool cage) {
		SurfaceClass *surface = texture->Get_Surface_Level();
		if (!surface) return false;
		Int pitch = 0;
		void *bits = surface->Lock(&pitch);
		const bool ready = bits && pitch >= side * 4;
		if (ready) {
			for (Int y=0; y<side; ++y) {
				auto *row = (UnsignedInt *)((char *)bits+y*pitch);
				for (Int x=0; x<side; ++x) {
					const size_t n = size_t(min(y,height-1))*width+min(x,width-1);
					const UnsignedInt h = heights[n];
					if (h == m_modernHeights[n]) continue;
					if (cage) row[x] = (row[x] & 0xff00ffffu) | (h<<16);
					else row[x] = (h<<16) | (m_modernMediumReady ? row[x] & 0xff00u : h<<8) | h;
				}
			}
		}
		if (bits) surface->Unlock();
		REF_PTR_RELEASE(surface);
		return ready;
	};
	if (!patch(m_modernHeightTexture,FALSE)) return FALSE;
	for (const auto &entry : m_modernOpticalTextures)
		if (entry.waveCage && !patch(entry.waveCage,TRUE)) return FALSE;

	memcpy(m_modernHeights.data(), heights, m_modernHeights.size());
	clearModernWaterMeshCaches();
	return TRUE;
}
#endif

void WaterRenderObjClass::updateModernWaterTextures(void)
{
#if ZH_MODERN_WATER
	if (!m_modernBedTexture) {
		const Int side=256;
		std::vector<UnsignedInt> pixels(side*side);
		for (Int y=0;y<side;++y) for (Int x=0;x<side;++x) pixels[y*side+x]=WaterBedMaterial::Texel(x,y,side);
		m_modernBedTexture=NEW_REF(TextureClass,(side,side,WW3D_FORMAT_A8R8G8B8,MIP_LEVELS_ALL));
		for (Int size=side,level=0;size>0;size/=2,++level) {
			SurfaceClass *surface=m_modernBedTexture->Get_Surface_Level(level);
			Int pitch; void *bits=surface->Lock(&pitch);
			if (bits) {
				for (Int y=0;y<size;++y) memcpy((char*)bits+y*pitch,&pixels[y*size],size*4);
				surface->Unlock();
			}
			REF_PTR_RELEASE(surface);
			if (size==1) break;
			std::vector<UnsignedInt> mip(size*size/4);
			for (Int y=0;y<size/2;++y) for (Int x=0;x<size/2;++x) {
				UnsignedInt packed=0;
				for (Int shift=0;shift<32;shift+=8) {
					UnsignedInt sum=0;
					for (Int j=0;j<2;++j) for (Int i=0;i<2;++i) sum+=(pixels[(2*y+j)*size+2*x+i]>>shift)&255;
					packed|=((sum+2)/4)<<shift;
				}
				mip[y*(size/2)+x]=packed;
			}
			pixels.swap(mip);
		}
	}
	WorldHeightMap *map = TheTerrainRenderObject ? TheTerrainRenderObject->getMap() : NULL;
	if (!map || map->getXExtent()<=0 || map->getYExtent()<=0 || !map->getDataPtr()) {
		m_modernBowAdmissions.Clear();
		if(m_modernHeightMap || m_modernShoreReady) invalidateModernWaterShore();
		clearModernWaterOpticalTextures();
		REF_PTR_RELEASE(m_modernHeightTexture);
		m_modernFordsReady=FALSE;
		m_modernFordField.clear();
		m_modernHeights.clear();
		m_modernHeightWidth=0; m_modernHeightHeight=0; m_modernHeightSide=0; m_modernHeightBorder=-1;
		m_modernHeightMap=NULL; m_modernHeightData=NULL;
		return;
	}
	const Int width = map->getXExtent(), height = map->getYExtent();
	const size_t count = (size_t)width * height;
	const Bool sameMap=map == m_modernHeightMap && map->getDataPtr() == m_modernHeightData &&
		map->getBorderSize() == m_modernHeightBorder && width == m_modernHeightWidth && height == m_modernHeightHeight &&
		m_modernHeights.size() == count;
	const Bool sameTerrain=sameMap && memcmp(m_modernHeights.data(), map->getDataPtr(), count) == 0;
	if(sameTerrain && m_modernHeightTexture && !m_modernFordsChanged) return;
#if ZH_VULKAN_WATER
	if (sameMap && !sameTerrain && updateDistantWaterHeights(map->getDataPtr())) return;
#endif
	if(!sameTerrain) invalidateModernWaterShore();
	if(m_modernHeightMap && (m_modernHeightMap!=map || m_modernHeightData!=map->getDataPtr())) { clearModernWaterFoam();m_modernBowAdmissions.Clear(); }
	clearModernWaterOpticalTextures();
	const bool rebuildField = m_modernFordsChanged || map->getBorderSize() != m_modernHeightBorder;
	m_modernHeightMap=map; m_modernHeightData=map->getDataPtr();
	m_modernHeightBorder=map->getBorderSize();
	m_modernHeights.assign(map->getDataPtr(), map->getDataPtr() + count);
	if (rebuildField || width != m_modernHeightWidth || height != m_modernHeightHeight || !m_modernHeightTexture) {
		REF_PTR_RELEASE(m_modernHeightTexture);
		m_modernHeightSide = 1; while (m_modernHeightSide < max(width,height)) m_modernHeightSide *= 2;
		WaterFord::Rasterize(m_modernFords, m_modernHeightSide/2, 2*MAP_XY_FACTOR,
			m_modernHeightBorder*MAP_XY_FACTOR, MAP_HEIGHT_SCALE, m_modernFordField);
		m_modernHeightTexture = NEW_REF(TextureClass, (m_modernHeightSide, m_modernHeightSide,
			WW3D_FORMAT_A8R8G8B8, m_modernFordField.empty() ? MIP_LEVELS_1 : MIP_LEVELS_2));
		m_modernFordsReady = uploadFordField(m_modernHeightTexture);
		m_modernFordsChanged = FALSE;
	}
	m_modernHeightWidth = width; m_modernHeightHeight = height;
	SurfaceClass *surface = m_modernHeightTexture->Get_Surface_Level();
	Int pitch; void *bits = surface->Lock(&pitch);
	if (bits) {
		for (Int y = 0; y < m_modernHeightSide; ++y) for (Int x = 0; x < m_modernHeightSide; ++x) {
			const UnsignedInt h = map->getHeight(min(x,width-1), min(y,height-1));
			// Alpha zero makes the height-only fallback explicitly opt out of wave cages.
			((UnsignedInt *)((char *)bits+y*pitch))[x] = (h<<16) | (h<<8) | h;
		}
		surface->Unlock();
	}
	REF_PTR_RELEASE(surface);
#endif
}

#if ZH_VULKAN_WATER
void WaterRenderObjClass::describeWaterPipelines(RenderWarmupOptions &water) const
{
	water.RiverFft = usesRiverFft();
	// The menu skips the match's static water pass. Read its authored
	// polygons too, before the hidden view builds the optical masks.
	if (water.Phase == RenderWarmupPhase::BeginMapLoad || water.ShellMap) {
		water.FloodGrid = TheTerrainLogic && TheTerrainLogic->getWaypointByName("WaveGuide1");
		// The map file is in memory. Optical masks, skirt seas and saved heights are settled
		// later, so the final pass checks the exact draw list before the first gameplay frame.
		Int firstLevel = 0;
		for (const PolygonTrigger *p = PolygonTrigger::getFirstPolygonTrigger(); p; p = p->getNext()) {
			if (!p->isWaterArea() || p->getNumPoints() < 3) continue;
			if (p->isRiver()) {
				water.Rivers = true;
			} else {
				if (!water.MainLevel) firstLevel = p->getPoint(0)->z;
				water.MainLevel = true;
				for (Int i = 0; i < p->getNumPoints() && !water.OtherLevels; ++i)
					water.OtherLevels = p->getPoint(i)->z != firstLevel;
			}
		}
		water.OpenSea = water.MainLevel && m_waterMovement.Current();
		return;
	}
	water.FloodGrid = TheTerrainLogic && TheTerrainLogic->getWaterGrid()->isMotionEnabled();
	water.OpenSea = m_waterMovement.Current() && std::any_of(m_modernOpticalTextures.begin(), m_modernOpticalTextures.end(),
		[](const ModernOpticalTexture &level) { return level.localMask.Valid(); });
	for (const auto &polygon : m_waterPolygonsForDraw) {
		if (polygon.points.size() < 3) continue;
		if (polygon.river) {
			water.Rivers = true;
			continue;
		}
		// A sloped polygon can contribute patches on either side of the main-level selection.
		for (const auto &point : polygon.points) {
			if (m_modernClean && modernWaterMediumApplies(point.z))
				water.MainLevel = true;
			else
				water.OtherLevels = true;
		}
	}
}
#endif

void WaterRenderObjClass::prewarmStaticMapData(void)
{
#if ZH_MODERN_WATER
	const char *enabled = getenv("ZH_WATER_PREWARM");
	if ((enabled && strcmp(enabled,
		"0") == 0) || !TheGlobalData || TheGlobalData->m_noRenderDevice ||
		!TheGameLogic || TheGameLogic->isInShellGame() || !DX8Wrapper::_Get_D3D_Device() ||
		!m_trapezoidWaterPixelShader || !wantsModernWater())
		return;
	WorldHeightMap *map = TheTerrainRenderObject ? TheTerrainRenderObject->getMap() : NULL;
	if (!map || !map->getDataPtr() || map->getXExtent() < 2 || map->getYExtent() < 2 ||
		map->getXExtent() > 2048 || map->getYExtent() > 2048 || map->getBorderSize() < 0 ||
		map->getBorderSize() > (map->getXExtent() - 2) / 2 || map->getBorderSize() > (map->getYExtent() - 2) / 2)
		return;
	// Only an actual style transition or changed map inputs may invalidate caches.
	// No shore-history Install/Advance, foam update or presentation clock runs here.
	synchronizeWaterStyle();
	takeWaterPolygonsForDraw();
	if (m_waterPolygonsForDraw.empty())
		return;
	const char *traceOption = getenv("ZH_WATER_PRELOAD_TRACE");
	const bool trace = traceOption && strcmp(traceOption, "0") != 0;
	const double begin = trace ? modernWaterProfileMilliseconds() : 0;
	const Real waterTime = m_modernWaveTime;
#if ZH_VULKAN_WATER
	PosixGpuTimingLoadMarker("water-prewarm-start", TheGameLogic->getFrame());
#endif
	if (trace)
		fprintf(stderr, "water-preload: {\"version\":1,\"phase\":\"begin\",\"logic\":%u,\"picture\":%u,\"water_time\":%.9g,\"revision\":%llu}\n",
			unsigned(TheGameLogic->getFrame()), unsigned(WW3D::Get_Frame_Count()), double(waterTime),
			(unsigned long long) m_modernShoreRevision);
	updateModernWaterTextures();
	refreshModernWaterOpticalPolygons();
	const double inputsDone = trace ? modernWaterProfileMilliseconds() : 0;
	std::vector<double> flatLevels;
	if (m_modernOpticalPolygonsValid)
		for (const auto &polygon : m_modernOpticalPolygons) {
			if (polygon.points.size() < 3)
				continue;
			const double level = polygon.points[0].z;
			bool flat = true;
			for (const auto &p : polygon.points)
				flat = flat && fabs(double(p.z) - level) < .01;
			if (flat && std::find(flatLevels.begin(), flatLevels.end(), level) == flatLevels.end())
				flatLevels.push_back(level);
		}
	std::sort(flatLevels.begin(), flatLevels.end());
	// Match the existing client-update admission order without installing history.
	if (m_modernOpticalPolygonsValid && !m_modernHeights.empty()
		&& flatLevels.size() <= WaterShoreHistory::MaxLevels)
		for (double level : flatLevels)
			modernWaterOpticalTexture(Real(level));
	// Render's authored order remains authoritative for overflow/nonflat levels.
	if (m_modernOpticalPolygonsValid)
		for (const auto &polygon : m_modernOpticalPolygons)
			if (!polygon.points.empty())
				modernWaterOpticalTexture(polygon.points[0].z);
#if ZH_VULKAN_WATER
	// The moving grid has a separate base elevation. It can be the first
	// water drawn, even before an upstream reservoir starts to empty.
	if (TheTerrainLogic && m_modernOpticalPolygonsValid &&
		m_modernOpticalPolygons.size() < WaterOpticalContext::MaxLevels) {
		WaterGrid *grid = TheTerrainLogic->getWaterGrid();
		if (grid->isMotionEnabled() && grid->getMeshData()) {
			Matrix3D transform;
			grid->getTransform(&transform);
			modernWaterOpticalTexture(transform.Get_Z_Translation());
		}
	}
#endif
	const double opticalDone = trace ? modernWaterProfileMilliseconds() : 0;
#if ZH_VULKAN_WATER
	// The initial camera can miss a second lake entirely. Its optical field,
	// cage and heading are already decoded here, but otherwise their first
	// GPU transfer lands in the middle of a pan. Leave view-dependent foam
	// alone and bound speculative uploads on large maps.
	if (m_modernOpticalTextures.size() > 1 && TheGlobalData->m_loadScreenRender &&
		!LogicThread::isInsideWindow() && W3DDisplay::isRenderPreloadingEnabled()) {
		size_t remaining = 16u * 1024 * 1024;
		for (const auto &entry : m_modernOpticalTextures) {
			for (auto *texture : {entry.texture, entry.waveCage, entry.heading}) {
				if (!texture) continue;
				const size_t bytes = size_t(texture->Get_Width()) * texture->Get_Height() * sizeof(uint32_t);
				if (bytes <= remaining && Preload_Render_Image(DX8Wrapper::_Get_D3D_Device(), texture->Peek_D3D_Base_Texture()))
					remaining -= bytes;
			}
		}
	}
#endif
	size_t proofLevels = 0, proofReady = 0, proofBuildsBefore = 0, proofBuildsAfter = 0, proofBytes = 0,
		proofEntries = 0;
#if ZH_VULKAN_WATER
	std::vector<double> exactLevels;
	if (m_modernOpticalPolygonsValid)
		for (const auto &polygon : m_modernOpticalPolygons) {
			if (polygon.points.size() < 3)
				continue;
			const double level = polygon.points[0].z;
			bool flat = true;
			for (const auto &p : polygon.points)
				flat = flat && double(p.z) == level;
			if (flat && std::find(exactLevels.begin(), exactLevels.end(), level) == exactLevels.end())
				exactLevels.push_back(level);
		}
	proofLevels = exactLevels.size();
	proofBuildsBefore = m_modernTerrainProofCache.BuildCount();
	// Maps beyond the existing level bound keep their ordinary lazy fallback;
	// warming an eviction cycle would leave the first visible level cold again.
	if (exactLevels.size() <= WaterTerrainCulling::WetNodeCache::MaxEntries)
		for (double level : exactLevels) {
			double ceiling;
			if (WaterTerrainCulling::ProofCeiling(MAP_HEIGHT_SCALE, level,
				WaterSurfaceModel::MaxDisplacement + 0.01f, ceiling) &&
				m_modernTerrainProofCache.Prewarm(m_modernHeights.data(), m_modernHeightWidth, m_modernHeightHeight,
				MAP_HEIGHT_SCALE, ceiling))
				++proofReady;
		}
	proofBuildsAfter = m_modernTerrainProofCache.BuildCount();
	proofBytes = m_modernTerrainProofCache.CachedBytes();
	proofEntries = m_modernTerrainProofCache.EntryCount();
#endif
	const double proofDone = trace ? modernWaterProfileMilliseconds() : 0;
	if (m_modernShoreAttempted != m_modernShoreRevision)
		prepareModernWaterShore();
#if ZH_VULKAN_WATER
	PosixGpuTimingLoadMarker("water-prewarm-end", TheGameLogic->getFrame());
#endif
	if (trace) {
		size_t opticalReady = 0, headingReady = 0, cageReady = 0;
		for (const auto &field : m_modernOpticalTextures) {
			opticalReady += field.texture != NULL;
			cageReady += field.waveCage != NULL;
#if ZH_VULKAN_WATER
			headingReady += field.heading != NULL;
#endif
		}
		const double end = modernWaterProfileMilliseconds();
		fprintf(stderr, "water-preload: {\"version\":1,\"phase\":\"ready\",\"logic\":%u,\"picture\":%u,\"revision\":%llu,\"water_time_before\":%.9g,\"water_time_after\":%.9g,\"cpu_ms\":%.6f,\"inputs_ms\":%.6f,\"optical_ms\":%.6f,\"proof_ms\":%.6f,\"shore_prepare_ms\":%.6f,\"width\":%d,\"height\":%d,\"polygons\":%zu,\"flat_levels\":%zu,\"optical_entries\":%zu,\"optical_ready\":%zu,\"heading_ready\":%zu,\"cage_ready\":%zu,\"proof_levels\":%zu,\"proof_ready\":%zu,\"proof_builds_before\":%zu,\"proof_builds_after\":%zu,\"proof_entries\":%zu,\"proof_bytes\":%zu,\"shore_prepared_revision\":%llu,\"shore_prepare_result\":%u,\"shore_prepared_cells\":%zu,\"shore_prepared_edges\":%zu,\"shore_prepared_tiles\":%zu,\"shore_ready\":%u}\n",
			unsigned(TheGameLogic->getFrame()), unsigned(WW3D::Get_Frame_Count()),
			(unsigned long long) m_modernShoreRevision,
			double(waterTime), double(m_modernWaveTime), end - begin, inputsDone - begin, opticalDone - inputsDone,
			proofDone - opticalDone, end - proofDone,
			m_modernHeightWidth, m_modernHeightHeight, m_modernOpticalPolygons.size(), flatLevels.size(),
			m_modernOpticalTextures.size(),
			opticalReady, headingReady, cageReady, proofLevels, proofReady, proofBuildsBefore, proofBuildsAfter,
			proofEntries, proofBytes,
			(unsigned long long) m_modernShorePreparation.revision, unsigned(m_modernShorePreparation.result),
			m_modernShorePreparation.topology.Cells().size(), m_modernShorePreparation.topology.Edges().size(),
			m_modernShorePreparation.source.Support().TileCount(), unsigned(m_modernShoreReady));
	}
#endif
}

void WaterRenderObjClass::clearModernWaterMeshCaches(void)
{
	m_modernProjectedSamples.Clear();
#if ZH_VULKAN_WATER
	// Geometry and culling proofs depend on the exact terrain bytes.
	m_modernTopologyCache.Clear();
    m_modernRotorSubdivision.Clear();
    m_modernRotorCollection.Clear();
	m_modernPreparedMeshCache.Clear();
    m_modernStaticPreparation.Clear();
	m_modernTerrainProofCache.Clear();
	m_modernStaticSamples.Clear();
	m_modernCacheSettingsValid = FALSE;
#endif
	m_modernObstacleIndex.Clear();
}

void WaterRenderObjClass::clearModernWaterOpticalTextures(bool replacingLevel)
{
	clearModernWaterMeshCaches();
#if ZH_VULKAN_WATER
	m_modernWaveSourceReady = FALSE;
	m_modernWaveSourcePresent = FALSE;
	// A/B experiment only: share the static terrain/shoreline cache lifetime.
	m_modernMediumReady = FALSE;
	m_modernMediumDepth = WaterMediumDepth::Field{};
	m_modernCleanDepth = WaterCleanPrecompute::Image{};
	// Invalidate bindings in either case. A consecutive reservoir level can
	// fully rewrite the same depth and rotation textures with new revisions.
	if (replacingLevel)
		PosixWaterCleanBind(DX8Wrapper::_Get_D3D_Device(),nullptr,nullptr,false);
	else {
		PosixWaterCleanClear(DX8Wrapper::_Get_D3D_Device());
		if (m_reservoirWork) REF_PTR_RELEASE(m_reservoirWork->spareHeading);
	}
    if(m_modernClean)WaterTuning::SetMapDirection(0,0,false);
	m_modernSharedField = WaterSharedField::Field{};
#endif
	for (size_t i=0;i<m_modernOpticalTextures.size();++i) {
		REF_PTR_RELEASE(m_modernOpticalTextures[i].texture);
		REF_PTR_RELEASE(m_modernOpticalTextures[i].waveCage);
#if ZH_VULKAN_WATER
		REF_PTR_RELEASE(m_modernOpticalTextures[i].heading);
#endif
	}
	m_modernOpticalTextures.clear();
}

void WaterRenderObjClass::refreshModernWaterOpticalPolygons(void)
{
#if ZH_MODERN_WATER
	std::vector<WaterOpticalContext::Polygon> polygons;
	size_t points=0;
	Bool valid=TRUE;
	for (size_t p=0;p<authoredWaterPolygonCount();++p) {
        const WaterPolygonForDraw &waterPolygon=m_waterPolygonsForDraw[p];
		const WaterPolygonForDraw *trigger=&waterPolygon;
		if (!trigger->isWaterArea() || trigger->isRiver() || trigger->getNumPoints()<3) continue;
		if ((size_t)trigger->getNumPoints()>WaterOpticalContext::MaxPoints-points) { valid=FALSE; break; }
		points+=trigger->getNumPoints();
		WaterOpticalContext::Polygon polygon;
		polygon.points.reserve(trigger->getNumPoints());
		for (Int i=0;i<trigger->getNumPoints();++i) {
			const ICoord3D *p=trigger->getPoint(i);
			polygon.points.push_back({(float)p->x,(float)p->y,(float)p->z});
		}
		polygons.push_back(polygon);
	}
	if (valid!=m_modernOpticalPolygonsValid || !WaterOpticalContext::SamePolygons(polygons,m_modernOpticalPolygons)) {
		bool replacingLevel = false;
#if ZH_VULKAN_WATER
		// A change to the reservoir cannot affect the fixed grid's empty
		// optical mask if neither polygon set contains its level. Transfer
		// ownership before releasing the other levels and their GPU textures.
		ModernOpticalTexture grid = {0, NULL};
		if (valid && m_modernOpticalPolygonsValid && m_drawnMotionEnabled &&
			m_modernOpticalPolygons.size()==1 && polygons.size()==1 && m_modernClean) {
			const Real z = m_drawnTransform.Get_Z_Translation();
			const Real oldLevel = m_modernOpticalPolygons[0].points[0].z;
			const Real newLevel = polygons[0].points[0].z;
			if (fabsf(oldLevel-z) >= 1 && fabsf(newLevel-z) >= 1 &&
				WaterReservoir::SingleLevel(m_modernOpticalPolygons, oldLevel) &&
				WaterReservoir::SingleLevel(polygons, newLevel)) {
				replacingLevel = m_reservoirWork && oldLevel == newLevel + 1 && m_modernHeightSide <= 512;
				for (auto &entry : m_modernOpticalTextures) {
					if (!grid.texture && entry.level == z && entry.texture && entry.heading)
						std::swap(grid,entry);
					else if (replacingLevel && entry.level == oldLevel && !m_reservoirWork->spareHeading)
						std::swap(m_reservoirWork->spareHeading,entry.heading);
				}
			}
		}
#endif
		invalidateModernWaterShore();
		clearModernWaterOpticalTextures(replacingLevel);
#if ZH_VULKAN_WATER
		if (grid.texture) m_modernOpticalTextures.push_back(std::move(grid));
#endif
		if(m_modernOpticalPolygonsValid) { clearModernWaterFoam();m_modernBowAdmissions.Clear(); }
		m_modernOpticalPolygons.swap(polygons);
		m_modernOpticalPolygonsValid=valid;
	}
#endif
}

#if ZH_VULKAN_WATER && ZH_MODERN_WATER
// Both movement modes upload packed heading words with repeated edge cells in the
// square texture padding. The returned reference belongs to the optical cache.
// Retain the count type: the compatibility layout used signed width/pitch arithmetic,
// while the packed map-aware layout used WaterLocalWaveField::TexelsPerCell (size_t).
template <typename WordCount>
static TextureClass *uploadModernWaterHeading(const std::vector<uint32_t> &texels,
	Int width, Int height, Int side, WordCount wordsPerCell,
	const WaterMediumDepth::Field *medium = NULL, bool mediumActive = true,
	const WaterSharedField::Field *shared = NULL, TextureClass **spare = nullptr)
{
	// A/B experiment only: append D without overwriting the cage texture's G/B radii.
	// Clean rotation atlas (sampled RGBA): 0=U(RG),grad(BA); 1=amplitude(R),
	// validity(A),local bank(GB); 2/3=local phase/grad; 4=local amplitudes(RG),
	// influence(B),residual(A); 5=shore XY(RB),D(G),validity+confidence(A);
	// 6=shore distance(R). Words 0-4 keep the default map-aware layout intact.
	const bool shore = medium && WaterCleanSpectrum::Enabled() && WaterCleanShore::Enabled();
	const WordCount stride = wordsPerCell + (medium ? 1 : 0) + (shore ? 1 : 0);
	TextureClass *texture = nullptr;
	if (spare && *spare) {
		std::swap(texture,*spare);
		if (texture->Get_Width() != stride * side || texture->Get_Height() != side * (shared ? 3 : 1))
			REF_PTR_RELEASE(texture);
	}
	if (!texture) texture = NEW_REF(TextureClass,
		(stride * side, side * (shared ? 3 : 1), WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_1));
	SurfaceClass *surface = texture ? texture->Get_Surface_Level() : NULL;
	Int pitch = 0;
	void *bits = surface ? surface->Lock(&pitch) : NULL;
	const Bool uploaded = bits && pitch >= side * stride * 4;
	if (uploaded)
		for (Int y = 0; y < side; ++y)
			for (Int x = 0; x < side; ++x) {
				const size_t n = size_t(min(y, height - 1)) * width + min(x, width - 1);
				for (unsigned component = 0; component < wordsPerCell; ++component)
					((UnsignedInt *)((char *)bits + y * pitch))[stride * x + component] =
						texels[wordsPerCell * n + component];
				// A/B experiment only: eight amplitude words in two rows below the heading plane.
				if (shared) for (int word=0;word<WaterSharedField::Words;++word)
					((UnsignedInt *)((char *)bits+(side+2*y+word/4)*pitch))[stride*x+word%4] =
						mediumActive ? WaterSharedField::Word(*shared,n,word) : 0;
				// A/B experiment only: neutral deep fallback for other water elevations.
				if (medium) ((UnsignedInt *)((char *)bits + y * pitch))[stride * x + wordsPerCell] =
					(!mediumActive || medium->depth.empty()) ? 0x0000ff00u : (WaterCleanSpectrum::Enabled() && WaterCleanShore::Enabled() ? WaterCleanShore::Word(*medium,n) : 0xff000000u | (uint32_t(WaterMediumDepth::Encode(medium->depth[n])) << 8));
                if (shore) ((UnsignedInt *)((char *)bits + y * pitch))[stride * x + wordsPerCell + 1] =
                    mediumActive ? WaterCleanShore::DistanceWord(*medium,n) : 0x00ff0000u;

			}
	// A successful lock must be released even if its pitch prevented the copy.
	if (bits)
		surface->Unlock();
	REF_PTR_RELEASE(surface);
	if (!uploaded)
		REF_PTR_RELEASE(texture);
	return texture;
}

// The first falling level can add a six MiB heading upload in the same frame
// as the debris and spray. Only stage it on the render thread during loading,
// if the CPU solve already finished. Never wait or touch live water history.
void WaterRenderObjClass::ReservoirWork::preloadHeading(Int side)
{
	if (!job.valid() || side <= 0 || side > 512) return;
	try {
		if (!poll() || !completed || !completed->source ||
			completed->width > side || completed->height > side) return;
		heading = uploadModernWaterHeading(completed->heading.texels, completed->width, completed->height,
			side, WaterLocalWaveField::TexelsPerCell, &completed->medium);
		if (heading)
			Preload_Render_Image(DX8Wrapper::_Get_D3D_Device(), heading->Peek_D3D_Base_Texture());
	} catch (const std::bad_alloc &) {
		// A missing image is retried through the normal path if needed.
	} catch (ErrorCode error) {
		if (error != ERROR_OUT_OF_MEMORY) throw;
	}
}

struct WaterRenderObjClass::ModernWaterHeadingDiagnostics {
	bool enabled;
	std::chrono::steady_clock::time_point start;
};

void WaterRenderObjClass::prepareModernWaterCompatibilityHeading(ModernOpticalTexture &cached, Real level,
	const ModernWaterHeadingDiagnostics &diagnostics)
{
	WaterOpticalContext::Field &field = cached.shoreContext;
	WaterMovementCompatibility::Field heading;
	if (WaterMovementCompatibility::Build(field.wet.data(), field.exposure.data(),
		m_modernHeightWidth, m_modernHeightHeight, MAP_XY_FACTOR, heading)) {
        // A/B experiment only: inactive compatibility levels use the shared atlas dimensions.
        std::vector<uint32_t> packed;
        if(m_modernShared) {
            packed.resize(size_t(m_modernHeightWidth)*m_modernHeightHeight*5,0);
            for(size_t n=0;n<heading.texels.size();++n)packed[n*5]=heading.texels[n];
        }
        TextureClass *headingTexture = m_modernShared
            ? uploadModernWaterHeading(packed,m_modernHeightWidth,m_modernHeightHeight,m_modernHeightSide,
                5,&m_modernMediumDepth,false,&m_modernSharedField)
            : uploadModernWaterHeading(heading.texels,m_modernHeightWidth,m_modernHeightHeight,m_modernHeightSide,1);
		const Bool uploaded = headingTexture != NULL;
		if (uploaded) {
			cached.heading = headingTexture;
			cached.prevailingRotation = WaterMovementCompatibility::Rotation(heading.prevailing);
		}
		if (diagnostics.enabled)
			fprintf(stderr, "water-movement: mode=v3.5.1 level=%.6g cells=%dx%d words=%zu uploaded=%d build-upload-ms=%.3f\n",
				double(level), m_modernHeightWidth, m_modernHeightHeight, heading.texels.size(), int(uploaded),
				std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - diagnostics.start).count());
	}
}

// Publish eligibility only for this map's successfully prepared source medium. Optional
// depth/rotation GPU caches can still fail soft without revoking a valid source selection.
Bool WaterRenderObjClass::prepareModernWaterMedium(const WaterOpticalContext::Field &field, Real level,
    WaterReservoir::Level *ready)
{
    m_modernMediumReady = FALSE;
    if (!m_modernOneMediumWind || !m_modernWaveSourcePresent || level != m_modernWaveSourceLevel)
        return FALSE;
    if (ready)
        m_modernMediumDepth = std::move(ready->medium);
    else if (!WaterMediumDepth::Build(m_modernHeights.data(), field.wet.data(), field.shore.data(),
            m_modernHeightWidth, m_modernHeightHeight, MAP_XY_FACTOR, MAP_HEIGHT_SCALE,
            level, m_modernMediumDepth))
        return FALSE;
    m_modernMediumLevel = level;
    m_modernMediumReady = TRUE;
    return TRUE;
}

Bool WaterRenderObjClass::modernWaterMediumApplies(Real level, Bool river) const
{
    return m_modernMediumReady && !river && fabsf(level - m_modernMediumLevel) < .01f;
}

void WaterRenderObjClass::prepareModernWaterClean(ModernOpticalTexture &cached)
{
    if(!m_modernClean || !modernWaterMediumApplies(cached.level) || !m_modernCleanDepth.revision || !cached.headingGeneration)return;
    const auto &values=WaterTuning::Configured();
    const double angle=WaterTuning::EffectiveTravelAngle(values);const bool manual=values[WaterTuning::TravelMode]!=0;
    if(cached.headingTravelAngle!=angle || cached.headingManual!=manual)return;
    const auto key=WaterCleanPrecompute::MakeKey(cached.headingGeneration,values,m_modernCleanForce,WaterTuning::Enabled());
    if(!cached.cleanRotation.keyed || cached.cleanRotation.key!=key) {
        // On failure, never publish an old setting's angle texture. Keep the packed
        // map inputs; the exact shader evaluator remains a complete fallback.
        WaterCleanPrecompute::Rotation next;
        if(WaterCleanPrecompute::BuildRotation(m_modernMediumDepth,cached.cleanHeadingWords,m_modernHeightSide,
            m_modernHeightBorder,MAP_XY_FACTOR,key,next))cached.cleanRotation=std::move(next);
        else {cached.cleanRotation=WaterCleanPrecompute::Rotation{};cached.cleanRotation.key=key;cached.cleanRotation.keyed=true;return;}
    }
    PosixWaterCleanBind(DX8Wrapper::_Get_D3D_Device(),&m_modernCleanDepth,&cached.cleanRotation.image,true);
}

void WaterRenderObjClass::prepareModernWaterMapAwareHeading(ModernOpticalTexture &cached, Real level,
	const ModernWaterHeadingDiagnostics &diagnostics, WaterReservoir::Level *ready)
{
	WaterOpticalContext::Field &field = cached.shoreContext;
	const auto bridges = ready ? ready->bridges : waterBridgesAt(level);
	std::vector<WaterBodyAnalysis::VisualConnection> connections;
	WaterLocalWaveField::Field heading;
	if (ready) heading = std::move(ready->heading);
	if (!ready || diagnostics.enabled)
		WaterBridgeConnections::Build(field.wet.data(), field.links.data(), m_modernHeightWidth, m_modernHeightHeight,
			m_modernHeightBorder, MAP_XY_FACTOR, bridges, connections);
	const bool allowSource = m_modernWaveSourcePresent && level == m_modernWaveSourceLevel;
	const bool cleanMain = m_modernClean && modernWaterMediumApplies(level);
	const double travelAngle = WaterTuning::EffectiveTravelAngle(WaterTuning::Configured());
	const double radians = travelAngle * WaterFftSpectrum::Pi / 180;
	const WaterWaveHeading::Vector travel = {float(cos(radians)), float(sin(radians))};
	if (ready || WaterLocalWaveField::Build(field.wet.data(), field.exposure.data(), field.links.data(),
		m_modernHeightWidth, m_modernHeightHeight, m_modernHeightBorder, MAP_XY_FACTOR, heading, connections,
		allowSource,
		// A/B experiment only: swell travel-time speed uses the same effective depth.
		!m_modernClean && m_modernOneMediumWind && modernWaterMediumApplies(level) && !m_modernMediumDepth.depth.empty()
			? m_modernMediumDepth.depth.data() : NULL,
		cleanMain && WaterTuning::Configured()[WaterTuning::TravelMode] ? &travel : NULL)) {
		const char *dumpPath = getenv("ZH_WATER_WAVE_FIELD_DUMP");
		char dumpLevel[64];
		snprintf(dumpLevel, sizeof(dumpLevel), ".level-%.6g", double(level));
		if (dumpPath && *dumpPath)
			if (FILE *dump = fopen((std::string(dumpPath) + dumpLevel).c_str(), "wb")) {
				// v2: wet, original exposure, exact links, five RGBA8 words/cell,
				// then native float sea/energy and two floats/direction, all row +Y.
				fprintf(dump, "WAVEFIELD 2 %d %d %d %.9g %.9g %.9g %.9g %.9g %.9g\n",
					m_modernHeightWidth, m_modernHeightHeight, m_modernHeightBorder, double(MAP_XY_FACTOR), double(level),
					double(heading.prevailing.x), double(heading.prevailing.y), double(heading.uStep), double(heading.localStep));
				fwrite(field.wet.data(), 1, field.wet.size(), dump);
				fwrite(field.exposure.data(), 1, field.exposure.size(), dump);
				fwrite(field.links.data(), 1, field.links.size(), dump);
				fwrite(heading.texels.data(), sizeof(uint32_t), heading.texels.size(), dump);
				fwrite(heading.analysis.sea.data(), sizeof(float), field.wet.size(), dump);
				fwrite(heading.analysis.energy.data(), sizeof(float), field.wet.size(), dump);
				fwrite(heading.analysis.direction.data(), sizeof(WaterBodyAnalysis::Direction), field.wet.size(), dump);
				fclose(dump);
			}
		TextureClass *headingTexture = nullptr;
		if (ready && cleanMain && m_reservoirWork && m_reservoirWork->heading) {
			// Matches() has checked terrain, reservoir geometry and bridges.
			// A change of shore packing still requires a fresh atlas.
			const unsigned stride = WaterLocalWaveField::TexelsPerCell + 1 +
				(WaterCleanSpectrum::Enabled() && WaterCleanShore::Enabled());
			TextureClass *warm = m_reservoirWork->heading;
			if (warm->Get_Width() == stride * m_modernHeightSide && warm->Get_Height() == m_modernHeightSide) {
				headingTexture = warm;
				m_reservoirWork->heading = nullptr;
			}
		}
		if (!headingTexture) headingTexture = uploadModernWaterHeading(heading.texels, m_modernHeightWidth,
			m_modernHeightHeight, m_modernHeightSide, WaterLocalWaveField::TexelsPerCell,
			m_modernOneMediumWind ? &m_modernMediumDepth : NULL, modernWaterMediumApplies(level),
			m_modernShared ? &m_modernSharedField : NULL,
			cleanMain && m_reservoirWork ? &m_reservoirWork->spareHeading : nullptr);
		const Bool uploaded = headingTexture != NULL;
		if (uploaded) {
			REF_PTR_RELEASE(cached.heading);
			cached.heading = headingTexture;
			if (cleanMain) {
                cached.headingTravelAngle=travelAngle;
                cached.headingManual=WaterTuning::Configured()[WaterTuning::TravelMode]!=0;
                cached.headingGeneration=WaterCleanPrecompute::NextRevision();
                cached.cleanHeadingWords=heading.texels;
                prepareModernWaterClean(cached);
            }
			cached.prevailingRotation = WaterWaveHeading::Rotation(heading.prevailing);
			cached.swellStep = heading.uStep;
			cached.localStep = heading.localStep;
			// Enable the quieter surface in enclosed regions and across a visual
			// underpass without changing the original optical/material texture.
			if (ready) cached.waveSupport = std::move(ready->support);
			else WaterReservoir::WaveSupport(field, m_modernHeightWidth, m_modernHeightHeight, cached.waveSupport);
			cached.localEnvelope.resize(field.wet.size());
			for (size_t i = 0; i < field.wet.size(); ++i)
				cached.localEnvelope[i] = heading.texels[WaterLocalWaveField::TexelsPerCell * i + 4];
			cached.localMask = WaterOpenSeaSplit::Mask(cached.localEnvelope,
				m_modernHeightWidth, m_modernHeightHeight);
		}
		if (diagnostics.enabled) {
			size_t seaCells = 0, localCells = 0, crossingCells = 0;
			for (size_t i = 0; i < field.wet.size(); ++i)
				if (field.wet[i]) {
					const uint32_t meta = heading.texels[WaterLocalWaveField::TexelsPerCell * i + 4];
					seaCells += (meta & 255) == 0;
					localCells += (meta & 255) != 0;
					crossingCells += (meta & 255) != 0 && ((meta >> 16) & 255) != 0 && ((meta >> 8) & 255) != 0;
				}
			fprintf(stderr, "water-body: movement=current level=%.6g cells=%dx%d sea=%zu local=%zu crossing=%zu source=%d source-level=%.6g bridges=%zu links=%zu packed-bytes=%zu uploaded=%d local-converged=%d build-upload-ms=%.3f legacy-heading=(%.6g,%.6g) local-heading=(%.6g,%.6g)\n",
				double(level), m_modernHeightWidth, m_modernHeightHeight, seaCells, localCells, crossingCells,
				int(heading.analysis.sourceKind), double(m_modernWaveSourceLevel), bridges.size(), connections.size(),
				heading.texels.size() * sizeof(uint32_t), int(uploaded), int(heading.localConverged),
				std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - diagnostics.start).count(),
				double(heading.prevailing.x), double(heading.prevailing.y), double(heading.analysis.sourceHeading.x),
				double(heading.analysis.sourceHeading.y));
			for (const auto &link : connections)
				fprintf(stderr, "water-body: bridge-link (%.1f,%.1f) -> (%.1f,%.1f) transmission=%.3f\n",
					double((link.a % m_modernHeightWidth - m_modernHeightBorder) * MAP_XY_FACTOR),
					double((link.a / m_modernHeightWidth - m_modernHeightBorder) * MAP_XY_FACTOR),
					double((link.b % m_modernHeightWidth - m_modernHeightBorder) * MAP_XY_FACTOR),
					double((link.b / m_modernHeightWidth - m_modernHeightBorder) * MAP_XY_FACTOR), double(link.transmission));
		}
	} else if (diagnostics.enabled)
		fprintf(stderr, "water-body: field unavailable at level %.6g; using FFT fallback\n", double(level));
}
#endif

TextureClass *WaterRenderObjClass::modernWaterOpticalTexture(Real level, WaterReservoir::Level *ready)
{
#if ZH_MODERN_WATER
	if (!m_modernOpticalPolygonsValid) return NULL;
#if ZH_VULKAN_WATER
	if (!m_modernWaveSourceReady) {
		m_modernWaveSourceReady = TRUE;
		// Disabled FFT keeps the ordinary lazy, visible-level optical cache.
		if ((WaterFftSampling::Enabled() && m_waterMovement.Current()) || m_modernOneMediumWind) {
			// Select across every authored flat level before visibility can choose
			// a small edge pool first. Rivers are absent from the optical polygons.
			WaterBodyAnalysis::SourceKind bestKind = WaterBodyAnalysis::SourceKind::None;
			double bestArea = 0;
			float bestFrontage = 0;
			float bestOpening = std::numeric_limits<float>::infinity();
			std::vector<Real> levels;
			for (const auto &polygon : m_modernOpticalPolygons) {
				if (polygon.points.empty())
					continue;
				const Real candidate = polygon.points.front().z;
				bool flat = true;
				for (const auto &p : polygon.points)
					flat = flat && fabsf(p.z - candidate) < .01f;
				if (flat && std::find(levels.begin(), levels.end(), candidate) == levels.end())
					levels.push_back(candidate);
			}
			std::sort(levels.begin(), levels.end());
			const bool cacheAll = levels.size() <= WaterOpticalContext::MaxLevels;
			ModernOpticalTexture winner = {0, NULL};
			for (Real candidate : levels) {
				ModernOpticalTexture context = {candidate, NULL};
				if (ready) {
					context.shoreContext = std::move(ready->optical);
					m_modernWaveSourcePresent = ready->source;
					if (ready->source) m_modernWaveSourceLevel = candidate;
					m_modernOpticalTextures.push_back(std::move(context));
					continue;
				}
				if (!WaterOpticalContext::Build(m_modernHeights.empty() ? NULL : m_modernHeights.data(),
					m_modernHeightWidth, m_modernHeightHeight, m_modernHeightBorder, MAP_XY_FACTOR, MAP_HEIGHT_SCALE,
					candidate, m_modernOpticalPolygons, context.shoreContext)) {
					context.attempted = TRUE;
					if (cacheAll)
						m_modernOpticalTextures.push_back(std::move(context));
					continue;
				}
				WaterBodyAnalysis::Field analysis;
				if (WaterBodyAnalysis::Build(context.shoreContext.wet.data(), context.shoreContext.links.data(),
					m_modernHeightWidth, m_modernHeightHeight, m_modernHeightBorder, MAP_XY_FACTOR, analysis)) {
					const bool choose = WaterBodyAnalysis::PreferSource(analysis, bestKind, bestFrontage, bestArea, bestOpening);
					if (choose) {
						bestKind = analysis.sourceKind;
						bestArea = analysis.broadCoreArea;
						bestOpening = analysis.firstOpeningPosition;
						bestFrontage = analysis.sourceFrontage;
						m_modernWaveSourceLevel = candidate;
						m_modernWaveSourcePresent = TRUE;
						if (!cacheAll)
							winner = std::move(context);
					}
				}
				if (cacheAll)
					m_modernOpticalTextures.push_back(std::move(context));
			}
			// Overflow reserves only the winning source; the remaining slots retain
			// the existing lazy visibility order, rather than the lowest elevations.
			if (!cacheAll && m_modernWaveSourcePresent)
				m_modernOpticalTextures.push_back(std::move(winner));
			// A/B experiment only: the source classifier chooses the main/ocean water level.
			// One shared height texture cannot describe several elevations independently.
			if (m_modernOneMediumWind && m_modernWaveSourcePresent)
				for (const auto &context : m_modernOpticalTextures) if (context.level == m_modernWaveSourceLevel) {
					const auto &field = context.shoreContext;
					if (prepareModernWaterMedium(field, context.level, ready)) {
                        if(m_modernClean) {
                            if (!ready) WaterCleanShore::Build(m_modernMediumDepth,field.wet.data(),MAP_XY_FACTOR);
                            WaterCleanPrecompute::BuildDepth(m_modernMediumDepth,m_modernHeightSide,m_modernCleanDepth);
                            // The original solve selects prevailing from near-shore exposure,
                            // including BaseHeading on symmetric/open maps. No D override.
                            WaterWaveHeading::Field sea;
                            if (ready) sea.prevailing = ready->prevailing;
                            if(ready || WaterWaveHeading::Build(field.wet.data(),field.exposure.data(),
                                m_modernHeightWidth,m_modernHeightHeight,m_modernHeightBorder,MAP_XY_FACTOR,sea,nullptr,nullptr,field.links.data()))
                                WaterTuning::SetMapDirection(atan2(sea.prevailing.y,sea.prevailing.x)*180/WaterFftSpectrum::Pi,1,true);
                        }
                        if(m_modernClean && WaterCleanShore::Enabled() && getenv("ZH_WATER_SHORE_STATS")) { // A/B experiment only: diagnostics
                            const auto &f=m_modernMediumDepth;size_t wet=0,c[4]={0,0,0,0},dd[4]={0,0,0,0};
                            for(size_t i=0;i<f.depth.size() && i<f.shoreConfidence.size();++i)if(field.wet[i]) {++wet;
                                const int q=f.shoreConfidence[i];c[q<16?0:q<48?1:q<96?2:3]++;const float distance=f.shoreDistance[i];dd[distance<100?0:distance<400?1:distance<1000?2:3]++;}
                            fprintf(stderr,"shore stats: %dx%d wet=%zu conf[<16,<48,<96,>=96]=%zu,%zu,%zu,%zu distance[<100,<400,<1000,>=1000]=%zu,%zu,%zu,%zu\n",
                                f.width,f.height,wet,c[0],c[1],c[2],c[3],dd[0],dd[1],dd[2],dd[3]);
                        }
                        // A/B experiment only: same main-level selection and invalidation as D.
                        if (m_modernShared) {
                            // A/B experiment only: ZH_WATER_SHARED_FETCH="medium,long" world units; 0 disables.
                            float sharedMedium = 200.0f, sharedLong = 800.0f;
                            if (const char *v = getenv("ZH_WATER_SHARED_FETCH")) sscanf(v, "%f,%f", &sharedMedium, &sharedLong);
                            const float sharedFetch[WaterSharedField::Bands] = {sharedLong, sharedMedium};
                            WaterSharedField::Build(field.wet.data(),m_modernMediumDepth,
                                MAP_XY_FACTOR,WaterFftSpectrum::WindDirectionX,WaterFftSpectrum::WindDirectionY,
                                WaterFftSpectrum::DirectionPowers,m_modernSharedField,m_modernHeightBorder,
                                sharedMedium > 0.0f && sharedLong > 0.0f ? sharedFetch : nullptr);
                        }
						// G is available in the height-only texture. Cages keep both radius bytes;
						// the heading atlas supplies the identical D even while a cage is bound.
						SurfaceClass *surface = m_modernHeightTexture->Get_Surface_Level();
						Int pitch = 0; void *bits = surface->Lock(&pitch);
						if (bits && pitch >= m_modernHeightSide * 4)
							for (Int y = 0; y < m_modernHeightSide; ++y) for (Int x = 0; x < m_modernHeightSide; ++x) {
								const size_t n = size_t(min(y, m_modernHeightHeight-1))*m_modernHeightWidth+min(x, m_modernHeightWidth-1);
								const uint32_t h = m_modernHeights[n], d = WaterMediumDepth::Encode(m_modernMediumDepth.depth[n]);
								((UnsignedInt *)((char *)bits+y*pitch))[x] = (h<<16)|(d<<8)|h;
							}
						if (bits) surface->Unlock();
						REF_PTR_RELEASE(surface);
					}
					break;
				}
		}
        if(m_modernClean) {
            const auto &sea=WaterTuning::MapDirection();
            fprintf(stderr,"water auto sea: source=WaterWaveHeading::prevailing travel=%.3f %s effective=%.3f mode=%s\n",
                sea.angle,sea.dominant?"field":"field unavailable; configured fallback",
                WaterTuning::EffectiveTravelAngle(WaterTuning::Configured()),WaterTuning::Configured()[WaterTuning::TravelMode]?"manual":"auto");
        }
	}
#endif
	ModernOpticalTexture *entry = NULL;
	for (auto &context : m_modernOpticalTextures)
		if (context.level == level) {
			entry = &context;
			break;
		}
	if (entry && entry->attempted) {
#if ZH_VULKAN_WATER
		// Manual edits must move the upwind seeds as well as the FFT heading.
		// Reuse the retained optical inputs; retry on an unsuccessful upload.
		if (m_modernClean && modernWaterMediumApplies(level)
			&& (entry->headingTravelAngle != WaterTuning::EffectiveTravelAngle(WaterTuning::Configured())
                || entry->headingManual != (WaterTuning::Configured()[WaterTuning::TravelMode]!=0))) {
			const ModernWaterHeadingDiagnostics diagnostics = {false, std::chrono::steady_clock::now()};
			prepareModernWaterMapAwareHeading(*entry, level, diagnostics);
		}
        if(m_modernClean && modernWaterMediumApplies(level))prepareModernWaterClean(*entry);
#endif
		return entry->texture;
	}
	// Keep the first levels for this map revision. Overflow stays on the clear-water profile instead
	// of evicting/rebuilding textures every frame on maps with many water elevations.
	if (!entry) {
		if (m_modernOpticalTextures.size() >= WaterOpticalContext::MaxLevels)
			return NULL;
		m_modernOpticalTextures.push_back({level, NULL});
		entry = &m_modernOpticalTextures.back();
	}
	ModernOpticalTexture &cached = *entry;
	cached.attempted = TRUE;
	WaterOpticalContext::Field &field = cached.shoreContext;
	if (field.wet.empty() && !WaterOpticalContext::Build(m_modernHeights.empty() ? NULL : m_modernHeights.data(),
		m_modernHeightWidth, m_modernHeightHeight, m_modernHeightBorder, MAP_XY_FACTOR, MAP_HEIGHT_SCALE,
		level, m_modernOpticalPolygons, field))
		return NULL;
	TextureClass *texture=NEW_REF(TextureClass,(m_modernHeightSide,m_modernHeightSide,WW3D_FORMAT_A8R8G8B8,MIP_LEVELS_1));
	SurfaceClass *surface=texture->Get_Surface_Level();
	Int pitch; void *bits=surface->Lock(&pitch);
	if (bits) {
		for (Int y=0;y<m_modernHeightSide;++y) for (Int x=0;x<m_modernHeightSide;++x) {
			const size_t n=(size_t)min(y,m_modernHeightHeight-1)*m_modernHeightWidth+min(x,m_modernHeightWidth-1);
			((UnsignedInt*)((char*)bits+y*pitch))[x]=WaterOpticalContext::Texel(field,n);
		}
		surface->Unlock();
	}
	REF_PTR_RELEASE(surface);
	if (!bits) { REF_PTR_RELEASE(texture); return NULL; }
	cached.texture=texture;
#if ZH_VULKAN_WATER
	if (WaterFftSampling::Enabled()) {
		const char *statsOption = getenv("ZH_WATER_WAVE_STATS");
		const bool waveStats = statsOption && strcmp(statsOption, "1") == 0;
		const auto headingStart = std::chrono::steady_clock::now();
		const ModernWaterHeadingDiagnostics diagnostics = {waveStats, headingStart};
		if (!m_waterMovement.Current() && !m_modernWindRequested && !((m_modernShared || m_modernClean) && modernWaterMediumApplies(level)))
			prepareModernWaterCompatibilityHeading(cached, level, diagnostics);
		else
			prepareModernWaterMapAwareHeading(cached, level, diagnostics, ready);
	}
#endif
	const char *waveCageOption=getenv("ZH_WATER_WAVE_CAGES");
	if(WaterFftSampling::Enabled() && (!waveCageOption || strcmp(waveCageOption,"0")!=0)) {
		WaterWaveCage::Field cage;
		const uint8_t *waveSupport = NULL;
#if ZH_VULKAN_WATER
		if (!cached.waveSupport.empty())
			waveSupport = cached.waveSupport.data();
		if (ready && cached.heading)
			cage = std::move(ready->cage);
#endif
		if (!cage.texels.empty() || WaterWaveCage::Build(m_modernHeights.data(), m_modernHeightWidth, m_modernHeightHeight,
			m_modernHeightBorder, MAP_XY_FACTOR, MAP_HEIGHT_SCALE, level, field, cage, waveSupport)) {
			TextureClass *cageTexture=NEW_REF(TextureClass,(m_modernHeightSide,m_modernHeightSide,WW3D_FORMAT_A8R8G8B8,
				m_modernFordsReady ? MIP_LEVELS_2 : MIP_LEVELS_1));
			SurfaceClass *cageSurface=cageTexture?cageTexture->Get_Surface_Level():NULL;
			Int cagePitch=0;void *cageBits=cageSurface?cageSurface->Lock(&cagePitch):NULL;
			const Bool uploaded=cageBits && cagePitch>=m_modernHeightSide*4;
			if(uploaded)
				for(Int y=0;y<m_modernHeightSide;++y) for(Int x=0;x<m_modernHeightSide;++x) {
					const size_t n=size_t(min(y,m_modernHeightHeight-1))*m_modernHeightWidth+min(x,m_modernHeightWidth-1);
					((UnsignedInt*)((char*)cageBits+y*cagePitch))[x]=WaterWaveCage::Texel(cage,n);
				}
			if(cageBits) cageSurface->Unlock();
			REF_PTR_RELEASE(cageSurface);
			if(uploaded && (!m_modernFordsReady || uploadFordField(cageTexture))) {
				cached.waveCage=cageTexture;
				cached.waveCageSupport.resize(cage.texels.size());
				for(size_t n=0;n<cage.texels.size();++n) cached.waveCageSupport[n]=UnsignedByte(cage.texels[n]>>24);
			}
			else REF_PTR_RELEASE(cageTexture); // fall back to the original height texture, with zero support
		}
	}
	cached.ocean = field.ocean;
	// Retain exactly the bytes uploaded to Texture4, including its bilinear shoreline blend.
	Int oceanMinX=m_modernHeightWidth,oceanMinY=m_modernHeightHeight,oceanMaxX=-1,oceanMaxY=-1;
	for (Int y=0;y<m_modernHeightHeight;++y) for (Int x=0;x<m_modernHeightWidth;++x)
		if (cached.ocean[y*m_modernHeightWidth+x]) {
			oceanMinX=min(oceanMinX,x);oceanMinY=min(oceanMinY,y);oceanMaxX=max(oceanMaxX,x);oceanMaxY=max(oceanMaxY,y);
		}
	if (oceanMaxX>=0) cached.oceanExtent=max(oceanMaxX-oceanMinX,oceanMaxY-oceanMinY)*MAP_XY_FACTOR;
#if ZH_VULKAN_WATER
	Int wetMinX = m_modernHeightWidth, wetMinY = m_modernHeightHeight, wetMaxX = -1, wetMaxY = -1;
	if (cached.heading)
		for (Int y = 0; y < m_modernHeightHeight; ++y)
			for (Int x = 0; x < m_modernHeightWidth; ++x)
				if (field.wet[y * m_modernHeightWidth + x]) {
					wetMinX = min(wetMinX, x);
					wetMinY = min(wetMinY, y);
					wetMaxX = max(wetMaxX, x);
					wetMaxY = max(wetMaxY, y);
				}
	if (wetMaxX >= 0)
		cached.waveExtent = max(wetMaxX - wetMinX, wetMaxY - wetMinY) * MAP_XY_FACTOR;
#endif
	return texture;
#else
	return NULL;
#endif
}




//-------------------------------------------------------------------------------------------------
/** Destructor. Releases w3d assets. */
//-------------------------------------------------------------------------------------------------
WaterRenderObjClass::~WaterRenderObjClass(void)
{
	REF_PTR_RELEASE(m_meshVertexMaterialClass);
	REF_PTR_RELEASE(m_vertexMaterialClass);
	REF_PTR_RELEASE(m_meshLight);
	REF_PTR_RELEASE(m_alphaClippingTexture);
	REF_PTR_RELEASE (m_skyBox);

	REF_PTR_RELEASE (m_riverTexture);
	REF_PTR_RELEASE (m_whiteTexture);
	REF_PTR_RELEASE (m_waterNoiseTexture);
	REF_PTR_RELEASE (m_riverAlphaEdge);
	REF_PTR_RELEASE (m_waterSparklesTexture);

	Int i;

	for(i=0; i<TIME_OF_DAY_COUNT; i++)
	{	REF_PTR_RELEASE(m_settings[i].skyTexture);
		REF_PTR_RELEASE(m_settings[i].waterTexture);
	}

	i=NUM_BUMP_FRAMES;
	while (i--)
	{	SAFE_RELEASE( m_pBumpTexture[i]);
		SAFE_RELEASE( m_pBumpTexture2[i]);
	}

	//Release strings allocated inside global water settings.
	for  (i=0; i<TIME_OF_DAY_COUNT; i++)
	{	WaterSettings[i].m_skyTextureFile.clear();
		WaterSettings[i].m_waterTextureFile.clear();
	}
	((WaterTransparencySetting*)TheWaterTransparency.getNonOverloadedPointer())->deleteInstance();
	TheWaterTransparency = NULL;
	ReleaseResources();

	if (m_waterTrackSystem)
		delete m_waterTrackSystem;
}

//-------------------------------------------------------------------------------------------------
/** Constructor. Just nulls out some variables. */
//-------------------------------------------------------------------------------------------------
WaterRenderObjClass::WaterRenderObjClass(void)
	: m_modernCaptureClock(LOGICFRAMES_PER_SECOND)
{
#if ZH_MODERN_WATER
	m_useModernWater = wantsModernWater();
#endif
#if ZH_VULKAN_WATER
	m_waterReflectionMode = WaterScreenReflection::ResolveRuntime(
		TheGlobalData ? TheGlobalData->m_waterReflection : 2,
		!TheGlobalData || TheGlobalData->m_waterReflectionEnabled);
	m_waterPathScene = NULL;
	m_waterPathReady = FALSE;
	m_waterPathHasView = FALSE;
#endif
	memset( &m_settings, 0, sizeof( m_settings ) );
	m_dx=0;
	m_dy=0;
	m_indexBuffer=NULL;
	m_waterTrackSystem = NULL;
	m_meshVertexMaterialClass=NULL;
	m_meshLight=NULL;
	m_vertexMaterialClass=NULL;
	m_alphaClippingTexture=NULL;
	m_useCloudLayer=true;
	m_waterType = WATER_TYPE_0_TRANSLUCENT;
	m_tod=TIME_OF_DAY_AFTERNOON;
	m_pReflectionTexture=NULL;
	m_reflectionTargetRequestSize=0;
	m_reflectionLevel=0;
	m_reflectionAreaMin.Set(-1.0f, -1.0f);
	m_reflectionAreaMax.Set(1.0f, 1.0f);
	m_reflectionCameraTransform.Make_Identity();
	m_reflectionReused=FALSE;
	m_skyBox=NULL;
	m_vertexBufferD3D=NULL;
	m_indexBufferD3D=NULL;
	m_vertexBufferD3DOffset=0;

	m_dwWavePixelShader=NULL;
	m_dwWaveVertexShader=NULL;
	m_waveVertexDeclaration=NULL;
	m_meshGeneration = 0;
	m_drawnCellsX = 0;
	m_drawnCellsY = 0;
	m_drawnCellSize = 0.0f;
	m_drawnMotionEnabled = FALSE;
	m_drawnPushed = FALSE;
	m_drawnTransform.Make_Identity();

	Int i=NUM_BUMP_FRAMES;
	while (i--) {
		m_pBumpTexture[i]=NULL;
		m_pBumpTexture2[i]=NULL;
	}

	m_riverVOrigin=0;
	m_riverTexture=NULL;
	m_whiteTexture=NULL;
	m_waterNoiseTexture=NULL;
	m_riverAlphaEdge=NULL;
	m_waterPixelShader=0;		///<D3D handle to pixel shader.
	m_riverWaterPixelShader=0;		///<D3D handle to pixel shader.
	m_trapezoidWaterPixelShader=0;		///<D3D handle to pixel shader.
	m_riverWaterFoamPixelShader=0;
	m_trapezoidWaterFoamPixelShader=0;
	m_waterSparklesTexture=0;
	m_riverXOffset=0;
	m_riverYOffset=0;
	m_iBumpFrame=0;
	m_bumpFrameAccum=0.0f;
}

//-------------------------------------------------------------------------------------------------
/** WW3D method that returns object bounding sphere used in frustum culling*/
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::Get_Obj_Space_Bounding_Sphere(SphereClass & sphere) const
{
	//Since this object is more of a system (containing lots of water pieces),
	//let's disable culling by making bounds huge.  Let each piece do it's own cull.
	Vector3	ObjSpaceCenter(0,0,0);
//	Vector3	ObjSpaceRadius(m_dx,m_dy,0);
	Vector3	ObjSpaceRadius(50000,50000,0);

	sphere.Init(ObjSpaceCenter,ObjSpaceRadius.Length());
}

//-------------------------------------------------------------------------------------------------
/** WW3D method that returns object bounding box used in collision detection*/
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::Get_Obj_Space_Bounding_Box(AABoxClass & box) const
{
	//Since this object is more of a system (containing lots of water pieces),
	//let's disable culling by making bounds huge.  Let each piece do it's own cull.

	Vector3	ObjSpaceCenter(0,0,0);
	Vector3	ObjSpaceExtents(50000,50000,max(0.001f*m_dy,WaterSurfaceModel::MaxDisplacement));	//since mirror is a plane, it has no thickness. Set to m_dy/1000.

	box.Init(ObjSpaceCenter,ObjSpaceExtents);
}

//-------------------------------------------------------------------------------------------------
/** returns the class id, so the scene can tell what kind of render object it has. */
//-------------------------------------------------------------------------------------------------
Int WaterRenderObjClass::Class_ID(void) const
{
	return RenderObjClass::CLASSID_UNKNOWN;
}

//-------------------------------------------------------------------------------------------------
/** Not used, but required virtual method. */
//-------------------------------------------------------------------------------------------------
RenderObjClass *	 WaterRenderObjClass::Clone(void) const
{
	assert(false);
	return NULL;
}

//-------------------------------------------------------------------------------------------------
/** Copies raw bits from pBumpSrc (a regular grayscale texture) into a D3D
	*   bump-map format. */
//-------------------------------------------------------------------------------------------------
RenderResult WaterRenderObjClass::initBumpMap(LPDIRECT3DTEXTURE9 *pTex, TextureClass *pBumpSource)
{
    SurfaceClass::SurfaceDescription    d3dsd;
	SurfaceClass * surf;
    D3DLOCKED_RECT     d3dlr;
	UnsignedInt dwSrcPitch;
	BYTE* pSrc;
	Int numLevels;

#ifdef MIPMAP_BUMP_TEXTURE

	pBumpSource->Get_Level_Description(d3dsd);

	if (Get_Bytes_Per_Pixel(d3dsd.Format) != 4)
	{
		// LORENZEN WAS BUGGED BY THIS, 
		//		DEBUG_CRASH(("WaterRenderObjClass::Invalid BumpMap format - Was it compressed?") );
		return D3D_OK;
	}

	if (pBumpSource->Peek_D3D_Texture())
	{
		numLevels=pBumpSource->Peek_D3D_Texture()->GetLevelCount();
	}
	else
		return D3D_OK;

	pTex[0]=DX8Wrapper::_Create_DX8_Texture(d3dsd.Width,d3dsd.Height,WW3D_FORMAT_U8V8,MIP_LEVELS_ALL,D3DPOOL_MANAGED,false);

	for (Int level=0; level < numLevels; level++)
	{
		surf=pBumpSource->Get_Surface_Level(level);
		surf->Get_Description(d3dsd);
		pSrc=(unsigned char *)surf->Lock((int *)&dwSrcPitch);

		pTex[0]->LockRect( level, &d3dlr, 0, 0 );
		UnsignedInt dwDstPitch = (UnsignedInt)d3dlr.Pitch;
		BYTE* pDst       = (BYTE*)d3dlr.pBits;

		for( UnsignedInt y=0; y<d3dsd.Height; y++ )
		{
			BYTE* pDstT  = pDst;
			BYTE* pSrcB0 = (BYTE*)pSrc;
			BYTE* pSrcB1 = ( pSrcB0 + dwSrcPitch );
			BYTE* pSrcB2 = ( pSrcB0 - dwSrcPitch );

			if( y == d3dsd.Height-1 )  // Don't go past the last line
				pSrcB1 = pSrcB0;
			if( y == 0 )               // Don't go before first line
				pSrcB2 = pSrcB0;

			for( UnsignedInt x=0; x<d3dsd.Width; x++ )
			{
				Int v00 = 256-*(pSrcB0+0); // Get the current pixel
				Int v01 = 256-*(pSrcB0+4); // and the pixel to the right
				Int vM1 = 256-*(pSrcB0-4); // and the pixel to the left
				Int v10 = 256-*(pSrcB1+0); // and the pixel one line below.
				Int v1M = 256-*(pSrcB2+0); // and the pixel one line above.

				Int iDu = (vM1-v01); // The delta-u bump value
				Int iDv = (v1M-v10); // The delta-v bump value

				if( (v00 < vM1) && (v00 < v01) )  // If we are at valley
				{
					iDu = vM1-v00;                 // Choose greater of 1st order diffs
					if( iDu < v00-v01 )
						iDu = v00-v01;
				}

				// The luminance bump value (land masses are less shiny)
				WORD uL = ( v00>1 ) ? 63 : 127;

				switch( D3DFMT_V8U8)//m_BumpMapFormat )
				{
					case D3DFMT_V8U8:
						*pDstT++ = (BYTE)iDu;
						*pDstT++ = (BYTE)iDv;
						break;

					case D3DFMT_L6V5U5:
						*(WORD*)pDstT  = (WORD)( ( (iDu>>3) & 0x1f ) <<  0 );
						*(WORD*)pDstT |= (WORD)( ( (iDv>>3) & 0x1f ) <<  5 );
						*(WORD*)pDstT |= (WORD)( ( ( uL>>2) & 0x3f ) << 10 );
						pDstT += 2;
						break;

					case D3DFMT_X8L8V8U8:
						*pDstT++ = (BYTE)iDu;
						*pDstT++ = (BYTE)iDv;
						*pDstT++ = (BYTE)uL;
						*pDstT++ = (BYTE)0L;
						break;
				}

				// Move one pixel to the left (src is 32-bpp)
				pSrcB0+=4;   pSrcB1+=4;   pSrcB2+=4;
			}

			// Move to the next line
			pSrc += dwSrcPitch;    pDst += dwDstPitch;
		}

		pTex[0]->UnlockRect(level);
		surf->Unlock();
		REF_PTR_RELEASE (surf);
	}//for each level

#else
	surf=pBumpSource->Get_Surface_Level();
	surf->Get_Description(d3dsd);
	pSrc=(unsigned char *)surf->Lock((int *)&dwSrcPitch);

    // Create the bumpmap's surface and texture objects
	m_pBumpTexture[i]=DX8Wrapper::_Create_DX8_Texture(d3dsd.Width,d3dsd.Height,WW3D_FORMAT_U8V8,TextureClass::MIP_LEVELS_1,D3DPOOL_MANAGED,false);

    // Fill the bits of the new texture surface with bits from
    // a private format.

    m_pBumpTexture[i]->LockRect( 0, &d3dlr, 0, 0 );
    UnsignedInt dwDstPitch = (UnsignedInt)d3dlr.Pitch;
    BYTE* pDst       = (BYTE*)d3dlr.pBits;

    for( UnsignedInt y=0; y<d3dsd.Height; y++ )
    {
        BYTE* pDstT  = pDst;
        BYTE* pSrcB0 = (BYTE*)pSrc;
        BYTE* pSrcB1 = ( pSrcB0 + dwSrcPitch );
        BYTE* pSrcB2 = ( pSrcB0 - dwSrcPitch );

        if( y == d3dsd.Height-1 )  // Don't go past the last line
            pSrcB1 = pSrcB0;
        if( y == 0 )               // Don't go before first line
            pSrcB2 = pSrcB0;

        for( UnsignedInt x=0; x<d3dsd.Width; x++ )
        {
            Int v00 = 256-*(pSrcB0+0); // Get the current pixel
            Int v01 = 256-*(pSrcB0+4); // and the pixel to the right
            Int vM1 = 256-*(pSrcB0-4); // and the pixel to the left
            Int v10 = 256-*(pSrcB1+0); // and the pixel one line below.
            Int v1M = 256-*(pSrcB2+0); // and the pixel one line above.

            Int iDu = (vM1-v01); // The delta-u bump value
            Int iDv = (v1M-v10); // The delta-v bump value

            if( (v00 < vM1) && (v00 < v01) )  // If we are at valley
            {
                iDu = vM1-v00;                 // Choose greater of 1st order diffs
                if( iDu < v00-v01 )
                    iDu = v00-v01;
            }

            // The luminance bump value (land masses are less shiny)
            WORD uL = ( v00>1 ) ? 63 : 127;

            switch( D3DFMT_V8U8)//m_BumpMapFormat )
            {
                case D3DFMT_V8U8:
                    *pDstT++ = (BYTE)iDu;
                    *pDstT++ = (BYTE)iDv;
                    break;

                case D3DFMT_L6V5U5:
                    *(WORD*)pDstT  = (WORD)( ( (iDu>>3) & 0x1f ) <<  0 );
                    *(WORD*)pDstT |= (WORD)( ( (iDv>>3) & 0x1f ) <<  5 );
                    *(WORD*)pDstT |= (WORD)( ( ( uL>>2) & 0x3f ) << 10 );
                    pDstT += 2;
                    break;

                case D3DFMT_X8L8V8U8:
                    *pDstT++ = (BYTE)iDu;
                    *pDstT++ = (BYTE)iDv;
                    *pDstT++ = (BYTE)uL;
                    *pDstT++ = (BYTE)0L;
                    break;
            }

            // Move one pixel to the left (src is 32-bpp)
            pSrcB0+=4;   pSrcB1+=4;   pSrcB2+=4;
        }

        // Move to the next line
        pSrc += dwSrcPitch;    pDst += dwDstPitch;
    }

    m_pBumpTexture[i]->UnlockRect(0);
    surf->Unlock();
#endif

    return D3D_OK;
}

//-------------------------------------------------------------------------------------------------
/** Create and fill a D3D vertex buffer with water surface vertices */
//-------------------------------------------------------------------------------------------------
RenderResult WaterRenderObjClass::generateVertexBuffer( Int sizeX, Int sizeY, Int vertexSize, Bool doStatic)
{
	m_numVertices=sizeX*sizeY;
	//Assuming dynamic vertex buffer, allocate maximum multiple of required size to allow rendering from
 	//different parts of the buffer. 5-15-03: Disabled this since we use DISCARD mode instead to avoid Nvidia Runtime bug. -MW
 	//m_numVertices=(65536 / (sizeX*sizeY))*sizeX*sizeY;

	SEA_PATCH_VERTEX* pVertices;

	Setting *setting=&m_settings[m_tod];

	RenderResult hr;

	//default setting for a dynamic vertex buffer
	D3DPOOL pool = D3DPOOL_DEFAULT;
	UnsignedInt usage = D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC;
	UnsignedInt fvf = WATER_MESH_FVF;

	if (doStatic)
	{	//change settings for a static vertex buffer
		pool = D3DPOOL_MANAGED;
		usage = D3DUSAGE_WRITEONLY;
		fvf=0;// DX8 Docs confusing on this. Say no FVF for vertex shaders. Else DX8_FVF_XYZDUV1;
		m_numVertices=sizeX*sizeY;
	}

	if (m_vertexBufferD3D == NULL)
	{	// Create vertex buffer

		if (Render_Failed(hr=m_pDev->CreateVertexBuffer
		(
			m_numVertices*vertexSize,
			usage,
			fvf,
			pool,
			&m_vertexBufferD3D,
			NULL	// pSharedHandle, D3D9's extra parameter, reserved and always null
		)))
			return hr;

#if !defined(ZH_RENDERER_SDL_GPU)
		delete waterVertexTwin;
		waterVertexTwin=Direct3D11_Twin_Vertex_Buffer(m_numVertices*vertexSize,
			(usage & D3DUSAGE_DYNAMIC)!=0);
#endif
	}

	m_vertexBufferD3DOffset=0;

	if (!doStatic)
		return D3D_OK;	//only create the buffer, other code will fill it.

	// load results into buffer
	if (Render_Failed(hr=m_vertexBufferD3D->Lock
	(
		0,
		m_numVertices*sizeof(SEA_PATCH_VERTEX),
		(void**)&pVertices,
		0//D3DLOCK_DISCARD
	)))
		return hr;

#if !defined(ZH_RENDERER_SDL_GPU)
	DX11BufferLockClass vertexLock;
	if (void *mirror=vertexLock.Begin(waterVertexTwin, pVertices, 0,
			m_numVertices*sizeof(SEA_PATCH_VERTEX), 0))
		pVertices=(SEA_PATCH_VERTEX*)mirror;
#endif

	Int x,z;
	for (z=0; z<sizeY; z++)
	{
		for (x=0; x<sizeX; x++)
		{
			pVertices->x=(float)x;
			pVertices->y=m_level;
			pVertices->z=(float)z;

			pVertices->tu=(float)x*PATCH_UV_SCALE;
			pVertices->tv=(float)z*PATCH_UV_SCALE;
			pVertices->c=setting->transparentWaterDiffuse;	//vertex alpha/color
			pVertices++;
		}
	}

#if !defined(ZH_RENDERER_SDL_GPU)
	vertexLock.End();
#endif

	if (Render_Failed(hr=m_vertexBufferD3D->Unlock())) return hr;

	return D3D_OK;
}

//-------------------------------------------------------------------------------------------------
/** Create and fill a D3D index buffer with water surface strip indices */
//-------------------------------------------------------------------------------------------------
RenderResult WaterRenderObjClass::generateIndexBuffer(Int sizeX, Int sizeY)
{
	RenderResult hr;

	//Will need SizeY-1 strips, each of length SizeX*2 (2 indices per strip segment).
	//Will also need 2 extra indices to connect each strip to next one (except last strip)
	//Total index buffer size = (SizeY-1)*(SizeX*2+2) - 2 (drop the extra 2 indices from last strip)

	m_numIndices=(sizeY-1)*(sizeX*2+2) - 2;

	//old way

	// Create index buffer
	WORD* pIndices;

	if (Render_Failed(hr=m_pDev->CreateIndexBuffer
	(
		(m_numIndices+2)*sizeof(WORD), 
		D3DUSAGE_WRITEONLY, 
		D3DFMT_INDEX16, 
		D3DPOOL_MANAGED,
		&m_indexBufferD3D,
		NULL	// pSharedHandle, D3D9's extra parameter, reserved and always null
	)))
		return hr;

#if !defined(ZH_RENDERER_SDL_GPU)
	delete waterIndexTwin;
	waterIndexTwin=Direct3D11_Twin_Index_Buffer((m_numIndices+2)*sizeof(WORD), false);
#endif

	if (Render_Failed(hr=m_indexBufferD3D->Lock
	(
		0,
		m_numIndices*sizeof(WORD),
		(void**)&pIndices,
		0
	)))
		return hr;

#if !defined(ZH_RENDERER_SDL_GPU)
	DX11BufferLockClass indexLock;
	if (void *mirror=indexLock.Begin(waterIndexTwin, pIndices, 0, m_numIndices*sizeof(WORD), 0))
		pIndices=(WORD*)mirror;
#endif

	Int i,j,k;

	for (i=0,j=0,k=0; i<m_numIndices; j++)
	{
		for (;k<(sizeX*(j+1)); k++,i+=2)
		{
			pIndices[i]=(UnsignedShort) k+sizeX;
			pIndices[i+1]=(UnsignedShort) k;
		}
		//Generate 4 degenerate triangle to connect current strip to next strip/row of map
		//To do this, we just repeat the last index of first strip and first index of new strip.
		//Any triangles with repeated vertices will be skipped during rendering.
		if (i<m_numIndices) //check if there is at least 1 more strip to go
		{
			pIndices[i]=k-1;
			pIndices[i+1]=k+sizeX;
			i+=2;
		}
	}

	/*Old way
	Int step=1;
	Int psize=(size-1)/step;

	m_numIndices=psize*((psize+1)*2)+(psize*2)-2;

	Int x,z,s_toggle=1;
	for (z=step; z<size; z+=step)
	{
		if (s_toggle)
		{
			for (x=0; x<(size-step); x+=step)
			{
				*pIndices++=(WORD)((z-0)*size+(x));
				*pIndices++=(WORD)((z-step)*size+(x));
			}
				*pIndices++=(WORD)((z-0)*size+(size-1));
			*pIndices++=(WORD)((z-step)*size+(size-1));
			// insert additional degenerate to start next row
			*pIndices++=pIndices[-2];
			*pIndices++=pIndices[-1];
		}
		else
		{
			*pIndices++=(WORD)((z-step)*size+(size-1));
			*pIndices++=(WORD)((z-0)*size+(size-1));
			for (x=size-1; x>0; x-=step)
			{
				*pIndices++=(WORD)((z-step)*size+(x-step));
				*pIndices++=(WORD)((z-0)*size+(x-step));
			}
			// insert additional degenerate to start next row
			*pIndices++=pIndices[-1];
			*pIndices++=pIndices[-1];
		}

		s_toggle=!s_toggle;
	}
*/
#if !defined(ZH_RENDERER_SDL_GPU)
	indexLock.End();
#endif

	if (Render_Failed(hr=m_indexBufferD3D->Unlock())) return hr;

	return D3D_OK;
}

//-------------------------------------------------------------------------------------------------
/** Releases all w3d assets, to prepare for Reset device call. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::ReleaseResources(void)
{
#if ZH_VULKAN_WATER
	if (m_waterPathScene)
	{
		WaterPathTracing::Clear(DX8Wrapper::_Get_D3D_Device());
		delete m_waterPathScene;
		m_waterPathScene = NULL;
	}
	m_waterPathReady = FALSE;
#endif
	clearModernWaterFoam(FALSE);
	// CPU admissions survive device resource refresh, including a resize while paused.
	clearModernWaterHulls(FALSE);
	REF_PTR_RELEASE(m_modernHeightTexture);
	REF_PTR_RELEASE(m_modernBedTexture);
	clearModernWaterOpticalTextures();
	m_modernObstacles.clear();
#if ZH_MODERN_WATER
	m_modernFordsReady=FALSE;
#endif

	// CPU terrain/source/history survive texture-only resize; the next update compares real geometry.

	REF_PTR_RELEASE(m_indexBuffer);

	REF_PTR_RELEASE(m_pReflectionTexture);
	m_reflectionTargetRequestSize = 0;
	if (m_skyBlendTexture != NULL && m_settings[TIME_OF_DAY_INVALID].skyTexture == m_skyBlendTexture)
		REF_PTR_SET(m_settings[TIME_OF_DAY_INVALID].skyTexture, m_settings[m_skyBlendDay].skyTexture);	// until the next step makes a new one
	REF_PTR_RELEASE(m_skyBlendTexture);
	m_skyBlendDirty = FALSE;
	SAFE_RELEASE(m_vertexBufferD3D);
	SAFE_RELEASE(m_indexBufferD3D);
	releaseWaterTwins();

	if (m_waterTrackSystem)
		m_waterTrackSystem->ReleaseResources();

	if (m_dwWavePixelShader)
		m_dwWavePixelShader->Release();

	if (m_dwWaveVertexShader)
		m_dwWaveVertexShader->Release();
	if (m_waveVertexDeclaration)
	{	m_waveVertexDeclaration->Release();
		m_waveVertexDeclaration=NULL;
	}

	if (m_waterPixelShader)
		m_waterPixelShader->Release();

	if (m_trapezoidWaterPixelShader)
		m_trapezoidWaterPixelShader->Release();

	if (m_riverWaterPixelShader)
		m_riverWaterPixelShader->Release();

	if (m_riverWaterFoamPixelShader)
		m_riverWaterFoamPixelShader->Release();

	if (m_trapezoidWaterFoamPixelShader)
		m_trapezoidWaterFoamPixelShader->Release();

	m_dwWavePixelShader=0;
	m_dwWaveVertexShader=0;
	m_waterPixelShader = 0;
	m_trapezoidWaterPixelShader=0;
	m_riverWaterPixelShader=0;
	m_riverWaterFoamPixelShader=0;
	m_trapezoidWaterFoamPixelShader=0;
}

//-------------------------------------------------------------------------------------------------
/** (Re)allocates all W3D assets after a reset.. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::ReAcquireResources(void)
{
#if ZH_VULKAN_WATER
	// Device creation/reset is also a safe render boundary. Resolve preferences
	// before allocating a mirror, including initial Modern + reflections Off.
	synchronizeWaterStyle();
	synchronizeWaterReflection();
#endif
	RenderResult hr;

	m_indexBuffer=NEW_REF(DX8IndexBufferClass,(6));
	// Fill up the IB
	{
		DX8IndexBufferClass::WriteLockClass lockIdxBuffer(m_indexBuffer);
		UnsignedShort *ib=lockIdxBuffer.Get_Index_Array();
		//quad of 2 triangles:
		//	3-----2
		//  |    /|
		//  |  /  |
		//	|/    |
		//  0-----1
		ib[0]=3;
		ib[1]=0;
		ib[2]=2;
		ib[3]=2;
		ib[4]=0;
		ib[5]=1;
	}

	m_pDev=DX8Wrapper::_Get_D3D_Device();

	//We're using the same grid for either 3D Water Mesh or Pixel/Vertex shader.  Just
	//allocate the right size depending on usage.  The grid's mesh, once allocated, is never freed
	//for good, so "buffers built for an allocation" is the old "m_meshData != NULL"; and before the
	//first one (init's call here, ahead of TerrainLogic) there is no grid to ask.
	if (m_meshGeneration != 0)
	{
		WaterGrid *grid = TheTerrainLogic->getWaterGrid();
		//Create new grid data
		if (Render_Failed(generateIndexBuffer(grid->getCellsX()+1,grid->getCellsY()+1)))
			return;
		if (Render_Failed(generateVertexBuffer(grid->getCellsX()+1,grid->getCellsY()+1,sizeof(MaterMeshVertexFormat),false)))
			return;
	}
	else
	if (m_waterType == WATER_TYPE_2_PVSHADER)
	{	//pixel/vertex shader based water assets.
		if (Render_Failed(hr=generateIndexBuffer(PATCH_SIZE,PATCH_SIZE)))
			return;

		if (Render_Failed(hr=generateVertexBuffer(PATCH_SIZE,PATCH_SIZE,sizeof(SEA_PATCH_VERTEX),true)))
			return;

		//shader decleration
		RenderUInt32 Declaration[]=
		{
			(D3DVSD_STREAM(0)),
			(D3DVSD_REG(0, D3DVSDT_FLOAT3)), // Position
			(D3DVSD_REG(1, D3DVSDT_D3DCOLOR)), // Diffuse
			(D3DVSD_REG(2, D3DVSDT_FLOAT2)), // Bump map texture	
			(D3DVSD_END())
		};

		hr = W3DShaderManager::LoadAndCreateD3DPixelShader("shaders\\wave.pso", &m_dwWavePixelShader);
		if (Render_Failed(hr))
			return;

		hr = W3DShaderManager::LoadAndCreateD3DVertexShader("shaders\\wave.vso", &Declaration[0], &m_dwWaveVertexShader, &m_waveVertexDeclaration);
		if (Render_Failed(hr))
			return;

		// Create reflection texture
		m_pReflectionTexture = DX8Wrapper::Create_Render_Target (SEA_REFLECTION_SIZE, SEA_REFLECTION_SIZE);
	}

	ensureMapReflectionTarget();

	if (m_waterTrackSystem)
		m_waterTrackSystem->ReAcquireResources();

	if (W3DShaderManager::getChipset() >= DC_GENERIC_PIXEL_SHADER_1_1)
	{
		ID3DXBuffer *compiledShader;
		char *shader = 
			"ps.1.1\n \
			tex t0 \n\
			tex t1	\n\
			tex t2	\n\
			tex t3\n\
			mul r0.rgb, v0, t0 ; blend vertex color into t0. \n\
			mov r0.a, t0 ; the vertex alpha now carries the shroud, and must not fade the water itself. \n\
			mul r1, t1, t2 ; mul\n\
			add r1.rgb, r1, t3\n\
			mul r1.rgb, r1, v0.a ; sparkles and the edge glow do get darkened by the shroud. \n\
			+mul r0.a, r0, t3\n\
			add r0.rgb, r0, r1\n";
		hr = D3DXAssembleShader( shader, (UINT)strlen(shader), NULL, NULL, 0, &compiledShader, NULL);
		if (hr==0) {
			hr = 	DX8Wrapper::_Get_D3D_Device()->CreatePixelShader((RenderUInt32*)compiledShader->GetBufferPointer(), &m_riverWaterPixelShader);
			// the same bytecode under a second name, which the D3D11 backend draws with foam (WaterFoam)
			DX8Wrapper::_Get_D3D_Device()->CreatePixelShader((RenderUInt32*)compiledShader->GetBufferPointer(), &m_riverWaterFoamPixelShader);
			Register_Engine_Shader(m_riverWaterFoamPixelShader, "river water foam ps.1.1");
			compiledShader->Release();
		}
		shader = 
			"ps.1.1\n \
			tex t0 \n\
			tex t1	\n\
			texbem t2, t1 ; use t1 as env map adjustment on t2.\n\
			mul r0,v0,t0 ; blend vertex color into t0. \n\
			mul r1.rgb,t2,c0 ; reduce t2 (environment mapped reflection) by constant\n\
			add r0.rgb, r0, r1";
		hr = D3DXAssembleShader( shader, (UINT)strlen(shader), NULL, NULL, 0, &compiledShader, NULL);
		if (hr==0) {
			hr = 	DX8Wrapper::_Get_D3D_Device()->CreatePixelShader((RenderUInt32*)compiledShader->GetBufferPointer(), &m_waterPixelShader);
			compiledShader->Release();
			Register_Engine_Shader(m_waterPixelShader, "environment water ps.1.1");
		}
		shader = 
			"ps.1.1\n \
			tex t0 ;get water texture\n\
			tex t1 ;get white highlights on black background\n\
			tex t2 ;get white highlights with more tiling\n\
			tex t3	; get black shroud \n\
			mul r0,v0,t0 ; blend vertex color and alpha into base texture. \n\
			mad r0.rgb, t1, t2, r0	; blend sparkles and noise \n\
			mul r0.rgb, r0, t3 ; blend in black shroud \n\
			;\n";
		hr = D3DXAssembleShader( shader, (UINT)strlen(shader), NULL, NULL, 0, &compiledShader, NULL);
		if (hr==0) {
			hr = 	DX8Wrapper::_Get_D3D_Device()->CreatePixelShader((RenderUInt32*)compiledShader->GetBufferPointer(), &m_trapezoidWaterPixelShader);
			DX8Wrapper::_Get_D3D_Device()->CreatePixelShader((RenderUInt32*)compiledShader->GetBufferPointer(), &m_trapezoidWaterFoamPixelShader);
			Register_Engine_Shader(m_trapezoidWaterFoamPixelShader, "trapezoid water foam ps.1.1");
			compiledShader->Release();
		}
	}

	registerWaterStyleShaders();

	//W3D Invalidate textures after losing the device and since we peek at the textures directly, it won't
	//know to reinit them for us.  Do it here manually:
	if (m_riverTexture && !m_riverTexture->Is_Initialized())
		m_riverTexture->Init();
	if (m_waterNoiseTexture && !m_waterNoiseTexture->Is_Initialized())
		m_waterNoiseTexture->Init();
	if (m_riverAlphaEdge && !m_riverAlphaEdge->Is_Initialized())
		m_riverAlphaEdge->Init();
	if (m_waterSparklesTexture && !m_waterSparklesTexture->Is_Initialized())
		m_waterSparklesTexture->Init();
	if (m_whiteTexture && !m_whiteTexture->Is_Initialized())
	{	m_whiteTexture->Init();
		SurfaceClass *surface=m_whiteTexture->Get_Surface_Level();
		surface->DrawPixel(0,0,0xffffffff);
		REF_PTR_RELEASE(surface);
	}
	if (m_tod == TIME_OF_DAY_INVALID)
		setTimeOfDayBlend(m_skyBlendDay, m_skyBlendNight);	// a reset mid-handover: the sky mix again
}

void WaterRenderObjClass::load(void)
{
#if ZH_VULKAN_WATER
	// Map-aware movement is standard, including profiles that saved the retired selector as Off.
	m_waterMovement.Load(true);
	// A/B experiment only: read once per map load, alongside movement selection.
	const char *mediumOption = getenv("ZH_WATER_MEDIUM");
	const char *sharedOption = getenv("ZH_WATER_SHARED");
    // Clean FFT water is the default; ZH_WATER_CLEAN=0 restores the previous Modern water.
    // CLEAN implies D and takes precedence over the SHARED experiment.
    const char *cleanOption = getenv("ZH_WATER_CLEAN");
    m_modernClean = !(cleanOption && strcmp(cleanOption,"0")==0);
    WaterCleanProfile::Apply(!TheGlobalData || TheGlobalData->m_waterShoreWaveTurning,
        !TheGlobalData || TheGlobalData->m_waterWaveFiltering,
        m_useModernWater, m_modernClean);
    m_modernCleanForce=getenv("ZH_WATER_SHORE_FORCE")!=NULL;
    m_modernShared = !m_modernClean && sharedOption && strcmp(sharedOption,"1")==0;
    m_modernWindRequested = mediumOption && strcmp(mediumOption,"wind")==0;
    m_modernOneMediumWind = m_modernClean || m_modernShared || m_modernWindRequested;
	const char *movementStats = getenv("ZH_WATER_WAVE_STATS");
	if (movementStats && strcmp(movementStats, "1") == 0)
		fprintf(stderr, "water-movement: map-load mode=current\n");
	clearModernWaterOpticalTextures();
#endif
	if (m_waterTrackSystem)
		m_waterTrackSystem->loadTracks();
}

//-------------------------------------------------------------------------------------------------
/** Initializes water with dimensions and parent scene.
	* During rendering, we will render a water surface of given dimensions
	* and reflect the parent scene in its surface.  For now, waters are
	* forced to be rectangles. */
//-------------------------------------------------------------------------------------------------
Int WaterRenderObjClass::init(Real waterLevel, Real dx, Real dy, SceneClass *parentScene, WaterType type)
{
	// The water is a mesh, a bump map painted pixel by pixel and a set of render targets, all of
	// which want a device.  Under -nodevice there is none, and nothing looks at water.
	if (TheGlobalData && TheGlobalData->m_noRenderDevice)
		return 0;

	m_iBumpFrame=0;
	m_bumpFrameAccum=0.0f;
	m_fBumpScale=SEA_BUMP_SCALE;

	m_dx=dx;
	m_dy=dy;
	m_level=waterLevel;

	m_LastUpdateTime=Clock_Milliseconds();
	m_uScrollPerMs=0.001f;
	m_vScrollPerMs=0.001f;
	m_uOffset=0;
	m_vOffset=0;

	m_parentScene=parentScene;
	m_waterType = type;

	/// Hack for now
	//m_waterType = WATER_TYPE_0_TRANSLUCENT;

	///@todo: calculate a real normal/distance for arbitrary planes.
	m_planeNormal=Vector3(0,0,1);		//water plane normal
	m_planeDistance=m_level;	//water plane distance(always at zero for now)

	m_meshLight=NEW_REF(LightClass,(LightClass::DIRECTIONAL));	
	m_meshLight->Set_Ambient(Vector3(0.1f,0.1f,0.1f));
	m_meshLight->Set_Diffuse(Vector3(1.0f,1.0f,1.0f));
	m_meshLight->Set_Specular(Vector3(1.0f,1.0f,1.0f));
	m_meshLight->Set_Position(Vector3(1000,1000,1000));
	//testLight->Set_Spot_Direction(Vector3(TheGlobalData->m_terrainLightX,TheGlobalData->m_terrainLightY,TheGlobalData->m_terrainLightZ));
	m_meshLight->Set_Spot_Direction(Vector3(-0.57f,-0.57f,-0.57f));

	//Setup material for 3D Mesh water.
	m_meshVertexMaterialClass=NEW_REF(VertexMaterialClass,());
	m_meshVertexMaterialClass->Set_Shininess(20.0);
	m_meshVertexMaterialClass->Set_Ambient(1.0f,1.0f,1.0f);
	m_meshVertexMaterialClass->Set_Diffuse(1.0f,1.0f,1.0f);
	m_meshVertexMaterialClass->Set_Specular(0.5,0.5,0.5);
	m_meshVertexMaterialClass->Set_Opacity(WATER_MESH_OPACITY);
	m_meshVertexMaterialClass->Set_Lighting(true);

	//
	// assign the data from the WaterSettings[] global to the data for this
	// render object (we at present only have one water plane)
	//
	loadSetting( &m_settings[ TIME_OF_DAY_MORNING ], TIME_OF_DAY_MORNING );
	loadSetting( &m_settings[ TIME_OF_DAY_AFTERNOON ], TIME_OF_DAY_AFTERNOON );
	loadSetting( &m_settings[ TIME_OF_DAY_EVENING ], TIME_OF_DAY_EVENING );
	loadSetting( &m_settings[ TIME_OF_DAY_NIGHT ], TIME_OF_DAY_NIGHT );

	Set_Sort_Level(2);	//force water to be drawn after all other non translucent objects in scene.
	Set_Force_Visible(TRUE);	//water is always visible since it's a composite object made of multiple planes all over the map.

	ReAcquireResources();
#if 0	//MD does not support the old bump-mapped water at all so no point loading textures. -MW 8-11-03
	if (type == WATER_TYPE_2_PVSHADER || (W3DShaderManager::getChipset() >= DC_GENERIC_PIXEL_SHADER_1_1))
	{	//geforce3 specific water requires some extra D3D assets
		m_pDev=DX8Wrapper::_Get_D3D_Device();
		//save previous thumbnail mode
		bool thumbnails_enabled = WW3D::Get_Thumbnail_Enabled();
		WW3D::Set_Thumbnail_Enabled(false);

		//load bump map textures off disk
		TextureClass *pBumpSource;	//temporary textures in a format W3D understands
		TextureClass *pBumpSource2;	//temporary textures in a format W3D understands
		Int i;
		i=NUM_BUMP_FRAMES;
		while (i--)
		{
			char bump_name[128];

			sprintf(bump_name,"caust%.2d.tga",i);
			pBumpSource=WW3DAssetManager::Get_Instance()->Get_Texture(bump_name);
			sprintf(bump_name,"caustS%.2d.tga",i);
			pBumpSource2=WW3DAssetManager::Get_Instance()->Get_Texture(bump_name);
			initBumpMap(m_pBumpTexture+i, pBumpSource);
			initBumpMap(m_pBumpTexture2+i, pBumpSource2);
			WW3DAssetManager::Get_Instance()->Release_Texture(pBumpSource);
			WW3DAssetManager::Get_Instance()->Release_Texture(pBumpSource2);
			REF_PTR_RELEASE(pBumpSource);
			REF_PTR_RELEASE(pBumpSource2);
		}
		//restore previous thumpnail mode
		WW3D::Set_Thumbnail_Enabled(thumbnails_enabled);
	}
#endif

	//Setup material for regular water
	m_vertexMaterialClass=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);


	m_shaderClass = zFillAlphaShader;//ShaderClass::_PresetAlphaShader;ShaderClass::_PresetOpaqueShader;//detailOpaqueShader;
	m_shaderClass.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);	//water should be visible from both sides

	//Assets used for all types of water
	m_alphaClippingTexture=WW3DAssetManager::Get_Instance()->Get_Texture(SKYBODY_TEXTURE);

#ifdef CLIP_GEOMETRY_TO_PLANE
	m_alphaClippingTexture=WW3DAssetManager::Get_Instance()->Get_Texture("alphaclip.tga");
#endif

	m_skyBox = ((W3DAssetManager*)W3DAssetManager::Get_Instance())->Create_Render_Obj( "new_skybox", TheGlobalData->m_skyBoxScale, 0);

	//Enable clamping on all textures used by the skybox (to reduce corner seams).
	if (m_skyBox && m_skyBox->Class_ID() == RenderObjClass::CLASSID_MESH)
	{
		MeshClass *mesh=(MeshClass*) m_skyBox;
		MaterialInfoClass	*material = mesh->Get_Material_Info();

		for (Int i=0; i<material->Texture_Count(); i++)
		{
			if (material->Peek_Texture(i))
			{		
				material->Peek_Texture(i)->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
				material->Peek_Texture(i)->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
			}
		}

		REF_PTR_RELEASE(material);

		// The sky writes no depth: it stands for the infinitely far, and its faces are only a box round
		// the camera.  Written, every Direct3D 11 pass that reads the scene's depth took the box for a
		// wall; the chain's ambient occlusion shaded a grey triangle into the sky round a corner of it
		// whenever a cinematic looked up (the Baikonur launch, USA01).  The box still tests depth, so
		// the world in front hides it as before; only a draw further off than its walls (8.4 times 750
		// units) could now land on it.
		MeshModelClass *model = mesh->Get_Model();
		if (model)
		{
			for (Int pass = 0; pass < model->Get_Pass_Count(); ++pass)
			{
				if (model->Has_Shader_Array(pass))
				{
					for (Int poly = 0; poly < model->Get_Polygon_Count(); ++poly)
					{
						ShaderClass shader = model->Get_Shader(poly, pass);
						shader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);
						model->Set_Shader(poly, shader, pass);
					}
				}
				else
				{
					ShaderClass shader = model->Get_Single_Shader(pass);
					shader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);
					model->Set_Single_Shader(shader, pass);
				}
			}
			REF_PTR_RELEASE(model);
		}
	}

	m_riverTexture=WW3DAssetManager::Get_Instance()->Get_Texture(TheWaterTransparency->m_standingWaterTexture.str()); 

	//For some reason setting a NULL texture does not result in 0xffffffff for pixel shaders so using explicit "white" texture.
	m_whiteTexture=MSGNEW("TextureClass") TextureClass(1,1,WW3D_FORMAT_A4R4G4B4,MIP_LEVELS_1);
	SurfaceClass *surface=m_whiteTexture->Get_Surface_Level();
	surface->DrawPixel(0,0,0xffffffff);
	REF_PTR_RELEASE(surface);

	m_waterNoiseTexture=WW3DAssetManager::Get_Instance()->Get_Texture("Noise0000.tga");
	m_riverAlphaEdge=WW3DAssetManager::Get_Instance()->Get_Texture("TWAlphaEdge.tga");
	m_waterSparklesTexture=WW3DAssetManager::Get_Instance()->Get_Texture("WaterSurfaceBubbles.tga");
#ifdef DRAW_WATER_WAKES
	m_waterTrackSystem = NEW WaterTracksRenderSystem;
	m_waterTrackSystem->init();
#endif

	return 0;
}

void WaterRenderObjClass::updateMapOverrides(void)
{
	if (m_riverTexture && TheWaterTransparency->m_standingWaterTexture.compareNoCase(m_riverTexture->Get_Texture_Name()) != 0)
	{
		REF_PTR_RELEASE(m_riverTexture);
		m_riverTexture = WW3DAssetManager::Get_Instance()->Get_Texture(TheWaterTransparency->m_standingWaterTexture.str());
	}
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
void WaterRenderObjClass::reset( void )
{
#if ZH_VULKAN_WATER
	m_reservoirWork.reset();
	m_damField.reset();
	m_mappedFlood=FALSE;
	m_riverWakes.Clear();
	invalidateWaterPathCapture();
	m_waterPathCadence = {};
	WaterPathTracing::Clear(DX8Wrapper::_Get_D3D_Device());
	delete m_waterPathScene;
	m_waterPathScene = NULL;
#endif
#if ZH_MODERN_WATER
	m_modernObjectsForDraw.clear();m_modernObstacleObjectIDs.clear();m_waterPolygonsForDraw.clear();
	m_modernReadsReady=FALSE;
#endif
	m_modernCaptureClock.Reset(); // map/reset boundary, never texture-only resource refresh
	invalidateModernWaterShore();
	clearModernWaterFoam();
	clearModernWaterHulls();
	// TerrainVisual reuses this object across map lifetimes. Release per-level optical resources
	// even if the next map happens to reuse the same terrain allocation and polygon coordinates.
	clearModernWaterOpticalTextures();
	m_modernOpticalPolygons.clear();
	m_modernOpticalPolygonsValid=FALSE;
	m_modernHeightMap=NULL; m_modernHeightData=NULL;

	// the vertex animated water mesh is zeroed by TerrainLogic::reset, which owns it now

	if (m_waterTrackSystem)
		m_waterTrackSystem->reset();
}

// ------------------------------------------------------------------------------------------------
/** TerrainLogic::enableWaterGrid has enabled or disabled its WaterGrid, and W3DTerrainVisual::load
	* calls this with FALSE for a new map.  The grid's flag, mesh and m_disableRiver are the grid's;
	* what is left is the river flag and the buffers, rebuilt when the grid has a new allocation - the
	* old "state && m_meshData == NULL", and the reallocation setGridResolution made through here. */
// ------------------------------------------------------------------------------------------------
void WaterRenderObjClass::enableWaterGrid(Bool state)
{
	m_drawingRiver = false;

	WaterGrid *grid = TheTerrainLogic->getWaterGrid();
	if (grid->getMeshGeneration() != m_meshGeneration)
	{	//water type has changed, must allocate necessary assets for new water.
		m_meshGeneration = grid->getMeshGeneration();

		// the grid was zeroed as it was allocated; reset() did that and this
		if (m_waterTrackSystem)
			m_waterTrackSystem->reset();

		//Release existing grid data
		SAFE_RELEASE(m_vertexBufferD3D);
		SAFE_RELEASE(m_indexBufferD3D);
		releaseWaterTwins();

		//Create new grid data
		if (Render_Failed(generateIndexBuffer(grid->getCellsX()+1,grid->getCellsY()+1)))
			return;
		if (Render_Failed(generateVertexBuffer(grid->getCellsX()+1,grid->getCellsY()+1,sizeof(MaterMeshVertexFormat),false)))
			return;
	}
}

// ------------------------------------------------------------------------------------------------
/** The grid's transform was this object's own: the grid setters called Set_Transform.  They are
	* TerrainLogic's now, so the drawing takes it from there before it draws. */
// ------------------------------------------------------------------------------------------------
void WaterRenderObjClass::syncGridTransform(void)
{
	if (memcmp(&m_drawnTransform, &Transform, sizeof(Matrix3D)) != 0)
		Set_Transform(m_drawnTransform);
}

// ------------------------------------------------------------------------------------------------
/** LOGIC-THREAD.md phase 3: the grid as the draw will read it, taken from TerrainLogic at the sync
	* point (update(), from the client's pass ahead of the draw), so the tick that steps the grid beside
	* the draw writes nothing the draw reads.  A mesh only while it moves, as only then is it drawn. */
// ------------------------------------------------------------------------------------------------
void WaterRenderObjClass::takeGridForDraw(void)
{
	WaterGrid *grid = TheTerrainLogic->getWaterGrid();
	grid->getTransform(&m_drawnTransform);
	m_drawnMotionEnabled = grid->isMotionEnabled();
	m_drawnPushed = grid->wasPushed();
#if ZH_VULKAN_WATER
	// Copy the authored course while logic is stopped. A draw must never follow
	// live waypoint links, including when a map is reset behind the renderer.
	const auto &flow=WaterInteractions::published().flow;
	// wasPushed() is a transient flag. The saved breach and mesh also
	// identify a settled flood after loading, when the guide has gone.
	if(!m_drawnMotionEnabled || !m_useModernWater || !(flow.strength>0) || flow.outlet)
		m_damField.reset();
	else if(!m_damField) {
		m_damField=std::make_unique<WaterFlood::Field>();
		const Waypoint *p=TheTerrainLogic->getWaypointByName("WaveGuide1");
		for(int i=0;p && i<64;++i) {
			const Coord3D &v=*p->getLocation();
			m_damField->guide.push_back({v.x,v.y});
			p=p->getNumLinks()==1 ? p->getLink(0) : nullptr;
		}
	}
#endif
	m_drawnCellsX = grid->getCellsX();
	m_drawnCellsY = grid->getCellsY();
	m_drawnCellSize = grid->getCellSize();
	if (m_drawnMotionEnabled && grid->getMeshData())
	{
		const WaterMeshData *mesh = grid->getMeshData();
		m_drawnMesh.assign(mesh, mesh + (m_drawnCellsX+1+2)*(m_drawnCellsY+1+2));
#if ZH_VULKAN_WATER
		if(m_damField && !m_drawnPushed) {
			for(const auto &v:m_drawnMesh) if(v.preferredHeight && v.height>.05f) {
				m_drawnPushed=TRUE;
				break;
			}
		}
#endif
	}
}

// ------------------------------------------------------------------------------------------------
/** Update phase for water if we need it.  This called once per client frame reguardless
	* of how fast the logic framerate is running */
// ------------------------------------------------------------------------------------------------
void WaterRenderObjClass::update( void )
{
	// the client's pass, ahead of the draw and with no tick running: the grid the draw will read
	takeGridForDraw();

	synchronizeWaterStyle();
#if ZH_MODERN_WATER
	takeWaterPolygonsForDraw();
	takeMotionReadsForRender();
#endif
	//
	// The river scroll and the bump flipbook used to advance once per call, which is once per
	// RENDER frame. That was fine when the loop was capped and wrong now that it is not, and
	// putting them on the logic clock instead is only half right: the logic rate is the game
	// speed setting (30 in the shell, 60 in a skirmish), so the water sped up with it. Neither
	// clock is the water's - it is scenery, so it runs off the wall clock.
	//
	// The per-second figures below are EA's per-frame steps times the 30 fps they were authored
	// against, so a speed of 1.0f reproduces the shipped tempo exactly. It reads as a boil rather
	// than a swell at that rate, most visibly on the shell map behind the main menu.
	//
	// Two rates, not one. The scroll and the noise wobble are the swell and are continuous, so
	// scaling them just slows the motion. The bump texture is a 32-frame flipbook and is the fine
	// ripple, and a flipbook has no in-between state: the only way to slow it is to hold each
	// frame longer, and at 0.2 that is six frames a second - the eye reads that as a stutter, not
	// as slow water. So the flipbook keeps its authored rate and only the scroll is scaled.
	//
	const Real BUMP_FRAMES_PER_SEC = AUTHORED_FPS;

	{
		//
		// timeGetTime ticks at 1ms even under timeBeginPeriod(1), and an uncapped shell runs
		// several hundred frames a second, so the per-frame delta alternated between 0 and 1ms
		// and the surface advanced in visible lurches. The performance counter is sub-microsecond.
		//
		static long long perfFreq = 0;
		static long long lastCount = 0;

		if (perfFreq == 0)
			perfFreq = Clock_Ticks_Per_Second();
		const long long nowCount = Clock_Ticks();
		if (lastCount == 0)
			lastCount = nowCount;

		Real elapsedSec = (perfFreq != 0)
			? (Real)((double)(nowCount - lastCount) / (double)perfFreq) : 0.0f;
		lastCount = nowCount;
		if (elapsedSec > 0.1f)
			elapsedSec = 0.1f;		// a level load must not jump the surface forward

		// a pause or a script's time freeze stops every unit and particle; the water stops with them
		const Bool waterFrozen=TheGameLogic->isGamePaused() || TheScriptEngine->isTimeFrozenScript() || TheScriptEngine->isTimeFrozenDebug();
		if (waterFrozen) elapsedSec = 0.0f;

		// Eligible throughout pre-roll and after the selected range as well: eligibility must not
		// introduce a load-duration origin or a discontinuity at the first recorded subframe.
#if ZH_VULKAN_WATER
		// Sun-shadow comparison screenshots use the same absolute picture clock as
		// water videos, so a slower capture pass cannot change the comparison's waves.
		const bool captureClock=GameEngine_isShadowCaptureClock() || WaterCaptureClock::Enabled(getenv("ZH_WATER_CAPTURE_CLOCK"),
			TheGlobalData->m_controlPort,TheGlobalData->m_videoStartFrame,TheGlobalData->m_videoEndFrame,
			TheGameLogic->isInGame() && !TheGameLogic->isInShellGame(),
			TheGameLogic->isInMultiplayerGame(), TheGameLogic->isInReplayGame());
#else
		const bool captureClock = false;
#endif
		double capturePicture=0;
		if(captureClock) {
			const WaterCaptureClock::Sample sample=m_modernCaptureClock.Update(GameEngine_pictureFrame(),waterFrozen);
			capturePicture=sample.picture;m_modernWaveTime=(Real)sample.seconds;elapsedSec=(Real)sample.elapsed;
		} else {
			m_modernCaptureClock.Reset();
			m_modernWaveTime = WaterSurfaceModel::AdvanceTime(m_modernWaveTime, elapsedSec, false, false, false);
		}
#if ZH_MODERN_WATER
		// Client updates are independent of water visibility and reflected render recursion.
		// Build every level once, then advance the fixed-world source even when the camera pans away.
		if(m_useModernWater && m_trapezoidWaterPixelShader) {
			updateModernWaterTextures();refreshModernWaterOpticalPolygons();updateModernWaterShore();
		}
#endif
		if(captureClock) {
			// Reconstruct all water presentation phases, including legacy fallback textures, from
			// the same absolute time. No repeated-add drift and no inherited shell/load phase.
			const double step=capturePicture*(AUTHORED_FPS/double(LOGICFRAMES_PER_SECOND))
				*(ModernWater::UsesOriginalGraphics() ? 1.0 : double(WATER_SCROLL_SPEED));
			m_riverVOrigin=(Real)(0.002*step);
			m_riverXOffset=(Real)std::fmod((0.0125*33/5000)*step,1.0);
			m_riverYOffset=(Real)std::fmod((2*0.0125*33/5000)*step,1.0);
			const double bump=capturePicture*(BUMP_FRAMES_PER_SEC/double(LOGICFRAMES_PER_SECOND));
			m_bumpFrameAccum=(Real)(bump-std::floor(bump));
			m_iBumpFrame=(Int)std::fmod(std::floor(bump),double(NUM_BUMP_FRAMES));
		} else {
		const Real step = elapsedSec * AUTHORED_FPS * (ModernWater::UsesOriginalGraphics() ? 1.0f : WATER_SCROLL_SPEED);

		m_riverVOrigin += 0.002f * step;
		m_riverXOffset += (Real)(0.0125*33/5000) * step;
		m_riverYOffset += (Real)(2*0.0125*33/5000) * step;
		if (m_riverXOffset > 1) m_riverXOffset -= 1;
		if (m_riverYOffset > 1) m_riverYOffset -= 1;
		if (m_riverXOffset < -1) m_riverXOffset += 1;
		if (m_riverYOffset < -1) m_riverYOffset += 1;

		// the flipbook runs at its authored rate - see the two-rates note above
		m_bumpFrameAccum += elapsedSec * BUMP_FRAMES_PER_SEC;
		while (m_bumpFrameAccum >= 1.0f)
		{
			m_bumpFrameAccum -= 1.0f;
			m_iBumpFrame++;
			if (m_iBumpFrame >= NUM_BUMP_FRAMES) {
				m_iBumpFrame = 0;
			}
		}
		}
	}

	/* The mesh motion that was here - the part of the water the simulation reads - is stepped by the
	   logic now, once per logic frame: TerrainLogic's WaterGrid::update, from GameLogic::update (T1c,
	   defect 17; the grid moved to TerrainLogic in M7). */

}  // end update

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::replaceSkyboxTexture(const AsciiString& oldTexName, const AsciiString& newTextName)
{
	if (m_skyBox == NULL)
		return;	// no new_skybox model in this art (the mod case in render below)

	W3DAssetManager* assetManager = ((W3DAssetManager*)W3DAssetManager::Get_Instance());

	assetManager->replacePrototypeTexture(m_skyBox, oldTexName.str(), newTextName.str());

	//Enable clamping on all textures used by the skybox (to reduce corner seams).
	if (m_skyBox && m_skyBox->Class_ID() == RenderObjClass::CLASSID_MESH)
	{
		MeshClass *mesh=(MeshClass*) m_skyBox;
		MaterialInfoClass	*material = mesh->Get_Material_Info();

		for (Int i=0; i<material->Texture_Count(); i++)
		{
			if (material->Peek_Texture(i))
			{		
				material->Peek_Texture(i)->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
				material->Peek_Texture(i)->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
			}
		}
	}

}

//-------------------------------------------------------------------------------------------------
/** Adjusts various water/sky rendering settings that depend on time of day. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::setTimeOfDay(TimeOfDay tod)
{
	m_tod=tod;
	if (m_waterType == WATER_TYPE_2_PVSHADER)
		generateVertexBuffer(PATCH_SIZE,PATCH_SIZE,sizeof(SEA_PATCH_VERTEX),true);	//update the water mesh with new lighting/alpha
}

static UnsignedInt blendColor(UnsignedInt a, UnsignedInt b, Real t)
{
	UnsignedInt out = 0;
	for (Int shift = 0; shift < 32; shift += 8)
	{
		const Real ca = (Real)((a >> shift) & 0xff), cb = (Real)((b >> shift) & 0xff);
		out |= ((UnsignedInt)(ca + (cb - ca) * t + 0.5f) & 0xff) << shift;
	}
	return out;
}

//-------------------------------------------------------------------------------------------------
/** The day and night cycle's water: at the turn of the dusk and the dawn it moves from the day's
	setting to the night's over a few seconds instead of in one picture.  The blend is built in the
	setting slot no hour uses (TIME_OF_DAY_INVALID) and drawn from there, the colours mixed, the sky
	the two skies mixed into a texture of its own (renderSkyBlend) and the scroll the day's; at either
	end it is the plain hour again.  The sky plane, the moon and the Atmosphere option's sky all read
	the mix, so none of them changes in one picture. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::setTimeOfDayBlend(TimeOfDay day, Real night)
{
	if (night <= 0.0f || day == TIME_OF_DAY_NIGHT)
	{
		setTimeOfDay(night >= 1.0f ? TIME_OF_DAY_NIGHT : day);
		return;
	}
	if (night >= 1.0f)
	{
		setTimeOfDay(TIME_OF_DAY_NIGHT);
		return;
	}
	const Setting &a = m_settings[day];
	const Setting &b = m_settings[TIME_OF_DAY_NIGHT];
	const Setting &nearer = a;
	Setting &mix = m_settings[TIME_OF_DAY_INVALID];
	TextureClass *sky = nearer.skyTexture;
	m_skyBlendNight = night;	// the moon's fade too
	if (a.skyTexture != NULL && b.skyTexture != NULL && a.skyTexture != b.skyTexture)
	{
		if (m_skyBlendTexture == NULL)
		{	// no larger than 512 nor the screen: under -d3d9 the target shares the screen's depth buffer
			SurfaceClass::SurfaceDescription desc;
			a.skyTexture->Get_Level_Description(desc, 0);
			Int size = (desc.Width >= 512) ? 512 : 256;
			int screenWidth = 0, screenHeight = 0, screenBits = 0;
			bool screenWindowed = true;
			WW3D::Get_Device_Resolution(screenWidth, screenHeight, screenBits, screenWindowed);
			while (size > 64 && size > screenHeight)
				size /= 2;
			m_skyBlendTexture = DX8Wrapper::Create_Render_Target(size, size);
		}
		if (m_skyBlendTexture != NULL)
		{	// with no device for a target (headless) the day's sky stays until the night's, as it was
			sky = m_skyBlendTexture;
			m_skyBlendDay = day;
			m_skyBlendDirty = TRUE;
		}
	}
	REF_PTR_SET(mix.skyTexture, sky);
	REF_PTR_SET(mix.waterTexture, nearer.waterTexture);
	mix.waterRepeatCount = nearer.waterRepeatCount;
	mix.skyTexelsPerUnit = nearer.skyTexelsPerUnit;
	mix.uScrollPerMs = nearer.uScrollPerMs;
	mix.vScrollPerMs = nearer.vScrollPerMs;
	mix.vertex00Diffuse = blendColor(a.vertex00Diffuse, b.vertex00Diffuse, night);
	mix.vertex10Diffuse = blendColor(a.vertex10Diffuse, b.vertex10Diffuse, night);
	mix.vertex11Diffuse = blendColor(a.vertex11Diffuse, b.vertex11Diffuse, night);
	mix.vertex01Diffuse = blendColor(a.vertex01Diffuse, b.vertex01Diffuse, night);
	mix.waterDiffuse = blendColor(a.waterDiffuse, b.waterDiffuse, night);
	mix.transparentWaterDiffuse = blendColor(a.transparentWaterDiffuse, b.transparentWaterDiffuse, night);
	setTimeOfDay(TIME_OF_DAY_INVALID);
}

//-------------------------------------------------------------------------------------------------
/**Copies GDF settings dealing with a particular time of day into our own
	* structures.  Also allocates any required W3D assets (textures). */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::loadSetting( Setting *setting, TimeOfDay timeOfDay )
{
	SurfaceClass::SurfaceDescription surfaceDesc;

	// sanity
	DEBUG_ASSERTCRASH( setting, ("WaterRenderObjClass::loadSetting, NULL setting\n") );

	// textures
	setting->skyTexture = WW3DAssetManager::Get_Instance()->Get_Texture( WaterSettings[ timeOfDay ].m_skyTextureFile.str() );
	setting->waterTexture = WW3DAssetManager::Get_Instance()->Get_Texture( WaterSettings[ timeOfDay ].m_waterTextureFile.str() );

	// texelss per unit
	setting->skyTexelsPerUnit = WaterSettings[ timeOfDay ].m_skyTexelsPerUnit;
	setting->waterTexture->Get_Level_Description( surfaceDesc, 0 );
	setting->skyTexelsPerUnit /= (Real)surfaceDesc.Width;

	// water repeat
	setting->waterRepeatCount = WaterSettings[ timeOfDay ].m_waterRepeatCount;

	// U and V scroll per ms
	setting->uScrollPerMs = WaterSettings[ timeOfDay ].m_uScrollPerMs;
	setting->vScrollPerMs = WaterSettings[ timeOfDay ].m_vScrollPerMs;

	//
	// vertex colors
	//
	// bottom left
	setting->vertex00Diffuse = (WaterSettings[ timeOfDay ].m_vertex00Diffuse.red << 16) |
														 (WaterSettings[ timeOfDay ].m_vertex00Diffuse.green << 8) |
														  WaterSettings[ timeOfDay ].m_vertex00Diffuse.blue;
	// top left
	setting->vertex01Diffuse = (WaterSettings[ timeOfDay ].m_vertex01Diffuse.red << 16) |
														 (WaterSettings[ timeOfDay ].m_vertex01Diffuse.green << 8) |
														  WaterSettings[ timeOfDay ].m_vertex01Diffuse.blue;
	// bottom right
	setting->vertex10Diffuse = (WaterSettings[ timeOfDay ].m_vertex10Diffuse.red << 16) |
														 (WaterSettings[ timeOfDay ].m_vertex10Diffuse.green << 8) |
														  WaterSettings[ timeOfDay ].m_vertex10Diffuse.blue;
	// top right
	setting->vertex11Diffuse = (WaterSettings[ timeOfDay ].m_vertex11Diffuse.red << 16) |
														 (WaterSettings[ timeOfDay ].m_vertex11Diffuse.green << 8) |
														  WaterSettings[ timeOfDay ].m_vertex11Diffuse.blue;

	// diffuse water color
	setting->waterDiffuse = (WaterSettings[ timeOfDay ].m_waterDiffuseColor.alpha << 24) |
												  (WaterSettings[ timeOfDay ].m_waterDiffuseColor.red		<< 16) |
													(WaterSettings[ timeOfDay ].m_waterDiffuseColor.green << 8) |
												   WaterSettings[ timeOfDay ].m_waterDiffuseColor.blue;

	// transparent water color
	setting->transparentWaterDiffuse = (WaterSettings[ timeOfDay ].m_transparentWaterDiffuse.alpha << 24) |
																		 (WaterSettings[ timeOfDay ].m_transparentWaterDiffuse.red	 << 16) |
																		 (WaterSettings[ timeOfDay ].m_transparentWaterDiffuse.green << 8) |
																		  WaterSettings[ timeOfDay ].m_transparentWaterDiffuse.blue;

}

#if ZH_VULKAN_WATER
void WaterRenderObjClass::synchronizeWaterReflection(void)
{
    // Wave controls change shader sampling and the packed CPU heading payload. Publish
    // both together before any reflection or main water draw, even while paused.
    if(WaterCleanProfile::Apply(!TheGlobalData || TheGlobalData->m_waterShoreWaveTurning,
        !TheGlobalData || TheGlobalData->m_waterWaveFiltering,
        m_useModernWater, m_modernClean) && m_modernClean)
        clearModernWaterOpticalTextures();
	// Accept updates the preferences; only this boundary publishes them to the SDL
	// renderer. It also runs while the options menu has paused simulation.
	if (TheGlobalData)
		WaterPerformanceSettings::Apply(TheGlobalData->m_waterReflectionEnabled,
			TheGlobalData->m_waterFftResolution, TheGlobalData->m_waterRefractionQuality,
			TheGlobalData->m_waterReflectionDetail, TheGlobalData->m_waterShadingResolution);
	const WaterScreenReflection::Mode mode = WaterScreenReflection::ResolveRuntime(
		TheGlobalData ? TheGlobalData->m_waterReflection : 2,
		WaterPerformanceSettings::Applied().sceneReflections);
	WaterPerformanceSettings::Applied().sceneColourRequired = WaterPerformanceSettings::SceneColourRequired(
		WaterPerformanceSettings::Applied().refraction, WaterScreenReflection::Traces(mode));
	if (mode != m_waterReflectionMode)
	{
		m_waterPathCadence = {};
		if (WaterScreenReflection::IsPathTraced(m_waterReflectionMode))
		{
			WaterPathTracing::Clear(DX8Wrapper::_Get_D3D_Device());
			delete m_waterPathScene;
			m_waterPathScene = NULL;
			m_waterPathReady = FALSE;
		}
		// The mirror may have sat unused while the scene moved. Refresh it on the first
		// frame back, even when the camera is still where the old reflection was drawn.
		if (m_useModernWater && (WaterScreenReflection::UsesMirror(mode) || WaterScreenReflection::IsPathTraced(mode)))
			m_reflectionReused = TRUE;
		m_waterReflectionMode = mode;
	}
	if (usesModernMapWater() && mode==WaterScreenReflection::SkyOnly)
		releaseMapReflectionTarget();
	const Bool pathTracing = m_useModernWater && (WaterScreenReflection::IsPathTraced(mode) ||
        (WaterPathTracing::HardwareRequested() && WaterPerformanceSettings::Applied().sceneReflections &&
            WaterPathTracing::HardwareAvailable(DX8Wrapper::_Get_D3D_Device())));
	if (!pathTracing && m_waterPathScene && (!WaterPathTracing::HardwareRequested() ||
        !m_useModernWater || !WaterPerformanceSettings::Applied().sceneReflections))
	{
		WaterPathTracing::Clear(DX8Wrapper::_Get_D3D_Device());
		delete m_waterPathScene;
		m_waterPathScene = NULL;
	}
	m_waterPathReady = FALSE;
	m_waterPathReproject = FALSE;
}
#endif

//-------------------------------------------------------------------------------------------------
/** Our water may use effects that require run-time rendered textures.  These
	*	textures need to be updated before we start rendering to the main screen
	* render target because D3D doesn't multiple render targets. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::updateRenderTargetTextures(CameraClass *cam)
{
	// This render boundary also runs while the game/options menu is paused.
	synchronizeWaterStyle();
#if ZH_VULKAN_WATER
	synchronizeWaterReflection();
	const WaterScreenReflection::Mode mode=m_waterReflectionMode;
	const Bool pathTracing=m_useModernWater && (WaterScreenReflection::IsPathTraced(mode) ||
        (WaterPathTracing::HardwareRequested() && WaterPerformanceSettings::Applied().sceneReflections &&
            WaterPathTracing::HardwareAvailable(DX8Wrapper::_Get_D3D_Device())));
	const Bool paceCapture = pathTracing && WaterScreenReflection::IsPathTraced(mode)
		&& m_modernGameplayForDraw && !GameEngine_isVideoFrame();
	const uint64_t nowMs = pathTracing ? uint64_t(Clock_Ticks())/(uint64_t(Clock_Ticks_Per_Second())/1000) : 0;
	if (paceCapture && m_waterPathCadence.BeginFrame(nowMs) && std::getenv("ZH_WATER_CADENCE_PROFILE"))
		std::fprintf(stderr,"[water-path-cadence] logic=%u fps=%.1f interval_ms=%u captures=%u\n",
			m_modernMotionFrame,m_waterPathCadence.MeasuredFps(),m_waterPathCadence.IntervalMs(),
			m_waterPathCadence.LastWindowCaptures());
#else
	const Bool pathTracing = FALSE;
#endif
	if (m_skyBlendDirty)
		renderSkyBlend();
	if (!cam || !TheTerrainRenderObject || !TheTerrainRenderObject->getMap()) {
#if ZH_VULKAN_WATER
		invalidateWaterPathCapture();
#endif
		return;
	}
#if ZH_VULKAN_WATER
	if (pathTracing && m_waterPathCadence.ObserveContext(m_parentScene,TheTerrainRenderObject->getMap()))
		invalidateWaterPathCapture();
	// Visibility is independent of the selected PT backend/quality and is evaluated
	// before held-capture reuse, scene export, or native capture work.
	if (pathTracing && m_waterType == WATER_TYPE_0_TRANSLUCENT && !admitWaterPathCapture(cam,nowMs)) {
		invalidateWaterPathCapture();
		m_reflectionAreaMax = m_reflectionAreaMin;
		return;
	}
#endif

	if (m_waterType == WATER_TYPE_2_PVSHADER && getClippedWaterPlane(cam, NULL))
	{
		m_reflectionAreaMin.Set(-1.0f, -1.0f);
		m_reflectionAreaMax.Set(1.0f, 1.0f);
		renderMirror(cam, m_level);	//generate texture containing reflected scene
	}

	// Classic has no scene reflection. Modern's Legacy mode still needs its mirror.
	if (!usesModernMapWater())
		return;
#if ZH_VULKAN_WATER
	// Screen-space and sky-only reflection draw no mirror; the shader then reads none.
	if (!WaterScreenReflection::UsesMirror(mode) && !pathTracing)
		return;
#endif
	ensureMapReflectionTarget();
	if (!m_pReflectionTexture && !pathTracing)
		return;

	// One mirror a frame, so the first water area in view decides the plane.  A map whose visible
	// water sits at two different heights reflects the second one at the first one's level, and says
	// so to the shadow pass (m_reflectionLevelsDiffer).  The mirror only covers the part of the screen
	// the water is drawn on: whatever stands outside that part of its frustum can never show in the
	// water, and is culled before it costs a draw.
	Bool waterInView = FALSE;
	Bool waterBehindCamera = FALSE;
	Real level = m_reflectionLevel;
	m_reflectionLevelsDiffer = FALSE;
	Vector2 areaMin(1.0f, 1.0f);
	Vector2 areaMax(-1.0f, -1.0f);
#if ZH_MODERN_WATER
	for (const WaterPolygonForDraw &polygon:m_waterPolygonsForDraw)
#else
	for (PolygonTrigger *pTrig=PolygonTrigger::getFirstPolygonTrigger(); pTrig; pTrig = pTrig->getNext())
#endif
	{
#if ZH_MODERN_WATER
		const WaterPolygonForDraw *pTrig=&polygon;
#endif
		if (!pTrig->isWaterArea() || pTrig->getNumPoints() < 3)
			continue;

		Real rotorVertical=0;
#if ZH_VULKAN_WATER
		if (!pTrig->isRiver()) {
			const auto &surface=AircraftEffects_waterSurface();
			if (surface.count || WaterInteractions::published().crestCount) for (Int k=1;k<pTrig->getNumPoints()-1;k+=2) {
				const Int corner[4]={k+2<pTrig->getNumPoints()?k+2:k+1,k+1,k,0};
				Vector3 patch[4];
				for (Int n=0;n<4;++n) {
					const ICoord3D &p=*pTrig->getPoint(corner[n]);patch[n]=Vector3(float(p.x),float(p.y),float(p.z));
				}
				if (modernWaterRotorTouchesQuad(surface,patch) || impactTouchesQuad(patch)) {
					rotorVertical=WaterSurfaceModel::MaxDisplacement+AircraftWaterSurface::MaxDisplacement;break;
				}
			}
		}
#endif
		Coord3D center;
		pTrig->getCenterXY(&center);
		center.z = TheTerrainRenderObject->getDrawHeight(center.x, center.y);
		if (cam->Cull_Sphere(SphereClass(Vector3(center.x, center.y, center.z), pTrig->getRadius()+rotorVertical)))
			continue;

		if (!waterInView)
			level = pTrig->getPoint(0)->z;
		else if (pTrig->getPoint(0)->z != level)
			m_reflectionLevelsDiffer = TRUE;
		waterInView = TRUE;

		for (Int pointIndex = 0; pointIndex < pTrig->getNumPoints(); ++pointIndex)
		{
			const ICoord3D *point = pTrig->getPoint(pointIndex);
			Vector3 projected;
			if (cam->Project(projected, Vector3(point->x, point->y, point->z)) == CameraClass::OUTSIDE_NEAR_CLIP)
			{
				waterBehindCamera = TRUE;
				continue;
			}
			areaMin.X = min(areaMin.X, projected.X);
			areaMin.Y = min(areaMin.Y, projected.Y);
			areaMax.X = max(areaMax.X, projected.X);
			areaMax.Y = max(areaMax.Y, projected.Y);
			if (rotorVertical>0) for (Int sign=-1;sign<=1;sign+=2) {
				if (cam->Project(projected,Vector3(point->x,point->y,point->z+sign*rotorVertical))==CameraClass::OUTSIDE_NEAR_CLIP) {
					waterBehindCamera=TRUE;continue;
				}
				areaMin.X=min(areaMin.X,projected.X);areaMin.Y=min(areaMin.Y,projected.Y);
				areaMax.X=max(areaMax.X,projected.X);areaMax.Y=max(areaMax.Y,projected.Y);
			}
		}
	}

	if (!waterInView) {
#if ZH_VULKAN_WATER
		invalidateWaterPathCapture();
#endif
		return;
	}

	const Real limit = 1.0f;
	if (waterBehindCamera)
	{	//a corner the camera cannot project says nothing about where the rest lands
		areaMin.Set(-limit, -limit);
		areaMax.Set(limit, limit);
	}

	const Vector2 drawMin(max(areaMin.X - WATER_REFLECTION_AREA_MARGIN, -limit), max(areaMin.Y - WATER_REFLECTION_AREA_MARGIN, -limit));
	const Vector2 drawMax(min(areaMax.X + WATER_REFLECTION_AREA_MARGIN, limit), min(areaMax.Y + WATER_REFLECTION_AREA_MARGIN, limit));
	if (drawMin.X >= drawMax.X || drawMin.Y >= drawMax.Y) {
#if ZH_VULKAN_WATER
		invalidateWaterPathCapture();
#endif
		return;	//every corner is off one side of the screen
	}

	// A camera that has not moved looks at the same water from the same place, so a reflection one
	// frame old lines up with it exactly and only what moved in it is a frame late.  Such a frame
	// keeps the last texture, and the one after it draws a new one.
	const Bool cameraMoved = memcmp(&cam->Get_Transform(), &m_reflectionCameraTransform, sizeof(Matrix3D)) != 0;
	if (!pathTracing && !cameraMoved && !m_reflectionReused)
	{
		m_reflectionReused = TRUE;
		return;
	}

	m_reflectionReused = FALSE;
	m_reflectionCameraTransform = cam->Get_Transform();
	m_reflectionLevel = level;
	m_reflectionAreaMin = drawMin;
	m_reflectionAreaMax = drawMax;

#if ZH_VULKAN_WATER
	if (pathTracing && updatePathTracedReflection(cam,nowMs,paceCapture))
		return;
    // A refused hardware override retains the selected SSR/Sky behavior. Mirror/Hybrid
    // retain their planar capture, and PathTraced already retried its software tracer.
    if (!WaterScreenReflection::UsesMirror(mode) && !WaterScreenReflection::IsPathTraced(mode))
        return;
#endif
	if (!m_pReflectionTexture) return;
	renderMirror(cam, m_reflectionLevel);
}

#if ZH_VULKAN_WATER
void WaterRenderObjClass::invalidateWaterPathCapture(void)
{
	m_waterPathCadence.InvalidateCapture();
	m_waterPathSchedule.Reset();
	m_waterPathHasView = FALSE;
	m_waterPathReady = FALSE;
	m_waterPathReproject = FALSE;
}

Bool WaterRenderObjClass::admitWaterPathCapture(CameraClass *cam, uint64_t nowMs)
{
	using namespace WaterCaptureVisibility;
	WorldHeightMap *map = TheTerrainRenderObject->getMap();
	const double vertical = WaterSurfaceModel::MaxDisplacement + 0.01;
	const double horizontal = WaterFftGeometry::MaxHorizontalDisplacement + 0.01;
	const int width = map->getXExtent(), height = map->getYExtent(), border = map->getBorderSize();
	const uint8_t *heights = map->getDataPtr();
	const Vector3 eye = cam->Get_Position();
	Point3 nearCorners[4];
	const Vector3 *corners = cam->Get_Frustum_Corners(); // Engine order: the first four are near.
	for (int i = 0; i < 4; ++i) nearCorners[i] = {corners[i].X,corners[i].Y,corners[i].Z};
	const Bool eyeClear = WaterTerrainCulling::CameraAboveTerrain(heights,width,height,border,
		MAP_XY_FACTOR,MAP_HEIGHT_SCALE,eye.X,eye.Y,eye.Z);
	const Bool nearClear = NearPlaneAboveTerrain(nearCorners,heights,width,height,border,MAP_XY_FACTOR,MAP_HEIGHT_SCALE);
	Result reason = Result::Offscreen;
	if (m_drawnMotionEnabled)
		reason = Result::UnknownSurface; // The independent simulation grid is not a flat polygon.
	else {
		Plane planes[6];
		const PlaneClass *frustum = cam->Get_Frustum_Planes();
		for (int i = 0; i < 6; ++i)
			planes[i] = {-frustum[i].N.X,-frustum[i].N.Y,-frustum[i].N.Z,frustum[i].D};
		// Reuse only the exact immutable snapshot the terrain cache belongs to.
		// A changed live height byte must immediately restore capture admission.
		const Bool sameTerrain = map == m_modernHeightMap && heights == m_modernHeightData
			&& border == m_modernHeightBorder && width == m_modernHeightWidth && height == m_modernHeightHeight
			&& m_modernHeights.size() == size_t(width)*height
			&& memcmp(m_modernHeights.data(),heights,m_modernHeights.size()) == 0;
		WaterTerrainCulling::WetNodeCache *cache = sameTerrain ? &m_modernTerrainProofCache : nullptr;
		for (const auto &polygon : m_waterPolygonsForDraw) {
			if (polygon.getNumPoints() < 3) continue;
			const double level = polygon.points[0].z;
			Bounds bounds = {double(polygon.points[0].x),double(polygon.points[0].y),
				double(polygon.points[0].x),double(polygon.points[0].y)};
			Bool flat = !polygon.isRiver();
			for (const auto &point : polygon.points) {
				bounds.minX = min(bounds.minX,double(point.x)); bounds.maxX = max(bounds.maxX,double(point.x));
				bounds.minY = min(bounds.minY,double(point.y)); bounds.maxY = max(bounds.maxY,double(point.y));
				flat = flat && point.z == level;
			}
			if (!flat) { reason = Result::UnknownSurface; break; }
			const auto &rotorSurface=AircraftEffects_waterSurface();
			const Bool rotorBounds=rotorSurface.Intersects(Real(level),Real(bounds.minX),Real(bounds.minY),Real(bounds.maxX),Real(bounds.maxY)) ||
				WaterInteractions::published().intersects(Real(level),Real(bounds.minX),Real(bounds.minY),Real(bounds.maxX),Real(bounds.maxY));
			const double patchVertical=vertical+(rotorBounds?AircraftWaterSurface::MaxDisplacement:0.0f);
			const Result area = Classify(bounds,level,planes,sameTerrain ? m_modernHeights.data() : heights,
				width,height,border,MAP_XY_FACTOR,MAP_HEIGHT_SCALE,patchVertical,horizontal,cache,
				eyeClear && nearClear && eye.Z > level + patchVertical);
			if (!Hidden(area)) { reason = area; break; }
			if (area == Result::Dry) reason = area;
		}
	}
	const Bool admitted = !Hidden(reason);
	++m_waterPathAdmissionChecks;
	if (!admitted) ++m_waterPathAdmissionSkips;
	if (m_waterPathAdmissionReports < 64 && std::getenv("ZH_WATER_VISIBILITY_PROFILE")
		&& (m_waterPathAdmissionReason != Int(reason) || nowMs-m_waterPathAdmissionReportMs >= 500)) {
		std::fprintf(stderr,"[water-path-admission] reason=%s admitted=%u checks=%u skips=%u eye=%.2f,%.2f,%.2f map=%dx%d eye_clear=%u near_clear=%u\n",
			Name(reason),unsigned(admitted),m_waterPathAdmissionChecks,m_waterPathAdmissionSkips,
			eye.X,eye.Y,eye.Z,width,height,unsigned(eyeClear),unsigned(nearClear));
		m_waterPathAdmissionReason = Int(reason);
		m_waterPathAdmissionReportMs = nowMs;
		++m_waterPathAdmissionReports;
	}
	return admitted;
}

Bool WaterRenderObjClass::updatePathTracedReflection(CameraClass *cam, uint64_t nowMs, Bool paceCapture)
{
	if (!m_waterPathScene) return FALSE;

	// Rotate the cropped view plane directly. Un_Project adds the camera position,
	// then subtracting it loses direction precision for the distant isometric camera.
	Vector2 planeMin, planeMax;
	cam->Get_View_Plane(planeMin,planeMax);
	const float left = planeMin.X+(planeMax.X-planeMin.X)*(m_reflectionAreaMin.X+1.0f)*0.5f;
	const float right = planeMin.X+(planeMax.X-planeMin.X)*(m_reflectionAreaMax.X+1.0f)*0.5f;
	const float bottom = planeMin.Y+(planeMax.Y-planeMin.Y)*(m_reflectionAreaMin.Y+1.0f)*0.5f;
	const float top = planeMin.Y+(planeMax.Y-planeMin.Y)*(m_reflectionAreaMax.Y+1.0f)*0.5f;
	Vector3 topLeft, rayDx, rayDy;
	Matrix3D::Rotate_Vector(cam->Get_Transform(),Vector3(left,top,-1.0f),&topLeft);
	Matrix3D::Rotate_Vector(cam->Get_Transform(),Vector3(right-left,0.0f,0.0f),&rayDx);
	Matrix3D::Rotate_Vector(cam->Get_Transform(),Vector3(0.0f,bottom-top,0.0f),&rayDy);
	Vector3 origin = cam->Get_Position();
	topLeft.Z = -topLeft.Z;
	rayDx.Z = -rayDx.Z;
	rayDy.Z = -rayDy.Z;
	origin.Z = 2.0f*m_reflectionLevel-origin.Z;
	WaterPathTracing::View view;
	WaterPathTracing::ApplyReflectionDetail(view,WaterPerformanceSettings::Applied().reflectionDetail);
	view.origin = {origin.X,origin.Y,origin.Z};
	view.rayTopLeft = {topLeft.X,topLeft.Y,topLeft.Z};
	view.rayDx = {rayDx.X,rayDx.Y,rayDx.Z};
	view.rayDy = {rayDy.X,rayDy.Y,rayDy.Z};
	view.waterLevel = m_reflectionLevel;
	if (TheGlobalData)
	{
		const Coord3D &sun = TheGlobalData->m_terrainLightPos[0];
		const RGBColor &colour = TheGlobalData->m_terrainDiffuse[0];
		view.sunDirection = {-sun.x,-sun.y,-sun.z};
		view.sunRadiance = WaterPathTracing::DisplayDiffuseToIrradiance({colour.red,colour.green,colour.blue});
		const float daylight = max(0.0f,min(1.0f,max(colour.red,max(colour.green,colour.blue))));
		const float skyScale = 0.06f+0.94f*daylight;
		// Match the map-water sky's display-to-linear conversion and night dimming.
		view.skyLow = WaterPathTracing::DisplayToLinear({0.49f*skyScale,0.62f*skyScale,0.68f*skyScale});
		view.skyHigh = WaterPathTracing::DisplayToLinear({0.23f*skyScale,0.38f*skyScale,0.48f*skyScale});
	}
	const Bool viewChanged = !m_waterPathHasView
		|| memcmp(&view,&m_waterPathView,sizeof(view))!=0;
    const Bool hardwarePathRequested=WaterScreenReflection::IsPathTraced(m_waterReflectionMode) &&
        (HardwareRayTracing::Requested() || WaterPathTracing::HardwarePathRequested());
    const Bool useHardwarePath=hardwarePathRequested &&
        HardwareRayTracing::Available(DX8Wrapper::_Get_D3D_Device()) &&
        WaterPathTracing::HardwareAvailable(DX8Wrapper::_Get_D3D_Device(),true);
    const Bool hardwareOneBounce=!hardwarePathRequested && WaterPathTracing::HardwareRequested()
        && WaterPathTracing::HardwareAvailable(DX8Wrapper::_Get_D3D_Device());
    using Capture=W3DWaterPathScene::Capture;
    const Capture capture=useHardwarePath ? Capture::HardwarePath
        : hardwareOneBounce ? Capture::HardwareReflection : Capture::SoftwarePath;
    const Bool captureChanged=m_waterPathScene->RequestedCapture()!=capture;
	if (paceCapture && !m_waterPathCadence.ShouldCapture() && !captureChanged && m_waterPathHasView
		&& view.waterLevel == m_waterPathView.waterLevel && view.size == m_waterPathView.size
		&& WaterPathTracing::HasCapture(DX8Wrapper::_Get_D3D_Device())) {
		m_waterPathReady = TRUE;
		m_waterPathReproject = viewChanged;
		return TRUE;
	}
	m_waterPathCadence.InvalidateCapture(); // A failed export or submission must be retried.
    const auto hardwareLogicFrame = useHardwarePath ? std::optional<uint32_t>(m_modernMotionFrame) : std::nullopt;
	if (m_waterPathSchedule.ShouldRefresh(nowMs,viewChanged || captureChanged,hardwareLogicFrame))
	{
		if (!m_waterPathScene->Update(m_parentScene,TheTerrainRenderObject,this,&view,capture))
			return FALSE;
		m_waterPathSchedule.MarkRefreshed(nowMs,hardwareLogicFrame);
		m_waterPathView = view;
		m_waterPathHasView = TRUE;
	}
    m_waterPathReady = FALSE;
    if (useHardwarePath) {
        m_waterPathReady = WaterPathTracing::PrepareHardwarePath(DX8Wrapper::_Get_D3D_Device(),m_waterPathScene->Triangles(),view,
            m_waterPathScene->Revision(),&m_waterPathScene->Materials(),m_waterPathScene->StaticTriangleCount());
    } else if (hardwareOneBounce)
        m_waterPathReady = WaterPathTracing::PrepareHardware(DX8Wrapper::_Get_D3D_Device(),m_waterPathScene->Triangles(),view,
            m_waterPathScene->Revision(),&m_waterPathScene->Materials());
    if (!m_waterPathReady && WaterScreenReflection::IsPathTraced(m_waterReflectionMode)) {
        // A native failure must not feed its expanded/reordered static packet to the
        // software fallback. Restore the original scoped scene and matching materials.
        if (m_waterPathScene->StaticTriangleCount()) {
            if (!m_waterPathScene->Update(m_parentScene,TheTerrainRenderObject,this,&view)) return FALSE;
            m_waterPathSchedule.MarkRefreshed(nowMs);
        }
        m_waterPathReady = WaterPathTracing::Prepare(DX8Wrapper::_Get_D3D_Device(),m_waterPathScene->Triangles(),view,
            m_waterPathScene->Revision(),&m_waterPathScene->Materials());
    }
	if (paceCapture && m_waterPathReady)
		m_waterPathCadence.MarkCaptured();
	return m_waterPathReady;
}
#endif

//-------------------------------------------------------------------------------------------------
/** Renders the reflected scene into an offscreen texture. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::renderMirror(CameraClass *cam, Real level)
{
#ifdef EXTENDED_STATS
	if (DX8Wrapper::stats.m_disableWater) {
		return;
	}
#endif
	Matrix3D	OldCameraMatrix=cam->Get_Transform();
	Matrix4x4	FullMatrix4(cam->Get_Transform());	//copy 3x4 matrix into a 4x4
	Vector3		WaterNormal(0,0,1);	//normal of plane used for reflection
	Vector4		WaterPlane(WaterNormal.X,WaterNormal.Y,WaterNormal.Z,level);
	Vector3		rRight,rUp,rN,rPos;	//orientation and translation vectors of camera

	Matrix4x4	FullMatrix(FullMatrix4.Transpose());	//swap rows/columns

	//reflect camera right vector
	Real axis_distance=Vector3::Dot_Product((Vector3&)FullMatrix[0],WaterNormal);
	rRight = (Vector3&)FullMatrix[0] - (2.0f*axis_distance*WaterNormal);

	//reflect camera up vector
	axis_distance=Vector3::Dot_Product((Vector3&)FullMatrix[1],WaterNormal);
	rUp = (Vector3&)FullMatrix[1] - (2.0f*axis_distance*WaterNormal);

	//reflect camera n vector
	axis_distance=Vector3::Dot_Product((Vector3&)FullMatrix[2],WaterNormal);
	rN = (Vector3&)FullMatrix[2] - (2.0f*axis_distance*WaterNormal);

	//reflect camera position
	axis_distance=Vector3::Dot_Product((Vector3&)FullMatrix[3],WaterNormal);	//distance cam to origin
	axis_distance -= WaterPlane.W;	// subtract mirror plane distance to get distance camera to plane
	rPos = (Vector3&)FullMatrix[3] - (2.0f*axis_distance*WaterNormal);

	//generate a new camera matrix from reflected vectors
	Matrix3D reflectedTransform(rRight,rUp,rN,rPos);

	DX8Wrapper::Set_Render_Target_With_Z((TextureClass*)m_pReflectionTexture);
#if ZH_VULKAN_WATER && ZH_MODERN_WATER
	if (m_useModernWater)
		PosixWaterMarkTimingMirror(DX8Wrapper::_Get_D3D_Device());
#endif

	// Modern map water supplies its own sky. The sea renderer fills its background.
	WW3D::Begin_Render(m_waterType == WATER_TYPE_0_TRANSLUCENT,true,Vector3(0,0,0),0.0f);

	cam->Set_Transform( reflectedTransform );

	//Force reflected image to be drawn into full texture size - not a viewport inside texture.
	Vector2 vMin,vMax,vOldMax,vOldMin;
 	cam->Get_Viewport(vOldMin,vOldMax);
 	vMax.X=vMax.Y=1.0f;
	vMin.X=vMin.Y=0.0f;
 	cam->Set_Viewport(vMin,vMax);

	// A point on the water plane lands on the same view plane position for both cameras, so the
	// water's screen area is the same slice of the mirror's view plane, stretched over the texture.
	Vector2 planeOldMin, planeOldMax;
	cam->Get_View_Plane(planeOldMin, planeOldMax);
	const Vector2 planeSize = planeOldMax - planeOldMin;
	cam->Set_View_Plane(
		Vector2(planeOldMin.X + planeSize.X * (m_reflectionAreaMin.X + 1.0f) * 0.5f, planeOldMin.Y + planeSize.Y * (m_reflectionAreaMin.Y + 1.0f) * 0.5f),
		Vector2(planeOldMin.X + planeSize.X * (m_reflectionAreaMax.X + 1.0f) * 0.5f, planeOldMin.Y + planeSize.Y * (m_reflectionAreaMax.Y + 1.0f) * 0.5f));

	cam->Apply();	//force an update of all the camera dependent parameters like frustum clip planes

	//flip the winding order of polygons to draw the reflected back sides.
	ShaderClass::Invert_Backface_Culling(true);

	// Render the scene
	if (m_waterType == WATER_TYPE_2_PVSHADER)
	{
		renderSky();
		if (m_tod == TIME_OF_DAY_NIGHT || (m_tod == TIME_OF_DAY_INVALID && m_skyBlendNight > 0.0f))
			renderSkyBody(&reflectedTransform);	// the moon fades in with the handover (its diffuse's alpha)
	}

	// The mirrored camera sits under the water, so everything under the water is in front of it.
	PlaneClass waterSurface(WaterNormal, level);
	cam->Set_Oblique_Near_Plane(&waterSurface);
	cam->Apply();

	m_renderingMirror = TRUE;
	WW3D::Render(m_parentScene,cam);
	m_renderingMirror = FALSE;

	cam->Set_Oblique_Near_Plane(NULL);
	cam->Set_Transform(OldCameraMatrix);	//restore original non-reflected matrix
 	cam->Set_Viewport(vOldMin,vOldMax);
	cam->Set_View_Plane(planeOldMin, planeOldMax);

	cam->Apply();	//force an update of all the camera dependent parameters like frustum clip planes

	ShaderClass::Invert_Backface_Culling(false);

	WW3D::End_Render(false);

	// Change the rendertarget back to the main backbuffer
	DX8Wrapper::Set_Render_Target((IDirect3DSurface9 *)NULL);
}

#if ZH_MODERN_WATER
static int waterPatchSplit(const Vector3 points[4])
{
	WaterProjectedMesh::Point polygon[4];
	for (int i=0;i<4;++i) {
		if (points[i].Z!=points[0].Z) return -1;
		polygon[i]={points[i].X,points[i].Y};
	}
	return WaterProjectedMesh::ConcaveCorner(polygon);
}
#endif

//-------------------------------------------------------------------------------------------------
/** Renders (draws) the water.
	*	Algorithm:
	*	Draw reflected scene.
	*	Draw reflected sky layer(s) and bodies.
	*	Clear Zbuffer
	*	Fill Zbuffer by drawing water surface (allows proper sorting into regular scene).
	*	Draw non-reflected scene (done in regular app render loop).
	*
	*	This algorithm doesn't apply to translucent water, which is rendered into a
	*   texture and rendered at end of scene. */
//-------------------------------------------------------------------------------------------------
DECLARE_PERF_TIMER(Water)
void WaterRenderObjClass::Render(RenderInfoClass & rinfo)
{
	USE_PERF_TIMER(Water)
	if (TheTerrainRenderObject && !TheTerrainRenderObject->getMap())
		return;	//no map has been loaded yet.

	syncGridTransform();	// the grid's place in the world, which every water surface below is drawn at

	if (((RTS3DScene *)rinfo.Camera.Get_User_Data())->getCustomPassMode() == SCENE_PASS_ALPHA_MASK ||
		((SceneClass *)rinfo.Camera.Get_User_Data())->Get_Extra_Pass_Polygon_Mode() == SceneClass::EXTRA_PASS_CLEAR_LINE)
		return;	//water is not drawn in wireframe or custom scene passes

#ifdef EXTENDED_STATS
	if (DX8Wrapper::stats.m_disableWater) {
		return;
	}
#endif
	if (ShaderClass::Is_Backface_Culling_Inverted())
		return;	//the water object will not reflect in itself, so don't do anything if rendering a mirror.

	//this water type needs to rendered after the rest of scene, so buffer it up for later

	// If static sort lists are enabled and this mesh has a sort level, put it on the list instead
	// of rendering it.
	unsigned int sort_level = (unsigned int)Get_Sort_Level();

	if (WW3D::Are_Static_Sort_Lists_Enabled() && sort_level != SORT_LEVEL_NONE) 
	{	
		WW3D::Add_To_Static_Sort_List(this, sort_level);
		return;
	}

#if ZH_MODERN_WATER
	m_modernMotionProfileEnabled = m_useModernWater && modernWaterMotionProfileFrameEnabled();
	m_modernMotionProfileActive = m_modernMotionProfileEnabled;
	m_modernMotionFoamCpu = m_modernMotionAdvanceCpu = 0;
	m_modernMotionFoamCalls = m_modernMotionAdvanceCalls = 0;
	const double motionRenderStart = m_modernMotionProfileEnabled ? modernWaterProfileMilliseconds() : 0;
	ModernWaterProfile motionLegacyStart;
	if (m_modernMotionProfileEnabled) {
		static uint64_t serial = 0;
		m_modernMotionProfileSerial = ++serial;
		motionLegacyStart = m_modernProfile;
		m_modernMotionGeometry = ModernWaterMotionGeometryProfile();
#if ZH_VULKAN_WATER
		m_modernMotionTopology = WaterProjectedMeshCache::Profile();
		m_modernMotionTopology.clock = modernWaterProfileMilliseconds;
		m_modernMotionPrepared = WaterPreparedMeshCache::Profile();
		m_modernMotionPrepared.clock = modernWaterProfileMilliseconds;
#endif
	}
#endif
#if !defined(ZH_RENDERER_SDL_GPU)
    if (waterFoam()) Direct3D11_Take_Scene_Depth();
#else
    // waterFoam's native admission takes its independent opaque-scene copy.
    (void)waterFoam();
#endif

#if ZH_VULKAN_WATER
	SunShadow::ReceiverExclusion sunReceivers(DX8Wrapper::_Get_D3D_Device(),
		!((m_useModernWater && m_waterType==WATER_TYPE_0_TRANSLUCENT) || waterFoam()));
#endif
#if ZH_MODERN_WATER
	// A modern water patch proves surface coverage, not replacement surf coverage.
	// Keep the map's animated breakers: the optical coast mask only marks where
	// procedural foam can start, and suppressing the whole patch erases beach surf.
	// Retain scope cleanup for coastal resources without admitting overlay replacement.
	WaterShoreOverlay::Scope shoreScope(DX8Wrapper::_Get_D3D_Device(), false);
	m_modernProfileEnabled=m_useModernWater && std::getenv("ZH_WATER_PROFILE")!=NULL;
	m_modernFoamDrawFrame=~0u;m_modernFoamOwners.clear();m_modernFoamDrawLevels.clear();
	const double profileRenderStart=m_modernProfileEnabled?modernWaterProfileMilliseconds():0;
	unsigned oldModernCoordIndex=0,oldModernTransformFlags=0;
	unsigned oldModernBaseCoordIndex=0,oldModernBaseTransformFlags=0;
	Bool oldModernStagesKnown=FALSE;
	IDirect3DBaseTexture9 *oldModernBed=NULL,*oldModernOptical=NULL,*oldModernFoam=NULL;
#if ZH_VULKAN_WATER
	IDirect3DBaseTexture9 *oldModernHeading = NULL;
#endif
	if (m_useModernWater) {
		// The wrapper's own record: under Direct3D 11 the Direct3D 9 device is behind it (Defer_D3D9_State).
		// Stage 14 is past the wrapper's stages and is set on the device at once.
		oldModernStagesKnown=DX8Wrapper::Get_DX8_Texture_Stage_State(0,D3DTSS_TEXCOORDINDEX,oldModernBaseCoordIndex)
			& DX8Wrapper::Get_DX8_Texture_Stage_State(0,D3DTSS_TEXTURETRANSFORMFLAGS,oldModernBaseTransformFlags)
			& DX8Wrapper::Get_DX8_Texture_Stage_State(1,D3DTSS_TEXCOORDINDEX,oldModernCoordIndex)
			& DX8Wrapper::Get_DX8_Texture_Stage_State(1,D3DTSS_TEXTURETRANSFORMFLAGS,oldModernTransformFlags);
		oldModernBed=DX8Wrapper::Get_DX8_Texture(7);
		if (oldModernBed) oldModernBed->AddRef();
		oldModernOptical=DX8Wrapper::Get_DX8_Texture(4);
		if (oldModernOptical) oldModernOptical->AddRef();
		DX8Wrapper::_Get_D3D_Device()->GetTexture(14,&oldModernFoam);
#if ZH_VULKAN_WATER
		DX8Wrapper::_Get_D3D_Device()->GetTexture(11, &oldModernHeading);
#endif
		updateModernWaterTextures();
		refreshModernWaterOpticalPolygons();
		m_modernRenderCamera=&rinfo.Camera;
		m_modernCamera=rinfo.Camera.Get_Position();
		Int modernPatches=0,modernFlatPatches=0,visibleFlatPatches=0;
		Real highestModernWater=m_level,lowestModernWater=m_level;
		Bool hasModernWater=FALSE;
        // Horizon strips draw after authored water; their count must not lower
        // the authored mesh's LOD, projected resolution, or sample-cache policy.
		for (size_t p=0;p<authoredWaterPolygonCount();++p) {
            const WaterPolygonForDraw &polygon=m_waterPolygonsForDraw[p];
			const WaterPolygonForDraw *trigger=&polygon;
			if (!trigger->isWaterArea() || trigger->getNumPoints()<3) continue;
			modernPatches+=trigger->isRiver() ? max(0,trigger->getNumPoints()/2-1) :
				((trigger->getNumPoints()-1)/2);
			if (!trigger->isRiver()) {
				modernFlatPatches+=(trigger->getNumPoints()-1)/2;
				// This count only controls sample reuse, never topology or density. Conservatively
				// include every visible planar flat patch that could use the projected path.
				for (Int k=1;k<trigger->getNumPoints()-1;k+=2) {
					const Int corner[4]={k+2<trigger->getNumPoints()?k+2:k+1,k+1,k,0};
					Vector3 minimum,maximum,patchPoints[4];float levels[4];
					for (Int n=0;n<4;++n) {
						const ICoord3D &p=*trigger->getPoint(corner[n]);levels[n]=float(p.z);
						patchPoints[n]=Vector3(float(p.x),float(p.y),float(p.z));
						if (n==0) minimum=maximum=Vector3(float(p.x),float(p.y),float(p.z));
						else { minimum.X=min(minimum.X,float(p.x));minimum.Y=min(minimum.Y,float(p.y));minimum.Z=min(minimum.Z,float(p.z));
							maximum.X=max(maximum.X,float(p.x));maximum.Y=max(maximum.Y,float(p.y));maximum.Z=max(maximum.Z,float(p.z)); }
					}
					const Int pieces=waterPatchSplit(patchPoints)>=0 ? 2 : 1;
					modernPatches+=pieces-1;
					modernFlatPatches+=pieces-1;
					Real patchDisplacement=WaterSurfaceModel::MaxDisplacement;
#if ZH_VULKAN_WATER
					const auto &rotorSurface=AircraftEffects_waterSurface();
					if (modernWaterRotorTouchesQuad(rotorSurface,patchPoints) || impactTouchesQuad(patchPoints))
						patchDisplacement+=AircraftWaterSurface::MaxDisplacement;
#endif
					minimum.Z-=patchDisplacement;maximum.Z+=patchDisplacement;
					minimum.X-=WaterFftGeometry::MaxHorizontalDisplacement;minimum.Y-=WaterFftGeometry::MaxHorizontalDisplacement;
					maximum.X+=WaterFftGeometry::MaxHorizontalDisplacement;maximum.Y+=WaterFftGeometry::MaxHorizontalDisplacement;
					if (WaterProjectedMesh::HasSingleLevel(levels) && fabsf(m_modernCamera.Z-levels[0])>patchDisplacement*2 &&
						!rinfo.Camera.Cull_Box(AABoxClass((minimum+maximum)*0.5f,(maximum-minimum)*0.5f))) visibleFlatPatches+=pieces;
				}
			}
			for (Int point=0;point<trigger->getNumPoints();++point) {
				const Real elevation=trigger->getPoint(point)->z;
				if (!hasModernWater || elevation>highestModernWater) highestModernWater=elevation;
				if (!hasModernWater || elevation<lowestModernWater) lowestModernWater=elevation;
				hasModernWater=TRUE;
			}
		}
		// One map-wide subdivision count keeps all common edges welded. The authored polygon count
		// itself is irreducible; added tessellation stays within the shared model's vertex budget.
		for (size_t i=0;i<m_modernOpticalPolygons.size();++i) if (!m_modernOpticalPolygons[i].points.empty())
			modernWaterOpticalTexture(m_modernOpticalPolygons[i].points[0].z);
		updateModernWaterShore(); // same time is a no-op; also initializes before a first draw without a client update
#if ZH_VULKAN_WATER
		if (m_reservoirWork && m_modernClean && TheGlobalData && TheGlobalData->m_loadScreenRender &&
			!LogicThread::isInsideWindow() && W3DDisplay::isRenderPreloadingEnabled())
			m_reservoirWork->preloadHeading(m_modernHeightSide);
#endif
		// Rivers retain their old camera-height detail. Ocean interiors use a visible projected
		// lattice and constrain boundary samples to these same morphed edge polylines.
		const Int baseCells=WaterSurfaceModel::CellsForPatches(modernPatches);
		const WaterSurfaceModel::MeshLOD modernLOD=WaterSurfaceModel::LODForCameraHeight(
			baseCells,m_modernCamera.Z-highestModernWater);
		m_modernMeshCells=modernLOD.cells;
		m_modernMeshMorph=modernLOD.morph;
		const size_t baseVertices=size_t(baseCells+1)*(baseCells+1);
		const size_t retainedVertices=size_t(max(0,modernPatches-modernFlatPatches))*baseVertices;
		const size_t available=retainedVertices<WaterSurfaceModel::VertexBudget?WaterSurfaceModel::VertexBudget-retainedVertices:0;
		Int targetWidth,targetHeight,targetBits;bool targetWindowed;
		WW3D::Get_Render_Target_Resolution(targetWidth,targetHeight,targetBits,targetWindowed);
		WaterProjectedMesh::Resolution projected=WaterProjectedMesh::ChooseResolution(targetWidth,targetHeight,modernFlatPatches,available,4u*(baseCells+1));
#if ZH_VULKAN_WATER
		if (m_modernClean && hasModernWater && visibleFlatPatches) {
			Vector2 low,high;
			rinfo.Camera.Get_View_Plane(low,high);
			projected=WaterProjectedMesh::LimitCloseView(projected,m_modernCamera.Z-lowestModernWater,
				rinfo.Camera.Get_Transform().Get_Z_Vector().Z,high.X-low.X,high.Y-low.Y);
		}
#endif
		m_modernProjectedColumns=projected.columns;m_modernProjectedRows=projected.rows;
		m_modernProjectedWidth=targetWidth;m_modernProjectedHeight=targetHeight;
		m_modernProjectedBudget=min(size_t(60000),available/size_t(max(1,modernFlatPatches)));
#if ZH_VULKAN_WATER
		const auto &quality = WaterPerformanceSettings::Applied();
		WaterRenderCaches::Settings settings;
		settings.reflectionMode = m_waterReflectionMode;
		settings.refraction = quality.refraction;
		settings.reflectionDetail = quality.reflectionDetail;
		settings.requestedFftResolution = quality.requestedFftResolution;
		settings.activeFftResolution = quality.activeFftResolution;
		settings.sceneReflections = quality.sceneReflections;
		settings.width = targetWidth;
		settings.height = targetHeight;
		if (m_modernCacheSettingsValid && !(settings == m_modernCacheSettings)) {
			m_modernTopologyCache.Clear();
    m_modernRotorSubdivision.Clear();
    m_modernRotorCollection.Clear();
			m_modernPreparedMeshCache.Clear();
    m_modernStaticPreparation.Clear();
			m_modernTerrainProofCache.Clear();
			m_modernStaticSamples.Clear();
		}
		m_modernCacheSettings = settings;
		m_modernCacheSettingsValid = TRUE;
#endif
		// Reuse hash allocations across renders, but accept values only from this render.
		// Moving hulls, wave time, terrain and camera inputs are always evaluated afresh.
		m_modernProjectedSamples.BeginRender();
#if ZH_VULKAN_WATER
		m_modernStaticSamples.BeginRender();
#endif
		m_modernObstacleIndex.Clear();
		m_modernProjectedVertices=m_modernProjectedTriangles=m_modernProjectedFallbacks=m_modernRetainedVertices=m_modernProjectedEvaluations=0;
		m_modernProjectedCacheEnabled=visibleFlatPatches>1;
		m_modernBowVertices=m_modernBowTriangles=m_modernBowRegions=m_modernBowDenied=m_modernBowRejected=0;
		m_modernRotorVertices=m_modernRotorTriangles=m_modernRotorRegions=m_modernRotorProbes=0;
		m_modernBowAdmissions.Begin(m_modernWaveTime);
		double profilePhaseStart=0;
		if (m_modernProfileEnabled) {
			profilePhaseStart=modernWaterProfileMilliseconds();
			m_modernProfile.setup+=profilePhaseStart-profileRenderStart;
		}
		updateModernWaterHulls();
		if (m_modernProfileEnabled) {
			const double now=modernWaterProfileMilliseconds();m_modernProfile.hulls+=now-profilePhaseStart;profilePhaseStart=now;
		}
		for (size_t i=0;i<m_modernObstacles.size();++i)
			m_modernObstacles[i].hasHull=modernHasHull(m_modernObstacleObjectIDs[i]);
		if (m_modernProfileEnabled) m_modernProfile.obstacles+=modernWaterProfileMilliseconds()-profilePhaseStart;
	}
#endif

	switch(m_waterType)
	{
		case WATER_TYPE_0_TRANSLUCENT:
		case WATER_TYPE_3_GRIDMESH:
			//Draw the water surface as a bunch of alpha blended tiles covering areas where water is visible
			renderWater();
			if (!m_drawingRiver || m_drawnPushed) {
				renderWaterMesh();	//Draw water surface as 3D deforming mesh if it's enabled on this map.
			}
			break;

		case WATER_TYPE_2_PVSHADER:
			//Pixel/Vertex Shader based water which uses an off-screen rendered reflection texture
			drawSea(rinfo);	//draw water surface
			break;

		case WATER_TYPE_1_FB_REFLECTION:
			{
				//Normal frame buffer reflection water type. Non translucent.  Legacy code we're not using anymore.
				Matrix3D	OldCameraMatrix=rinfo.Camera.Get_Transform();
				Matrix4x4	FullMatrix4(rinfo.Camera.Get_Transform());	//copy 3x4 matrix into a 4x4
				Vector3		WaterNormal(0,0,1);	//normal of plane used for reflection
				Vector4		WaterPlane(WaterNormal.X,WaterNormal.Y,WaterNormal.Z,m_level);	//assume distance to origin 0
				Vector3		rRight,rUp,rN,rPos;	//orientation and translation vectors of camera

				Matrix4x4	FullMatrix(FullMatrix4.Transpose());	//swap rows/columns

				//reflect camera right vector
				Real axis_distance=Vector3::Dot_Product((Vector3&)FullMatrix[0],WaterNormal);
				rRight = (Vector3&)FullMatrix[0] - (2.0f*axis_distance*WaterNormal);

				//reflect camera up vector
				axis_distance=Vector3::Dot_Product((Vector3&)FullMatrix[1],WaterNormal);
				rUp = (Vector3&)FullMatrix[1] - (2.0f*axis_distance*WaterNormal);

				//reflect camera n vector
				axis_distance=Vector3::Dot_Product((Vector3&)FullMatrix[2],WaterNormal);
				rN = (Vector3&)FullMatrix[2] - (2.0f*axis_distance*WaterNormal);

				//reflect camera position
				axis_distance=Vector3::Dot_Product((Vector3&)FullMatrix[3],WaterNormal);	//distance cam to origin
				axis_distance -= WaterPlane.W;	// subtract mirror plane distance to get distance camera to plane
				rPos = (Vector3&)FullMatrix[3] - (2.0f*axis_distance*WaterNormal);

				//generate a new camera matrix from reflected vectors
				Matrix3D reflectedTransform(rRight,rUp,rN,rPos);

				//flip the winding order of polygons to draw the reflected back sides.
				ShaderClass::Invert_Backface_Culling(true);

			#ifdef CLIP_GEOMETRY_TO_PLANE
			  // Set a clip plane, so that only objects above the water are reflected
				WaterPlane.W *= -1.0f;	//flip sign of plane distance for D3D use.

			//	DX8Wrapper::Set_DX8_Clip_Plane( 0, &WaterPlane.X );
			//	DX8Wrapper::Set_DX8_Render_State(D3DRS_CLIPPLANEENABLE, D3DCLIPPLANE0 );	//turn on first clip plane

				// Alternate Clipping Method using alpha testing hack!
				/**************************************************************************************/

				D3DXMATRIX inv;
				D3DXMATRIX clipMatrix;
				Real det;
				Matrix4x4 curView;

				//get current view matrix
				DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

				//get inverse of view matrix(= view to world matrix)
				D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

				//create clipping matrix by inserting our plane equation into the 1st column
				D3DXMatrixIdentity(&clipMatrix);
				clipMatrix(0,0)=WaterNormal.X;
				clipMatrix(1,0)=WaterNormal.Y;
				clipMatrix(2,0)=WaterNormal.Z;
				clipMatrix(3,0)=WaterPlane.W+0.5f;
				inv *=clipMatrix;

				// Change texture wrapping mode to 'clamp' for texture stage 1
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

				// Use CameraSpace vertices as input to matrix and use texture wrap mode from stage 1
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION|1);
				// Two output coordinates are used.
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);	

				// Set texture generation matrix for stage 1
				DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE1, *((Matrix4*)&inv));

				// Disable bilinear filtering
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DSAMP_MINFILTER, D3DTEXF_POINT);
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DSAMP_MAGFILTER, D3DTEXF_POINT);

				// Pass stage 0 texture data untouched(by modulating with white)
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );	//stage 1 texture
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );	//previous stage texture
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_MODULATE );	//module with white => does nothing

				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG1, D3DTA_TEXTURE );	//stage 1 texture
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG2, D3DTA_CURRENT );	//previous stage texture
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_MODULATE );	//modulate with clipping texture

				DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAREF,0x00);
				DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAFUNC,D3DCMP_NOTEQUAL);	//pass pixels who's alpha is not zero
				DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, true);	//test pixels if transparent(clipped) before rendering.

				// Set clipping texture
				m_alphaClippingTexture->Set_U_Addr_Mode(TextureClass::TEXTURE_ADDRESS_CLAMP);
				m_alphaClippingTexture->Set_V_Addr_Mode(TextureClass::TEXTURE_ADDRESS_CLAMP);
				m_alphaClippingTexture->Set_Min_Filter(TextureClass::FILTER_TYPE_NONE);
				m_alphaClippingTexture->Set_Mag_Filter(TextureClass::FILTER_TYPE_NONE);
				m_alphaClippingTexture->Set_Mip_Mapping(TextureClass::FILTER_TYPE_NONE);

				DX8Wrapper::Set_Texture(0,m_alphaClippingTexture);

				//TODO: Will have to make sure that the shader system is not resetting my stage 1 setup
				//while rendering the scene

				/*************************************************************************************/
			#endif

			#ifdef CLIP_GEOMETRY_TO_PLANE
				//restore default culling mode
			//	DX8Wrapper::Set_DX8_Render_State(D3DRS_CLIPPLANEENABLE, 0 );	//turn off first clip plane

				//disable texture coordinate generation
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
				DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, false);	//disable alpha testing
			#endif

				ShaderClass::Invert_Backface_Culling(false);	//return culling back to normal

				ShaderClass::Invalidate();	//reset shading system so it forces full state set.

				renderWater();
			}	//WATER_TYPE_1

		default:
			break;
	}//switch
#if ZH_MODERN_WATER
	if (m_useModernWater) {
		if (oldModernStagesKnown) {
			DX8Wrapper::Set_DX8_Texture_Stage_State(0,D3DTSS_TEXCOORDINDEX,oldModernBaseCoordIndex);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0,D3DTSS_TEXTURETRANSFORMFLAGS,oldModernBaseTransformFlags);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1,D3DTSS_TEXCOORDINDEX,oldModernCoordIndex);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1,D3DTSS_TEXTURETRANSFORMFLAGS,oldModernTransformFlags);
		}
		DX8Wrapper::Set_DX8_Texture(7,oldModernBed);
		if (oldModernBed) oldModernBed->Release();
		DX8Wrapper::Set_DX8_Texture(4,oldModernOptical);
		if (oldModernOptical) oldModernOptical->Release();
		DX8Wrapper::Set_DX8_Texture(14,oldModernFoam);
		if(oldModernFoam) oldModernFoam->Release();
#if ZH_VULKAN_WATER
		DX8Wrapper::Set_DX8_Texture(11, oldModernHeading);
		if (oldModernHeading)
			oldModernHeading->Release();
#endif
		m_modernBowAdmissions.End();
		if (std::getenv("ZH_WATER_MESH_STATS")) {
			static UnsignedInt reports=0;
			if ((reports++%120)==0) fprintf(stderr,"[water-mesh] lattice=%dx%d projected_vertices=%zu evaluated_samples=%zu triangles=%zu retained_vertices=%zu fallbacks=%zu bow_vertices=%zu bow_triangles=%zu bow_regions=%zu bow_denied=%zu bow_rejected=%zu\n",
				m_modernProjectedColumns,m_modernProjectedRows,m_modernProjectedVertices,m_modernProjectedEvaluations,
				m_modernProjectedTriangles,m_modernRetainedVertices,m_modernProjectedFallbacks,
				m_modernBowVertices,m_modernBowTriangles,m_modernBowRegions,m_modernBowDenied,m_modernBowRejected);
		}
		m_modernRenderCamera=NULL;
	}
#endif

	// the land past the map into the rim's colour, over any sea drawn on it
	if (TheTerrainRenderObject)
		TheTerrainRenderObject->drawSkirtFade();

	#if ZH_VULKAN_WATER
	SunShadow::ReceiverExclusion waterEffects(DX8Wrapper::_Get_D3D_Device());
	#endif
	// A mod whose art has no new_skybox model still turns the sky box on (DrawSkyBox, or a map
	// script), and the draw called through a null model at match start (crash report 4123).
	if (TheGlobalData && TheGlobalData->m_drawSkyBox && m_skyBox)
	{	//center skybox around camera
		Vector3 pos=rinfo.Camera.Get_Position();
		pos.Z = TheGlobalData->m_skyBoxPositionZ;
		m_skyBox->Set_Position(pos);
		m_skyBox->Render(rinfo);
	}

	//Clean up after any pixel shaders.
	//Force render state apply so that the "NULL" texture gets applied to D3D, thus releasing shroud reference count.
	DX8Wrapper::Apply_Render_State_Changes();
	DX8Wrapper::Invalidate_Cached_Render_States();

	if (m_waterTrackSystem)
		m_waterTrackSystem->flush(rinfo);
#if ZH_VULKAN_WATER
	ModernWaterProfile motionLegacyEnd;
	if (m_modernMotionProfileEnabled)
		motionLegacyEnd = m_modernProfile;
	if (m_modernProfileEnabled) {
		m_modernProfile.render+=modernWaterProfileMilliseconds()-profileRenderStart;
		m_modernProfile.vertices+=m_modernProjectedVertices+m_modernRetainedVertices;
		m_modernProfile.triangles+=m_modernProjectedTriangles;
		if (++m_modernProfile.frames>=120) {
			const double frames=double(m_modernProfile.frames);
			fprintf(stderr,"[water-profile] frames=%zu render_ms=%.4f setup_ms=%.4f hulls_ms=%.4f obstacles_ms=%.4f projected_mesh_ms=%.4f vertex_fill_ms=%.4f submit_ms=%.4f vertices=%.1f projected_triangles=%.1f patches=%.1f\n",
				m_modernProfile.frames,m_modernProfile.render/frames,m_modernProfile.setup/frames,
				m_modernProfile.hulls/frames,m_modernProfile.obstacles/frames,m_modernProfile.mesh/frames,
				m_modernProfile.fill/frames,m_modernProfile.submit/frames,m_modernProfile.vertices/frames,
				m_modernProfile.triangles/frames,m_modernProfile.patches/frames);
			const double scale=m_modernProfile.samples?double(m_modernProfile.attempts)/(m_modernProfile.samples*frames):0;
			fprintf(stderr,"[water-profile-sampled] samples=%zu field_ms=%.4f damping_ms=%.4f wave_ms=%.4f cache_ms=%.4f patch_obstacles=%.1f misses=%.1f hits=%.1f wave_points=%.1f\n",
				m_modernProfile.samples,m_modernProfile.fieldSample*scale,m_modernProfile.dampingSample*scale,
				m_modernProfile.waveSample*scale,m_modernProfile.cacheSample*scale,
				m_modernProfile.patches?double(m_modernProfile.patchObstacles)/m_modernProfile.patches:0,
				m_modernProfile.misses/frames,m_modernProfile.hits/frames,m_modernProfile.wavePoints/frames);
			fprintf(stderr,"[water-cache] topology_hits=%zu topology_misses=%zu static_hits=%zu static_misses=%zu cached_vertices=%zu cached_samples=%zu prepared_hits=%zu prepared_misses=%zu prepared_bytes=%zu\n",
				m_modernProfile.topologyHits,m_modernProfile.topologyMisses,
				m_modernProfile.staticHits,m_modernProfile.staticMisses,m_modernTopologyCache.CachedVertices(),m_modernStaticSamples.Size(),
				m_modernProfile.preparedHits,m_modernProfile.preparedMisses,m_modernPreparedMeshCache.CachedBytes());
			fprintf(stderr,"[water-cpu-fft] prepare_ms=%.4f prepared_patches=%.1f heights_elided=%.1f\n",
				m_modernProfile.fftPrepare/frames,
				m_modernProfile.fftPreparedPatches/frames,m_modernProfile.cpuHeightsElided/frames);
			m_modernProfile=ModernWaterProfile();
		}
	}
#endif

#if ZH_MODERN_WATER
	if (m_modernMotionProfileEnabled) {
#if ZH_VULKAN_WATER
		const auto &g = m_modernMotionGeometry;
		const auto &t = m_modernMotionTopology;
		const auto &p = m_modernMotionPrepared;
		// Cache compute includes cull/clip/compact below; those three are child timings.
		const double accounted = t.lookupMs + t.hitCopyMs + t.buildMs + t.storeMs + g.refine
			+ p.lookupMs + p.hitCopyMs + p.validationMs + p.storeCopyMs + p.storeMs + p.computeMs;
		fprintf(stderr, "water-motion-profile: {\"version\":1,\"kind\":\"geometry\",\"render\":%llu,\"picture\":%u,\"logic\":%u,\"water_time\":%.9g,"
			"\"mesh_ms\":%.6f,\"fill_ms\":%.6f,\"submit_ms\":%.6f,\"topology_lookup_ms\":%.6f,\"topology_hit_copy_ms\":%.6f,\"topology_build_ms\":%.6f,\"topology_store_ms\":%.6f,\"hull_refine_ms\":%.6f,"
			"\"prepared_lookup_ms\":%.6f,\"prepared_hit_copy_ms\":%.6f,\"prepared_validation_ms\":%.6f,\"prepared_store_copy_ms\":%.6f,\"prepared_store_ms\":%.6f,\"prepared_compute_ms\":%.6f,\"terrain_cull_ms\":%.6f,\"shore_clip_ms\":%.6f,\"compact_ms\":%.6f,\"other_mesh_glue_ms\":%.6f,"
			"\"patches\":%zu,\"topology_hits\":%zu,\"topology_misses\":%zu,\"topology_probes\":%zu,\"prepared_hits\":%zu,\"prepared_misses\":%zu,\"prepared_probes\":%zu,\"topology_hit_copy_bytes\":%zu,\"topology_store_copy_bytes\":%zu,\"prepared_hit_copy_bytes\":%zu,\"prepared_store_copy_bytes\":%zu,"
			"\"prepared_direct\":%zu,\"collection_hits\":%zu,\"collection_misses\":%zu,\"refine_plan_hits\":%zu,\"refine_plan_misses\":%zu,\"static_cull_hits\":%zu,\"static_cull_computed\":%zu,\"static_vertex_hits\":%zu,\"static_vertex_computed\":%zu,\"static_edge_hits\":%zu,\"static_edge_computed\":%zu,\"base_vertices\":%zu,\"base_triangles\":%zu,\"refined_vertices\":%zu,\"refined_triangles\":%zu,\"prepared_vertices\":%zu,\"prepared_triangles\":%zu,"
			"\"terrain_proof_bytes\":%zu,\"terrain_proof_entries\":%zu,\"terrain_proof_builds\":%zu,\"terrain_proof_query_hits\":%zu,"
			"\"legacy_profile_enabled\":%u,\"legacy_mesh_delta_ms\":%.6f,\"legacy_fill_delta_ms\":%.6f,\"legacy_submit_delta_ms\":%.6f,\"legacy_topology_hits\":%zu,\"legacy_topology_misses\":%zu,\"legacy_prepared_hits\":%zu,\"legacy_prepared_misses\":%zu}\n",
			(unsigned long long) m_modernMotionProfileSerial, unsigned(WW3D::Get_Frame_Count()),
			unsigned(TheGameLogic ? TheGameLogic->getFrame() : 0), double(m_modernWaveTime),
			g.mesh, g.fill, g.submit, t.lookupMs, t.hitCopyMs, t.buildMs, t.storeMs, g.refine, p.lookupMs,
			p.hitCopyMs, p.validationMs, p.storeCopyMs, p.storeMs, p.computeMs, g.cull, g.shoreClip, g.compact,
			g.mesh - accounted,
			g.patches, t.hits, t.misses, t.probes, p.hits, p.misses, p.probes, t.hitCopyBytes, t.storeCopyBytes,
			p.hitCopyBytes, p.storeCopyBytes,
			p.direct,g.collectionHits,g.collectionMisses,g.refinePlanHits,g.refinePlanMisses,g.cullCache.hits,g.cullCache.computed,g.shoreCache.vertexHits,g.shoreCache.vertexComputed,g.shoreCache.edgeHits,g.shoreCache.edgeComputed,g.baseVertices, g.baseTriangles, g.refinedVertices, g.refinedTriangles, g.preparedVertices,
			g.preparedTriangles,
			m_modernTerrainProofCache.CachedBytes(), m_modernTerrainProofCache.EntryCount(),
			m_modernTerrainProofCache.BuildCount(), m_modernTerrainProofCache.QueryHits(),
			unsigned(m_modernProfileEnabled),
			motionLegacyEnd.mesh - motionLegacyStart.mesh, motionLegacyEnd.fill - motionLegacyStart.fill,
			motionLegacyEnd.submit - motionLegacyStart.submit,
			motionLegacyEnd.topologyHits - motionLegacyStart.topologyHits,
			motionLegacyEnd.topologyMisses - motionLegacyStart.topologyMisses,
			motionLegacyEnd.preparedHits - motionLegacyStart.preparedHits,
			motionLegacyEnd.preparedMisses - motionLegacyStart.preparedMisses);
#endif
		const Vector3 camera = rinfo.Camera.Get_Position();
		fprintf(stderr, "water-motion-profile: {\"version\":1,\"kind\":\"render\",\"render\":%llu,\"picture\":%u,\"logic\":%u,\"water_time\":%.9g,\"start_ms\":%.6f,\"cpu_ms\":%.6f,\"foam_cpu_ms\":%.6f,\"foam_calls\":%zu,\"advance_ms\":%.6f,\"advance_calls\":%zu,\"camera\":[%.9g,%.9g,%.9g],\"projected_vertices\":%zu,\"retained_vertices\":%zu,\"fallbacks\":%zu}\n",
			(unsigned long long) m_modernMotionProfileSerial, unsigned(WW3D::Get_Frame_Count()),
			unsigned(TheGameLogic ? TheGameLogic->getFrame() : 0), double(m_modernWaveTime), motionRenderStart,
			modernWaterProfileMilliseconds() - motionRenderStart, m_modernMotionFoamCpu, m_modernMotionFoamCalls,
			m_modernMotionAdvanceCpu, m_modernMotionAdvanceCalls,
			double(camera.X), double(camera.Y), double(camera.Z), m_modernProjectedVertices,
			m_modernRetainedVertices, m_modernProjectedFallbacks);
	}
	m_modernMotionProfileActive = FALSE;
#endif

	//	renderWaterMesh();
//	renderWaterWave();
}

//-------------------------------------------------------------------------------------------------
/** Clips the water plane to the current camera frustum and returns a bounding
	* box enclosing the clipped plane.  Returns false if water plane is not visible. */
//-------------------------------------------------------------------------------------------------
Bool WaterRenderObjClass::getClippedWaterPlane(CameraClass *cam, AABoxClass *box)
{
	const FrustumClass & frustum = cam->Get_Frustum();

	ClipPolyClass	ClippedPoly0;
	ClipPolyClass	ClippedPoly1;

	///@todo: generate proper sized polygon
	ClippedPoly0.Reset();
	ClippedPoly0.Add_Vertex(Vector3(0,0,m_level));
	ClippedPoly0.Add_Vertex(Vector3(0,m_dy,m_level));
	ClippedPoly0.Add_Vertex(Vector3(m_dx,m_dy,m_level));
	ClippedPoly0.Add_Vertex(Vector3(m_dx,0,m_level));

	//clip against all 6 frustum planes
	ClippedPoly0.Clip(frustum.Planes[0],ClippedPoly1);
	ClippedPoly1.Clip(frustum.Planes[1],ClippedPoly0);
	ClippedPoly0.Clip(frustum.Planes[2],ClippedPoly1);
	ClippedPoly1.Clip(frustum.Planes[3],ClippedPoly0);
	ClippedPoly0.Clip(frustum.Planes[4],ClippedPoly1);
	ClippedPoly1.Clip(frustum.Planes[5],ClippedPoly0);

	Int final_vcount = ClippedPoly0.Verts.Count();

	//make sure the polygon is visible
	if (final_vcount >= 3)
	{	
		//find axis aligned bounding box around visible polygon
		if (box)
  			box->Init(&(ClippedPoly0.Verts[0]),final_vcount);
		return TRUE;
	}

	return FALSE;	//water plane is not visible
}

//-------------------------------------------------------------------------------------------------
/** Draws the water surface using a custom D3D vertex/pixel shader and a
	* reflection texture.  Only tested to work on GeForce3. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::drawSea(RenderInfoClass & rinfo)
{
	AABoxClass	seaBox;

	if (!getClippedWaterPlane(&rinfo.Camera,&seaBox))
		return;	//the sea is not visible

	D3DXMATRIX matProj, matView, matWW3D;

	//create a transform which will flip the y and z coordinates to fit our system
	memset(&matWW3D,0,sizeof(D3DMATRIX));
	matWW3D._11=1.0f;
	matWW3D._32=1.0f;
	matWW3D._23=1.0f;
	matWW3D._44=1.0f;

	Matrix3D tm(Transform);

	DX8Wrapper::Set_Transform(D3DTS_WORLD,tm);	//position the water surface
	DX8Wrapper::Set_Texture(0,NULL);	//we'll be setting our own textures, so reset W3D
	DX8Wrapper::Set_Texture(1,NULL);	//we'll be setting our own textures, so reset W3D

	DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

	Vector3 camTran;

	rinfo.Camera.Get_Transform().Get_Translation(&camTran);

	DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, *(Matrix4x4*)&matView);
	DX8Wrapper::_Get_DX8_Transform(D3DTS_PROJECTION, *(Matrix4x4*)&matProj);

	//default setup from Kenny's demo
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP,   D3DTOP_MODULATE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, 0 );

	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_MODULATE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, 1 );

	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|2);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|3);

//	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR );
//	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR );
//	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DSAMP_MIPFILTER, D3DTEXF_POINT );

//	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DSAMP_MINFILTER, D3DTEXF_POINT );
//	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DSAMP_MAGFILTER, D3DTEXF_POINT );
//	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DSAMP_MIPFILTER, D3DTEXF_NONE );
	//end of default setup

	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Render_State( D3DRS_WRAP0, D3DWRAP_U | D3DWRAP_V);

	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

	DX8Wrapper::Set_DX8_Texture( 0, m_pBumpTexture[m_iBumpFrame]);
#ifdef MIPMAP_BUMP_TEXTURE
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DSAMP_MIPFILTER, D3DTEXF_POINT );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR );
#endif
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_BUMPENVMAT00, F2DW(m_fBumpScale) );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_BUMPENVMAT01, F2DW(0.0f) );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_BUMPENVMAT10, F2DW(0.0f) );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_BUMPENVMAT11, F2DW(m_fBumpScale) );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_BUMPENVLSCALE, F2DW(1.0f) );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_BUMPENVLOFFSET, F2DW(0.0f) );

	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_COLOROP,   D3DTOP_DISABLE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE , FALSE);

	D3DXMATRIX mat;
	memset(&mat,0,sizeof(D3DXMATRIX));

	mat._11 = 0.5f; mat._12 = -0.5f; mat._13 = 0.5f;   mat._14=0.5f;
	mat._21 = 0.5f; mat._22 = 0.5f; mat._23 = 0.0f;   mat._24=0.0f;
	mat._31 = 0.0f; mat._32 = 0.0f; mat._33 = 0.0f;   mat._34=1.0f;
	mat._41 = 0.0f; mat._42 = 0.0f; mat._43 = 0.0f;   mat._44=1.0f;

	m_pDev->SetVertexShaderConstantF(CV_TEXPROJ_0, (const float*)&mat, 4);

	// Setup constants
	m_pDev->SetVertexShaderConstantF(CV_ZERO,   D3DXVECTOR4(0.0f, 0.0f, 0.0f, 0.0f), 1);
	m_pDev->SetVertexShaderConstantF(CV_ONE,    D3DXVECTOR4(1.0f, 1.0f, 1.0f, 1.0f), 1);

	// The declaration D3D8 carried beside the shader has to be bound separately in D3D9, or the
	// shader's dcl_ inputs read zero out of a stream the current FVF describes differently.
	m_pDev->SetVertexDeclaration(m_waveVertexDeclaration);
	m_pDev->SetVertexShader(m_dwWaveVertexShader);
	DX8Wrapper::Set_Pixel_Shader(m_dwWavePixelShader);

//	Make reflection brighter to compensate for darker coloring on sea floor
//	DX8Wrapper::Set_DX8_Render_State( D3DRS_SRCBLEND, D3DBLEND_ONE );
//	DX8Wrapper::Set_DX8_Render_State( D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR );

	DX8Wrapper::Set_DX8_Render_State( D3DRS_SRCBLEND, D3DBLEND_SRCALPHA );
	DX8Wrapper::Set_DX8_Render_State( D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA );

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE , TRUE);
	DX8Wrapper::Set_DX8_Texture( 1, m_pReflectionTexture->Peek_D3D_Texture());

//	DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE,D3DFILL_WIREFRAME);//LORENZEN

	Int patchX,patchY,startX,startY;

	D3DXMATRIX patchMatrix;
	memset(&patchMatrix,0,sizeof(D3DXMATRIX));
	patchMatrix._11=PATCH_SCALE;
	patchMatrix._22=1.0f;
	patchMatrix._33=PATCH_SCALE;
	patchMatrix._44=1.0f;

	m_pDev->SetStreamSource(0,m_vertexBufferD3D,0,sizeof(WaterRenderObjClass::SEA_PATCH_VERTEX));
	m_pDev->SetIndices(m_indexBufferD3D);

	for (startY=patchY=(seaBox.Center.Y-seaBox.Extent.Y)/(PATCH_WIDTH*PATCH_SCALE); (patchY*PATCH_WIDTH*PATCH_SCALE)<(seaBox.Center.Y+seaBox.Extent.Y); patchY++)
	{
		for (startX=patchX=(seaBox.Center.X-seaBox.Extent.X)/(PATCH_WIDTH*PATCH_SCALE); (patchX*PATCH_WIDTH*PATCH_SCALE)<(seaBox.Center.X+seaBox.Extent.X); patchX++)
		{
			D3DXMATRIX matWorldViewProj, matTemp, matTempWorld;
			patchMatrix._41=(float)(patchX*PATCH_WIDTH*PATCH_SCALE );
			patchMatrix._43=(float)(patchY*PATCH_WIDTH*PATCH_SCALE );
			//convert the default D3D coordinate system into ours
			D3DXMatrixMultiply(&matTempWorld, &patchMatrix, &matWW3D);

			D3DXMatrixMultiply(&matTemp, &matTempWorld, &matView);
			D3DXMatrixMultiply(&matWorldViewProj, &matTemp, &matProj);
			//matrices must be transposed before loading into vertex shader registers
			D3DXMatrixTranspose(&matWorldViewProj, &matWorldViewProj);
			m_pDev->SetVertexShaderConstantF(CV_WORLDVIEWPROJ_0, (const float*)&matWorldViewProj, 4);	//pass transform matrix into shader

			// Nobody sees a Direct3D 9 draw while Direct3D 11 presents; renderWaterMesh skips its own
			// the same way, and this patch has no Direct3D 11 draw beside it.
			if (!LegacyNativeRendererPresents())
				m_pDev->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP,0,0,m_numVertices,0,m_numIndices);
		}
	}
//	DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE,D3DFILL_SOLID);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE , FALSE);
	DX8Wrapper::Set_DX8_Texture( 0, NULL);	//release reference to bump texture
	DX8Wrapper::Set_DX8_Texture( 1, NULL);	//release reference to reflection texture
	DX8Wrapper::Set_DX8_Texture( 2, NULL);	//release reference to reflection texture

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|0);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|1);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE , TRUE);

	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);

	DX8Wrapper::Set_DX8_Render_State( D3DRS_WRAP0, 0);	//turn off texture wrapping

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP,   D3DTOP_DISABLE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_DISABLE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_COLOROP,   D3DTOP_DISABLE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );

	//Restore old transforms
	DX8Wrapper::_Set_DX8_Transform(D3DTS_VIEW, *(Matrix4x4*)&matView);
	DX8Wrapper::_Set_DX8_Transform(D3DTS_PROJECTION, *(Matrix4x4*)&matProj);

	DX8Wrapper::Set_Pixel_Shader(0);	//turn off pixel shader
	m_pDev->SetVertexShader(NULL);	//turn off custom vertex shader
	m_pDev->SetFVF(DX8_FVF_XYZDUV1);

	DX8Wrapper::Invalidate_Cached_Render_States();

	if (TheTerrainRenderObject->getShroud())
	{
		//do second pass to apply the shroud on water plane
		W3DShaderManager::setTexture(0,TheTerrainRenderObject->getShroud()->getShroudTexture());
		W3DShaderManager::setShader(W3DShaderManager::ST_SHROUD_TEXTURE, 0);
		m_pDev->SetStreamSource(0,m_vertexBufferD3D,0,sizeof(WaterRenderObjClass::SEA_PATCH_VERTEX));
		m_pDev->SetIndices(m_indexBufferD3D);
		for (startY=patchY=(seaBox.Center.Y-seaBox.Extent.Y)/(PATCH_WIDTH*PATCH_SCALE); (patchY*PATCH_WIDTH*PATCH_SCALE)<(seaBox.Center.Y+seaBox.Extent.Y); patchY++)
		{
			for (startX=patchX=(seaBox.Center.X-seaBox.Extent.X)/(PATCH_WIDTH*PATCH_SCALE); (patchX*PATCH_WIDTH*PATCH_SCALE)<(seaBox.Center.X+seaBox.Extent.X); patchX++)
			{
				D3DXMATRIX matTemp;
				patchMatrix._41=(float)(patchX*PATCH_WIDTH*PATCH_SCALE);
				patchMatrix._43=(float)(patchY*PATCH_WIDTH*PATCH_SCALE);

				D3DXMatrixMultiply(&matTemp, &patchMatrix, &matWW3D);

				DX8Wrapper::_Set_DX8_Transform(D3DTS_WORLD, *(Matrix4x4*)&matTemp);

				if (!LegacyNativeRendererPresents())
					m_pDev->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP,0,0,m_numVertices,0,m_numIndices);
			}
		}
		W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);
	}

}

#define FEATHER_LAYER_COUNT (5.0f)
#define FEATHER_THICKNESS   (4.0f)

//-------------------------------------------------------------------------------------------------
/** Renders (draws) the water surface.*/
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::renderWater(void)
{
#if ZH_MODERN_WATER
	for (const WaterPolygonForDraw &polygon:m_waterPolygonsForDraw)
#else
	for (PolygonTrigger *pTrig=PolygonTrigger::getFirstPolygonTrigger(); pTrig; pTrig = pTrig->getNext())
#endif
	{
#if ZH_MODERN_WATER
		const WaterPolygonForDraw *pTrig=&polygon;
#endif
		if (pTrig->isWaterArea()) {
			if (pTrig->getNumPoints()>2) {
				if (pTrig->isRiver()) {
					drawRiverWater(pTrig);
					continue;
				} 
				Int k;
				for (k=1; k<pTrig->getNumPoints()-1; k=k+2) {
					ICoord3D pt3 = *pTrig->getPoint(0);
					ICoord3D pt2 = *pTrig->getPoint(k);
					ICoord3D pt1 = *pTrig->getPoint(k+1);
					ICoord3D pt0 = *pTrig->getPoint(k+1);
					if (k+2<pTrig->getNumPoints()) {
						pt0 = *pTrig->getPoint(k+2);
					}
					Vector3 points[4];
					points[0].Set(pt0.x, pt0.y, pt0.z);
					points[1].Set(pt1.x, pt1.y, pt1.z);
					points[2].Set(pt2.x, pt2.y, pt2.z);
					points[3].Set(pt3.x, pt3.y, pt3.z);

#if ZH_MODERN_WATER
					// Modern depth intersections replace legacy tilted feather copies. Render exactly
					// one surface at the authored elevation; duplicate layers could expose patch seams.
					if (m_useModernWater && m_trapezoidWaterPixelShader) {
						m_modernBowPatchOwner=pTrig->owner;m_modernBowPatchPart=unsigned(k);
						// Project both halves at a concave bend. A bilinear fallback here
						// folds the mesh and leaves a still wedge beside the FFT surface.
						const int i=waterPatchSplit(points);
						if (i<0) drawTrapezoidWater(points);
						else {
							Vector3 a[]={points[i],points[(i+1)%4],points[(i+2)%4],points[i]};
							Vector3 b[]={points[i],points[(i+2)%4],points[(i+3)%4],points[i]};
							drawTrapezoidWater(a);
							++m_modernBowPatchPart;
							drawTrapezoidWater(b);
						}
						continue;
					}
#endif
					if ( TheGlobalData->m_featherWater )
					{
						for (int r = 0; r < TheGlobalData->m_featherWater; ++r)
						{
							drawTrapezoidWater(points);
							points[0].Z += (FEATHER_THICKNESS/TheGlobalData->m_featherWater);
						}
					}

					else
						drawTrapezoidWater(points);

				}
			}
		}
	}

}

//-------------------------------------------------------------------------------------------------
/** Renders (draws) the sky plane.  Will apply current time-of-day settings including
	* some simple UV scrolling animation. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::renderSky(void)
{
	Int timeNow,timeDiff;
	Real fu,fv;

	Setting *setting=&m_settings[m_tod];

	timeNow=Clock_Milliseconds();

	timeDiff=timeNow-m_LastUpdateTime;
	m_LastUpdateTime=timeNow;

	m_uOffset += timeDiff * setting->uScrollPerMs * setting->skyTexelsPerUnit;
	m_vOffset += timeDiff * setting->vScrollPerMs * setting->skyTexelsPerUnit;

	//clamp uv coordinate into 0,1 range
	m_uOffset = m_uOffset - (Real)((Int) m_uOffset);
	m_vOffset = m_vOffset - (Real)((Int) m_vOffset);

	fu= m_uOffset + (SKYPLANE_SIZE * 2) * setting->skyTexelsPerUnit;
	fv= m_vOffset + (SKYPLANE_SIZE * 2) * setting->skyTexelsPerUnit;

	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);

	ShaderClass m_shader2=ShaderClass::_PresetOpaqueShader;
	m_shader2.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
	m_shader2.Set_Depth_Compare(ShaderClass::PASS_ALWAYS);	//no need to check against z-buffer, sky always rendered first.
	m_shader2.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);	//sky is always behind everything so no need to update z-buffer

	DX8Wrapper::Set_Shader(m_shader2);

	DX8Wrapper::Set_Texture(0,setting->skyTexture);

	//draw an infinite sky plane
	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,4);
	{
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* verts=lock.Get_Formatted_Vertex_Array();
		if(verts)
		{
			verts[0].x=-SKYPLANE_SIZE;
			verts[0].y=SKYPLANE_SIZE;
			verts[0].z=SKYPLANE_HEIGHT;
			verts[0].u1=m_uOffset;
			verts[0].v1=fv;
			verts[0].diffuse=setting->vertex01Diffuse;

			verts[1].x=SKYPLANE_SIZE;
			verts[1].y=SKYPLANE_SIZE;
			verts[1].z=SKYPLANE_HEIGHT;
			verts[1].u1=fu;
			verts[1].v1=fv;
			verts[1].diffuse=setting->vertex11Diffuse;

			verts[2].x=SKYPLANE_SIZE;
			verts[2].y=-SKYPLANE_SIZE;
			verts[2].z=SKYPLANE_HEIGHT;
			verts[2].u1=fu;
			verts[2].v1=m_vOffset;
			verts[2].diffuse=setting->vertex10Diffuse;

			verts[3].x=-SKYPLANE_SIZE;
			verts[3].y=-SKYPLANE_SIZE;
			verts[3].z=SKYPLANE_HEIGHT;
			verts[3].u1=m_uOffset;
			verts[3].v1=m_vOffset;
			verts[3].diffuse=setting->vertex00Diffuse;
		}
	}

	DX8Wrapper::Set_Index_Buffer(m_indexBuffer,0);
	DX8Wrapper::Set_Vertex_Buffer(vb_access);

	Matrix3D tm(1);
	tm.Set_Translation(Vector3(0,0,0));
	DX8Wrapper::Set_Transform(D3DTS_WORLD,tm);

	DX8Wrapper::Draw_Triangles(	0,2, 0,	4);	//draw a quad, 2 triangles, 4 verts
}

//-------------------------------------------------------------------------------------------------
/** Renders (draws) the sky body.  Used for moon and sun.  We rotate the image
	* so that it always faces the camera.  This removes perspective and helps hide that
	* it's a flat image. */
//-------------------------------------------------------------------------------------------------
///	@todo: Add code to render properly sorted sun sky body.
void WaterRenderObjClass::renderSkyBody(Matrix3D *mat)
{	
	Vector3 cPos;

	Vector3 pView,pRight,pUp,pPos(SKYBODY_X,SKYBODY_Y,SKYBODY_HEIGHT);

	mat->Get_Translation(&cPos);

	pView=cPos-pPos;	//billboard to camera
	pView.Normalize();	//particle view direction

	Vector3 WorldUp(0,0,-1);	///@todo: hacked so only works for reflections across xy plane

#ifdef ALLOW_TEMPORARIES
	Vector3 rotAxis=Vector3::Cross_Product(WorldUp,pView);	//get axis of rotation.
	rotAxis.Normalize();
#else
	Vector3 rotAxis;
	Vector3::Normalized_Cross_Product(WorldUp, pView, &rotAxis);	
#endif

	Real angle=Vector3::Dot_Product(WorldUp,pView);

	angle = acos(angle);

	Matrix3D tm(1);
	tm.Set(rotAxis,angle);
	tm.Adjust_Translation(Vector3(SKYBODY_X,SKYBODY_Y,SKYBODY_HEIGHT));

	DX8Wrapper::Set_Transform(D3DTS_WORLD,tm);

	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);

	ShaderClass m_shader2=ShaderClass::_PresetAlphaShader;
	m_shader2.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
	m_shader2.Set_Depth_Compare(ShaderClass::PASS_ALWAYS);	//no need to check against z-buffer, sky always rendered first.
	m_shader2.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);	//sky is always behind everything so no need to update z-buffer

	DX8Wrapper::Set_Shader(m_shader2);

//	DX8Wrapper::Set_Shader(ShaderClass::/*_PresetAdditiveShader*//*_PresetOpaqueShader*/_PresetAlphaShader);
//	DX8Wrapper::Set_Texture(0,setting->skyBodyTexture);

	DX8Wrapper::Set_Texture(0,m_alphaClippingTexture);

	const Real fade = (m_tod == TIME_OF_DAY_INVALID) ? m_skyBlendNight : 1.0f;
	const UnsignedInt diffuse = ((UnsignedInt)(fade * 255.0f + 0.5f) << 24) | 0x00ffffff;

	//draw an infinite sky plane
	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,4);
	{
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* verts=lock.Get_Formatted_Vertex_Array();
		if(verts)
		{
			verts[0].x=-SKYBODY_SIZE;
			verts[0].y=SKYBODY_SIZE;
			verts[0].z=0;
			verts[0].u2=0;
			verts[0].v2=1;
			verts[0].diffuse=diffuse;

			verts[1].x=SKYBODY_SIZE;
			verts[1].y=SKYBODY_SIZE;
			verts[1].z=0;
			verts[1].u2=1;
			verts[1].v2=1;
			verts[1].diffuse=diffuse;

			verts[2].x=SKYBODY_SIZE;
			verts[2].y=-SKYBODY_SIZE;
			verts[2].z=0;
			verts[2].u2=1;
			verts[2].v2=0;
			verts[2].diffuse=diffuse;

			verts[3].x=-SKYBODY_SIZE;
			verts[3].y=-SKYBODY_SIZE;
			verts[3].z=0;
			verts[3].u2=0;
			verts[3].v2=0;
			verts[3].diffuse=diffuse;
		}
	}

	DX8Wrapper::Set_Index_Buffer(m_indexBuffer,0);
	DX8Wrapper::Set_Vertex_Buffer(vb_access);

	DX8Wrapper::Draw_Triangles(	0,2, 0,	4);	//draw a quad, 2 triangles, 4 verts
}

//-------------------------------------------------------------------------------------------------
/** The handover's sky: the day's sky times (1 - night) drawn opaque into m_skyBlendTexture, the
	night's times night added over it, so the mix is a plain cross fade and neither texture's alpha
	counts.  Drawn once per step of the night look (setTimeOfDayBlend), before any view reads it.
	The target has one level, so the Atmosphere option's blurred horizon reads it sharp until the
	handover ends. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::renderSkyBlend(void)
{
	m_skyBlendDirty = FALSE;
	TextureClass *day = m_settings[m_skyBlendDay].skyTexture;
	TextureClass *night = m_settings[TIME_OF_DAY_NIGHT].skyTexture;
	if (m_skyBlendTexture == NULL || day == NULL || night == NULL)
		return;

	Matrix4x4 oldView, oldProjection;
	DX8Wrapper::Get_Transform(D3DTS_VIEW, oldView);
	DX8Wrapper::Get_Transform(D3DTS_PROJECTION, oldProjection);

	DX8Wrapper::Set_Render_Target_With_Z(m_skyBlendTexture);
	WW3D::Begin_Render(true, false, Vector3(0,0,0));

	// clip space straight through: the quad is the whole target
	const Matrix3D identity(1);
	DX8Wrapper::Set_Transform(D3DTS_WORLD, identity);
	DX8Wrapper::Set_Transform(D3DTS_VIEW, identity);
	DX8Wrapper::Set_Transform(D3DTS_PROJECTION, Matrix4x4(true));

	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);

	for (Int pass = 0; pass < 2; ++pass)
	{
		ShaderClass shader = (pass == 0) ? ShaderClass::_PresetOpaqueShader : ShaderClass::_PresetAdditiveShader;
		shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
		shader.Set_Depth_Compare(ShaderClass::PASS_ALWAYS);
		shader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);
		DX8Wrapper::Set_Shader(shader);
		DX8Wrapper::Set_Texture(0, (pass == 0) ? day : night);

		const Real weight = (pass == 0) ? 1.0f - m_skyBlendNight : m_skyBlendNight;
		const UnsignedInt grey = (UnsignedInt)(weight * 255.0f + 0.5f);
		const UnsignedInt diffuse = 0xff000000 | (grey << 16) | (grey << 8) | grey;

		DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,4);
		{
			DynamicVBAccessClass::WriteLockClass lock(&vb_access);
			VertexFormatXYZNDUV2* verts=lock.Get_Formatted_Vertex_Array();
			if (verts)
			{
				static const Real corner[4][4] = {	// x, y, u, v
					{ -1.0f,  1.0f, 0.0f, 0.0f }, { 1.0f,  1.0f, 1.0f, 0.0f },
					{  1.0f, -1.0f, 1.0f, 1.0f }, { -1.0f, -1.0f, 0.0f, 1.0f } };
				for (Int i = 0; i < 4; ++i)
				{
					verts[i].x = corner[i][0];
					verts[i].y = corner[i][1];
					verts[i].z = 0.5f;
					verts[i].u1 = corner[i][2];
					verts[i].v1 = corner[i][3];
					verts[i].diffuse = diffuse;
				}
			}
		}
		DX8Wrapper::Set_Index_Buffer(m_indexBuffer,0);
		DX8Wrapper::Set_Vertex_Buffer(vb_access);
		DX8Wrapper::Draw_Triangles(0,2, 0,4);
	}

	WW3D::End_Render(false);
	DX8Wrapper::Set_Render_Target((IDirect3DSurface9 *)NULL);
	DX8Wrapper::Set_Texture(0, NULL);
	DEBUG_LOG(("WATER SKY BLEND night %.4f, %s %.4f with %s %.4f into %d\n", m_skyBlendNight,
		day->Get_Texture_Name().Peek_Buffer(), 1.0f - m_skyBlendNight, night->Get_Texture_Name().Peek_Buffer(), m_skyBlendNight,
		m_skyBlendTexture->Get_Width()));
	ShaderClass::Invalidate();
	DX8Wrapper::Set_Transform(D3DTS_VIEW, oldView);
	DX8Wrapper::Set_Transform(D3DTS_PROJECTION, oldProjection);
}

#if ZH_MODERN_WATER && ZH_VULKAN_WATER
// Draw a single translucent sheet between the lip and the moving pool. The
// water program supplies lighting, shroud and the falling ribbons of foam.
void WaterRenderObjClass::drawDamSpillway(Bool fine)
{
	const int cols=fine ? 36 : 20, rows=fine ? 22 : 14;
	const int count=(cols+1)*(rows+1), triangles=cols*rows*2;
	const auto height=[&](int i,int j) {
		return m_drawnMesh[(j+1)*(m_drawnCellsX+3)+1+i].height;
	};
	DynamicVBAccessClass vertices(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,count);
	{
		DynamicVBAccessClass::WriteLockClass lock(&vertices);
		VertexFormatXYZNDUV2 *v=lock.Get_Formatted_Vertex_Array();
		for(int j=0;j<=rows;++j) for(int i=0;i<=cols;++i,++v) {
			const auto p=m_damField->fall(2.f*i/cols-1.f,float(j)/rows,height);
			v->x=p.xy.x;v->y=p.xy.y;v->z=p.z;
			v->nx=v->ny=0.f;v->nz=1.f;
			v->diffuse=0xffffffff;
			v->u1=p.across;v->v1=p.down;
			v->u2=p.glint;v->v2=p.z;
		}
	}
	DynamicIBAccessClass indices(BUFFER_TYPE_DYNAMIC_DX8,triangles*3);
	{
		DynamicIBAccessClass::WriteLockClass lock(&indices);
		UnsignedShort *index=lock.Get_Index_Array();
		for(int j=0;j<rows;++j) for(int i=0;i<cols;++i) {
			const int a=j*(cols+1)+i,b=a+cols+1;
			*index++=a;*index++=b;*index++=b+1;
			*index++=a;*index++=b+1;*index++=a+1;
		}
	}
	Matrix3D identity(1);
	// The preceding fixed grid used a rotated local transform. Invalidate
	// its cached shroud stage before binding the world-space ribbon.
	if(TheTerrainRenderObject->getShroud()) W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);
	DX8Wrapper::Set_Transform(D3DTS_WORLD,identity);
	DX8Wrapper::Set_Vertex_Buffer(vertices);
	DX8Wrapper::Set_Index_Buffer(indices,0);
	m_modernFoamFixedGrid=TRUE;
	setupFlatWaterShader();
	m_modernFoamFixedGrid=FALSE;
	const auto f=WaterInteractions::published().flow.presented(waterPictureDelay());
	const float sheet[4]={f.age,f.strength,f.halfWidth,-4.f};
	setModernWaterConstants(6,sheet,1);
	RenderUInt32 cull;
	DX8Wrapper::_Get_D3D_Device()->GetRenderState(D3DRS_CULLMODE,&cull);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE,D3DCULL_NONE);
	DX8Wrapper::Draw_Triangles(0,triangles,0,count);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE,cull);
	if(TheTerrainRenderObject->getShroud()) W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);
	DX8Wrapper::Set_Transform(D3DTS_WORLD,Transform);
}
#endif

//Defines for procedural water animation.
#define WATER_FREQ	(2.0*3.2831/4.0)	//2pi (full cycle) cover 4 units
#define WATER_AMP	(1.0f)
#define	WATER_OFFSET (0.1f)

//-------------------------------------------------------------------------------------------------
/** Renders (draws) the water surface mesh geometry.
	*	This is a work-in-progress!  Do not use this code! */
//-------------------------------------------------------------------------------------------------
#if ZH_VULKAN_WATER
// Prepare the existing foam transport once at the client read barrier. This
// makes the same current available to scenery, even outside the camera, and
// keeps scene changes out of the render that overlaps the next logic tick.
void WaterRenderObjClass::prepareFloodForRender()
{
	m_mappedFlood=FALSE;
	if(m_damField && m_drawnMotionEnabled && !m_drawnMesh.empty() && m_useModernWater &&
	   m_trapezoidWaterPixelShader && m_drawnTransform.Get_Z_Vector().Z>.999f &&
	   TheTerrainRenderObject && TheTerrainRenderObject->getMap()) {
		const auto flow=WaterInteractions::published().flow.presented(waterPictureDelay());
		const int mx=m_drawnCellsX+1, my=m_drawnCellsY+1;
		const Vector3 origin=m_drawnTransform.Get_Translation(),axis=m_drawnTransform.Get_X_Vector();
		const WaterFlood::Grid grid{mx,my,{origin.X,origin.Y},{axis.X,axis.Y},m_drawnCellSize,origin.Z};
		WorldHeightMap *map=TheTerrainRenderObject->getMap();
		Real preferred=0;
		bool raised=m_drawnPushed;
		for(const auto &v:m_drawnMesh) {
			raised=raised || v.height>.05f;
			if(v.preferredHeight) {preferred=v.preferredHeight;raised=true;break;}
		}
		const bool fineFlood=TheGlobalData->m_graphicsQuality>=TheGraphicsQualityAnchors[STATIC_GAME_LOD_ULTRA];
		m_mappedFlood=m_damField->update(grid,flow,preferred,fineFlood,
			[&](int x,int y){return m_drawnMesh[(y+1)*(mx+2)+1+x].height;},
			[&](WaterFlood::Vec p){return -WaterTerrainDepth(map,p.x,p.y,0.f);},raised);
		const auto &picture=WaterInteractions::published();
		if(m_mappedFlood && TheGlobalData->m_floodPhysics) for(unsigned i=0;i<picture.foamCount;++i) {
			const auto &patch=picture.foam[i];
			const WaterFlood::Vec at{patch.at.x,patch.at.y};
			const auto current=m_damField->current(at,m_drawnMesh.data());
			if(current.wet()) m_damField->contact(at,current.velocity,patch.radius,patch.strength);
		}
	}
	if(TheTerrainRenderObject) {
		const FloodPhysics::Surface water{m_mappedFlood?m_damField.get():nullptr,m_drawnMesh.data()};
		FloodPhysics::step(water,TheTerrainRenderObject->treeBuffer());
#if defined(ZH_RENDERER_SDL_GPU)
		if(auto *grass=TheTerrainRenderObject->grassBuffer()) grass->takeFloodForDraw(water);
#endif
	}
}
#endif

void WaterRenderObjClass::renderWaterMesh(void)
{

	// the grid is TerrainLogic's, read here from the copy takeGridForDraw made at the sync point
	if (!m_drawnMotionEnabled || m_drawnMesh.empty())
		return;	//the water grid is disabled.
	m_modernOpticalLevel=Get_Position().Z;

 	//According to Nvidia there's a D3D bug that happens if you don't start with a
 	//new dynamic VB each frame - so we force a DISCARD by overflowing the counter.
 	m_vertexBufferD3DOffset = 0xffff;

	Setting *setting=&m_settings[m_tod];

	WaterMeshData *pData;
	WaterMeshData *meshData=&m_drawnMesh[0];
	Int	mx=m_drawnCellsX+1;
	Int my=m_drawnCellsY+1;
	Int i,j;

	Real cellSizeX=m_drawnCellSize;
	Real cellSizeY=m_drawnCellSize;
	Bool aircraftGrid=FALSE;
	Bool overflowJetGrid=FALSE;
	AircraftWaterSurface::FoamField::JetReceiver overflowJetReceiver;
#if ZH_MODERN_WATER && ZH_VULKAN_WATER
	const auto flow=WaterInteractions::published().flow.presented(waterPictureDelay());
	const Bool mappedFlood=m_mappedFlood && m_damField && m_useModernWater;
	const Bool fineFlood=TheGlobalData->m_graphicsQuality>=TheGraphicsQualityAnchors[STATIC_GAME_LOD_ULTRA];
	const auto &surface=AircraftEffects_waterSurface();
	if (m_useModernWater && m_trapezoidWaterPixelShader && surface.count && Transform.Get_Z_Vector().Z>.99f) {
		// The grid transform rotates around Z. Its simulation owns the base
		// heights; a flyover changes only the copy submitted for this draw.
		Vector3 bounds[4];
		for (Int corner=0;corner<4;++corner)
			Matrix3D::Transform_Vector(Transform,Vector3(corner&1 ? (mx-1)*cellSizeX : 0.0f,
				corner&2 ? (my-1)*cellSizeY : 0.0f,0),&bounds[corner]);
		std::swap(bounds[2],bounds[3]);
		for (unsigned level=0;level<surface.levelCount && !aircraftGrid;++level) {
			for (auto &point:bounds) point.Z=surface.bounds[level].level;
			aircraftGrid=modernWaterRotorTouchesQuad(surface,bounds,NULL,true);
		}
	}
	if (m_useModernWater && m_trapezoidWaterPixelShader && surface.foamSurface.HasJetFoam() && Transform.Get_Z_Vector().Z>.99f) {
		Vector3 low,high;
		Matrix3D::Transform_Vector(Transform,Vector3(0,0,0),&low);high=low;
		for(Int corner=1;corner<4;++corner) {
			Vector3 point;Matrix3D::Transform_Vector(Transform,Vector3(corner&1?(mx-1)*cellSizeX:0.0f,corner&2?(my-1)*cellSizeY:0.0f,0),&point);
			low.X=min(low.X,point.X);low.Y=min(low.Y,point.Y);high.X=max(high.X,point.X);high.Y=max(high.Y,point.Y);
		}
		overflowJetReceiver=surface.foamSurface.MakeJetReceiver(low.X,low.Y,high.X,high.Y);
		overflowJetGrid=!overflowJetReceiver.levels.empty();
	}
#endif
//	Real	uScale2=5.0f*setting->waterRepeatCount/(128.0f)*cellSizeX/10.0f;
//	Real	vScale2=5.0f*setting->waterRepeatCount/(128.0f)*cellSizeY/10.0f;

	//Old waterRepeatCount settings in INI were based on 128x128 water grid of cellsize=10
	//Scale values to correct size.
	Real	uScale=setting->waterRepeatCount/(128.0f)*cellSizeX/10.0f*0.2f;
	Real	vScale=setting->waterRepeatCount/(128.0f)*cellSizeY/10.0f*0.2f;

	Vector3	nx(cellSizeX*2.0f,0,0);
	Vector3 ny(0,cellSizeY*2.0f,0);
	Vector3 C;

#ifdef DO_WATER_SIMULATION		//Debug code used to create a dummy water animation
	//
	// Mark: If you re-enable this water simulation, you might want to consider moving
	// this code to the update() method of the water render object (Colin)
	//

	static Real PhasePerFrameX=0.1f;
	static Real PhasePerFrameY=0.1f;

	//update the mesh heights for this frame (update buffer is 2 samples wider/taller due to border)
	for (j=0,pData=meshData; j<(my+2); j++)
	{	
		for (i=0; i<(mx+2); i++)
		{
			//*pData = WATER_AMP * sin(WATER_FREQ*(0.7f*i + 0.7f*j) - PhasePerFrame);

			pData->height=WATER_OFFSET+WATER_AMP*(sin((float)i*WATER_FREQ*0.4+PhasePerFrameX*0.5)+sin((float)i*WATER_FREQ*0.6+PhasePerFrameX*0.2)+sin((float)j*WATER_FREQ+PhasePerFrameX)+sin((float)j*WATER_FREQ*0.7+PhasePerFrameX*0.3));
//			*pData=WATER_OFFSET+WATER_AMP*(sin((float)i*WATER_FREQ*0.4+PhasePerFrameX*0.5)+sin((float)i*WATER_FREQ*0.6+PhasePerFrameX*0.2)+sin((float)j*WATER_FREQ+PhasePerFrameX)+sin((float)j*WATER_FREQ*0.7+PhasePerFrameX*0.3));
			pData++;
		}
	}

	PhasePerFrameX -= 0.08f;
	PhasePerFrameY -= 0.1f;
#endif

	MaterMeshVertexFormat *vb;
#if !defined(ZH_RENDERER_SDL_GPU)
	DX11BufferLockClass vertexLock;
#endif
	const unsigned lockBytes=mx*my*sizeof(MaterMeshVertexFormat);
	if (m_vertexBufferD3DOffset < m_numVertices)
	{	//we have room in current VB, append new verts
		if(m_vertexBufferD3D->Lock(m_vertexBufferD3DOffset*sizeof(MaterMeshVertexFormat),lockBytes,(void**)&vb,D3DLOCK_NOOVERWRITE) != D3D_OK)
			return;
#if !defined(ZH_RENDERER_SDL_GPU)
		if (void *mirror=vertexLock.Begin(waterVertexTwin, vb,
				m_vertexBufferD3DOffset*sizeof(MaterMeshVertexFormat), lockBytes,
				D3DLOCK_NOOVERWRITE))
			vb=(MaterMeshVertexFormat*)mirror;
#endif
	}
	else
	{	//ran out of room in last VB, request a substitute VB.
		if(m_vertexBufferD3D->Lock(0,lockBytes,(void**)&vb,D3DLOCK_DISCARD) != D3D_OK)
			return;
		m_vertexBufferD3DOffset=0;	//reset start of page to first vertex
#if !defined(ZH_RENDERER_SDL_GPU)
		if (void *mirror=vertexLock.Begin(waterVertexTwin, vb, 0, lockBytes, D3DLOCK_DISCARD))
			vb=(MaterMeshVertexFormat*)mirror;
#endif
	}
	Int diffuse;
	diffuse = setting->waterDiffuse&0x00ffffff;
	Int alpha = (setting->waterDiffuse & 0xff000000)>>24;
	// Reduce alpha for wave mesh
	alpha -= 0x20;
	diffuse |= alpha<<24;

	//I pulled some of these constants out of the loops for speed:
	Real uvCosScale=0.02*cos(3*m_riverVOrigin);
	Real sinOffset=25*m_riverVOrigin;
	Real originScale=m_riverVOrigin/vScale; 
	Real bumpSizeDiv=cellSizeY/BUMP_SIZE;
	Real bumpSizeDiv2=0.3f*cellSizeY/BUMP_SIZE;

	//Data has a 1 vertex padding all around it so we don't need to special-case edges.  Improves performance
	for (j=0,pData=meshData+mx+2+1; j<my; j++,pData+=2)	//skip 2 horizontal border samples after each row
	{	
		Real y=(float)j*cellSizeY;
		Real v1Offset=m_riverVOrigin+(float)j*vScale + uvCosScale*WWMath::Fast_Sin(sinOffset+y*PI/(8*MAP_XY_FACTOR));
		Real v2Offset=((float)j+originScale)*bumpSizeDiv + (float)j*bumpSizeDiv2;

		for (i=0; i<mx; i++)
		{
			//compute normal by looking at 4 vertex neightbors
#ifdef USE_MESH_NORMALS
			nx.Z=(pData+1)->height - (pData-1)->height;
			ny.Z=(pData+mx+2)->height - (pData-mx-2)->height;
//			nx.Z=*(pData+1)-*(pData-1);
//			ny.Z=*(pData+mx+2)-*(pData-mx-2);
			Vector3::Cross_Product(nx,ny,&C);
			C.Normalize();
			vb->nx = C.X;
			vb->ny = C.X;
			vb->nz = C.X;
#endif
			Real x = (float)i*cellSizeX;
			vb->x=	x;
			vb->y=	y;
			vb->z=  pData->height;//WATER_OFFSET+WATER_AMP*(sin((float)i*WATER_FREQ+PhasePerFrame)+cos((float)j*WATER_FREQ+PhasePerFrame));

			vb->diffuse = diffuse;
#ifdef SCROLL_UV
//			vb->diffuse=0x80ffffff;
			vb->u1=(float)i*uScale;
			vb->v1=v1Offset;

			//old slow version
			//vb->v1=m_riverVOrigin+(float)j*vScale + 0.02*cos(3*m_riverVOrigin)*sin(25*m_riverVOrigin+y*PI/(8*MAP_XY_FACTOR));

//			vb->u2=m_initialGridU2+(float)i*uScale2;
//			vb->v2=m_initialGridV2+(float)j*vScale2;
#else
			vb->u1=(float)i*uScale;
			vb->v1=(float)j*vScale;
#endif
			vb->u2=(float)(i)*cellSizeX/BUMP_SIZE; 
			vb->v2=v2Offset;
#if ZH_MODERN_WATER
			if (m_useModernWater && m_trapezoidWaterPixelShader) {
				Vector3 world;
				Matrix3D::Transform_Vector(Transform,Vector3(x,y,pData->height),&world);
				vb->u2=0.0f;
				vb->v2=world.Z;
#if ZH_VULKAN_WATER
				if (mappedFlood) {
					const auto s=m_damField->sample(i,j,pData->height,pData->velocity);
					vb->u1=s.run;
					vb->v1=s.lateral;
					vb->u2=-s.foam;
					vb->diffuse=m_damField->encodeSlope(vb->diffuse,
						pData[1].height-pData[-1].height,pData[mx+2].height-pData[-mx-2].height);
					vb->z+=s.offset;
					vb->v2+=s.offset;
				} else if (flow.strength>0) {
					const float lift=flow.lift(world.X,world.Y,pData->height,cellSizeX);
					vb->z+=lift;
					vb->v2+=lift;
				}
				if (aircraftGrid) {
					auto wake=surface.SampleSurface(world.X,world.Y,world.Z);
					vb->diffuse=WaterAircraftRipple::EncodeMeshHeight(
						WaterAircraftRipple::EncodeSurfaceFoam(vb->diffuse,wake.foam),wake.height);
					vb->z+=wake.height;
				}
				if (overflowJetGrid) {
					const Real foam=surface.foamSurface.SampleJetReceiver(overflowJetReceiver,world.X,world.Y,world.Z);
					if(!aircraftGrid) {Real zeroHeight=0;vb->diffuse=WaterAircraftRipple::EncodeMeshHeight(
						WaterAircraftRipple::EncodeSurfaceFoam(vb->diffuse,0),zeroHeight);}
					vb->diffuse=WaterAircraftRipple::EncodeSurfaceFoam(vb->diffuse,
						min(1.0f,Real((vb->diffuse>>8)&255)/255.0f+foam));
				}
#endif
			}
#endif
			//old slow code
			//vb->v2=(float)(j+m_riverVOrigin/vScale )*cellSizeY/BUMP_SIZE+ 0.3f*(float)j*cellSizeY/BUMP_SIZE;
			vb++;
			pData++;
		}
	}

#if !defined(ZH_RENDERER_SDL_GPU)
	vertexLock.End();
#endif

	m_vertexBufferD3D->Unlock();

	Matrix3D tm(Transform);

	DX8Wrapper::Set_Transform(D3DTS_WORLD,tm);	//position the water surface
	DX8Wrapper::Set_Material(m_meshVertexMaterialClass);

	ShaderClass::CullModeType oldCullMode=m_shaderClass.Get_Cull_Mode();

	ShaderClass::DepthMaskType oldDepthMask=m_shaderClass.Get_Depth_Mask();
	m_shaderClass.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);	//disable writing to z-buffer to prevent particle clipping.

	m_shaderClass.Set_Cull_Mode(ShaderClass::CULL_MODE_ENABLE);	//water should be visible from both sides

	DX8Wrapper::Set_Shader(m_shaderClass);
	const unsigned oldTextureFactor = DX8Wrapper::Get_DX8_Render_State(D3DRS_TEXTUREFACTOR);	//the foam borrows it
#if 1
	m_modernFoamFixedGrid=TRUE;
#if ZH_MODERN_WATER && ZH_VULKAN_WATER
	m_drawingFlood=mappedFlood;
#endif
	setupFlatWaterShader(FALSE,FALSE,aircraftGrid || overflowJetGrid);
#if ZH_MODERN_WATER && ZH_VULKAN_WATER
	m_drawingFlood=FALSE;
#endif
	m_modernFoamFixedGrid=FALSE;
#else 
	//DX8Wrapper::Set_Shader(ShaderClass::_PresetOpaqueShader);
	DX8Wrapper::Set_Texture(0,setting->waterTexture);
	DX8Wrapper::Set_Texture(1,setting->waterTexture);

	DX8Wrapper::Set_Light(0,*m_meshLight);
	DX8Wrapper::Set_Light(1,NULL);
	DX8Wrapper::Set_Light(2,NULL);
	DX8Wrapper::Set_Light(3,NULL);
/*
	DX8Wrapper::Set_DX8_Render_State(D3DRS_AMBIENT,0);	//turn off scene ambient
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SPECULARENABLE,TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LOCALVIEWER,TRUE); 
*/

	DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices
#endif

//	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_ALWAYS);	//used to display grid under map.

	// D3D9 takes the base vertex index on the draw call, not here.
	m_pDev->SetIndices(m_indexBufferD3D);
	m_pDev->SetStreamSource(0,m_vertexBufferD3D,0,sizeof(MaterMeshVertexFormat));
	DX8Wrapper::Set_Vertex_Format(WATER_MESH_FVF);

#if !defined(ZH_RENDERER_SDL_GPU)
	Direct3D11_Mirror_Stream_Source(waterVertexTwin,sizeof(MaterMeshVertexFormat),0);
	Direct3D11_Mirror_Indices(waterIndexTwin);
#endif

	if (TheTerrainRenderObject->getShroud() && !m_trapezoidWaterPixelShader)
	{	//we have a shroud to apply and can't do it inside the pixel shader.
		//so do it in stage1
		W3DShaderManager::setTexture(0,TheTerrainRenderObject->getShroud()->getShroudTexture());
		W3DShaderManager::setShader(W3DShaderManager::ST_SHROUD_TEXTURE, 1);

		//modulate with shroud texture
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );	//stage 1 texture
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );	//previous stage texture
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_MODULATE );
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_MODULATE );

		//Shroud shader uses z-compare of EQUAL which wouldn't work on water because it doesn't
		//write to the zbuffer.  Change to LESSEQUAL.
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
		if (!LegacyNativeRendererPresents())
			m_pDev->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP,m_vertexBufferD3DOffset,0,mx*my,0,m_numIndices-2);
#if !defined(ZH_RENDERER_SDL_GPU)
		Direct3D11_Draw_Indexed_Strip(m_numIndices,0,m_vertexBufferD3DOffset);
#endif
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_EQUAL);
		W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);
	}
	else
	{
		if (!LegacyNativeRendererPresents())
			m_pDev->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP,m_vertexBufferD3DOffset,0,mx*my,0,m_numIndices-2);
#if !defined(ZH_RENDERER_SDL_GPU)
		Direct3D11_Draw_Indexed_Strip(m_numIndices,0,m_vertexBufferD3DOffset);
#endif
	}

	Debug_Statistics::Record_DX8_Polys_And_Vertices(m_numIndices-2,mx*my,ShaderClass::_PresetOpaqueShader);
#if ZH_MODERN_WATER && ZH_VULKAN_WATER
	if(mappedFlood && flow.age>0.f) drawDamSpillway(fineFlood);
#endif

//	DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE,D3DFILL_SOLID);

	if (m_trapezoidWaterPixelShader) DX8Wrapper::Set_Pixel_Shader(NULL);
	if (waterFoam())
		DX8Wrapper::Set_DX8_Render_State(D3DRS_TEXTUREFACTOR, oldTextureFactor);

	m_vertexBufferD3DOffset += mx*my;	//advance past vertices already in buffer

	DX8Wrapper::Set_Texture(0,NULL);
	DX8Wrapper::Set_Texture(1,NULL);
	ShaderClass::Invalidate();
	m_shaderClass.Set_Cull_Mode(oldCullMode);	//water should be visible from both sides

	// restore shader to old mask
	m_shaderClass.Set_Depth_Mask(oldDepthMask);	 

	//W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);

}

/* The grid's setters, addVelocity and changeGridHeight that stood here are TerrainLogic's WaterGrid's
	 (GameLogic/WaterGridMotion.h), moved with the members they write (LOGIC-THREAD M7). */

static Real wobble(Real baseV, Real offset, Bool wobble)
{
	if (!wobble) return 0;
	offset = sin(2*PI*baseV - 3*offset);
	return offset/22;
}

// Match the triangles submitted by renderWater/drawRiverWater, including sloping rivers.
// The modern render snapshot is already owned by this frame; weather never follows logic handles.
template<class Visit>
void WaterRenderObjClass::visitSurfaceTriangles(const Visit &visit) const
{
    const auto triangle = [&](const ICoord3D &a, const ICoord3D &b, const ICoord3D &c) {
        const WeatherParticleMath::Point aa={double(a.x),double(a.y),double(a.z)};
        const WeatherParticleMath::Point bb={double(b.x),double(b.y),double(b.z)};
        const WeatherParticleMath::Point cc={double(c.x),double(c.y),double(c.z)};
        visit(aa,bb,cc);
    };
#if ZH_MODERN_WATER
    for (const WaterPolygonForDraw &polygon:m_waterPolygonsForDraw) {
        const WaterPolygonForDraw *p=&polygon;
#else
    for (PolygonTrigger *p=PolygonTrigger::getFirstPolygonTrigger();p;p=p->getNext()) {
        if (!p->isWaterArea()) continue;
#endif
        const Int count=p->getNumPoints();
        if (count<3) continue;
        if (p->isRiver()) {
            Int inner=p->getRiverStart(), outer=inner+1;
            if (inner<0 || outer>=count) continue;
            for (Int row=0;row<count/2-1;++row) {
                const Int nextOuter=(outer+1)%count, nextInner=(inner+count-1)%count;
                triangle(*p->getPoint(outer),*p->getPoint(inner),*p->getPoint(nextInner));
                triangle(*p->getPoint(outer),*p->getPoint(nextInner),*p->getPoint(nextOuter));
                outer=nextOuter; inner=nextInner;
            }
        } else {
            for (Int i=1;i<count-1;++i)
                triangle(*p->getPoint(0),*p->getPoint(i),*p->getPoint(i+1));
        }
    }
}

Bool WaterRenderObjClass::getWeatherSurfaceHeight(Real x, Real y, Real *height, Vector3 *normal) const
{
    Bool found = FALSE;
    Real highest = -1.0e30f;
    Vector3 surfaceNormal(0.0f,0.0f,1.0f);
    visitSurfaceTriangles([&](const auto &aa, const auto &bb, const auto &cc) {
        Real z;
        WeatherParticleMath::Point triangleNormal;
        if (!WeatherParticleMath::triangleHeight(aa,bb,cc,x,y,&z,&triangleNormal)) return;
        if (!found || z>highest) {
            highest=z; found=TRUE;
            surfaceNormal.Set(Real(triangleNormal.x),Real(triangleNormal.y),Real(triangleNormal.z));
        }
    });
    if (found && height) *height=highest;
    if (found && normal) *normal=surfaceNormal;
    return found;
}

// Only the renderer's copy of the dam mesh is read here. Keep clouds on the
// pool itself, independent of any optical displacement or particle animation.
Real WaterRenderObjClass::floodFloor(Real x, Real y, Real ground) const
{
    if (!hasDrawnFloodGrid() || !(m_drawnCellSize>0) || m_drawnTransform.Get_Z_Vector().Z<.999f)
        return ground;
    const Vector3 origin=m_drawnTransform.Get_Translation(), axis=m_drawnTransform.Get_X_Vector();
    const float dx=x-origin.X, dy=y-origin.Y;
    const float gx=(dx*axis.X+dy*axis.Y)/m_drawnCellSize, gy=(dy*axis.X-dx*axis.Y)/m_drawnCellSize;
    if (!(gx>=0 && gy>=0 && gx<=m_drawnCellsX && gy<=m_drawnCellsY)) return ground;
    // Include the last vertex without interpolating against the padded border.
    const int ix=(std::min)(int(gx),m_drawnCellsX-1), iy=(std::min)(int(gy),m_drawnCellsY-1);
    const int stride=m_drawnCellsX+3;
    const auto *cell=&m_drawnMesh[(iy+1)*stride+ix+1];
    const float a=cell[0].height+(cell[1].height-cell[0].height)*(gx-ix);
    const float b=cell[stride].height+(cell[stride+1].height-cell[stride].height)*(gx-ix);
    return (std::max)(ground,origin.Z+a+(b-a)*(gy-iy));
}

Real WaterRenderObjClass::surfaceFloor(Real x, Real y, Real ground) const
{
    Real water;
    if (getWeatherSurfaceHeight(x,y,&water)) ground=(std::max)(ground,water);
    return floodFloor(x,y,ground);
}

void WaterRenderObjClass::raiseSurfaceGrid(Real *heights, unsigned side, Real x0, Real y0, Real x1, Real y1) const
{
    if (!heights || side<2) return;
    visitSurfaceTriangles([&](const auto &a, const auto &b, const auto &c) {
        WeatherParticleMath::raiseSurface(heights,side,x0,y0,x1,y1,a,b,c);
    });
    if (hasDrawnFloodGrid()) {
        for (unsigned y=0;y<side;++y) for (unsigned x=0;x<side;++x) {
            Real &z=heights[y*side+x];
            z=floodFloor(x0+(x1-x0)*x/(side-1),y0+(y1-y0)*y/(side-1),z);
        }
    }
}

// Conservative land-dust admission: test the whole cache cell against the actual water
// triangles. A terrain minimum rejects broad authored water polygons hidden under dry land.
Bool WaterRenderObjClass::hasWeatherWaterInBox(Real minX,Real minY,Real maxX,Real maxY,Real terrainMinimum) const
{
    const auto triangle=[&](const ICoord3D &a,const ICoord3D &b,const ICoord3D &c) {
        return WeatherParticleMath::triangleOverlapsBoxAbove(
            {double(a.x),double(a.y),double(a.z)},{double(b.x),double(b.y),double(b.z)},
            {double(c.x),double(c.y),double(c.z)},minX,minY,maxX,maxY,terrainMinimum);
    };
#if ZH_MODERN_WATER
    for (const WaterPolygonForDraw &polygon:m_waterPolygonsForDraw) {
        const WaterPolygonForDraw *p=&polygon;
#else
    for (PolygonTrigger *p=PolygonTrigger::getFirstPolygonTrigger();p;p=p->getNext()) {
        if (!p->isWaterArea()) continue;
#endif
        const Int count=p->getNumPoints();
        if (count<3) continue;
        if (p->isRiver()) {
            Int inner=p->getRiverStart(),outer=inner+1;
            if (inner<0 || outer>=count) continue;
            for (Int row=0;row<count/2-1;++row) {
                const Int nextOuter=(outer+1)%count,nextInner=(inner+count-1)%count;
                if (triangle(*p->getPoint(outer),*p->getPoint(inner),*p->getPoint(nextInner)) ||
                    triangle(*p->getPoint(outer),*p->getPoint(nextInner),*p->getPoint(nextOuter))) return TRUE;
                outer=nextOuter; inner=nextInner;
            }
        } else {
            for (Int i=1;i<count-1;++i)
                if (triangle(*p->getPoint(0),*p->getPoint(i),*p->getPoint(i+1))) return TRUE;
        }
    }
    return FALSE;
}

/**Utility function used to query water heights in a manner that works in both RTS and WB.*/
Real WaterRenderObjClass::getWaterHeight(Real x, Real y)
{
	const WaterHandle *waterHandle = NULL;
	Real waterZ = 0.0f;
	ICoord3D iLoc;

	iLoc.x = REAL_TO_INT_FLOOR( x + 0.5f );
	iLoc.y = REAL_TO_INT_FLOOR( y + 0.5f );
	iLoc.z = 0;

	for( PolygonTrigger *pTrig = PolygonTrigger::getFirstPolygonTrigger(); pTrig; pTrig = pTrig->getNext() ) 
	{

		if( !pTrig->isWaterArea() ) 
			continue;

		// See if point is in a water area
		if( pTrig->pointInTrigger( iLoc ) ) 
		{

			if( pTrig->getPoint( 0 )->z >= waterZ )
			{

				waterZ = pTrig->getPoint( 0 )->z;
				waterHandle = pTrig->getWaterHandle();

			}  // end if

		}  // end if

	}  // end for

	if (waterHandle)
		return waterHandle->m_polygon->getPoint( 0 )->z;
	return INVALID_WATER_HEIGHT;	//point not underwater
}


// Scene geometry attenuates the render mesh only. It never changes the simulation water grid.
Real WaterRenderObjClass::modernWaterDamping(Real x, Real y, Real z, Real offshore, Real *obstacleAttenuation, Real *terrainDepth, Real *hullFreeDamping, Real *hullFreeObstacle, const Real *cachedTerrain, Bool medium) const
{
	if (obstacleAttenuation) *obstacleAttenuation=1.0f;
	if (hullFreeObstacle) *hullFreeObstacle=1.0f;
	if (terrainDepth) *terrainDepth=0.0f;
	// Early zero returns remain zero for both the complete CPU fallback and the FFT envelope.
	if (hullFreeDamping) *hullFreeDamping=0.0f;
	WorldHeightMap *map=TheTerrainRenderObject?TheTerrainRenderObject->getMap():NULL;
	Real damping=1.0f;
	if (cachedTerrain) {
		if (terrainDepth) *terrainDepth=cachedTerrain[0];
		damping=cachedTerrain[1];
		if (damping<=0.0f && !hullFreeObstacle) return 0.0f;
	} else if (map && map->getXExtent()>1 && map->getYExtent()>1) {
		const Real depth=WaterTerrainDepth(map,x,y,z);
		if (terrainDepth) *terrainDepth=depth;
		damping=WaterSurfaceModel::TerrainDamping(depth,offshore);
#if ZH_VULKAN_WATER
		// A/B experiment only: fine-band reach is the sole CPU terrain envelope.
		if (medium && m_modernOneMediumWind && !m_modernMediumDepth.depth.empty() && modernWaterMediumApplies(z))
			damping=(m_modernShared || m_modernClean) ? 1.0f : WaterMediumDepth::Gain(WaterMediumDepth::Sample(m_modernMediumDepth,
				x/MAP_XY_FACTOR+m_modernHeightBorder,y/MAP_XY_FACTOR+m_modernHeightBorder));
#endif
		if (damping<=0.0f && !hullFreeObstacle) return 0.0f;
	}
	// The broad phase only omits objects whose exact narrow phase returns one. The
	// zero-offshore circular fade also saturates at radius+9; radius+10 is conservative.
	// Failed/outside queries retain the original ordered list and exact narrow phase.
#if ZH_VULKAN_WATER
	const Bool useBroadphase=TRUE;
#else
	const Bool useBroadphase=offshore>0.0f;
#endif
	const WaterObstacleIndex::Range candidates=useBroadphase?m_modernObstacleIndex.Query(x,y):WaterObstacleIndex::Range{};
	const size_t obstacleCount=candidates.indexed?candidates.count:m_modernPatchObstacles.size();
	for (size_t i=0;i<obstacleCount;++i) {
		const ModernWaterObstacle &o=m_modernPatchObstacles[candidates.indexed?candidates.indices[i]:i];
		if (z<o.position.Z-12.0f || z>o.position.Z+o.height+3.0f) continue;
		const Real dx=x-o.position.X,dy=y-o.position.Y;
		if (useBroadphase && WaterSurfaceModel::BeyondObstacleFade(dx,dy,o.radius)) continue;
		Real obstacleDamping;
		if (o.hasHull && offshore>0.0f) {
			// An actual rendered waterline replaces the broad collision box offshore. Preserve
			// the original river footprint exactly where the offshore field is zero.
			const Real legacy=offshore<1.0f?WaterSurfaceModel::ShoreDamping(sqrtf(dx*dx+dy*dy)-o.radius):1.0f;
			obstacleDamping=legacy+(1.0f-legacy)*offshore;
		} else if (o.box && offshore>0.0f) {
			const Real localX=dx*o.cosine+dy*o.sine,localY=-dx*o.sine+dy*o.cosine;
			obstacleDamping=WaterSurfaceModel::BoxDamping(localX,localY,o.major,o.minor);
			if (offshore<1.0f) {
				const Real legacy=WaterSurfaceModel::ShoreDamping(sqrtf(dx*dx+dy*dy)-o.radius);
				obstacleDamping=legacy+(obstacleDamping-legacy)*offshore;
			}
		} else obstacleDamping=WaterSurfaceModel::ShoreDamping(sqrtf(dx*dx+dy*dy)-o.radius);
		// Cage displacement applies the exact rendered hull in the shader, including R0.
		// Its independent object envelope must not inherit the legacy circular hull proxy.
		if (hullFreeObstacle && !o.hasHull) *hullFreeObstacle=min(*hullFreeObstacle,obstacleDamping);
		// Preserve the legacy outputs at their original early-out point while collecting
		// the independent cage envelope through every remaining obstacle.
		if(damping>0.0f) {
			if (obstacleAttenuation) *obstacleAttenuation=min(*obstacleAttenuation,obstacleDamping);
			damping=min(damping,obstacleDamping);
		}
		if (damping<=0.0f && !hullFreeObstacle) return 0.0f;
	}
	if (hullFreeDamping) *hullFreeDamping=damping;
	if (offshore>0.0f && damping>0.0f) {
		const Real hull=1.0f+(modernHullDamping(x,y,z)-1.0f)*offshore;
		damping=min(damping,hull);
		if (obstacleAttenuation) *obstacleAttenuation=min(*obstacleAttenuation,hull);
	}
	return damping;
}

#if ZH_VULKAN_WATER && ZH_MODERN_WATER
void WaterRenderObjClass::prepareModernWaterLocalDiscs(const WaterOpenSeaSplit::Mask &mask,
	Real level, Real margin)
{
	const Real levelTolerance = .1f;
	const Real reflectionRangeScale = 2.0f;
	const Real minimumReflectionRange = 28.0f, maximumReflectionRange = 90.0f;
	const Int reflectionReachScale = 3, reflectionRadiusScale = 2;
	m_modernLocalDiscs.clear();
	if (mask.Any())
		for (const auto &hull : m_modernHulls) {
			const auto &position = hull.data[0], &axis = hull.data[1];
			if (fabsf(position[2] - level) > levelTolerance)
				continue;
			const Real range = clamp(axis[3] * reflectionRangeScale, minimumReflectionRange, maximumReflectionRange);
			const Real radius = std::hypot(axis[2], axis[3]) + range;
			// A contributing pixel is within R of the hull centre, and its reflection
			// moves less than 2*range, so only shoreline that close can reach it.
			const Real reach = reflectionReachScale * radius + margin;
			if (mask.Touches(
				(position[0] - reach) / MAP_XY_FACTOR + m_modernHeightBorder,
				(position[1] - reach) / MAP_XY_FACTOR + m_modernHeightBorder,
				(position[0] + reach) / MAP_XY_FACTOR + m_modernHeightBorder,
				(position[1] + reach) / MAP_XY_FACTOR + m_modernHeightBorder))
				m_modernLocalDiscs.push_back({position[0], position[1], radius + margin,
					reflectionRadiusScale * range + margin});
		}
}
#endif

// Render-only geometry keeps a complete analytic CPU fallback. Projected ocean interiors carry
// optional FFT displacement metadata in the unlit normal channel; every authored edge retains the
// same canonical analytic samples regardless of whether the GPU ocean field is available.
void WaterRenderObjClass::drawModernWaterPatch(const Vector3 points[4], Bool river, Real riverStart, Real riverEnd)
{
#if ZH_MODERN_WATER
	struct OpenSeaScope {
		IDirect3DDevice9 *device;
		OpenSeaScope(IDirect3DDevice9 *d) : device(d)
		{
			PosixWaterOpenSea(device, false);
		}
		~OpenSeaScope()
		{
			PosixWaterOpenSea(device, false);
		}
	} openSeaScope(DX8Wrapper::_Get_D3D_Device());
	m_modernOpticalLevel = points[0].Z;
	const float foamLevels[4]={points[0].Z,points[1].Z,points[2].Z,points[3].Z};
	m_modernFoamPlanar=WaterProjectedMesh::HasSingleLevel(foamLevels);
	Vector3 boundsMin = points[0], boundsMax = points[0];
	for (Int i = 1; i < 4; ++i) {
		boundsMin.X = min(boundsMin.X, points[i].X);
		boundsMin.Y = min(boundsMin.Y, points[i].Y);
		boundsMin.Z = min(boundsMin.Z, points[i].Z);
		boundsMax.X = max(boundsMax.X, points[i].X);
		boundsMax.Y = max(boundsMax.Y, points[i].Y);
		boundsMax.Z = max(boundsMax.Z, points[i].Z);
	}
	// The empty snapshot preserves the original bounds, projection and vertex bytes.
	Bool surfacePatch = FALSE;
#if ZH_VULKAN_WATER
	const AircraftWaterSurface::Snapshot &rotorSurface = AircraftEffects_waterSurface();
	uint64_t rotorTileMask=0;
	if (rotorSurface.count)
		surfacePatch=modernWaterRotorTouchesQuad(rotorSurface,points,&rotorTileMask,river);
	const bool impactPatch=!m_modernHeights.empty() && m_modernHeightWidth>1 && m_modernHeightHeight>1 && impactTouchesQuad(points);
	surfacePatch=surfacePatch || impactPatch;
	const uint64_t turnTileMask=river ? 0 : rotorTileMask&rotorSurface.turnTileMask;
	const Real rotorBound = surfacePatch ? AircraftWaterSurface::MaxDisplacement : 0.0f;
#else
	const Real rotorBound = 0.0f;
#endif
	const Real displacementBound = WaterSurfaceModel::MaxDisplacement + rotorBound;
	boundsMin.Z -= displacementBound;
	boundsMax.Z += displacementBound;
	if (!river) {
		boundsMin.X -= WaterFftGeometry::MaxHorizontalDisplacement;
		boundsMin.Y -= WaterFftGeometry::MaxHorizontalDisplacement;
		boundsMax.X += WaterFftGeometry::MaxHorizontalDisplacement;
		boundsMax.Y += WaterFftGeometry::MaxHorizontalDisplacement;
	}
	// Include all wave crests in culling; offscreen authored patches do not evaluate any modes.
	if (m_modernRenderCamera && m_modernRenderCamera->Cull_Box(AABoxClass((boundsMin + boundsMax) * 0.5f, (boundsMax - boundsMin) * 0.5f))) return;
#if ZH_VULKAN_WATER
			// A river can be the first visible patch. Resolve the map's source before
			// deciding whether an elevated, separate watercourse can receive its waves.
			if (m_waterMovement.Current() && river && !m_modernWaveSourceReady && !m_modernOpticalPolygons.empty()
				&& !m_modernOpticalPolygons.front().points.empty())
				modernWaterOpticalTexture(m_modernOpticalPolygons.front().points.front().z);
#endif
			const ModernOpticalTexture *oceanContext = NULL;
	if (!river && modernWaterOpticalTexture(m_modernOpticalLevel))
		for (size_t field = 0; field < m_modernOpticalTextures.size(); ++field)
			if (m_modernOpticalTextures[field].level == m_modernOpticalLevel) {
				oceanContext = &m_modernOpticalTextures[field];
				break;
			}
			const uint8_t *spectralSupport = oceanContext ? oceanContext->shoreContext.exposure.data() : NULL;
			Real waveExtent = oceanContext ? oceanContext->oceanExtent : 0;
#if ZH_VULKAN_WATER
			if (oceanContext && !oceanContext->waveSupport.empty()) {
				spectralSupport = oceanContext->waveSupport.data();
				waveExtent = max(waveExtent, oceanContext->waveExtent);
			}
#endif
			auto legacyGain = [&](Real x, Real y) {
#if ZH_VULKAN_WATER
				if (oceanContext && !oceanContext->localEnvelope.empty())
					return WaterLocalWaveField::SampleLegacyGain(oceanContext->localEnvelope, m_modernHeightWidth,
						m_modernHeightHeight,
						x / MAP_XY_FACTOR + m_modernHeightBorder, y / MAP_XY_FACTOR + m_modernHeightBorder, MAP_XY_FACTOR).value;
#endif
				return 1.0f;
			};
			const char *waveCageOption = getenv("ZH_WATER_WAVE_CAGES");
	const Bool waveCageAvailable = oceanContext && oceanContext->waveCage && WaterFftSampling::Enabled()
		&& (!waveCageOption || strcmp(waveCageOption, "0") != 0);
	const char *coastalCrestOption = getenv("ZH_WATER_COAST_CREST");
	const Bool coastalCrestEnabled = coastalCrestOption && strcmp(coastalCrestOption, "1") == 0;
	// Only actual exposed terrain coast in the analytic R0 region participates. No new
	// texture/resource or gameplay height is introduced; this reuses the uploaded field bytes.
	auto coastalCrestHeight = [&](Real x, Real y, Real offshore, Real depth, Real obstacle, Real damping) {
		if (!coastalCrestEnabled || !WaterCoastalCrest::Eligible(river, oceanContext != NULL, offshore)
			|| depth <= WaterShoreFoam::MinDepth) return 0.0f;
		const auto &field = oceanContext->shoreContext;
		if (field.coast.size() != oceanContext->ocean.size() || field.exposure.size() != field.coast.size()) return 0.0f;
		const Real gx = x / MAP_XY_FACTOR + m_modernHeightBorder, gy = y / MAP_XY_FACTOR + m_modernHeightBorder;
		const Real support = WaterSurfaceModel::SampleOffshore(field.coast.data(), m_modernHeightWidth, m_modernHeightHeight, gx, gy,
			MAP_XY_FACTOR).height;
		const Real exposure = WaterSurfaceModel::SampleOffshore(field.exposure.data(), m_modernHeightWidth, m_modernHeightHeight, gx,
			gy, MAP_XY_FACTOR).height;
		const Real encodedObstacle = WaterCoastalCrest::EncodeObstacle(obstacle);
		if (support <= 0 || exposure <= 0 || encodedObstacle - 0.5f / 255.0f <= damping) return 0.0f;
				return WaterCoastalCrest::Height(WaterShoreFoam::Evaluate(x, y, m_modernWaveTime).height,
					depth, support, exposure, encodedObstacle, damping) * legacyGain(x, y);
			};
	const Int cells = m_modernMeshCells, side = cells + 1;
	Int vertexCount = side * side;
	WaterSurfaceModel::Point corners[4];
	for (Int i = 0; i < 4; ++i) corners[i] = {points[i].X, points[i].Y, points[i].Z};
	const WaterSurfaceModel::Point camera = {m_modernCamera.X, m_modernCamera.Y, m_modernCamera.Z};
	WaterSurfaceModel::Point edges[4][WaterSurfaceModel::MeshCells + 1];
	for (Int i = 0; i <= cells; ++i) {
		const Real t = (Real) i / cells;
		edges[0][i] = WaterSurfaceModel::EdgePoint(corners[0], corners[1], t, camera);
		edges[1][i] = WaterSurfaceModel::EdgePoint(corners[1], corners[2], t, camera);
		edges[2][i] = WaterSurfaceModel::EdgePoint(corners[3], corners[2], t, camera);
		edges[3][i] = WaterSurfaceModel::EdgePoint(corners[0], corners[3], t, camera);
	}
	Real minX = points[0].X, maxX = minX, minY = points[0].Y, maxY = minY;
	for (Int i = 1; i < 4; ++i) {
		minX = min(minX, points[i].X);
		maxX = max(maxX, points[i].X);
		minY = min(minY, points[i].Y);
		maxY = max(maxY, points[i].Y);
	}
	m_modernPatchObstacles.clear();
	for (size_t i = 0; i < m_modernObstacles.size(); ++i) {
		const ModernWaterObstacle &o = m_modernObstacles[i];
		const Real reach = o.radius + 9.0f;
		if (o.position.X + reach >= minX && o.position.X - reach <= maxX && o.position.Y + reach >= minY
			&& o.position.Y - reach <= maxY) m_modernPatchObstacles.push_back(o);
	}
	m_modernObstacleIndex.Clear();
	m_modernObstacleInfluences.clear();
	if (oceanContext && oceanContext->oceanExtent > 0 && m_modernPatchObstacles.size() <= WaterObstacleIndex::Grid::MaxObstacles) {
		m_modernObstacleInfluences.reserve(m_modernPatchObstacles.size());
		for (const ModernWaterObstacle &o : m_modernPatchObstacles)
			m_modernObstacleInfluences.push_back({o.position.X, o.position.Y, o.radius});
		m_modernObstacleIndex.Build(m_modernObstacleInfluences, {minX, minY, maxX, maxY});
	}
	Real shadeR = TheWaterTransparency->m_standingWaterColor.red;
	Real shadeG = TheWaterTransparency->m_standingWaterColor.green;
	Real shadeB = TheWaterTransparency->m_standingWaterColor.blue;

	//If the water color is not overridden, use legacy lighting code.
	if ( shadeR == 1.0f && shadeG == 1.0f && shadeB == 1.0f)
	{
		shadeR = TheGlobalData->m_terrainAmbient[0].red;
		shadeG = TheGlobalData->m_terrainAmbient[0].green;
		shadeB = TheGlobalData->m_terrainAmbient[0].blue;

		//Add in diffuse lighting from each terrain light
		for (Int lightIndex = 0; lightIndex < TheGlobalData->m_numGlobalLights; lightIndex++)
		{
			if (-TheGlobalData->m_terrainLightPos[lightIndex].z > 0)
			{
				shadeR += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].red;
				shadeG += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].green;
				shadeB += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].blue;
			}
		}

		//Get water material colors
		Real waterShadeR = (m_settings[m_tod].waterDiffuse & 0xff) / 255.0f;
		Real waterShadeG = ((m_settings[m_tod].waterDiffuse >> 8) & 0xff) / 255.0f;
		Real waterShadeB = ((m_settings[m_tod].waterDiffuse >> 16) & 0xff) / 255.0f;

		shadeR = shadeR * waterShadeR * 255.0f;
		shadeG = shadeG * waterShadeG * 255.0f;
		shadeB = shadeB * waterShadeB * 255.0f;
	}
	else
	{
		shadeR = shadeR * 255.0f;
		shadeG = shadeG * 255.0f;
		shadeB = shadeB * 255.0f;

		if (shadeR == 0 && shadeG == 0 && shadeB == 0)
		{
			//special case where we disable lighting
			shadeR = 255;
			shadeG = 255;
			shadeB = 255;
		}
	}

	Int diffuse = REAL_TO_INT(shadeB) | (REAL_TO_INT(shadeG) << 8) | (REAL_TO_INT(shadeR) << 16);

	//Keep diffuse from lighting calculations but substitute custom alpha
	diffuse |= m_settings[m_tod].waterDiffuse & 0xff000000; //copy alpha/opacity from ini setting

	WaterProjectedMesh::Mesh projectedMesh;
			const WaterProjectedMesh::Mesh *preparedMesh = &projectedMesh;
#if ZH_VULKAN_WATER
			WaterPreparedMeshCache::Cache::View preparedView;
            bool staticBaseEligible=false;
            std::shared_ptr<const WaterProjectedMesh::Mesh> projectedBaseMesh;
            WaterBowRefinement::Edit rotorEdit;
            static thread_local WaterRotorPreparedReuse::Cache rotorPreparedCache;
            WaterRotorPreparedReuse::Key rotorPreparedKey;
            WaterRotorPreparedReuse::Result rotorPreparedResult, rotorPreparedStored;
            WaterBowRefinement::Stats rotorPreparedStats;
            size_t rotorRefinedVertices=0,rotorRefinedTriangles=0;
            bool rotorPreparedEligible=false;
            const char *reuseOption=std::getenv("ZH_WATER_ROTOR_PREPARED_REUSE");
            const bool rotorPreparedEnabled=!reuseOption || std::strcmp(reuseOption,"0")!=0;
            const char *verifyOption=std::getenv("ZH_WATER_ROTOR_PREPARED_VERIFY");
            const bool rotorPreparedVerify=verifyOption && std::strcmp(verifyOption,"1")==0;
            const char *traceOption=std::getenv("ZH_WATER_ROTOR_PREPARED_TRACE");
            const bool rotorPreparedTrace=traceOption && std::strcmp(traceOption,"1")==0;
#endif
			WaterFftGeometry::SeamFade fftSeam;
			const double profileMeshStart = (m_modernProfileEnabled
				|| m_modernMotionProfileEnabled) ? modernWaterProfileMilliseconds() : 0;
			if (m_modernMotionProfileEnabled)
				++m_modernMotionGeometry.patches;
			if (m_modernProfileEnabled) {
		++m_modernProfile.patches;
		m_modernProfile.patchObstacles += m_modernPatchObstacles.size();
	}
	Bool projected = FALSE;
	const float levels[4] = {points[0].Z, points[1].Z, points[2].Z, points[3].Z};
			// Homography is defined on one plane. Authored sloped patches retain every original Z.
			if (!river && oceanContext && waveExtent > 0 && m_modernRenderCamera
				&& WaterProjectedMesh::HasSingleLevel(levels)) {
				WaterProjectedMesh::Projection projection;
		Matrix3D view;
		m_modernRenderCamera->Get_View_Matrix(&view);
		const Matrix4x4 &clip = m_modernRenderCamera->Get_Projection_Matrix();
		for (Int row = 0; row < 3; ++row) {
			const Int clipRow = row == 2 ? 3 : row;
			for (Int column = 0; column < 2; ++column) {
				projection.matrix[row * 3 + column] = 0;
				for (Int k = 0; k < 3; ++k) projection.matrix[row * 3 + column] += double(clip[clipRow][k]) * view[k][column];
			}
			projection.matrix[row * 3 + 2] = clip[clipRow][3];
			for (Int k = 0; k < 3; ++k) projection.matrix[row * 3 + 2] += double(clip[clipRow][k]) * (double(view[k][2]) * points[0].Z + view[k][3]);
		}
		projection.depth = {-double(view[2][0]), -double(view[2][1]), -double(view[2][2]) * points[0].Z - view[2][3]};
		Real nearDistance, farDistance;
		m_modernRenderCamera->Get_Clip_Planes(nearDistance, farDistance);
		projection.nearDistance = max(0.01f, nearDistance);
		projection.farDistance = farDistance + displacementBound;
		const Real separation = fabsf(m_modernCamera.Z - points[0].Z);
		projection.margin = clamp(4.0f * displacementBound / max(separation, 1.0f), 0.12f, 0.8f);
		WaterProjectedMesh::Point polygon[4];
		for (Int i = 0; i < 4; ++i) polygon[i] = {points[i].X, points[i].Y};
		std::vector<WaterProjectedMesh::BoundaryKnot> boundaryKnots;
		boundaryKnots.reserve(4 * (cells + 1));
		for (Int edge = 0; edge < 4; ++edge) {
			WaterSurfaceModel::Point a = corners[edge], b = corners[(edge + 1) % 4];
			if (a.x > b.x || (a.x == b.x && a.y > b.y)) {
				const WaterSurfaceModel::Point swap = a;
				a = b;
				b = swap;
			}
			const double dx = double(b.x) - a.x, dy = double(b.y) - a.y, len2 = dx * dx + dy * dy;
			if (len2 < 1e-12) continue;
			WaterSurfaceModel::Point knot[WaterSurfaceModel::MeshCells + 1];
			for (Int i = 0; i <= cells; ++i) knot[i] = WaterSurfaceModel::EdgePoint(a, b, Real(i) / cells, camera);
			for (Int i = 1; i < cells; i += 2) {
				knot[i].x = WaterSurfaceModel::MorphCoordinate(knot[i].x, knot[i - 1].x, knot[i + 1].x, m_modernMeshMorph);
				knot[i].y = WaterSurfaceModel::MorphCoordinate(knot[i].y, knot[i - 1].y, knot[i + 1].y, m_modernMeshMorph);
			}
			for (Int i = 0; i <= cells; ++i) {
				const double t = ((knot[i].x - a.x) * dx + (knot[i].y - a.y) * dy) / len2;
				// Use the authored straight XY edge for clipping; retain the exact float knot in
				// the final vertex. The difference is at most float interpolation roundoff.
				boundaryKnots.push_back({{a.x + dx * t, a.y + dy * t}, edge, i, t});
			}
		}
		Bool built=FALSE;
		if (separation > displacementBound*2 && projection.Prepare()) {
#if ZH_VULKAN_WATER
			bool reused=false;
			built=m_modernTopologyCache.Build(polygon,projection,{m_modernProjectedColumns,m_modernProjectedRows},
						projectedMesh, m_modernProjectedBudget, boundaryKnots, &reused,
						m_modernMotionProfileEnabled ? &m_modernMotionTopology : nullptr,&projectedBaseMesh);
					if (m_modernProfileEnabled) {
				if (reused) ++m_modernProfile.topologyHits; else ++m_modernProfile.topologyMisses;
			}
#else
			built=WaterProjectedMesh::Build(polygon,projection,{m_modernProjectedColumns,m_modernProjectedRows},
				projectedMesh,m_modernProjectedBudget,boundaryKnots);
#endif
		}
		if (built) {
			projected = TRUE;
			vertexCount = (Int) projectedMesh.vertices.size();
					if (m_modernMotionProfileEnabled) {
						m_modernMotionGeometry.baseVertices += projectedMesh.vertices.size();
						m_modernMotionGeometry.baseTriangles += projectedMesh.indices.size() / 3;
					}
					fftSeam.Prepare(polygon, projection, {m_modernProjectedColumns, m_modernProjectedRows});
					// Optional bow detail only replaces fresh interior triangles. The same submitted
					// contact contours drive the shader packet and its projected geometric demand.
					// Explicit wave opt-outs must also omit work for their absent displacement field.
					const double motionRefineStart = m_modernMotionProfileEnabled ? modernWaterProfileMilliseconds() : 0;
					if (WaterFftSampling::Enabled() && WaterVesselWaves::Enabled()) {
				WaterBowRefinement::View bowView;
				bowView.projection = projection;
				bowView.resolution = {m_modernProjectedColumns, m_modernProjectedRows};
				bowView.width = m_modernProjectedWidth;
				bowView.height = m_modernProjectedHeight;
				for (Int row = 0; row < 3; ++row) {
					bowView.verticalClip[row] = 0;
					const Int clipRow = row == 2 ? 3 : row;
					for (Int k = 0; k < 3; ++k) bowView.verticalClip[row] += double(clip[clipRow][k]) * view[k][2];
				}
				const auto patchKey = WaterBowRefinement::MakePatchKey(polygon, points[0].Z, m_modernBowPatchOwner, m_modernBowPatchPart);
				auto prepareBow = [&](const WaterBowRefinement::Bow &bow, WaterBowRefinement::Prepared &prepared) {
					const auto offshore = WaterSurfaceModel::SampleOffshore(oceanContext->ocean.data(), m_modernHeightWidth, m_modernHeightHeight,
					Real(bow.centre.x) / MAP_XY_FACTOR + m_modernHeightBorder,
						Real(bow.centre.y) / MAP_XY_FACTOR + m_modernHeightBorder, MAP_XY_FACTOR);
					Real terrainDepth = 0;
					const Real damping = modernWaterDamping(Real(bow.centre.x), Real(bow.centre.y), points[0].Z, offshore.height, NULL,
						&terrainDepth, NULL, NULL, NULL, TRUE);
							const Real exposure = WaterSurfaceModel::SampleOffshore(spectralSupport,
								m_modernHeightWidth, m_modernHeightHeight, Real(bow.centre.x) / MAP_XY_FACTOR + m_modernHeightBorder,
								Real(bow.centre.y) / MAP_XY_FACTOR + m_modernHeightBorder, MAP_XY_FACTOR).height;
							// A/B experiment only: refinement budgets follow the same D envelope as exported vertices.
							const Real fftDamping =
#if ZH_VULKAN_WATER
                                m_modernOneMediumWind && !m_modernMediumDepth.depth.empty()
								&& modernWaterMediumApplies(points[0].Z, river) ? damping :
#endif
                                WaterFftGeometry::SafeDamping(damping, terrainDepth);
							const Real amplitude = fftSeam.Weight(bow.centre, exposure) * fftDamping;
					return WaterBowRefinement::PrepareBow(bow, bowView, prepared, amplitude);
				};
				std::vector<size_t> hullOrder;
				hullOrder.reserve(m_modernHulls.size());
				for (size_t i = 0; i < m_modernHulls.size(); ++i) hullOrder.push_back(i);
				std::sort(hullOrder.begin(), hullOrder.end(), [&](size_t a, size_t b) {
					return m_modernHullObjectIDs[a] < m_modernHullObjectIDs[b];
				});
				for (size_t i : hullOrder) {
					WaterBowRefinement::Bow bow;
					WaterBowRefinement::Prepared prepared;
					const auto &contact = i < m_modernContactHulls.size() ? m_modernContactHulls[i] : m_modernHulls[i];
					if (!WaterBowRefinement::MakeBow(m_modernHullObjectIDs[i], m_modernHulls[i], contact, points[0].Z, bow) ||
					!prepareBow(bow, prepared) || prepared.heightGate <= 0 || prepared.desiredDepth <= 0) continue;
					if (prepared.cell.x < - WaterBowRefinement::WindowRadius || prepared.cell.y < - WaterBowRefinement::WindowRadius ||
					prepared.cell.x > m_modernProjectedColumns + WaterBowRefinement::WindowRadius ||
					prepared.cell.y > m_modernProjectedRows + WaterBowRefinement::WindowRadius) continue;
					if (!WaterBowRefinement::HasRefinableDemand(projectedMesh, bowView, polygon, prepared)) continue;
					if (!m_modernBowAdmissions.Request(patchKey, bow, m_modernProjectedBudget)) ++m_modernBowDenied;
				}
				std::vector<WaterBowRefinement::Active> active;
				active.reserve(WaterBowRefinement::MaxRegions);
				for (const auto &slot : m_modernBowAdmissions.Slots()) if (slot.occupied && slot.patch == patchKey && slot.amount > 0) {
					WaterBowRefinement::Prepared prepared;
					if (prepareBow(slot.bow, prepared)) active.push_back({prepared, slot.amount});
				}
				WaterBowRefinement::Stats bowStats;
				const size_t bowBudget = min(size_t(65535), m_modernProjectedBudget + active.size() * WaterBowRefinement::RegionVertices);
				WaterBowRefinement::Refine(projectedMesh, bowView, polygon, active, bowBudget, bowStats,
				WaterBowRefinement::MaxAddedVertices - m_modernBowVertices, WaterBowRefinement::MaxAddedTriangles - m_modernBowTriangles);
				m_modernBowVertices += bowStats.addedVertices;
				m_modernBowTriangles += bowStats.addedTriangles;
				m_modernBowRegions += bowStats.regions;
				m_modernBowRejected += bowStats.rejected ? 1 : 0;
			}
#if ZH_VULKAN_WATER
                staticBaseEligible=projectedBaseMesh && projectedBaseMesh->vertices.size()==projectedMesh.vertices.size();
				// The persisted wet tiles, rather than the moving aircraft, own this detail.
				// Reuse the bounded red/green interior replacement: bow detail already in
				// this mesh is retained, and all authored collars keep their exact topology.
				if (surfacePatch && m_modernRotorRegions<WaterBowRefinement::MaxRegions
					&& m_modernRotorVertices<WaterBowRefinement::MaxAddedVertices
					&& m_modernRotorTriangles<WaterBowRefinement::MaxAddedTriangles
					&& m_modernRotorProbes<WaterBowRefinement::MaxRegions*2) {
					WaterBowRefinement::View rotorView;
					rotorView.projection=projection;
					rotorView.resolution={m_modernProjectedColumns,m_modernProjectedRows};
					rotorView.width=m_modernProjectedWidth;rotorView.height=m_modernProjectedHeight;
					for (Int row=0;row<3;++row) {
						const Int clipRow=row==2?3:row;
						for (Int k=0;k<3;++k) rotorView.verticalClip[row]+=double(clip[clipRow][k])*view[k][2];
					}
					struct RotorDetail { WaterBowRefinement::Prepared prepared; float peak; unsigned tile; };
					std::vector<RotorDetail> detail;
					detail.reserve(rotorSurface.count);
					for (unsigned i=0;i<rotorSurface.count;++i) {
						if (!(rotorTileMask&(uint64_t(1)<<i))) continue;
						const auto &tile=rotorSurface.tiles[i];
						const Real x=tile.tileX*AircraftWaterSurface::TileWidth,y=tile.tileY*AircraftWaterSurface::TileWidth;
						const float peak=tile.peakMagnitude;
						const unsigned sample=tile.peakCell;
						if (peak<=.001f) continue;
						WaterBowRefinement::Bow region;
						region.id=i;region.level=tile.level;region.forward={1,0};
						region.origin={x+(sample%AircraftWaterSurface::TileCells+.5f)*AircraftWaterSurface::CellSpacing,
							y+(sample/AircraftWaterSurface::TileCells+.5f)*AircraftWaterSurface::CellSpacing};
						region.centre=region.hullCentre=region.origin;
						// Density follows the physical pressure/wave feature, rather than the
						// solver's storage cells. PrepareBow's local projection Jacobian asks
						// for detail only above .555*sigma cell spacing (three samples across
						// the Gaussian's half-height width). Stock rotor sigma is >=31.9;
						// the ordinary 10-15-unit player mesh therefore keeps its topology.
						region.sigmaAlong=region.sigmaAcross=tile.featureWidth;
						region.amplitude=peak;region.moving=1;region.reach=AircraftWaterSurface::TileWidth*2;
						WaterBowRefinement::Prepared prepared;
						if (!WaterBowRefinement::PrepareBow(region,rotorView,prepared)) continue;
						if (prepared.desiredDepth<=0) continue; // No mesh scan, refinement or cache churn.
						// Visibility follows the signed field's actual extremum, rather than a
						// vessel's displaced crest probe nine units in front of its anchor.
						const double *m=projection.matrix;
						const double w=m[6]*region.origin.x+m[7]*region.origin.y+m[8];
						const double dx=(rotorView.verticalClip[0]-prepared.screen.x*rotorView.verticalClip[2])/w*rotorView.width*.5;
						const double dy=(rotorView.verticalClip[1]-prepared.screen.y*rotorView.verticalClip[2])/w*rotorView.height*.5;
						prepared.heightGate=WaterBowRefinement::Smooth(.25,1,std::hypot(dx,dy)*peak);
						// Subpixel tails have no refinable demand. Do not let their
						// cheap rejection consume the frame's shared mesh-probe budget.
						if (prepared.heightGate<=0) continue;
						if (prepared.cell.x < -WaterBowRefinement::WindowRadius || prepared.cell.y < -WaterBowRefinement::WindowRadius
							|| prepared.cell.x > m_modernProjectedColumns+WaterBowRefinement::WindowRadius
							|| prepared.cell.y > m_modernProjectedRows+WaterBowRefinement::WindowRadius) continue;
						detail.push_back({prepared,peak,i});
					}
					std::sort(detail.begin(),detail.end(),[](const RotorDetail &a,const RotorDetail &b) {
						const double x=a.peak*a.prepared.heightGate,y=b.peak*b.prepared.heightGate;
						return x!=y ? x>y : a.tile<b.tile;
					});
					if (!detail.empty()) {
                        bool collectionReused=false;
                        const WaterBowRefinement::CollectionIndex *rotorIndex=nullptr;
                        bool indexAllocationAccepted=true;
                        if(staticBaseEligible) indexAllocationAccepted=OptionalAllocation::Try<ErrorCode, ERROR_OUT_OF_MEMORY>([&] {
                            rotorIndex=m_modernRotorCollection.Acquire(projectedBaseMesh,projectedMesh,rotorView,polygon,&collectionReused);
                            return true;
                        });
                        const bool rotorInputProven=staticBaseEligible && rotorIndex;
                        std::unique_ptr<WaterBowRefinement::CollectionIndex> freshIndex;
                        if(indexAllocationAccepted && !rotorIndex) OptionalAllocation::Try<ErrorCode, ERROR_OUT_OF_MEMORY>([&] {
                            freshIndex.reset(new WaterBowRefinement::CollectionIndex(projectedMesh,rotorView,polygon));
                            rotorIndex=freshIndex.get();
                            return true;
                        });
                        // A refused optional index uses Collect's original scalar extraction.
                        if(m_modernMotionProfileEnabled) {
                            if(collectionReused) ++m_modernMotionGeometry.collectionHits;
                            else ++m_modernMotionGeometry.collectionMisses;
                        }
						std::vector<WaterBowRefinement::Active> active;
						for (const auto &candidate:detail) {
							bool covered=false;
							for (const auto &a:active) if (std::hypot(a.prepared.cell.x-candidate.prepared.cell.x,
								a.prepared.cell.y-candidate.prepared.cell.y)<WaterBowRefinement::CoreRadius) covered=true;
							if (covered) continue;
							// Bound local eligibility probes independently of the tile count.
							if (m_modernRotorProbes>=WaterBowRefinement::MaxRegions*2) break;
							++m_modernRotorProbes;
							if (WaterBowRefinement::HasRefinableDemand(projectedMesh,rotorView,polygon,candidate.prepared,rotorIndex))
								active.push_back({candidate.prepared,1});
							if (active.size()+m_modernRotorRegions==WaterBowRefinement::MaxRegions) break;
						}
						WaterBowRefinement::Stats stats;
                        const size_t planHits=m_modernRotorSubdivision.Hits(),planMisses=m_modernRotorSubdivision.Misses();
                        const size_t budget=min(size_t(65535),projectedMesh.vertices.size()
                            +active.size()*WaterBowRefinement::RegionVertices);
                        // Selection, ranking, overlap rejection and probe consumption remain live.
                        // Only exact effective geometry inputs below authorize a completed result.
                        if(rotorPreparedEnabled && rotorInputProven && !m_modernMotionFrozen && m_modernHulls.empty()
                            && rotorPreparedKey.Active(active)) {
                            auto &key=rotorPreparedKey;
                            key.View(rotorView,polygon);
                            key.Integer(budget);key.Integer(m_modernProjectedBudget);
                            key.Integer(m_modernRotorVertices);key.Integer(m_modernRotorTriangles);
                            key.Integer(m_modernRotorRegions);key.Integer(m_modernRotorProbes);
                            key.Pointer(oceanContext);key.Pointer(m_modernHeights.data());key.Pointer(oceanContext->waveCageSupport.data());
                            key.Integer(m_modernShoreRevision);key.Integer(m_modernHeightWidth);key.Integer(m_modernHeightHeight);
                            key.Integer(m_modernHeightBorder);key.Scalar(MAP_XY_FACTOR);key.Scalar(MAP_HEIGHT_SCALE);
                            key.Scalar(points[0].Z);key.Scalar(displacementBound+.01f);
                            key.Scalar(WaterFftGeometry::MaxHorizontalDisplacement+.01f);
                            key.Scalar(m_modernCamera.X);key.Scalar(m_modernCamera.Y);key.Scalar(m_modernCamera.Z);
                            const bool cull=m_modernCamera.Z>points[0].Z+displacementBound+.01f &&
                                WaterTerrainCulling::CameraAboveTerrain(m_modernHeights.data(),m_modernHeightWidth,m_modernHeightHeight,
                                    m_modernHeightBorder,MAP_XY_FACTOR,MAP_HEIGHT_SCALE,m_modernCamera.X,m_modernCamera.Y,m_modernCamera.Z);
                            key.Integer(cull);key.Integer(waveCageAvailable);key.Integer(surfacePatch);
                            key.Integer(m_modernClean);key.Integer(m_modernShared);key.Integer(m_modernOneMediumWind);
                            key.Integer(m_renderingMirror);key.Integer(m_modernMeshCells);key.Scalar(m_modernMeshMorph);
                            rotorPreparedEligible=key.Valid();
                            if(rotorPreparedEligible) rotorPreparedResult=rotorPreparedCache.Find(projectedBaseMesh,key);
                        }
                        if(rotorPreparedResult && !rotorPreparedVerify) {
                            stats=rotorPreparedResult.stats;
                            rotorRefinedVertices=rotorPreparedResult.refinedVertices;
                            rotorRefinedTriangles=rotorPreparedResult.refinedTriangles;
                        } else {
                            WaterBowRefinement::Refine(projectedMesh,rotorView,polygon,active,budget,stats,
                                WaterBowRefinement::MaxAddedVertices-m_modernRotorVertices,
                                WaterBowRefinement::MaxAddedTriangles-m_modernRotorTriangles,rotorIndex,&rotorEdit,&m_modernRotorSubdivision);
                            rotorRefinedVertices=projectedMesh.vertices.size();rotorRefinedTriangles=projectedMesh.indices.size()/3;
                        }
                        rotorPreparedStats=stats;
                        if(m_modernMotionProfileEnabled) {
                            m_modernMotionGeometry.refinePlanHits+=m_modernRotorSubdivision.Hits()-planHits;
                            m_modernMotionGeometry.refinePlanMisses+=m_modernRotorSubdivision.Misses()-planMisses;
                        }
						m_modernRotorVertices+=stats.addedVertices;
						m_modernRotorTriangles+=stats.addedTriangles;
						m_modernRotorRegions+=stats.regions;
					}
				}
#endif
					if (m_modernMotionProfileEnabled) {
						m_modernMotionGeometry.refine += modernWaterProfileMilliseconds() - motionRefineStart;
#if ZH_VULKAN_WATER
                        m_modernMotionGeometry.refinedVertices += rotorPreparedResult && !rotorPreparedVerify ? rotorRefinedVertices : projectedMesh.vertices.size();
                        m_modernMotionGeometry.refinedTriangles += rotorPreparedResult && !rotorPreparedVerify ? rotorRefinedTriangles : projectedMesh.indices.size()/3;
#else
                        m_modernMotionGeometry.refinedVertices += projectedMesh.vertices.size();
                        m_modernMotionGeometry.refinedTriangles += projectedMesh.indices.size()/3;
#endif
					}
					// Terrain rejection and rest-waterline clipping depend on the complete refined
			// mesh and static optical fields. Bow admission/refinement above stays live.
#if ZH_VULKAN_WATER
            if(rotorPreparedResult && !rotorPreparedVerify) {
                preparedMesh=rotorPreparedResult.mesh.get();
                if(m_modernProfileEnabled) ++m_modernProfile.preparedHits;
            } else {
#endif
			const Bool cullTerrain=(m_modernCamera.Z > points[0].Z + displacementBound + 0.01f &&
				WaterTerrainCulling::CameraAboveTerrain(
					m_modernHeights.data(), m_modernHeightWidth, m_modernHeightHeight,
					m_modernHeightBorder, MAP_XY_FACTOR, MAP_HEIGHT_SCALE,
					m_modernCamera.X, m_modernCamera.Y, m_modernCamera.Z));
					WaterTerrainCulling::WetNodeCache *terrainProofCache = nullptr;
#if ZH_VULKAN_WATER
					terrainProofCache = &m_modernTerrainProofCache;
#endif
					const auto restDepth = [&](const WaterProjectedMesh::Point &p) {
                        return points[0].Z - WaterWaveCage::Height(m_modernHeights.data(),
                            m_modernHeightWidth,m_modernHeightHeight,m_modernHeightBorder,
                            MAP_XY_FACTOR,MAP_HEIGHT_SCALE,float(p.x),float(p.y));
                    };
#if ZH_VULKAN_WATER
                    WaterPreparedMeshCache::StaticCache::View staticPreparation;
                    if(staticBaseEligible && !rotorEdit.removed.empty()) {
                        WaterPreparedMeshCache::StaticCache::Key key;
                        key.heights=m_modernHeights.data();key.support=oceanContext->waveCageSupport.data();
                        key.generation=m_modernShoreRevision;key.width=m_modernHeightWidth;key.height=m_modernHeightHeight;
                        key.border=m_modernHeightBorder;key.spacing=MAP_XY_FACTOR;key.heightScale=MAP_HEIGHT_SCALE;
                        key.level=points[0].Z;key.verticalBound=displacementBound+.01f;
                        key.horizontalBound=WaterFftGeometry::MaxHorizontalDisplacement+.01f;
                        OptionalAllocation::Try<ErrorCode, ERROR_OUT_OF_MEMORY>([&] {
                            staticPreparation=m_modernStaticPreparation.Prepare(projectedBaseMesh,key);
                            return true;
                        });
                    }
#endif
                    auto prepareSurface = [&](WaterProjectedMesh::Mesh &mesh) {
                        std::vector<unsigned> vertexSources;
#if ZH_VULKAN_WATER
                        bool useStatic=staticPreparation && &mesh==&projectedMesh;
                        // Source IDs are optional, but must be available before cull compaction
                        // changes vertex numbering. Disable both reuse stages if reservation fails.
                        if(useStatic && cullTerrain && !OptionalAllocation::Try<ErrorCode, ERROR_OUT_OF_MEMORY>([&] {
                            vertexSources.reserve(mesh.vertices.size());return true;
                        })) useStatic=false;
#endif
                        const double motionCullStart = m_modernMotionProfileEnabled ? modernWaterProfileMilliseconds() : 0;
						if (cullTerrain)
				{
                            WaterTerrainCulling::StaticPreparation cullPreparation;
#if ZH_VULKAN_WATER
                            cullPreparation.proofs=useStatic?staticPreparation.triangles:nullptr;
                            cullPreparation.removed=useStatic?&rotorEdit.removed:nullptr;
                            cullPreparation.replacementIndex=rotorEdit.replacementIndex;
                            cullPreparation.vertexSources=useStatic?&vertexSources:nullptr;
                            cullPreparation.profile=m_modernMotionProfileEnabled?&m_modernMotionGeometry.cullCache:nullptr;
#endif
                            WaterTerrainCulling::CullDryTriangles(
								mesh, m_modernHeights.data(), m_modernHeightWidth, m_modernHeightHeight,
								m_modernHeightBorder, MAP_XY_FACTOR, MAP_HEIGHT_SCALE, points[0].Z,
								displacementBound + 0.01f,
								WaterFftGeometry::MaxHorizontalDisplacement + 0.01f, terrainProofCache,&cullPreparation);
						}

						if (m_modernMotionProfileEnabled)
							m_modernMotionGeometry.cull += modernWaterProfileMilliseconds() - motionCullStart;
						const double motionClipStart = m_modernMotionProfileEnabled ? modernWaterProfileMilliseconds() : 0;

						if (waveCageAvailable)
				{
					const auto supported = [&](const WaterProjectedMesh::Point &p)
					{
						return WaterSurfaceModel::SampleOffshore(
							oceanContext->waveCageSupport.data(), m_modernHeightWidth, m_modernHeightHeight,
							float(p.x) / MAP_XY_FACTOR + m_modernHeightBorder,
							float(p.y) / MAP_XY_FACTOR + m_modernHeightBorder, MAP_XY_FACTOR).height > 0.0f;
					};

					// Split only supported interior triangles at the rest waterline. The helper
					// retains authored seams and leaves the original mesh intact if its budget fails.
                    WaterWaveCageMesh::StaticPreparation shorePreparation;
#if ZH_VULKAN_WATER
                    shorePreparation.vertices=useStatic?staticPreparation.vertices:nullptr;
                    shorePreparation.vertexSources=useStatic?&vertexSources:nullptr;
                    shorePreparation.edges=useStatic?staticPreparation.edges:nullptr;
                    shorePreparation.profile=m_modernMotionProfileEnabled?&m_modernMotionGeometry.shoreCache:nullptr;
#endif
                    WaterWaveCageMesh::ClipRestWaterline(mesh,restDepth,supported,65535,&shorePreparation);
				}

						if (m_modernMotionProfileEnabled)
							m_modernMotionGeometry.shoreClip += modernWaterProfileMilliseconds() - motionClipStart;
						const double motionCompactStart = m_modernMotionProfileEnabled ? modernWaterProfileMilliseconds() : 0;
						// Waterline clipping also leaves unreferenced dry vertices behind.
				WaterTerrainCulling::CompactVertices(mesh);
						if (m_modernMotionProfileEnabled)
							m_modernMotionGeometry.compact += modernWaterProfileMilliseconds() - motionCompactStart;
					};
#if ZH_VULKAN_WATER
            bool reused=false;
                    if(staticPreparation && !m_modernMotionFrozen) {
                        // Moving rotor morphs miss the whole-mesh cache. Static proofs
                        // already share its immutable work; keep this result in the draw's
                        // own mesh. Frozen/static draws retain the pinned cache path.
                        const double directStart=m_modernMotionProfileEnabled?modernWaterProfileMilliseconds():0;
                        prepareSurface(projectedMesh);
                        if(m_modernMotionProfileEnabled) {
                            m_modernMotionPrepared.computeMs+=modernWaterProfileMilliseconds()-directStart;
                            ++m_modernMotionPrepared.direct;
                        }
                    } else {
                    preparedView = m_modernPreparedMeshCache.ProcessView(projectedMesh, points[0].Z, cullTerrain,
						waveCageAvailable, prepareSurface, &reused, m_modernMotionProfileEnabled ? &m_modernMotionPrepared : nullptr,
						surfacePatch ? 1u : 0u);
					preparedMesh = &preparedView.Get();
                    }
					if (m_modernProfileEnabled) {
				if (reused) ++m_modernProfile.preparedHits; else ++m_modernProfile.preparedMisses;
			}
#else
			prepareSurface(projectedMesh);
#endif
#if ZH_VULKAN_WATER
            }
            if(rotorPreparedEligible) {
                bool equal=true;
                if(rotorPreparedResult && rotorPreparedVerify) {
                    equal=WaterRotorPreparedReuse::SameMesh(*preparedMesh,*rotorPreparedResult.mesh) &&
                        rotorPreparedStats.addedVertices==rotorPreparedResult.stats.addedVertices &&
                        rotorPreparedStats.addedTriangles==rotorPreparedResult.stats.addedTriangles &&
                        rotorPreparedStats.regions==rotorPreparedResult.stats.regions &&
                        rotorPreparedStats.sourceTriangles==rotorPreparedResult.stats.sourceTriangles &&
                        rotorPreparedStats.rejected==rotorPreparedResult.stats.rejected;
                    if(!equal) rotorPreparedCache.Clear();
                } else if(!rotorPreparedResult && preparedMesh==&projectedMesh) {
                    // Only transfer a draw-owned mesh. A borrowed prepared-cache view already
                    // has an owner and is left alone; no optional full-mesh clone is required.
                    rotorPreparedStored=rotorPreparedCache.StoreOwned(projectedBaseMesh,rotorPreparedKey,
                        projectedMesh,rotorPreparedStats,rotorRefinedVertices,rotorRefinedTriangles);
                    if(rotorPreparedStored) preparedMesh=rotorPreparedStored.mesh.get();
                }
                if(rotorPreparedTrace || rotorPreparedVerify) std::fprintf(stderr,
                    "water-rotor-prepared: key=%llu mesh=%llu words=%zu hit=%u skipped=%u verified=%u equal=%u probes=%zu regions=%zu vertices=%zu triangles=%zu bytes=%zu stored=%u\n",
                    (unsigned long long)rotorPreparedKey.Digest(),(unsigned long long)WaterRotorPreparedReuse::MeshDigest(*preparedMesh),rotorPreparedKey.WordCount(),unsigned(bool(rotorPreparedResult)),
                    unsigned(bool(rotorPreparedResult)&&!rotorPreparedVerify),unsigned(bool(rotorPreparedResult)&&rotorPreparedVerify),unsigned(equal),
                    m_modernRotorProbes,m_modernRotorRegions,preparedMesh->vertices.size(),preparedMesh->indices.size()/3,rotorPreparedCache.Bytes(),unsigned(bool(rotorPreparedStored)));
            }
#endif
					if (m_modernMotionProfileEnabled) {
						m_modernMotionGeometry.preparedVertices += preparedMesh->vertices.size();
						m_modernMotionGeometry.preparedTriangles += preparedMesh->indices.size() / 3;
					}
					vertexCount = (Int) preparedMesh->vertices.size();
					m_modernProjectedVertices += vertexCount;
					m_modernProjectedTriangles += preparedMesh->indices.size() / 3;
				} else ++m_modernProjectedFallbacks; // Retain complete original coverage if projection is singular.
	}

			if (m_modernProfileEnabled || m_modernMotionProfileEnabled) {
				const double elapsed = modernWaterProfileMilliseconds() - profileMeshStart;
				if (m_modernProfileEnabled)
					m_modernProfile.mesh += elapsed;
				if (m_modernMotionProfileEnabled)
					m_modernMotionGeometry.mesh += elapsed;
			}
			// The view pins immutable cached buffers if shader setup refreshes terrain and
			// clears the cache. Fill and index submission copy them into draw buffers.
			const WaterProjectedMesh::Mesh &drawMesh = *preparedMesh;
			if (projected && drawMesh.indices.empty())
				return;
			if (!projected) m_modernRetainedVertices += vertexCount;
#if ZH_VULKAN_WATER
	if (!projected && !river && surfacePatch)
		surfacePatch=impactPatch || turnTileMask || modernWaterRotorTouchesQuad(rotorSurface,points,NULL,true);
#endif
	const Bool waveCage = projected && waveCageAvailable;
	DynamicVBAccessClass vertices(BUFFER_TYPE_DYNAMIC_DX8, dynamic_fvf_type, vertexCount);
	Bool statePreparedBeforeFill=FALSE;
	Bool turnFlow=FALSE;
#if ZH_VULKAN_WATER
	if (projected && turnTileMask && WaterFftSampling::Enabled()) {
		const char *option=std::getenv("ZH_WATER_TURN_FFT");
		turnFlow=!option || std::strcmp(option,"0")!=0;
	}
	// Acquire actual resources and the generated FFT vertex program before omitting
	// any analytic heights. A failed preparation keeps the complete CPU fallback.
	struct PreparedFftScope {
		IDirect3DDevice9 *device;
		uint64_t token=0;
		~PreparedFftScope() { if (token) PosixWaterFftEnd(device,token); }
	} preparedFft{DX8Wrapper::_Get_D3D_Device()};
	if (projected && !river && preparedFft.device) {
		const double begin=m_modernProfileEnabled?modernWaterProfileMilliseconds():0;
		Matrix3D transform(1);
		DX8Wrapper::Set_Transform(D3DTS_WORLD,transform);
		DX8Wrapper::Set_Vertex_Buffer(vertices);
		DX8Wrapper::Set_Texture(0,m_riverTexture);
		setupFlatWaterShader(TRUE,waveCage,surfacePatch,turnFlow);
		DX8Wrapper::Apply_Render_State_Changes();
		statePreparedBeforeFill=TRUE;
		preparedFft.token=PosixWaterFftBegin(preparedFft.device);
		if (m_modernProfileEnabled) {
			m_modernProfile.fftPrepare+=modernWaterProfileMilliseconds()-begin;
			if (preparedFft.token) ++m_modernProfile.fftPreparedPatches;
		}
	}
	const Bool cpuFftPrepared=preparedFft.token!=0;
#else
	const Bool cpuFftPrepared=FALSE;
#endif
	const char *debug = std::getenv("ZH_WATER_DEBUG");
	const Bool meshDebug = wireframeForDebug || (debug && strcmp(debug, "wireframe") == 0);
#if ZH_VULKAN_WATER
	const Bool splitProjected = projected && !river && !meshDebug && oceanContext
		&& oceanContext->localMask.Valid() && m_waterMovement.Current();
	WaterOpenSeaSplit::Cache::Split openSeaSplit = {NULL, NULL};
#endif
			const double profileFillStart = (m_modernProfileEnabled
				|| m_modernMotionProfileEnabled) ? modernWaterProfileMilliseconds() : 0;
			{
		DynamicVBAccessClass::WriteLockClass lock(&vertices);
		VertexFormatXYZNDUV2 *grid = lock.Get_Formatted_Vertex_Array();
		VertexFormatXYZNDUV2 *vertex = grid;
		W3DShroud *shroud = TheTerrainRenderObject ? TheTerrainRenderObject->getShroud() : NULL;
#if ZH_VULKAN_WATER
			// Projected admission requires exactly equal authored Z values. Interior,
			// collar and transition requests use that level directly; EdgePoint's
			// interpolation of equal endpoints preserves it too. Resolve the tolerant
			// snapshot level once, retaining its shared bounds/seam/validation path.
			const int rotorLevel=rotorTileMask ? rotorSurface.Level(points[0].Z) : -1;
			auto surfaceAt=[&](float x,float y) {
				auto sample=rotorSurface.SampleSurfaceAtLevel(x,y,rotorLevel);
				if (impactPatch) {
					// Share the aircraft payload and its floor and culling bounds.
					// No extra mesh or simulation-side water grid is needed.
					const float height=WaterInteractions::published().height(x,y,points[0].Z);
					if (height!=0) {
						const float depth=WaterStaticSampleCache::TerrainDepth(m_modernHeights.data(),m_modernHeightWidth,
							m_modernHeightHeight,m_modernHeightBorder,MAP_XY_FACTOR,MAP_HEIGHT_SCALE,x,y,points[0].Z);
						sample.height=std::clamp(sample.height+height*std::clamp(depth*.5f,0.f,1.f),
							-AircraftWaterSurface::MaxDisplacement,AircraftWaterSurface::MaxDisplacement);
					}
				}
				if(turnTileMask && sample.height!=0) sample.height*=modernHullDamping(x,y,points[0].Z);
				return sample;
			};
#endif
		if (projected) {
#if ZH_VULKAN_WATER
			auto staticFields = [&](const WaterSurfaceModel::Point &p) {
				WaterStaticSampleCache::Sample value;
				value.offshore=WaterSurfaceModel::SampleOffshore(oceanContext->ocean.data(),m_modernHeightWidth,m_modernHeightHeight,
					p.x/MAP_XY_FACTOR+m_modernHeightBorder,p.y/MAP_XY_FACTOR+m_modernHeightBorder,MAP_XY_FACTOR);
						value.exposure = WaterSurfaceModel::SampleOffshore(spectralSupport, m_modernHeightWidth, m_modernHeightHeight,
							p.x / MAP_XY_FACTOR + m_modernHeightBorder, p.y / MAP_XY_FACTOR + m_modernHeightBorder, MAP_XY_FACTOR).height;
						value.terrainDepth=0.0f;value.terrainDamping=1.0f;
				if (!m_modernHeights.empty() && m_modernHeightWidth>1 && m_modernHeightHeight>1) {
					value.terrainDepth=WaterStaticSampleCache::TerrainDepth(m_modernHeights.data(),m_modernHeightWidth,m_modernHeightHeight,
                        m_modernHeightBorder,MAP_XY_FACTOR,MAP_HEIGHT_SCALE,p.x,p.y,p.z);
					value.terrainDamping=WaterSurfaceModel::TerrainDamping(value.terrainDepth,value.offshore.height);
					// A/B experiment only: static cache and direct samples use exactly the same D rule.
					if (m_modernOneMediumWind && !m_modernMediumDepth.depth.empty() && modernWaterMediumApplies(p.z, river))
						value.terrainDamping=(m_modernShared || m_modernClean) ? 1.0f : WaterMediumDepth::Gain(WaterMediumDepth::Sample(m_modernMediumDepth,
							p.x/MAP_XY_FACTOR+m_modernHeightBorder,p.y/MAP_XY_FACTOR+m_modernHeightBorder));
				}
				return value;
			};
#endif
			auto makeBaseVertex = [&](const WaterSurfaceModel::Point &p, Bool boundarySample = FALSE, Bool directInterior = FALSE) {
                // A/B experiment only: remove coastal spectral-support gains, retaining mesh collars.
#if ZH_VULKAN_WATER
                const Bool cleanPoint=m_modernClean && modernWaterMediumApplies(p.z, river);
#else
                const Bool cleanPoint=FALSE;
#endif
				// Sample one in 64 vertices, with the phase rotating each render. Clock reads are
				// absent from normal runs and sparse enough not to dominate the measured work.
				const Bool sampled = m_modernProfileEnabled && ((m_modernProfile.attempts++ + m_modernProfile.frames) & 63) == 0;
				double stamp = sampled ? modernWaterProfileMilliseconds() : 0;
				const Bool share = m_modernProjectedCacheEnabled || boundarySample;
				const WaterProjectedMesh::WorldKey key = WaterProjectedMesh::SampleKey(p.x, p.y, p.z);
						const ModernProjectedSample *cached = share ? m_modernProjectedSamples.Find(key) : nullptr;
						if (sampled) {
					const double now = modernWaterProfileMilliseconds();
					m_modernProfile.cacheSample += now - stamp;
					stamp = now;
					++m_modernProfile.samples;
				}
				ModernProjectedSample sample;
				Real fftWeight=-1.0f;
						if (cached) {
							sample = *cached;
							if (m_modernProfileEnabled) ++m_modernProfile.hits;
				} else {
					++m_modernProjectedEvaluations;
					if (m_modernProfileEnabled) ++m_modernProfile.misses;
#if ZH_VULKAN_WATER
					bool reused=false;
					const WaterStaticSampleCache::Sample fields=
						m_modernStaticSamples.Get(p.x,p.y,p.z,[&](){return staticFields(p);},&reused);
					if (m_modernProfileEnabled) {
						if(reused) ++m_modernProfile.staticHits; else ++m_modernProfile.staticMisses;
					}
					const WaterSurfaceModel::Sample offshore=fields.offshore;
#else
					const WaterSurfaceModel::Sample offshore = WaterSurfaceModel::SampleOffshore(oceanContext->ocean.data(),
						m_modernHeightWidth, m_modernHeightHeight, p.x / MAP_XY_FACTOR + m_modernHeightBorder,
							p.y / MAP_XY_FACTOR + m_modernHeightBorder, MAP_XY_FACTOR);
#endif
					if (sampled) {
						const double now = modernWaterProfileMilliseconds();
						m_modernProfile.fieldSample += now - stamp;
						stamp = now;
					}
					sample.obstacle = sample.hullFreeObstacle = 1;
					Real terrainDepth = 0, hullFreeDamping = 0;
#if ZH_VULKAN_WATER
					const Real terrain[2]={fields.terrainDepth,fields.terrainDamping};
					sample.damping = modernWaterDamping(p.x, p.y, p.z, offshore.height, &sample.obstacle, &terrainDepth, &hullFreeDamping,
						waveCage ? &sample.hullFreeObstacle : NULL,terrain,TRUE);
#else
					sample.damping = modernWaterDamping(p.x, p.y, p.z, offshore.height, &sample.obstacle, &terrainDepth, &hullFreeDamping,
						waveCage ? &sample.hullFreeObstacle : NULL);
#endif
					sample.offshore = offshore.height;
#if ZH_VULKAN_WATER
					sample.exposure=fields.exposure;
#else
							sample.exposure = WaterSurfaceModel::SampleOffshore(spectralSupport,
								m_modernHeightWidth, m_modernHeightHeight, p.x / MAP_XY_FACTOR + m_modernHeightBorder,
								p.y / MAP_XY_FACTOR + m_modernHeightBorder, MAP_XY_FACTOR).height;
#endif
					sample.fftDamping = WaterFftGeometry::SafeDamping(hullFreeDamping, terrainDepth);
#if ZH_VULKAN_WATER
					// A/B experiment only: do not reapply the real-depth floor ramp after D.
					// Exact wave cages still enforce their own floor constraint.
					if (m_modernOneMediumWind && !m_modernMediumDepth.depth.empty() && modernWaterMediumApplies(p.z, river))
						sample.fftDamping = hullFreeDamping;
#endif
					fftWeight=boundarySample?0.0f:fftSeam.Weight({p.x,p.y},cleanPoint ? 1.0f : sample.exposure);
					const Bool elideHeight=cpuFftPrepared && directInterior && fftWeight==1.0f;
					if (sampled) {
						const double now = modernWaterProfileMilliseconds();
						m_modernProfile.dampingSample += now - stamp;
						stamp = now;
					}
					sample.height=0;
					if (!elideHeight) {
								sample.height = sample.damping > 0 ? WaterSurfaceModel::EvaluateBlendedHeight(p.x, p.y, m_modernWaveTime,
									offshore) * sample.damping * legacyGain(p.x, p.y) : 0;
								sample.height += coastalCrestHeight(p.x, p.y, offshore.height, terrainDepth, sample.obstacle, sample.damping);
								// The optional shore correction is part of the same canonical surface.
								// Its gain is applied in coastalCrestHeight, independently of FFT weight.
							} else if (m_modernProfileEnabled) ++m_modernProfile.cpuHeightsElided;
					if (sampled) {
						const double now = modernWaterProfileMilliseconds();
						m_modernProfile.waveSample += now - stamp;
						stamp = now;
					}
					if (m_modernProfileEnabled && sample.damping > 0 && !elideHeight) ++m_modernProfile.wavePoints;
							// The XYZ cache also serves analytic edge/transition requests. An omitted
							// height must never be published there as a complete reusable sample.
							if (share && !elideHeight)
								m_modernProjectedSamples.Store(key, sample);
							if (sampled) m_modernProfile.cacheSample += modernWaterProfileMilliseconds() - stamp;
				}
				VertexFormatXYZNDUV2 result;
				result.x = p.x;
				result.y = p.y;
				result.z = p.z + sample.height;
				// The native FFT stages apply exact hull damping to this hull-free floor/obstacle
				// envelope. Interpolating the hull envelope itself produces triangular normals.
				// CPU fallback height and authored edges retain the original combined damping.
				// Connected coastal water shares the ocean's spectral phases. Optical R
				// still controls colour and horizontal chop, not the wave family.
				result.nx = fftWeight>=0.0f?fftWeight:(boundarySample?0.0f:fftSeam.Weight({p.x,p.y},cleanPoint ? 1.0f : sample.exposure));
				result.ny = sample.fftDamping;
				result.nz = sample.offshore;
#if ZH_VULKAN_WATER
				// A/B experiment only: only the exported FFT weighting uses connectivity.
				// sample.offshore retains optical R for analytic, hull and obstacle decisions.
				if ((m_modernWindRequested || ((m_modernShared || m_modernClean) && modernWaterMediumApplies(p.z, river))))
					result.nz = WaterSurfaceModel::SampleOffshore(oceanContext->shoreContext.exposure.data(),
						m_modernHeightWidth,m_modernHeightHeight,p.x/MAP_XY_FACTOR+m_modernHeightBorder,
						p.y/MAP_XY_FACTOR+m_modernHeightBorder,MAP_XY_FACTOR).height;
#endif
#if ZH_VULKAN_WATER
                // A/B experiment only: clean horizontal strength has the same D gain as vertical.
                if(cleanPoint)result.nz=1.0f;
#endif
				result.u1 = 0;
				result.v1 = p.y / 150.0f;
				result.u2 = sample.damping;
				result.v2 = p.z;
				result.diffuse = WaterSurfaceModel::EncodeObstacleAttenuation(diffuse, boundarySample
					|| !waveCage ? sample.obstacle : sample.hullFreeObstacle);
#if ZH_VULKAN_WATER
				if (surfacePatch) {
					const auto surface=surfaceAt(p.x,p.y);
					result.v1=surface.height;
					result.diffuse=WaterAircraftRipple::EncodeSurfaceFoam(result.diffuse,surface.foam);
				}
#endif
				return result;
			};
			auto interpolate = [](const VertexFormatXYZNDUV2 &a, const VertexFormatXYZNDUV2 &b, Real t) {
				VertexFormatXYZNDUV2 value = a;
				value.x = a.x + (b.x - a.x) * t;
				value.y = a.y + (b.y - a.y) * t;
				value.z = a.z + (b.z - a.z) * t;
				value.u1 = a.u1 + (b.u1 - a.u1) * t;
				value.v1 = a.v1 + (b.v1 - a.v1) * t;
				value.u2 = a.u2 + (b.u2 - a.u2) * t;
				value.v2 = a.v2 + (b.v2 - a.v2) * t;
				value.diffuse = 0;
				for (Int shift = 0; shift < 32; shift += 8) {
					const Real ca = (a.diffuse >> shift) & 255, cb = (b.diffuse >> shift) & 255;
					value.diffuse |= UnsignedInt(ca + (cb - ca) * t + 0.5f) << shift;
				}
				return value;
			};
			VertexFormatXYZNDUV2 edgeVertices[4][WaterSurfaceModel::MeshCells + 1];
			Bool prepared[4] = {FALSE, FALSE, FALSE, FALSE};

			WaterProjectedMesh::Point authored[4];
			for (Int i = 0; i < 4; ++i) authored[i] = {points[i].X, points[i].Y};
			auto prepareEdge = [&](Int edge) {
				if (prepared[edge]) return;
				WaterSurfaceModel::Point a = corners[edge], b = corners[(edge + 1) % 4];
				if (a.x > b.x || (a.x == b.x && a.y > b.y)) {
					const WaterSurfaceModel::Point swap = a;
					a = b;
					b = swap;
				}
				for (Int i = 0; i <= cells; ++i) edgeVertices[edge][i] = makeBaseVertex(WaterSurfaceModel::EdgePoint(a, b,
					Real(i) / cells, camera), TRUE);
				for (Int i = 1; i < cells; i += 2) {
					VertexFormatXYZNDUV2 &v = edgeVertices[edge][i];
					const VertexFormatXYZNDUV2 &lo = edgeVertices[edge][i - 1], &hi = edgeVertices[edge][i + 1];
					v.x = WaterSurfaceModel::MorphCoordinate(v.x, lo.x, hi.x, m_modernMeshMorph);
					v.y = WaterSurfaceModel::MorphCoordinate(v.y, lo.y, hi.y, m_modernMeshMorph);
					v.z = WaterSurfaceModel::MorphCoordinate(v.z, lo.z, hi.z, m_modernMeshMorph);
					v.u1 = WaterSurfaceModel::MorphCoordinate(v.u1, lo.u1, hi.u1, m_modernMeshMorph);
					v.v1 = WaterSurfaceModel::MorphCoordinate(v.v1, lo.v1, hi.v1, m_modernMeshMorph);
					v.u2 = WaterSurfaceModel::MorphCoordinate(v.u2, lo.u2, hi.u2, m_modernMeshMorph);
					v.v2 = WaterSurfaceModel::MorphCoordinate(v.v2, lo.v2, hi.v2, m_modernMeshMorph);
					v.diffuse = WaterSurfaceModel::MorphColour(v.diffuse, lo.diffuse, hi.diffuse, m_modernMeshMorph);
				}
				prepared[edge] = TRUE;
			};
			auto edgeSample = [&](Int edge, double parameter) {
				prepareEdge(edge);
				WaterSurfaceModel::Point a = corners[edge], b = corners[(edge + 1) % 4];
				if (a.x > b.x || (a.x == b.x && a.y > b.y)) {
					const WaterSurfaceModel::Point swap = a;
					a = b;
					b = swap;
				}
				const double ex = b.x - a.x, ey = b.y - a.y, len2 = ex * ex + ey * ey;
				Int i = 0;
				Real t = 0;
				for (; i < cells; ++i) {
					const VertexFormatXYZNDUV2 &lo = edgeVertices[edge][i], &hi = edgeVertices[edge][i + 1];
					const double lt = ((lo.x - a.x) * ex + (lo.y - a.y) * ey) / len2, ht = ((hi.x - a.x) * ex + (hi.y - a.y) * ey) / len2;
					if (parameter <= ht || i == cells - 1) {
						t = ht > lt ? Real((parameter - lt) / (ht - lt)) : 0;
						t = clamp(t, 0.0f, 1.0f);
						break;
					}
				}
				return interpolate(edgeVertices[edge][i], edgeVertices[edge][i + 1], t);
			};
			auto correctedVertex = [&](WaterProjectedMesh::Point p, const WaterProjectedMesh::BoundaryCollar &collar, Bool share = FALSE) {
				VertexFormatXYZNDUV2 result = makeBaseVertex({Real(p.x), Real(p.y), points[0].Z}, share);
				double correction = 0, rotorCorrection = 0, foamCorrection = 0;
				for (Int i = 0; i < collar.count; ++i) {
					const VertexFormatXYZNDUV2 edge = edgeSample(collar.edge[i], collar.parameter[i]);
					correction += collar.weight[i] * (edge.z - result.z);
					if (surfacePatch) {
						rotorCorrection += collar.weight[i] * (edge.v1 - result.v1);
						foamCorrection += collar.weight[i] * (Real((edge.diffuse>>8)&255)-Real((result.diffuse>>8)&255));
					}
				}
				result.u1 = Real(correction);
				result.z += result.u1;
				if (surfacePatch) {
					result.v1 += Real(rotorCorrection);
					result.diffuse=WaterAircraftRipple::EncodeSurfaceFoam(result.diffuse,
						(Real((result.diffuse>>8)&255)+Real(foamCorrection))/255.0f);
				}
				return result;
			};
#if ZH_VULKAN_WATER
			// With prepared clean FFT, an unconstrained interior vertex needs only
			// neutral CPU metadata. Unknown obstacle cells and complete shared
			// samples retain the regular evaluator and its canonical surface.
			const Bool directClean = cpuFftPrepared && m_modernClean && m_modernOneMediumWind
				&& !m_modernMediumDepth.depth.empty() && modernWaterMediumApplies(points[0].Z, river);
			const unsigned openDiffuse = WaterSurfaceModel::EncodeObstacleAttenuation(diffuse, 1.0f);
			auto directCleanVertex = [&](const WaterProjectedMesh::Vertex &p, VertexFormatXYZNDUV2 &vertex) {
				if (p.boundary >= 0 || p.collar >= 0 || p.transition >= 0)
					return false;
				const Real x = Real(p.world.x), y = Real(p.world.y), z = points[0].Z;
				const auto obstacles = m_modernObstacleIndex.Query(x, y);
				if (!obstacles.indexed || obstacles.count != 0)
					return false;
				if (m_modernProjectedCacheEnabled &&
					m_modernProjectedSamples.Find(WaterProjectedMesh::SampleKey(x, y, z)))
					return false;
				if (modernHullDamping(x, y, z) != 1.0f || fftSeam.Weight({x, y}, 1.0f) != 1.0f)
					return false;
				vertex.x = x;
				vertex.y = y;
				// Match p.z + sample.height, including the signed-zero result.
				vertex.z = z + 0.0f;
				vertex.nx = vertex.ny = vertex.nz = 1.0f;
				vertex.u1 = 0.0f;
				vertex.v1 = y / 150.0f;
				vertex.u2 = 1.0f;
				vertex.v2 = z;
				vertex.diffuse = openDiffuse;
				if (surfacePatch) {
					const auto surface=surfaceAt(x,y);
					vertex.v1=surface.height;
					vertex.diffuse=WaterAircraftRipple::EncodeSurfaceFoam(vertex.diffuse,surface.foam);
				}
				return true;
			};
#endif
					for (size_t n = 0; n < drawMesh.vertices.size(); ++n) {
						const WaterProjectedMesh::Vertex &p = drawMesh.vertices[n];
#if ZH_VULKAN_WATER
						if (directClean && directCleanVertex(p, grid[n])) {
							++m_modernProjectedEvaluations;
							if (m_modernProfileEnabled) {
								// Preserve the evaluator's request/sparse-sample phase.
								// Static-cache hit/miss counters describe only work performed.
								if (((m_modernProfile.attempts++ + m_modernProfile.frames) & 63) == 0)
									++m_modernProfile.samples;
								++m_modernProfile.misses;
								++m_modernProfile.cpuHeightsElided;
							}
							continue;
						}
#endif
						if (p.boundary < 0) {
							grid[n] = p.collar >= 0 ? correctedVertex(p.world,
								drawMesh.collars[p.collar]) : makeBaseVertex({Real(p.world.x), Real(p.world.y), points[0].Z}, FALSE,
								p.transition < 0);
							if (p.transition >= 0) {
								const WaterProjectedMesh::CentreTransition &transition = drawMesh.transitions[p.transition];
								VertexFormatXYZNDUV2 source[3];
						for (Int i = 0; i < 3; ++i) source[i] = correctedVertex(transition.source[i],
							WaterProjectedMesh::CollarAt(authored, transition.source[i]), TRUE);
						double values[3];
						for (Int i = 0; i < 3; ++i) values[i] = source[i].z;
						const Real height = Real(WaterProjectedMesh::InterpolateCentre(transition, grid[n].z, values));
						grid[n].u1 += height - grid[n].z;
						grid[n].z = height;
						if (surfacePatch) {
							for (Int i = 0; i < 3; ++i) values[i] = source[i].v1;
							grid[n].v1 = Real(WaterProjectedMesh::InterpolateCentre(transition,grid[n].v1,values));
							for (Int i = 0; i < 3; ++i) values[i] = (source[i].diffuse>>8)&255;
							const Real foam=Real(WaterProjectedMesh::InterpolateCentre(transition,
								(grid[n].diffuse>>8)&255,values))/255.0f;
							grid[n].diffuse=WaterAircraftRipple::EncodeSurfaceFoam(grid[n].diffuse,foam);
						}
					}
					continue;
				}
				const Int edge = p.boundary;
				WaterSurfaceModel::Point a = corners[edge], b = corners[(edge + 1) % 4];
				if (a.x > b.x || (a.x == b.x && a.y > b.y)) {
					const WaterSurfaceModel::Point swap = a;
					a = b;
					b = swap;
				}
				prepareEdge(edge);
				grid[n] = p.knot >= 0 ? edgeVertices[edge][p.knot] : edgeSample(edge, p.edgeParameter);
				// The fragment receives the exact additional height, including coarse-edge morph.
				const VertexFormatXYZNDUV2 analytic = makeBaseVertex({grid[n].x, grid[n].y, points[0].Z}, TRUE);
				grid[n].u1 = grid[n].z - analytic.z;
				grid[n].u2 = analytic.u2;
				// Keep the same edge interpolation for coverage and physical height;
				// only the obstacle byte comes from the exact analytic receiver.
				grid[n].diffuse = surfacePatch ? (analytic.diffuse&~0x0000ff00u)|(grid[n].diffuse&0x0000ff00u) : analytic.diffuse;
				// Only displacement needs to vanish on the shared edge. Its light
				// response still has the same depth and obstruction as either side.
				grid[n].nx = 0;
				grid[n].ny = 0;
#if ZH_VULKAN_WATER
				if (m_modernClean && modernWaterMediumApplies(points[0].Z, river))
					grid[n].ny = analytic.ny;
#endif
				grid[n].nz = 1;
			}
			if (surfacePatch) for (size_t n = 0; n < drawMesh.vertices.size(); ++n) {
				// Baseline height/collar correction above is untouched. Apply the physical
				// payload once, including direct-clean vertices and authored seam knots.
				// The prepared FFT vertex stage removes this payload before its mapping.
				VertexFormatXYZNDUV2 &v=grid[n];
#if ZH_VULKAN_WATER
				if (turnFlow) {
					// Pack after LOD morphing, including seam knots and direct-clean vertices.
					const auto field=rotorSurface.SampleSurfaceAtLevel(v.x,v.y,rotorLevel);
					v.diffuse=WaterFftSampling::EncodeTurnDrift(v.diffuse,field.driftX,field.driftY);
				}
#endif
				// Only a negative offset can violate floor clearance. Most vertices
				// in a touched ocean patch lie outside the small local field entirely.
				if (v.v1<0.0f && !cpuFftPrepared && !m_modernHeights.empty()) {
					const Real floorHeight=WaterWaveCage::Height(m_modernHeights.data(),m_modernHeightWidth,
						m_modernHeightHeight,m_modernHeightBorder,MAP_XY_FACTOR,MAP_HEIGHT_SCALE,v.x,v.y);
					v.v1=max(v.v1,min(0.0f,floorHeight+WaterFftGeometry::FloorClearance-v.z));
				}
				v.z += v.v1;
			}
		} else {
			for (Int j = 0; j <= cells; ++j) for (Int i = 0; i <= cells; ++i) {
				const Real u = (Real) i / cells, v = (Real) j / cells;
				const WaterSurfaceModel::Point boundary[4] = {edges[0][i], edges[1][j], edges[2][i], edges[3][j]};
				const WaterSurfaceModel::Point p = WaterSurfaceModel::PatchPoint(corners, boundary, u, v);
				const WaterSurfaceModel::Sample offshore = oceanContext ? WaterSurfaceModel::SampleOffshore(
				oceanContext->ocean.data(), m_modernHeightWidth, m_modernHeightHeight,
				p.x / MAP_XY_FACTOR + m_modernHeightBorder, p.y / MAP_XY_FACTOR + m_modernHeightBorder,
					MAP_XY_FACTOR) : WaterSurfaceModel::Sample{0, 0, 0};
				Real obstacleAttenuation = 1.0f;
				Real terrainDepth = 0;
							Real damping = modernWaterDamping(p.x, p.y, p.z, offshore.height, river ? NULL : &obstacleAttenuation,
								&terrainDepth, NULL, NULL, NULL, !river);
#if ZH_VULKAN_WATER
							if (m_waterMovement.Current() && river && m_modernWaveSourcePresent) {
								// A higher watercourse cannot inherit the lower sea's wave energy.
								// Smooth per-vertex attenuation also joins authored sloped patches.
								damping *= WaterLocalWaveField::ElevatedRiverGain(p.z, m_modernWaveSourceLevel, MAP_XY_FACTOR);
							}
#endif
							// Broad water polygons also cover dry land. Those vertices cannot move, and evaluating
				// all wave modes there was needlessly expensive on maps with many shallow pools.
				WaterSurfaceModel::Sample wave = {0, 0, 0};
				if (damping > 0.0f) {
					if (offshore.height > 0.0f) wave.height = WaterSurfaceModel::EvaluateBlendedHeight(p.x, p.y, m_modernWaveTime, offshore);
					else wave = WaterSurfaceModel::EvaluateBlended(p.x, p.y, m_modernWaveTime, offshore);
				}
				vertex->x = p.x;
				vertex->y = p.y;
							vertex->z = p.z + damping * wave.height * legacyGain(p.x, p.y)
								+ coastalCrestHeight(p.x, p.y, offshore.height, terrainDepth, obstacleAttenuation, damping);
							// The flat modern shader uses only alpha for colour/shroud. PRELIT_DIFFUSE passes RGB
				// through unchanged, so red carries the obstacle profile independently of terrain.
				vertex->diffuse = river ? applyShroudToRiverDiffuse(shroud, p.x, p.y, diffuse) :
				WaterSurfaceModel::EncodeObstacleAttenuation(diffuse, obstacleAttenuation);
				vertex->u1 = river ? (1.0f - u) * 0.5f : 0.0f;
				vertex->v1 = river ? riverStart + (riverEnd - riverStart) * v - m_riverVOrigin : p.y / 150.0f;
				vertex->u2 = damping;
				vertex->v2 = p.z;
#if ZH_VULKAN_WATER
				if (surfacePatch) {
					const auto field=surfaceAt(p.x,p.y);
					const Real floor=min(0.0f,p.z-terrainDepth+WaterFftGeometry::FloorClearance-vertex->z);
					Real height=max(floor,field.height);
					vertex->diffuse=WaterAircraftRipple::EncodeSurfaceFoam(vertex->diffuse,field.foam);
					if (river) {
						vertex->diffuse=WaterAircraftRipple::EncodeMeshHeight(vertex->diffuse,height);
					} else {
						vertex->v1=height;
					}
					vertex->z+=height;
				}
#endif
				if (!river) {
					vertex->nx = vertex->ny = 0.0f;
					vertex->nz = 1.0f;
				} else {
					const Real nx = -wave.dx * damping, ny = -wave.dy * damping, inv = 1.0f / sqrtf(1.0f + nx * nx + ny * ny);
					vertex->nx = nx * inv;
					vertex->ny = ny * inv;
					vertex->nz = inv;
				}
				++vertex;
			}
			if (m_modernMeshMorph > 0.0f) {
				for (Int j = 0; j <= cells; ++j) for (Int i = 0; i <= cells; ++i) {
					if (((i|j) & 1) == 0) continue; // Coarse vertices are unchanged and safe to reuse.
					const WaterSurfaceModel::CoarsePair pair = WaterSurfaceModel::CoarsePairForVertex(i, j, cells);
					const VertexFormatXYZNDUV2 &a = grid[pair.first], &b = grid[pair.second];
					VertexFormatXYZNDUV2 &v = grid[j * side + i];
					const Real amount = m_modernMeshMorph;
					v.x = WaterSurfaceModel::MorphCoordinate(v.x, a.x, b.x, amount);
					v.y = WaterSurfaceModel::MorphCoordinate(v.y, a.y, b.y, amount);
					v.z = WaterSurfaceModel::MorphCoordinate(v.z, a.z, b.z, amount);
					v.u1 = WaterSurfaceModel::MorphCoordinate(v.u1, a.u1, b.u1, amount);
					v.v1 = WaterSurfaceModel::MorphCoordinate(v.v1, a.v1, b.v1, amount);
					v.u2 = WaterSurfaceModel::MorphCoordinate(v.u2, a.u2, b.u2, amount);
					v.v2 = WaterSurfaceModel::MorphCoordinate(v.v2, a.v2, b.v2, amount);
					v.nx = WaterSurfaceModel::MorphCoordinate(v.nx, a.nx, b.nx, amount);
					v.ny = WaterSurfaceModel::MorphCoordinate(v.ny, a.ny, b.ny, amount);
					v.nz = WaterSurfaceModel::MorphCoordinate(v.nz, a.nz, b.nz, amount);
					v.diffuse = WaterSurfaceModel::MorphColour(v.diffuse, a.diffuse, b.diffuse, amount);
				}
			}
		}
#if ZH_VULKAN_WATER
		if (splitProjected) {
			// TC2 is the final input XY, including coarse-edge morphs. Collars and
			// transitions above only correct Z. Cover non-FFT world.xy fallback as
			// well as rounding with one grid cell plus the bounded horizontal chop.
			const Real margin = MAP_XY_FACTOR + WaterFftGeometry::MaxHorizontalDisplacement;
			prepareModernWaterLocalDiscs(oceanContext->localMask, points[0].Z, margin);
			m_modernOpenSeaPositions.resize(drawMesh.vertices.size());
			for (size_t n = 0; n < drawMesh.vertices.size(); ++n)
				m_modernOpenSeaPositions[n] = {grid[n].x, grid[n].y};
			openSeaSplit = m_modernOpenSeaCache.Partitioned(drawMesh.indices, m_modernOpenSeaPositions,
				oceanContext->localMask, MAP_XY_FACTOR, Real(m_modernHeightBorder), m_modernLocalDiscs, margin);
		}
#endif
	}
	double profileSubmitStart = 0;
			if (m_modernProfileEnabled || m_modernMotionProfileEnabled) {
				profileSubmitStart = modernWaterProfileMilliseconds();
				if (m_modernProfileEnabled)
					m_modernProfile.fill += profileSubmitStart - profileFillStart;
				if (m_modernMotionProfileEnabled)
					m_modernMotionGeometry.fill += profileSubmitStart - profileFillStart;
			}
	if (!statePreparedBeforeFill) {
		Matrix3D transform(1);
		DX8Wrapper::Set_Transform(D3DTS_WORLD, transform);
		DX8Wrapper::Set_Vertex_Buffer(vertices);
		DX8Wrapper::Set_Texture(0, m_riverTexture);
		if (river) {
			setupJbaWaterShader(surfacePatch);
#if ZH_VULKAN_WATER
			if (Mods::current().family==Mods::ModFamily::ZeroHourEnhanced && WaterFftSampling::Enabled()) {
				static_assert(WaterRiverWake::Packet::Capacity+1==WaterHullModel::MaxHulls*WaterHullModel::RegistersPerHull);
				WaterRiverWake::Packet wakes;
				const unsigned count=m_riverWakes.Pack(m_modernWaveTime,boundsMin.X,boundsMin.Y,boundsMax.X,boundsMax.Y,wakes);
				// Always clear the count on an empty river after an ocean draw.
				setModernWaterConstants(8,&wakes.source[0][0],count+1);
				setModernWaterConstants(96,&wakes.motion[0][0],count+1);
			}
#endif
		} else setupFlatWaterShader(TRUE, waveCage,surfacePatch,turnFlow);
	}
	RenderUInt32 cull;
	DX8Wrapper::_Get_D3D_Device()->GetRenderState(D3DRS_CULLMODE, &cull);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
	if (TheWaterTransparency->m_additiveBlend) DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
	if (meshDebug) DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE, D3DFILL_WIREFRAME);
	WaterShoreOverlay::Quad shorePatch;
	shorePatch.level = points[0].Z;
	Bool planar = TRUE;
	for (Int i = 0; i < 4; ++i) {
		shorePatch.xy[i * 2] = points[i].X;
		shorePatch.xy[i * 2 + 1] = points[i].Y;
		planar = planar && points[i].Z == points[0].Z;
	}
	PosixWaterShorePatch(DX8Wrapper::_Get_D3D_Device(), !river && !meshDebug && planar ? &shorePatch : NULL);
	// Legacy dynamic index buffers store their count in 16 bits. Keep a shared vertex grid and
	// submit bounded row batches; even a 128-cell ocean patch cannot truncate its index count.
	if (projected) {
		auto drawIndices = [&](const std::vector<uint16_t> &subset) {
			for (size_t first = 0; first < subset.size(); first += 65532) {
				const size_t count = min(size_t(65532), subset.size() - first);
				DynamicIBAccessClass indices(BUFFER_TYPE_DYNAMIC_DX8, (Int)count);
				{
					DynamicIBAccessClass::WriteLockClass lock(&indices);
					memcpy(lock.Get_Index_Array(), subset.data() + first, count * sizeof(UnsignedShort));
				}
				DX8Wrapper::Set_Index_Buffer(indices, 0);
				DX8Wrapper::Draw_Triangles(0, (Int)count / 3, 0, vertexCount);
			}
		};
#if ZH_VULKAN_WATER
		if (splitProjected) {
			PosixWaterOpenSea(openSeaScope.device, true);
			drawIndices(*openSeaSplit.open);
			PosixWaterOpenSea(openSeaScope.device, false);
			drawIndices(*openSeaSplit.local);
		} else
#endif
			drawIndices(drawMesh.indices);
	} else {
		const Int batchRows = WaterSurfaceModel::IndexBatchRows(cells);
		for (Int row = 0; row < cells; row += batchRows) {
			const Int rows = min(batchRows, cells - row), triangles = rows * cells * 2;
			DynamicIBAccessClass indices(BUFFER_TYPE_DYNAMIC_DX8, triangles * 3);
			{
				DynamicIBAccessClass::WriteLockClass lock(&indices);
				UnsignedShort *index = lock.Get_Index_Array();
				for (Int j = row; j < row + rows; ++j) for (Int i = 0; i < cells; ++i) {
					const Int a = j * side + i, b = a + 1, c = a + side, d = c + 1;
					*index++ = a;
					*index++ = d;
					*index++ = c;
					*index++ = a;
					*index++ = b;
					*index++ = d;
				}
			}
			DX8Wrapper::Set_Index_Buffer(indices, 0);
			DX8Wrapper::Draw_Triangles(0, triangles, 0, vertexCount);
		}
	}
	PosixWaterShorePatch(DX8Wrapper::_Get_D3D_Device(), NULL);
	if (meshDebug) DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE, D3DFILL_SOLID);
	// Legacy water particles can be replaced only after this view has submitted the
	// modern surface for their hull's level. Cached or offscreen hulls alone are not enough.
	if (!river && !meshDebug) markModernFoamDrawn(points[0].Z);
	DX8Wrapper::Set_Pixel_Shader(NULL);
	if (TheWaterTransparency->m_additiveBlend) DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	if (!river && TheTerrainRenderObject->getShroud()) {
		W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);
		DX8Wrapper::Set_DX8_Texture(3, NULL);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_EQUAL);
	}
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, cull);
			if (m_modernProfileEnabled || m_modernMotionProfileEnabled) {
				const double elapsed = modernWaterProfileMilliseconds() - profileSubmitStart;
				if (m_modernProfileEnabled)
					m_modernProfile.submit += elapsed;
				if (m_modernMotionProfileEnabled)
					m_modernMotionGeometry.submit += elapsed;
			}
#endif
}

//-------------------------------------------------------------------------------------------------
//Draw a many sided river polygon.
//-------------------------------------------------------------------------------------------------
#if ZH_MODERN_WATER
void WaterRenderObjClass::drawRiverWater(const WaterPolygonForDraw *pTrig)
#else
void WaterRenderObjClass::drawRiverWater(PolygonTrigger *pTrig)
#endif
{
	DX8Wrapper::Invalidate_Cached_Render_States();	///@todo: Figure out why rivers don't draw without reset of all states.

	Int rectangleCount = pTrig->getNumPoints()/2;
	rectangleCount--;

	Real bumpFactor = 5;
	static Bool doWobble = true;

	if (m_drawnPushed) return;
	m_drawingRiver = true;
#if ZH_MODERN_WATER
	if (m_useModernWater && m_riverWaterPixelShader) {
		Int inner=pTrig->getRiverStart(),outer=inner+1;
		if (inner<0 || inner>=pTrig->getNumPoints()-1) return;
		Vector3 previous[2];
		Real along=pTrig->riverAlong;
		for (Int row=0;row<=rectangleCount;++row) {
			const ICoord3D &a=*pTrig->getPoint(outer),&b=*pTrig->getPoint(inner);
			Vector3 next[2]={Vector3(a.x,a.y,a.z),Vector3(b.x,b.y,b.z)};
			if (row) {
				const Real length=((next[0]-previous[0]).Length()+(next[1]-previous[1]).Length())*0.5f;
				const Real width=max((next[1]-next[0]).Length(),1.0f);
				Vector3 patch[4]={previous[0],previous[1],next[1],next[0]};
				drawModernWaterPatch(patch,TRUE,along,along+length/width);
				along+=length/width;
			}
			previous[0]=next[0]; previous[1]=next[1];
			outer=(outer+1)%pTrig->getNumPoints();
			inner=(inner+pTrig->getNumPoints()-1)%pTrig->getNumPoints();
		}
		return;
	}
#endif

	//allocate 2 triangles per side with 3 indices per triangle
	DynamicIBAccessClass ib_access(BUFFER_TYPE_DYNAMIC_DX8,(rectangleCount+1)*2*3);
	{
		DynamicIBAccessClass::WriteLockClass lockib(&ib_access);
 		UnsignedShort *curIb = lockib.Get_Index_Array();
		try {
		for (Int i=0; i<rectangleCount; i++)
		{
			//triangle 1
			curIb[0] = i*2;
			curIb[1] = i*2+1;
			curIb[2] = i*2+3;

			//triangle 2
			curIb[3] = i*2;
			curIb[4] = i*2+3;
			curIb[5] = i*2+2;

			curIb += 6;	//skip the 6 indices we just added.
		}
		IndexBufferExceptionFunc();
		} catch(...) {
			IndexBufferExceptionFunc();
		}
	}

	Real shadeR=TheWaterTransparency->m_standingWaterColor.red;
	Real shadeG=TheWaterTransparency->m_standingWaterColor.green;
	Real shadeB=TheWaterTransparency->m_standingWaterColor.blue;

	//If the water color is not overridden, use legacy lighting code.
	if ( shadeR==1.0f && shadeG==1.0f && shadeB==1.0f)
	{
		shadeR = TheGlobalData->m_terrainAmbient[0].red;
		shadeG = TheGlobalData->m_terrainAmbient[0].green;
		shadeB = TheGlobalData->m_terrainAmbient[0].blue;

		//Add in diffuse lighting from each terrain light
		for (Int lightIndex=0; lightIndex < TheGlobalData->m_numGlobalLights; lightIndex++)
		{
			if (-TheGlobalData->m_terrainLightPos[lightIndex].z > 0)
			{	shadeR += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].red;
				shadeG += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].green;
				shadeB += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].blue;
			}
		}

		//Get water material colors
		Real waterShadeR = (m_settings[m_tod].waterDiffuse & 0xff) / 255.0f;
		Real waterShadeG = ((m_settings[m_tod].waterDiffuse >> 8) & 0xff) / 255.0f;
		Real waterShadeB = ((m_settings[m_tod].waterDiffuse >> 16) & 0xff) / 255.0f;

		shadeR=shadeR*waterShadeR*255.0f;
		shadeG=shadeG*waterShadeG*255.0f;
		shadeB=shadeB*waterShadeB*255.0f;
	}
	else
	{
		shadeR=shadeR*255.0f;
		shadeG=shadeG*255.0f;
		shadeB=shadeB*255.0f;

		if (shadeR == 0 && shadeG == 0 && shadeB == 0)
		{	//special case where we disable lighting
			shadeR=255;
			shadeG=255;
			shadeB=255;
		}
	}

	Int diffuse=REAL_TO_INT(shadeB) | (REAL_TO_INT(shadeG) << 8) | (REAL_TO_INT(shadeR) << 16);

	//Keep diffuse from lighting calculations but substitute custom alpha
	diffuse |= m_settings[m_tod].waterDiffuse & 0xff000000;	//copy alpha/opacity from ini setting

	Int innerNdx = pTrig->getRiverStart();
	Int outerNdx = innerNdx+1;

	Real endLen=0;
	Real totalLen=0;
	Int i;
	for (i=0; i<pTrig->getNumPoints()-1; i++) {
		ICoord3D innerPt = *pTrig->getPoint(i);
		ICoord3D outerPt = *pTrig->getPoint(i+1);
		Real dx = innerPt.x-outerPt.x;
		Real dy = innerPt.y-outerPt.y;
		Real curLen = sqrt(dx*dx+dy*dy);
		totalLen += curLen;
		if ( i==innerNdx) {
			endLen = curLen;
		}
	}
	bumpFactor = endLen/BUMP_SIZE;

	Real lengthOfRiver = (totalLen/2)-endLen;
	Real repeatCount = lengthOfRiver / (endLen); 

	Real vScale=(Real)repeatCount/(Real)rectangleCount;
	Real vStart=0.0f;
#if ZH_MODERN_WATER
	if (pTrig->riverRepeat > 0.0f) {	// a river carried past the edge goes on from the end of its own (addSkirtRivers)
		vScale = pTrig->riverRepeat;
		vStart = pTrig->riverClassicAlong;
	}
#endif

#define HEIGHT_TO_USE (0.5f)
	if (innerNdx >= pTrig->getNumPoints()-1) return;
	//allocate 2 vertices per side
	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,(rectangleCount+1)*2);
	{
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* vb=lock.Get_Formatted_Vertex_Array();

		Real constA=3*m_riverVOrigin;

		W3DShroud *shroud = TheTerrainRenderObject ? TheTerrainRenderObject->getShroud() : NULL;

		for (i=0; i<(pTrig->getNumPoints()/2); i++)
		{
			Real x,y;
			ICoord3D innerPt = *pTrig->getPoint(outerNdx);
			ICoord3D outerPt = *pTrig->getPoint(innerNdx);
			outerNdx++;
			innerNdx--;
			if (innerNdx<0) {
				innerNdx = pTrig->getNumPoints()-1;
			}
			if (outerNdx >= pTrig->getNumPoints()) {
				outerNdx = 0;
			}
			x=innerPt.x;
			y=innerPt.y;

			vb->x=x;
			vb->y=y;

			vb->z=innerPt.z;
			vb->diffuse= applyShroudToRiverDiffuse( shroud, x, y, diffuse );

			const Real alongV=vStart+vScale*(Real)i;
			Real wobbleConst=-m_riverVOrigin+alongV + WWMath::Fast_Sin(2*PI*alongV - constA)/22.0f;
 			//old slower version
			//vb->v1=-m_riverVOrigin+vScale*(Real)i + wobble(vScale*i, m_riverVOrigin, doWobble);
			vb->v1=wobbleConst;
			vb->u1=HEIGHT_TO_USE ;
			//old slower version
			//vb->v2 = -m_riverVOrigin+vScale*(Real)i + wobble(vScale*i, m_riverVOrigin, doWobble);
			vb->v2=wobbleConst;
			vb->u2 = 1.0f;
			vb->nx = 0;
			vb->ny = 0;
			vb->nz = 1.0f;
			vb++;

			x=outerPt.x;
			y=outerPt.y;

			vb->x=x;
			vb->y=y;
			vb->z=outerPt.z;
			vb->diffuse= applyShroudToRiverDiffuse( shroud, x, y, diffuse );
 			//old slower version
			//vb->v1=-m_riverVOrigin+vScale*(Real)i + wobble(vScale*i, m_riverVOrigin, doWobble);
			vb->v1=wobbleConst;
			vb->u1=0;
			//old slower version
 			//vb->v2 = -m_riverVOrigin+vScale*(Real)i + wobble(vScale*i, m_riverVOrigin, doWobble);
			vb->v2 =wobbleConst;
			vb->u2 = 0;
			vb->nx = 0;
			vb->ny = 0;
			vb->nz = 1.0f;
			vb++;

		}
	}

	Matrix3D tm(1);

	DX8Wrapper::Set_Transform(D3DTS_WORLD,tm);	//position the water surface
	DX8Wrapper::Set_Index_Buffer(ib_access,0);
	DX8Wrapper::Set_Vertex_Buffer(vb_access);
	DX8Wrapper::Set_Texture(0,m_riverTexture);	//set to blue

	const unsigned oldTextureFactor = DX8Wrapper::Get_DX8_Render_State(D3DRS_TEXTUREFACTOR);	//the foam borrows it
	setupJbaWaterShader();

	//In additive blending we need to use the alpha at the edges of river to darken
	//rgb instead.
	if (TheWaterTransparency->m_additiveBlend)
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA );

	if (m_riverWaterPixelShader) DX8Wrapper::Set_Pixel_Shader(waterFoam() ? m_riverWaterFoamPixelShader : m_riverWaterPixelShader);
 	RenderUInt32 cull;
	DX8Wrapper::_Get_D3D_Device()->GetRenderState(D3DRS_CULLMODE, &cull);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);


	if (wireframeForDebug) {
		DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE,D3DFILL_WIREFRAME);
	}
	DX8Wrapper::Draw_Triangles(	0,rectangleCount*2, 0,	(rectangleCount+1)*2);
	if (wireframeForDebug) {
		DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE,D3DFILL_SOLID);
	}

	if (m_riverWaterPixelShader) DX8Wrapper::Set_Pixel_Shader(NULL);
	if (waterFoam())
		DX8Wrapper::Set_DX8_Render_State(D3DRS_TEXTUREFACTOR, oldTextureFactor);

	//restore blend mode to what W3D expects.
	if (TheWaterTransparency->m_additiveBlend)
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE );

	// the shroud is in the vertex colour now - see applyShroudToRiverDiffuse.  The second pass that
	// used to apply it here darkened the banks twice.
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, cull);

}

void WaterRenderObjClass::setupFlatWaterShader(Bool heightCorrection,Bool waveCage,Bool rotorHeight,Bool turnFlow)
{

	DX8Wrapper::Set_Texture(0,m_riverTexture);
	if (!TheWaterTransparency->m_additiveBlend)
		DX8Wrapper::Set_Shader(ShaderClass::_PresetAlphaShader);
	else
		DX8Wrapper::Set_Shader(ShaderClass::_PresetAdditiveShader);

	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);
	m_riverTexture->Get_Filter().Set_Mag_Filter(TextureFilterClass::FILTER_TYPE_BEST);
	m_riverTexture->Get_Filter().Set_Min_Filter(TextureFilterClass::FILTER_TYPE_BEST);
	m_riverTexture->Get_Filter().Set_Mip_Mapping(TextureFilterClass::FILTER_TYPE_BEST);

	DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

	//Setup shroud to render in same pass as water
	if (m_trapezoidWaterPixelShader)
	{	if (TheTerrainRenderObject->getShroud())
		{
			W3DShaderManager::setTexture(0,TheTerrainRenderObject->getShroud()->getShroudTexture());
			//Use stage 3 to apply the shroud
			W3DShaderManager::setShader(W3DShaderManager::ST_SHROUD_TEXTURE, 3);
			//Shroud shader uses z-compare of EQUAL which wouldn't work on water because it doesn't
			//write to the zbuffer.  Change to LESSEQUAL.
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
		}
		else
		{	//Assume no shroud, so stage 3 will be "NULL" texture but using actual white because
			//pixel shader on GF4 generates random colors with SetTexture(3,NULL).
			if (!m_whiteTexture->Is_Initialized())
			{	m_whiteTexture->Init();
				SurfaceClass *surface=m_whiteTexture->Get_Surface_Level();
				surface->DrawPixel(0,0,0xffffffff);
				REF_PTR_RELEASE(surface);
			}
			DX8Wrapper::Set_DX8_Texture(3,m_whiteTexture->Peek_D3D_Texture());	
		}
	}

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_ADD );
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXCOORDINDEX, 0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXCOORDINDEX, 0);

	Bool doSparkles = true;

	if (m_trapezoidWaterPixelShader && doSparkles) {

		if (!m_waterSparklesTexture->Is_Initialized())
			m_waterSparklesTexture->Init();

		DX8Wrapper::Set_DX8_Texture(1,m_waterSparklesTexture->Peek_D3D_Texture());	

		if (!m_waterNoiseTexture->Is_Initialized())
			m_waterNoiseTexture->Init();

		DX8Wrapper::Set_DX8_Texture(2,m_waterNoiseTexture->Peek_D3D_Texture());	

		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);

		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
		// Two output coordinates are used.
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);	
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
		D3DXMATRIX inv;
		float det;

		Matrix4x4 curView;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);
		D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);
		D3DXMATRIX scale;

		D3DXMatrixScaling(&scale, NOISE_REPEAT_FACTOR, NOISE_REPEAT_FACTOR,1);
		D3DXMATRIX destMatrix = inv * scale;
		D3DXMatrixTranslation(&scale, m_riverVOrigin, m_riverVOrigin,0);
		destMatrix = destMatrix*scale;
		DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE2, *(Matrix4x4*)&destMatrix);

	}
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DSAMP_MINFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DSAMP_MINFILTER, D3DTEXF_LINEAR );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR );
	if (m_trapezoidWaterPixelShader){
		DX8Wrapper::_Get_D3D_Device()->SetPixelShaderConstantF(0,   D3DXVECTOR4(REFLECTION_FACTOR, REFLECTION_FACTOR, REFLECTION_FACTOR, 1.0f), 1);
		DX8Wrapper::Set_Pixel_Shader(m_trapezoidWaterPixelShader);
		if (waterFoam()) {
			DX8Wrapper::Set_DX8_Render_State(D3DRS_TEXTUREFACTOR, waterFoamFactor(m_riverVOrigin, 0.0f, 0.0f));
			DX8Wrapper::Set_Pixel_Shader(m_trapezoidWaterFoamPixelShader);
		}
		setupModernWaterShader(FALSE,heightCorrection,waveCage,rotorHeight,turnFlow);
	}
}

//-------------------------------------------------------------------------------------------------
//Draw a 4 sided flat water area.
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::drawTrapezoidWater(Vector3 points[4])
{
#if ZH_MODERN_WATER
	if (m_useModernWater && m_trapezoidWaterPixelShader) { drawModernWaterPatch(points,FALSE); return; }
#endif
	Vector3 origin(points[0]);
	Vector3 uVec1(points[1]);
	Vector3 vVec1(points[3]);
	Vector3 uVec2(points[2]);
	Vector3 vVec2(points[2]);
	uVec2 -= vVec1;
	vVec2	-= uVec1;
	uVec1 -= origin;
	vVec1 -= origin;
	Int uCount = (uVec1.Length()+uVec2.Length()) / (8*MAP_XY_FACTOR);
	if (uCount<1) uCount = 1;
	Int vCount = (vVec1.Length()+vVec2.Length()) / (8*MAP_XY_FACTOR);
	if (vCount<1) vCount = 1;	

	if (uCount>50) uCount = 50;
	if (vCount>50) vCount = 50;

	static Bool doWobble = true;

	Int rectangleCount = uCount*vCount;

	uCount++;
	vCount++;

	Int i, j;
	//allocate 2 triangles per side with 3 indices per triangle
	DynamicIBAccessClass ib_access(BUFFER_TYPE_DYNAMIC_DX8,(rectangleCount+1)*2*3);
	{
		DynamicIBAccessClass::WriteLockClass lockib(&ib_access);
 		UnsignedShort *curIb = lockib.Get_Index_Array();
		try {
		for (j=0; j<vCount-1; j++)
		{	for (i=0; i<uCount-1; i++)
			{
				//triangle 1
				curIb[0] = (j)*uCount + i;
				curIb[1] = (j+1)*uCount + i+1;
				curIb[2] = (j+1)*uCount + i;

				//triangle 2
				curIb[3] = (j)*uCount + i;
				curIb[4] = (j)*uCount + i+1;
				curIb[5] = (j+1)*uCount + i+1;

				curIb += 6;	//skip the 6 indices we just added.
			}
		}
		IndexBufferExceptionFunc();
		} catch(...) {
			IndexBufferExceptionFunc();
		}
	}

	Real	waterFactor=150;
	Real shadeR=TheWaterTransparency->m_standingWaterColor.red;
	Real shadeG=TheWaterTransparency->m_standingWaterColor.green;
	Real shadeB=TheWaterTransparency->m_standingWaterColor.blue;

	//If the water color is not overridden, use legacy lighting code.
	if ( shadeR==1.0f && shadeG==1.0f && shadeB==1.0f)
	{
		shadeR = TheGlobalData->m_terrainAmbient[0].red;
		shadeG = TheGlobalData->m_terrainAmbient[0].green;
		shadeB = TheGlobalData->m_terrainAmbient[0].blue;

		//Add in diffuse lighting from each terrain light
		for (Int lightIndex=0; lightIndex < TheGlobalData->m_numGlobalLights; lightIndex++)
		{
			if (-TheGlobalData->m_terrainLightPos[lightIndex].z > 0)
			{	shadeR += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].red;
				shadeG += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].green;
				shadeB += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].blue;
			}
		}

		//Get water material colors
		Real waterShadeR = (m_settings[m_tod].waterDiffuse & 0xff) / 255.0f;
		Real waterShadeG = ((m_settings[m_tod].waterDiffuse >> 8) & 0xff) / 255.0f;
		Real waterShadeB = ((m_settings[m_tod].waterDiffuse >> 16) & 0xff) / 255.0f;

		shadeR=shadeR*waterShadeR*255.0f;
		shadeG=shadeG*waterShadeG*255.0f;
		shadeB=shadeB*waterShadeB*255.0f;
	}
	else
	{
		shadeR=shadeR*255.0f;
		shadeG=shadeG*255.0f;
		shadeB=shadeB*255.0f;

		if (shadeR == 0 && shadeG == 0 && shadeB == 0)
		{	//special case where we disable lighting
			shadeR=255;
			shadeG=255;
			shadeB=255;
		}
	}

	Int diffuse=REAL_TO_INT(shadeB) | (REAL_TO_INT(shadeG) << 8) | (REAL_TO_INT(shadeR) << 16);

	//Keep diffuse from lighting calculations but substitute custom alpha
	diffuse |= m_settings[m_tod].waterDiffuse & 0xff000000;	//copy alpha/opacity from ini setting

	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,(rectangleCount+1)*2);

//#define WAVY_WATER
//#define FEATHER_LAYER_COUNT (3) //LORENZEN
//#define FEATHER_LAYER_THICKNESS (2.5f)
//#define FEATHER_WATER

//#ifdef WAVY_WATER // the NEW WATER a'la LORENZEN
	if ( TheGlobalData->m_featherWater )
	{

		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* vb=lock.Get_Formatted_Vertex_Array();

		Real phase = 0;
		Real mapCoeff = PI/(4*MAP_XY_FACTOR);
		Real wave = 0;
		Real amplitude = 0.5f;

		//The first (high order) byte is the Alpha value for this patch
		// It needs to be set proportional to the number of feather layers
		// this comes from TheGlobalData->m_featherWater, which is a count of layers

		Int Alpha = 0;
		if ( TheGlobalData->m_featherWater == 5) Alpha = 80;
		if ( TheGlobalData->m_featherWater == 4) Alpha = 110;
		if ( TheGlobalData->m_featherWater == 3) Alpha = 140;
		if ( TheGlobalData->m_featherWater == 2) Alpha = 200;
		if ( TheGlobalData->m_featherWater == 1) Alpha = 255;

		//Keep diffuse from lighting calculations but substitute custom alpha
		Int customDiffuse = (diffuse & 0x00ffffff) | (Alpha<< 24);//(0x80 << 16)|(0x90 << 8)|0xa0;

		for (j=0; j<vCount; j++)
		{
			Real dv = j;
			dv /= (vCount-1);
			for (i=0; i<uCount; i++)
			{
				Real du = i;
				du /= (uCount-1);
				Vector3 vertex = origin;
				vertex += uVec1*du;
				vertex += vVec1*dv;
				vertex += (dv)*(du)*(vVec2-vVec1);

				vb->x=vertex.X;
				vb->y=vertex.Y;

				// common to all the waving effects
				phase = 25 * m_riverVOrigin + vertex.X * mapCoeff;
				wave = (sin(phase) - 1.0f) * amplitude;

				vb->z = (vertex.Z + wave);
				vb->diffuse = customDiffuse;
				vb->u1 = (vertex.X/waterFactor) + 0.02*cos(11*m_riverVOrigin)*wave;
				vb->v1 = (vertex.Y/waterFactor) + 0.02*cos(5*m_riverVOrigin)*wave;
				vb->u2 = vertex.X/BUMP_SIZE;
				vb->v2 = vertex.Y/BUMP_SIZE + 0.3f*vertex.X/BUMP_SIZE;
				vb->nx = 0;
				vb->ny = 0;
				vb->nz = 1.0f;
				vb++;
			}
		}
	}
//#else // STILL THE OLD FLAT WATER
	else

	{
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* vb=lock.Get_Formatted_Vertex_Array();

		//Pulling some constants out of the inner loops to improve performance -MW
		Real constA=0.02*cos(11*m_riverVOrigin);
		Real constB=0.02*cos(5*m_riverVOrigin);
		Real constC=25*m_riverVOrigin;
		Real ooWaterFactor = 1.0f/waterFactor;
		const Real constD=PI/(4*MAP_XY_FACTOR);
		Real constE=1.0f/(Real)(vCount-1);
		Real constF=1.0f/(Real)(uCount-1);

		for (j=0; j<vCount; j++)
		{
			Real dv = (Real)j * constE;

			for (i=0; i<uCount; i++)
			{
				Real du = (Real)i * constF;
				Vector3 vertex = origin;
				vertex += uVec1*du;
				vertex += vVec1*dv;
				vertex += (dv)*(du)*(vVec2-vVec1);

				vb->x=vertex.X;
				vb->y=vertex.Y;
				vb->z=vertex.Z;

				vb->diffuse= diffuse;
				//Old slower version
 				//vb->u1=(vertex.X/waterFactor) + 0.02*cos(11*m_riverVOrigin)*sin(25*m_riverVOrigin+vertex.X*PI/(4*MAP_XY_FACTOR));
 				//vb->v1=(vertex.Y/waterFactor) + 0.02*cos(5*m_riverVOrigin)*sin(25*m_riverVOrigin+vertex.Y*PI/(4*MAP_XY_FACTOR));
				vb->u1=vertex.X*ooWaterFactor + constA*WWMath::Fast_Sin(constC+vertex.X*constD);
				vb->v1=vertex.Y*ooWaterFactor + constB*WWMath::Fast_Sin(constC+vertex.Y*constD);
				vb->u2 = vertex.X/BUMP_SIZE;
				//Old slower version
 				//vb->v2 = vertex.Y/BUMP_SIZE + 0.3f*vertex.X/BUMP_SIZE;
				vb->v2 = (vertex.Y+0.3f*vertex.X)/BUMP_SIZE;
				vb->nx = 0;
				vb->ny = 0;
				vb->nz = 1.0f;
				vb++;
			}
		}
	}

//#endif // OLD VS NEW WATER


	Matrix3D tm(1);

	DX8Wrapper::Set_Transform(D3DTS_WORLD,tm);	//position the water surface
	DX8Wrapper::Set_Index_Buffer(ib_access,0);
	DX8Wrapper::Set_Vertex_Buffer(vb_access);

	const unsigned oldTextureFactor = DX8Wrapper::Get_DX8_Render_State(D3DRS_TEXTUREFACTOR);	//the foam borrows it
	setupFlatWaterShader();// lorenzen sez use the alpha shader

	//If video card supports it and it's enabled, feather the water edge using destination alpha
	if (DX8Wrapper::getBackBufferFormat() == WW3D_FORMAT_A8R8G8B8 && TheGlobalData->m_showSoftWaterEdge && TheWaterTransparency->m_transparentWaterDepth !=0
		&& waterFoam() && !TheWaterTransparency->m_additiveBlend)
	{	// The foam program feathers per pixel instead, by the same curve the shoreline tiles write into
		// the frame's alpha (BaseHeightMapRenderObjClass::updateShorelineTile): the depth over
		// TransparentWaterDepth * TransparentWaterMinOpacity, held at TransparentWaterMinOpacity.
		// The source alpha has to stay the blend factor, or the shallow foam would fade out with it.
		DX8Wrapper::Set_DX8_Render_State(D3DRS_TEXTUREFACTOR, waterFoamFactor(m_riverVOrigin,
			TheWaterTransparency->m_transparentWaterDepth * TheWaterTransparency->m_minWaterOpacity,
			TheWaterTransparency->m_minWaterOpacity));
	}
	else if (DX8Wrapper::getBackBufferFormat() == WW3D_FORMAT_A8R8G8B8 && TheGlobalData->m_showSoftWaterEdge && TheWaterTransparency->m_transparentWaterDepth !=0)
	{		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_DESTALPHA );
			if (!TheWaterTransparency->m_additiveBlend)
				DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_INVDESTALPHA );
	}

 	RenderUInt32 cull;
	DX8Wrapper::_Get_D3D_Device()->GetRenderState(D3DRS_CULLMODE, &cull);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);


//#ifdef FEATHER_WATER // the NEW WATER a'la LORENZEN

//	int layer = 0;//LORENZEN
//	for (layer = 0; layer < FEATHER_LAYER_COUNT; ++layer)//LORENZEN
//#endif // FEATHER_WATER
	{
//#ifdef WAVY_WATER // the NEW WATER a'la LORENZEN

		//increment the depth of the water's surface for every vert in the buffer
//#ifdef  FEATHER_WATER
//		VertexFormatXYZNDUV2 *vertBuf = vertexBufferStart;
//		while (vertBuf < vertexBufferStart + vCount * uCount)
//		{
//			vertBuf->z *= FEATHER_LAYER_THICKNESS;
//			++vertBuf;
//		}
//#endif // FEATHER_WATER
//#endif //WAVY_WATER
		DX8Wrapper::Draw_Triangles(	0,rectangleCount*2, 0,	(rectangleCount+1)*2);//lorenzen thinks this is where to itereate the soft shoreline effect
	}



	if (false) {
		DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE,D3DFILL_WIREFRAME);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE , false);
		DX8Wrapper::Draw_Triangles(	0,rectangleCount*2, 0,	(rectangleCount+1)*2);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE , true);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_FILLMODE,D3DFILL_SOLID);
	}

	if (m_riverWaterPixelShader) DX8Wrapper::Set_Pixel_Shader(NULL);
	if (waterFoam())
		DX8Wrapper::Set_DX8_Render_State(D3DRS_TEXTUREFACTOR, oldTextureFactor);
	//Restore alpha blend to default values since we may have changed them to feather edges.
	if (!TheWaterTransparency->m_additiveBlend)
	{	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA );
		DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA );
	}
	else
	{
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE );
		DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ONE );
	}

	if (TheTerrainRenderObject->getShroud())
	{
		if (m_trapezoidWaterPixelShader)
		{	//shroud was applied in stage3 of main pass so just need to restore state here.
			W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);
			DX8Wrapper::Set_DX8_Texture(3,NULL);	//free possible reference to shroud texture
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_EQUAL);
		}
		else
		{	//do second pass to apply the shroud on water plane for cards that can't do it in main pass.
			W3DShaderManager::setTexture(0,TheTerrainRenderObject->getShroud()->getShroudTexture());
			W3DShaderManager::setShader(W3DShaderManager::ST_SHROUD_TEXTURE, 0);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
			//Shroud shader uses z-compare of EQUAL which wouldn't work on water because it doesn't
			//write to the zbuffer.  Change to LESSEQUAL.
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
			DX8Wrapper::Draw_Triangles(	0,rectangleCount*2, 0,	(rectangleCount+1)*2);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_EQUAL);
			W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);
		}
	}

	DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, cull);
}


//-------------------------------------------------------------------------------------------------
//debug version where moon rotates with the camera	(always upright on screen)
//-------------------------------------------------------------------------------------------------
#if 0
void WaterRenderObjClass::renderSkyBody(Matrix3D *mat)
{	
	Vector3 vRight,vUp,V0,V1,V2,V3;

	mat->Get_X_Vector(&vRight);
	mat->Get_Y_Vector(&vUp);

	//calculate offsets from quad center to each of the 4 corners
	//	0-----1
	//  |    /|
	//  |  /  |
	//	|/    |
	//  3-----2
	V0=-vRight+vUp;
	V2=vRight+vUp;
	V2=vRight-vUp;
	V3=-vRight-vUp;

	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);
	DX8Wrapper::Set_Shader(ShaderClass::/*_PresetAdditiveShader*//*_PresetOpaqueShader*/_PresetAlphaShader);
//	DX8Wrapper::Set_Texture(0,setting->skyBodyTexture);

	DX8Wrapper::Set_Texture(0,m_alphaClippingTexture);

	//draw an infinite sky plane
	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,4);
	{
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* verts=lock.Get_Formatted_Vertex_Array();
		if(verts)
		{
			verts[0].x=SKYBODY_SIZE*V0.X;
			verts[0].y=SKYBODY_SIZE*V0.Y;
			verts[0].z=SKYBODY_SIZE*V0.Z;
			verts[0].u2=0;
			verts[0].v2=1;
			verts[0].diffuse=0xffffffff;

			verts[1].x=SKYBODY_SIZE*V1.X;
			verts[1].y=SKYBODY_SIZE*V1.Y;
			verts[1].z=SKYBODY_SIZE*V1.Z;
			verts[1].u2=1;
			verts[1].v2=1;
			verts[1].diffuse=0xffffffff;

			verts[2].x=SKYBODY_SIZE*V2.X;
			verts[2].y=SKYBODY_SIZE*V2.Y;
			verts[2].z=SKYBODY_SIZE*V2.Z;
			verts[2].u2=1;
			verts[2].v2=0;
			verts[2].diffuse=0xffffffff;

			verts[3].x=SKYBODY_SIZE*V3.X;
			verts[3].y=SKYBODY_SIZE*V3.Y;
			verts[3].z=SKYBODY_SIZE*V3.Z;
			verts[3].u2=0;
			verts[3].v2=0;
			verts[3].diffuse=0xffffffff;
		}
	}

	DX8Wrapper::Set_Index_Buffer(m_indexBuffer,0);
	DX8Wrapper::Set_Vertex_Buffer(vb_access);

	Matrix3D tm(1);
	//set postion of skybody in world
//	tm.Set_Translation(Vector3(40,0,0));
	DX8Wrapper::Set_Transform(D3DTS_WORLD,tm);

	DX8Wrapper::Draw_Triangles(	0,2, 0,	4);	//draw a quad, 2 triangles, 4 verts
}
#endif

/* The save's grid data (the snapshot that was here) is WaterGrid::xfer's; W3DTerrainVisual::xfer
	 still writes it in the same place. */


namespace WaterWaveHeading {
bool Supported()
{
#if ZH_VULKAN_WATER
	return PosixWaterGpuAvailable(DX8Wrapper::_Get_D3D_Device());
#else
	return false;
#endif
}
}

namespace WaterUnderwaterClarity {
bool Supported()
{
#if ZH_VULKAN_WATER
	return PosixWaterGpuAvailable(DX8Wrapper::_Get_D3D_Device());
#else
	return false;
#endif
}
}
