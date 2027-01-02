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
// Modified 2026 by İlyas Akın for the macOS/Linux port; see NOTICE.md and the git history.

#include "Platform/ModernWaterBuild.h"
#include "engineshader.h"
#include "ffvertex.h"
#include "leafshader.h"
#include "Platform/GrassFieldShader.h"
#include "Platform/FloodFoliageShader.h"
#include "sdl3target.h"
#include "Platform/WaterSurfaceModel.h"
#include "Platform/WaterAircraftRippleShader.h"
#include "Platform/WaterInteractionShader.h"
#include "Platform/WaterCoastalPresentation.h"
#include "Platform/WaterOpticalModel.h"
#include "Platform/ModernWaterMaterial.h"
#include "Platform/WaterPerformanceSettings.h"
#include "Platform/WaterMaterialProfile.h"
#include "Platform/WaterHullModel.h"
#include "Platform/WaterHullVisual.h"
#include "Platform/WaterFftSampling.h"
#include "Platform/WaterRiverFft.h"
#include "Platform/WaterRiverWakeShader.h"
#include "Platform/WaterFoamShading.h"
#include "Platform/WaterFoamEnvironment.h"
#include "Platform/WaterShoreFoam.h"
#include "Platform/WaterCoastalCrest.h"
#include "Platform/WaterScreenReflection.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string_view>

/*
** The terrain and the roads are eight variations on one program: a base colour, and then a chain of
** things multiplied into it.  Written out of the -dx11dump disassembly, one line of ps_1_1 each:
**
**     terrain.pso         lrp r0, v0.w, t1, t0 ; mul r0, r0, v0
**     terrainnoise.pso    the same, then mul r0, r0, t2
**     terrainnoise2.pso   the same, then mul r0, r0, t3
**     fterrain.pso        mul r0, t1, t0 ; mul r0, r0, v0
**     fterrain0.pso       mov r0, t1 ; mul r0, r0, v0
**     fterrainnoise.pso   fterrain, then mul r0, r0, t2
**     fterrainnoise2.pso  the same, then mul r0, r0, t3
**     roadnoise2.pso      mul r0, t0, t1 ; mul r0, r0, t2 ; mul r0, r0, v0
**
** lrp dest, a, b, c is c + a * (b - c), so v0.w weights the second layer over the first: that is
** the terrain blending one ground texture into the next by the alpha in its own vertices.  The road
** one multiplies the vertex colour in last rather than second, which is the same arithmetic until a
** term saturates.
*/
static const char * const TERRAIN_CHAIN[] = { "input.Diffuse", NULL };
static const char * const TERRAIN_NOISE_CHAIN[] = { "input.Diffuse", "texel2", NULL };
static const char * const TERRAIN_NOISE_2_CHAIN[] = { "input.Diffuse", "texel2", "texel3", NULL };
static const char * const ROAD_NOISE_2_CHAIN[] = { "texel2", "input.Diffuse", NULL };

static const char * const TERRAIN_OPENING = "lerp(texel0, texel1, input.Diffuse.a)";
static const char * const FLAT_TERRAIN_OPENING = "texel1 * texel0";
static const char * const FLAT_TERRAIN_BASE_OPENING = "texel1";
static const char * const ROAD_NOISE_2_OPENING = "texel0 * texel1";

// One entry per shipped shader this can write.  The file name is the whole key: the engine loads
// each of them from a fixed path and there is exactly one shader per file.  Opening and Chain are
// set for the multiply-chain programs above and null for the ones written out by hand.
struct EngineShaderEntry
{
	EngineShaderProgram Program;
	const char * FileName;
	const char * Name;
	const char * Opening;
	const char * const * Chain;
};

static const EngineShaderEntry ENGINE_SHADERS[] = {
	{ ENGINE_SHADER_TREES, "trees.vso", "engine:trees", NULL, NULL },
	{ ENGINE_SHADER_WATER_TRAPEZOID, "trapezoid water ps.1.1", "engine:trapezoidwater",
		NULL, NULL },
	{ ENGINE_SHADER_WATER_RIVER, "river water ps.1.1", "engine:riverwater", NULL, NULL },
	{ ENGINE_SHADER_WATER_CLASSIC_TRAPEZOID, "classic trapezoid water ps.1.1", "engine:classictrapezoidwater", NULL, NULL },
	{ ENGINE_SHADER_WATER_CLASSIC_RIVER, "classic river water ps.1.1", "engine:classicriverwater", NULL, NULL },
	{ ENGINE_SHADER_WATER_REFLECTION, "water reflection ps.1.1", "engine:waterreflection",
		NULL, NULL },
	{ ENGINE_SHADER_TERRAIN, "terrain.pso", "engine:terrain",
		TERRAIN_OPENING, TERRAIN_CHAIN },
	{ ENGINE_SHADER_TERRAIN_NOISE, "terrainnoise.pso", "engine:terrainnoise",
		TERRAIN_OPENING, TERRAIN_NOISE_CHAIN },
	{ ENGINE_SHADER_TERRAIN_NOISE_2, "terrainnoise2.pso", "engine:terrainnoise2",
		TERRAIN_OPENING, TERRAIN_NOISE_2_CHAIN },
	{ ENGINE_SHADER_FLAT_TERRAIN, "fterrain.pso", "engine:flatterrain",
		FLAT_TERRAIN_OPENING, TERRAIN_CHAIN },
	{ ENGINE_SHADER_FLAT_TERRAIN_BASE, "fterrain0.pso", "engine:flatterrainbase",
		FLAT_TERRAIN_BASE_OPENING, TERRAIN_CHAIN },
	{ ENGINE_SHADER_FLAT_TERRAIN_NOISE, "fterrainnoise.pso", "engine:flatterrainnoise",
		FLAT_TERRAIN_OPENING, TERRAIN_NOISE_CHAIN },
	{ ENGINE_SHADER_FLAT_TERRAIN_NOISE_2, "fterrainnoise2.pso", "engine:flatterrainnoise2",
		FLAT_TERRAIN_OPENING, TERRAIN_NOISE_2_CHAIN },
	{ ENGINE_SHADER_ROAD_NOISE_2, "roadnoise2.pso", "engine:roadnoise2",
		ROAD_NOISE_2_OPENING, ROAD_NOISE_2_CHAIN },
	{ ENGINE_SHADER_MONOCHROME, "monochrome.pso", "engine:monochrome", NULL, NULL },
	{ ENGINE_SHADER_WATER_TRAPEZOID_FOAM, "trapezoid water foam ps.1.1", "engine:trapezoidwaterfoam",
		NULL, NULL },
	{ ENGINE_SHADER_WATER_RIVER_FOAM, "river water foam ps.1.1", "engine:riverwaterfoam", NULL, NULL },
	{ ENGINE_SHADER_GRASS, "grass.vso", "engine:grass", NULL, NULL }
};

static const unsigned ENGINE_SHADER_COUNT = sizeof(ENGINE_SHADERS) / sizeof(ENGINE_SHADERS[0]);

static const EngineShaderEntry * entry_for(EngineShaderProgram program)
{
	for (unsigned entry = 0; entry < ENGINE_SHADER_COUNT; ++entry) {
		if (ENGINE_SHADERS[entry].Program == program) {
			return &ENGINE_SHADERS[entry];
		}
	}
	return NULL;
}

// The declaration every transcribed vertex program opens with.  The constant bank is the engine's
// own float4 registers, so the shader indexes them by the same number the SetVertexShaderConstantF
// call used and the transcription reads like the assembly it came from.
static void write_preamble(std::string & hlsl)
{
	char line[128];
	snprintf(line, sizeof(line), "cbuffer EngineConstants : register(b0)\n{\n    float4 c[%u];\n};\n\n",
		ENGINE_SHADER_CONSTANTS);
	hlsl += line;
}

// ffvertex's output structure, member for member (append_output_structure).  See the file comment for why
// it cannot differ: it had two coordinate sets where ffvertex writes MAXIMUM_VERTEX_STAGES, which put Fog
// on another location than every pixel program reads it from, and Direct3D 12 refuses such a pair (X1).
static void write_output_structure(std::string & hlsl)
{
	hlsl +=
		"struct Output\n"
		"{\n"
		"    float4 Position : SV_Position;\n"
		"    float4 Diffuse  : COLOR0;\n"
		"    float4 Specular : COLOR1;\n";
	for (unsigned stage = 0; stage < MAXIMUM_VERTEX_STAGES; ++stage) {
		char line[64];
		snprintf(line, sizeof(line), "    float2 TexCoord%u : TEXCOORD%u;\n", stage, stage);
		hlsl += line;
	}
	hlsl +=
		"    float Fog : FOG;\n"
		"};\n"
		"\n";
}

// The coordinate sets a transcription does not write: zero, as ffvertex writes a set it has no source for.
static void write_unused_coordinates(std::string & hlsl, unsigned first)
{
	for (unsigned stage = first; stage < MAXIMUM_VERTEX_STAGES; ++stage) {
		char line[64];
		snprintf(line, sizeof(line), "    output.TexCoord%u = float2(0.0, 0.0);\n", stage);
		hlsl += line;
	}
}

/*
** Trees.vso, transcribed from the vs_1_1 the translator disassembles:
**
**     dcl_position v0, dcl_blendweight v1, dcl_blendindices v2, dcl_texcoord v7
**     mov r2, v1.wwzw       ; a float3 input reads w as one, so this is (1, 1, v1.z, 1)
**     add r2, v0, -r2       ; r2.z is the vertex height above the tree's own base
**     mov a0.x, v1          ; the sway type, rounded
**     mov r0, c8[a0.x]      ; c8 is the no-sway slot, c9 to c18 the ten breezes
**     mad r1, r2.zzzw, r0, v0
**     m4x4 oPos, r1, c4
**     mov r2, v1.yyyw
**     mul oD0, v2, r2       ; the tree's lit shade, with the vertex alpha kept
**     mov oT0, v7
**     add r1, v0, c32
**     mul oT1, r1, c33      ; the shroud coordinate
**
** The declaration beside it (W3DTreeBuffer::initData) puts position in register 0, the normal slot
** in 1 and the D3DCOLOR in 2, which is the byte layout of DX8_FVF_XYZNDUV1.  Nothing in the tree
** vertex is a normal: nx is the sway type, ny the shade the push-aside left, nz the base height.
**
** oFog is never written, so the fog factor is one and the trees are drawn unfogged, which is what
** the Direct3D 9 device does with this shader bound.
**
** Grass also uses field tuft projection and optional blade lighting. The fir
** needles in the ground-cover batch use the same leaf weights as map trees.
*/
static void write_trees(std::string & hlsl, bool grass = false, bool flood = false)
{
	write_preamble(hlsl);
	hlsl += LeafVertexShader;
	if (grass) hlsl += GrassFieldShader;
	if (flood) {
		hlsl += "Texture2D FloodMap : register(t0);\nSamplerState FloodSampler : register(s0);\n";
		hlsl += FloodFoliageShader;
	}
	hlsl +=
		"struct Input\n"
		"{\n"
		"    float3 Position : POSITION;\n"
		"    float3 Sway : NORMAL;\n"
		"    float4 Diffuse : COLOR0;\n"
		"    float2 TexCoord0 : TEXCOORD0;\n"
		"};\n"
		"\n";
	write_output_structure(hlsl);
	hlsl +=
		"Output main(Input input)\n"
		"{\n"
		"    Output output;\n"
		"    int sway_type = (int)(input.Sway.x + 0.5);\n"
		"    float height = input.Position.z - input.Sway.z;\n"
		"    float suppression = saturate(frac(input.Sway.x) * 4.0);\n"
		"    float3 sway = lerp(c[8 + sway_type].xyz, c[8].xyz, suppression);\n"
		"    float4 swayed = float4(height * sway + input.Position, 1.0);\n";
	if (grass) hlsl += "    float standing = 1.0;\n";
	if (flood) hlsl += R"(
    if (c[24].w>0. && height>0.) {
        float2 root=input.Position.xy;
        if (c[20].w>0.) root-=float2(floor(input.Sway.y)/64.,(frac(input.Sway.y)-.5)*8.);
        float3 flow=floodBend(float3(root,input.Sway.z),c[24],c[25]);
        standing=1.-flow.z;
        sway=floodSway(flow,float4(sway,0.)).xyz;
        suppression=max(suppression,flow.z);
        swayed.xyz=input.Position+height*sway;
    }
)";
	if (grass) {
		// Field tufts use the colour factor for their offset from the root.
		// Grow their footprint when the field hits its triangle budget.
		hlsl +=
			"    if (c[20].w > 0.0) {\n"
			"        float2 side = float2(floor(input.Sway.y)/64.0, (frac(input.Sway.y)-0.5)*8.0);\n"
			"        swayed.xy += side*c[20].x + c[19].xy*step(0.001, height)*standing;\n"
			R"(
        if (c[23].w > 0.) {
            float2 root = input.Position.xy-side;
            uint2 tile = uint2(input.TexCoord0*8.);
            float tip = step(.001,height);
            GrassField f = grassField(root,tile.y,tile.x,fieldVariation(root),tip,c[22],c[23].xyz);
            float amount = c[23].w*standing;
            // The expanded field already draws opaque cutouts at full size.
            swayed.xy += amount*(height*f.bend+.14*f.clump*side);
            swayed.z += amount*.26*f.clump*height;
            float3 tint = lerp(f.colour,float3(1.,.95,.8),.5*tip*f.bloom);
            input.Diffuse.rgb *= lerp(float3(1.,1.,1.),tint,amount);
        }
)"
			// Field vertex colours store half the terrain tint to allow gains above one.
			"        input.Sway.y = 2.0;\n"
			"    }\n";
	}
	hlsl +=
		"    output.Diffuse = input.Diffuse * float4(input.Sway.yyy, 1.0);\n"
		"    output.Specular = float4(0.0, 0.0, 0.0, 0.0);\n"
		// Alpha is otherwise opaque. Restore it in both the shadow and colour
		// draws. Only the latter reads the animation inputs in c21.
		"    if (c[8].w != 0.0 && c[8].w != 1.0) output.Diffuse.a = 1.0;\n"
		"    if (c[8].w >= 2.0 && input.Diffuse.a < 1.0) {\n"
		"        float weights = round(255.0*(1.0-input.Diffuse.a));\n"
		"        float edge = floor(weights/16.0);\n"
		"        float exposure = (weights-16.0*edge)/15.0;\n"
		"        float flex = edge/15.0*(1.0-suppression)*c[21].z;\n"
		"        float4 cluster = leaf_cluster(input.Position,c[21].x,dot(swayed,c[7]),flex,\n"
		"            .63+2.7*min(length(sway.xy),.16));\n"
		"        swayed.xyz += cluster.xyz;\n"
		"        output.Diffuse.rgb *= 1.0 + float3(.21,.108,-.065)*cluster.w*saturate(3.0*exposure);\n"
		"        output.Specular.a = exposure*c[21].y;\n"
		"    }\n"
		"    output.Position = float4(dot(swayed, c[4]), dot(swayed, c[5]),\n"
		"        dot(swayed, c[6]), dot(swayed, c[7]));\n"
		"    output.TexCoord0 = input.TexCoord0;\n"
		"    output.TexCoord1 = ((float4(input.Position, 1.0) + c[32]) * c[33]).xy;\n";
	if (grass) {
		// Only dense grass packs the blade normal's sun cosine in diffuse
		// alpha. Restore opacity before the cutout test, even after sunset.
		hlsl +=
			"    if (c[20].w < 0.0 && c[20].y >= 0.0) {\n"
			"        output.Diffuse.a = 1.0;\n"
			"        output.Diffuse.rgb *= 1.45;\n"
			"    }\n"
			"    if (c[20].y > 0.0) {\n"
			"        float facing = (255.0*input.Diffuse.a-127.0)/127.0 - 0.26;\n"
			"        float wind = c[8 + sway_type].w * (1.0 - suppression);\n"
			"        float gleam = saturate(0.39 + 0.82*facing + 1.85*wind);\n"
			"        float detail = 1.0 - 0.5*saturate((output.Position.w - 78.0) / 175.0);\n"
			// GrassArt::Blade places roots, bends and tips at rows 56, 93 and 112.
			"        float tip = input.TexCoord0.y > .40 ? 1.0 : input.TexCoord0.y > .30 ? .48 : 0.0;\n"
			"        if (input.Diffuse.a < 1.0)\n"
			"            output.Diffuse.rgb *= 1.0 + c[20].y * detail * (0.44*facing + 0.18*tip*gleam*gleam);\n"
			"    } else if (c[20].y < 0.0) {\n"
			"        output.Diffuse.rgb *= c[20].z;\n"
			"    }\n";
	}
	write_unused_coordinates(hlsl, 2);
	hlsl +=
		"    output.Fog = 1.0;\n"
		"    return output;\n"
		"}\n";
}

// ffshader's declarations, member for member and in the same order, so a transcribed pixel program
// is bound with the same constant buffer, the same textures and the same samplers as a generated
// one.  Reading fewer of them than are declared costs nothing.
static void write_pixel_preamble(std::string & hlsl, bool volumetric = false,
	const char * declarations = NULL)
{
	for (unsigned stage = 0; stage < MAXIMUM_COMBINER_STAGES; ++stage) {
		char line[128];
		snprintf(line, sizeof(line),
			"Texture2D Texture%u : register(t%u);\n"
			"SamplerState Sampler%u : register(s%u);\n",
			stage, stage, stage, stage);
		hlsl += line;
	}

	hlsl +=
		"cbuffer CombinerConstants : register(b0)\n"
		"{\n"
		"    float4 TextureFactor;\n"
		"    float4 FogColour;\n"
		"    float4 AlphaReference;\n";
	{
		// The whole of DX11BackendClass::PixelConstantBlock up to the sun, in its order.  Declared
		// whether this program lights with it or not, because what follows is found by offset.
		char line[256];
		snprintf(line, sizeof(line),
			"    float4 NormalLightDirection[%u];\n"
			"    float4 NormalLightDiffuse[%u];\n"
			"    float4 NormalMapParameters;\n"
			"    float4 TerrainSunDirection;\n",
			NORMAL_MAPPED_LIGHTS, NORMAL_MAPPED_LIGHTS);
		hlsl += line;
	}
	// The shadow fields close the block, in the backend's order, and every transcribed program
	// declares them whether it reads them or not: a field is found by what comes before it.
	hlsl +=
		"    row_major float4x4 ShadowFromClip;\n"
		"    float4 ShadowParameters;\n"
		"    float4 ShadowViewport;\n"
		"    float4 ShadowSoftness;\n"
		"    float4 Sky;\n"
		"    float4 SkyUp;\n";
	// Ground receivers and Classic foam share the extended block (VOLUMETRIC_SAMPLING).
	if (volumetric) {
		hlsl += VOLUMETRIC_CONSTANTS;
	}
	hlsl += "};\n";
	hlsl += SHADOW_SAMPLING;
	if (volumetric) {
		hlsl += VOLUMETRIC_SAMPLING;
	}
	if (declarations != NULL) {
		hlsl += declarations;
	}
	hlsl +=
		"\n"
		"struct Input\n"
		"{\n"
		"    float4 Position  : SV_Position;\n"
		"    float4 Diffuse   : COLOR0;\n"
		"    float4 Specular  : COLOR1;\n";

	for (unsigned stage = 0; stage < MAXIMUM_COMBINER_STAGES; ++stage) {
		char line[64];
		snprintf(line, sizeof(line), "    float2 TexCoord%u : TEXCOORD%u;\n", stage, stage);
		hlsl += line;
	}

	hlsl += "    float Fog        : FOG;\n";
	hlsl +=
		"};\n"
		"\n";
	hlsl +=
		"float4 main(Input input) : SV_Target\n"
		"{\n";

	for (unsigned stage = 0; stage < MAXIMUM_COMBINER_STAGES; ++stage) {
		char line[128];
		snprintf(line, sizeof(line),
			"    float4 texel%u = Texture%u.Sample(Sampler%u, input.TexCoord%u);\n",
			stage, stage, stage, stage);
		hlsl += line;
	}
}

/*
** The trapezoid water, the ps.1.1 W3DWater assembles for every flat water body:
**
**     tex t0 ; the water texture
**     tex t1 ; white highlights on black
**     tex t2 ; the same highlights, tiled harder, on the camera space position
**     tex t3 ; the shroud, or white where there is none
**     mul r0, v0, t0
**     mad r0.rgb, t1, t2, r0
**     mul r0.rgb, r0, t3
**
** ps_1_1's registers hold [-1, 1] (PixelShader1xMaxValue 1, the documented minimum for ps 1.0 to 1.3),
** and only a _sat modifier or the final write clamps to [0, 1].  Every value here is a product or sum
** of texels and vertex colours in [0, 1], so none goes below zero, and the saturate on each line is the
** clamp at one: the same result.  Measured against the tests' ps_1_1 interpreter on captured draws (A3e-3).
** The alpha is the vertex alpha times the water texture's and the shroud never touches it: a
** shrouded stretch of water is dark, not transparent.
*/
static void write_trapezoid_water(std::string & hlsl)
{
	write_pixel_preamble(hlsl);
	hlsl +=
		"    float4 current = saturate(input.Diffuse * texel0);\n"
		"    current.rgb = saturate(texel1.rgb * texel2.rgb + current.rgb);\n"
		"    current.rgb = saturate(current.rgb * texel3.rgb);\n";
}

/*
** The river water, the same four stages with the sparkles kept apart from the base colour:
**
**     mul r0.rgb, v0, t0    ; the water, tinted by the vertex colour
**     mov r0.a, t0          ; the vertex alpha carries the shroud and must not fade the water
**     mul r1, t1, t2
**     add r1.rgb, r1, t3
**     mul r1.rgb, r1, v0.a  ; the sparkles and the edge glow do get darkened by the shroud
**     +mul r0.a, r0, t3
**     add r0.rgb, r0, r1
**
** The + pairs that alpha instruction with the colour one above it, so it reads r0.a as the previous
** line left it and writes the shroud's alpha into it.
*/
static void write_river_water(std::string & hlsl)
{
	write_pixel_preamble(hlsl);
	hlsl +=
		"    float4 current;\n"
		"    current.rgb = saturate(input.Diffuse.rgb * texel0.rgb);\n"
		"    current.a = saturate(texel0.a * texel3.a);\n"
		"    float3 sparkle = saturate(texel1.rgb * texel2.rgb);\n"
		"    sparkle = saturate(sparkle + texel3.rgb);\n"
		"    sparkle = saturate(sparkle * input.Diffuse.a);\n"
		"    current.rgb = saturate(current.rgb + sparkle);\n";
}

/*
** The water with foam on it (the Water Foam option), shared by Direct3D 11 and SDL3.
**
** How deep the water is under a pixel comes out of the scene's depth, the soft particles' copy at
** t7, which W3DWater takes right before it draws: the ground and every opaque object are in it and
** the water is not.  The pixel and what stands behind it both go back to the world through
** WorldFromClip, and the depth is the height between them.  The backend uploads that matrix and
** ShadowViewport for every program that reads the scene's depth, sun's map or not; a cleared depth
** or no copy at all (a null view reads zero) counts as deep water: no foam band, no edge.
**
** Where the foam sits comes from TexCoord2, which both waters fill with the camera position taken
** back to the world, times NOISE_REPEAT_FACTOR (1/16), plus the scroll: times sixteen it is the
** world drifting with the water, interpolated exactly, where the depth's way back would shimmer.
** The swell's phase rides in TextureFactor.g and turns the two noise layers round circles in
** opposite directions, so the flecks boil instead of sliding.  A feathered trapezoid hands over the
** curve the shoreline tiles wrote into the frame's alpha (TextureFactor.r times 32 is the depth
** that turns opaque, .a the deepest opacity) and W3DWater blends on the source alpha in place of
** the destination's, so the shallow foam is not faded out with the water around it.
**
** The sun's shadow lands on the surface last but the shroud, through SHADOW_APPLY, the way the
** ground takes it.  Every number to tune is a WATER_FOAM_ constant at the top of the text.
*/
static const char * const WATER_FOAM_SAMPLING =
	"Texture2D SceneDepth : register(t7);\n"
	"\n"
	"static const float  WATER_FOAM_SHORE_DEPTH = 3.0;   // world units of water the lace at the shore reaches through\n"
	"static const float  WATER_FOAM_SHORE = 0.75;        // lace strength at the water's edge\n"
	"static const float  WATER_FOAM_EDGE = 0.6;          // world units over which the water fades into the bank\n"
	"static const float  WATER_FOAM_FINE = 0.16;         // lace, cells per world unit of its coarsest octave\n"
	"static const float  WATER_FOAM_BROAD = 0.022;       // the patches whitecaps gather in\n"
	"static const float  WATER_FOAM_SWIRL = 0.9;         // how far a cycle moves the lace, in cells\n"
	"static const float  WATER_FOAM_CAPS = 0.32;         // whitecap strength\n"
	"static const float  WATER_FOAM_CAP_LOW = 0.52;      // broad patch value where whitecaps start\n"
	"static const float  WATER_FOAM_CAP_HIGH = 0.74;     // and where they are at full strength\n"
	"static const float  WATER_FOAM_OPACITY = 0.85;      // how opaque full foam makes the water\n"
	"static const float3 WATER_FOAM_COLOUR = float3(0.90, 0.94, 0.96);\n"
	"\n"
	"float foam_hash(float2 p)\n"
	"{\n"
	"    float3 q = frac(p.xyx * 0.1031);\n"
	"    q += dot(q, q.yzx + 33.33);\n"
	"    return frac((q.x + q.y) * q.z);\n"
	"}\n"
	"\n"
	"float foam_noise(float2 p)\n"
	"{\n"
	"    float2 i = floor(p);\n"
	"    float2 f = frac(p);\n"
	"    f = f * f * (3.0 - 2.0 * f);\n"
	"    return lerp(lerp(foam_hash(i), foam_hash(i + float2(1.0, 0.0)), f.x),\n"
	"                lerp(foam_hash(i + float2(0.0, 1.0)), foam_hash(i + float2(1.0, 1.0)), f.x), f.y);\n"
	"}\n"
	"\n"
	"float3 foam_world(float2 pixel, float depth)\n"
	"{\n"
	"    float2 ndc = float2(pixel.x * ShadowViewport.x * 2.0 - 1.0, 1.0 - pixel.y * ShadowViewport.y * 2.0);\n"
	"    float4 world = mul(float4(ndc, depth, 1.0), WorldFromClip);\n"
	"    return world.xyz / world.w;\n"
	"}\n"
	"\n"
	"float foam_water_depth(float4 position)\n"
	"{\n"
	"    float scene = SceneDepth.Load(int3(position.xy, 0)).r;\n"
	"    if (ShadowViewport.x <= 0.0 || scene <= 0.0 || scene >= 1.0) return 1000.0;\n"
	"    return max(foam_world(position.xy, position.z).z - foam_world(position.xy, scene).z, 0.0);\n"
	"}\n"
	"\n"
	// Foam is a web of thin veins.  Value noise thresholded on its own shows its lattice as square blocks,
	// so every octave turns away from the last and the veins come from where the noise crosses its middle.
	// The fine octave's crease goes under a pixel from the top of the camera, and there it crawls as the
	// swell moves it, so it hands over to its own mean as a pixel grows past a quarter of its cell.
	"float foam_lace(float2 p)\n"
	"{\n"
	"    float pixel = max(length(ddx(p)), length(ddy(p))) * 2.03;\n"
	"    float2x2 turn = float2x2(0.8, 0.6, -0.6, 0.8);\n"
	"    float2 q = mul(turn, p);\n"
	"    float wander = foam_noise(q * 0.5 + 7.3);\n"
	"    q += float2(wander, foam_noise(q.yx * 0.5 + 19.1)) * 1.6;\n"
	"    float one = 1.0 - abs(2.0 * foam_noise(q) - 1.0);\n"
	"    q = mul(turn, q) * 2.03 + 3.7;\n"
	"    float two = 1.0 - abs(2.0 * foam_noise(q) - 1.0);\n"
	"    return one * lerp(two, 0.64, saturate((pixel - 0.25) * 2.0));\n"
	"}\n"
	"\n"
	"float foam_amount(float2 world, float depth, float phase)\n"
	"{\n"
	"    float angle = phase * 6.2831853;\n"
	"    float2 swirl = float2(cos(angle), sin(angle)) * WATER_FOAM_SWIRL;\n"
	"    float lace = foam_lace(world * WATER_FOAM_FINE + swirl);\n"
	"    float aa = fwidth(lace);\n"
	// Bent and doubled, or the patches gather on the broad noise's own lattice as faint squares.
	"    float2 patch = mul(float2x2(0.8, -0.6, 0.6, 0.8), world) * WATER_FOAM_BROAD - swirl.yx * 0.1;\n"
	"    patch += float2(foam_noise(patch * 0.61 + 3.1), foam_noise(patch.yx * 0.61 + 11.7)) * 1.5;\n"
	"    float broad = foam_noise(patch) * 0.65 + foam_noise(mul(float2x2(0.6, 0.8, -0.8, 0.6), patch) * 2.3 + 5.3) * 0.35;\n"
	"    float caps = smoothstep(0.55 - aa, 0.95 + aa, lace) * smoothstep(WATER_FOAM_CAP_LOW, WATER_FOAM_CAP_HIGH, broad) * WATER_FOAM_CAPS;\n"
	"    // The lace thickens toward the edge and only there does it close up, so the shore laps.\n"
	"    float shore = 1.0 - saturate(depth / WATER_FOAM_SHORE_DEPTH);\n"
	"    float band = smoothstep(0.7 - 0.55 * shore - aa, 0.95 - 0.45 * shore + aa, lace) * sqrt(shore) * WATER_FOAM_SHORE;\n"
	"    return saturate(max(caps, band));\n"
	"}\n"
	"\n";

