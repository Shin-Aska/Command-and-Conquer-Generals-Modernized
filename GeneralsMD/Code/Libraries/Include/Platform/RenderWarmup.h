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
// Optional SDL renderer warmup. Both Vulkan builds share the same pipeline cache.
// Prepare reusable GPU resources before the first visible scene. No simulation ticks run here.
#pragma once

struct RenderWarmupStats
{
    unsigned Programs = 0, Pipelines = 0, Attempts = 0, Failed = 0, Pending = 0;
    double Milliseconds = 0, WaitMilliseconds = 0;
    bool Limited = false;
};

enum class RenderWarmupPhase
{
    Bounded,
    CollectShaders, // Options collects sources without creating shaders or pipelines.
    PrepareMaps, PollMaps, CancelMaps, // Compile Missing, independent of the current scene.
    BeginMapLoad,
    FinishMapLoad,
#ifdef __linux__
    RefreshMapView, // Keep the GPU active during the fade.
#endif
};

// Union of the registered maps' surface requirements. The renderer expands
// these into shared material variants, never one set of pipelines per map.
struct MapPipelineBatch
{
    bool Lakes = false, Rivers = false, FloodGrid = false;
    RenderWarmupStats Stats;
};

struct RenderWarmupOptions
{
    RenderWarmupPhase Phase = RenderWarmupPhase::Bounded;
    void (*RefreshLoadingScreen)() = nullptr;
    bool ShellMap = false; // Only the first animated menu, behind the title screen.
    bool ScreenSpace = false;
    bool Mirror = false;
    bool HdrScene = false;
    bool ModernEffects = false;
    unsigned DirectionalLights = 0;
    unsigned ShroudWidth = 0, ShroudHeight = 0;
    bool Heat = false;
    int RenderScalePercent = 100;
    bool SunShafts = false;
    bool HemiAmbient = false;
    bool TeamGlow = false;
    bool ShadowMap = false;
    bool SmokeShadows = false;
    bool TerrainRelief = false;
    bool TreeCanopy = false;
    bool EnhancedGrass = false;
    bool LeafLighting = false;
    bool SmokeGlow = false;
    bool Additive = false;
    bool MapSurfacesKnown = false;
    bool MainLevel = false;
    bool OtherLevels = false;
    bool Rivers = false;
    bool RiverFft = false;
    bool AircraftRipples = false;
    bool OpenSea = false;
    bool FloodGrid = false;
};

#if !defined(ZH_RENDERER_SDL_GPU)
inline RenderWarmupStats Preload_Render_Pipelines(bool, const RenderWarmupOptions & = {}) { return {}; }
#else
RenderWarmupStats Preload_Render_Pipelines(bool modernWater, const RenderWarmupOptions &options = {});
void Collect_Render_Effect_Shaders();
struct IDirect3DDevice9;
class IDirect3DBaseTexture9;
unsigned Prewarm_Map_Effects(IDirect3DDevice9 *device, bool particles, bool hdr);
bool Preload_Render_Image(IDirect3DDevice9 *device, IDirect3DBaseTexture9 *texture);
bool Finish_Render_Warmup_Frame(IDirect3DDevice9 *device);
#endif
