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
// Precompile common draws from local state descriptions. Map loading dispatches the finite
// set early and reconciles restored materials before releasing the loading screen.
#include "LegacyRenderDispatch.h"
#include "PosixDevice9.h"
#include "SdlGpuFrame.h"
#include "SdlResourceMirror.h"
#include "SdlLegacyPipeline.h"
#include "SdlProgramCache.h"
#include "SdlPostAtmosphere.h"
#include "ffshader.h"
#include "ffvertex.h"
#include "engineshader.h"
#include "Platform/RigidOrderedRanges.h"
#include "Platform/RigidOrderedShader.h"
#include "Platform/WaterFftSampling.h"
#include "Platform/WaterCleanSpectrum.h"
#include "Platform/WaterPerformanceSettings.h"
#include "SdlWaterRayFilter.h"
#include "SdlGpuBackend.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cstring>

namespace {
enum MaterialBlend {
    Opaque, Alpha, Additive, Projected, Glow, AlphaDepthWrite, OpaqueReadOnly, OnePlusOne, OnePlusOneEqual,
    DestinationAlpha, Multiply, GrassContact, ScreenShadow, ScreenAlpha, TerrainShadow, ShadowVolume
};
struct PipelineTarget {
    unsigned colour, depth, writeMask;
    bool multisample = false;
    unsigned stencilWrite = 0, stencilRead = 0xff;
    D3DPRIMITIVETYPE primitive = D3DPT_TRIANGLELIST;
    unsigned casterStride = 0;
    bool scaledWater = false;
    bool waterSurface = false;
};

VertexPipelineDescription vertexDescription(unsigned fvf, unsigned stages, bool lit, unsigned lights = 0)
{
    VertexPipelineDescription v;
    std::memset(&v, 0, sizeof(v));
    v.FVF = fvf;
    v.LightingEnabled = lit;
    v.ColourVertexEnabled = true;
    v.LocalViewer = true;
    const bool litVertexColour = lit && fvf == (D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    v.DiffuseMaterialSource = (fvf & D3DFVF_DIFFUSE) && (!lit || litVertexColour) ? D3DMCS_COLOR1 : D3DMCS_MATERIAL;
    // The common lit single-UV coloured mesh uses vertex ambient too; multi-UV meshes use material.
    v.AmbientMaterialSource = litVertexColour ? D3DMCS_COLOR1 : D3DMCS_MATERIAL;
    v.LightCount = lit ? lights : 0;
    for (unsigned i = 0; i < v.LightCount; ++i)
        v.Lights[i].Type = i == 0 ? D3DLIGHT_DIRECTIONAL : D3DLIGHT_POINT;
    v.StageCount = stages;
    for (unsigned i = 0; i < stages; ++i) v.Stages[i].TextureCoordinateIndex = i;
    return v;
}

CombinerDescription pixelDescription(unsigned mode, bool alpha, bool receives)
{
    CombinerDescription p;
    std::memset(&p, 0, sizeof(p));
    p.StageCount = mode == 1 || mode == 2 ? 2 : 1;
    p.PixelPipeline.AlphaTestEnabled = alpha;
    p.PixelPipeline.AlphaFunction = D3DCMP_GREATEREQUAL;
    p.ShadowReceiving = receives;
    for (unsigned i = 0; i < p.StageCount; ++i) {
        CombinerStage &s = p.Stages[i];
        s.ColourOperation = s.AlphaOperation = D3DTOP_MODULATE;
        s.ColourArgument0 = s.AlphaArgument0 = D3DTA_CURRENT;
        s.ColourArgument1 = s.AlphaArgument1 = D3DTA_TEXTURE;
        s.ColourArgument2 = s.AlphaArgument2 = i ? D3DTA_CURRENT : D3DTA_DIFFUSE;
        s.TextureCoordinateIndex = i;
        s.TextureBound = true;
    }
    if (mode == 1) p.Stages[1].AlphaOperation = D3DTOP_SELECTARG2; // shroud preserves object alpha
    if (mode == 2) p.Stages[1].TextureCoordinateIndex = 0;
    if (mode == 3) {
        CombinerStage &s = p.Stages[0];
        s.ColourOperation = s.AlphaOperation = D3DTOP_SELECTARG1;
        s.ColourArgument1 = s.AlphaArgument1 = D3DTA_DIFFUSE;
        s.ColourArgument2 = s.AlphaArgument2 = D3DTA_CURRENT;
        s.TextureBound = false;
    }
    return p;
}

void project(VertexPipelineDescription &v, unsigned stage)
{
    v.Stages[stage].TextureCoordinateIndex = D3DTSS_TCI_CAMERASPACEPOSITION;
    v.Stages[stage].TextureTransformFlags = D3DTTFF_COUNT2;
}

// Keep all program generation on the render thread. Only the completed native
// pipeline keys (including the exact attachment formats) go to the workers.
struct PipelineWarmup
{
    SdlGpuFrame &gpu;
    SdlProgramCache &programs;
    SdlPipelineCache &pipelines;
    const RenderWarmupOptions &options;
    bool modernWater;
    unsigned pipelineLimit, budgetMS;
    RenderWarmupStats result{};
    const Uint64 budgetStart = SDL_GetTicksNS();
    const bool mapLoad = options.Phase != RenderWarmupPhase::Bounded;
    const bool beginLoad = options.Phase == RenderWarmupPhase::BeginMapLoad;
    bool shadersOnly = false;

    static constexpr unsigned mesh = D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1;
    static constexpr unsigned coloured = mesh | D3DFVF_DIFFUSE;
    static constexpr unsigned dual = D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX2;
    static constexpr unsigned decal = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1;
    const bool fftWater = modernWater && WaterFftSampling::Enabled();
    const bool cleanWater = fftWater && WaterCleanSpectrum::Enabled();
    const bool waterArray = fftWater && WaterFftSampling::ArrayOutputEnabled() &&
        SDL_GPUTextureSupportsFormat(gpu.Device(), SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT,
            SDL_GPU_TEXTURETYPE_2D_ARRAY, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    const bool rayWater = modernWater && options.ScreenSpace && SdlWaterRayFilterSupported(gpu.Device());
    const bool hdrScene = options.HdrScene &&
        SDL_GPUTextureSupportsFormat(gpu.Device(), SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    const unsigned backFormat = SdlGpuFrame::Target_Format();
    const unsigned sceneFormat = hdrScene ? unsigned(SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT) : backFormat;
    static constexpr unsigned rgb = D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE;
    const PipelineTarget sceneTarget{sceneFormat, gpu.Depth_Format(), rgb, mapLoad && gpu.Scene_Samples() != 0};
    const PipelineTarget singleSampleTarget{sceneFormat, gpu.Depth_Format(), rgb};
    // W3DScene writes the player's colour index, then marks occluding
    // buildings in the high bit. These passes bypass MSAA and depth replay.
    const PipelineTarget occludee{sceneFormat, gpu.Depth_Format(), rgb, false, 0xff};
    const PipelineTarget occluder{sceneFormat, gpu.Depth_Format(), rgb, false, 0x80};
    const PipelineTarget reflectionTarget{backFormat, gpu.Depth_Format(), rgb};
    const PipelineTarget defaultTarget{backFormat, gpu.Depth_Format(), rgb | D3DCOLORWRITEENABLE_ALPHA};
    const PipelineTarget shadowTarget{0, unsigned(SDL_GPU_TEXTUREFORMAT_D32_FLOAT), 0};
    const bool mapReflections = modernWater && options.Mirror &&
        (options.MainLevel || options.OtherLevels || options.Rivers);

    bool limited()
    {
        if (mapLoad) return false;
        result.Limited = result.Attempts >= pipelineLimit ||
            SDL_GetTicksNS() - budgetStart >= Uint64(budgetMS) * 1000000;
        return result.Limited;
    }

    void submit(const SdlPipelineKey &key)
    {
        ++result.Attempts;
        if (options.Phase == RenderWarmupPhase::PrepareMaps) {
            if (!pipelines.Queue(key, true)) ++result.Failed;
            return;
        }
        if (mapLoad && pipelines.Queue(key)) return;
        // A device without workers builds on the final pass, still behind the loading screen.
        if (!beginLoad && !pipelines.Pipeline(key)) ++result.Failed;
    }

    void draw(const VertexPipelineDescription &v, const SdlProgram &vs, const SdlProgram &ps,
              MaterialBlend blend, unsigned cull, const PipelineTarget &target,
              bool orderedRigid = false, SDL_GPUShader *coverage = nullptr)
    {
        if (options.Phase == RenderWarmupPhase::CollectShaders) {
            if (orderedRigid && RigidOrderedRanges::Enabled()) programs.Ordered_Rigid_Vertex_Program(v);
            return;
        }
        if (!vs.Shader || !ps.Shader) { ++result.Failed; return; }
        if (shadersOnly || limited()) return;
        RenderUInt32 rs[PosixDevice9::RENDER_STATE_COUNT] = {};
        rs[D3DRS_FILLMODE] = D3DFILL_SOLID;
        rs[D3DRS_CULLMODE] = cull;
        const bool screen = blend == ScreenShadow || blend == ScreenAlpha;
        rs[D3DRS_ZENABLE] = !screen && (v.FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW ? D3DZB_FALSE : D3DZB_TRUE;
        rs[D3DRS_ZWRITEENABLE] = blend == Opaque || blend == AlphaDepthWrite || !target.colour;
        const bool equalDepth = blend == Projected || blend == OnePlusOneEqual;
        rs[D3DRS_ZFUNC] = screen ? D3DCMP_ALWAYS : equalDepth ? D3DCMP_EQUAL : D3DCMP_LESSEQUAL;
        if (target.stencilWrite) {
            rs[D3DRS_STENCILENABLE] = 1;
            rs[D3DRS_STENCILMASK] = target.stencilRead;
            rs[D3DRS_STENCILWRITEMASK] = target.stencilWrite;
            rs[D3DRS_STENCILFUNC] = D3DCMP_ALWAYS;
            rs[D3DRS_STENCILZFAIL] = rs[D3DRS_STENCILFAIL] = D3DSTENCILOP_KEEP;
            rs[D3DRS_STENCILPASS] = D3DSTENCILOP_REPLACE;
            if (blend == ShadowVolume) {
                rs[D3DRS_STENCILFUNC] = target.stencilRead == 0x80 ? D3DCMP_NOTEQUAL : D3DCMP_GREATEREQUAL;
                rs[D3DRS_STENCILPASS] = cull == D3DCULL_CW ? D3DSTENCILOP_INCR : D3DSTENCILOP_DECRSAT;
            }
        }
        rs[D3DRS_COLORWRITEENABLE] = target.writeMask;
        rs[D3DRS_ALPHABLENDENABLE] = blend != Opaque && blend != OpaqueReadOnly && blend != ShadowVolume;
        rs[D3DRS_SRCBLEND] = D3DBLEND_SRCALPHA;
        rs[D3DRS_DESTBLEND] = D3DBLEND_INVSRCALPHA;
        if (blend == DestinationAlpha) {
            rs[D3DRS_SRCBLEND] = D3DBLEND_DESTALPHA;
            rs[D3DRS_DESTBLEND] = D3DBLEND_INVDESTALPHA;
        } else if (blend == GrassContact) {
            rs[D3DRS_SRCBLEND] = D3DBLEND_ZERO;
            rs[D3DRS_DESTBLEND] = D3DBLEND_INVSRCCOLOR;
        } else if (blend == Projected || blend == TerrainShadow || blend == ScreenShadow || blend == Multiply) {
            rs[D3DRS_SRCBLEND] = blend == Multiply ? D3DBLEND_DESTCOLOR : D3DBLEND_ZERO;
            rs[D3DRS_DESTBLEND] = D3DBLEND_SRCCOLOR;
        } else if (blend == Glow || blend == Additive || blend == OnePlusOne || blend == OnePlusOneEqual) {
            if (blend == Glow) rs[D3DRS_SRCBLEND] = D3DBLEND_BLENDFACTOR;
            if (blend == OnePlusOne || blend == OnePlusOneEqual) rs[D3DRS_SRCBLEND] = D3DBLEND_ONE;
            rs[D3DRS_DESTBLEND] = D3DBLEND_ONE;
        }
        rs[D3DRS_BLENDOP] = D3DBLENDOP_ADD;
        SdlPipelineKey key;
        std::string refusal;
        if (!Sdl_Pipeline_Key(rs, target.primitive, vs.Shader, ps.Shader, v.FVF, target.colour, target.depth, key, refusal)) {
            ++result.Failed;
            return;
        }
        if (blend == TerrainShadow) {
            if (!Sdl_Prewarm_Projected_Terrain(gpu, v, key)) ++result.Failed;
            return;
        }
        key.ShadowCasterStride = target.casterStride;
        auto submitDraw = [&]() {
            submit(key);
            if (target.waterSurface) {
                auto *pixel = programs.Water_Surface_Program().Shader;
                if (pixel) submit(SdlPostAtmosphere::Water_Surface_Key(key, pixel));
                else ++result.Failed;
            }
            if (target.scaledWater) {
                SdlPipelineKey shade, composite;
                if (gpu.Water_Shading_Keys(key, shade, composite)) {
                    submit(shade);
                    submit(composite);
                } else ++result.Failed;
            }
            if (!target.multisample || !key.DepthTest) return;
            submit(gpu.Multisample_Key(key, coverage));
            if (key.DepthWrite) submit(gpu.Depth_Replay_Key(key));
        };
        submitDraw();
        if (orderedRigid && RigidOrderedRanges::Enabled() && pipelines.Rigid_Input_Supported(key.Layout.AttributeCount)) {
            key.VertexShader = programs.Ordered_Rigid_Vertex_Program(v).Shader;
            key.ShadowCasterStride = RigidOrderedShader::PipelineFlag | key.Layout.Stride;
            if (key.VertexShader) submitDraw(); else ++result.Failed;
        }
    }

    void world(VertexPipelineDescription v, const CombinerDescription &p, MaterialBlend blend,
               unsigned cull = D3DCULL_CW, bool orderedRigid = false, int enginePixel = ENGINE_SHADER_NONE,
               int engineVertex = ENGINE_SHADER_NONE, bool canopy = false)
    {
        if (limited() || (mapLoad && !options.ShadowMap && p.ShadowReceiving)) return;
        if (mapLoad && v.LightingEnabled) v.HemiAmbient = options.HemiAmbient;
        const auto &vs = engineVertex == ENGINE_SHADER_NONE ? programs.Vertex_Program(v)
            : programs.Engine_Vertex_Program(engineVertex);
        const auto &ps = enginePixel == ENGINE_SHADER_NONE ? programs.Pixel_Program(p)
            : programs.Engine_Pixel_Program(enginePixel, p.PixelPipeline);
        if (!mapLoad || (v.FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW) {
            draw(v, vs, ps, blend, cull, defaultTarget);
            return;
        }

        SDL_GPUShader *coverage = nullptr;
        if (sceneTarget.multisample && canopy) {
            auto leaves = p;
            leaves.PixelPipeline.AlphaToCoverage = true;
            coverage = programs.Pixel_Program(leaves).Shader;
        }
        draw(v, vs, ps, blend, cull, sceneTarget, orderedRigid, coverage);
        // The mirror reverses culling and uses a single-sample target without shadow receiving.
        // W3DGrassBuffer skips the inverted-culling pass entirely.
        if (mapReflections && engineVertex != ENGINE_SHADER_GRASS && !p.ShadowReceiving &&
            (cull != D3DCULL_NONE || sceneFormat != backFormat))
            draw(v, vs, ps, blend, cull == D3DCULL_CW ? D3DCULL_CCW : cull, reflectionTarget, orderedRigid);
    }

    void caster(VertexPipelineDescription v, const CombinerDescription &p, unsigned cull = D3DCULL_CW,
                int engineVertex = ENGINE_SHADER_NONE, MaterialBlend blend = Opaque)
    {
        if (limited() || (mapLoad && !options.ShadowMap)) return;
        v.HemiAmbient = false;
        const auto &vs = engineVertex == ENGINE_SHADER_NONE ? programs.Vertex_Program(v)
            : programs.Engine_Vertex_Program(engineVertex);
        draw(v, vs, programs.Sun_Pixel_Program(p, ENGINE_SHADER_NONE), blend, cull, shadowTarget);
    }

    enum class WaterMesh { Polygon, FloodGrid, Spillway };
    void waterSurface(int program, bool mainLevel, bool open, bool aircraft, unsigned cull,
                      WaterMesh meshType = WaterMesh::Polygon)
    {
        if (limited()) return;
        const bool grid = meshType == WaterMesh::FloodGrid;
        auto v = vertexDescription(grid ? dual & ~D3DFVF_NORMAL : dual, 4, false);
        project(v, 2);
        const bool river = program == ENGINE_SHADER_WATER_RIVER || program == ENGINE_SHADER_WATER_CLASSIC_RIVER;
        if (!modernWater) v.Stages[1].TextureCoordinateIndex = 0;
        if (river) v.Stages[3].TextureCoordinateIndex = 1;
        else project(v, 3);
        // Match the river's optional FFT current. The grid and spillway
        // already carry their heights in the vertices.
        const auto &vs = meshType == WaterMesh::Polygon && fftWater && (!river || options.RiverFft)
            ? programs.Water_Vertex_Program(v, river || waterArray, mainLevel, river) : programs.Vertex_Program(v);
        const auto &ps = programs.Engine_Pixel_Program(program, pixelDescription(0, false, false).PixelPipeline,
            open, mainLevel, rayWater, aircraft);
        const MaterialBlend blend = modernWater && options.Additive ? Additive : Alpha;
        auto target = singleSampleTarget;
        if (grid) target.primitive = D3DPT_TRIANGLESTRIP;
        // Any surface can enter the view after loading. Both the smaller
        // material pass and its full-size composite need their own keys.
        target.waterSurface = options.Phase == RenderWarmupPhase::PrepareMaps && options.ModernEffects;
        target.scaledWater = mapLoad && modernWater &&
            WaterPerformanceSettings::Applied().shadingDivisor > 1;
        draw(v, vs, ps, blend, cull, target);
        // A scripted camera transition can bypass bloom for one frame while
        // the flood is still visible. Its back buffer needs a different key.
        if (meshType != WaterMesh::Polygon && aircraft && sceneFormat != backFormat) {
            target.colour = backFormat;
            draw(v, vs, ps, blend, cull, target);
        }
        if (!modernWater && !river) draw(v, vs, ps, DestinationAlpha, cull, singleSampleTarget);
    }

    void waterMaterials(unsigned cull = D3DCULL_NONE)
    {
        if (!modernWater) {
            if (mapLoad) waterSurface(ENGINE_SHADER_WATER_CLASSIC_RIVER, false, false, false, cull);
            waterSurface(ENGINE_SHADER_WATER_CLASSIC_TRAPEZOID, false, false, false, cull);
            return;
        }
        // The full shoreline program can serve open sea, and its aircraft layout
        // can render an empty packet. Queue those general programs first.
        // Impacts, wakes and breaches use the event packet on any surface
        // even when aircraft effects are off.
        // The moving grid is a strip without normals. The falling sheet is a
        // two-sided triangle list. Both can first appear in the middle of a shot.
        const bool flood = mapLoad && options.FloodGrid;
        const bool ripples = mapLoad || !options.MapSurfacesKnown || options.AircraftRipples;
        const bool main = !options.MapSurfacesKnown || options.MainLevel;
        const bool other = options.OtherLevels || (main && !cleanWater);
        if (flood) {
            for (bool events : {true, false})
                waterSurface(ENGINE_SHADER_WATER_TRAPEZOID, false, false, events, D3DCULL_CW, WaterMesh::FloodGrid);
            waterSurface(ENGINE_SHADER_WATER_TRAPEZOID, false, false, true, D3DCULL_NONE, WaterMesh::Spillway);
        }
        for (bool open : {false, true}) {
            if (open && (!fftWater || (options.MapSurfacesKnown && !options.OpenSea))) break;
            for (bool aircraft : {true, false}) {
                if (aircraft && !ripples) continue;
                if (main && cleanWater)
                    waterSurface(ENGINE_SHADER_WATER_TRAPEZOID, true, open, aircraft, cull);
                if (other)
                    waterSurface(ENGINE_SHADER_WATER_TRAPEZOID, false, open, aircraft, cull);
                if (!open && options.Rivers)
                    waterSurface(ENGINE_SHADER_WATER_RIVER, false, false, aircraft, cull);
            }
        }
    }

    void terrainAndFoliage()
    {
        // Terrain and roads generate coordinates for the noise textures in different stages.
        auto ground = vertexDescription(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX2, 4, false);
        project(ground, 2);
        project(ground, 3);
        for (unsigned lighting = 0; lighting <= (options.TerrainRelief ? 2u : 1u); ++lighting) {
            auto p = pixelDescription(0, false, false);
            p.PixelPipeline.TerrainRelight = lighting != 0;
            p.PixelPipeline.TerrainRelief = lighting == 2;
            world(ground, p, Opaque, D3DCULL_CW, false, ENGINE_SHADER_TERRAIN_NOISE_2);
            for (unsigned fvf : {dual, decal}) {
                auto road = vertexDescription(fvf, 4, false);
                project(road, 1);
                project(road, 2);
                world(road, p, Alpha, D3DCULL_CW, false, ENGINE_SHADER_ROAD_NOISE_2);
            }
        }

        auto strip = vertexDescription(decal, 2, false);
        project(strip, 1);
        auto stripTarget = singleSampleTarget;
        stripTarget.primitive = D3DPT_TRIANGLESTRIP;
        draw(strip, programs.Vertex_Program(strip), programs.Pixel_Program(pixelDescription(2, false, false)),
            Alpha, D3DCULL_NONE, stripTarget);

        // Projected shroud, tree batches and individual canopies use different alpha tests
        // and coordinate sets. Only the multisampled colour pass substitutes coverage alpha.
        for (bool receives : {false, true}) {
            auto shroud = vertexDescription(coloured, 2, false);
            project(shroud, 1);
            auto projected = pixelDescription(2, true, receives);
            world(shroud, projected, AlphaDepthWrite, D3DCULL_NONE);
            // Bridges project the cloud onto stage 1 using the same vertex layout.
            projected.CloudShadowMask = 1u << 1;
            world(shroud, projected, AlphaDepthWrite, D3DCULL_NONE);
            auto leaves = pixelDescription(1, true, receives);
            leaves.LeafLighting = options.LeafLighting;
            world(shroud, leaves, Opaque, D3DCULL_NONE, false, ENGINE_SHADER_NONE, ENGINE_SHADER_TREES, options.TreeCanopy);
            leaves.Stages[1].TextureCoordinateIndex = 0;
            // W3DGrassBuffer uses leaf lighting for props and alpha-to-coverage
            // for field tufts. The close-up blades have solid silhouettes.
            world(shroud, leaves, Opaque, D3DCULL_NONE, false, ENGINE_SHADER_NONE, ENGINE_SHADER_GRASS);
            if (options.EnhancedGrass) {
                leaves.LeafLighting = false;
                world(shroud, leaves, Opaque, D3DCULL_NONE, false, ENGINE_SHADER_NONE, ENGINE_SHADER_GRASS, true);
                leaves.PixelPipeline.AlphaTestEnabled = false;
                world(shroud, leaves, Opaque, D3DCULL_NONE, false, ENGINE_SHADER_NONE, ENGINE_SHADER_GRASS);
                // Contact shading multiplies the ground and never receives sun shadows.
                if (!receives)
                    world(shroud, leaves, GrassContact, D3DCULL_NONE, false, ENGINE_SHADER_NONE, ENGINE_SHADER_GRASS);
            }
            // Individual trees can pick up point lights in addition to the sun.
            // Without either tree effect, models() covers the ordinary cutout.
            if (options.TreeCanopy || options.LeafLighting) {
                auto leaf = pixelDescription(0, true, receives);
                leaf.LeafLighting = options.LeafLighting;
                for (unsigned lights = 1; lights <= MAXIMUM_VERTEX_LIGHTS; ++lights) {
                    auto tree = vertexDescription(mesh, 1, true, lights);
                    tree.TreeCanopy = options.TreeCanopy;
                    tree.LeafLighting = options.LeafLighting;
                    world(tree, leaf, Opaque, D3DCULL_NONE, false, ENGINE_SHADER_NONE, ENGINE_SHADER_NONE, tree.TreeCanopy);
                }
            }
        }
    }

    void particles()
    {
        // A smoke or flame billboard in the mirror has no scene depth to soften against.
        for (bool soft : {false, true}) {
            auto sprite = vertexDescription(dual, 1, false);
            sprite.SoftParticle = soft;
            for (bool glow : {false, true}) {
                if (glow && !options.SmokeGlow) continue;
                sprite.SmokeGlow = glow;
                auto smoke = pixelDescription(0, false, soft && options.ShadowMap);
                smoke.SoftParticle = soft ? SOFT_PARTICLE_ALPHA : SOFT_PARTICLE_NONE;
                smoke.SmokeGlow = glow;
                world(sprite, smoke, Alpha, D3DCULL_NONE);
            }
            sprite.SmokeGlow = false;
            auto flame = pixelDescription(0, false, false);
            flame.SoftParticle = soft ? SOFT_PARTICLE_COLOUR : SOFT_PARTICLE_NONE;
            for (bool fire : {false, true}) {
                sprite.FireLook = fire;
                flame.FireLook = fire ? FIRE_LOOK_COLOUR : FIRE_LOOK_NONE;
                world(sprite, flame, soft ? Glow : OnePlusOne, D3DCULL_NONE);
            }
        }
    }

    VertexPipelineDescription mapLighting(unsigned fvf, bool pointLight = false) const
    {
        const unsigned lights = std::min(options.DirectionalLights + unsigned(pointLight), unsigned(MAXIMUM_VERTEX_LIGHTS));
        auto v = vertexDescription(fvf, 1, true, lights);
        v.HemiAmbient = options.HemiAmbient;
        for (unsigned i = 1; i < lights && i < options.DirectionalLights; ++i)
            v.Lights[i].Type = D3DLIGHT_DIRECTIONAL;
        return v;
    }

    void impactDecal()
    {
        auto p = pixelDescription(0, false, false);
        p.Stages[0].ColourOperation = p.Stages[0].AlphaOperation = D3DTOP_SELECTARG1;
        world(vertexDescription(decal, 1, false), p, Multiply);
    }

    void shellModels()
    {
        // Units first become visible when the shroud lifts. A weapon flash
        // adds one point light to the map's directional lights.
        const auto lit = mapLighting(mesh);
        const auto solid = mapLighting(D3DFVF_XYZ | D3DFVF_NORMAL);
        const auto tinted = mapLighting(coloured);
        auto environment = lit;
        environment.Stages[0].TextureCoordinateIndex = D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR;
        environment.Stages[0].TextureTransformFlags = D3DTTFF_COUNT2;
        for (bool receives : {false, true}) {
            auto paint = pixelDescription(0, false, receives);
            auto cutout = pixelDescription(0, true, receives);
            world(lit, paint, Opaque, D3DCULL_CW, true);
            world(lit, cutout, Opaque);
            world(lit, cutout, Opaque, D3DCULL_NONE, true);
            world(tinted, paint, Opaque);
            world(environment, paint, Opaque);
            world(solid, pixelDescription(3, false, receives), Opaque, D3DCULL_CW, true);
            if (options.TeamGlow) {
                paint.TeamGlow = true;
                world(lit, paint, Opaque);
            }
            if (options.TreeCanopy || options.LeafLighting) {
                auto tree = lit;
                tree.TreeCanopy = options.TreeCanopy;
                tree.LeafLighting = cutout.LeafLighting = options.LeafLighting;
                world(tree, cutout, Opaque, D3DCULL_NONE, false, ENGINE_SHADER_NONE, ENGINE_SHADER_NONE, tree.TreeCanopy);
            }
        }
        const auto paint = pixelDescription(0, false, false);
        const auto cutout = pixelDescription(0, true, false);
        caster(lit, cutout);
        caster(lit, cutout, D3DCULL_NONE);
        for (bool flash : {false, true}) {
            const auto detail = mapLighting(dual, flash);
            world(detail, paint, Opaque);
            world(detail, paint, Alpha);
            caster(detail, paint);
            caster(detail, cutout, D3DCULL_CW, ENGINE_SHADER_NONE, AlphaDepthWrite);
        }
        impactDecal();
    }

    void buildingEffects()
    {
        if (!options.ModernEffects) return;
        // Losing power can introduce the outage shader on both cutouts
        // and solid building faces. Their light strips have two UV sets,
        // additive blending and no shadow receiving, even on a shadowed map.
        auto outage = pixelDescription(0, false, options.ShadowMap);
        outage.DrawEffect = DRAW_EFFECT_OUTAGE;
        const auto lit = vertexDescription(mesh, 1, true, 1);
        world(lit, outage, Opaque);
        outage.PixelPipeline.AlphaTestEnabled = true;
        world(lit, outage, AlphaDepthWrite);
        world(lit, pixelDescription(3, false, options.ShadowMap), Opaque);
        const auto glow = hdrScene ? Glow : OnePlusOne;
        const auto paint = pixelDescription(0, false, false);
        auto lightsOut = paint;
        lightsOut.DrawEffect = DRAW_EFFECT_OUTAGE;
        for (unsigned lights : {1u, 2u, 3u}) {
            const auto lamps = vertexDescription(dual, 1, true, lights);
            world(lamps, lightsOut, glow);
            if (lights > 1) world(lamps, paint, glow);
        }

        // The normal model list starts with a single sun and adds point
        // lights. A map's other directional lights have different vertex
        // programs. Occluding buildings also write a stencil bit.
        if (options.DirectionalLights < 2 || options.DirectionalLights > 3) return;
        const auto global = mapLighting(mesh);
        auto faces = pixelDescription(0, false, options.ShadowMap);
        auto cutout = pixelDescription(0, true, options.ShadowMap);
        world(global, paint, glow);
        world(global, faces, OpaqueReadOnly);
        world(global, faces, Alpha, D3DCULL_CW, true);
        world(global, cutout, AlphaDepthWrite);
        auto environment = global;
        environment.Stages[0].TextureCoordinateIndex = D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR;
        environment.Stages[0].TextureTransformFlags = D3DTTFF_COUNT2;
        auto occluding = [&](const VertexPipelineDescription &v, const CombinerDescription &p,
                             MaterialBlend blend, bool ordered = false) {
            draw(v, programs.Vertex_Program(v), programs.Pixel_Program(p), blend, D3DCULL_CW, occluder, ordered);
        };
        occluding(global, faces, Opaque, true);
        occluding(global, faces, Alpha, true);
        occluding(global, cutout, Opaque, true);
        occluding(global, cutout, AlphaDepthWrite);
        occluding(environment, faces, Opaque, true);
        if (options.Phase == RenderWarmupPhase::PrepareMaps || options.Phase == RenderWarmupPhase::CollectShaders) {
            // The first camera can see rigid buildings, stencil occluders,
            // and translucent dual-UV meshes under the map's full light set.
            const auto diffuse = pixelDescription(3, false, options.ShadowMap);
            occluding(global, diffuse, Opaque, true);
            world(environment, faces, Opaque, D3DCULL_CW, true);
            world(mapLighting(dual), faces, Alpha);
            auto texture = faces;
            texture.Stages[0].ColourOperation = texture.Stages[0].AlphaOperation = D3DTOP_SELECTARG1;
            texture.Stages[0].ColourArgument2 = texture.Stages[0].AlphaArgument2 = D3DTA_CURRENT;
            world(global, texture, Opaque);
            caster(global, paint);
        }
        if (options.TeamGlow) {
            faces.TeamGlow = true;
            world(environment, faces, Opaque);
            occluding(environment, faces, Opaque);
        }
    }

    void models()
    {
        buildingEffects();
        auto texture = pixelDescription(0, false, false);
        auto &stage = texture.Stages[0];
        stage.ColourOperation = stage.AlphaOperation = D3DTOP_SELECTARG1;
        stage.ColourArgument2 = stage.AlphaArgument2 = D3DTA_CURRENT;
        for (unsigned fvf : {mesh, coloured, unsigned(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX2)}) {
            auto projected = vertexDescription(fvf, 1, false);
            project(projected, 0);
            world(projected, texture, Projected);
            if (fvf == mesh)
                draw(projected, programs.Vertex_Program(projected), programs.Pixel_Program(texture),
                    Projected, D3DCULL_CW, occluder);
        }
        auto mask = vertexDescription(dual, 1, false);
        auto alphaTarget = singleSampleTarget;
        alphaTarget.writeMask = D3DCOLORWRITEENABLE_ALPHA;
        draw(mask, programs.Vertex_Program(mask), programs.Pixel_Program(texture), OpaqueReadOnly, D3DCULL_CW, alphaTarget);
        impactDecal();
        caster(mask, pixelDescription(3, false, false), D3DCULL_NONE);
        if (options.ShadowMap) {
            // Instanced casters only read position, with the stride of their original mesh.
            for (unsigned fvf : {mesh, coloured, unsigned(D3DFVF_XYZ | D3DFVF_NORMAL)}) {
                SdlVertexLayout layout;
                std::string refusal;
                if (!Sdl_Vertex_Layout(fvf, layout, refusal)) continue;
                auto target = shadowTarget;
                target.casterStride = layout.Stride;
                draw(vertexDescription(D3DFVF_XYZ, 0, false), programs.Instanced_Sun_Program(true),
                    programs.Instanced_Sun_Program(false), Opaque, D3DCULL_CW, target);
            }
        }

        // Keep shadow-only inputs independent of the scene's ambient lighting.
        for (unsigned lights : {0u, 1u, 2u, 3u, 4u}) {
            auto lit = vertexDescription(mesh, 1, true, lights);
            lit.HemiAmbient = options.HemiAmbient;
            auto solid = lit;
            solid.FVF = D3DFVF_XYZ | D3DFVF_NORMAL;
            auto environment = lit;
            environment.Stages[0].TextureCoordinateIndex = D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR;
            environment.Stages[0].TextureTransformFlags = D3DTTFF_COUNT2;
            auto scrolling = lit;
            scrolling.Stages[0].TextureTransformFlags = D3DTTFF_COUNT2;
            auto detail = vertexDescription(dual, 1, true, lights);
            detail.HemiAmbient = options.HemiAmbient;
            for (bool receives : {false, true}) {
                if (receives && !options.ShadowMap) continue;
                auto paint = pixelDescription(0, false, receives);
                auto cutout = pixelDescription(0, true, receives);
                auto diffuse = pixelDescription(3, false, receives);
                texture.ShadowReceiving = receives;
                world(lit, texture, Opaque, D3DCULL_CW, true);
                world(lit, paint, Opaque, D3DCULL_CW, true);
                world(lit, cutout, Opaque, D3DCULL_CW, true);
                world(lit, cutout, Opaque, D3DCULL_NONE, true);
                world(solid, diffuse, Opaque, D3DCULL_CW, true);
                world(environment, paint, Opaque, D3DCULL_CW, true);
                if (lights == 1) {
                    world(lit, paint, OpaqueReadOnly);
                    world(lit, paint, Alpha, D3DCULL_CW, true);
                    for (const auto &target : {occludee, occluder}) {
                        for (auto blend : {Opaque, Alpha})
                            draw(lit, programs.Vertex_Program(lit), programs.Pixel_Program(paint),
                                blend, D3DCULL_CW, target, true);
                    }
                    world(lit, cutout, AlphaDepthWrite);
                    world(detail, diffuse, Opaque);
                    if (!receives && mapReflections) {
                        for (const auto &v : {lit, detail})
                            draw(v, programs.Vertex_Program(v), programs.Pixel_Program(diffuse),
                                OnePlusOne, D3DCULL_CCW, reflectionTarget);
                    }
                }
                if (options.TeamGlow) {
                    paint.TeamGlow = diffuse.TeamGlow = true;
                    world(lit, paint, Opaque);
                    world(solid, diffuse, Opaque);
                    world(environment, paint, Opaque);
                }
            }
            auto paint = pixelDescription(0, false, false);
            auto cutout = pixelDescription(0, true, false);
            auto additive = cutout;
            additive.PixelPipeline.AlphaFunction = D3DCMP_NEVER;
            caster(lit, additive, D3DCULL_CW, ENGINE_SHADER_NONE, OnePlusOne);
            texture.ShadowReceiving = false;
            caster(lit, texture);
            caster(lit, paint);
            caster(lit, cutout);
            caster(lit, cutout, D3DCULL_NONE);
            caster(lit, cutout, D3DCULL_CW, ENGINE_SHADER_NONE, AlphaDepthWrite);
            caster(environment, paint);
            caster(detail, paint);
            caster(detail, pixelDescription(3, false, false));
            caster(detail, cutout, D3DCULL_CW, ENGINE_SHADER_NONE, AlphaDepthWrite);

            // A cloaked model uses the scene lights for the shadow pass and one
            // directional light when drawn translucent or revealed by a detector.
            for (const auto &v : {scrolling, lit, detail}) {
                auto cloak = pixelDescription(0, false, false);
                cloak.DrawEffect = DRAW_EFFECT_CLOAK_SHADOW;
                caster(v, cloak);
                if (lights == 1) {
                    cloak.DrawEffect = DRAW_EFFECT_CLOAK;
                    cloak.ShadowReceiving = options.ShadowMap;
                    world(v, cloak, AlphaDepthWrite);
                    cloak.PixelPipeline.AlphaTestEnabled = true;
                    world(v, cloak, AlphaDepthWrite);
                }
            }
            if (lights == 1) {
                const auto glow = hdrScene ? Glow : OnePlusOne;
                draw(lit, programs.Vertex_Program(lit), programs.Pixel_Program(paint), glow, D3DCULL_CW, occluder);
                auto animated = vertexDescription(dual, 2, true, lights);
                animated.Stages[1].TextureTransformFlags = D3DTTFF_COUNT2;
                world(animated, pixelDescription(1, false, false), glow);
                auto sliding = detail;
                sliding.Stages[0].TextureTransformFlags = D3DTTFF_COUNT2;
                world(sliding, paint, glow);
                for (unsigned cull : {D3DCULL_NONE, D3DCULL_CW}) {
                    world(detail, paint, glow, cull);
                    world(detail, paint, OnePlusOne, cull);
                    world(detail, pixelDescription(0, false, options.ShadowMap), Alpha, cull);
                }
                auto detected = pixelDescription(0, false, options.ShadowMap);
                detected.DrawEffect = DRAW_EFFECT_REVEALED;
                world(lit, detected, Opaque);
            }
        }
    }

    // The manual catalog covers combat materials without adding them to every map load.
    void catalogUnit(const VertexPipelineDescription &lit, bool flash)
    {
        auto detail = lit;
        detail.FVF = dual;
        const auto paint = pixelDescription(0, false, false);
        const auto glow = hdrScene ? Glow : OnePlusOne;
        // Additive effects retain vertex lighting even when the model
        // receives explosion lights per pixel through the sun shader.
        for (unsigned cull : {D3DCULL_CW, D3DCULL_NONE})
            draw(detail, programs.Vertex_Program(detail), programs.Pixel_Program(paint), glow, cull, sceneTarget);
        auto strip = detail;
        strip.Stages[0].TextureTransformFlags = D3DTTFF_COUNT2;
        draw(strip, programs.Vertex_Program(strip), programs.Pixel_Program(paint), glow, D3DCULL_CW, sceneTarget);
        if (flash && options.ShadowMap) return;

        auto environment = lit;
        environment.Stages[0].TextureCoordinateIndex = D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR;
        environment.Stages[0].TextureTransformFlags = D3DTTFF_COUNT2;
        auto scrolling = lit;
        scrolling.Stages[0].TextureTransformFlags = D3DTTFF_COUNT2;
        auto solid = lit;
        solid.FVF = D3DFVF_XYZ | D3DFVF_NORMAL;
        auto unit = [&](const VertexPipelineDescription &v, const CombinerDescription &p,
                        MaterialBlend blend, bool ordered = false) {
            const auto &vs = programs.Vertex_Program(v);
            const auto &ps = programs.Pixel_Program(p);
            draw(v, vs, ps, blend, D3DCULL_CW, sceneTarget, ordered);
            draw(v, vs, ps, blend, D3DCULL_CW, occludee, ordered);
        };
        // EMP affects both textured parts and diffuse-only meshes. It
        // disables ordered rigid batching even for otherwise opaque parts.
        auto surfaces = [&](const CombinerDescription &faces, const CombinerDescription &diffuse) {
            const bool ordered = faces.DrawEffect == DRAW_EFFECT_NONE;
            unit(lit, faces, Opaque, ordered);
            unit(lit, faces, Alpha, ordered && !flash);
            unit(environment, faces, Opaque, ordered && !flash);
            unit(scrolling, faces, Opaque);
            unit(detail, faces, Opaque);
            unit(solid, diffuse, Opaque, ordered && !flash);
        };
        auto faces = pixelDescription(0, false, options.ShadowMap);
        auto diffuse = pixelDescription(3, false, options.ShadowMap);
        surfaces(faces, diffuse);
        if (flash) return;

        // Some translucent parts sample colour and opacity with the same UVs.
        auto layered = detail;
        layered.StageCount = 2;
        layered.Stages[1].TextureCoordinateIndex = 0;
        auto mask = pixelDescription(2, false, options.ShadowMap);
        mask.Stages[1].ColourOperation = D3DTOP_SELECTARG2;
        mask.Stages[1].AlphaOperation = D3DTOP_SELECTARG1;
        world(layered, mask, Alpha);
        world(lit, diffuse, Opaque);
        if (options.ModernEffects) {
            auto cloak = faces;
            cloak.DrawEffect = DRAW_EFFECT_CLOAK;
            world(lit, cloak, AlphaDepthWrite);
            world(detail, cloak, AlphaDepthWrite);
            faces.DrawEffect = diffuse.DrawEffect = DRAW_EFFECT_EMP;
            surfaces(faces, diffuse);
        } else {
            unit(detail, diffuse, OnePlusOneEqual);
        }
    }

    void catalogCombat()
    {
        // LightEnvironmentClass sorts by contribution. A flash can displace
        // a map light or precede it, and the vertex program keys on that order.
        // Each set bit selects a point light. The all-directional case is
        // already covered by the map lights, leaving 26 orders in four slots.
        for (unsigned count = 1; count <= MAXIMUM_VERTEX_LIGHTS; ++count) {
            for (unsigned points = 1; points < (1u << count); ++points) {
                auto lit = vertexDescription(mesh, 1, true, count);
                lit.HemiAmbient = options.HemiAmbient;
                for (unsigned i = 0; i < count; ++i)
                    lit.Lights[i].Type = (points & (1u << i)) ? D3DLIGHT_POINT : D3DLIGHT_DIRECTIONAL;
                catalogUnit(lit, true);
            }
        }
    }

    // Additional material families for the manual catalog. A map may
    // use a single terrain noise texture and projected road UVs, and a
    // different combination of lighting and culling in the reflection.
    void catalogMaterials()
    {
        if (options.ModernEffects) programs.Water_Surface_Program();
        const auto decalVertex = vertexDescription(decal, 1, false);
        draw(decalVertex, programs.Vertex_Program(decalVertex), programs.Pixel_Program(pixelDescription(0, false, false)),
            TerrainShadow, D3DCULL_CW, singleSampleTarget);
        auto terrain = vertexDescription(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX2, 4, false);
        project(terrain, 2);
        for (unsigned lighting = 0; lighting <= (options.TerrainRelief ? 2u : 1u); ++lighting) {
            auto surface = pixelDescription(0, false, false);
            surface.PixelPipeline.TerrainRelight = lighting != 0;
            surface.PixelPipeline.TerrainRelief = lighting == 2;
            world(terrain, surface, Opaque, D3DCULL_CW, false, ENGINE_SHADER_TERRAIN_NOISE);
            if (mapReflections && lighting < 2)
                draw(terrain, programs.Vertex_Program(terrain),
                    programs.Engine_Pixel_Program(ENGINE_SHADER_TERRAIN_NOISE, surface.PixelPipeline),
                    Opaque, D3DCULL_NONE, reflectionTarget);
            auto overlay = pixelDescription(2, false, options.ShadowMap);
            overlay.PixelPipeline = surface.PixelPipeline;
            for (unsigned fvf : {dual, decal}) {
                auto road = vertexDescription(fvf, 2, false);
                project(road, 1);
                // A single projected overlay can be the light map or the cloud.
                for (unsigned mask : {0u, 1u << 1}) {
                    overlay.CloudShadowMask = mask;
                    world(road, overlay, Alpha);
                    if (mapReflections && lighting < 2) {
                        auto reflected = overlay;
                        reflected.ShadowReceiving = false;
                        draw(road, programs.Vertex_Program(road), programs.Pixel_Program(reflected),
                            Alpha, D3DCULL_NONE, reflectionTarget);
                    }
                }
            }
        }
        world(vertexDescription(coloured, 1, false), pixelDescription(0, true, options.ShadowMap), AlphaDepthWrite, D3DCULL_NONE);
        auto sprite = pixelDescription(0, false, false);
        sprite.Stages[0].AlphaOperation = D3DTOP_SELECTARG1;
        world(decalVertex, sprite, Alpha);
        if (!options.ShadowMap) {
            // W3DVolumetricShadow counts front and back faces. W3DScene
            // reserves high stencil bits for the visible players' colours.
            const auto volume = vertexDescription(D3DFVF_XYZ, 1, false);
            const auto &vs = programs.Vertex_Program(volume);
            const auto &ps = programs.Pixel_Program(pixelDescription(3, false, false));
            auto target = occludee;
            target.writeMask = 0;
            for (unsigned mask : {0u, 0x80u, 0xc0u, 0xe0u, 0xf0u}) {
                target.stencilRead = mask;
                for (unsigned cull : {D3DCULL_CW, D3DCULL_CCW})
                    draw(volume, vs, ps, ShadowVolume, cull, target);
            }
        }
        auto shadow = pixelDescription(0, false, false);
        shadow.Stages[0].ColourOperation = shadow.Stages[0].AlphaOperation = D3DTOP_SELECTARG1;
        shadow.Stages[0].ColourArgument2 = shadow.Stages[0].AlphaArgument2 = D3DTA_CURRENT;
        for (unsigned fvf : {mesh, dual, unsigned(D3DFVF_XYZ | D3DFVF_NORMAL)}) {
            auto projected = vertexDescription(fvf, 1, false);
            project(projected, 0);
            draw(projected, programs.Vertex_Program(projected), programs.Pixel_Program(shadow),
                 Projected, D3DCULL_CW, occludee);
            if (fvf == dual) {
                world(projected, shadow, Projected);
                draw(projected, programs.Vertex_Program(projected), programs.Pixel_Program(shadow),
                     Projected, D3DCULL_CW, occluder);
            }
        }
        if (!mapReflections) return;
        world(vertexDescription(mesh, 1, true, 1), pixelDescription(3, false, false), Opaque, D3DCULL_CW, true);
        // Two scrolling textures share the mesh's first UV channel.
        auto scroll = pixelDescription(1, false, false);
        scroll.Stages[1].TextureCoordinateIndex = 0;
        scroll.Stages[1].ColourOperation = D3DTOP_ADD;
        for (unsigned fvf : {coloured, dual}) {
            auto v = vertexDescription(fvf, 2, true, 1);
            v.DiffuseMaterialSource = v.AmbientMaterialSource = D3DMCS_COLOR1;
            v.Stages[1].TextureCoordinateIndex = 0;
            v.Stages[0].TextureTransformFlags = v.Stages[1].TextureTransformFlags = D3DTTFF_COUNT2;
            world(v, scroll, fvf == dual ? Alpha : Opaque);
        }
    }

    void commonMaterials()
    {
        // Unlit ground and the single-texture grass path also occur in Classic.
        auto ground = vertexDescription(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX2, 2, false);
        for (bool relight : {false, true}) {
            auto p = pixelDescription(0, false, false);
            p.PixelPipeline.TerrainRelight = relight;
            for (int engine : {ENGINE_SHADER_TERRAIN, ENGINE_SHADER_TERRAIN_NOISE_2})
                world(ground, p, Opaque, D3DCULL_CW, false, engine);
        }
        for (bool receives : {false, true})
            world(vertexDescription(coloured, 1, false), pixelDescription(0, true, receives),
                Opaque, D3DCULL_NONE, false, ENGINE_SHADER_NONE, ENGINE_SHADER_GRASS);

        for (unsigned fvf : {mesh, dual, coloured, unsigned(D3DFVF_XYZ | D3DFVF_NORMAL)}) {
            for (unsigned lights : {1u, 2u, 3u, 4u, 0u}) {
                if (!shadersOnly && lights == 0) continue;
                for (unsigned mode = 0; mode < (shadersOnly && fvf == dual ? 3u : 1u); ++mode)
                    for (bool alpha : {false, true})
                        for (bool receives : {false, true})
                            for (unsigned cull : {D3DCULL_CW, D3DCULL_NONE}) {
                                if (mapLoad && fvf == mesh && (alpha || cull == D3DCULL_CW)) continue;
                                // Opaque rigid batches also use meshes with vertex colour.
                                const bool ordered = fvf == coloured && !alpha && cull == D3DCULL_CW;
                                world(vertexDescription(fvf, mode ? 2 : 1, true, lights),
                                    pixelDescription(mode, alpha, receives), Opaque, cull, ordered);
                            }
            }
            if (!mapLoad && !options.MapSurfacesKnown && !shadersOnly && !cleanWater && fvf == mesh)
                for (unsigned cull : {D3DCULL_NONE, D3DCULL_CCW}) waterMaterials(cull);
        }
        for (unsigned lights : {1u, 2u, 3u, 4u})
            for (unsigned coordinates : {0u, unsigned(D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR)})
                for (bool alpha : {false, true})
                    for (bool receives : {false, true}) {
                        if (mapLoad && coordinates && !alpha) continue;
                        auto v = vertexDescription(mesh, 1, true, lights);
                        v.Stages[0].TextureCoordinateIndex = coordinates;
                        v.Stages[0].TextureTransformFlags = D3DTTFF_COUNT2;
                        world(v, pixelDescription(0, alpha, receives), Opaque);
                    }

        for (unsigned fvf : {mesh, dual, coloured})
            for (bool alpha : {false, true}) {
                auto v = vertexDescription(fvf, 1, false);
                auto p = pixelDescription(0, alpha, false);
                caster(v, p);
                if (fvf == coloured) {
                    caster(v, p, D3DCULL_NONE, ENGINE_SHADER_TREES);
                    caster(v, p, D3DCULL_NONE, ENGINE_SHADER_GRASS);
                }
            }

        if (mapLoad) {
            const auto unlit = vertexDescription(dual, 1, false);
            for (bool receives : {false, true}) {
                world(unlit, pixelDescription(3, false, receives), Opaque, D3DCULL_NONE);
                world(unlit, pixelDescription(3, false, receives), Alpha);
                world(unlit, pixelDescription(0, true, receives), Opaque, D3DCULL_NONE);
            }
            world(unlit, pixelDescription(0, false, false), hdrScene ? Glow : OnePlusOne, D3DCULL_NONE);
            auto overlay = vertexDescription(decal, 1, false);
            draw(overlay, programs.Vertex_Program(overlay), programs.Pixel_Program(pixelDescription(3, false, false)),
                ScreenShadow, D3DCULL_CW, reflectionTarget);
            auto screen = vertexDescription(D3DFVF_XYZRHW | D3DFVF_DIFFUSE, 1, false);
            auto screenPixel = pixelDescription(0, false, false);
            screenPixel.Stages[0].ColourOperation = screenPixel.Stages[0].AlphaOperation = D3DTOP_SELECTARG2;
            auto strip = singleSampleTarget;
            strip.primitive = D3DPT_TRIANGLESTRIP;
            draw(screen, programs.Vertex_Program(screen), programs.Pixel_Program(screenPixel), ScreenAlpha, D3DCULL_CW, strip);
        }

        // Unlit transparent world geometry and the interface.
        for (unsigned fvf : {decal, coloured, dual, unsigned(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1),
                unsigned(D3DFVF_XYZRHW | D3DFVF_DIFFUSE)})
            for (bool receives : {false, true}) {
                if (receives && (fvf & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW) continue;
                for (auto blend : {Opaque, Alpha, Additive})
                    for (unsigned cull : {D3DCULL_CW, D3DCULL_NONE}) {
                        const auto v = vertexDescription(fvf, 1, false);
                        world(v, pixelDescription(0, false, receives), blend, cull);
                        if (!(fvf & D3DFVF_NORMAL)) world(v, pixelDescription(3, false, receives), blend, cull);
                    }
            }
    }

    RenderWarmupStats run()
    {
        const auto programsBefore = programs.Programs_Built(), pipelinesBefore = pipelines.Pipelines_Built();
        if (mapLoad) {
            waterMaterials();
            // The hidden menu view covers the visible scene. The first
            // impacts also need ripples, smoke and fire before any exist.
            if (options.ShellMap) {
                shellModels();
            } else {
                terrainAndFoliage();
                models();
            }
            particles();
        } else {
            // Bounded callers can cache additional shader programs even if the driver
            // spends the rest of the budget compiling the first few pipelines.
            shadersOnly = true;
            waterMaterials();
            commonMaterials();
            shadersOnly = false;
            if (options.MapSurfacesKnown || cleanWater) waterMaterials();
        }
        if (!options.ShellMap) commonMaterials();
        if (!beginLoad) {
            const Uint64 waitStart = SDL_GetTicksNS();
            result.Failed += pipelines.Finish_Queued(options.RefreshLoadingScreen);
            result.WaitMilliseconds = double(SDL_GetTicksNS() - waitStart) / 1.0e6;
        }
        result.Pending = pipelines.Pending_Count();
        result.Programs = programs.Programs_Built() - programsBefore;
        result.Pipelines = pipelines.Pipelines_Built() - pipelinesBefore;
        result.Milliseconds = double(SDL_GetTicksNS() - budgetStart) / 1.0e6;
        return result;
    }
};
}

RenderWarmupStats PosixDevice9::Warm_Up_Render_Pipelines(bool modernWater, unsigned pipelineLimit, unsigned budgetMS,
    const RenderWarmupOptions &options)
{
    if (!Gpu || !Programs || !Pipelines) return {};
    if (options.Phase == RenderWarmupPhase::Bounded && (!pipelineLimit || !budgetMS)) return {};
    if (options.Phase == RenderWarmupPhase::BeginMapLoad && !Pipelines->Supports_Background_Compilation()) return {};
    if (options.Phase == RenderWarmupPhase::PollMaps || options.Phase == RenderWarmupPhase::CancelMaps) {
        RenderWarmupStats result;
        result.Pending = Pipelines->Poll_Maps(options.Phase == RenderWarmupPhase::CancelMaps, result.Failed);
        if (!result.Pending && options.Phase == RenderWarmupPhase::PollMaps) {
            if (!SdlGpuBackend::SavePipelineCache(Gpu->Device())) ++result.Failed;
        }
        return result;
    }
    if (options.Phase == RenderWarmupPhase::CollectShaders || options.Phase == RenderWarmupPhase::PrepareMaps) {
        const bool collecting = options.Phase == RenderWarmupPhase::CollectShaders;
        SdlProgramCache catalog(Gpu->Device(), SdlProgramCache::Mode::CollectSources);
        auto &programs = collecting ? catalog : *Programs;
        const unsigned shaders = programs.Programs_Built();
        auto all = options;
        if (collecting) all.MainLevel = all.OtherLevels = all.Rivers = all.OpenSea = all.FloodGrid = true;
        // Generate the sources first. The second pass uses the same recipes
        // with the device's real shader handles and attachment formats.
        PipelineWarmup warmup{*Gpu, programs, *Pipelines, all, modernWater, 0, 0};
        warmup.shadersOnly = collecting;
        for (bool additive : {false, true}) {
            all.Additive = additive;
            for (bool riverFft : {false, true}) {
                all.RiverFft = riverFft;
                warmup.waterMaterials();
                if (!all.Rivers) break;
            }
            if (collecting || !modernWater) break;
        }
        for (unsigned lights : {1u, 2u, 3u}) {
            all.DirectionalLights = lights;
            warmup.models();
            warmup.shellModels();
            warmup.catalogUnit(warmup.mapLighting(PipelineWarmup::mesh), false);
        }
        warmup.catalogCombat();
        warmup.catalogMaterials();
        warmup.terrainAndFoliage();
        warmup.particles();
        warmup.commonMaterials();
        if (!collecting) {
            if (warmup.fftWater && (all.MainLevel || all.Rivers))
                Gpu->Prewarm_Ocean(WaterPerformanceSettings::Applied().requestedFftResolution);
            if (warmup.rayWater && (all.MainLevel || all.Rivers) && !SdlPrewarmWaterRayFilter(Gpu->Device()))
                ++warmup.result.Failed;
            Prewarm_Post(options);
        }
        warmup.result.Programs = programs.Programs_Built() - shaders;
        if (!collecting) warmup.result.Pending = Pipelines->Map_Request_Count();
        warmup.result.Milliseconds = double(SDL_GetTicksNS() - warmup.budgetStart) / 1.0e6;
        return warmup.result;
    }
    if (options.MapSurfacesKnown) WaterBaselineRipples = options.AircraftRipples;
    if (pipelineLimit > 192) pipelineLimit = 192;
    if (budgetMS > 3000) budgetMS = 3000;
    PipelineWarmup warmup{*Gpu, *Programs, *Pipelines, options, modernWater, pipelineLimit, budgetMS};
    if (options.Phase == RenderWarmupPhase::FinishMapLoad) {
        // These caches build directly on the render thread. Use the time while
        // the workers are still compiling, after the map and any save are final.
        if (warmup.fftWater && (options.MainLevel || options.OtherLevels || (options.Rivers && options.RiverFft)))
            Gpu->Prewarm_Ocean(WaterPerformanceSettings::Applied().requestedFftResolution);
        Prewarm_Post(options);
    }
    return warmup.run();
}

bool Preload_Render_Image(IDirect3DDevice9 *device, IDirect3DBaseTexture9 *texture)
{
    auto *mirrors = device ? static_cast<PosixDevice9 *>(device)->Get_Mirrors() : nullptr;
    std::string error;
    return texture && mirrors && mirrors->Texture(texture, error);
}

bool Finish_Render_Warmup_Frame(IDirect3DDevice9 *device)
{
    auto *frame = device ? static_cast<PosixDevice9 *>(device)->Get_Gpu() : nullptr;
    return frame && frame->Finish_Warmup_Frame();
}

RenderWarmupStats Preload_Render_Pipelines(IDirect3DDevice9 *device, bool modernWater, const RenderWarmupOptions &options)
{
    return device ? static_cast<PosixDevice9 *>(device)->Warm_Up_Render_Pipelines(modernWater, 192, 3000, options) : RenderWarmupStats{};
}
