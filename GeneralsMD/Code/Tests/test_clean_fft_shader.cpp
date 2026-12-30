#include "test_harness.h"
#include "ffvertex.h"
#include "engineshader.h"
#include "sdl3target.h"
#include "sdl3shadercompile.h"
#include "Platform/WaterFftSampling.h"
#include "Platform/WaterPerformanceSettings.h"
#include "Platform/WaterHullVisual.h"
#include <cstdio>

TEST(water_without_an_event_packet_keeps_the_ambient_clock) {
    for (auto program:{ENGINE_SHADER_WATER_TRAPEZOID,ENGINE_SHADER_WATER_RIVER}) {
        PixelPipelineDescription pipeline={};
        std::string pixel;
        CHECK(EngineShader_Pixel_Program(program,pipeline,pixel,COMBINER_SHADER_TARGET_SDL3_GPU));
        CHECK(pixel.find("modernWaterBubbles(wavePosition,time,footprint)")!=std::string::npos);
        CHECK(pixel.find("bubbleTime")==std::string::npos);
        CHECK(pixel.find("waterReaction(")==std::string::npos);
        CHECK(pixel.find("wreckReaction(")==std::string::npos);
        CHECK(pixel.find("damReaction(")==std::string::npos);
        CHECK(pixel.find("damSheet(")==std::string::npos);
        CHECK(pixel.find("floodTangent")==std::string::npos);
    }
}