// The foam, the feather and the bank's fade, after the water's own colour and before the shadow.
// shade is how bright the vertex colour lets the foam be, which carries the river's shroud.
static void write_water_foam(std::string & hlsl, const char * edge_alpha)
{
	hlsl +=
		"    float water_depth = foam_water_depth(input.Position);\n"
		"    float foam = foam_amount(input.TexCoord2 * 16.0, water_depth, TextureFactor.g);\n"
		"    if (TextureFactor.a > 0.0) {\n"
		"        current.a = min(water_depth / max(TextureFactor.r * 32.0, 0.01), TextureFactor.a);\n"
		"    }\n"
		"    float shade = max(input.Diffuse.r, max(input.Diffuse.g, input.Diffuse.b));\n"
		"    current.rgb = lerp(current.rgb, WATER_FOAM_COLOUR * shade, foam);\n"
		"    current.a = lerp(current.a, ";
	hlsl += edge_alpha;
	hlsl +=
		", foam * WATER_FOAM_OPACITY) * saturate(water_depth / WATER_FOAM_EDGE);\n";
	hlsl += SHADOW_APPLY;
}

static void write_trapezoid_water_foam(std::string & hlsl)
{
	write_pixel_preamble(hlsl, true, WATER_FOAM_SAMPLING);
	hlsl +=
		"    float4 current = saturate(input.Diffuse * texel0);\n"
		"    current.rgb = saturate(texel1.rgb * texel2.rgb + current.rgb);\n";
	write_water_foam(hlsl, "1.0");
	hlsl += "    current.rgb = saturate(current.rgb * texel3.rgb);\n";
}

// The river's edge texture fades its ends as well as its banks, and the foam stops where it does.
static void write_river_water_foam(std::string & hlsl)
{
	write_pixel_preamble(hlsl, true, WATER_FOAM_SAMPLING);
	hlsl +=
		"    float4 current;\n"
		"    current.rgb = saturate(input.Diffuse.rgb * texel0.rgb);\n"
		"    current.a = saturate(texel0.a * texel3.a);\n"
		"    float3 sparkle = saturate(texel1.rgb * texel2.rgb);\n"
		"    sparkle = saturate(sparkle + texel3.rgb);\n"
		"    sparkle = saturate(sparkle * input.Diffuse.a);\n"
		"    current.rgb = saturate(current.rgb + sparkle);\n";
	write_water_foam(hlsl, "texel3.a");
}

bool EngineShader_Reads_Scene_Depth(EngineShaderProgram program)
{
	return program == ENGINE_SHADER_WATER_TRAPEZOID_FOAM || program == ENGINE_SHADER_WATER_RIVER_FOAM;
}

bool EngineShader_Uses_Extended_Pixel_Constants(EngineShaderProgram program)
{
	return EngineShader_Paints_Ground(program) || EngineShader_Reads_Scene_Depth(program);
}

/*
** The reflection W3DWater lays over map water once the water itself is drawn:
**
**     def c1, 0.333333, 0.333333, 0.333333, 0
**     tex t0 ; the mirrored scene, looked up through a projected stage
**     dp3 r1.rgb, t0, c1
**     mov r1.rgb, 1-r1
**     add r1.rgb, r1, r1
**     add r1.rgb, r1, r1
**     mul r0.rgb, r1, c0
**     mov r0.rgb, 1-r0
**     +mov r0.a, c0
**
** The result multiplies the water already drawn, and the mirror was cleared to white, so open sky
** leaves the water its own colour.  Whatever stands in the mirror darkens it by the same amount
** whatever its own colour: a sunlit palm is nearly as bright as the white around it and used to
** vanish from the water the moment the fog lifted off it.  The two doublings clamp at one each, which
** is the saturate.  D3D9 reads the strength out of c0.  A transcribed program shares the combiners'
** constant buffer and not the engine's register bank, so here it is the texture factor's alpha,
** which W3DWater sets to the same value.
*/
static void write_water_reflection(std::string & hlsl)
{
	write_pixel_preamble(hlsl);
	hlsl +=
		"    float coverage = saturate((1.0 - dot(texel0.rgb, float3(0.333333, 0.333333, 0.333333))) * 4.0);\n"
		"    float4 current = float4((1.0 - TextureFactor.a * coverage).xxx, TextureFactor.a);\n";
}

/*
** The grey the campaign briefings and some cutscenes lay over the whole view, ScreenBWFilter's:
**
**     tex t0                ; the frame, rendered into a texture first
**     dp3 r1, t0, c0        ; c0 is (0.3, 0.59, 0.11), the luminance
**     mul r1, r1, c1        ; c1 tints it: white, red or green, alpha one
**     lrp r0, c2, r1, t0    ; c2 is the fade, the same value in all four
**
** D3D9 reads the tint and the fade out of c1 and c2.  Here they ride in the texture factor, tint in
** the colour and fade in the alpha, which ScreenBWFilter sets beside the constants.  c2.w is one
** whatever the fade, so the alpha comes out as the luminance at every step of it.
*/
static void write_monochrome(std::string & hlsl)
{
	write_pixel_preamble(hlsl);
	hlsl +=
		"    float luminance = saturate(dot(texel0.rgb, float3(0.3, 0.59, 0.11)));\n"
		"    float4 tinted = saturate(luminance * float4(TextureFactor.rgb, 1.0));\n"
		"    float4 current = lerp(texel0, tinted, float4(TextureFactor.aaa, 1.0));\n";
}

// ps_1_1's registers hold [-1, 1] and only _sat or the final write clamps to [0, 1] (see the trapezoid
// water above).  A chain of products of values in [0, 1] never goes below zero, so the clamp that
// matters is the one at the top, and it applies at every step, not only the last: a chain that
// overflows in the middle and comes back down is a different colour with the clamps than without them.
static void write_multiply_chain(std::string & hlsl, const EngineShaderEntry & entry,
	const PixelPipelineDescription & pipeline, bool volumetric, bool sdl)
{
	// The sun per pixel needs WorldFromClip, which only the Direct3D 11 text declares.
	const bool relight = pipeline.TerrainRelight && volumetric;
	// The Ground Relief option rides on it: the two layer ground blends by the relief, and roadnoise2,
	// which the 3-way tiles draw with under cloud and light map (the roads themselves draw with it
	// off), takes stage 0's relief alone.
	const bool two_layers = entry.Opening == TERRAIN_OPENING;
	const bool relief = pipeline.TerrainRelief && relight && (two_layers || entry.Opening == ROAD_NOISE_2_OPENING);
	write_pixel_preamble(hlsl, volumetric,
		relief ? TERRAIN_RELIEF_SAMPLING : (relight ? TERRAIN_RELIGHT_SAMPLING : NULL));
	if (sdl) {
		// The flat path without a shroud puts clouds in slot 0. A light map or
		// shroud in any of these slots has a zero fade. Preserve sampled alpha.
		if (entry.Opening == FLAT_TERRAIN_OPENING)
			hlsl += "    texel0.rgb = lerp(texel0.rgb, 1.0, AlphaReference.y);\n";
		if (entry.Opening == ROAD_NOISE_2_OPENING)
			hlsl += "    texel1.rgb = lerp(texel1.rgb, 1.0, AlphaReference.z);\n";
		if (entry.Chain == TERRAIN_NOISE_CHAIN || entry.Chain == TERRAIN_NOISE_2_CHAIN)
			hlsl += "    texel2.rgb = lerp(texel2.rgb, 1.0, AlphaReference.w);\n";
	}
	if (relief) {
		hlsl += two_layers ? TERRAIN_RELIEF_APPLY : TERRAIN_RELIEF_APPLY_ONE_LAYER;
	}
	else if (relight) {
		hlsl += TERRAIN_RELIGHT_APPLY;
	}

	hlsl += "    float4 current = saturate(";
	hlsl += relief && two_layers ? TERRAIN_RELIEF_OPENING : entry.Opening;
	hlsl += ");\n";

	for (const char * const * step = entry.Chain; *step != NULL; ++step) {
		hlsl += "    current = saturate(current * ";
		hlsl += *step;
		hlsl += ");\n";
	}

	// The ground is where a shadow is read, so every transcribed program that paints it takes one.
	hlsl += volumetric ? VOLUMETRIC_SHADOW_APPLY : SHADOW_APPLY;
}

bool EngineShader_Paints_Ground(EngineShaderProgram program)
{
	return program == ENGINE_SHADER_TERRAIN || program == ENGINE_SHADER_TERRAIN_NOISE
		|| program == ENGINE_SHADER_TERRAIN_NOISE_2 || program == ENGINE_SHADER_FLAT_TERRAIN
		|| program == ENGINE_SHADER_FLAT_TERRAIN_BASE || program == ENGINE_SHADER_FLAT_TERRAIN_NOISE
		|| program == ENGINE_SHADER_FLAT_TERRAIN_NOISE_2 || program == ENGINE_SHADER_ROAD_NOISE_2;
}

static char lowered(char character)
{
	return (character >= 'A' && character <= 'Z') ? (char)(character - 'A' + 'a') : character;
}

// The last path component, lowered, compared against the table.  The engine writes its paths with
// backslashes and mixed case, and neither is worth carrying into the table.
EngineShaderProgram EngineShader_From_File(const char * file_path)
{
	if (file_path == NULL) {
		return ENGINE_SHADER_NONE;
	}

	const char * name = file_path;
	for (const char * step = file_path; *step != '\0'; ++step) {
		if (*step == '\\' || *step == '/') {
			name = step + 1;
		}
	}

	for (unsigned entry = 0; entry < ENGINE_SHADER_COUNT; ++entry) {
		const char * wanted = ENGINE_SHADERS[entry].FileName;
		const char * found = name;
		while (*wanted != '\0' && lowered(*found) == *wanted) {
			++wanted;
			++found;
		}
		if (*wanted == '\0' && *found == '\0') {
			return ENGINE_SHADERS[entry].Program;
		}
	}
	return ENGINE_SHADER_NONE;
}

bool EngineShader_Vertex_Program(EngineShaderProgram program, std::string & hlsl,
	VertexShaderTarget target)
{
	// Transcribed for the D3D11 profile only: on D3D9 the shipped .vso ran on the device itself.
	// SDL3 GPU is the D3D11 text with its bindings rewritten.
	if (target == VERTEX_SHADER_TARGET_D3D9) {
		hlsl.clear();
		return false;
	}
	if (target == VERTEX_SHADER_TARGET_SDL3_GPU) {
#if ZH_VULKAN_WATER
		if (program == ENGINE_SHADER_GRASS) {
			hlsl.clear();
			write_trees(hlsl, true, true);
			return SDL3_Shader_Retarget(hlsl, true);
		}
#endif
		return EngineShader_Vertex_Program(program, hlsl, VERTEX_SHADER_TARGET_D3D11)
			&& SDL3_Shader_Retarget(hlsl, true);
	}

	hlsl.clear();
	switch (program) {
	case ENGINE_SHADER_TREES:
		write_trees(hlsl);
		return true;
	case ENGINE_SHADER_GRASS:
		write_trees(hlsl, true);
		return true;
	default:
		return false;
	}
}

static bool write_engine_pixel_program(EngineShaderProgram program,
	const PixelPipelineDescription & pipeline, std::string & hlsl, CombinerShaderTarget target);

// SDL map water has a dedicated, explicitly packed uniform block (SdlWaterPixelConstants).
// Runtime-generated normal detail, terrain depth, refraction and the coloured planar reflection
// are composed before the existing shore/shroud alpha blend. No additional assets are required.
static void write_modern_water(std::string & hlsl, bool river,
	const WaterPerformanceSettings::Configuration &quality = WaterPerformanceSettings::Configuration(),
	bool waveHeading = false, bool waterOpenSea = false, bool liveTuning = false, bool cleanMain = false,
	bool waterRayFilter = false, bool heldProjection = false, bool optimizeMaterial = false, bool aircraftRipples = false,
    bool physicalRotor = false, bool inactiveWaterLevel = false)
{
	const char *coastalSurfOption=getenv("ZH_WATER_SURF_GPU");
#if ZH_VULKAN_WATER
	const bool coastalSurf=!river && coastalSurfOption && strcmp(coastalSurfOption,"1")==0;
#else
	const bool coastalSurf=false;
#endif
	const bool bowLift=WaterBowLift::Enabled();
	const bool riverFft=river && waveHeading;
    // setupModernWaterShader always uploads WaterParameters.y = 1 for a river.
    // Fold its zero ocean weights while generating the SDL material. Otherwise
    // every river fragment evaluates the swell and shore fit during a splash.
    const bool riverMaterial=river && optimizeMaterial;
	const bool visualContact=WaterHullVisual::Enabled();
	const char *visualDebugOption=getenv("ZH_WATER_DEBUG");
	const bool aircraftInterference=aircraftRipples && visualDebugOption && strcmp(visualDebugOption,"aircraft-interference")==0;
	const bool visualDiagnostic=visualContact && visualDebugOption &&
		(strcmp(visualDebugOption,"contact-mesh-query")==0 || strcmp(visualDebugOption,"contact-mesh-sources")==0);
	hlsl.clear();
	hlsl += std::string("#define WATER_SCENE_REFLECTIONS ") + (quality.sceneReflections ? "1\n" : "0\n");
	hlsl += "#define WATER_REFRACTION_QUALITY " + std::to_string(int(quality.refraction)) + "\n";
#if ZH_VULKAN_WATER
	hlsl += "#define WATER_ANALYTIC_ELISION 1\n";
	{
		// A/B experiment only: ZH_WATER_MEDIUM=wind prototypes one medium (docs/modern-water-single-medium.md step 3).
		hlsl += (WaterFftSampling::OneMediumWindEnabled() && waveHeading && !river) ? "#define WATER_ONE_MEDIUM 1\n" : "#define WATER_ONE_MEDIUM 0\n";
	}
#else
	hlsl += "#define WATER_ANALYTIC_ELISION 0\n";
#endif
	for (unsigned stage = 0; stage < (coastalSurf?16u:15u); ++stage) {
		if(stage>=8 && stage<14) continue;
		char line[128];
		snprintf(line, sizeof(line), "Texture2D Texture%u : register(t%u);\nSamplerState Sampler%u : register(s%u);\n", stage, stage, stage, stage);
		hlsl += line;
	}
	hlsl += "Texture2DArray OceanMaps : register(t8);\nSamplerState OceanSampler : register(s8);\n";
	hlsl += WaterFftSampling::UniformSource("CombinerConstants",0,visualContact,liveTuning,waterRayFilter,heldProjection,aircraftRipples);
	std::string sunSampling=SHADOW_SAMPLING SUN_SMOKE_SAMPLING;
	for(const auto &binding : {std::pair<const char*,const char*>("register(t5)","register(t9)"),
		{"register(s5)","register(s9)"},{"register(t6)","register(t10)"},{"register(s6)","register(s10)"}}) {
		const size_t at=sunSampling.find(binding.first);
		if(at!=std::string::npos) sunSampling.replace(at,strlen(binding.first),binding.second);
	}
	hlsl += sunSampling;
	hlsl += R"HLSL(struct Input
{
    float4 Position : SV_Position;
    float4 Diffuse : COLOR0;
    float4 Specular : COLOR1;
)HLSL";
	for (unsigned stage = 0; stage < MAXIMUM_COMBINER_STAGES; ++stage) {
		char line[80];
		snprintf(line, sizeof(line), "    float2 TexCoord%u : TEXCOORD%u;\n", stage, stage);
		hlsl += line;
	}
	hlsl += R"HLSL(    float Fog : FOG;
};
// The legacy scene targets use UNORM rather than sRGB. Decode their colours for light transport,
// then encode the composed water once before the legacy fog and shoreline blend.
float3 waterLinear(float3 rgb) { return pow(max(rgb, float3(0, 0, 0)), 2.2); }
float3 waterDisplay(float3 rgb) { return pow(saturate(rgb), 1.0 / 2.2); }
float oceanHash(float2 p)
{
    float3 q = frac(float3(p.x, p.y, p.x) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}
float oceanNoise(float2 p)
{
    float2 cell = floor(p), f = frac(p);
    f = f*f*(3.0-2.0*f);
    return lerp(lerp(oceanHash(cell), oceanHash(cell+float2(1,0)), f.x),
        lerp(oceanHash(cell+float2(0,1)), oceanHash(cell+float2(1,1)), f.x), f.y);
}
// Broad radiance belongs to the reflected sky direction. It therefore follows the evolving
// surface normal instead of looking like a second texture sliding across the water plane.
float3 oceanSky(float3 ray, float3 light, float daylight)
{
    float horizon = pow(1.0-saturate(ray.z), 4.0);
    float2 sunAxis = normalize(light.xy + float2(0.00001,0));
    float2 skyPlane = float2(dot(ray.xy,sunAxis),dot(ray.xy,float2(-sunAxis.y,sunAxis.x)))
        / (0.45+abs(ray.z));
    float cloud = oceanNoise(skyPlane*2.7+float2(7.8,2.3))*0.7
        + oceanNoise(skyPlane*6.1+float2(0.4,13.7))*0.3;
    // A single broad cloud bank lights only the facets reflecting that portion of the sky.
    // Its direction follows the sky's sun-relative frame, independent of the camera and waves.
    float3 cloudDirection=normalize(float3(-sunAxis.y,sunAxis.x,0.85));
    float cloudBank=pow(saturate(dot(ray,cloudDirection)),48.0);
    cloud = smoothstep(0.46,0.73,cloud) * (0.04+1.5*cloudBank);
    // A finite bright part of the sky produces broken silver facets. An azimuth-uniform bright
    // horizon instead illuminates every crest equally, making the waves look like pale stripes.
    float3 radiance = lerp(float3(0.016,0.055,0.110),float3(0.023,0.070,0.130),horizon);
    radiance += cloud*float3(1.85,1.96,2.04);
    radiance += pow(saturate(dot(ray,light)),12.0)*float3(0.24,0.18,0.10);
    // Downward reflected rays see adjacent water. Keep the horizon transition continuous, but
    // do not extend a bright sky over the whole lower hemisphere.
    radiance = lerp(float3(0.001,0.005,0.010),radiance,smoothstep(-0.12,0.18,ray.z));
    return radiance * (0.06+0.94*daylight);
}
float3 oceanEnvironment(float3 ray,float3 light,float daylight,float roughness)
{
    // The unresolved ripple distribution broadens every reflected light source, including the
    // sky. Sampling its sharp horizon/cloud field only once makes small normal changes flicker.
    float3 tangent=normalize(cross(ray,float3(0,0,1))+float3(0.00001,0,0));
    float3 bitangent=cross(ray,tangent);
    float cone=max(roughness,0.22)*0.85;
    float3 value=oceanSky(ray,light,daylight)*0.4;
    value+=oceanSky(normalize(ray+tangent*cone),light,daylight)*0.15;
    value+=oceanSky(normalize(ray-tangent*cone),light,daylight)*0.15;
    value+=oceanSky(normalize(ray+bitangent*cone),light,daylight)*0.15;
    value+=oceanSky(normalize(ray-bitangent*cone),light,daylight)*0.15;
    return value;
}
float terrainHeight(float2 p)
{
    float2 uv = (p + TerrainParameters.xx + 5.0) / max(TerrainParameters.y, 1.0);
    return Texture2.SampleLevel(Sampler2, uv, 0.0).r * TerrainParameters.z;
}
// Mip 1 of the terrain binding is present only on maps with active fords.
// Load explicitly so the base terrain and wave cage keep their level-zero
// samplers. Uncovered cells contribute neither direction nor deck height.
)HLSL";
    hlsl += river
        ? "float4 waterFord(float2 p, float level, float ground, float time, float footprint, float2 riverUV, float2 downstream)\n"
        : "float4 waterFord(float2 p, float level, float ground, float time, float footprint)\n";
    hlsl += R"HLSL({
    float bedDepth=level-ground;
    [branch] if(MaterialOptics.z<0.5 || bedDepth<=0.0 || bedDepth>=10.0) return 0;
    float2 cell=(p+TerrainParameters.xx)/20.0-0.5;
    int2 lo=int2(floor(cell));
    int side=int(TerrainParameters.y/20.0);
    if(any(lo<0) || any(lo+1>=side)) return 0;
    float2 f=frac(cell);
    float4 deck=lerp(lerp(Texture2.Load(int3(lo,1)),Texture2.Load(int3(lo+int2(1,0),1)),f.x),
                     lerp(Texture2.Load(int3(lo+int2(0,1),1)),Texture2.Load(int3(lo+1,1)),f.x),f.y);
    if(deck.a<=0.5) return 0;
    float height=deck.b*TerrainParameters.z/deck.a;
    float mask=smoothstep(0.5,1.0,deck.a)*(1.0-smoothstep(2.0,4.0,abs(level-height)))
        *smoothstep(0.0,0.8,bedDepth)*(1.0-smoothstep(4.0,10.0,bedDepth));
    [branch] if(mask<=0.0) return 0;

)HLSL";
    if (riverFft) hlsl += R"HLSL(    // The crossing changes visibility only. Its waves come from the river.
    if(MaterialOptics.w>0.5) return float4(0,0,0,mask);
)HLSL";
    if (river) hlsl += R"HLSL(    // drawModernWaterPatch scrolls V downstream through bends. U spans half
    // a repeat between banks. Use a 256-unit reference width for the noise
    // and reduce its drift to account for the motion already in V.
    float2 flow=downstream*rsqrt(max(dot(downstream,downstream),1e-12));
    float2 crossFlow=float2(-flow.y,flow.x);
    float2 q=float2(riverUV.y,2.0*riverUV.x)*256.0;
    time*=2.0/3.0;
)HLSL";
    else hlsl += R"HLSL(    // Flat patches lack a river direction. Use the deck's cross axis in world space.
    float2 flow=deck.rg*(255.0/deck.a)-128.0;
    flow/=max(length(flow),1.0);
    float2 crossFlow=float2(-flow.y,flow.x);
    float2 q=float2(dot(p,flow),dot(p,crossFlow));
)HLSL";
    hlsl += R"HLSL(    float warp=oceanNoise(q*float2(0.033,0.052)-float2(0.17,0.0)*time)-0.5;
    float eddies=oceanNoise(q*float2(0.071,0.10)-float2(0.5,0.08)*time)-0.5;
    float2 current=q+float2(13.0*warp+4.0*eddies,6.0*eddies);
    float broad=oceanNoise(float2(0.19*current.x+0.042*q.y-1.42*time,0.096*current.y));
    float fine=oceanNoise(float2(0.39*current.x-0.11*q.y-3.5*time,0.22*current.y+0.18*time));
    float2 resolved=1.0-smoothstep(float2(2.0,0.9),float2(5.0,2.8),footprint);
    float2 waves=(float2(broad,fine)-0.5)*resolved;
    float2 slope=flow*dot(waves,float2(0.25,0.18))+crossFlow*(0.10*eddies+0.11*waves.y);
    float glint=smoothstep(0.15,0.59,waves.x+waves.y+eddies*0.25);
    return float4(slope,glint,1.0)*mask;
}
float terrainSun(float3 world, float3 light)
{
    float visible = 1.0;
    if (TerrainParameters.w > 0.5) {
        float distance = 12.0;
        for (int i = 0; i < 6; ++i) {
            float3 ray = world + light * distance;
            visible = min(visible, smoothstep(-0.6, 1.2, ray.z - terrainHeight(ray.xy)));
            distance *= 2.0;
        }
    }
    return visible;
}
// The scene captures, viewport and optical offsets remain in scene pixels. Leave the
// wave filters' derivatives in raster pixels so they also filter the coarser shading grid.
float2 waterPixelScale()
{
    return CameraPosition.w > 0.0 ? float2(CameraPosition.w, SunDirection.w) : float2(1.0, 1.0);
}
float2 pixelOffset(float2 offset, float2 dx, float2 dy)
{
    float2 scale = waterPixelScale();
    dx /= scale.x;
    dy /= scale.y;
    float determinant = dx.x * dy.y - dx.y * dy.x;
    float inverse = abs(determinant) > 0.00001 ? 1.0 / determinant : 0.0;
    return float2(offset.x * dy.y - offset.y * dy.x, dx.x * offset.y - dx.y * offset.x) * inverse;
}
float4 waterMirrorTexel(int2 pixel, int2 size)
{
    float3 colour=Texture1.Load(int3(clamp(pixel,int2(0,0),size-1),0)).rgb;
    // Legacy terrain cannot supply coverage alpha. Resolve the black-clear convention
    // BEFORE filtering, so a partially covered texel does not become an opaque black rim.
    float coverage=saturate(max(max(colour.r,colour.g),colour.b)*64.0);
    return float4(colour*coverage,coverage);
}
float4 waterMirrorFiltered(float2 uv, int2 size)
{
    float2 p=saturate(uv)*float2(size)-0.5, f=frac(p);
    int2 base=int2(floor(p));
    float4 c00=waterMirrorTexel(base,size), c10=waterMirrorTexel(base+int2(1,0),size);
    float4 c01=waterMirrorTexel(base+int2(0,1),size), c11=waterMirrorTexel(base+int2(1,1),size);
    // Preserve the existing display-space texture filtering, but carry coverage with it.
    return lerp(lerp(c00,c10,f.x),lerp(c01,c11,f.x),f.y);
}
float3 scenePosition(float2 pixel, float deviceDepth)
{
    float2 uv = (pixel - Viewport.xy) / max(Viewport.zw, float2(1, 1));
    float4 p = mul(float4(uv * float2(2, -2) + float2(-1, 1), deviceDepth, 1), WorldFromClip);
    return p.xyz / p.w;
}
// Viewport.xy already contains the legacy +0.5; these are source pixel-centre bounds.
float2 waterScenePixel(float2 pixel)
{
    float2 firstPixel = max(float2(0.5, 0.5), Viewport.xy);
    float2 lastPixel = min(1.0 / SceneParameters.yz - 0.5,
        Viewport.xy + Viewport.zw - 1.0);
    return clamp(pixel, firstPixel, lastPixel);
}
// Depth is a point-sampled independent scene snapshot, including submerged objects.
// Preserve the existing terrain fallback when no actual scene hit is available.
float3 bottomPosition(float2 pixel, float3 surface, float baseLevel)
{
    float h = TerrainParameters.w > 0.5 ? terrainHeight(surface.xy) : baseLevel - 20.0;
    float3 fallback = float3(surface.xy, min(h, baseLevel));
    if (SceneParameters.w < 0.5) return fallback;
    pixel = waterScenePixel(floor(pixel) + 0.5);
    float d = Texture6.SampleLevel(Sampler6, pixel * SceneParameters.yz, 0).r;
    if (d >= 0.999999) return fallback;
    return scenePosition(pixel, d);
}
float2 waterRefractionPixels(float opticalDepth, float3 view, float3 normal, float2 dx, float2 dy)
{
    float3 incident = -view;
    float3 underwater = refract(incident, normal, 0.75);
    // A downward ray meets a plane D below its origin at -D * ray.xy/ray.z.
    // Subtract the incident-ray hit from the refracted-ray hit in that order.
    // The local screen Jacobian remains the existing bounded perspective approximation.
    float2 displacement = opticalDepth * (incident.xy / min(incident.z, -0.1)
        - underwater.xy / min(underwater.z, -0.1));
    float2 pixels = clamp(pixelOffset(displacement, dx, dy), float2(-8, -8), float2(8, 8));
    return pixels * smoothstep(0.15, 2.5, opticalDepth);
}
struct WaterRefractionSample
{
    float2 pixel;
    float3 bottom;
    float3 colour;
    float accepted;
};
// Colour reconstruction includes only taps with a real submerged scene hit.
// Clear/invalid depth cannot use the terrain fallback as evidence for displaced colour.
bool waterRefractionHit(float2 texel, float3 world, float3 opticalWorld, float3 view, out float3 hit)
{
    hit = float3(0, 0, 0);
    float d = Texture6.SampleLevel(Sampler6, texel * SceneParameters.yz, 0).r;
    if (!(d >= 0.0 && d < 0.999999)) return false;
    hit = scenePosition(texel, d);
    return hit.z <= min(world.z, opticalWorld.z) - 0.08
        && dot(hit-world, -view) >= 0.0 && dot(hit-opticalWorld, -view) >= 0.0;
}
WaterRefractionSample waterRefractedScene(float2 originalPixel, float2 offset,
    float3 world, float3 opticalWorld, float3 view, float baseLevel, float3 originalBottom)
{
    WaterRefractionSample result;
    // SV_Position is a texel centre in production. Snap the fallback explicitly so it never
    // introduces an unvalidated fractional colour footprint, including in diagnostic callers.
    result.pixel = waterScenePixel(floor(originalPixel) + 0.5);
    result.bottom = originalBottom;
    result.accepted = 0.0;
    result.colour = float3(0, 0, 0);
    // An unavailable scene colour binds a 1x1 white placeholder, while SceneParameters.yz
    // still describe the render target. Do not Load it at target-sized pixel coordinates.
    // The caller uses its scattering fallback when SceneParameters.x is zero.
    [branch] if (!(SceneParameters.x > 0.5)) return result;
    [branch] if (SceneParameters.w > 0.5) {
        float2 candidate = waterScenePixel(originalPixel + offset);
        float2 lower = floor(candidate - 0.5) + 0.5;
        float2 f = frac(candidate - 0.5);
        float4 weights = float4((1-f.x)*(1-f.y), f.x*(1-f.y), (1-f.x)*f.y, f.x*f.y);
        int nearest = (f.x >= 0.5 ? 1 : 0) + (f.y >= 0.5 ? 2 : 0);
        float2 nearestTexel = waterScenePixel(lower + float2(nearest & 1, (nearest >> 1) & 1));
        float3 nearestHit;
        // Preserve a valid nearest scene hit for transport. A rejected colour neighbour must
        // not switch the entire optical ray back to the original pixel: at grazing angles that
        // discontinuously changes absorption and also contaminates neighbouring derivatives.
        bool nearestValid = waterRefractionHit(nearestTexel, world, opticalWorld, view, nearestHit);
        [branch] if (nearestValid) {
            // A mask rather than validWeights[nearest]: FXC cannot write a vector at a runtime index,
            // and DXC's HLSL 2021 takes no vector ternary.
            float4 validWeights = weights * float4(int4(0, 1, 2, 3) == nearest);
            // Hardware filtering may round normalized coordinates just across a texel or
            // subviewport edge. Use it only when every tap has positive weight and
            // the whole footprint is inside the view; otherwise load validated taps.
            bool completeFootprint = all(weights > 0.0)
                && all(lower > max(float2(0.5, 0.5), Viewport.xy))
                && all(lower + 1.0 < min(1.0 / SceneParameters.yz - 0.5,
                    Viewport.xy + Viewport.zw - 1.0));
            [unroll] for (int i = 0; i < 4; ++i) {
                [branch] if (i != nearest && weights[i] > 0.0) {
                    float2 texel = waterScenePixel(lower + float2(i & 1, (i >> 1) & 1));
                    float3 neighbourHit;
                    bool valid = all(texel == nearestTexel)
                        || waterRefractionHit(texel, world, opticalWorld, view, neighbourHit);
                    validWeights[i] = valid ? weights[i] : 0.0;
                    completeFootprint = completeFootprint && valid;
                }
            }
            result.pixel = candidate;
            result.bottom = nearestHit;
            result.accepted = 1.0;
            [branch] if (completeFootprint) {
                result.colour = Texture5.SampleLevel(Sampler5, candidate * SceneParameters.yz, 0).rgb;
            } else {
                // Depth-aware bilinear reconstruction: every contributing texel has passed
                // the same actual-depth, submerged-height and forward-plane checks. The valid
                // nearest texel guarantees at least one quarter of the original weight.
                float3 colour = float3(0, 0, 0);
                [unroll] for (int i = 0; i < 4; ++i) {
                    [branch] if (validWeights[i] > 0.0) {
                        float2 texel = waterScenePixel(lower + float2(i & 1, (i >> 1) & 1));
                        colour += Texture5.Load(int3(int2(floor(texel)), 0)).rgb * validWeights[i];
                    }
                }
                result.colour = colour / dot(validWeights, float4(1, 1, 1, 1));
            }
            return result;
        }
    }
    // An invalid nearest hit returns the original colour/actual bottom. An unavailable depth
    // snapshot keeps that original colour and the caller's terrain fallback without refraction.
    [branch] if (all(frac(result.pixel - 0.5) == 0.0))
        result.colour = Texture5.Load(int3(int2(floor(result.pixel)), 0)).rgb;
    else
        result.colour = Texture5.SampleLevel(Sampler5, result.pixel * SceneParameters.yz, 0).rgb;
    return result;
}
)HLSL";
	WaterScreenReflection::AppendShaderSource(hlsl, waterRayFilter);
	if(!cleanMain) hlsl += WaterSurfaceModel::ShaderSource();
	if (waveHeading && !river && !cleanMain) {
		hlsl += "float fftLocalShoreRippleHeight(float2 pxy,float seconds) {float value=0;\n";
#define LOCAL_WATER_RIPPLE_HEIGHT(kx,ky,amplitude,omega,phase) \
        "if(" #kx "*" #kx "+" #ky "*" #ky ">=1.0){float p=dot(pxy,float2(" #kx "," #ky "))-seconds*" #omega "+" #phase ";" \
        "float s=sin(p),c=cos(p);value+=" #amplitude "*(s+0.26*s*c);}\n"
		hlsl += WATER_SURFACE_MODES(LOCAL_WATER_RIPPLE_HEIGHT);
#undef LOCAL_WATER_RIPPLE_HEIGHT
		hlsl += "return value;}\n";
	}
	if(!cleanMain) hlsl += WaterSurfaceModel::OceanShaderSource();
	hlsl += WaterOpticalModel::GetHlslSource();
	hlsl += ModernWaterMaterial::OpticalSource();
	hlsl += ModernWaterMaterial::BubbleSource();
	hlsl += WaterHullModel::GetHlslSource();
	const bool turnFlow=physicalRotor && waveHeading && !river;
	hlsl += WaterFftSampling::PixelSource(bowLift, WaterBowShoulder::Enabled(), true,
		WaterFftSpectrum::ForResolution(quality.activeFftResolution), waveHeading && !river, waterOpenSea && !river,
		cleanMain, inactiveWaterLevel && waveHeading && !river && !cleanMain, turnFlow);
	if (river) hlsl += WaterRiverFft::FlowSource();
	if (riverFft) hlsl += WaterRiverFft::PixelSource()+WaterRiverWake::PixelSource();
	if (river) hlsl += R"HLSL(
