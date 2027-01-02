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
// Private WW3D/SDL legacy resource bridge. Engine policy headers stay renderer-neutral.
#pragma once
#include "Platform/RenderLighting.h"
#include "Platform/RenderEffects.h"
#include "Platform/RenderParticles.h"
#include "Platform/RenderTeamGlow.h"
#include "Platform/RenderWaterFoam.h"
#include "Platform/RenderPost.h"
#include "Platform/RendererCapabilities.h"
#include "Platform/RendererName.h"
#include "Platform/RenderWarmup.h"

struct IDirect3DDevice9;
struct IDirect3DBaseTexture9;
struct IDirect3DTexture9;
struct IDirect3DSurface9;
// Raw resource hooks are limited to legacy WW3D render-target producers.
namespace RenderPost {
void SetSceneStandIn(IDirect3DBaseTexture9 *, IDirect3DSurface9 *);
}
struct LegacyPostEnvironment : RenderPost::EnvironmentValues {
    IDirect3DBaseTexture9 *Sky = nullptr, *Shroud = nullptr;
};
#if defined(ZH_RENDERER_SDL_GPU)
RenderWarmupStats Preload_Render_Pipelines(IDirect3DDevice9 *, bool, const RenderWarmupOptions &);
namespace RenderLighting {
void SetHeadlights(IDirect3DDevice9 *, const float *, unsigned, const float[3]);
void SetBlastLights(IDirect3DDevice9 *, const float *, unsigned);
bool LightsPerPixel(IDirect3DDevice9 *);
bool PrepareTerrainLighting(IDirect3DDevice9 *);
void UseTerrainCpuLighting(IDirect3DDevice9 *);
bool SetTerrainHeights(IDirect3DDevice9 *, const unsigned char *, unsigned, unsigned);
bool HoldsTerrainHeights(IDirect3DDevice9 *);
void SetTerrainLight(IDirect3DDevice9 *, const float *);
void SetCloudShadowFade(IDirect3DTexture9 *, float fade);
void SetTerrainRelight(IDirect3DDevice9 *, bool);
bool SetTerrainReliefMap(IDirect3DDevice9 *, const unsigned char *, unsigned, unsigned);
bool HoldsTerrainRelief(IDirect3DDevice9 *);
void SetTerrainRelief(IDirect3DDevice9 *, bool);
void SetHemiAmbient(IDirect3DDevice9 *, bool);
void SetEmissive(IDirect3DDevice9 *, bool);
void SetTeamGlow(IDirect3DDevice9 *, bool);
void AllowTeamGlow(IDirect3DDevice9 *, bool);
void SetEnvironments(IDirect3DDevice9 *, const VertexEnvironment &full, const VertexEnvironment *staticOnly);
}

namespace RenderEffects {
void AllowDrawEffects(IDirect3DDevice9 *, bool);
bool DrawEffectsAvailable(IDirect3DDevice9 *);
bool TakesDrawEffect(IDirect3DDevice9 *, unsigned);
void SetDrawEffect(IDirect3DDevice9 *, unsigned, const float[4]);
unsigned RequestedDrawEffect(IDirect3DDevice9 *, float[4]);
bool WorldEffectsAvailable(IDirect3DDevice9 *);
}

namespace RenderParticles {
void AllowEnhancements(IDirect3DDevice9 *, bool);
void SetSoftParticles(IDirect3DDevice9 *, bool);
void SetFireLook(IDirect3DDevice9 *, bool);
void TakeSceneDepth(IDirect3DDevice9 *);
}

namespace RenderTeamGlow {
void SetDraw(IDirect3DDevice9 *, bool marked);
bool Available(IDirect3DDevice9 *);
}

namespace RenderWaterFoam {
bool Available(IDirect3DDevice9 *);
bool Ready(IDirect3DDevice9 *);
}

namespace RenderPost {
void BeginMain(IDirect3DDevice9 *, const Settings &);
void SetEnvironment(IDirect3DDevice9 *, const LegacyPostEnvironment &);
void SetWarps(IDirect3DDevice9 *, const Warp *, unsigned);
void SetHeatSplats(IDirect3DDevice9 *, const float *, unsigned);
bool EnvironmentAvailable(IDirect3DDevice9 *);
bool DistortionAvailable(IDirect3DDevice9 *);
bool SunShaftsAvailable(IDirect3DDevice9 *);
bool SoftShroudAvailable(IDirect3DDevice9 *);
void SetShroud(IDirect3DDevice9 *, IDirect3DBaseTexture9 *, float, bool, float, bool);
unsigned BeginView(IDirect3DDevice9 *, bool, float, float, bool);
void EndView(IDirect3DDevice9 *, unsigned);
void Sky(IDirect3DDevice9 *);
void OpaqueScene(IDirect3DDevice9 *, bool allowWorldAO);
void BeforeTransparent(IDirect3DDevice9 *);
void FinishScene(IDirect3DDevice9 *, bool fallback);
bool ReplacesLegacyBloom(IDirect3DDevice9 *);
bool SceneActive(IDirect3DDevice9 *);
void SetSceneStandIn(IDirect3DDevice9 *, IDirect3DBaseTexture9 *, IDirect3DSurface9 *);
void SetGlowDraw(IDirect3DDevice9 *, bool);
}

// Null/headless devices and missing providers return false. Never reads user options.
bool PosixRenderer_Supports_Feature(IDirect3DDevice9 *device, RendererFeature feature);
// Program-lifetime provider registration; the query remains false when its module is not linked.
// Callbacks only inspect implemented hardware/backend support, never options or active scene state.
bool PosixRenderer_Register_Feature_Provider(RendererFeature feature, bool (*provider)(IDirect3DDevice9 *));

bool PosixRenderer_Has_Gpu(IDirect3DDevice9 *device);
void PosixRenderer_Set_Scene_Samples(IDirect3DDevice9 *device, unsigned requested);
unsigned PosixRenderer_Scene_Samples(IDirect3DDevice9 *device);
RendererPresentation Renderer_Current_Presentation(IDirect3DDevice9 *device);
const char *Renderer_GPU_Driver(IDirect3DDevice9 *device);

#endif