// Linux uses separate depth/rotation textures, with texture-array and clean-main
// variants. Exercise the same API arguments that the production program cache uses.
TEST(clean_shader_stages_compile_with_split_cache_bindings) {
    const auto saved=WaterPerformanceSettings::Applied();
    const bool clean=WaterCleanSpectrum::Enabled();
    for(unsigned resolution:{128u,256u}) {
      WaterPerformanceSettings::Applied().activeFftResolution=resolution;
      for(bool array:{false,true})for(bool mainLevel:{false,true}) {
        const bool activeMain=clean && mainLevel;
        VertexPipelineDescription description={};description.FVF=0x252;description.StageCount=4;
        for(unsigned i=0;i<4;++i)description.Stages[i].TextureCoordinateIndex=i<2?i:0;
        std::string vertex,pixel;PixelPipelineDescription pipeline={};
        CHECK(VertexShader_Generate(description,VERTEX_SHADER_TARGET_D3D11,vertex));
        const bool inactiveLevel=clean && !mainLevel;
        CHECK(WaterFftSampling::WrapVertex(vertex,false,false,array,true,activeMain,inactiveLevel));
        CHECK(SDL3_Shader_Retarget(vertex,true));
        CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,pixel,
            COMBINER_SHADER_TARGET_SDL3_GPU,false,activeMain,false,true,inactiveLevel));
        const char *neutralDepth="float4 fftMediumDepthField(float2 p) {\n    return float4(40,0,0,0);\n}";
        CHECK((vertex.find(neutralDepth)!=std::string::npos)==inactiveLevel);
        CHECK((pixel.find(neutralDepth)!=std::string::npos)==inactiveLevel);
        // Aircraft disturbances must affect both optical and environment normals and retain
        // their empty-packet and spatial fast paths in every generated ocean variant.
        CHECK(pixel.find("AircraftRippleHeader[0].x>0.0")!=std::string::npos);
        CHECK(pixel.find("pressureProfile(reach,age)")!=std::string::npos);
        CHECK(pixel.find("second ? world.xy-b.xy : delta")!=std::string::npos);
        CHECK(pixel.find("waterReaction(reaction,world.xy,offset,reach,profile")!=std::string::npos);
        CHECK(pixel.find("wreckReaction(reaction,delta,radius,b,c,wet,footprint)")!=std::string::npos);
        CHECK(pixel.find("damReaction(reaction,delta,radius,b,c,baseLevel")!=std::string::npos);
        CHECK(pixel.find("damSheet(input.TexCoord0")!=std::string::npos);
        CHECK(pixel.find("if(mappedFlood) current.a*=smoothstep(")!=std::string::npos);
        CHECK(pixel.find("floodTangent=fftParameterGradient(input.TexCoord0.x")!=std::string::npos);
        CHECK(pixel.find("floodFoam=mappedFlood ? saturate(-input.TexCoord1.x)")!=std::string::npos);
        CHECK(pixel.find("kind==12.0")!=std::string::npos);
        CHECK((pixel.find("float fftWeight=FftParameters.x;")!=std::string::npos)==activeMain);
        CHECK((pixel.find("if(meshFftWeight>0.0")!=std::string::npos)==activeMain);
        if(activeMain) CHECK(pixel.find(",meshFftWeight);")!=std::string::npos);
        CHECK(pixel.find("surface=lerp(surface,reaction.film.rgb")!=std::string::npos);
        CHECK(pixel.find("waterBedReaction(scene,bottom.xy,baseLevel,baseLevel-bottom.z,terrainMask")!=std::string::npos);
        CHECK(pixel.find("foam=max(foam,reaction.foam)")!=std::string::npos);
        CHECK(pixel.find("shallowSilt=1.0-smoothstep(4.0,12.0,rotorBedDepth)")!=std::string::npos);
        CHECK(pixel.find("body=lerp(body,mud,reaction.silt")<pixel.find("body=lerp(body,reaction.stain.rgb"));
        CHECK(pixel.find("body=lerp(body,reaction.stain.rgb")!=std::string::npos);
        CHECK(pixel.find("bubbleTime=2.7*reaction.clock")!=std::string::npos);
        CHECK(pixel.find("all(world.xy>=AircraftRippleHeader[1].xy)")!=std::string::npos);
        CHECK(pixel.find("rotorShoreDistance=OpticalParameters.z>0.5 ? opticalContext.g")!=std::string::npos);
        CHECK(pixel.find("wet*=rotorWaterPath(world.xy,a.xy")!=std::string::npos);
        CHECK(pixel.find("gain=rotorBankReturn(world.xy,a.xy")!=std::string::npos);
        CHECK(pixel.find("aircraftSlope+=reflectedRotorSlope;")!=std::string::npos);
        CHECK(pixel.find("aircraftAddCrest(hoverCrests,incident.y,incident.z)")!=std::string::npos);
        CHECK(pixel.find("aircraftAddCrest(hoverCrests,echo.y,echo.z)")!=std::string::npos);
        CHECK(pixel.find("visibleFresnel=lerp(visibleFresnel,1.0,crestReflection)")!=std::string::npos);
        CHECK(pixel.find("collisionFoam")==std::string::npos);
        CHECK(pixel.find("freshFoam=max(hullEffects.x,generatedFoam)")!=std::string::npos);
        CHECK(pixel.find("waveLightingNormal=resolvedNormal;")!=std::string::npos);
        CHECK(pixel.find("environmentSwellNormal+float3(-aircraftSlope*environmentSwellNormal.z,0)")!=std::string::npos);
        const bool cacheBindings=clean && !WaterCleanProfile::Get().nodepth;
        CHECK((vertex.find("FftCleanDepth :")!=std::string::npos)==cacheBindings);
        CHECK((vertex.find("FftCleanRotation :")!=std::string::npos)==cacheBindings);
        CHECK((pixel.find("FftCleanDepth :")!=std::string::npos)==cacheBindings);
        CHECK((pixel.find("FftCleanRotation :")!=std::string::npos)==cacheBindings);
        if(clean && mainLevel) {
            CHECK(pixel.find("float3 waterWave(")==std::string::npos);
            CHECK(pixel.find("float4 waterOceanSurface(")==std::string::npos);
            CHECK(pixel.find("float3 causticWave=float3(0,spectral.derivativeX.z,spectral.derivativeY.z)")!=std::string::npos);
            CHECK(vertex.find("originalHeight=0;")!=std::string::npos);
            CHECK(pixel.find("legacyWave*=materialWindGain")==std::string::npos);
        }
        for(bool isVertex:{true,false}) {
            std::vector<unsigned char> spirv;std::string log,msl;
            const bool compiled=SDL3_Compile_HLSL_To_SPIRV(isVertex?vertex:pixel,isVertex,spirv,log);
            if(!compiled)std::printf("array=%d main=%d vertex=%d: %s\n",array,mainLevel,isVertex,log.c_str());
            CHECK(compiled);if(!compiled)continue;
            unsigned samplers=0,buffers=0;SDL3_Shader_Slots(spirv,isVertex,samplers,buffers);
            CHECK(samplers>0 && samplers<=16);
            CHECK_EQ(buffers,isVertex?2u:(WaterHullVisual::Enabled()?4u:2u));
            CHECK(SDL3_Translate_SPIRV_To_MSL(spirv,isVertex,msl,log));
        }
      }
    }
    WaterPerformanceSettings::Applied()=saved;
}