// Two crossing wave fronts bend in the moving bank coordinates. The
// bed stays fixed and a narrower part of each focus catches the sky.
float riverCausticFocus(float2 p,float seconds,float footprint,out float glint)
{
    float2 q=p*float2(0.72,1.0);
    float2 swell=sin(q.yx*1.76+sin(q*2.13)+seconds*float2(-0.72,0.48));
    q+=0.31*swell+0.084*sin(q.yx*5.87+q*3.13+seconds*float2(-0.98,0.71));
    float2 phase=float2(q.y+0.16*q.x,0.57*q.y-0.83*q.x);
    phase+=0.12*sin(q.yx*3.4+seconds*float2(0.63,-0.35));
    float2 gap=abs(frac(phase+0.5)-0.5);

    // Unequal strengths break long regular lines into short arcs. Broaden
    // unresolved glints and reduce their peaks to limit shimmer at RTS zoom.
    float focusNoise=oceanNoise(q*0.91);
    float2 weight=smoothstep(0.20,0.82,float2(focusNoise,1.0-focusNoise)+0.17*swell);
    weight.y*=0.67;
    const float glintWidth=0.027;
    float width=glintWidth+min(footprint,0.16)*0.78;
    float2 core=1.0-smoothstep(0.0,width,gap);
    glint=dot(core,weight*weight)*(glintWidth/width);
    // Subtract the mean of each smooth band over a wave period so the
    // light is redistributed without brightening the entire bed.
    const float bandWidth=0.113;
    float2 band=1.0-smoothstep(0.0,bandWidth,gap);
    return 1.0+dot(band-bandWidth,weight)*0.81;
}
)HLSL";
	hlsl += WaterWaveCageShader::Source(false, optimizeMaterial);
	const bool projectedFft=waveHeading && !river;
	if (projectedFft) hlsl += WaterFftSampling::TroughSource();
	char oceanBound[96];
	snprintf(oceanBound, sizeof(oceanBound), "static const float oceanDisplacementBound = %.9g;\n",
		(double)WaterSurfaceModel::OceanMaxDisplacement);
	hlsl += oceanBound;
	hlsl += R"HLSL(
float waterTerrainClarity(float2 p,float baseLevel,float terrain,float offshore)
{
    float terrainDepth=max(baseLevel-terrain,0.0);
    // Campaign seas can use a flat, shallow floor even beneath full-size ships. Only
    // raised submerged shelves qualify offshore; hulls and scene hits cannot clear it.
    [branch] if(MaterialOptics.x<=0.0 || TerrainParameters.w<0.5
        || terrainDepth>=WaterOpticalClarityMaximumDepth) return 0.0;
    float surroundingDepth=terrainDepth;
    [branch] if(offshore>0.0) {
        static const float2 directions[8]={float2(1,0),float2(0.70710678,0.70710678),
            float2(0,1),float2(-0.70710678,0.70710678),float2(-1,0),
            float2(-0.70710678,-0.70710678),float2(0,-1),float2(0.70710678,-0.70710678)};
        [unroll] for(int i=0;i<8;++i) {
            float nearHeight=terrainHeight(p+directions[i]*80.0);
            // A dry bank interrupts the neighborhood; do not borrow lower terrain
            // from the far side of it. Fade across its edge to avoid a hard clarity
            // boundary. Both scales stay fixed in map coordinates.
            if(nearHeight<baseLevel) {
                surroundingDepth=max(surroundingDepth,baseLevel-nearHeight);
                float outerDepth=max(baseLevel-terrainHeight(p+directions[i]*160.0),terrainDepth);
                float wetSupport=smoothstep(0.0,0.75,baseLevel-nearHeight);
                surroundingDepth=max(surroundingDepth,lerp(terrainDepth,outerDepth,wetSupport));
            }
        }
    }
    return MaterialOptics.x*WaterOpticalClarityEligibility(terrainDepth,surroundingDepth,offshore);
}
)HLSL";
	{
		// A/B experiment only: ZH_WATER_DEPTH_FIX=blur averages the terrain height the wave
		// attenuation reads over a 13-tap disc ~30 world units across; =range reaches full offshore
		// waves over three times the displacement bound, on a smooth curve.
		const char *depthFix = getenv("ZH_WATER_DEPTH_FIX");
		const bool depthRange = depthFix && strcmp(depthFix, "range") == 0;
		const bool depthBlur = depthFix && strcmp(depthFix, "blur") == 0;
		hlsl += "float terrainWaveAttenuation(float depth, float offshore)\n{\n"
			"    float shore = saturate(depth/9.0);\n"
			"    shore = shore*shore*(3.0-2.0*shore);\n";
		hlsl += depthRange
			? "    float open = saturate((depth-0.15)/(oceanDisplacementBound*3.0));\n    open = open*open*(3.0-2.0*open);\n"
			: "    float open = saturate((depth-0.15)/oceanDisplacementBound);\n";
        // A/B experiment only: retain the exact original default attenuation source.
        if (!depthRange) {
            const std::string temporary="    float open = saturate((depth-0.15)/oceanDisplacementBound);\n";
            hlsl.erase(hlsl.size()-temporary.size());
            hlsl += "    return lerp(shore, saturate((depth-0.15)/oceanDisplacementBound), offshore);\n}\n";
        } else hlsl += "    return lerp(shore, open, offshore);\n}\n";
		hlsl += depthBlur
			? "float waveTerrainHeight(float2 p)\n{\n"
			  "    float sum = terrainHeight(p);\n"
			  "    [unroll] for (int i = 0; i < 6; ++i) {\n"
			  "        float a = i*1.04719755;\n"
			  "        sum += terrainHeight(p + 7.5*float2(cos(a), sin(a)));\n"
			  "        sum += terrainHeight(p + 15.0*float2(cos(a+0.52359878), sin(a+0.52359878)));\n"
			  "    }\n"
			  "    return sum/13.0;\n}\n"
			: "float waveTerrainHeight(float2 p) { return terrainHeight(p); }\n";

	}
	if(visualContact) hlsl += WaterHullVisual::Source(optimizeMaterial);
	hlsl += WaterHullModel::GetEffectsHlslSource(true,visualContact);
	if(visualContact) {
		hlsl += R"HLSL(
// Fresh visible contact uses the posed triangle slice at the raster surface, including
// horizontal chop and geometric interpolation. It does not alter pressure or old wakes.
// Shared contact material for normal shading and source-attribution diagnostics.
// Query admission and hull accumulation remain with each caller.
float3 oceanMeshContactFoam(WaterVisualResult contact,float2 local,float4 motion,float2 axis,
    float speed,float moving,float collision,float time,float incomingHeight,float footprint,float waveImpact)
{
    float2 velocity=float2(dot(motion.xy,axis),dot(motion.xy,float2(-axis.y,axis.x)));
    float blend=smoothstep(-0.25,0.25,velocity.x/max(speed,0.001));
    float2 bow=lerp(contact.negative,contact.positive,blend);
    float width=max((contact.maxY-contact.minY)*0.5,1.0);
    float aa=clamp(footprint*0.6,0.25,1.5);
    float wash=oceanNoise(local*float2(0.065,0.32)+float2(-time*0.12,motion.z*9.0));
    float flecks=oceanNoise(local*0.48+float2(time*0.08,-time*0.13));
    float sideWidth=1.0+moving*min(2.0,sqrt(width)*0.35)+collision*1.3;
    float rim=1.0-smoothstep(sideWidth,sideWidth+aa,contact.distance);
    float streak=smoothstep(0.43,0.68,wash)*(0.2+0.8*smoothstep(0.25,0.65,flecks));
    float sideFoam=max(rim*streak*moving*0.25,
        waterHullWash(contact.distance,footprint,incomingHeight,waveImpact,width,collision,moving,streak));
    float outer=1.0-smoothstep(sideWidth,sideWidth+3.5,contact.distance);
    float bowFoam=waterHullBowWash(local-bow,velocity,speed,moving,width,contact.distance,aa,collision,wash,flecks);
    return float3(sideFoam,bowFoam*0.82,outer*(collision*0.18+moving*0.25)+bowFoam*0.4);
}
float2 oceanMeshHullEffects(float3 world,float level,float time,float offshore,
    float incomingHeight,float footprint,float waveImpact)
{
    float foam=0.0,turbulence=0.0;
    if(offshore<=0.001 || abs(world.z-level)>fftVerticalBound) return float2(0,0);
    float collision=waterHullContactResponse(incomingHeight,waveImpact);
    for(int h=0;h<clamp((int)HullParameters.x,0,8);++h) {
        float4 meta=VisualHullMeta[h];
        if(meta.w<0.5 || meta.y<1.0) continue;
        int index=h*10;
        float4 position=WaterContactRegister(index),axis=WaterContactRegister(index+1);
        if(position.w<3.0 || abs(level-position.z)>0.1) continue;
        float2 delta=world.xy-position.xy;
        if(dot(delta,delta)>(meta.z+12.0)*(meta.z+12.0)) continue;
        float4 motion=WaterContactRegister(index+2);
        float speed=length(motion.xy),moving=smoothstep(0.3,18.0,speed);
        // Both fresh-contact contributions are exactly zero; keep the checked geometry query for every active hull.
        if(moving==0.0 && collision==0.0) continue;
        float2 local=float2(dot(delta,axis.xy),dot(delta,float2(-axis.y,axis.x)));
)HLSL";
		if(optimizeMaterial)
			hlsl += "        [branch] if(!WaterVisualMayContact(h,local)) continue;\n";
		hlsl += R"HLSL(        WaterVisualResult contact=WaterVisualQuery(h,float3(local,world.z-level));
        if(contact.hasSegment<0.5 || contact.distance>12.0) continue;
        float3 effects=oceanMeshContactFoam(contact,local,motion,axis.xy,
            speed,moving,collision,time,incomingHeight,footprint,waveImpact);
        foam=max(foam,max(effects.x,effects.y));
        turbulence=max(turbulence,effects.z);
    }
    return saturate(float2(foam,turbulence))*offshore;
}
)HLSL";
	}
	if(visualDiagnostic) hlsl += R"HLSL(
// Diagnostic only: geometry is queried before optical eligibility. Normal effects are unchanged.
// A nonzero red tag proves a valid source-band slice. All channels use one nearest hull.
float4 oceanMeshHullDiagnostic(float3 world,float level,float time,float offshore,
    float incomingHeight,float footprint,float waveImpact,int sourceMode)
{
    float nearestDistance=1.0e6;
    float4 result=float4(0,0,0,1);
    if(abs(world.z-level)>fftVerticalBound) return result;
    for(int h=0;h<clamp((int)HullParameters.x,0,8);++h) {
        float4 meta=VisualHullMeta[h];
        if(meta.w<0.5 || meta.y<1.0) continue;
        int index=h*10;
        float4 position=WaterContactRegister(index),axis=WaterContactRegister(index+1);
        if(position.w<3.0 || abs(level-position.z)>0.1) continue;
        float2 delta=world.xy-position.xy;
        if(dot(delta,delta)>(meta.z+12.0)*(meta.z+12.0)) continue;
        float2 local=float2(dot(delta,axis.xy),dot(delta,float2(-axis.y,axis.x)));
        WaterVisualResult contact=WaterVisualQuery(h,float3(local,world.z-level));
        if(contact.hasSegment<0.5 || contact.distance>12.0) continue;
        // Strict distance tie keeps the lower hull slot; all channels describe this same query.
        if(contact.distance>=nearestDistance) continue;
        float4 motion=WaterContactRegister(index+2);
        float speed=length(motion.xy),moving=smoothstep(0.3,18.0,speed);
        float collision=waterHullContactResponse(incomingHeight,waveImpact);
        float3 effects=oceanMeshContactFoam(contact,local,motion,axis.xy,
            speed,moving,collision,time,incomingHeight,footprint,waveImpact);
        nearestDistance=contact.distance;
        float taggedDistance=0.25+0.75*(1.0-saturate(contact.distance/12.0));
        float rawSide=saturate(effects.x),rawBow=saturate(effects.y);
        result=sourceMode==0 ? float4(taggedDistance,offshore,max(rawSide,rawBow),1.0)
            : float4(taggedDistance,rawSide,rawBow,1.0);
    }
    return result;
}
)HLSL";
	hlsl += WaterFoamShading::HistorySamplingSource();
	hlsl += WaterFoamShading::Source(physicalRotor);
    if(physicalRotor) hlsl += WaterFoamShading::AircraftSamplingSource();
	hlsl += WaterFoamShading::MaterialSource();
	hlsl += WaterFoamEnvironment::HlslSource();
	if(!cleanMain) hlsl += WaterShoreFoam::Source();
    else hlsl += "static const float ShoreMaximumRate=1;\nbool waterShoreSceneDepth(float available,float depth) {return available>.5 && isfinite(depth) && depth>=0 && depth<.999999;}\n";
	const char *coastalCrestOption=getenv("ZH_WATER_COAST_CREST");
	const bool coastalCrest=!cleanMain && coastalCrestOption && strcmp(coastalCrestOption,"1")==0;
	if(coastalCrest) hlsl+=WaterCoastalCrest::Source();
	hlsl += WaterShoreFoam::HistorySource();
	if(coastalSurf) hlsl+=WaterCoastalPresentation::Source();
	// Comparison switch is resolved at shader generation, never per pixel/frame.
	const char *shoreOption=getenv("ZH_WATER_SHORE_FOAM");
	hlsl += (!shoreOption || strcmp(shoreOption,"0")!=0)
		? "static const bool shoreFoamEnabled=true;\n" : "static const bool shoreFoamEnabled=false;\n";
    if(physicalRotor) hlsl+=WaterAircraftRipple::PhysicalSource();
    if(aircraftRipples) {
        static_assert(WaterAircraftRipple::HeaderRegisters == 2 && WaterAircraftRipple::EventRegisters == 3,
            "aircraft shader reads two header rows and three rows per event");
        hlsl += "static const int aircraftRippleMaxEvents=" + std::to_string(WaterAircraftRipple::MaxEvents) + ";\n";
        hlsl += "static const int aircraftRippleEventRegisters=" + std::to_string(WaterAircraftRipple::EventRegisters) + ";\n";
        hlsl+=WaterAircraftRipple::ShadingSource();
        hlsl+=WaterInteractions::ShadingSource();
    }
	hlsl += R"HLSL(
float4 main(Input input) : SV_Target
{
    input.Position.xy *= waterPixelScale();
)HLSL";
    if(aircraftRipples && !river) hlsl+=R"HLSL(
    [branch] if(OpticalParameters.w==-4.0) {
        float4 sheet=damSheet(input.TexCoord0,input.TexCoord1.x,OpticalParameters.x,OpticalParameters.y,SunColour.rgb);
        sheet.rgb*=Texture3.Sample(Sampler3,input.TexCoord3).rgb;
        return sheet;
    }
)HLSL";
    hlsl+=R"HLSL(    float2 screenUV = (input.Position.xy - Viewport.xy) / max(Viewport.zw, float2(1.0, 1.0));
    float4 worldH = mul(float4(screenUV * float2(2.0, -2.0) + float2(-1.0, 1.0), input.Position.z, 1.0), WorldFromClip);
    float3 world = worldH.xyz / worldH.w;
    float2 dx = ddx(world.xy), dy = ddy(world.xy);
    float time = WaterParameters.x;
    float fftWeight=FftParameters.x*saturate(input.Specular.x);
    // Horizontal chop changes world.xy. Spectral samples must remain on the original surface
    // parameters, as the vertex stage used them, rather than swimming along the displaced mesh.
    float2 wavePosition=FftParameters.x>0.5?input.TexCoord2:world.xy;
    float2 parameterDx=ddx(wavePosition),parameterDy=ddy(wavePosition);
)HLSL";
    if(turnFlow) hlsl+=R"HLSL(
    FftTurn turn=(FftTurn)0;
    // Uniform per draw. Projected turn patches moved opacity into the
    // unused fourth sun component, leaving fog and shroud inputs intact.
    [branch] if(SunColour.w>=2.0) {
        turn.drift=fftTurnDrift(input.Diffuse.ba);
        input.Diffuse.a=SunColour.w-2.0;
        float2 gx=fftParameterGradient(turn.drift.x,parameterDx,parameterDy);
        float2 gy=fftParameterGradient(turn.drift.y,parameterDx,parameterDy);
        turn.dx=float2(gx.x,gy.x);
        turn.dy=float2(gx.y,gy.y);
    }
)HLSL";
    if(physicalRotor) hlsl+=R"HLSL(    // Versioned projected vertices carry the final physical solver height.
    // Differentiate its interpolation before any event-dependent branches.
    bool physicalRotorSurface=waterRotorPhysicalSurface();
    float physicalRotorHeight=0.0;
    float2 physicalRotorSlope=0;
    // This draw-uniform branch leaves ordinary/old projected water free of
    // physical-field derivatives, including the idle scissor permutation.
    [branch] if(physicalRotorSurface) {
        physicalRotorHeight=waterAircraftMeshSurface() ? (input.Diffuse.b*255.0-128.0)/63.0 : input.TexCoord0.y;
        physicalRotorSlope=fftParameterGradient(physicalRotorHeight,parameterDx,parameterDy);
    }
)HLSL";
    hlsl+=R"HLSL(    // Projected flat patches reuse UV0 for a render-only boundary/LOD height correction.
    // Their original material mapping is world.xy/150. Legacy grids and rivers keep their UVs.
    float meshCorrection=OpticalParameters.w>0.5?input.TexCoord0.x:0.0;
    float2 materialUV=OpticalParameters.w>0.5?world.xy/150.0:input.TexCoord0;
)HLSL";
    if(aircraftRipples && !river) hlsl+="    if(OpticalParameters.w< -1.5) materialUV=world.xy/150.0;\n";
    hlsl+=R"HLSL(    float4 base = Texture0.Sample(Sampler0, materialUV);
    float baseLevel = input.TexCoord1.y;
    float3 bottom = bottomPosition(input.Position.xy, world, baseLevel);
    float3 shoreSceneBottom=bottom; // un-refracted scene hit used by the guarded terrain-match heuristic
    float depth = max(world.z - bottom.z, 0.0);
    float3 view = normalize(CameraPosition.xyz - world + float3(0, 0, 0.00001));
    float2 contextUV = (world.xy + TerrainParameters.xx + 5.0) / max(TerrainParameters.y, 1.0);
    float4 opticalContext=Texture4.SampleLevel(Sampler4,contextUV,0);
    float materialWindGain=modernWaterWindGain(MaterialSurface.w);
)HLSL";
    hlsl+=riverMaterial ? "    float offshore = 0.0;\n"
        : "    float offshore = opticalContext.r * OpticalParameters.z * (1.0 - WaterParameters.y);\n";
    hlsl+=R"HLSL(#if WATER_ONE_MEDIUM
    // One wave model for all ocean-connected water; strength comes from the one depth field below.
    float waveModel = step(0.5, opticalContext.b) * OpticalParameters.z * (1.0 - WaterParameters.y);
#else
    float waveModel = offshore;
#endif
    // A/B experiment only: the cached D and its exact bilinear world gradient.
    float mediumDepth=40.0,mediumBreakFoam=0.0;
    float3 mediumBandGains=1.0;
#if WATER_ONE_MEDIUM
    float4 mediumDepthField=fftMediumDepthField(wavePosition);
    mediumDepth=mediumDepthField.x;
    mediumBandGains=float3(smoothstep(0.0,24.0,mediumDepth),smoothstep(0.0,12.0,mediumDepth),smoothstep(0.0,4.0,mediumDepth));
#endif
    // The mesh and this derivative share every mode, phase, dispersion and crest harmonic.
    // Interpolated attenuation includes shores/structures, and its product derivative is retained.
    // The product-rule weight derivative still needs the old analytic height at
    // FFT seams. Use exact endpoints only; tiny residual weights/gradients retain
    // the complete original evaluator. No screen derivative enters this branch.
    float2 fftWeightSlope=fftParameterGradient(fftWeight,parameterDx,parameterDy);
    bool analyticRemainder=!WATER_ANALYTIC_ELISION || FftParameters.x<=0.5
        || fftWeight!=1.0 || any(fftWeightSlope!=0.0);
    float2 shoreRippleSlope=0;
    float3 legacyWave=0;
    [branch] if(analyticRemainder)
        legacyWave=waterWave(wavePosition,time,shoreRippleSlope);
    float4 oceanSwell;
    float4 oceanSurface = waterOceanSurface(wavePosition,time,oceanSwell,analyticRemainder);
    float3 oceanWave = oceanSurface.xyz;
    legacyWave*=materialWindGain;
    oceanWave*=materialWindGain;
    oceanSwell.xyz*=materialWindGain;
    shoreRippleSlope*=materialWindGain;
    float3 wave = lerp(legacyWave, oceanWave, offshore);
#if WATER_ONE_MEDIUM
    wave = lerp(legacyWave, oceanWave, waveModel);
