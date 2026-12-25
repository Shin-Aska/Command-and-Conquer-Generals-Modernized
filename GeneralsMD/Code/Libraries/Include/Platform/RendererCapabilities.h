// Renderer features describe implemented providers, independently of user options.
// Keep this header free of D3D/SDL headers: GameEngine consumes it directly.
#pragma once
#ifndef RENDERERCAPABILITIES_H
#define RENDERERCAPABILITIES_H

enum class RendererFeature
{
    BattleMarks,
    PerPixelLights,
    SoftParticles,
    ProceduralFire,
    ModelEffects,
    HemisphericAmbient,
    TeamGlow,
    PostProcessing,
    InternalHDR,
    AmbientOcclusion,
    AtmosphereHaze,
    HeatBlastDistortion,
    GpuParticles,
    Weather,
    ClassicWaterSplashes,
    BuildingCollapse,
    DistanceFieldReachOverlay,
    WaterFoam, // Classic-style foam provider; independent of Modern water
    TerrainSun, // height-derived per-pixel global terrain light
    TerrainSubdivision, // render-only Catmull-Rom ground geometry
    GroundFoliage, // native grass shader, alpha silhouettes and distance fold
    SunShafts,
    SoftShroud,
    TerrainRelief, // atlas-derived ground normals, local occlusion and height-aware blends
    InteractiveVegetation, // instanced grass, surface impressions and volumetric fire
    Count
};


#endif