TEST(aircraft_ripples_compile_in_river_shader) {
    PixelPipelineDescription pipeline={}; std::string pixel,log;
    std::vector<unsigned char> spirv;
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_RIVER,pipeline,pixel,COMBINER_SHADER_TARGET_SDL3_GPU,false,false,false,true));
    CHECK(pixel.find("AircraftRippleHeader[0].x>0.0")!=std::string::npos);
    CHECK(pixel.find("pressureProfile(reach,age)")!=std::string::npos);
    CHECK(pixel.find("second ? world.xy-b.xy : delta")!=std::string::npos);
    CHECK(pixel.find("waterReaction(reaction,world.xy,offset,reach,profile")!=std::string::npos);
    CHECK(pixel.find("wreckReaction(reaction,delta,radius,b,c,wet,footprint)")!=std::string::npos);
    CHECK(pixel.find("waterBedReaction(scene,bottom.xy,baseLevel,baseLevel-bottom.z,terrainMask")!=std::string::npos);
    CHECK(pixel.find("foam=max(foam,reaction.foam)")!=std::string::npos);
    CHECK(pixel.find("body=lerp(body,reaction.stain.rgb")!=std::string::npos);
    CHECK(pixel.find("bubbleTime=2.7*reaction.clock")!=std::string::npos);
    CHECK(pixel.find("rotorShoreDistance=min(riverU,1.0-riverU)")!=std::string::npos);
    CHECK(pixel.find("damSheet(input.TexCoord0")==std::string::npos);
    CHECK(pixel.find("if(mappedFlood) current.a*=")==std::string::npos);
    CHECK(pixel.find("wet*=rotorWaterPath(world.xy,a.xy")!=std::string::npos);
    CHECK(pixel.find("rotorBankDistance=min(rotorShoreDistance,rotorBedDistance)")!=std::string::npos);
    CHECK(pixel.find("gain=rotorBankReturn(world.xy,a.xy")!=std::string::npos);
    CHECK(pixel.find("visibleFresnel=lerp(visibleFresnel,1.0,crestReflection)")!=std::string::npos);
    CHECK(pixel.find("collisionFoam")==std::string::npos);
    CHECK(pixel.find("freshFoam=max(hullEffects.x,generatedFoam)")!=std::string::npos);
    const bool compiled=SDL3_Compile_HLSL_To_SPIRV(pixel,false,spirv,log);
    if(!compiled) std::printf("river aircraft ripple shader: %s\n",log.c_str());
    CHECK(compiled);
}

TEST(clean_provider_keeps_river_shader_identical) {
    PixelPipelineDescription pipeline={};std::string standard,requested;
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_RIVER,pipeline,standard,COMBINER_SHADER_TARGET_SDL3_GPU,false,false));
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_RIVER,pipeline,requested,COMBINER_SHADER_TARGET_SDL3_GPU,true,true));
    CHECK(standard==requested);
}

TEST(clean_provider_leaves_direct3d_programs_identical) {
    PixelPipelineDescription pipeline={};
    for(auto program:{ENGINE_SHADER_WATER_TRAPEZOID,ENGINE_SHADER_WATER_RIVER}) {
        std::string standard,requested;
        CHECK(EngineShader_Pixel_Program(program,pipeline,standard,COMBINER_SHADER_TARGET_D3D11,false,false));
        CHECK(EngineShader_Pixel_Program(program,pipeline,requested,COMBINER_SHADER_TARGET_D3D11,true,true));
        CHECK(standard==requested);
        CHECK(requested.find("FftCleanDepth")==std::string::npos);
        CHECK(requested.find("damSheet(")==std::string::npos);
        CHECK(requested.find("mappedFlood")==std::string::npos);
    }
}

TEST(clean_shading_threshold_preserves_full_filtering_above_quarter_lod) {
    CHECK_EQ(WaterCleanCollapse::ShadingLod,.25f);
    for(unsigned resolution:{128u,256u})for(bool array:{false,true}) {
        const auto config=WaterFftSpectrum::ForResolution(resolution);
        const auto clean=WaterFftSampling::PixelSource(false,false,array,config,true,false,WaterCleanSpectrum::Enabled());
        const auto ordinary=WaterFftSampling::PixelSource(false,false,array,config,false);
        const std::string ordinarySelection="float3 shadingLod=fftShadingLod(footprint);\n    bool filtered=any(shadingLod>0.0);";
        const std::string cleanSelection="float3 shadingLod=fftShadingLod(footprint);shadingLod*=step(0.25,shadingLod);\n    bool filtered=any(shadingLod>0.0);";
        const bool filteredClean=WaterCleanSpectrum::Enabled() && !WaterCleanProfile::Get().nomips;
        const size_t selection=clean.find(filteredClean?cleanSelection:ordinarySelection);
        CHECK(selection!=std::string::npos);
        CHECK(ordinary.find(ordinarySelection)!=std::string::npos);
        CHECK(ordinary.find("shadingLod*=step(")==std::string::npos);
        if(filteredClean) {
            CHECK(clean.find("shadingLod*=step(",selection+cleanSelection.size())==std::string::npos);
            const char *prepared=WaterCleanShore::Enabled()
                ? "fftCleanPreparedAndShadingSurface(p,context.depth,shadingLod,context.tiles,value,shading);"
                : "fftCleanAndShadingSurface(p,context.depth,shadingLod,value,shading);";
            const size_t sampling=clean.find(prepared,selection);
            CHECK(sampling!=std::string::npos && selection<sampling);
            CHECK(clean.find("fftRawAndShadingSurface(reflected.samplePosition,shadingLod,incident,shadingIncident);",sampling)!=std::string::npos);
        }
    }
}