#endif
    FftSurface spectral=(FftSurface)0;
    )HLSL";
    if(bowLift) hlsl+=R"HLSL(float3 bowLiftField=0;float3 fftDampingField=float3(0,0,0);)HLSL";
    else hlsl+=R"HLSL(float3 fftDampingField=float3(0,0,0);)HLSL";
    hlsl+=R"HLSL(
    float fftHorizontalWeight=0.0;
    float2 fftHorizontalWeightSlope=0;
    if(FftParameters.x>0.5) {
        float freeDamping=saturate(input.Specular.y),fftOffshore=saturate(input.Specular.w);
        fftDampingField=vesselApplyHullDamping(wavePosition,baseLevel,
            float3(freeDamping,fftParameterGradient(freeDamping,parameterDx,parameterDy)),
            float3(fftOffshore,fftParameterGradient(fftOffshore,parameterDx,parameterDy)));
        fftHorizontalWeight=fftWeight*fftOffshore;
        fftHorizontalWeightSlope=fftWeightSlope*fftOffshore
            +fftParameterGradient(fftOffshore,parameterDx,parameterDy)*fftWeight;
        float3 horizontalScale=float3(fftHorizontalWeight*fftDampingField.x,
            fftHorizontalWeightSlope*fftDampingField.x+fftDampingField.yz*fftHorizontalWeight);
        )HLSL";
    if(bowLift) hlsl+=R"HLSL(spectral=fftSurface(wavePosition,baseLevel,max(length(parameterDx),length(parameterDy)),horizontalScale);
        bowLiftField=fftBowLift(spectral.bow,float3(freeDamping,fftParameterGradient(freeDamping,parameterDx,parameterDy)),fftDampingField);)HLSL";
    else hlsl+=R"HLSL(spectral=fftSurface(wavePosition,baseLevel,max(length(parameterDx),length(parameterDy)),horizontalScale);)HLSL";
    hlsl+=R"HLSL(
    }
    float footprint=max(length(dx),length(dy));
)HLSL";
	// Filter the finest pores in close-up FFT water. Keep the existing
	// material for river strips and the independent Direct3D 11 path.
	hlsl += projectedFft ? "    float foamFootprint=max(0.65,max(length(parameterDx),length(parameterDy)));\n"
		: "    float foamFootprint=max(length(parameterDx),length(parameterDy));\n";
	hlsl += R"HLSL(    float hullWave=lerp(wave.x,spectral.contactIncident.x,fftWeight);
    float waveImpact=lerp(length(wave.yz),length(spectral.contactIncident.yz),fftWeight);
    float3 hullEffects=oceanHullEffects(wavePosition,baseLevel,time,offshore,hullWave,foamFootprint,waveImpact);
    hullEffects.x=waterFoamContactPatches(wavePosition,hullEffects.x,foamFootprint,time);
)HLSL";
	if(visualContact) hlsl += R"HLSL(
    float2 meshHullEffects=oceanMeshHullEffects(world,baseLevel,time,offshore,hullWave,footprint,waveImpact);
    meshHullEffects.x=waterFoamContactPatches(wavePosition,meshHullEffects.x,foamFootprint,time);
    hullEffects.y=max(hullEffects.y,meshHullEffects.y);
)HLSL";
	if (riverMaterial) hlsl+="    float3 historyFoam=0;\n";
    else hlsl += R"HLSL(    float3 historyFoam=waterFoamHistory(wavePosition,baseLevel,time,foamFootprint);
    historyFoam*=smoothstep(0.0,1.5,depth)*(1.0-WaterParameters.y);
)HLSL";
    hlsl += R"HLSL(    float attenuation = saturate(input.TexCoord1.x);
    // Flat water carries obstacle-only attenuation in its otherwise unused diffuse red channel.
    // Reconstruct the terrain profile at fragment density, avoiding large triangular shading
    // facets from differentiating the coarse mesh's interpolated shore attenuation.
    float surfaceTerrainHeight=TerrainParameters.w>0.5?terrainHeight(world.xy):baseLevel-20.0;
)HLSL";
    if(aircraftRipples) {
        hlsl+=R"HLSL(
    float rotorBedDepth=baseLevel-surfaceTerrainHeight;
    float2 rotorBedGradient=fftParameterGradient(rotorBedDepth,dx,dy);
    float rotorBedDistance=max(rotorBedDepth,0.0)/max(length(rotorBedGradient),0.0001);
    bool mappedFlood=OpticalParameters.w==-2.0 || OpticalParameters.w==-3.0;
    float2 floodTangent=0;
    float2 floodSlope=0;
    [branch] if(mappedFlood) {
        floodTangent=fftParameterGradient(input.TexCoord0.x,dx,dy);
        floodSlope=(input.Diffuse.ra*255.0-128.0)/63.0;
        input.Diffuse.ra=float2(1.0,SunColour.w);
    }
    float floodFoam=mappedFlood ? saturate(-input.TexCoord1.x) : -1.0;
)HLSL";
        if(river) hlsl+=R"HLSL(
    // U crosses a river strip from one bank to the other. Its world gradient
    // gives distance in map units even where a bend changes the strip's width.
    float riverU=2.0*input.TexCoord0.x;
    float2 riverGradient=fftParameterGradient(riverU,dx,dy);
    float rotorShoreDistance=min(riverU,1.0-riverU)/max(length(riverGradient),0.0001);
    float rotorBankDistance=min(rotorShoreDistance,rotorBedDistance);
    float2 rotorBankGradient=rotorBedDistance<rotorShoreDistance ? rotorBedGradient
        : (riverU<0.5 ? riverGradient : -riverGradient);
)HLSL";
        else hlsl+=R"HLSL(
    float rotorShoreDistance=OpticalParameters.z>0.5 ? opticalContext.g*100.0 : 100.0;
    float rotorBankDistance=OpticalParameters.z>0.5 ? max(0.0,rotorShoreDistance-5.0) : rotorBedDistance;
    float2 rotorBankGradient=rotorBedGradient;
)HLSL";
        hlsl+=R"HLSL(
    // Reject the common empty packet and pixels outside its union before visiting events.
    float2 aircraftSlope=0;
    SurfaceReaction reaction=(SurfaceReaction)0;
    // Fade contamination across two terrain cells. Share the waterline
    // between the surface and the refracted bed, even on a steep bank.
    float fieldShoreFade=smoothstep(0.0,20.0,rotorBankDistance);
    float2 reflectedRotorSlope=0;
    AircraftCrests hoverCrests=(AircraftCrests)0;
    float hoverFftActivity=0.0;
    float hoverOuterGain=1.0;
    bool hoverFftPrepared=false;
    float bankGradientLength=0.0;
    float2 bankNormal=0;
    bool rotorBankPrepared=false;
)HLSL";
        if(aircraftInterference) hlsl+="    AircraftCrests passingCrests=(AircraftCrests)0;\n";
        hlsl+=R"HLSL(
    if(AircraftRippleHeader[0].x>0.0 && all(world.xy>=AircraftRippleHeader[1].xy)
        && all(world.xy<=AircraftRippleHeader[1].zw)) {
        // Some canals are only two units deep all the way across. Use bank distance
        // for the shore fade and depth only for the last thin film of water.
        float rotorWet=smoothstep(0.10,1.7,min(depth,rotorBedDepth))*smoothstep(0.5,12.0,rotorShoreDistance);
        // Use the bed depth so a submerged object cannot turn deep water muddy.
        float shallowSilt=1.0-smoothstep(4.0,12.0,rotorBedDepth);
        [loop] for(int ai=0;ai<(int)AircraftRippleHeader[0].x && ai<aircraftRippleMaxEvents;++ai) {
            int eventIndex=ai*aircraftRippleEventRegisters;
            float4 a=AircraftRippleEvents[eventIndex], b=AircraftRippleEvents[eventIndex+1];
            float4 c=AircraftRippleEvents[eventIndex+2];
            // The admitted rotor already deforms this projected surface, including
            // its bank returns. Keep jets, impacts and unadmitted sources separate.
            if(physicalRotorSurface && c.x==0.0 && c.w==1.0) continue;
            float2 delta=world.xy-a.xy;
            float radius=max(a.w,0.01);
            if(c.x==13.0) {
                damReaction(reaction,delta,radius,b,c,baseLevel,min(depth,rotorBedDepth),footprint,
                            input.TexCoord0,floodTangent,floodFoam,length(floodSlope));
                continue;
            }
            if(abs(baseLevel-a.z)>2.0) continue;
            if(c.x>2.5) {
                float waterDepth=min(depth,rotorBedDepth);
                float wet=smoothstep(0.04,0.95,waterDepth);
                if(c.x==10.0 || c.x==11.0) {
                    wreckReaction(reaction,delta,radius,b,c,wet,footprint);
                    continue;
                }
                // Pressure waves steepen in the shallows before dying out
                // on the bank. Colour has its own shoreline fade.
                if(c.x==3.0) wet*=1.0+0.38*(1.0-smoothstep(3.0,14.0,waterDepth));
                bool paired=c.x==3.0 && c.w>0.0;
                // Test each centre independently. The second wave may be the
                // only one in view, including on the other side of a river.
                [loop] for(int wave=0;wave<(paired ? 2 : 1);++wave) {
                    bool second=wave!=0;
                    float2 offset=second ? world.xy-b.xy : delta;
                    float reach=second ? b.z : radius;
                    if(any(abs(offset)>reach)) continue;
                    float age=paired && !second ? c.y : b.w;
                    float gain=paired ? (second ? c.w : c.z) : b.z;
                    float2 profile=paired ? pressureProfile(reach,age) : b.xy;
                    waterReaction(reaction,world.xy,offset,reach,profile,age,paired ? 1.0 : c.y,
                                  gain,c.x,wet,footprint,fieldShoreFade,shallowSilt);
                }
                continue;
            }
            if(abs(delta.x)>radius || abs(delta.y)>radius) continue;
            float3 travelling;
            float2 travelHeading=b.xy;
            float waveNumber;
            float pathWet=-1.0;
            if(c.x>0.5 && c.x<1.5) {
                // A jet's footprint trails along its heading and narrows across it.
                float along=dot(delta,b.xy)/radius;
                float across=dot(delta,float2(-b.y,b.x))/radius;
                if(along < -1.0 || along > 0.18 || abs(across)>0.32) continue;
                float tail=smoothstep(-1.0,-0.65,along)*(1.0-smoothstep(-0.1,0.18,along));
                float sides=1.0-smoothstep(0.18,0.32,abs(across));
                waveNumber=18.0/radius;
                travelling=aircraftTravellingWave(along*18.0-time*8.0,tail*sides);
            } else {
                float d=length(delta), q=d/radius;
                if(q>=1.0 || d<0.001) continue;
                travelHeading=delta/d;
                if(c.x>1.5) {
                    waveNumber=35.0/radius;
                    travelling=aircraftImpactWave(q,b.w);
                } else {
                    float coreRadius=c.z>0.0 ? max(c.y,0.01) : radius;
                    float coreQ=d/coreRadius;
                    float core=1.0-smoothstep(0.55,1.0,coreQ);
                    waveNumber=18.0/coreRadius;
                    travelling=aircraftTravellingWave(coreQ*18.0-time*7.0,core);
                    if(c.z>0.0) {
                        float hoverMix=saturate((radius-coreRadius)/(0.65*coreRadius));
                        float wet=rotorWet;
                        if(wet>0.0)
                            wet*=rotorWaterPath(world.xy,a.xy,d,baseLevel,a.z,rotorShoreDistance);
                        pathWet=wet;
                        travelling*=1.0-hoverMix;
                        travelling.x*=wet;
                        if(wet>0.0) {
                            // fftSurface already applies wind resistance. Reuse
                            // its cached incident slope once per live receiver,
                            // with the visible FFT blend and local damping.
                            [branch] if(!hoverFftPrepared) {
                                hoverFftActivity=rotorFftActivity(spectral.contactIncident.yz,fftWeight*fftDampingField.x);
                                hoverOuterGain=rotorOuterGain(hoverFftActivity);
                                hoverFftPrepared=true;
                            }
                            float2 radial=travelHeading;
                            float seed=6.283185*frac(dot(a.xy,float2(0.0161,0.0273)));
                            float inner=b.z*0.24*hoverMix;
                            float3 incident=wet*rotorHoverWave(delta,d,radial,dx,dy,time,seed,coreRadius,radius,inner,c.z,hoverOuterGain);
                            aircraftSlope+=radial*incident.x;
                            aircraftAddCrest(hoverCrests,incident.y,incident.z);
                            // Passing aircraft do not need shoreline samples. Prepare the
                            // bank once, only after a live hover wave reaches this pixel.
                            [branch] if(!rotorBankPrepared && rotorBankDistance<64.0) {
)HLSL";
        if(!river) hlsl+=R"HLSL(
                                if(OpticalParameters.z>0.5) {
                                    // Average across a terrain cell. Raw derivatives of the chamfer grid
                                    // snap to a new tangent when a crest passes a diagonal grid vertex.
                                    rotorBankGradient=float2(
                                        rotorShoreClearance(world.xy+float2(8,0))-rotorShoreClearance(world.xy-float2(8,0)),
                                        rotorShoreClearance(world.xy+float2(0,8))-rotorShoreClearance(world.xy-float2(0,8)))/16.0;
                                }
)HLSL";
        hlsl+=R"HLSL(
                                bankGradientLength=length(rotorBankGradient);
                                bankNormal=rotorBankGradient/max(bankGradientLength,0.0001);
                                rotorBankPrepared=true;
                            }
                            if(rotorBankDistance<64.0 && bankGradientLength>0.0001) {
                                float2 mirrorDelta,returnHeading;
                                float returnDistance;
                                float gain=rotorBankReturn(world.xy,a.xy,bankNormal,rotorBankDistance,
                                    baseLevel,a.z,radius,mirrorDelta,returnHeading,returnDistance);
                                if(gain>0.0) {
                                    float3 echo=wet*gain*rotorHoverWave(mirrorDelta,returnDistance,returnHeading,
                                        dx,dy,time,seed,coreRadius,radius,inner,c.z,hoverOuterGain);
                                    reflectedRotorSlope+=returnHeading*echo.x;
                                    aircraftAddCrest(hoverCrests,echo.y,echo.z);
                                }
                            }
                        }
                    }
                }
            }
            aircraftSlope+=travelHeading*travelling.x*b.z*0.24;
)HLSL";
        if(aircraftInterference) hlsl+=R"HLSL(
            // Only the interference view needs a separate crest reference for passing aircraft.
            if(travelling.z>0.0 && (AircraftRippleHeader[0].x>1.0 || c.z>0.0) && rotorWet>0.0) {
                if(pathWet<0.0)
                    pathWet=rotorWet*rotorWaterPath(world.xy,a.xy,length(delta),baseLevel,a.z,rotorShoreDistance);
                float phasePerPixel=waveNumber*max(abs(dot(dx,travelHeading)),abs(dot(dy,travelHeading)));
                float scale=(0.24/aircraftHoverSlopePerHeight)*b.z*pathWet*(1.0-smoothstep(1.5,3.14,phasePerPixel));
                aircraftAddCrest(passingCrests,scale*travelling.y,scale*travelling.z);
            }
)HLSL";
        hlsl+=R"HLSL(
        }
    }
    aircraftSlope+=reflectedRotorSlope;
    aircraftSlope+=clamp(reaction.slope,-0.75,0.75);
    float hoverCrest=rotorCrestCoverage(hoverCrests.height,hoverCrests.envelope);
)HLSL";
    }
    hlsl+=R"HLSL(    float localTerrain = TerrainParameters.w > 0.5
        ? terrainWaveAttenuation(baseLevel-waveTerrainHeight(world.xy), offshore) : 1.0;
#if WATER_ONE_MEDIUM
    // A/B experiment only: the very same fine-band envelope used by CPU vertices.
    if (mediumDepthField.w>0.5) localTerrain=mediumBandGains.z;
#endif
    attenuation = lerp(attenuation, min(localTerrain, input.Diffuse.r), waveModel);
    attenuation = min(attenuation,lerp(1.0,hullEffects.z,offshore));
    float determinant = parameterDx.x * parameterDy.y - parameterDx.y * parameterDy.x;
    float invDet = abs(determinant) > 0.000001 ? 1.0 / determinant : 0.0;
    float ou = ddx(waveModel), ov = ddy(waveModel);
    float2 offshoreSlope = float2(ou*parameterDy.y-ov*parameterDx.y, ov*parameterDx.x-ou*parameterDy.x)*invDet;
    wave.yz += (oceanWave.x-legacyWave.x)*offshoreSlope;
    float du = ddx(attenuation), dv = ddy(attenuation);
    float2 attenuationSlope = float2(du*parameterDy.y - dv*parameterDx.y, dv*parameterDx.x - du*parameterDy.x) * invDet;
    float zu = ddx(baseLevel), zv = ddy(baseLevel);
    float2 baseSlope = float2(zu*parameterDy.y - zv*parameterDx.y, zv*parameterDx.x - zu*parameterDy.x) * invDet;
)HLSL";
    if(aircraftRipples) hlsl+=R"HLSL(
    if(mappedFlood) {
        // Blend small undulations back over the interpolated main wave.
        baseSlope=floodSlope+clamp(baseSlope-floodSlope,-0.13,0.13)*0.42;
    }
)HLSL";
    hlsl+=R"HLSL(    float cu=ddx(meshCorrection),cv=ddy(meshCorrection);
    float2 correctionSlope=float2(cu*parameterDy.y-cv*parameterDx.y,cv*parameterDx.x-cu*parameterDy.x)*invDet;
    float2 slope = baseSlope + wave.yz * attenuation + wave.x * attenuationSlope + correctionSlope;
)HLSL";
	if (riverFft) hlsl += R"HLSL(    float4 riverField=0,unitWake=0;
    [branch] if(MaterialOptics.w>0.5) {
        riverField=riverSurface(input.TexCoord0,attenuation,dx,dy);
        unitWake=riverUnitWake(world.xy,baseLevel,input.TexCoord0,dx,dy,footprint);
        unitWake*=smoothstep(0.0,0.8,baseLevel-surfaceTerrainHeight);
        slope=baseSlope+riverField.yz+unitWake.xy;
        wave.x=0;
        meshCorrection=riverField.x;
    }
)HLSL";
	if(coastalCrest) hlsl += R"COAST(    // All screen derivatives are evaluated before the eligibility branch. The
    // helper then differentiates every product and the same depth-limited crest as CPU.
    float2 coastSupportGradient=fftParameterGradient(opticalContext.a,parameterDx,parameterDy);
    float2 coastExposureGradient=fftParameterGradient(opticalContext.b,parameterDx,parameterDy);
    float2 coastObstacleGradient=fftParameterGradient(input.Diffuse.r,parameterDx,parameterDy);
    float2 coastDepthGradient=baseSlope-fftParameterGradient(surfaceTerrainHeight,parameterDx,parameterDy);
    if(OpticalParameters.z>0.5 && TerrainParameters.w>0.5 && WaterParameters.y<0.5
        && offshore==0.0 && opticalContext.a>0.0 && opticalContext.b>0.0) {
        float3 coastalCorrection=waterCoastalCrest(waterShoreWave(wavePosition,time).xyz,
            float3(baseLevel-surfaceTerrainHeight,coastDepthGradient),
            float3(opticalContext.a,coastSupportGradient),float3(opticalContext.b,coastExposureGradient),
            float3(input.Diffuse.r,coastObstacleGradient),float3(attenuation,attenuationSlope));
        slope+=coastalCorrection.yz;meshCorrection+=coastalCorrection.x;
    }
)COAST";
	hlsl += physicalRotor ? "    float3 normal = normalize(float3(-(slope+physicalRotorSlope), 1.0));\n"
        : "    float3 normal = normalize(float3(-slope, 1.0));\n";
    hlsl += R"HLSL(    float continuousHeight=baseLevel+wave.x*attenuation+meshCorrection;
)HLSL";
    hlsl += riverMaterial ? "    WaveCage cage=(WaveCage)0;\n" : "    WaveCage cage=waveCage(wavePosition,baseLevel);\n";
    hlsl += R"HLSL(    float cageAmount=cage.support*FftParameters.x;
    float2 cageAmountSlope=fftParameterGradient(cageAmount,parameterDx,parameterDy);
    float3 cageObstacle=float3(saturate(input.Diffuse.r),fftParameterGradient(input.Diffuse.r,parameterDx,parameterDy));
    if(cageAmount>0.0)
        cageObstacle=vesselApplyHullDamping(wavePosition,baseLevel,cageObstacle,float3(1,0,0));
)HLSL";
	static constexpr char physicalCage[] = R"HLSL(    WaveCageSurface cagePhysical=waveCageSurface(cage,wavePosition,baseLevel,spectral.displacement,
        spectral.derivativeX,spectral.derivativeY,cageObstacle,parameterDx,parameterDy);
)HLSL";
	static constexpr char shadingCage[] = R"HLSL(    WaveCageSurface cageShaded=waveCageSurface(cage,wavePosition,baseLevel,spectral.shadingDisplacement,
        spectral.shadingDerivativeX,spectral.shadingDerivativeY,cageObstacle,parameterDx,parameterDy);
)HLSL";
	if (!optimizeMaterial) {
		hlsl += physicalCage;
		hlsl += shadingCage;
	}
	auto appendIndented = [&hlsl](std::string_view block, unsigned spaces) {
		while (!block.empty()) {
			const size_t newline = block.find('\n');
			const size_t length = newline == std::string_view::npos ? block.size() : newline + 1;
			hlsl.append(spaces, ' ').append(block.data(), length);
			block.remove_prefix(length);
		}
	};
	hlsl += R"HLSL(    float fftCompression=1.0;
    float fftDamping=0.0;
    float3 resolvedNormal=normal;
    float unresolvedSlopeVariance=0.0;
    // Floor clearance also flattens authored shallow offshore floors in the campaign
    // shell. Restore only terrain-damped lighting slopes, using the same wave phases
    // and retaining wet-edge, obstacle, hull and cage shelter. Geometry stays unchanged.
    float shoreRippleLimit=min(smoothstep(0.0,0.75,depth),min(input.Diffuse.r,hullEffects.z));
)HLSL";
    if (riverMaterial) hlsl+="    float shoreRippleWeight=0.0;\n";
    else hlsl+=R"HLSL(    float shoreRippleWeight=OpticalParameters.z*TerrainParameters.w
        *(1.0-WaterParameters.y)*(1.0-cageAmount*fftWeight);
)HLSL";
    hlsl+=R"HLSL(#if WATER_ONE_MEDIUM
    // A/B experiment only: the old real-depth slope restoration would bypass D's band gains.
    if(mediumDepthField.w>0.5) shoreRippleWeight=0.0;
#endif
    if(FftParameters.x>0.5) {
        fftDamping=fftDampingField.x;
        float2 weightSlope=fftWeightSlope;
        float2 dampingSlope=fftDampingField.yz;
        float horizontalWeight=fftHorizontalWeight*fftDamping;
        float2 horizontalSlope=fftHorizontalWeightSlope*fftDamping+dampingSlope*fftHorizontalWeight;
        float oldHeight=continuousHeight-baseLevel;
        )HLSL";
    if(bowLift) hlsl+=R"HLSL(float newHeight=spectral.displacement.z*fftDamping+bowLiftField.x;)HLSL";
    else hlsl+=R"HLSL(float newHeight=spectral.displacement.z*fftDamping;)HLSL";
    hlsl+=R"HLSL(
        float2 newSlope=float2(spectral.derivativeX.z,spectral.derivativeY.z)*fftDamping
            )HLSL";
    if(bowLift) hlsl+=R"HLSL(+spectral.displacement.z*dampingSlope+bowLiftField.yz;)HLSL";
    else hlsl+=R"HLSL(+spectral.displacement.z*dampingSlope;)HLSL";
    hlsl+=R"HLSL(
        float2 heightSlope=baseSlope+lerp(slope-baseSlope,newSlope,fftWeight)
            +(newHeight-oldHeight)*weightSlope;
        float3 tangentX=float3(1.0+spectral.derivativeX.x*horizontalWeight+spectral.displacement.x*horizontalSlope.x,
            spectral.derivativeX.y*horizontalWeight+spectral.displacement.y*horizontalSlope.x,heightSlope.x);
        float3 tangentY=float3(spectral.derivativeY.x*horizontalWeight+spectral.displacement.x*horizontalSlope.y,
            1.0+spectral.derivativeY.y*horizontalWeight+spectral.displacement.y*horizontalSlope.y,heightSlope.y);
)HLSL";
	static constexpr char physicalTangents[] = R"HLSL(        float3 oldDelta=float3(spectral.displacement.xy*horizontalWeight,lerp(oldHeight,newHeight,fftWeight));
        float3 cageDelta=float3(cagePhysical.displacement.xy*fftWeight,lerp(oldHeight,cagePhysical.displacement.z,fftWeight));
        float3 cageX=float3(1,0,baseSlope.x)+cagePhysical.derivativeX*fftWeight
            +float3(cagePhysical.displacement.xy,cagePhysical.displacement.z-oldHeight)*weightSlope.x;
        float3 cageY=float3(0,1,baseSlope.y)+cagePhysical.derivativeY*fftWeight
            +float3(cagePhysical.displacement.xy,cagePhysical.displacement.z-oldHeight)*weightSlope.y;
        cageX.z+=(slope.x-baseSlope.x)*(1.0-fftWeight);
        cageY.z+=(slope.y-baseSlope.y)*(1.0-fftWeight);
        tangentX=lerp(tangentX,cageX,cageAmount)+(cageDelta-oldDelta)*cageAmountSlope.x;
        tangentY=lerp(tangentY,cageY,cageAmount)+(cageDelta-oldDelta)*cageAmountSlope.y;
)HLSL";
	if (!optimizeMaterial) {
		hlsl += physicalTangents;
		if(physicalRotor) hlsl += "        tangentX.z+=physicalRotorSlope.x;tangentY.z+=physicalRotorSlope.y;\n";
		hlsl += "        normal=normalize(cross(tangentX,tangentY));\n";
	}
	hlsl += R"HLSL(        // Filter the same displacement derivatives for reflected/direct light only. Keep
        // level-zero geometry, refraction, contact and optical path reconstruction intact.
        )HLSL";
    if(bowLift) hlsl+=R"HLSL(float shadedHeight=spectral.shadingDisplacement.z*fftDamping+bowLiftField.x;)HLSL";
    else hlsl+=R"HLSL(float shadedHeight=spectral.shadingDisplacement.z*fftDamping;)HLSL";
    hlsl+=R"HLSL(
        float2 shadedSlope=float2(spectral.shadingDerivativeX.z,spectral.shadingDerivativeY.z)*fftDamping
            )HLSL";
    if(bowLift) hlsl+=R"HLSL(+spectral.shadingDisplacement.z*dampingSlope+bowLiftField.yz;)HLSL";
    else hlsl+=R"HLSL(+spectral.shadingDisplacement.z*dampingSlope;)HLSL";
    hlsl+=R"HLSL(
        float2 shadedHeightSlope=baseSlope+lerp(slope-baseSlope,shadedSlope,fftWeight)
            +(shadedHeight-oldHeight)*weightSlope;
        float3 shadedX=float3(1.0+spectral.shadingDerivativeX.x*horizontalWeight+spectral.shadingDisplacement.x*horizontalSlope.x,
            spectral.shadingDerivativeX.y*horizontalWeight+spectral.shadingDisplacement.y*horizontalSlope.x,shadedHeightSlope.x);
        float3 shadedY=float3(spectral.shadingDerivativeY.x*horizontalWeight+spectral.shadingDisplacement.x*horizontalSlope.y,
            1.0+spectral.shadingDerivativeY.y*horizontalWeight+spectral.shadingDisplacement.y*horizontalSlope.y,shadedHeightSlope.y);
)HLSL";
	static constexpr char shadingTangents[] = R"HLSL(        float3 shadedOldDelta=float3(spectral.shadingDisplacement.xy*horizontalWeight,lerp(oldHeight,shadedHeight,fftWeight));
        float3 shadedCageDelta=float3(cageShaded.displacement.xy*fftWeight,lerp(oldHeight,cageShaded.displacement.z,fftWeight));
        float3 shadedCageX=float3(1,0,baseSlope.x)+cageShaded.derivativeX*fftWeight
            +float3(cageShaded.displacement.xy,cageShaded.displacement.z-oldHeight)*weightSlope.x;
        float3 shadedCageY=float3(0,1,baseSlope.y)+cageShaded.derivativeY*fftWeight
            +float3(cageShaded.displacement.xy,cageShaded.displacement.z-oldHeight)*weightSlope.y;
        shadedCageX.z+=(slope.x-baseSlope.x)*(1.0-fftWeight);
        shadedCageY.z+=(slope.y-baseSlope.y)*(1.0-fftWeight);
        shadedX=lerp(shadedX,shadedCageX,cageAmount)+(shadedCageDelta-shadedOldDelta)*cageAmountSlope.x;
        shadedY=lerp(shadedY,shadedCageY,cageAmount)+(shadedCageDelta-shadedOldDelta)*cageAmountSlope.y;
)HLSL";
	if (optimizeMaterial) {
		// FftParameters.x is uniform for this draw. Both surface evaluations need
		// neighbouring fragments for their floor slopes, even on the support edge.
		appendIndented(physicalCage, 4);
		appendIndented(shadingCage, 4);
		hlsl += R"HLSL(        float fittedHeight=newHeight;
        [branch] if(cageAmount!=0.0 || any(cageAmountSlope!=0.0))
        {
)HLSL";
		appendIndented(physicalTangents, 4);
		hlsl += "            fittedHeight=lerp(newHeight,cagePhysical.displacement.z,cageAmount);\n\n";
		appendIndented(shadingTangents, 4);
		hlsl += "        }\n";
        if(physicalRotor) hlsl += "        tangentX.z+=physicalRotorSlope.x;tangentY.z+=physicalRotorSlope.y;\n";
        hlsl += "        normal=normalize(cross(tangentX,tangentY));\n";
	} else {
		hlsl += shadingTangents;
	}
	hlsl += R"HLSL(        float restoredFftSlope=max(opticalContext.b,offshore)*shoreRippleWeight
            *max(0.0,shoreRippleLimit-max(localTerrain,fftDamping));
        // Add parameter-space height derivatives before crossing the tangents so
        // horizontal FFT chop still maps the lighting slopes into world coordinates.
        shadedX.z+=spectral.shadingDerivativeX.z*restoredFftSlope*fftWeight;
        shadedY.z+=spectral.shadingDerivativeY.z*restoredFftSlope*fftWeight;
)HLSL";
    if(physicalRotor) hlsl+="        shadedX.z+=physicalRotorSlope.x;shadedY.z+=physicalRotorSlope.y;\n";
    hlsl+=R"HLSL(        resolvedNormal=normalize(cross(shadedX,shadedY));
        unresolvedSlopeVariance=spectral.unresolvedSlopeVariance*fftWeight*fftWeight
            *(fftDamping+restoredFftSlope)*(fftDamping+restoredFftSlope);
)HLSL";
	hlsl += optimizeMaterial ? "        continuousHeight=baseLevel+lerp(oldHeight,fittedHeight,fftWeight);\n"
		: "        continuousHeight=baseLevel+lerp(oldHeight,lerp(newHeight,cagePhysical.displacement.z,cageAmount),fftWeight);\n";
	hlsl += R"HLSL(        fftCompression=lerp(1.0,spectral.incidentCompression,saturate(input.Specular.w));
    }
)HLSL";
    if(projectedFft) hlsl+=R"HLSL(    if(fftWeight>0.0 && TerrainParameters.w>0.5)
        continuousHeight=waterTroughHeight(continuousHeight,baseLevel,baseLevel-surfaceTerrainHeight);
)HLSL";
    if(physicalRotor) hlsl+="    continuousHeight+=physicalRotorHeight;\n";
    hlsl+=R"HLSL(    // Reconstruct the same continuous wave between mesh vertices for optical integration. The
    // rendered scene bottom stays exact; using coarse triangle heights here exposes their edges
    // through absorption on the campaign shell's deliberately shallow offshore terrain. Move on
    // the camera ray, with a bounded correction at grazing angles, retaining raster occlusion.
    float opticalShift = WaterOpticalRayShift(continuousHeight-world.z,
        view.z, offshore, oceanDisplacementBound, dot(world-bottom,view), length(CameraPosition.xyz-world));
    float3 opticalWorld = world + view*opticalShift;
    float opticalDepth = max(opticalWorld.z-bottom.z,0.0);
    // The non-FFT fallback's fine waves belong to its nearshore spectrum only.
    float2 shoreRipple=shoreRippleSlope*opticalContext.b*(1.0-offshore)*shoreRippleWeight
        *max(0.0,shoreRippleLimit-max(localTerrain,attenuation))*(1.0-fftWeight);
)HLSL";
    if (river) hlsl += R"HLSL(    float2 downstream=fftParameterGradient(input.TexCoord0.y,dx,dy);
    float4 ford=waterFord(world.xy,baseLevel,surfaceTerrainHeight,time,footprint,input.TexCoord0,downstream);
)HLSL";
    else hlsl += "    float4 ford=waterFord(world.xy,baseLevel,surfaceTerrainHeight,time,footprint);\n";
    hlsl += R"HLSL(    if(ford.w>0.0) {
        normal=normalize(normal+float3(-ford.xy,0));
        resolvedNormal=normalize(resolvedNormal+float3(-ford.xy,0));
    }
    // Material damping changes optical slopes, retaining geometry and the bubble animation.
    normal=modernWaterDampedNormal(normal,MaterialSurface.z);
    resolvedNormal=modernWaterDampedNormal(resolvedNormal,MaterialSurface.z);
    shoreRipple*=lerp(1.0,0.12,saturate(MaterialSurface.z));
    float3 waveLightingNormal = resolvedNormal;
)HLSL";
    if(aircraftRipples) hlsl+=R"HLSL(
    if(any(aircraftSlope!=0.0)) {
        float3 perturb=float3(-aircraftSlope,0);
        normal=normalize(normal+perturb*normal.z);
        resolvedNormal=normalize(resolvedNormal+perturb*resolvedNormal.z);
        waveLightingNormal=resolvedNormal;
    }
)HLSL";
    hlsl+=R"HLSL(    if(any(shoreRipple!=0.0))
        resolvedNormal = normalize(resolvedNormal + float3(-shoreRipple*resolvedNormal.z,0.0));
    float materialBubbleWeight=modernWaterBubbleWeight(MaterialParameters.y,MaterialParameters.z,depth);
)HLSL";
    if(aircraftRipples) hlsl+=R"HLSL(    float bubbleTime=time;

    if(reaction.boil>materialBubbleWeight) {
        materialBubbleWeight=saturate(reaction.boil);
        bubbleTime=2.7*reaction.clock;
    }

)HLSL";
    hlsl+=R"HLSL(    ModernWaterBubbles materialBubbles=(ModernWaterBubbles)0;
    if(materialBubbleWeight>0.0) {
)HLSL";
    hlsl+=aircraftRipples ? "        materialBubbles=modernWaterBubbles(wavePosition,bubbleTime,footprint);\n"
                          : "        materialBubbles=modernWaterBubbles(wavePosition,time,footprint);\n";
    hlsl+=R"HLSL(        float3 capNormal=float3(-materialBubbles.slope*materialBubbleWeight,0);
        normal=normalize(normal+capNormal);
        resolvedNormal=normalize(resolvedNormal+capNormal);
        waveLightingNormal=normalize(waveLightingNormal+capNormal);
    }
    float3 light = normalize(SunDirection.xyz + float3(0, 0, 0.00001));
    float nDotV = max(dot(resolvedNormal, view), 0.001);
    float nDotL = saturate(dot(resolvedNormal, light));
    float3 halfway = normalize(view + light + float3(0, 0, 0.00001));
    float nDotH = saturate(dot(resolvedNormal, halfway));
    float vDotH = saturate(dot(view, halfway));
    float fresnel = 0.025 + 0.975 * pow(1.0 - saturate(nDotV), 5.0);
    // Keep the bed readable at the shallow bank instead of covering it with bright sky bands.
    fresnel = 0.025 + (fresnel - 0.025) * lerp(lerp(0.35, 1.0, smoothstep(3.0, 18.0, depth)), 1.0, offshore);
    float variance = dot(ddx(resolvedNormal), ddx(resolvedNormal)) + dot(ddy(resolvedNormal), ddy(resolvedNormal));
    float roughness = clamp(sqrt(lerp(0.016, 0.036, offshore) + variance * 0.24), 0.126, 0.34);
    roughness=lerp(roughness,max(roughness,0.27),max(hullEffects.y,historyFoam.z)*0.5);
    // Isotropic missing slope variance broadens alpha-squared (roughness^4 in this GGX
    // convention). Removing unresolved normals must not turn the surface into a mirror.
    if(unresolvedSlopeVariance>0.0) roughness=pow(min(1.0,pow(roughness,4.0)+0.5*unresolvedSlopeVariance),0.25);
    roughness=modernWaterSurfaceRoughness(roughness,MaterialSurface.y);
    roughness=lerp(roughness,max(roughness,0.29),ford.w);
    float a2 = pow(roughness, 4.0);
    float denominator = nDotH * nDotH * (a2 - 1.0) + 1.0;
    float distribution = a2 / max(3.14159265 * denominator * denominator, 0.0000001);
    float k = roughness * roughness * 0.5;
    float masking = nDotV / (nDotV * (1.0 - k) + k);
    masking *= nDotL / max(nDotL * (1.0 - k) + k, 0.0001);
    float sunFresnel = 0.02 + 0.98 * pow(1.0 - vDotH, 5.0);
    float sunVisible = terrainSun(world, light) * light_reaching(input.Position);
    float3 highlight = waterLinear(SunColour.rgb) * 2.0 * (distribution * masking * sunFresnel * sunVisible / max(4.0 * nDotV, 0.001));
    highlight = highlight / (1.0 + highlight * 0.6);
    float daylight = saturate(max(max(SunColour.r, SunColour.g), SunColour.b));
    // Integrate the short crossing ripples into the environment lobe. Their shared spectrum
    // still supplies physical height, refraction normals and directional sun glints, while the
    // broad sky follows the resolved swell surface instead of tracing every fine ripple edge.
    float rippleResolution=0.88/(1.0+footprint*0.18);
    float3 environmentWave=lerp(oceanSwell.xyz,oceanWave,rippleResolution);
)HLSL";
    hlsl+=physicalRotor ? "    float2 swellSlope=baseSlope+environmentWave.yz*attenuation+environmentWave.x*attenuationSlope+correctionSlope+physicalRotorSlope;\n"
        : "    float2 swellSlope=baseSlope+environmentWave.yz*attenuation+environmentWave.x*attenuationSlope+correctionSlope;\n";
    if(aircraftRipples) hlsl+=R"HLSL(
    // The non-FFT offshore lobe reconstructs its own broad normal. Carry the local
    // disturbance into that branch too, before blending with the perturbed FFT normal.
    float3 environmentSwellNormal=modernWaterDampedNormal(normalize(float3(-swellSlope,1)),MaterialSurface.z);
    if(any(aircraftSlope!=0.0))
        environmentSwellNormal=normalize(environmentSwellNormal+float3(-aircraftSlope*environmentSwellNormal.z,0));
    float3 environmentNormal=normalize(lerp(normal,environmentSwellNormal,offshore));
)HLSL";
    else hlsl+="    float3 environmentNormal=normalize(lerp(normal,modernWaterDampedNormal(normalize(float3(-swellSlope,1)),MaterialSurface.z),offshore));\n";
    hlsl+=R"HLSL(    environmentNormal=normalize(lerp(environmentNormal,waveLightingNormal,fftWeight));
    if(any(shoreRipple!=0.0))
        environmentNormal=normalize(environmentNormal+float3(-shoreRipple*environmentNormal.z,0.0));
    // The remaining fine-slope energy is ~0.045 for this spectrum (including its packet
    // envelope); retaining a fraction of its amplitude leaves (1-fraction^2) as roughness.
    float environmentRoughness=sqrt(roughness*roughness+0.045*(1.0-rippleResolution*rippleResolution)*offshore*(1.0-fftWeight));
    float3 reflectedRay = reflect(-view, environmentNormal);
    float3 sky = lerp(float3(0.49, 0.62, 0.68), float3(0.23, 0.38, 0.48), saturate(reflectedRay.z)) * (0.06 + daylight * 0.94);
    float2 reflectionOffset = float2((ReflectionArea.x + 1.0) * 0.5, (1.0 - ReflectionArea.w) * 0.5);
    float2 reflectionScale = max((ReflectionArea.zw - ReflectionArea.xy) * 0.5, float2(0.001, 0.001));
    float2 reflectionUV = (screenUV - reflectionOffset) / reflectionScale;
    float2 distortion = pixelOffset(resolvedNormal.xy * 8.0, dx, dy) / max(Viewport.zw, float2(1, 1)) / reflectionScale;
    float2 blur = roughness * 0.008 / reflectionScale;
    float4 mirror=0.0, filteredMirror=0.0;
    float2 mirrorFilterSupport=abs(blur);
    bool pathTraced=WATER_SCENE_REFLECTIONS && MaterialParameters.w>1.5;
)HLSL";
    if (heldProjection) hlsl += R"HLSL(    if (pathTraced && MaterialParameters.w>2.5) {
        float4 surfacePosition=float4(world,1.0);
        float depthInCapture=dot(surfacePosition,HeldPathProjection[2]);
        reflectionUV=depthInCapture>0.0001
            ? float2(dot(surfacePosition,HeldPathProjection[0]),dot(surfacePosition,HeldPathProjection[1]))/depthInCapture
            : float2(-2.0,-2.0);
    }
)HLSL";
    hlsl += R"HLSL(    bool filteredPlanar=WATER_SCENE_REFLECTIONS && MaterialParameters.w>0.5 && !pathTraced && WaterParameters.z>0.5;
#if WATER_SCENE_REFLECTIONS
    [branch] if (filteredPlanar) {
        uint mirrorWidth,mirrorHeight;
        Texture1.GetDimensions(mirrorWidth,mirrorHeight);
        int2 mirrorSize=max(int2(mirrorWidth,mirrorHeight),int2(1,1));
        filteredMirror=waterMirrorFiltered(reflectionUV+distortion,mirrorSize)*0.5;
        filteredMirror+=waterMirrorFiltered(reflectionUV+distortion+blur,mirrorSize)*0.25;
        filteredMirror+=waterMirrorFiltered(reflectionUV+distortion-blur,mirrorSize)*0.25;
        mirrorFilterSupport+=1.0/float2(mirrorSize);
    } else if (WaterParameters.z>0.5) {
        // Keep the original reconstruction in Legacy.
        mirror=Texture1.Sample(Sampler1,saturate(reflectionUV+distortion))*0.5;
        mirror+=Texture1.Sample(Sampler1,saturate(reflectionUV+distortion+blur))*0.25;
        mirror+=Texture1.Sample(Sampler1,saturate(reflectionUV+distortion-blur))*0.25;
    }
#endif
    float2 border = min(reflectionUV, 1.0 - reflectionUV);
    // Legacy terrain passes preserve destination alpha for shore blending, including in the
    // mirror. Its transparent-black clear gives RGB coverage even when geometry cannot write A.
    // The path capture has explicit geometry coverage; a miss uses the material sky.
    // Its black surfaces remain surfaces; RGB is never used to infer their coverage.
    float mirrorCoverage = pathTraced ? mirror.a : filteredPlanar ? 1.0 : saturate(max(max(mirror.r, mirror.g), mirror.b) * 64.0);
    if (filteredPlanar || pathTraced)
        border=min(reflectionUV+distortion,1.0-reflectionUV-distortion)-mirrorFilterSupport;
    float coverage = saturate(min(border.x, border.y) * 30.0) * mirrorCoverage * WaterParameters.z;
    coverage *= 1.0 - smoothstep(0.5, 2.0, abs(baseLevel - WaterParameters.w));
    float3 skyRadiance=waterLinear(sky);
    if(offshore>0.0) skyRadiance=lerp(skyRadiance,oceanEnvironment(reflectedRay,light,daylight,environmentRoughness),offshore);
    float3 reflection;
    [branch] if (filteredPlanar) {
        // Remove coverage before decoding, then restore it in linear light. Decoding once
        // keeps the old interior colour filtering and avoids twelve gamma conversions.
        float3 planarRadiance=waterLinear(saturate(filteredMirror.rgb/max(filteredMirror.a,1e-6)))
            *filteredMirror.a;
        reflection=skyRadiance*(1.0-coverage*filteredMirror.a)+coverage*planarRadiance;
    } else if (pathTraced) {
        // Invalid primary samples contributed zero radiance to the history. Remove
        // their coverage once before the interface blends that coverage with sky.
        // Path history and its texture filtering are already in linear radiance.
        reflection=lerp(skyRadiance,mirror.rgb/max(mirror.a,1e-6),coverage);
    } else reflection=lerp(skyRadiance,waterLinear(mirror.rgb),coverage);
    // MaterialParameters.w selects the traced reflection; hybrid also retains planar visibility.
    WaterSsrSample ssr = (WaterSsrSample)0;
#if WATER_SCENE_REFLECTIONS
    ssr = waterScreenReflection(world, view, environmentNormal, environmentRoughness, input.Position.xy);
#endif
    // A main-camera hit cannot certify a surface hidden from that camera (a bridge underside,
    // for example). Retain the planar contribution in hybrid until geometric correspondence
    // is available. Trust includes empty sky, so it is independent of the RGB coverage heuristic.
    float2 tracedMirrorUV=reflectionUV+distortion;
    float2 tracedMirrorBorder=min(tracedMirrorUV,1.0-tracedMirrorUV)-mirrorFilterSupport;
    float mirrorTrust=saturate(min(tracedMirrorBorder.x,tracedMirrorBorder.y)*30.0)*WaterParameters.z;
    mirrorTrust*=1.0-smoothstep(0.5,2.0,abs(baseLevel-WaterParameters.w));
    float ssrWeight=ssr.confidence*lerp(1.0,0.35,saturate(mirrorTrust));
    reflection = lerp(reflection, waterLinear(ssr.colour), ssrWeight);
    // A rough chemical surface loses sharp scene contrast in every reflection mode.
    reflection=lerp(reflection,skyRadiance,saturate(MaterialSurface.y)*0.65);
    // Refraction uses the actual optical depth and shared colour/depth viewport bounds.
    float2 refractionPixels = 0.0;
    WaterRefractionSample refractedScene = (WaterRefractionSample)0;
    refractedScene.bottom = bottom;
#if WATER_REFRACTION_QUALITY == 0
    refractionPixels = waterRefractionPixels(opticalDepth, view, normal, dx, dy);
    refractedScene = waterRefractedScene(input.Position.xy, refractionPixels,
        world, opticalWorld, view, baseLevel, bottom);
#elif WATER_REFRACTION_QUALITY == 1
    // Undistorted transmission reads the original scene exactly once. Depth remains
    // independent for submerged objects, intersections and foam.
    refractedScene.pixel = waterScenePixel(floor(input.Position.xy)+0.5);
    [branch] if (SceneParameters.x>0.5)
        refractedScene.colour = Texture5.Load(int3(int2(floor(refractedScene.pixel)),0)).rgb;
#endif
    bottom = refractedScene.bottom;
    float bedDepth = max(opticalWorld.z-bottom.z, 0.0);
    float3 scene = waterLinear(refractedScene.colour);
)HLSL";
    if (river) hlsl+="    float riverGlint=0.0;\n";
    hlsl+=R"HLSL(#if WATER_REFRACTION_QUALITY != 2
    // Material detail is fixed to the *actual* submerged scene position. Keep object materials,
    // steep cliff faces, map tint, and visibility; only exposed bed terrain receives this detail.
    float bedHeight = terrainHeight(bottom.xy);
    float2 bedSlope = float2(terrainHeight(bottom.xy+float2(5,0))-terrainHeight(bottom.xy-float2(5,0)),
        terrainHeight(bottom.xy+float2(0,5))-terrainHeight(bottom.xy-float2(0,5))) * 0.1;
    float terrainMask = (1.0-smoothstep(0.6, 2.6, abs(bottom.z-bedHeight)))
        * (1.0-smoothstep(0.5, 1.6, length(bedSlope))) * TerrainParameters.w * SceneParameters.w;
    float2 bedUV = bottom.xy / 48.0;
    float4 material = Texture7.Sample(Sampler7, bedUV);
    float4 broadMaterial = Texture7.Sample(Sampler7, bedUV * 0.173 + float2(0.31,0.67));
    float gravel = saturate(WaterParameters.y * (0.25 + 0.8*broadMaterial.a) + length(bedSlope)*0.2);
    float detail = lerp(material.r / 0.55, material.g / 0.45, gravel);
    float2 bedRelief = float2(Texture7.Sample(Sampler7, bedUV+float2(1.0/256.0,0)).b - Texture7.Sample(Sampler7, bedUV-float2(1.0/256.0,0)).b,
        Texture7.Sample(Sampler7, bedUV+float2(0,1.0/256.0)).b - Texture7.Sample(Sampler7, bedUV-float2(0,1.0/256.0)).b);
    float3 bedNormal = normalize(float3(-bedSlope - bedRelief*gravel*1.8, 1.0));
    float bedLight = 0.7 + 0.45*saturate(dot(bedNormal, light));
    float rockVariation = lerp(0.82, 1.12, broadMaterial.a);
    float bedLuminance = dot(scene, float3(0.2126,0.7152,0.0722));
    scene = lerp(scene, bedLuminance*float3(1.10,1.0,0.80), terrainMask*gravel*0.38);
    // Authored terrain carries the scene's identity; procedural grain is secondary.
    scene *= lerp(1.0, clamp(detail*bedLight*rockVariation, 0.38, 1.65), terrainMask * 0.30);
    // Keep the bed fixed to the refracted terrain. Submerged vehicles and
    // soldiers retain their own materials and the normal water depth test.
    if(ford.w>0.0) {
)HLSL";
    if (river) hlsl+=R"HLSL(        // Keep the fine gravel, leaving the broad pattern to the light.
        float gravelLight=clamp((material.g+0.56)*bedLight*rockVariation-0.12,0.45,1.55);
        // Dampen bright markings baked into shallow gravel without lifting dark terrain.
        gravelLight*=clamp(0.51+0.49*sqrt(0.15/max(bedLuminance,0.001)),0.65,1.6);
)HLSL";
    else hlsl+=R"HLSL(        float gravelLight=clamp((material.g+1.35*broadMaterial.g)*bedLight*rockVariation-0.12,0.45,1.55);
)HLSL";
    hlsl+=R"HLSL(        float3 gravelBed=lerp(scene,bedLuminance*float3(0.66,1.08,1.0),0.62);
        scene=lerp(scene,gravelBed*gravelLight*0.79,ford.w*terrainMask);
    }
)HLSL";
    if(aircraftRipples) hlsl+=R"HLSL(
    scene=waterBedReaction(scene,bottom.xy,baseLevel,baseLevel-bottom.z,terrainMask,
                           saturate(0.60*material.b+0.40*broadMaterial.a),fieldShoreFade);
)HLSL";
    if (river) hlsl+=R"HLSL(    // Caustics use the same scrolling bank coordinates on every river.
    // Estimate the pixel footprint before distorting the light. Refraction
    // and the steep sides of a channel can make adjacent bed hits diverge.
    float2 flow=riverCurrent(input.TexCoord0,MaterialOptics.w);
    const float cellsPerWidth=16.0;
    float2 cells=cellsPerWidth*flow;
    float causticFootprint=max(length(ddx(cells)),length(ddy(cells)));
    float2 across=fftParameterGradient(2.0*input.TexCoord0.x,dx,dy);
    float3 sunRay=refract(-light,resolvedNormal,0.75);
    float2 bend=sunRay.xy/min(sunRay.z,-0.1)*min(bedDepth,2.0);
    float focused=riverCausticFocus(cells+cellsPerWidth*float2(dot(across,bend),dot(downstream,bend)),
        time,causticFootprint,riverGlint);
    float visibility=smoothstep(0.0,1.2,bedDepth)*(1.0-smoothstep(0.06,0.24,causticFootprint));
    float incident=visibility*exp(-bedDepth*0.064)*sunVisible*daylight*materialWindGain;
    float caustic=lerp(1.0,focused,incident);
    riverGlint=saturate(riverGlint*incident);
)HLSL";
    else hlsl+=R"HLSL(    // Caustics use the evolving surface curvature at the light's entry point. Keep the modulation
    // restrained and attenuate it by depth/footprint to avoid a painted luminous network at RTS zoom.
    float3 causticWave = waterWave(bottom.xy-light.xy/max(light.z,0.2)*bedDepth, time);
    float causticFootprint = max(length(ddx(bottom.xy)), length(ddy(bottom.xy)));
    float3 causticNormal = normalize(float3(-causticWave.yz*attenuation, 1));
    float3 sunRay = refract(-light, causticNormal, 0.75);
    float2 bend = sunRay.xy / min(sunRay.z, -0.1) * bedDepth;
    float2 bx = ddx(bottom.xy), by = ddy(bottom.xy);
    float2 cx = bx+ddx(bend), cy = by+ddy(bend);
    float focused = abs(bx.x*by.y-bx.y*by.x) / max(abs(cx.x*cy.y-cx.y*cy.x),0.0001);
    float caustic = lerp(1.0, clamp(focused, 0.82, 1.55), exp(-bedDepth*0.055)
        * sunVisible * daylight / (1.0 + causticFootprint*0.45));
    caustic=lerp(1.0,caustic,materialWindGain);
)HLSL";
    hlsl+=R"HLSL(    // Absorption follows the underwater view-ray distance, including submerged object geometry.
    // Material clarity relaxes authored opacity only on shallow terrain shelves. Keep
    // the terrain classification separate from the actual scene ray's absorption.
    // A wide ford can extend beyond the shore search radius. Its mapped
    // bed is a shelf even there. Keep the depth cutoff and the clarity setting.
    float terrainClarity=waterTerrainClarity(world.xy,baseLevel,surfaceTerrainHeight,offshore*(1.0-ford.w));
    float3 transmission = WaterOpticalTransmission(length(bottom-opticalWorld), WaterParameters.y,
        offshore, OpticalParameters.x, OpticalParameters.y, terrainClarity);
#else
    // Opaque tinted water retains the lit material source, sky and sun. No seabed
    // textures, caustic waves, clarity taps or transmitted scene colour are evaluated.
    float3 transmission = 0.0;
    float caustic = 1.0;
#endif
    // Preserve the current face-light signal, but apply it only to water's in-scattered source.
    // Transmitted terrain/object colour must not receive a second surface-light multiplier.
    float3 swellNormal=normalize(float3(-oceanSwell.yz*attenuation-correctionSlope,1));
    swellNormal=normalize(lerp(swellNormal,normal,fftWeight));
    float swellLight=saturate(dot(swellNormal,light));
    float3 scatter=WaterOpticalScatteringSource(WaterParameters.y,offshore,daylight*sunVisible,swellLight);
    scatter=modernWaterMaterialSource(scatter,MaterialColor,MaterialParameters.x,daylight*sunVisible,swellLight);
    if(MaterialParameters.y>0.0 && WATER_REFRACTION_QUALITY != 2) {
        float materialPatch=oceanNoise(wavePosition*0.009+float2(time*0.008,-time*0.006));
        transmission=modernWaterMaterialTransmission(transmission,MaterialColor.rgb,MaterialParameters.y,
            length(bottom-opticalWorld),materialPatch);
    }
    transmission=modernWaterTurbidTransmission(transmission,MaterialSurface.x,length(bottom-opticalWorld));
    float3 body=WaterOpticalBody(scene,transmission,scatter,caustic,SceneParameters.x);
    float foamNoise = smoothstep(0.1, 0.8, lerp(wave.x,spectral.contactIncident.x,fftWeight)*0.5+0.5);
    float edgeDistance = depth / max(length(float2(ddx(depth), ddy(depth))), 0.01);
    float contact = (1.0 - smoothstep(0.2, 1.35, edgeDistance)) * saturate(depth * 4.0)
        * max(TerrainParameters.w, SceneParameters.w);
    float foam = contact * (0.25 + 0.75 * foamNoise) * (0.2 + 0.8 * daylight);
    // Evaluate terrain derivatives outside the conditional so all neighbouring fragments
    // participate. Their world-space gradient gives the direction toward open water.
    float terrainDu=ddx(surfaceTerrainHeight),terrainDv=ddy(surfaceTerrainHeight);
    float2 terrainGradient=float2(terrainDu*parameterDy.y-terrainDv*parameterDx.y,
        terrainDv*parameterDx.x-terrainDu*parameterDy.x)*invDet;
    float shoreRate=0.0,shoreSupport=0.0;
    float shoreHistory=waterShoreHistory(wavePosition,baseLevel,time)*(1.0-fftWeight);
    float shoreRetained=0.0;
    // Same source composition with the coastal term omitted; retain this one scalar
    // through the real masks/max operations to attribute its final material weight.
    float foamWithoutShore=foam;
    // Contact wash follows the arriving broad FFT face on the deformed surface.
    // It is a bounded material approximation, not the paper's spray-particle solver.
)HLSL";
	if (optimizeMaterial) hlsl += R"HLSL(    float cageWash=0.0,cageContact=0.0,cageCrest=0.0;
    [branch] if(cageAmount!=0.0)
    {
)HLSL";
	else hlsl += "    float cageWash=0.0;\n";
	const unsigned washIndent = optimizeMaterial ? 4 : 0;
	appendIndented(R"HLSL(    float broadSlope=length(spectral.contactIncident.yz);
    float terrainSlope=length(terrainGradient);
    float arrival=dot(spectral.contactIncident.yz,-terrainGradient)/max(broadSlope*terrainSlope,0.00001);
    float cageTerrainMatch=1.0-smoothstep(0.5,1.5,abs(shoreSceneBottom.z-terrainHeight(shoreSceneBottom.xy)));
    float cageWet=smoothstep(0.015,0.18,depth)*cageTerrainMatch*saturate(cageObstacle.x);
)HLSL", washIndent);
	const char *washAssignment = optimizeMaterial ? "        " : "    float ";
	hlsl += washAssignment;
	hlsl += "cageContact=1.0-smoothstep(0.2,2.5,max(0.0,world.z-surfaceTerrainHeight));\n";
	hlsl += washAssignment;
	hlsl += "cageCrest=smoothstep(0.05,0.7,spectral.contactIncident.x)*smoothstep(0.0,0.35,arrival);\n";
	appendIndented(R"HLSL(    float cagePores=smoothstep(0.24,0.72,oceanNoise(world.xy*0.6));
    cageWash=cageAmount*fftWeight*cageWet*cageContact*cageCrest*lerp(0.45,1.0,cagePores);
    foam=max(foam*(1.0-cageAmount*fftWeight*cageTerrainMatch),cageWash*0.72);
)HLSL", washIndent);
	if (optimizeMaterial) hlsl += "    }\n";
	if(coastalSurf) hlsl+=R"COAST(
    float gpuCoastFoam=0.0,gpuCoastRaw=0.0,gpuCoastGate=0.0;
    float2 gpuCoastDensityAge=0.0;
    if(WaterParameters.y<0.5 && OpticalParameters.z>0.5 && OpticalParameters.w>0.5
        && TerrainParameters.w>0.5 && SceneParameters.w>0.5
        && all(isfinite(SceneParameters.yz)) && all(SceneParameters.yz>0)
        && waterCoastalViewValid(CoastalArea,CoastalParams,wavePosition,baseLevel,time)) {
        float2 coastUV=(wavePosition-CoastalArea.xy)/CoastalArea.zw;
        float2 coastMoments=Texture15.SampleLevel(Sampler15,coastUV,0).rg;
        float2 coastDensityAge=waterCoastalAtTime(coastMoments,CoastalParams.w-CoastalParams.z);
        gpuCoastDensityAge=coastDensityAge;
        if(coastDensityAge.x>0.0) {
            // Source and lookup live on the original parameter chart, not chopped XY.
            float2 parameterContextUV=(wavePosition+TerrainParameters.xx+5.0)/max(TerrainParameters.y,1.0);
            float canonicalSupport=Texture4.SampleLevel(Sampler4,parameterContextUV,0).b;
            float coastModelGate=waterCoastalModelGate(fftWeight,canonicalSupport,input.TexCoord0.x,correctionSlope);
            gpuCoastRaw=waterCoastalPorousCoverage(wavePosition,foamFootprint,coastDensityAge);
            if(coastModelGate>0.0 && gpuCoastRaw>0.0) {
                // Reconstruct the original actual scene sample. A refracted hit or the
                // terrain fallback cannot justify surf on an object or dry fragment.
                float2 coastPixel=waterScenePixel(floor(input.Position.xy)+0.5);
                float coastRawDepth=Texture6.SampleLevel(Sampler6,coastPixel*SceneParameters.yz,0).r;
                if(waterShoreSceneDepth(SceneParameters.w,coastRawDepth)) {
                    float3 coastHit=scenePosition(coastPixel,coastRawDepth);
                    float coastHullGuard=vesselHullDamping(world.xy,baseLevel).x;
                    float coastWetGate=waterCoastalWetGate(coastRawDepth,coastHit,world,view,baseLevel,
                        surfaceTerrainHeight,terrainHeight(wavePosition),terrainHeight(coastHit.xy),input.Diffuse.r,coastHullGuard);
                    gpuCoastGate=coastModelGate*coastWetGate;
                    gpuCoastFoam=gpuCoastRaw*gpuCoastGate;
                }
            }
        }
    }
)COAST";
	hlsl+=R"HLSL(
    if(shoreFoamEnabled && WaterParameters.y<0.5 && OpticalParameters.z>0.5
        && TerrainParameters.w>0.5 && SceneParameters.w>0.5
        && opticalContext.r==0.0 && (opticalContext.a>0.0 || shoreHistory>0.0)) {
        // Test the original raster pixel, not the refracted candidate or bottomPosition's
        // terrain fallback. Clear/invalid depth must keep the prior rim unchanged.
        float2 shorePixel=waterScenePixel(floor(input.Position.xy)+0.5);
        float shoreRawDepth=Texture6.SampleLevel(Sampler6,shorePixel*SceneParameters.yz,0).r;
        if(waterShoreSceneDepth(SceneParameters.w,shoreRawDepth)) {
            shoreSupport=opticalContext.a*(1.0-fftWeight);
            float terrainDepth=max(0.0,baseLevel-surfaceTerrainHeight);
            float terrainSlope=length(terrainGradient);
            float shoreDistance=min(opticalContext.g*100.0,terrainDepth/max(terrainSlope,0.01));
            // These three phases follow only the remaining analytic mesh contribution.
            // Derivatives were evaluated outside this branch; filter their leading faces
            // without expanding terrain/wet support or creating a permanent coast rim.
            float2 shoreFront;
            float4 shoreWave=waterShoreWaveFront(wavePosition,time,-terrainGradient,parameterDx,parameterDy,shoreFront);
            shoreRate=waterShoreRate(shoreWave,terrainDepth,shoreDistance,-terrainGradient,
                terrainSlope,opticalContext.b,shoreSupport)*shoreFront.x;
            // Terrain matching is a heuristic: larger object/terrain separation keeps the
            // previous rim, while thin objects and nonplanar terrain need native validation.
            // The original real scene hit is independently required above; wetness still
            // gates emission, and terrain metadata alone cannot paint onto a dry fragment.
            float terrainMatch=1.0-smoothstep(0.5,1.5,
                abs(shoreSceneBottom.z-terrainHeight(shoreSceneBottom.xy)));
            shoreRetained=shoreHistory*smoothstep(0.0,0.8,depth)*terrainMatch;
            foam=waterShoreBlendFrontHistory(foam,shoreRate,shoreFront.y,shoreHistory,shoreSupport,smoothstep(0.0,0.8,depth),terrainMatch);
            foamWithoutShore*=1.0-saturate(shoreSupport)*saturate(terrainMatch);
        }
    }
    // At a known hull, use its irregular wave wash instead of also drawing the generic scene
    // intersection rim. Otherwise that continuous depth edge fills every intended foam gap.
    foam *= lerp(1.0,hullEffects.z,offshore);
    foamWithoutShore*=lerp(1.0,hullEffects.z,offshore);
    // Curvature of the undamped ocean model selects breaking crests. Including attenuation in
    // this derivative would invent bright rings around a ship's damping footprint.
    float curvature = -oceanSwell.w;
    float crest = smoothstep(0.045, 0.11, curvature) * smoothstep(1.0, 2.4, oceanSwell.x);
    // A narrow band at the swell's turning slope forms a crest line, rather than filling the
    // whole high-curvature cap with a disconnected white patch. Pixel derivatives soften its
    // edges as this world-space band becomes smaller than a pixel at RTS distances.
    float crestSlope=dot(oceanSwell.yz,float2(0.9304,0.3665));
    float crestBand=1.0-smoothstep(0.025,0.085+fwidth(crestSlope)*0.65,abs(crestSlope));
    float foamPatch = oceanNoise(world.xy*0.065 + float2(time*0.06,-time*0.025));
    float foamBreakup = smoothstep(0.35, 0.7, oceanNoise(world.xy*0.38+float2(-time*0.13,time*0.08)));
    float crestFoam = crest * crestBand * smoothstep(0.53, 0.76, foamPatch) * offshore
        * foamBreakup * smoothstep(0.06, 0.25, attenuation) * (0.2+0.8*daylight);
    // Ambient breaking follows the long/medium part of the geometry's horizontal
    // compression. Fine ripples shape its appearance without triggering whitecaps.
    float fftFoam=saturate(pow(max(0.0,1.2-fftCompression),7.2))
        *smoothstep(0.15,0.65,fftDamping)*saturate(input.Specular.w)*(0.2+0.8*daylight);
    crestFoam=lerp(crestFoam,fftFoam,fftWeight);
#if WATER_ONE_MEDIUM
    // A/B experiment only: phase-locked incoming swell breaking, gamma=0.20 effective depth.
    // Cage mapping and all existing foam sources retain their original rules.
    mediumBreakFoam=spectral.mediumBreakFoam*fftWeight*waveModel*(1.0-cageAmount)
        *smoothstep(0.0,0.75,depth)*min(input.Diffuse.r,hullEffects.z);
    foam=max(foam,mediumBreakFoam*0.65);
    foamWithoutShore=max(foamWithoutShore,mediumBreakFoam*0.65);
#endif
    foam = max(foam, crestFoam*0.48);
    foamWithoutShore=max(foamWithoutShore,crestFoam*0.48);
    // Generated bow/stern crests come from the displaced mesh's physical packet. Their
    // coverage is independent of illumination and joins the same lit surface as hull wash
    // and history; putting it through generic crest shading dimmed this response twice.
    float generatedFoam=vesselGeneratedFoam(spectral.vesselCrest,fftWeight,fftDamping);
    generatedFoam=waterFoamFreshClumps(wavePosition,generatedFoam,foamFootprint,time,0.54);
    float freshFoam=max(hullEffects.x,generatedFoam);
)HLSL";
    if(aircraftRipples) hlsl+=R"HLSL(
    // Sinking hulls share the existing lit, filtered vessel foam material.
    if(reaction.hullFoam>0.0)
        freshFoam=max(freshFoam,waterFoamContactPatches(wavePosition,reaction.hullFoam,foamFootprint,time));
)HLSL";
    if(physicalRotor) hlsl+=R"HLSL(    // Ground-locked physical coverage joins fresh hull wash before the common
    // pores and lit vessel material. Old mode-2 diffuse green is authored colour.
    float rotorFoam=max(waterRotorPhysicalFoam(input.Diffuse.g),waterAircraftFoam(wavePosition,baseLevel));
    [branch] if(rotorFoam>0.0) {
        rotorFoam=waterFoamContactPatches(wavePosition,rotorFoam,foamFootprint,time);
        rotorFoam*=smoothstep(0.0,1.5,depth)*saturate(input.Diffuse.r);
        freshFoam=max(freshFoam,rotorFoam);
    }
)HLSL";
    if (riverFft) hlsl+="    freshFoam=max(freshFoam,unitWake.z);\n";
    hlsl+=R"HLSL(    float vesselFoam=max(freshFoam,historyFoam.x);
    // Fresh hull wash can cover an old trail. Blend its age continuously as that source
    // becomes dominant instead of imprinting old holes into newly generated foam.
    float foamAge=historyFoam.y*24.0*(1.0-smoothstep(0.25,1.0,
        freshFoam/max(historyFoam.x,0.0001)));
    // Current solid hulls mask old trails if they cross another vessel's waterline.
    vesselFoam*=smoothstep(0.0,0.006,hullEffects.z);
)HLSL";
	if(visualContact) hlsl += R"HLSL(
    // Actual triangle contact may meet the visible hull inside the mean footprint.
    // Keep the old mask for trails and pressure foam, and merge fresh contact after it.
    if(meshHullEffects.x>0.0) {
        freshFoam=max(freshFoam,meshHullEffects.x);
        vesselFoam=max(vesselFoam,meshHullEffects.x);
        foamAge=historyFoam.y*24.0*(1.0-smoothstep(0.25,1.0,
            freshFoam/max(historyFoam.x,0.0001)));
    }
)HLSL";
	hlsl += R"HLSL()HLSL";
    if(bowLift) hlsl+=R"HLSL(    // This is foam on the additional displaced bow shoulder, not mean-plane hull wash.
    // Its height already includes F-D; the unchanged opaque scene depth hides solid hulls.
    float liftedBowFoam=fftBowLiftFoam(bowLiftField.x,fftWeight);
    if(liftedBowFoam>0.0) {
        liftedBowFoam=waterFoamFreshClumps(wavePosition,liftedBowFoam,foamFootprint,time,0.54);
        freshFoam=max(freshFoam,liftedBowFoam);
        vesselFoam=max(vesselFoam,liftedBowFoam);
        foamAge=historyFoam.y*24.0*(1.0-smoothstep(0.25,1.0,freshFoam/max(historyFoam.x,0.0001)));
    }
    vesselFoam=waterFoamMicroCoverage(wavePosition,vesselFoam,foamFootprint,foamAge,time);)HLSL";
    else hlsl+=R"HLSL(    vesselFoam=waterFoamMicroCoverage(wavePosition,vesselFoam,foamFootprint,foamAge,time);)HLSL";
    hlsl+=R"HLSL(
    foam=max(foam,vesselFoam);
    foamWithoutShore=max(foamWithoutShore,vesselFoam);
)HLSL";
    if(aircraftRipples) hlsl+=R"HLSL(
    foam=max(foam,reaction.foam);
    foamWithoutShore=max(foamWithoutShore,reaction.foam);
    body*=1.0-0.31*reaction.trough;
    // Break up the suspended sediment once per pixel, beneath fields and foam.
    if(reaction.silt>0.0) {
        float drift=oceanNoise(world.xy*0.065+float2(0.11,-0.08)*time);
        float3 mud=float3(0.28,0.153,0.063)*(0.17+0.83*daylight*sunVisible);
        body=lerp(body,mud,reaction.silt*(0.37+0.38*drift));
    }
    body=lerp(body,reaction.stain.rgb*(0.17+0.83*daylight*sunVisible),reaction.stain.a);
)HLSL";
	if(coastalSurf) hlsl+="    float gpuCoastPrevious=foam;\n    foam=max(foam,gpuCoastFoam);\n";
	hlsl+=R"HLSL(
    float shoreMaterialWeight=waterFoamCoastWeight(foam,foamWithoutShore,vesselFoam);
    // Analytic fine normals can face away from the eye between geometric vertices. Fresnel alone
    // approaches one there and paints a bright band on a hidden wave face. Smith visibility
    // smoothly removes that reflected energy while retaining the underlying water body.
    float oceanViewCosine = saturate(dot(environmentNormal,view));
    float environmentK=environmentRoughness*environmentRoughness*0.5;
    float oceanViewVisibility = oceanViewCosine / max(oceanViewCosine*(1.0-environmentK)+environmentK,0.0001);
    float environmentFresnel=0.025+0.975*pow(1.0-oceanViewCosine,5.0);
    float visibleFresnel = lerp(fresnel,environmentFresnel*oceanViewVisibility,offshore);
)HLSL";
    if(aircraftRipples) hlsl+=R"HLSL(
    if(hoverCrest>0.0) {
        // Keep the calm-water facet lift; active FFT facets use the common water
        // lighting of the same perturbed normal instead of a second crest band.
        float patch=oceanNoise(world.xy*0.07+float2(time*0.06,-time*0.025));
        float crestReflection=hoverCrest*(1.0-hoverFftActivity)*(0.065+0.18*patch)*smoothstep(0.0,1.0,depth)*hullEffects.z;
        visibleFresnel=lerp(visibleFresnel,1.0,crestReflection);
    }
)HLSL";
    if (riverFft) hlsl+=R"HLSL(    if(MaterialOptics.w>0.5) {
        float crest=smoothstep(0.025,0.14,riverField.w);
        body*=1.0+min(0.0,unitWake.w);
        body=lerp(body,float3(0.51,0.74,0.78)*(0.12+0.88*daylight*sunVisible),0.10*crest+max(0.0,unitWake.w));
    }
)HLSL";
    if (river && quality.sceneReflections && quality.refraction!=WaterPerformanceSettings::Off)
        hlsl+=R"HLSL(    // A thin crest catches more of the existing reflected scene. Use
    // the water normal so the glint changes with the camera and wakes.
    float glintFacing=smoothstep(0.55,0.98,nDotH);
    visibleFresnel=lerp(visibleFresnel,1.0,riverGlint*(0.10+0.22*glintFacing));
    highlight=lerp(highlight,waterLinear(SunColour.rgb),0.15*riverGlint*glintFacing);
)HLSL";
    hlsl+=R"HLSL(    // Authored presentation strength makes scene reflections legible from an RTS camera.
    // Exchange reflected and transmitted light with a bounded blend, never add energy.
    if(pathTraced) visibleFresnel=saturate(visibleFresnel*clamp(1.0+MaterialOptics.y,0.0,4.0));
    // A broken silver sheen stays readable beside a blue, equally shallow
    // bank. Limit sun glare before composing contact foam and shroud.
    if(ford.w>0.0) {
        float3 silver=float3(0.51,0.74,0.78)*(0.12+0.88*daylight*sunVisible);
        body=lerp(body,silver,0.038*ford.w+0.079*ford.z);
        visibleFresnel*=1.0-0.55*ford.w;
        highlight*=1.0-0.90*ford.w;
    }
    float3 surface = lerp(body, reflection, visibleFresnel) + highlight;
)HLSL";
    if(aircraftRipples) hlsl+=R"HLSL(
    surface=lerp(surface,reaction.film.rgb*(0.15+0.85*daylight*sunVisible),reaction.film.a);
)HLSL";
    hlsl+=R"HLSL(    if(materialBubbleWeight>0.0) {
        float film=saturate(materialBubbles.rim*0.16+materialBubbles.cap*0.045+materialBubbles.ripple*0.065)*materialBubbleWeight;
        surface=lerp(surface,modernWaterBubbleFilm(MaterialColor.rgb)*(0.12+0.88*daylight*sunVisible),film);
    }
    // Foam replaces transmission and the clear-water material locally. Its diffuse and rough
    // reflected light follow the same displaced surface; neither is additive white emission.
    float foamDiffuse=(0.22+0.78*saturate(dot(normal,light))*sunVisible)*(0.12+0.88*daylight);
    float3 foamAlbedo=lerp(float3(0.67,0.73,0.71),float3(0.79,0.83,0.81),historyFoam.z);
    // Newly deposited contact foam shares the fresh material even on a stationary
    // ship. Turbulence alone previously left it at the older, darker endpoint.
    float foamFreshness=max(max(historyFoam.z,hullEffects.y),1.0-smoothstep(2.0,8.0,foamAge));
    float3 vesselAlbedo=lerp(float3(0.75,0.80,0.77),float3(0.88,0.91,0.87),foamFreshness);
    // Preserve the authored visible directional-light increment. Offshore foam replaces
    // its ambient with hemispherical illumination from the same sky as the water reflection.
    float3 vesselIrradiance=waterFoamIrradiance(normal,light,HullParameters.yzw,SunColour.rgb,
            sunVisible*FoamFillLights[0].w,FoamFillLights[0].xyz,FoamFillLights[1].rgb,
            FoamFillLights[2].xyz,FoamFillLights[3].rgb);
 )HLSL";
	if(coastalSurf) hlsl+="    float3 coastAuthoredIrradiance=vesselIrradiance;\n";
	// Both foam materials use the same sky integral at this fragment. Evaluate it
	// once under their combined demand, retaining each material's admission below.
	hlsl += "    float3 foamSkyIrradiance=0;\n    if((vesselFoam>0.0";
	if (coastalSurf)
		hlsl += " || gpuCoastFoam>0.0";
	hlsl += ") && offshore>0.0)\n        foamSkyIrradiance=waterFoamSkyIrradiance(normal,light,daylight);\n";
	hlsl+=R"HLSL(
    if(vesselFoam>0.0 && offshore>0.0)
        vesselIrradiance=waterFoamReplaceAmbient(vesselIrradiance,HullParameters.yzw,
            foamSkyIrradiance,offshore);
 )HLSL";
	if(coastalSurf) hlsl+=R"COAST(
    // Coast has its own ambient replacement, independent of vessel presence. Keep
    // the exact previous lighting when this optional source contributes nothing.
    float3 coastIrradiance=vesselIrradiance;
    if(gpuCoastFoam>0.0 && offshore>0.0)
        coastIrradiance=waterFoamReplaceAmbient(coastAuthoredIrradiance,HullParameters.yzw,
            foamSkyIrradiance,offshore);
)COAST";
	hlsl+=R"HLSL(
    float3 vesselDiffuse=waterLinear(vesselAlbedo)*vesselIrradiance;
    float3 vesselRadiance=vesselDiffuse;
    float3 shoreRadiance=waterLinear(foamAlbedo)*foamDiffuse;
    if(vesselFoam>0.0 || shoreMaterialWeight>0.0) {
        // The existing sky and planar scene remain coherent with the waves. Foam has a
        // broader material lobe, including reflected objects; retaining sharp mirror samples
        // here would turn its diffuse body into a glossy painted patch.
        float foamRoughness=max(environmentRoughness,0.55);
        float3 foamSky=waterLinear(sky);
        if(offshore>0.0) foamSky=lerp(foamSky,
            oceanEnvironment(reflectedRay,light,daylight,foamRoughness),offshore);
        float foamLevelCoverage=WaterParameters.z
            *(1.0-smoothstep(0.5,2.0,abs(baseLevel-WaterParameters.w)));
        float3 foamReflection=foamSky;
#if WATER_SCENE_REFLECTIONS
        foamReflection=waterFoamPlanarReflection(foamSky,reflectionUV,distortion,
            reflectionScale,foamRoughness,foamLevelCoverage,pathTraced);
#endif
        vesselRadiance=waterFoamRoughMaterial(vesselDiffuse,foamReflection,
            environmentFresnel,oceanViewCosine,foamRoughness);
        // Share the filtered incident reflection; exchange Fresnel only once.
        if(shoreMaterialWeight>0.0)
)HLSL";
	hlsl+=coastalSurf
		? "            shoreRadiance=waterFoamRoughMaterial(waterLinear(foamAlbedo)*coastIrradiance,\n"
		: "            shoreRadiance=waterFoamRoughMaterial(waterLinear(foamAlbedo)*vesselIrradiance,\n";
	hlsl+=R"HLSL(                foamReflection,environmentFresnel,oceanViewCosine,foamRoughness);
    }
    // Mix the lit surface contributions; independently mixing albedo and irradiance
    // before multiplying would add cross terms where vessel and crest foam overlap.
    if(shoreMaterialWeight>0.0)
        surface=waterDisplay(waterFoamCoastLayer(surface,waterLinear(foamAlbedo)*foamDiffuse,
            vesselRadiance,shoreRadiance,foam,vesselFoam,shoreMaterialWeight));
    else
        surface=waterDisplay(waterFoamLayer(surface,waterLinear(foamAlbedo)*foamDiffuse,
            vesselRadiance,foam,vesselFoam));
    float4 current;
)HLSL";
	if (river) {
		hlsl += "    float4 edge = Texture3.Sample(Sampler3, float2(2.0*input.TexCoord0.x, input.TexCoord0.y));\n";
		hlsl += "    current = float4(saturate(surface) * input.Diffuse.a, edge.a * saturate(depth * 2.0) * lerp(base.a, step(0.001, base.a), WATER_REFRACTION_QUALITY == 2 ? 1.0 : SceneParameters.x));\n";
	} else {
		hlsl += "    float4 edge = Texture3.Sample(Sampler3, input.TexCoord3);\n";
		hlsl += "    current = float4(saturate(surface) * edge.rgb, saturate(depth * 2.0) * lerp(input.Diffuse.a * base.a, step(0.001, input.Diffuse.a * base.a), WATER_REFRACTION_QUALITY == 2 ? 1.0 : SceneParameters.x));\n";
        if(aircraftRipples) hlsl+="    if(mappedFlood) current.a*=smoothstep(0.0,2.1,rotorBedDepth);\n";
	}
	// Developer captures isolate the actual water inputs; normal game output is unaffected.
	const char *debug = getenv("ZH_WATER_DEBUG");
	if (riverFft && debug && strcmp(debug,"river-fft")==0)
		hlsl+="current=float4(0.5+6.0*riverField.w,attenuation,MaterialOptics.w,1);\n";
	if(coastalSurf && debug && strcmp(debug,"coastal-surf")==0)
		hlsl+="current=float4(gpuCoastRaw,gpuCoastGate,gpuCoastFoam,1.0);\n";
	if(coastalSurf && debug && strcmp(debug,"coastal-density")==0)
		hlsl+="current=float4(waterFoamOpticalCoverage(gpuCoastDensityAge.x),gpuCoastDensityAge.y/14.0,gpuCoastRaw,1.0);\n";
	if(coastalSurf && debug && strcmp(debug,"coastal-material")==0)
		hlsl+="current=float4(gpuCoastPrevious,max(0.0,foam-gpuCoastPrevious),shoreMaterialWeight,1.0);\n";
	// A/B experiment only: the masks that decide where waves show.
	if (debug && strcmp(debug, "wave-masks") == 0)
		hlsl += "current=float4(offshore,attenuation,fftWeight,1.0);\n";
	if (debug && strcmp(debug, "wave-masks2") == 0)
		hlsl += "current=float4(saturate(input.Specular.w),localTerrain,saturate(input.Diffuse.r),1.0);\n";
	// A/B experiment only: shared medium and band/breaking diagnostics.
	if (debug && strcmp(debug, "medium-depth") == 0) hlsl += "current=float4((mediumDepth/40.0).xxx,1.0);\n";
	if (debug && strcmp(debug, "band-gains") == 0) hlsl += "current=float4(mediumBandGains,1.0);\n";
	if (debug && strcmp(debug, "break-foam") == 0) hlsl += "current=float4(mediumBreakFoam.xxx,1.0);\n";
    // A/B experiment only: profile diagnostics use exactly the composed shared field.
    if(debug && (strcmp(debug,"shared-amplitude")==0 || strcmp(debug,"shared-direction")==0
        || strcmp(debug,"shared-height")==0)) {
        if(WaterFftSampling::SharedEnabled() && waveHeading && !river) {
            hlsl+="{FftSharedWave sw=fftSharedWave(wavePosition,0);float active=fftMediumDepthField(wavePosition).w;\n";
            if(strcmp(debug,"shared-amplitude")==0)
                hlsl+="current=float4(saturate(float3(sw.longTotal/4,sw.mediumTotal/4,mediumBandGains.z))*active,1);\n";
            else if(strcmp(debug,"shared-height")==0)
                hlsl+="FftSurface sb=fftSharedSurface(sw,wavePosition,mediumDepthField,0,false);current=float4(saturate(0.5+sb.displacement.z/8).xxx*active,1);\n";
            else hlsl+="float hue=frac(atan2(sw.mediumDirection.y,sw.mediumDirection.x)/6.283185307+1);"
                "float3 rgb=saturate(abs(frac(hue+float3(0,0.666666667,0.333333333))*6-3)-1);"
                "current=float4(rgb*saturate(sw.mediumTotal/4)*active,1);\n";
            hlsl+="}\n";
        } else hlsl+="current=float4(0,0,0,1);\n";
    }
    // A/B experiment only: clean diagnostics use the actual incident composition and final BRDF.
    if(debug && (strcmp(debug,"clean-bands")==0 || strcmp(debug,"clean-jacobian")==0 || strcmp(debug,"clean-roughness")==0
        || strcmp(debug,"clean-height")==0)) {
        if(WaterCleanSpectrum::Enabled() && waveHeading && !river) {
            // A/B experiment only: clean-height = incident surface height as grey, for motion tracking.
            if(strcmp(debug,"clean-height")==0)
                hlsl+="current=float4(saturate(0.5+spectral.displacement.z/(3.0*length(fftCleanRms))).xxx*mediumDepthField.w,1);\n";
            else if(strcmp(debug,"clean-bands")==0)
                hlsl+="current=float4(fftCleanRms*mediumBandGains*mediumDepthField.w,1);\n";
            else if(strcmp(debug,"clean-jacobian")==0)
                hlsl+="current=float4(lerp(saturate(spectral.incidentCompression).xxx,float3(1,0,0),saturate(fftFoam))*mediumDepthField.w,1);\n";
            else hlsl+="current=float4(roughness.xxx*mediumDepthField.w,1);\n";
        } else hlsl+="current=float4(0,0,0,1);\n";
    }
	// A/B experiment only: each field that says where water is shallow or which way waves go.
	// A/B experiment only: why the refracted seabed sample is rejected. R = metres below the surface
	// (0..4), G = distance beyond the surface along the view (0..8), B = depth texel valid.
	if (debug && strcmp(debug, "refract-hit") == 0)
		hlsl += "{float2 rhTexel=waterScenePixel(floor(input.Position.xy+refractionPixels)+0.5);"
			"float rhD=Texture6.SampleLevel(Sampler6,rhTexel*SceneParameters.yz,0).r;"
			"float rhValid=(rhD>=0.0&&rhD<0.999999)?1.0:0.0;float3 rhHit=scenePosition(rhTexel,rhD);"
			"current=float4(saturate((min(world.z,opticalWorld.z)-rhHit.z)/4.0)*rhValid,"
			"saturate(min(dot(rhHit-world,-view),dot(rhHit-opticalWorld,-view))/8.0)*rhValid,rhValid,1.0);}\n";
	if (debug && strcmp(debug, "field-offshore") == 0) hlsl += "current=float4(offshore.xxx,1.0);\n";
	if (debug && strcmp(debug, "field-depth") == 0) hlsl += "current=float4(localTerrain.xxx,1.0);\n";
	if (debug && waveHeading && !river && strcmp(debug, "field-heading") == 0)
		hlsl += "{float4 hf=fftSwellField(wavePosition);float gl=length(hf.yz);float2 hn=hf.yz/max(gl,1e-5);"
			"float hue=atan2(hn.y,hn.x)/6.2831853+0.5;"
			"float3 rgb=saturate(abs(frac(hue+float3(0.0,0.6666667,0.3333333))*6.0-3.0)-1.0);"
			"current=float4(gl>1e-5?rgb*(0.25+0.75*saturate(hf.w)):float3(0.1,0.1,0.1),1.0);}\n";
	if (debug && waveHeading && !river && strcmp(debug, "field-phase") == 0)
		hlsl += "{float4 hf=fftSwellField(wavePosition);float s=0.5+0.5*sin(6.2831853*hf.x/431.0);"
			"current=float4(s*(0.2+0.8*saturate(hf.w)),s*(0.2+0.8*saturate(hf.w)),0.25+0.5*s,1.0);}\n";
	if (debug && waveHeading && !river && !cleanMain && strcmp(debug, "field-sectors") == 0)
		hlsl += "{FftSwell sw=fftSwell(wavePosition);float mix2=2.0*sw.weights.x*sw.weights.y;"
			"float hue=frac(atan2(sw.rotation0.y,sw.rotation0.x)/6.2831853+1.0);"
			"float3 rgb=saturate(abs(frac(hue+float3(0.0,0.6666667,0.3333333))*6.0-3.0)-1.0);"
			"current=float4(lerp(rgb*0.7,float3(1,1,1),mix2),1.0);}\n";
    if(debug && cleanMain && strcmp(debug,"field-sectors")==0)hlsl+="current=float4(0,0,0,1);\n";
    if(debug && cleanMain && strcmp(debug,"shore-source-terms")==0)hlsl+="current=float4(0,0,0,1);\n";
	// A/B experiment only: the glitter/foam value noise on its own (needs ZH_WATER_GLITTER or _FOAM_TEX).
	if (debug && strcmp(debug, "alive-noise") == 0) hlsl += "current.rgb = float3(aliveNoise(world.xy/8.0), frac(world.xy/8.0));\n";
	if (debug && strcmp(debug, "depth") == 0) hlsl += "current.rgb = (1.0-exp(-depth*0.04)).xxx;\n";
	if (debug && strcmp(debug, "bed") == 0) hlsl += "current.rgb = waterDisplay(scene);\n";
	if (debug && strcmp(debug, "reflection") == 0) hlsl += "current.rgb = waterDisplay(reflection);\n";
	if (debug && (strcmp(debug,"path-raw")==0 || strcmp(debug,"path-coverage")==0)) {
		hlsl+=R"HLSL(
    // Raw capture attribution preserves the water's normal raster coverage/depth.
    float4 pathDebugCapture=Texture1.SampleLevel(Sampler1,saturate(reflectionUV),0.0);
    bool pathDebugInside=pathTraced && WaterParameters.z>0.5
        && all(reflectionUV>=0.0) && all(reflectionUV<=1.0);
)HLSL";
		if(strcmp(debug,"path-coverage")==0)
			hlsl+="current.rgb=pathDebugInside?saturate(pathDebugCapture.a).xxx:float3(0,0,0);\n";
		else
			hlsl+="current.rgb=pathDebugInside && pathDebugCapture.a>0.0?waterDisplay(pathDebugCapture.rgb/max(pathDebugCapture.a,1e-6)):float3(0,0,0);\n";
	}
	if(debug && strcmp(debug,"path-distorted")==0)
		hlsl+="// Actual distorted/roughness-filtered geometry, without sky or Fresnel composition.\ncurrent.rgb=pathTraced && mirror.a>0.0?waterDisplay(mirror.rgb/max(mirror.a,1e-6)):float3(0,0,0);\n";
	if(debug && strcmp(debug,"path-no-distortion")==0) {
		const size_t sampleBlock=hlsl.find("#if WATER_SCENE_REFLECTIONS\n    [branch] if (filteredPlanar)");
		if(sampleBlock!=std::string::npos)
			hlsl.insert(sampleBlock,"    // Diagnostic: retain the complete material with an undistorted Path lookup.\n    if(pathTraced) distortion=float2(0,0);\n");
	}
	if (debug && strcmp(debug, "ssr") == 0)
		hlsl += "current = float4(lerp(float3(0.05, 0.05, 0.2), ssr.colour, ssr.confidence), 1.0);\n";
	if (debug && strcmp(debug, "ssr-hit") == 0)
		hlsl += "current = float4(ssr.confidence, ssr.travel, ssr.refused, 1.0);\n";
	if (debug && strcmp(debug, "ssr-mix") == 0)
		hlsl += "current = float4(ssrWeight, mirrorTrust, ssr.confidence, 1.0);\n";
    if(aircraftInterference) hlsl+=R"HLSL(
    float combinedCrest=rotorCrestCoverage(hoverCrests.height+passingCrests.height,max(hoverCrests.envelope,passingCrests.envelope));
    float change=combinedCrest-max(hoverCrests.strongestSingleCrest,passingCrests.strongestSingleCrest);
    current=float4(saturate(change*5.0),0.0,saturate(-change*5.0),1.0);
)HLSL";
    else if(aircraftRipples && WaterAircraftRipple::IsDiagnostic(debug)) {
        const std::string field=strcmp(debug,"aircraft-reflection")==0 ? "reflectedRotorSlope" : "(aircraftSlope+physicalRotorSlope)";
        hlsl += "{float m=saturate(length("+field+")*4.0);float2 d="+field+"/max(length("+field+"),1e-6);"
            "current=float4((d*0.5+0.5)*m,m,1.0);}\n";
    }
	if (debug && strcmp(debug, "normal") == 0) hlsl += "current.rgb = normal*0.5+0.5;\n";
    if (physicalRotor && debug && strcmp(debug,"rotor-foam") == 0)
        hlsl += "current=float4(waterRotorPhysicalFoam(input.Diffuse.g),rotorFoam,vesselFoam,1.0);\n";
	if (physicalRotor && debug && strcmp(debug, "rotor-surface") == 0)
		hlsl += "current=float4(saturate(physicalRotorHeight/3.0),saturate(length(physicalRotorSlope)*4.0),saturate(-physicalRotorHeight/3.0),1.0);\n";
	if (physicalRotor && debug && strcmp(debug, "rotor-surface-terms") == 0)
		hlsl += "current=float4(physicalRotorHeight,continuousHeight,physicalRotorSlope);\n";
	if (debug && strcmp(debug, "highlight") == 0) hlsl += "current.rgb = waterDisplay(highlight);\n";
	if (debug && strcmp(debug, "offshore") == 0) hlsl += "current.rgb = offshore.xxx;\n";
	if (debug && strcmp(debug, "wave-cage") == 0) hlsl += "current = float4(cageAmount,cage.radii.x/fftVerticalBound,cage.radii.y/fftVerticalBound,1.0);\n";
	if (debug && strcmp(debug, "cage-wash") == 0) hlsl += "current = float4(cageWash,cageContact*cageAmount,cageCrest*cageAmount,1.0);\n";
	if (debug && strcmp(debug, "shore-history") == 0) hlsl += "current = float4(shoreHistory,shoreRate/ShoreMaximumRate,shoreSupport,1.0);\n";
	if (debug && strcmp(debug, "shore-history-terms") == 0) hlsl += "current = float4(shoreHistory,shoreRetained,current.a,1.0);\n";
	if (debug && strcmp(debug, "shore") == 0) hlsl += "current.rgb = float3(shoreRate/ShoreMaximumRate,shoreSupport,opticalContext.b);\n";
	// Opaque diagnostic removes thin-water alpha compositing from source attribution.
	if (debug && strcmp(debug, "shore-raw") == 0) hlsl += "current = float4(shoreRate/ShoreMaximumRate,shoreSupport,opticalContext.b,1.0);\n";
	if (debug && !cleanMain && strcmp(debug, "shore-source-terms") == 0) hlsl += R"HLSL(
    // Shore source attribution (M5i): R actual admitted front rate / maximum rate;
    // G same model with a fixed-world terrain derivative / maximum rate;
    // B fresh-front coverage after scene wetness/terrain match, in raw [0,1] units.
    // B excludes retained history and later hull/max/material operations. It is not
    // divided by the old .35-second cap. This code is absent from normal shaders.
    float2 sourceTermsFront;
    float4 sourceTermsWave=waterShoreWaveFront(wavePosition,time,-terrainGradient,
        parameterDx,parameterDy,sourceTermsFront);
    float2 fixedShoreGradient=float2(terrainHeight(world.xy+float2(5,0))-terrainHeight(world.xy-float2(5,0)),
        terrainHeight(world.xy+float2(0,5))-terrainHeight(world.xy-float2(0,5)))*0.1;
    float fixedShoreDepth=max(0.0,baseLevel-surfaceTerrainHeight),fixedShoreSlope=length(fixedShoreGradient);
    float2 fixedShoreFront;
    float4 fixedShoreWave=waterShoreWaveFront(wavePosition,time,-fixedShoreGradient,
        parameterDx,parameterDy,fixedShoreFront);
    float fixedShoreRate=waterShoreRate(fixedShoreWave,fixedShoreDepth,
        min(opticalContext.g*100.0,fixedShoreDepth/max(fixedShoreSlope,0.01)),
        -fixedShoreGradient,fixedShoreSlope,opticalContext.b,shoreSupport)*fixedShoreFront.x;
    float finalShoreCoverage=waterShoreFrontFresh(shoreRate,sourceTermsFront.y)*smoothstep(0.0,0.8,depth)
        *(1.0-smoothstep(0.5,1.5,abs(shoreSceneBottom.z-terrainHeight(shoreSceneBottom.xy))));
    current=float4(shoreRate/ShoreMaximumRate,fixedShoreRate/ShoreMaximumRate,finalShoreCoverage,1.0);
    // End shore source attribution. Only the opt-in diagnostic recomputes residence.
)HLSL";
	if (debug && strcmp(debug, "foam") == 0) hlsl += "current.rgb = float3(historyFoam.x,hullEffects.x,historyFoam.y*historyFoam.x);\n";
	if (debug && strcmp(debug, "vessel") == 0) hlsl += "current.rgb = float3(max(0.0,-spectral.vesselHeight),max(0.0,spectral.vesselHeight),spectral.vesselCrest)*fftWeight;\n";
	if (debug && strcmp(debug, "pressure") == 0) hlsl += "current.rgb = fftPressureDebug(spectral,fftWeight,fftDamping,generatedFoam);\n";
	if (debug && strcmp(debug, "resolved-normal") == 0) hlsl += "current.rgb = resolvedNormal*0.5+0.5;\n";
	if (debug && strcmp(debug, "lighting-normal") == 0)
		hlsl += "current = float4(resolvedNormal*0.5+0.5,unresolvedSlopeVariance);\n";
	if (debug && strcmp(debug, "roughness") == 0) hlsl += "current.rgb = float3(roughness,environmentRoughness,sqrt(unresolvedSlopeVariance));\n";
	if (debug && strcmp(debug, "pressure-retention") == 0) hlsl += "current.rgb = fftPressureRetentionDebug(spectral,fftWeight,fftDamping,generatedFoam);\n";
	if (waveHeading && !river && !cleanMain) {
		const std::string before = "    float3 wave = lerp(legacyWave, oceanWave, offshore);";
		const size_t at = hlsl.find(before);
		if (at != std::string::npos)
			hlsl.insert(at, R"HLSL(    float3 localAnalyticGain=float3(1,0,0);
    if(analyticRemainder)localAnalyticGain=fftLocalResidualGain(wavePosition);
    [branch] if(any(localAnalyticGain!=float3(1,0,0))) {
        legacyWave=fftLocalAnalyticWave(legacyWave,localAnalyticGain);
        oceanWave=fftLocalAnalyticWave(oceanWave,localAnalyticGain);
        oceanSwell.xyz=fftLocalAnalyticWave(oceanSwell.xyz,localAnalyticGain);
        // Curvature deliberately excludes amplitude-envelope derivatives, as
        // the existing incident-crest foam model excludes damping footprints.
        oceanSwell.w*=localAnalyticGain.x;
        shoreRippleSlope*=localAnalyticGain.x;
        if(any(localAnalyticGain.yz!=0.0))
            shoreRippleSlope+=fftLocalShoreRippleHeight(wavePosition,time)*localAnalyticGain.yz;
    }
)HLSL");
		const std::string coast = "        slope+=coastalCorrection.yz;meshCorrection+=coastalCorrection.x;";
		const size_t coastAt = hlsl.find(coast);
		if (coastAt != std::string::npos)
			hlsl.insert(coastAt,
				"        coastalCorrection=fftLocalAnalyticWave(coastalCorrection,localAnalyticGain);\n");
		const std::string energy = "0.045*(1.0-rippleResolution*rippleResolution)*offshore*(1.0-fftWeight)";
		const size_t energyAt = hlsl.find(energy);
		if (energyAt != std::string::npos)
			hlsl.insert(energyAt + energy.size(), "*localAnalyticGain.x*localAnalyticGain.x");
	}
	// Diagnostics evaluate old and current rules at the same fragment/phase/snapshot.
	// No extra code is emitted for normal water or any unrelated debug mode.
	if (debug && (strcmp(debug,"footprint")==0 || strcmp(debug,"footprint-path")==0 ||
		strcmp(debug,"footprint-colour")==0 || strcmp(debug,"footprint-reasons")==0 || strcmp(debug,"footprint-overlay")==0)) {
		hlsl += R"HLSL(
float2 auditOrigin=waterScenePixel(input.Position.xy);
float2 auditCandidate=waterScenePixel(input.Position.xy+refractionPixels);
float3 auditOriginalBottom=bottomPosition(input.Position.xy,world,baseLevel);
float3 auditOldHit=bottomPosition(auditCandidate,world,baseLevel);
// Exact previous M4B/M4A nearest-only selection, including its terrain fallback policy.
float auditOldAccepted=step(auditOldHit.z,min(world.z,opticalWorld.z)-0.08)
    *step(0.0,min(dot(auditOldHit-world,-view),dot(auditOldHit-opticalWorld,-view)));
float2 auditOldPixel=lerp(auditOrigin,auditCandidate,auditOldAccepted);
float3 auditOldBottom=lerp(auditOriginalBottom,auditOldHit,auditOldAccepted);
float auditOriginalDepth=Texture6.SampleLevel(Sampler6,
    waterScenePixel(floor(input.Position.xy)+0.5)*SceneParameters.yz,0).r;
float auditOriginalRealHit=(SceneParameters.w>0.5 && auditOriginalDepth>=0.0 && auditOriginalDepth<0.999999)?1.0:0.0;
float auditNewPath=length(refractedScene.bottom-opticalWorld);
float auditOldPath=length(auditOldBottom-opticalWorld);
)HLSL";
		if(strcmp(debug,"footprint-overlay")==0)
			hlsl += "current.rgb=lerp(current.rgb,float3(1,0,1),0.7*auditOldAccepted*(1.0-refractedScene.accepted));\n";
		if(strcmp(debug,"footprint")==0)
			hlsl += "current.rgb=float3(refractedScene.accepted,auditOldAccepted,auditOriginalRealHit);\n";
		if(strcmp(debug,"footprint-path")==0)
			hlsl += "current.rgb=float3(saturate((auditNewPath-auditOldPath)/16.0),saturate((auditOldPath-auditNewPath)/16.0),1.0-auditOriginalRealHit);\n";
		if(strcmp(debug,"footprint-colour")==0)
			hlsl += "float3 auditOldColour=Texture5.SampleLevel(Sampler5,auditOldPixel*SceneParameters.yz,0).rgb;\n"
				"current.rgb=saturate(abs(refractedScene.colour-auditOldColour)*4.0);\n";
		if(strcmp(debug,"footprint-reasons")==0) {
			hlsl += R"HLSL(
// Classify every positive-weight tap. R=unavailable/clear/invalid depth,
// G=not below one/both water surfaces, B=not behind one/both forward planes.
// Multiple channels may be set; they are causes present, not a guessed primary cause.
float3 auditReasons=float3(SceneParameters.w>0.5?0.0:1.0,0,0);
if(SceneParameters.w>0.5) {
    float2 auditLower=floor(auditCandidate-0.5)+0.5;
    float2 auditFraction=frac(auditCandidate-0.5);
    float4 auditWeights=float4((1-auditFraction.x)*(1-auditFraction.y),
        auditFraction.x*(1-auditFraction.y),(1-auditFraction.x)*auditFraction.y,
        auditFraction.x*auditFraction.y);
    [unroll] for(int auditTap=0;auditTap<4;++auditTap) {
        [branch] if(auditWeights[auditTap]>0.0) {
            float2 auditTexel=waterScenePixel(auditLower+float2(auditTap&1,(auditTap>>1)&1));
            float auditDepth=Texture6.SampleLevel(Sampler6,auditTexel*SceneParameters.yz,0).r;
            if(!(auditDepth>=0.0 && auditDepth<0.999999)) auditReasons.r=1.0;
            else {
                float3 auditHit=scenePosition(auditTexel,auditDepth);
                if(!(auditHit.z<=min(world.z,opticalWorld.z)-0.08)) auditReasons.g=1.0;
                if(!(dot(auditHit-world,-view)>=0.0 && dot(auditHit-opticalWorld,-view)>=0.0)) auditReasons.b=1.0;
            }
        }
    }
}
current.rgb=auditReasons;
)HLSL";
		}
	}
    // A/B experiment only: omit inactive scaffolding so the default HLSL keeps its frozen contract.
    if (!(WaterFftSampling::OneMediumWindEnabled() && waveHeading && !river)) {
        const std::string gate="#if WATER_ONE_MEDIUM\n";
        for (size_t begin=hlsl.find(gate);begin!=std::string::npos;begin=hlsl.find(gate)) {
            const size_t end=hlsl.find("#endif\n",begin),alternate=hlsl.find("#else\n",begin);
            const std::string fallback=alternate<end?hlsl.substr(alternate+6,end-alternate-6):"";
            hlsl.replace(begin,end+7-begin,fallback);
        }
        const auto replace=[&](const std::string &from,const std::string &to) {
            for(size_t at=hlsl.find(from);at!=std::string::npos;at=hlsl.find(from,at+to.size()))
                hlsl.replace(at,from.size(),to);
        };
        replace("#define WATER_ONE_MEDIUM 0\n","");
        replace("    float waveModel = offshore;\n","");replace("waveModel","offshore");
        replace("    // A/B experiment only: the cached D and its exact bilinear world gradient.\n","");
        replace("    float mediumDepth=40.0,mediumBreakFoam=0.0;\n    float3 mediumBandGains=1.0;\n","");
        const char *depthFix=getenv("ZH_WATER_DEPTH_FIX");
        if (!depthFix || strcmp(depthFix,"blur")!=0) {
            replace("float waveTerrainHeight(float2 p) { return terrainHeight(p); }\n","");
            replace("baseLevel-waveTerrainHeight(world.xy)","baseLevel-surfaceTerrainHeight");
        }
        // New diagnostics still compile in default mode, with neutral inactive values.
        if (visualDebugOption && (strcmp(visualDebugOption,"medium-depth")==0
            || strcmp(visualDebugOption,"band-gains")==0 || strcmp(visualDebugOption,"break-foam")==0)) {
            replace("(mediumDepth/40.0).xxx","float3(1,1,1)");replace("mediumBandGains","float3(1,1,1)");
            replace("mediumBreakFoam.xxx","float3(0,0,0)");
        }
    }
    // A/B experiment only: ZH_WATER_ALIVE=1 makes wave motion visible outside the sun glint. Applied as
    // text replacements so the default source is untouched; each anchor must exist exactly once.
    const char *aliveOption = getenv("ZH_WATER_ALIVE");
    if (aliveOption && strcmp(aliveOption, "1") == 0) {
        // Tunables for the sweep: ZH_WATER_ALIVE_WIDE="intensity,roughness", ZH_WATER_ALIVE_SKY="sun,horizon",
        // ZH_WATER_ALIVE_BED="scale,offset" (cosmetic refraction depth), ZH_WATER_ALIVE_BANK (bank fresnel floor).
        float wideGain=0.6f,wideRough=0.55f,skySun=1.2f,skyHorizon=0.5f,bedScale=2.5f,bedOffset=3.0f,bankFloor=0.8f;
        if (const char *v=getenv("ZH_WATER_ALIVE_WIDE")) sscanf(v,"%f,%f",&wideGain,&wideRough);
        if (const char *v=getenv("ZH_WATER_ALIVE_SKY")) sscanf(v,"%f,%f",&skySun,&skyHorizon);
        if (const char *v=getenv("ZH_WATER_ALIVE_BED")) sscanf(v,"%f,%f",&bedScale,&bedOffset);
        if (const char *v=getenv("ZH_WATER_ALIVE_BANK")) sscanf(v,"%f",&bankFloor);
        const auto num=[](float value) { char text[32]; snprintf(text,sizeof(text),"%.4f",value); return std::string(text); };
        const auto once = [&](const std::string &from, const std::string &to) {
            const size_t at = hlsl.find(from);
            if (at == std::string::npos || hlsl.find(from, at + 1) != std::string::npos) {
                fprintf(stderr, "ZH_WATER_ALIVE: anchor not found exactly once: %s\n", from.c_str());
                return;
            }
            hlsl.replace(at, from.size(), to);
        };
        // Shallow banks keep most of their reflection instead of 35%.
        once("lerp(lerp(0.35, 1.0, smoothstep(3.0, 18.0, depth)), 1.0, offshore)",
            "lerp(lerp("+num(bankFloor)+", 1.0, smoothstep(3.0, 18.0, depth)), 1.0, offshore)");
        // A wide, faint second lobe: the glint thins out into scattered facets instead of ending at an edge.
        once("    highlight = highlight / (1.0 + highlight * 0.6);\n",
            "    highlight = highlight / (1.0 + highlight * 0.6);\n"
            "    {\n"
            "        float wideA2 = pow("+num(wideRough)+", 4.0);\n"
            "        float wideDen = nDotH*nDotH*(wideA2-1.0)+1.0;\n"
            "        float wideD = wideA2/max(3.14159265*wideDen*wideDen, 0.0000001);\n"
            "        float wideK = "+num(wideRough)+"*"+num(wideRough)+"*0.5;\n"
            "        float wideM = (nDotV/(nDotV*(1.0-wideK)+wideK))*(nDotL/max(nDotL*(1.0-wideK)+wideK, 0.0001));\n"
            "        float3 wide = waterLinear(SunColour.rgb)*"+num(wideGain)+"*(wideD*wideM*sunFresnel*sunVisible/max(4.0*nDotV, 0.001));\n"
            "        highlight += wide/(1.0+wide);\n"
            "    }\n");
        // The sky is brighter toward the sun and the horizon, so every ripple's tilt changes what it reflects.
        once("    if(offshore>0.0) skyRadiance=lerp(skyRadiance,oceanEnvironment(reflectedRay,light,daylight,environmentRoughness),offshore);\n",
            "    if(offshore>0.0) skyRadiance=lerp(skyRadiance,oceanEnvironment(reflectedRay,light,daylight,environmentRoughness),offshore);\n"
            "    skyRadiance *= 1.0 + "+num(skySun)+"*pow(saturate(dot(reflectedRay, light)), 3.0) + "+num(skyHorizon)+"*pow(1.0-saturate(reflectedRay.z), 2.0);\n");
        // Thin map water: a far seabed reconstructed from depth loses more precision than the water is
        // deep, so every refracted sample fails and the bed stops moving at a camera-distance edge.
        // ZH_WATER_REFRACT_TOL scales an allowance with camera distance (0 keeps the original test).
        float refractTolerance = 0.0f;
        if (const char *v = getenv("ZH_WATER_REFRACT_TOL")) sscanf(v, "%f", &refractTolerance);
        if (refractTolerance > 0.0f)
            once("    return hit.z <= min(world.z, opticalWorld.z) - 0.08\n",
                "    return hit.z <= min(world.z, opticalWorld.z) - 0.08 + "+num(refractTolerance)
                +"*length(CameraPosition.xyz - world)\n");
        // The refraction offset is in pixels: far away a few pixels span more ground than the water is
        // deep, so a sample shifted toward the camera fails the forward-plane test although it is under
        // water. ZH_WATER_REFRACT_FORWARD=0 keeps only the underwater test.
        if (const char *v = getenv("ZH_WATER_REFRACT_FORWARD"); v && strcmp(v, "0") == 0)
            once("        && dot(hit-world, -view) >= 0.0 && dot(hit-opticalWorld, -view) >= 0.0;\n", "        ;\n");
        // ZH_WATER_FFT_LOD_BIAS="swell,medium,fine": shift the FFT shading mip choice, so a negative fine
        // bias keeps animated ripples further from the camera instead of averaging them into roughness.
        if (const char *v = getenv("ZH_WATER_FFT_LOD_BIAS")) {
            float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;
            if (sscanf(v, "%f,%f,%f", &b0, &b1, &b2) == 3)
                once("    return clamp(log2(max(texels,float3(1,1,1))),0.0,8.0);\n",
                    "    return clamp(log2(max(texels,float3(1,1,1)))+float3("+num(b0)+","+num(b1)+","+num(b2)+"),0.0,8.0);\n");
        }
        // The seabed shifts with the waves as if the water were deeper; it still fades out at the shoreline.
        once("    refractionPixels = waterRefractionPixels(opticalDepth, view, normal, dx, dy);\n",
            "    refractionPixels = waterRefractionPixels(opticalDepth*"+num(bedScale)+"+"+num(bedOffset)+", view, normal, dx, dy)*smoothstep(0.15, 2.5, opticalDepth);\n");
    }
    // A/B experiment only: ZH_WATER_GLITTER="gain,spread,density,rate,cell" adds sparse sun twinkles whose
    // chance falls off gently with the tilt a ripple needs to reflect the sun, so the glitter thins out
    // instead of ending at an edge. ZH_WATER_FOAM_TEX="scale,contrast" breaks the depth-limited breaking
    // foam band up with drifting noise. Text-inserted only when set; anchors must exist exactly once.
    {
        const char *glitterOption = getenv("ZH_WATER_GLITTER");
        const char *foamTexOption = getenv("ZH_WATER_FOAM_TEX");
        const auto onceAt = [&](const std::string &from, const std::string &to, bool after) {
            const size_t at = hlsl.find(from);
            if (at == std::string::npos || hlsl.find(from, at + 1) != std::string::npos) {
                fprintf(stderr, "ZH_WATER_GLITTER/FOAM_TEX: anchor not found exactly once: %s\n", from.c_str());
                return;
            }
            hlsl.insert(after ? at + from.size() : at, to);
        };
        const auto fmt = [](float value) { char text[32]; snprintf(text, sizeof(text), "%.4f", value); return std::string(text); };
        if (glitterOption || foamTexOption)
            onceAt("float4 main(Input input) : SV_Target\n",
                "uint aliveHash(uint3 v) {\n"
                "    v = v*1664525u + 1013904223u;\n"
                "    v.x += v.y*v.z; v.y += v.z*v.x; v.z += v.x*v.y;\n"
                "    v ^= v >> 16u;\n"
                "    v.x += v.y*v.z; v.y += v.z*v.x; v.z += v.x*v.y;\n"
                "    return v.x;\n"
                "}\n"
                "float aliveRand(int3 c) { return float(aliveHash(uint3(c)) & 0xffffffu)/16777215.0; }\n"
                "float aliveNoise(float2 p) {\n"
                "    float2 i = floor(p), f = frac(p), u = f*f*(3.0-2.0*f);\n"
                "    int2 c = int2(i);\n"
                "    float a = aliveRand(int3(c, 7)), b = aliveRand(int3(c+int2(1,0), 7));\n"
                "    float e = aliveRand(int3(c+int2(0,1), 7)), d = aliveRand(int3(c+int2(1,1), 7));\n"
                "    return lerp(lerp(a, b, u.x), lerp(e, d, u.x), u.y);\n"
                "}\n", false);
        if (glitterOption) {
            float gain = 1.2f, spread = 0.12f, density = 0.35f, rate = 5.0f, cell = 1.5f;
            sscanf(glitterOption, "%f,%f,%f,%f,%f", &gain, &spread, &density, &rate, &cell);
            onceAt("    float daylight = saturate(max(max(SunColour.r, SunColour.g), SunColour.b));\n",
                "    {\n"
                "        float glCell = clamp(max(length(dx), length(dy))*" + fmt(cell) + ", 0.6, 8.0);\n"
                "        int2 glId = int2(floor(world.xy/glCell));\n"
                "        float glPhase = aliveRand(int3(glId, 3))*16.0;\n"
                "        float glClock = time*" + fmt(rate) + " + glPhase;\n"
                "        int glSlot = int(floor(glClock));\n"
                "        float glHash = aliveRand(int3(glId.x*7 + glSlot, glId.y*13 - glSlot*3, 11));\n"
                "        float glQ = acos(saturate(nDotH))/" + fmt(spread) + ";\n"
                "        float glP = " + fmt(density) + "/((1.0+glQ*glQ)*(1.0+glQ*glQ));\n"
                "        float glEnv = sin(3.14159265*frac(glClock))*step(glHash, glP);\n"
                "        float3 glLight = waterLinear(SunColour.rgb)*" + fmt(gain) + "*glEnv*sunVisible*daylight*smoothstep(0.2, 1.5, depth);\n"
                "        highlight += glLight/(1.0+glLight);\n"
                "    }\n", true);
        }
        if (foamTexOption) {
            float scale = 1.0f, contrast = 2.2f;
            sscanf(foamTexOption, "%f,%f", &scale, &contrast);
            const std::string from = "    foam=max(foam,mediumBreakFoam*0.65);\n    foamWithoutShore=max(foamWithoutShore,mediumBreakFoam*0.65);\n";
            const size_t at = hlsl.find(from);
            if (at == std::string::npos || hlsl.find(from, at + 1) != std::string::npos)
                fprintf(stderr, "ZH_WATER_FOAM_TEX: anchor not found exactly once\n");
            else
                hlsl.replace(at, from.size(),
                    "    {\n"
                    // Isotropic world-space noise: rotating absolute world coordinates by a per-pixel direction
                    // turned tiny direction changes into large lookup shifts (marble stripes).
                    "        float2 bfQ = world.xy/" + fmt(scale) + ";\n"
                    "        float bfNoise = aliveNoise(bfQ/20.0 + float2(0.05, 0.13)*time)*0.6\n"
                    "            + aliveNoise(bfQ/7.0 - float2(0.09, 0.21)*time)*0.4;\n"
                    "        float bfCore = saturate(mediumBreakFoam);\n"
                    "        float bfLace = smoothstep(0.5 - 0.25/" + fmt(contrast) + ", 0.5 + 0.25/" + fmt(contrast) + ", bfNoise);\n"
                    "        float bf = bfLace*smoothstep(0.0, 0.6, bfCore)*0.85;\n"
                    "        foam = max(foam, bf);\n"
                    "        foamWithoutShore = max(foamWithoutShore, bf);\n"
                    "    }\n");
        }
    }
    // A/B experiment only: ZH_WATER_FACET="gain,scale" is deliberately non-physical facet shading: each
    // ripple is a little lighter where it tilts toward the sun's side and darker away from it, everywhere,
    // independent of the reflection geometry. Same text-replacement rules as ZH_WATER_ALIVE.
    if (const char *facetOption = getenv("ZH_WATER_FACET")) {
        float facetGain = 0.0f, facetScale = 4.0f;
        sscanf(facetOption, "%f,%f", &facetGain, &facetScale);
        const std::string from = "    float3 surface = lerp(body, reflection, visibleFresnel) + highlight;\n";
        const size_t at = hlsl.find(from);
        if (facetGain > 0.0f && at != std::string::npos && hlsl.find(from, at + 1) == std::string::npos) {
            char block[512];
            snprintf(block, sizeof(block),
                "    {\n"
                "        float2 facetLight = normalize(light.xy + float2(0.00001, 0.0));\n"
                "        float facet = clamp(dot(resolvedNormal.xy, facetLight)*%.4f, -1.0, 1.0);\n"
                "        surface *= 1.0 + %.4f*facet*daylight;\n"
                "    }\n", facetScale, facetGain);
            hlsl.insert(at + from.size(), block);
        } else if (facetGain > 0.0f) {
            fprintf(stderr, "ZH_WATER_FACET: anchor not found exactly once\n");
        }
    }
    // A/B experiment only: shared/clean modes replace incident-wave composition on the main level.
    // Applied after the existing A/B switches so their exact replacement anchors survive.
    if((WaterFftSampling::SharedEnabled() || WaterCleanSpectrum::Enabled()) && waveHeading && !river) {
        const auto replace=[&](const std::string &from,const std::string &to) {
            for(size_t at=hlsl.find(from);at!=std::string::npos;at=hlsl.find(from,at+to.size()))
                hlsl.replace(at,from.size(),to);
        };
        replace("    float2 shoreRippleSlope=0;",
            std::string("    if(mediumDepthField.w>0.5) {analyticRemainder=false;waveModel=1.0;}\n")
            +(WaterFftSampling::WindRequested()?"":"    else waveModel=offshore;\n")+"    float2 shoreRippleSlope=0;");
        replace("    float4 oceanSurface = waterOceanSurface(wavePosition,time,oceanSwell,analyticRemainder);",
            "    float4 oceanSurface=0;oceanSwell=0;\n    if(mediumDepthField.w<0.5)oceanSurface=waterOceanSurface(wavePosition,time,oceanSwell,analyticRemainder);");
        replace("if (mediumDepthField.w>0.5) localTerrain=mediumBandGains.z;",
            "if (mediumDepthField.w>0.5) localTerrain=1.0;");
        replace("&& offshore==0.0 && opticalContext.a>0.0", "&& mediumDepthField.w<0.5 && offshore==0.0 && opticalContext.a>0.0");
        replace("mediumBreakFoam=spectral.mediumBreakFoam*", "mediumBreakFoam=(mediumDepthField.w>0.5?0.0:spectral.mediumBreakFoam)*");
        // A/B experiment only: the forward-plane fix applies only on the shared elevation.
        replace("float3 view, out float3 hit)","float3 view, bool sharedWater, out float3 hit)");
        replace("float baseLevel, float3 originalBottom)","float baseLevel, float3 originalBottom, bool sharedWater)");
        replace("world, opticalWorld, view, nearestHit)","world, opticalWorld, view, sharedWater, nearestHit)");
        replace("world, opticalWorld, view, neighbourHit)","world, opticalWorld, view, sharedWater, neighbourHit)");
        replace("world, opticalWorld, view, baseLevel, bottom);","world, opticalWorld, view, baseLevel, bottom, mediumDepthField.w>0.5);");
        replace("        && dot(hit-world, -view) >= 0.0 && dot(hit-opticalWorld, -view) >= 0.0;\n",
            "        && (sharedWater || (dot(hit-world, -view) >= 0.0 && dot(hit-opticalWorld, -view) >= 0.0));\n");
    }

    // A/B experiment only: clean shading is applied after all pre-existing replacement switches.
    // Their anchors remain available; FOAM_TEX deliberately sees zero painted breaking here.
    if(WaterCleanSpectrum::Enabled() && waveHeading && !river) {
        const auto replace=[&](const std::string &from,const std::string &to) {
            for(size_t at=hlsl.find(from);at!=std::string::npos;at=hlsl.find(from,at+to.size()))
                hlsl.replace(at,from.size(),to);
        };
        // One immutable context belongs to this evaluation position. Reflected positions build their own.
        replace("float4 mediumDepthField=fftMediumDepthField(wavePosition);",
            "FftCleanContext cleanContext=fftCleanContext(wavePosition);\n    float4 mediumDepthField=cleanContext.depth;");
        replace("fftSurface(wavePosition,baseLevel,max(length(parameterDx),length(parameterDy)),horizontalScale)",
            "fftSurface(wavePosition,baseLevel,max(length(parameterDx),length(parameterDy)),horizontalScale,cleanContext)");
        if(WaterTuning::Enabled())replace(
            "mediumBandGains=float3(smoothstep(0.0,24.0,mediumDepth),smoothstep(0.0,12.0,mediumDepth),smoothstep(0.0,4.0,mediumDepth));",
            "mediumBandGains=float3(smoothstep(0.0,WaterTuningDepth.x,mediumDepth),smoothstep(0.0,WaterTuningDepth.y,mediumDepth),smoothstep(0.0,WaterTuningDepth.z,mediumDepth));");
        // D is already in both stages' displacement/derivatives; localTerrain cannot add another fade.
        replace("    roughness=modernWaterSurfaceRoughness(roughness,MaterialSurface.y);",R"HLSL(
    // A/B experiment only: GGX alpha^2 receives isotropic unresolved slope variance.
    // Retain the old result on other levels; clean glint=0 disables this transfer only.
    if(mediumDepthField.w>0.5) {
        float cleanBase=clamp(sqrt(0.024+variance*0.24),0.126,0.34);
        cleanBase=lerp(cleanBase,max(cleanBase,0.27),max(hullEffects.y,historyFoam.z)*0.5);
        roughness=pow(min(1.0,pow(cleanBase,4.0)+0.5*fftCleanLook.z*unresolvedSlopeVariance),0.25);
    }
    roughness=modernWaterSurfaceRoughness(roughness,MaterialSurface.y);)HLSL");
        if(!WaterCleanProfile::Get().nosss)replace("    float3 body=WaterOpticalBody(scene,transmission,scatter,caustic,SceneParameters.x);",R"HLSL(
    // A/B experiment only: filtered crest height / local seeded RMS; no time noise or threshold step.
    if(mediumDepthField.w>0.5) {
        float3 localRms=fftCleanRms*mediumBandGains;
        float heightRms=max(length(localRms),0.05);
        float crestColour=smoothstep(0.0,1.8,max(0.0,spectral.shadingDisplacement.z)/heightRms);
        float sunBehind=0.25+0.75*saturate(0.5-2.0*dot(resolvedNormal.xy,light.xy));
        float viewScatter=0.35+0.65*(1.0-saturate(nDotV));
        float amount=fftCleanLook.x*crestColour*sunBehind*viewScatter*daylight*sunVisible
            *fftWeight*fftDamping*(1.0-cageAmount);
        scatter=lerp(scatter,max(scatter*1.25,float3(0.055,0.24,0.16)),amount);
    }
    float3 body=WaterOpticalBody(scene,transmission,scatter,caustic,SceneParameters.x);)HLSL");
        if(!WaterCleanProfile::Get().nofoam)replace("    crestFoam=lerp(crestFoam,fftFoam,fftWeight);",R"HLSL(
    // A/B experiment only: instantaneous Jacobian whitecaps feed the existing crest-foam path.
    if(mediumDepthField.w>0.5) {
        float cleanWidth=0.08+fwidth(spectral.incidentCompression)*0.5;
        fftFoam=(1.0-smoothstep(fftCleanLook.y-cleanWidth,fftCleanLook.y+cleanWidth,spectral.incidentCompression))
            *step(0.00001,fftCleanLook.y)*min(input.Diffuse.r,hullEffects.z)*(1.0-cageAmount)*(0.2+0.8*daylight);
    }
    crestFoam=lerp(crestFoam,fftFoam,fftWeight);)HLSL");
        if(WaterCleanProfile::Get().nofoam)replace("    crestFoam=lerp(crestFoam,fftFoam,fftWeight);","    if(mediumDepthField.w>0.5)fftFoam=0;\n    crestFoam=lerp(crestFoam,fftFoam,fftWeight);");
        if(WaterCleanProfile::Get().nodepth)replace("mediumBandGains=float3(smoothstep(0.0,24.0,mediumDepth),smoothstep(0.0,12.0,mediumDepth),smoothstep(0.0,4.0,mediumDepth));","mediumBandGains=1;");
        if(WaterCleanProfile::Get().nodepth) {
            size_t p=hlsl.find("mediumBandGains=float3(smoothstep(");if(p!=std::string::npos) {size_t e=hlsl.find(';',p);hlsl.replace(p,e-p,"mediumBandGains=1");}
        }
    }
    if(turnFlow) WaterFftSampling::CleanReplace(hlsl,"fftSurface(wavePosition,","fftSurface(turn,wavePosition,");

}

// Rewrite only explicit developer ablations. Full emits exactly the original source;
// geometry, alpha/depth coverage and the appended fog/shroud pipeline stay untouched.
// Fail closed if an edited production section no longer has its expected boundaries.
static bool water_material_profile(std::string &hlsl)
{
    using namespace WaterMaterialProfile;
    const Mode mode=Applied();
    if(mode==Full) return true;
    if(unsigned(mode)>=Count) return false;
    const auto replace=[&](const char *begin,const char *end,const char *replacement) {
        const size_t first=hlsl.find(begin);
        if(first==std::string::npos || hlsl.find(begin,first+1)!=std::string::npos) return false;
        const size_t last=hlsl.find(end,first+strlen(begin));
        if(last==std::string::npos) return false;
        hlsl.replace(first,last-first,replacement);return true;
    };
    switch(mode) {
    case ConstantSurface:
        // Everything after the original raster depth and base sample contributes
        // only radiance. Keep that exact coverage prefix and the original tail.
        return replace("    float3 view = normalize(CameraPosition.xyz - world + float3(0, 0, 0.00001));",
            "    float4 current;","    float3 surface=float3(0.18,0.26,0.32);\n");
    case NoFoamLighting:
        // A fixed radiance retains the existing final foam coverage/layer weights.
        // It deliberately changes lighting and is never an equivalent quality tier.
        return replace("    float foamDiffuse=(0.22+0.78*saturate(dot(normal,light))*sunVisible)",
            "    float4 current;",
            "    float3 profileFoam=float3(0.5,0.5,0.5);\n"
            "    surface=waterDisplay(waterFoamCoastLayer(surface,profileFoam,profileFoam,\n"
            "        profileFoam,foam,vesselFoam,shoreMaterialWeight));\n");
    case NoSkyReflection:
        // Remove reflected sky/planar/SSR evaluation in both clear and foam lobes.
        // Keep reflection producers and captured inputs unchanged in the renderer.
        return replace("    float3 reflectedRay = reflect(-view, environmentNormal);",
            "    // Refraction uses the actual optical depth",
            "    float3 reflection=0.0;\n"
            "    bool pathTraced=WATER_SCENE_REFLECTIONS && MaterialParameters.w>1.5;\n")
            && replace("        float3 foamSky=waterLinear(sky);",
                "        vesselRadiance=waterFoamRoughMaterial",
                "        float3 foamReflection=0.0;\n");
    case NoTerrainShadow:
        return replace("    float sunVisible = terrainSun(world, light)",
            "    float3 highlight =", "    float sunVisible=light_reaching(input.Position);\n");
    case NoSeabedDetail:
        return replace("    float bedHeight = terrainHeight(bottom.xy);",
            "    // Caustics use ","");
    case NoCaustics:
        return replace("    // Caustics use ",
            "    // Absorption follows the underwater view-ray distance",
            "    float caustic=1.0;\n");
    default: return false;
    }
}

// Clean main-level draws have their own shader-cache identity. Remove legacy
// material expressions as source, rather than asking the GPU compiler to infer
// a per-fragment depth-validity predicate. Other draw variants never enter here.
static bool specialize_clean_material(std::string &hlsl)
{
    const auto span=[&](const char *begin,const char *end,const char *replacement) {
        const size_t first=hlsl.find(begin);
        if(first==std::string::npos)return true; // an explicit material profile may omit it
        const size_t last=hlsl.find(end,first+strlen(begin));
        if(last==std::string::npos)return false;
        hlsl.replace(first,last-first,replacement);return true;
    };
    const auto replace=[&](const char *from,const char *to) {WaterFftSampling::CleanReplace(hlsl,from,to);};
    // The projected mesh tapers displacement at shared edges. Clean water
    // has no analytic waves underneath that taper, so keep the full spectrum
    // for lighting and foam while reconstructing the actual tapered height.
    replace("float fftWeight=FftParameters.x*saturate(input.Specular.x);",
        "float meshFftWeight=FftParameters.x*saturate(input.Specular.x);\n    float fftWeight=FftParameters.x;");
    replace("lerp(oldHeight,fittedHeight,fftWeight)", "lerp(oldHeight,fittedHeight,meshFftWeight)");
    replace("lerp(newHeight,cagePhysical.displacement.z,cageAmount),fftWeight)",
        "lerp(newHeight,cagePhysical.displacement.z,cageAmount),meshFftWeight)");
    replace("if(fftWeight>0.0 && TerrainParameters.w", "if(meshFftWeight>0.0 && TerrainParameters.w");
    if(!span("#if WATER_ONE_MEDIUM\n    // One wave model", "    // A/B experiment only: the cached D", ""))return false;
    if(!span("    bool analyticRemainder=", "    FftSurface spectral=",
        "    float2 shoreRippleSlope=0;\n    float4 oceanSwell=0;float3 oceanWave=0,wave=0;\n"))return false;
    if(!span("    float localTerrain = TerrainParameters.w", "    attenuation = lerp(attenuation,", "    float localTerrain=1.0;\n"))return false;
    if(!span("    float ou = ddx(waveModel)", "    float du = ddx(attenuation)", ""))return false;
    if(!span("    float shoreRippleLimit=", "    if(FftParameters.x>0.5) {\n        fftDamping=", "    float shoreRippleLimit=0,shoreRippleWeight=0;\n"))return false;
    if(!span("    if(shoreFoamEnabled &&", "    // At a known hull,", ""))return false;
    if(!span("    float curvature = -oceanSwell.w;", WaterCleanProfile::Get().nofoam?"    if(mediumDepthField.w>0.5)fftFoam=0;":"    // A/B experiment only: instantaneous Jacobian", "    float crestFoam=0,fftFoam=0;\n"))return false;
    if(!span("#if WATER_ONE_MEDIUM\n    // A/B experiment only: phase-locked incoming swell breaking", "    foam = max(foam, crestFoam*0.48);", ""))return false;
    replace("waveModel","1.0");
    replace("mediumDepthField.w","1.0");
    replace("float3 causticWave = waterWave(bottom.xy-light.xy/max(light.z,0.2)*bedDepth, time);",
        "float3 causticWave=float3(0,spectral.derivativeX.z,spectral.derivativeY.z);");
    return true;
}

// Opt-in original-scene-depth attribution. Normal shader text remains unchanged.
static int water_hull_depth_diagnostic()
{
	const char *mode=getenv("ZH_WATER_DEBUG");
	if(mode && strcmp(mode,"contact-depth")==0) return 1;
	if(mode && strcmp(mode,"contact-depth-masks")==0) return 2;
	if(mode && strcmp(mode,"contact-depth-height")==0) return 3;
	return 0;
}

static void write_water_hull_depth_diagnostic(std::string &hlsl)
{
	hlsl+=R"HLSL(
// These are measurements, not new foam emission or a claim of scene object identity.
// Read the original scene pixel once, without bottomPosition's terrain fallback and
// without the later refraction offset. All quantities use actual raster world.xyz.
float hullDepthValid=0.0,hullDepthWetProximity=0.0,hullDepthSupport=0.0,hullDepthRegion=0.0;
float3 hullDepthHit=float3(0,0,0);
if(SceneParameters.w>0.5 && all(isfinite(SceneParameters.yz))
    && all(SceneParameters.yz>0.0) && all(isfinite(world))) {
    float2 hullDepthPixel=waterScenePixel(floor(input.Position.xy)+0.5);
    float hullDepthRaw=Texture6.SampleLevel(Sampler6,hullDepthPixel*SceneParameters.yz,0).r;
    if(isfinite(hullDepthRaw) && hullDepthRaw>=0.0 && hullDepthRaw<0.999999) {
        hullDepthHit=scenePosition(hullDepthPixel,hullDepthRaw);
        if(all(isfinite(hullDepthHit))) {
            hullDepthValid=1.0;
            if(hullDepthHit.z<=world.z && dot(hullDepthHit-world,-view)>=0.0)
                hullDepthWetProximity=saturate(1.0-length(hullDepthHit-world)/8.0);
        }
    }
}
// Known-vessel context is deliberately conservative: the union of the current mean
// and reachable-slab footprints. It is NOT an instantaneous cross-section or hull ID.
// A 12-unit expanded rectangle only bounds diagnostic work/display; it emits no foam.
for(int hullDepthHull=0;hullDepthHull<clamp((int)HullParameters.x,0,8);++hullDepthHull) {
    int hullDepthIndex=hullDepthHull*10;
    float4 hullDepthMean=HullData[hullDepthIndex],hullDepthMeanAxis=HullData[hullDepthIndex+1];
    float4 hullDepthSlab=WaterContactRegister(hullDepthIndex),hullDepthSlabAxis=WaterContactRegister(hullDepthIndex+1);
    if(hullDepthMean.w<3.0 || hullDepthMean.w>12.0 || abs(baseLevel-hullDepthMean.z)>0.1) continue;
    float2 hullDepthMeanDelta=world.xy-hullDepthMean.xy;
    float2 hullDepthMeanLocal=float2(dot(hullDepthMeanDelta,hullDepthMeanAxis.xy),
        dot(hullDepthMeanDelta,float2(-hullDepthMeanAxis.y,hullDepthMeanAxis.x)));
    float2 hullDepthSlabDelta=world.xy-hullDepthSlab.xy;
    float2 hullDepthSlabLocal=float2(dot(hullDepthSlabDelta,hullDepthSlabAxis.xy),
        dot(hullDepthSlabDelta,float2(-hullDepthSlabAxis.y,hullDepthSlabAxis.x)));
    bool hullDepthSlabValid=hullDepthSlab.w>=3.0 && hullDepthSlab.w<=12.0 && abs(baseLevel-hullDepthSlab.z)<=0.1;
    bool hullDepthInMean=all(abs(hullDepthMeanLocal)<hullDepthMeanAxis.zw+12.0);
    bool hullDepthInSlab=hullDepthSlabValid && all(abs(hullDepthSlabLocal)<hullDepthSlabAxis.zw+12.0);
    if(!hullDepthInMean && !hullDepthInSlab) continue;
    hullDepthRegion=1.0;
    if(hullDepthValid>0.5) {
        float2 hullDepthMeanHitDelta=hullDepthHit.xy-hullDepthMean.xy;
        float2 hullDepthMeanHit=float2(dot(hullDepthMeanHitDelta,hullDepthMeanAxis.xy),
            dot(hullDepthMeanHitDelta,float2(-hullDepthMeanAxis.y,hullDepthMeanAxis.x)));
        float hullDepthDistance=WaterHullSignedDistance(hullDepthMeanHit,hullDepthIndex,(int)hullDepthMean.w);
        if(hullDepthSlabValid) {
            float2 hullDepthSlabHitDelta=hullDepthHit.xy-hullDepthSlab.xy;
            float2 hullDepthSlabHit=float2(dot(hullDepthSlabHitDelta,hullDepthSlabAxis.xy),
                dot(hullDepthSlabHitDelta,float2(-hullDepthSlabAxis.y,hullDepthSlabAxis.x)));
            hullDepthDistance=min(hullDepthDistance,WaterContactDistance(hullDepthSlabHit,hullDepthIndex,(int)hullDepthSlab.w));
        }
        hullDepthSupport=max(hullDepthSupport,1.0-smoothstep(0.0,4.0,max(hullDepthDistance,0.0)));
    }
}
// Separate likely bed hits from a surface standing above/below terrain. This is an
// attribution heuristic: submerged rocks/other objects can pass it, so it is not ID.
float hullDepthOffTerrain=0.0;
if(hullDepthValid>0.5 && TerrainParameters.w>0.5) {
    float hullDepthTerrain=terrainHeight(hullDepthHit.xy);
    if(isfinite(hullDepthTerrain))
        hullDepthOffTerrain=smoothstep(0.5,1.5,abs(hullDepthHit.z-hullDepthTerrain));
}
float hullDepthKnownConfidence=hullDepthRegion*hullDepthSupport*hullDepthOffTerrain;
float hullDepthCandidate=hullDepthWetProximity*hullDepthKnownConfidence;
)HLSL";
}

static void finish_water_hull_depth_diagnostic(std::string &hlsl,int mode)
{
	// Normal fog/alpha test has already executed. Encode raw measurements afterwards,
	// opaque for byte attribution, without changing ordinary clipping or any normal mode.
	if(mode==1) hlsl+=R"HLSL(
// R: original finite real scene hit in the selected known-hull diagnostic region.
// G: behind/below-water hit proximity, max(0,1-worldRayGap/8), in that region.
// B: same hit agrees with conservative hull footprint and is separated from terrain.
current=float4(hullDepthRegion*hullDepthValid,hullDepthRegion*hullDepthWetProximity,
    hullDepthKnownConfidence,1.0);
)HLSL";
	else if(mode==2) hlsl+=R"HLSL(
// R: G*B from contact-depth (a possible visible contact, NOT emitted foam).
// G: that candidate after the old generic-rim mean-hull suppression.
// B: that candidate after the old vessel-foam mean-solid mask, independently of G.
current=float4(hullDepthCandidate,hullDepthCandidate*lerp(1.0,hullEffects.z,offshore),
    hullDepthCandidate*smoothstep(0.0,0.006,hullEffects.z),1.0);
)HLSL";
	else hlsl+=R"HLSL(
// R/G: actual raster-water / original valid scene-hit height relative to mean level,
// each encoded saturate(0.5+0.5*(z-baseLevel)/fftVerticalBound). Endpoints are censored.
// B: the same wet, near-surface, footprint/nonterrain candidate from the other modes.
// Invalid original hits have G=0; outside the known-hull display region RGB is zero.
current=float4(hullDepthRegion*saturate(0.5+0.5*(world.z-baseLevel)/fftVerticalBound),
    hullDepthRegion*hullDepthValid*saturate(0.5+0.5*(hullDepthHit.z-baseLevel)/fftVerticalBound),
    hullDepthCandidate,1.0);
)HLSL";
}

bool EngineShader_Pixel_Program(EngineShaderProgram program,
	const PixelPipelineDescription & pipeline, std::string & hlsl, CombinerShaderTarget target,
	bool waterOpenSea, bool waterCleanMain, bool waterRayFilter, bool aircraftRipples, bool inactiveWaterLevel)
{
	// SDL ground programs share the Windows sun and smoke filters. Water keeps its own path.
	if (target == COMBINER_SHADER_TARGET_D3D9) {
		hlsl.clear();
		return false;
	}
	const bool modern_water = EngineShader_Is_Modern_Water(program);
	if (target == COMBINER_SHADER_TARGET_SDL3_GPU) {
#if ZH_VULKAN_WATER
		if (program == ENGINE_SHADER_WATER_TRAPEZOID || program == ENGINE_SHADER_WATER_RIVER) {
			write_modern_water(hlsl, program == ENGINE_SHADER_WATER_RIVER, WaterPerformanceSettings::Applied(),
				WaterFftSampling::Enabled(), waterOpenSea && program == ENGINE_SHADER_WATER_TRAPEZOID,true,
                waterCleanMain && WaterCleanSpectrum::Enabled() && WaterFftSampling::Enabled() && program==ENGINE_SHADER_WATER_TRAPEZOID,
				waterRayFilter,true,true,aircraftRipples,true,inactiveWaterLevel);
			if (!water_material_profile(hlsl)) return false;
			const int hullDepthDiagnostic=water_hull_depth_diagnostic();
			if(hullDepthDiagnostic) write_water_hull_depth_diagnostic(hlsl);
			if (!CombinerShader_Append_Pixel_Pipeline(pipeline, hlsl)) return false;
			if(hullDepthDiagnostic) finish_water_hull_depth_diagnostic(hlsl,hullDepthDiagnostic);
			const bool visualContact=WaterHullVisual::Enabled();
			const char *waterDebug=getenv("ZH_WATER_DEBUG");
			if(WaterBowLift::Enabled() && waterDebug && strcmp(waterDebug,"bow-retention")==0)
				hlsl += "// Encode raw bow measurements after ordinary clipping/fog/alpha test.\n"
					"current=float4(fftBowRetentionDebug(spectral,fftWeight,saturate(input.Specular.y),fftDamping),1.0);\n";
			if(visualContact && waterDebug && strcmp(waterDebug,"contact-mesh")==0)
				hlsl += "// Raw actual-height source, combined fresh source, and final material coverage.\ncurrent=float4(meshHullEffects.x,freshFoam,vesselFoam,1.0);\n";
			if(visualContact && waterDebug && strcmp(waterDebug,"contact-mesh-alpha")==0)
				hlsl += "// Raw actual-height source, final material coverage, and original compositing alpha.\ncurrent=float4(meshHullEffects.x,vesselFoam,current.a,1.0);\n";
			if(visualContact && waterDebug && strcmp(waterDebug,"contact-material")==0)
				hlsl += "// Lit vessel material before coverage and legacy fog/shroud composition.\ncurrent=float4(waterDisplay(vesselRadiance),1.0);\n";
			if(visualContact && waterDebug && strcmp(waterDebug,"contact-lighting")==0)
				hlsl += "// Surface sun cosine, actual direct-light visibility, and original fog visibility.\ncurrent=float4(saturate(dot(normal,light)),sunVisible*FoamFillLights[0].w,saturate(input.Fog),1.0);\n";
			if(waterDebug && strcmp(waterDebug,"shadow-sources")==0)
				hlsl += "// Separate terrain-height ray visibility, mapped sun/smoke visibility, and their combined direct-light visibility.\ncurrent=float4(terrainSun(world,light),light_reaching(input.Position),sunVisible,1.0);\n";
			if(visualContact && waterDebug &&
				(strcmp(waterDebug,"contact-mesh-query")==0 || strcmp(waterDebug,"contact-mesh-sources")==0)) {
				// Evaluate and encode after the ordinary pipeline; no diagnostic changes normal water.
				hlsl += strcmp(waterDebug,"contact-mesh-query")==0
					? "current=oceanMeshHullDiagnostic(world,baseLevel,time,offshore,hullWave,footprint,waveImpact,0);\n"
					: "current=oceanMeshHullDiagnostic(world,baseLevel,time,offshore,hullWave,footprint,waveImpact,1);\n";
			}
            if(program==ENGINE_SHADER_WATER_TRAPEZOID && WaterCleanSpectrum::Enabled() && WaterFftSampling::Enabled()
                && waterDebug && strcmp(waterDebug,"clean-shore")==0)
                hlsl+=WaterCleanShore::Enabled()
                    ? "// Display-space shore diagnostic after lighting, tone mapping, fog and shroud.\ncurrent=float4(fftShoreDebug(cleanContext.tiles)*mediumDepthField.w,1);\n"
                    : "current=float4(0,0,0,1);\n";
			hlsl += "    return current;\n}\n";
            if(waterCleanMain && WaterCleanSpectrum::Enabled() && WaterFftSampling::Enabled() && program==ENGINE_SHADER_WATER_TRAPEZOID
                && !specialize_clean_material(hlsl))return false;
			return SDL3_Shader_Retarget(hlsl, false);
		}
#endif // ZH_VULKAN_WATER
		return write_engine_pixel_program(program, pipeline, hlsl, target)
			&& SDL3_Shader_Retarget(hlsl, false);
	}
	// Direct3D 11 draws the Modern water from the same text, bound by dx11water.cpp.  The Classic
	// style registers the classic names, whose transcription is the one this target always wrote.
	if (modern_water) {
		write_modern_water(hlsl, program == ENGINE_SHADER_WATER_RIVER);
		if (!CombinerShader_Append_Pixel_Pipeline(pipeline, hlsl)) return false;
		hlsl += "    return current;\n}\n";
		return true;
	}
	return write_engine_pixel_program(program, pipeline, hlsl, target);
}

static bool write_engine_pixel_program(EngineShaderProgram program,
	const PixelPipelineDescription & pipeline, std::string & hlsl, CombinerShaderTarget target)
{
	hlsl.clear();

	const bool sdl = target == COMBINER_SHADER_TARGET_SDL3_GPU;
	const bool volumetric = !sdl || EngineShader_Uses_Extended_Pixel_Constants(program);
	const EngineShaderEntry * entry = entry_for(program);
	if (entry != NULL && entry->Opening != NULL) {
		write_multiply_chain(hlsl, *entry, pipeline, volumetric, sdl);
	}
	else if (program == ENGINE_SHADER_WATER_TRAPEZOID || program == ENGINE_SHADER_WATER_CLASSIC_TRAPEZOID) {
		write_trapezoid_water(hlsl);
	}
	else if (program == ENGINE_SHADER_WATER_RIVER || program == ENGINE_SHADER_WATER_CLASSIC_RIVER) {
		write_river_water(hlsl);
	}
	else if (program == ENGINE_SHADER_WATER_REFLECTION) {
		write_water_reflection(hlsl);
	}
	else if (program == ENGINE_SHADER_WATER_TRAPEZOID_FOAM) {
		if (volumetric) {
			write_trapezoid_water_foam(hlsl);
		}
		else {
			write_trapezoid_water(hlsl);
		}
	}
	else if (program == ENGINE_SHADER_WATER_RIVER_FOAM) {
		if (volumetric) {
			write_river_water_foam(hlsl);
		}
		else {
			write_river_water(hlsl);
		}
	}
	else if (program == ENGINE_SHADER_MONOCHROME) {
		write_monochrome(hlsl);
	}
	else {
		return false;
	}

	if (!CombinerShader_Append_Pixel_Pipeline(pipeline, hlsl)) {
		return false;
	}

	hlsl +=
		"    return current;\n"
		"}\n";
	return true;
}

const char * EngineShader_Name(EngineShaderProgram program)
{
	const EngineShaderEntry * entry = entry_for(program);
	return (entry != NULL) ? entry->Name : "engine:none";
}
