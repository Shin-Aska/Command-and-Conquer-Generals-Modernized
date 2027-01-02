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
 * test_shader_sdl - the POSIX twin of test_ffshadercompile and test_ffvertexcompile: every program
 * the generators write, under the SDL3 GPU target, taken the whole way to what SDL's GPU backends
 * accept (decision 4).
 *
 * For each program in shader_cases.h - the 49 decision 4 was measured on less the three bumped
 * terrain programs that went with the normal maps, and the extras - it:
 *   1. generates the SDL3_GPU text,
 *   2. compiles it to SPIR-V through SDL3_Compile_HLSL_To_SPIRV (the one place the HLSL front end is
 *      named, so this test follows the compiler if decision 4's exit is ever taken),
 *   3. validates the SPIR-V with spirv-val for Vulkan 1.0, when the build found one,
 *   4. translates it to MSL through SDL_shadercross, and checks the slot contract in that MSL: every
 *      [[texture(n)]] has its [[sampler(n)]], and n is below the slot count SDL3_Shader_Slots gives
 *      the device - SDL binds slots 0 to n - 1 as texture-sampler pairs, and a texture outside that
 *      range is one Metal accepts and nothing ever binds,
 *   5. on macOS, has Metal compile it: SDL_CreateGPUShader on a real device, which hands the MSL to
 *      the driver (newLibraryWithSource).  Not the offline `xcrun metal`, which is not installed.
 *
 * A second test, on macOS, links every generated vertex program with every pixel program it meets
 * in the game into a real SDL pipeline: the stages agree by the locations sdl3target.h pins, or Metal
 * says which input is not written.  Which programs meet is the game's pairing, not every pair:
 *   - the engine's Trees vertex program meets ffshader's combiner programs only.  W3DTreeBuffer
 *     binds Trees.vso and no pixel shader (it loads Trees.pso and never binds it), and engineshader
 *     transcribes no Trees pixel program;
 *   - the engine's pixel programs (water, terrain, road, monochrome) meet ffvertex's programs only:
 *     their draws bind a .pso over the fixed-function vertex pipeline.
 * Trees against a water or terrain pixel program does not link - they read coordinate sets 2 and 3
 * and Trees writes two - and the game never draws it.
 *
 * Steps 3 and 5 can be unavailable - no spirv-val on the machine, no GPU in the session - and then
 * they say SKIPPED on a line of their own, with the reason and the count they did not check.  A
 * skipped step is never folded into a pass.
 */
#include "test_harness.h"

#include <map>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>
#include <vector>
#include <complex>

#include <SDL3/SDL.h>
#if defined(__linux__)
#include <spirv_cross_c.h>
#include "../GameEngineDevice/Include/Renderer/SDL3/SdlConstants.h"
#include "Platform/WaterPathTracingView.h"
#endif

#include "sdl3shadercompile.h"
#include "shader_cases.h"
#include "Platform/WaterScreenReflection.h"
#include "Platform/WaterBedMaterial.h"
#include "Platform/WaterOpticalModel.h"
#include "Platform/WaterHullModel.h"
#include "Platform/WaterHullVisual.h"
#include "Platform/WaterAircraftScissor.h"
#include "Platform/WaterSurfaceModel.h"
#include "Platform/WaterFftSampling.h"
#include "Platform/WaterRiverFft.h"
#include "WaterHeadingLegacyReference.h"
#include "Platform/WaterCoastalIncident.h"
#include "Platform/WaterPerformanceSettings.h"
#include "Platform/WaterMaterialProfile.h"
#include "Platform/WaterFoamEnvironment.h"
#include "sdl3target.h"
#include <limits>

namespace {

struct Tally
{
	unsigned programs;
	unsigned generated;
	unsigned compiled;
	unsigned validated;
	unsigned translated;
	unsigned slots_kept;
	unsigned accepted;
};

// The [[texture(n)]] or [[sampler(n)]] indices in an MSL entry point's signature.
std::vector<int> msl_indices(const std::string & msl, const char * kind)
{
	std::vector<int> indices;
	const std::string opening = std::string("[[") + kind + "(";
	for (size_t at = msl.find(opening); at != std::string::npos; at = msl.find(opening, at + 1)) {
		indices.push_back(atoi(msl.c_str() + at + opening.size()));
	}
	return indices;
}

// Every texture has the sampler of its own index, and every index is one SDL binds.
bool slots_kept(const std::string & msl, unsigned samplers, std::string & why)
{
	const std::vector<int> textures = msl_indices(msl, "texture");
	const std::vector<int> sampler_indices = msl_indices(msl, "sampler");
	for (size_t i = 0; i < textures.size(); ++i) {
		if (textures[i] < 0 || (unsigned)textures[i] >= samplers) {
			why = "texture " + std::to_string(textures[i]) + " is outside the " + std::to_string(samplers) + " slots SDL binds";
			return false;
		}
		bool paired = false;
		for (size_t k = 0; k < sampler_indices.size(); ++k) paired = paired || sampler_indices[k] == textures[i];
		if (!paired) {
			why = "texture " + std::to_string(textures[i]) + " has no sampler of its own index";
			return false;
		}
		for (size_t j = i + 1; j < textures.size(); ++j) {
			if (textures[j] == textures[i]) {
				why = "two textures share slot " + std::to_string(textures[i]);
				return false;
			}
		}
	}
	for (size_t k = 0; k < sampler_indices.size(); ++k) {
		if (sampler_indices[k] < 0 || (unsigned)sampler_indices[k] >= samplers) {
			why = "sampler " + std::to_string(sampler_indices[k]) + " is outside the slots SDL binds";
			return false;
		}
	}
	return true;
}

// spirv-val on one module, through a file, because it reads files.
bool validate(const char * spirv_val, const std::vector<unsigned char> & spirv, std::string & output)
{
	const char * temp = getenv("TMPDIR");
	char path[1024];
	snprintf(path, sizeof(path), "%s/test_shader_sdl_%d.spv", (temp != NULL && *temp) ? temp : "/tmp", (int)getpid());
	FILE * file = fopen(path, "wb");
	if (file == NULL) return false;
	fwrite(&spirv[0], 1, spirv.size(), file);
	fclose(file);

	std::string command = std::string("\"") + spirv_val + "\" --target-env vulkan1.0 \"" + path + "\" 2>&1";
	FILE * pipe = popen(command.c_str(), "r");
	output.clear();
	if (pipe == NULL) return false;
	char line[512];
	while (fgets(line, sizeof(line), pipe) != NULL) output += line;
	const int status = pclose(pipe);
	remove(path);
	return status == 0;
}

void print_tally(const char * what, const Tally & t, bool validating, bool metal)
{
	printf("  %-15s %3u programs: generated %u, compiled %u, spirv-val %s, MSL %u (slots kept %u), Metal %s\n", what,
		t.programs, t.generated, t.compiled,
		validating ? (std::to_string(t.validated) + "/" + std::to_string(t.compiled)).c_str() : "SKIPPED",
		t.translated, t.slots_kept,
		metal ? (std::to_string(t.accepted) + "/" + std::to_string(t.translated)).c_str() : "SKIPPED");
}

} // namespace

// "[[vk::location(4)]] float2 TexCoord0 : TEXCOORD0;" lines of a vertex program's Input structure,
// as SDL vertex attributes over one interleaved buffer.  D3DCOLOR is four bytes read as UBYTE4_NORM,
// which is why sdl3target.h swaps it back to RGBA in the program.
bool vertex_layout(const std::string & hlsl, std::vector<SDL_GPUVertexAttribute> & attributes, Uint32 & pitch)
{
	attributes.clear();
	pitch = 0;
	const size_t start = hlsl.find("struct Input\n{\n");
	if (start == std::string::npos) return false;
	const size_t end = hlsl.find("};", start);
	size_t line = hlsl.find('\n', start + 14) + 1;
	while (line < end) {
		const size_t stop = hlsl.find('\n', line);
		const std::string text = hlsl.substr(line, stop - line);
		line = stop + 1;
		const size_t open = text.find("[[vk::location(");
		if (open == std::string::npos) continue;
		SDL_GPUVertexAttribute attribute;
		SDL_zero(attribute);
		attribute.location = (Uint32)atoi(text.c_str() + open + 15);
		attribute.offset = pitch;
		if (text.find(": COLOR") != std::string::npos) {
			attribute.format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
			pitch += 4;
		}
		else if (text.find(" float4 ") != std::string::npos) {
			attribute.format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
			pitch += 16;
		}
		else if (text.find(" float3 ") != std::string::npos) {
			attribute.format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
			pitch += 12;
		}
		else if (text.find(" float2 ") != std::string::npos) {
			attribute.format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
			pitch += 8;
		}
		else return false;
		attributes.push_back(attribute);
	}
	return !attributes.empty();
}

TEST(runtime_bed_material_is_tileable_deterministic_and_has_distinct_relief)
{
	// Sample every texel: wrapping must be identical without a random generator shared with gameplay.
	// Each channel must carry useful contrast; a flat texture or an accidental repeated channel fails.
	double sum[4] = {}, squares[4] = {};
	unsigned different = 0, raised = 0;
	const int side = 256;
	for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) {
		const uint32_t value = WaterBedMaterial::Texel(x,y,side);
		CHECK_EQ(value, WaterBedMaterial::Texel(x+side,y-side,side));
		const unsigned relief = value & 255, pebbles = (value>>8)&255, sand = (value>>16)&255;
		different += pebbles != sand;
		raised += relief > 100;
		for (unsigned c = 0; c < 4; ++c) {
			const double b = (value >> (c*8)) & 255;
			sum[c] += b; squares[c] += b*b;
		}
	}
	CHECK(different > unsigned(side*side/2));
	CHECK(raised > unsigned(side*side/8) && raised < unsigned(side*side*3/4));
	for (unsigned c = 0; c < 4; ++c) {
		const double mean = sum[c]/(side*side);
		CHECK(mean > 10.0 && mean < 240.0);
		CHECK(squares[c]/(side*side)-mean*mean > 200.0);
	}
}

TEST(classic_water_uses_the_original_program_and_separate_cache_identity)
{
    // Both backends now use the plain identities for Modern water. The explicit Classic
    // identities retain the original ps_1_1 transcription across fog/alpha-test variants.
    for (unsigned river=0; river<2; ++river) for (unsigned state=0; state<4; ++state) {
        const auto original=river?ENGINE_SHADER_WATER_RIVER:ENGINE_SHADER_WATER_TRAPEZOID;
        const auto classic=river?ENGINE_SHADER_WATER_CLASSIC_RIVER:ENGINE_SHADER_WATER_CLASSIC_TRAPEZOID;
        PixelPipelineDescription pipeline={};
        pipeline.FogEnabled=(state&1)!=0;
        pipeline.AlphaTestEnabled=(state&2)!=0;
        pipeline.AlphaFunction=FF_CMP_GREATEREQUAL;
        std::string expected,actual,modern;
        CHECK(EngineShader_Pixel_Program(classic,pipeline,expected,COMBINER_SHADER_TARGET_D3D11));
        // Pin the original assembly arithmetic independently of the cross-target comparison.
        // These are the saturating multiply/mad chain for flat water and the separate river sparkle.
        if (river) {
            CHECK(expected.find("current.rgb = saturate(input.Diffuse.rgb * texel0.rgb);")!=std::string::npos);
            CHECK(expected.find("current.a = saturate(texel0.a * texel3.a);")!=std::string::npos);
            CHECK(expected.find("sparkle = saturate(sparkle * input.Diffuse.a);")!=std::string::npos);
            CHECK(expected.find("current.rgb = saturate(current.rgb + sparkle);")!=std::string::npos);
        } else {
            CHECK(expected.find("float4 current = saturate(input.Diffuse * texel0);")!=std::string::npos);
            CHECK(expected.find("current.rgb = saturate(texel1.rgb * texel2.rgb + current.rgb);")!=std::string::npos);
            CHECK(expected.find("current.rgb = saturate(current.rgb * texel3.rgb);")!=std::string::npos);
        }
        CHECK(expected.find("OceanMaps")==std::string::npos);
        CHECK(expected.find("MaterialOptics")==std::string::npos);
        CHECK(expected.find("waterFord(")==std::string::npos);
        CHECK(expected.find("riverCausticFocus(")==std::string::npos);
        CHECK(SDL3_Shader_Retarget(expected,false));
        CHECK(EngineShader_Pixel_Program(classic,pipeline,actual,COMBINER_SHADER_TARGET_SDL3_GPU));
        CHECK(actual==expected);
        std::string classicWithAircraft;
        CHECK(EngineShader_Pixel_Program(classic,pipeline,classicWithAircraft,COMBINER_SHADER_TARGET_SDL3_GPU,
            false,false,false,true));
        CHECK(classicWithAircraft==actual);
        CHECK(EngineShader_Pixel_Program(original,pipeline,modern,COMBINER_SHADER_TARGET_SDL3_GPU));
#if defined(__linux__)
        CHECK(actual!=modern);
        CHECK(modern.find("waterFord(world.xy,baseLevel,surfaceTerrainHeight,")!=std::string::npos);
        // Reversing the bridge endpoints must never reverse an authored river.
        CHECK((modern.find("fftParameterGradient(input.TexCoord0.y,dx,dy)")!=std::string::npos)==bool(river));
        CHECK((modern.find("float2 q=float2(riverUV.y,2.0*riverUV.x)")!=std::string::npos)==bool(river));
        CHECK((modern.find("float2 flow=deck.rg")!=std::string::npos)==!river);
#else
        CHECK(actual==modern);
#endif
        CHECK(std::string(EngineShader_Name(original))!=EngineShader_Name(classic));
        CHECK(EngineShader_From_File(river?"classic river water ps.1.1":"classic trapezoid water ps.1.1")==classic);
        std::vector<unsigned char> spirv;std::string log,msl;
        const bool compiled=SDL3_Compile_HLSL_To_SPIRV(actual,false,spirv,log);
        CHECK(compiled);
        if (!compiled) { printf("Classic water: %s\n",log.c_str()); continue; }
        unsigned samplers=0,buffers=0;SDL3_Shader_Slots(spirv,false,samplers,buffers);
        // The original preamble also declares ShadowMap at t5, retaining six binding slots.
        CHECK_EQ(samplers,6u);CHECK_EQ(buffers,1u);
        CHECK(SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,log));
        const char *validator=getenv("ZH_SPIRV_VAL");
        if(validator && *validator) CHECK(validate(validator,spirv,log));
    }
}

#if defined(__linux__)
// These programs are selected only by the Linux Modern water runtime.
TEST(fft_river_uses_the_same_scrolling_coordinates_for_mesh_and_shading)
{
	VertexPipelineDescription v=shader_cases_detail::plain_vertex();
	v.FVF=0x252;
	v.LightingEnabled=false;
	v.StageCount=4;
	for(unsigned i=0;i<4;++i) {
		v.Stages[i].TextureCoordinateIndex=i%2;
		v.Stages[i].TextureTransformFlags=FF_TTFF_DISABLE;
	}
	std::string vertex,pixel,log;
	CHECK(VertexShader_Generate(v,VERTEX_SHADER_TARGET_D3D11,vertex));
	CHECK(WaterRiverFft::WrapVertex(vertex));
	PixelPipelineDescription pipeline={};
	CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_RIVER,pipeline,pixel,COMBINER_SHADER_TARGET_SDL3_GPU));
	if(WaterFftSampling::Enabled()) {
		CHECK(pixel.find(WaterRiverFft::CommonSource())!=std::string::npos);
		CHECK(vertex.find(WaterRiverFft::CommonSource())!=std::string::npos);
		CHECK(pixel.find("riverSurface(input.TexCoord0,attenuation,dx,dy)")!=std::string::npos);
		CHECK(pixel.find("riverUnitWake(world.xy,baseLevel,input.TexCoord0,dx,dy,footprint)")!=std::string::npos);
		CHECK(pixel.find("delta=p-source.xy-flow*age")!=std::string::npos);
		CHECK(pixel.find("slope=baseSlope+riverField.yz+unitWake.xy")!=std::string::npos);
		CHECK(pixel.find("if(MaterialOptics.w>0.5) return float4(0,0,0,mask)")!=std::string::npos);
	}
	CHECK(SDL3_Shader_Retarget(vertex,true));
	for (const bool vs:{true,false}) {
		std::vector<unsigned char> spirv;
		const bool compiled=SDL3_Compile_HLSL_To_SPIRV(vs?vertex:pixel,vs,spirv,log);
		if(!compiled) printf("River FFT stage %d: %s\n",vs,log.c_str());
		CHECK(compiled);
		if(compiled && vs) {
			unsigned samplers=0,buffers=0;
			SDL3_Shader_Slots(spirv,true,samplers,buffers);
			CHECK_EQ(samplers,1u);CHECK_EQ(buffers,2u);
		}
	}
}

TEST(fft_water_vertex_and_pixel_compile_with_separate_texture_bindings)
{
	VertexPipelineDescription description=shader_cases_detail::plain_vertex();
	description.FVF=0x252; // XYZ, normal, diffuse, two texture coordinate sets, the actual water mesh.
	description.LightingEnabled=false;
	description.StageCount=4;
	for(unsigned i=0;i<4;++i) {
		description.Stages[i].TextureCoordinateIndex=i<2?i:0;
		description.Stages[i].TextureTransformFlags=FF_TTFF_DISABLE;
	}
	std::string vertex;
	CHECK(VertexShader_Generate(description,VERTEX_SHADER_TARGET_D3D11,vertex));
	// Hull constants must remain a water-only second slot. The ordinary fixed vertex program
	// keeps its existing single block even when it has the same water-compatible FVF.
	{
		std::string fixed=vertex,log;std::vector<unsigned char> spirv;
		CHECK(SDL3_Shader_Retarget(fixed,true));
		const bool compiled=SDL3_Compile_HLSL_To_SPIRV(fixed,true,spirv,log);CHECK(compiled);
		if(compiled) {
			unsigned samplers=0,buffers=0;SDL3_Shader_Slots(spirv,true,samplers,buffers);
			CHECK_EQ(samplers,0u);CHECK_EQ(buffers,1u);
		}
	}
	CHECK(WaterFftSampling::WrapVertex(vertex));
	CHECK(SDL3_Shader_Retarget(vertex,true));
	const size_t swap=vertex.find("input.Diffuse = input.Diffuse.bgra");
	CHECK(swap!=std::string::npos);
	CHECK(vertex.find("input.Diffuse = input.Diffuse.bgra",swap+1)==std::string::npos);
	PixelPipelineDescription pipeline={};
	std::string pixel;
	CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,pixel,COMBINER_SHADER_TARGET_SDL3_GPU));
	for(int stage=0;stage<2;++stage) {
		const bool isVertex=stage==0;
		std::vector<unsigned char> spirv;std::string log,msl,why;
		const bool compiled=SDL3_Compile_HLSL_To_SPIRV(isVertex?vertex:pixel,isVertex,spirv,log);
		if(!compiled) printf("FFT water stage%d: %s\n",stage,log.c_str());
		CHECK(compiled);if(!compiled) continue;
		unsigned samplers=0,buffers=0;
		SDL3_Shader_Slots(spirv,isVertex,samplers,buffers);
		const char *surfOption=getenv("ZH_WATER_SURF_GPU");
		const bool surfEnabled=surfOption && strcmp(surfOption,"1")==0;
		CHECK_EQ(samplers,isVertex?4u:(surfEnabled?16u:15u));CHECK_EQ(buffers,isVertex?2u:(WaterHullVisual::Enabled()?4u:1u));
		const char *validator=getenv("ZH_SPIRV_VAL");
		if(validator && *validator) CHECK(validate(validator,spirv,log));
		CHECK(SDL3_Translate_SPIRV_To_MSL(spirv,isVertex,msl,log));
		CHECK(slots_kept(msl,samplers,why));
	}
}

namespace {

// Restore launch-time shader options after testing each production variant.
struct SavedShaderOption
{
    const char *name;
    bool present;
    std::string value;

    explicit SavedShaderOption(const char *key) : name(key), present(getenv(key) != NULL),
        value(present ? getenv(key) : "") {}

    ~SavedShaderOption()
    {
        if (present) setenv(name, value.c_str(), 1);
        else unsetenv(name);
    }
};

struct WaterUniformMember
{
    const char *name;
    size_t offset;
    size_t size;
};

// The first three fields are flattened in HLSL, while C++ nests that common prefix.
#define WATER_COMBINER_MEMBER(name) { #name, offsetof(SdlWaterPixelConstants, Combiner) \
    + offsetof(SdlPixelConstants, name), sizeof(((SdlPixelConstants *)NULL)->name) }
#define WATER_UNIFORM_MEMBER(name) { #name, offsetof(SdlWaterPixelConstants, name), \
    sizeof(((SdlWaterPixelConstants *)NULL)->name) }
const WaterUniformMember WaterUniformMembers[] = {
    WATER_COMBINER_MEMBER(TextureFactor),
    WATER_COMBINER_MEMBER(FogColour),
    WATER_COMBINER_MEMBER(AlphaReference),
    WATER_UNIFORM_MEMBER(WorldFromClip),
    WATER_UNIFORM_MEMBER(CameraPosition),
    WATER_UNIFORM_MEMBER(SunDirection),
    WATER_UNIFORM_MEMBER(SunColour),
    WATER_UNIFORM_MEMBER(Viewport),
    WATER_UNIFORM_MEMBER(ReflectionArea),
    WATER_UNIFORM_MEMBER(WaterParameters),
    WATER_UNIFORM_MEMBER(TerrainParameters),
    WATER_UNIFORM_MEMBER(SceneParameters),
    WATER_UNIFORM_MEMBER(OpticalParameters),
    WATER_UNIFORM_MEMBER(HullParameters),
    WATER_UNIFORM_MEMBER(HullData),
    WATER_UNIFORM_MEMBER(FftParameters),
    WATER_UNIFORM_MEMBER(FoamHistoryArea),
    WATER_UNIFORM_MEMBER(FoamHistoryParameters),
    WATER_UNIFORM_MEMBER(ContactHullData),
    WATER_UNIFORM_MEMBER(FoamFillLights),
    WATER_UNIFORM_MEMBER(CoastalArea),
    WATER_UNIFORM_MEMBER(CoastalParams),
    WATER_UNIFORM_MEMBER(ShadowFromClip),
    WATER_UNIFORM_MEMBER(ShadowParameters),
    WATER_UNIFORM_MEMBER(ShadowViewport),
    WATER_UNIFORM_MEMBER(ShadowSoftness),
    WATER_UNIFORM_MEMBER(VolumeParameters),
    WATER_UNIFORM_MEMBER(MaterialColor),
    WATER_UNIFORM_MEMBER(MaterialParameters),
    WATER_UNIFORM_MEMBER(MaterialOptics),
    WATER_UNIFORM_MEMBER(MaterialSurface),
    WATER_UNIFORM_MEMBER(ClipFromWorld)
};
#undef WATER_COMBINER_MEMBER
#undef WATER_UNIFORM_MEMBER

void checkCompiledWaterUniformLayout(const std::string &source, bool vertex,
    const char *blockName, bool visual)
{
    std::vector<unsigned char> spirv;
    std::string log;
    const bool compiled = SDL3_Compile_HLSL_To_SPIRV(source, vertex, spirv, log);
    if (!compiled) printf("Water uniform reflection: %s\n", log.c_str());
    CHECK(compiled);
    if (!compiled) return;

    struct ReflectionContext {
        spvc_context context = NULL;
        ~ReflectionContext() { if (context) spvc_context_destroy(context); }
    } reflection;
    const bool created = spvc_context_create(&reflection.context) == SPVC_SUCCESS;
    CHECK(created);
    if (!created) return;

    // Copy into aligned words; the production compiler exposes its bytes as unsigned char.
    CHECK(spirv.size() % sizeof(SpvId) == 0);
    if (spirv.size() % sizeof(SpvId) != 0) return;
    std::vector<SpvId> words(spirv.size() / sizeof(SpvId));
    memcpy(words.data(), spirv.data(), spirv.size());
    spvc_parsed_ir ir = NULL;
    spvc_compiler compiler = NULL;
    spvc_resources resources = NULL;
    const spvc_reflected_resource *blocks = NULL;
    size_t blockCount = 0;
    const bool reflected =
        spvc_context_parse_spirv(reflection.context, words.data(), words.size(), &ir) == SPVC_SUCCESS
        && spvc_context_create_compiler(reflection.context, SPVC_BACKEND_NONE, ir,
            SPVC_CAPTURE_MODE_TAKE_OWNERSHIP, &compiler) == SPVC_SUCCESS
        && spvc_compiler_create_shader_resources(compiler, &resources) == SPVC_SUCCESS
        && spvc_resources_get_resource_list_for_type(resources, SPVC_RESOURCE_TYPE_UNIFORM_BUFFER,
            &blocks, &blockCount) == SPVC_SUCCESS;
    CHECK(reflected);
    if (!reflected) return;

    const spvc_reflected_resource *block = NULL, *ripples = NULL;
    for (size_t i = 0; i < blockCount; ++i) {
        const auto layout = spvc_compiler_get_type_handle(compiler, blocks[i].base_type_id);
        size_t bytes = 0;
        CHECK(spvc_compiler_get_declared_struct_size(compiler, layout, &bytes) == SPVC_SUCCESS);
        CHECK(bytes <= 4096); // SDL Vulkan binds only the first 4 KiB per slot.
        if (strcmp(blocks[i].name, blockName) == 0) block = &blocks[i];
        if (strcmp(blocks[i].name, visual ? "WaterVisualBlock2" : "WaterRippleBlock") == 0)
            ripples = &blocks[i];
    }
    CHECK(block != NULL);
    if (!block) return;

    const spvc_type type = spvc_compiler_get_type_handle(compiler, block->base_type_id);
    size_t blockSize = 0;
    CHECK(spvc_compiler_get_declared_struct_size(compiler, type, &blockSize) == SPVC_SUCCESS);
    const bool tuning=WaterTuning::Enabled();
    const size_t waterBytes = tuning ? (visual?sizeof(SdlWaterTunedVisualPixelConstants):sizeof(SdlWaterTunedPixelConstants))
        : (visual?sizeof(SdlWaterVisualPixelConstants):sizeof(SdlWaterPixelConstants));
    const WaterUniformMember projection = {"HeldPathProjection",waterBytes,sizeof(WaterPathTracing::ProjectionRows)};
    const bool activeRipples=!vertex && source.find("float4 AircraftRippleHeader[2];")!=std::string::npos;
    if (activeRipples) {
        CHECK(ripples != NULL);
        if (!ripples) return;
        const auto layout = spvc_compiler_get_type_handle(compiler, ripples->base_type_id);
        const unsigned first = visual ? 1u : 0u;
        CHECK_EQ(spvc_type_get_num_member_types(layout), first+2u);
        unsigned offset = visual ? WaterHullVisualLayout::Block2Registers*16u : 0u;
        for (unsigned i=0; i<2; ++i) {
            const char *name = spvc_compiler_get_member_name(compiler, ripples->base_type_id, first+i);
            CHECK(strcmp(name, i ? "AircraftRippleEvents" : "AircraftRippleHeader")==0);
            unsigned actual = 0;
            CHECK(spvc_compiler_type_struct_member_offset(compiler, layout, first+i, &actual)==SPVC_SUCCESS);
            CHECK_EQ(actual, offset);
            offset+=WaterAircraftRipple::HeaderRegisters*16;
        }
        size_t bytes = 0;
        CHECK(spvc_compiler_get_declared_struct_size(compiler, layout, &bytes)==SPVC_SUCCESS);
        CHECK_EQ(bytes, ((visual ? WaterHullVisualLayout::Block2Registers : 0u)+WaterAircraftRipple::Registers)*16u);
    }
    const WaterUniformMember addresses = {"SsrRayAddresses",waterBytes+projection.size,16};
    const bool rayFilter=!vertex && source.find("uint4 SsrRayAddresses;")!=std::string::npos;
    CHECK_EQ(blockSize, vertex ? waterBytes : addresses.offset+(rayFilter?addresses.size:0));
    const unsigned commonMembers = sizeof(WaterUniformMembers) / sizeof(WaterUniformMembers[0]);
    const unsigned memberCount = spvc_type_get_num_member_types(type);
    const WaterUniformMember tuningMembers[]={
        {"WaterTuningDepth",sizeof(SdlWaterPixelConstants)+offsetof(SdlWaterTuningConstants,WaterTuningDepth),16},
        {"WaterTuningChop",sizeof(SdlWaterPixelConstants)+offsetof(SdlWaterTuningConstants,WaterTuningChop),16},
        {"WaterTuningLook",sizeof(SdlWaterPixelConstants)+offsetof(SdlWaterTuningConstants,WaterTuningLook),16},
        {"WaterTuningRms",sizeof(SdlWaterPixelConstants)+offsetof(SdlWaterTuningConstants,WaterTuningRms),16},
        {"WaterTuningVariance",sizeof(SdlWaterPixelConstants)+offsetof(SdlWaterTuningConstants,WaterTuningVariance),9*16},
        {"WaterTuningShore",sizeof(SdlWaterPixelConstants)+offsetof(SdlWaterTuningConstants,WaterTuningShore),16},
        {"WaterTuningHeading",sizeof(SdlWaterPixelConstants)+offsetof(SdlWaterTuningConstants,WaterTuningHeading),16}};
    const unsigned tuningCount=tuning?7:0;
    const unsigned projectionIndex = commonMembers + tuningCount + (visual ? 1u : 0u);
    CHECK_EQ(memberCount, projectionIndex + (vertex ? 0u : 1u+(rayFilter?1u:0u)));
    for (unsigned i = 0; i < memberCount; ++i) {
        const WaterUniformMember metadata = { "VisualHullMeta",
            tuning?offsetof(SdlWaterTunedVisualPixelConstants,VisualHullMeta):offsetof(SdlWaterVisualPixelConstants, VisualHullMeta),
            sizeof(((SdlWaterVisualPixelConstants *)NULL)->VisualHullMeta) };
        const WaterUniformMember &expected=i<commonMembers?WaterUniformMembers[i]
            : i<commonMembers+tuningCount?tuningMembers[i-commonMembers]
            : i<projectionIndex?metadata
            : i==projectionIndex?projection:addresses;
        const char *name = spvc_compiler_get_member_name(compiler, block->base_type_id, i);
        unsigned offset = 0;
        size_t size = 0;
        CHECK(strcmp(name, expected.name) == 0);
        CHECK(spvc_compiler_type_struct_member_offset(compiler, type, i, &offset) == SPVC_SUCCESS);
        CHECK(spvc_compiler_get_declared_struct_member_size(compiler, type, i, &size) == SPVC_SUCCESS);
        CHECK_EQ(size_t(offset), expected.offset);
        CHECK_EQ(size, expected.size);
        if (strcmp(name, "WorldFromClip") == 0 || strcmp(name, "ShadowFromClip") == 0
            || strcmp(name, "ClipFromWorld") == 0) {
            // These matrices are copied directly from row-major CPU arrays. glslang represents
            // HLSL matrices transposed, so HLSL row_major becomes SPIR-V ColMajor. Offsets and
            // sizes alone also pass for the opposite packing, which transposes translations.
            CHECK(spvc_compiler_has_member_decoration(compiler, block->base_type_id, i,
                SpvDecorationColMajor));
            CHECK(!spvc_compiler_has_member_decoration(compiler, block->base_type_id, i,
                SpvDecorationRowMajor));
            unsigned stride = 0;
            CHECK(spvc_compiler_type_struct_member_matrix_stride(compiler, type, i,
                &stride) == SPVC_SUCCESS);
            CHECK_EQ(stride, 4u * sizeof(float));
        }
    }
}

} // namespace

TEST(river_caustics_follow_the_scrolling_banks_with_or_without_fft)
{
    SavedShaderOption fft("ZH_WATER_FFT");
    PixelPipelineDescription pipeline={};
    for(const char *enabled:{"0","1"}) {
        CHECK(setenv(fft.name,enabled,1)==0);
        std::string river,flat,log;
        CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_RIVER,pipeline,river,COMBINER_SHADER_TARGET_SDL3_GPU));
        CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,flat,COMBINER_SHADER_TARGET_SDL3_GPU));
        CHECK(river.find(WaterRiverFft::FlowSource())!=std::string::npos);
        CHECK(flat.find("riverCausticFocus(")==std::string::npos);
        CHECK((river.find("riverSurface(input.TexCoord0,")!=std::string::npos)==(*enabled=='1'));
        // The crossing mask and the mod's optional FFT must never enable or disable the light.
        const auto start=river.find("    // Caustics use ");
        const auto end=river.find("    // Absorption follows",start);
        CHECK(start!=std::string::npos && end!=std::string::npos);
        if(start==std::string::npos || end==std::string::npos) continue;
        const auto light=river.substr(start,end-start);
        CHECK(light.find("riverCurrent(input.TexCoord0,MaterialOptics.w)")!=std::string::npos);
        CHECK(light.find("riverCausticFocus(")!=std::string::npos);
        CHECK(light.find("ford.")==std::string::npos && light.find("MaterialOptics.z")==std::string::npos);
        CHECK(light.find("sunVisible*daylight*materialWindGain")!=std::string::npos);
        CHECK(light.find("riverGlint=saturate(riverGlint*incident)")!=std::string::npos);
        // Reuse the existing reflection before applying path strength and ford glare limits.
        const auto glint=river.find("visibleFresnel=lerp(visibleFresnel,1.0,riverGlint");
        const auto compose=river.find("lerp(body, reflection, visibleFresnel)");
        CHECK(glint!=std::string::npos && compose!=std::string::npos && glint<compose);
        if(glint<compose) {
            const auto blend=river.substr(glint,compose-glint);
            CHECK(blend.find("if(pathTraced)")!=std::string::npos);
            CHECK(blend.find("visibleFresnel*=")!=std::string::npos);
            CHECK(blend.find(".Sample")==std::string::npos);
        }
        std::vector<unsigned char> spirv;
        const bool compiled=SDL3_Compile_HLSL_To_SPIRV(river,false,spirv,log);
        if(!compiled) printf("River caustics FFT %s: %s\n",enabled,log.c_str());
        CHECK(compiled);
    }
}

TEST(modern_water_compiled_uniform_layout_matches_every_cpu_upload_field)
{
    SavedShaderOption contact("ZH_WATER_HULL_CONTACT"), debug("ZH_WATER_DEBUG");
    CHECK(unsetenv(debug.name) == 0);
    for (unsigned visual = 0; visual < 2; ++visual) {
        CHECK(setenv(contact.name, visual ? "mesh" : "0", 1) == 0);
        for (const EngineShaderProgram program : {ENGINE_SHADER_WATER_TRAPEZOID, ENGINE_SHADER_WATER_RIVER}) {
            PixelPipelineDescription pipeline = {};
            std::string source;
            const bool generated = EngineShader_Pixel_Program(program, pipeline, source,
                COMBINER_SHADER_TARGET_SDL3_GPU);
            CHECK(generated);
            if (generated) checkCompiledWaterUniformLayout(source, false, "CombinerConstants", visual != 0);
            std::string raySource;
            const bool rayGenerated=EngineShader_Pixel_Program(program,pipeline,raySource,
                COMBINER_SHADER_TARGET_SDL3_GPU,false,false,true);
            CHECK(rayGenerated);
            if(rayGenerated) checkCompiledWaterUniformLayout(raySource,false,"CombinerConstants",visual != 0);
            for(bool ray : {false,true}) {
                std::string activeSource;
                const bool activeGenerated=EngineShader_Pixel_Program(program,pipeline,activeSource,
                    COMBINER_SHADER_TARGET_SDL3_GPU,false,false,ray,true);
                CHECK(activeGenerated);
                if(activeGenerated) checkCompiledWaterUniformLayout(activeSource,false,"CombinerConstants",visual != 0);
            }
        }
    }

    VertexPipelineDescription description = shader_cases_detail::plain_vertex();
    description.FVF = 0x252;
    description.LightingEnabled = false;
    description.StageCount = 4;
    for (unsigned i = 0; i < 4; ++i) {
        description.Stages[i].TextureCoordinateIndex = i < 2 ? i : 0;
        description.Stages[i].TextureTransformFlags = FF_TTFF_DISABLE;
    }
    std::string vertex;
    const bool generated = VertexShader_Generate(description, VERTEX_SHADER_TARGET_D3D11, vertex)
        && WaterFftSampling::WrapVertex(vertex) && SDL3_Shader_Retarget(vertex, true);
    CHECK(generated);
    if (generated) checkCompiledWaterUniformLayout(vertex, true, "WaterVertexParameters", false);
}

#endif // __linux__

TEST(fft_spectral_power_bands_partition_and_join_smoothly)
{
	using namespace WaterFftSpectrum;
	// Requested world-space band boundaries. Assertions concern conservation and
	// continuity, not copied ramp math.
	const double joins[]={24.0,40.0,128.0,256.0,1024.0,1792.0};
	for(unsigned i=1;i<=20000;++i) {
		const double wavelength=2000.0*i/20000;
		double sum=0;
		for(unsigned c=0;c<Cascades;++c) {
			const double power=BandPower(c,wavelength);
			CHECK(std::isfinite(power) && power>=0 && power<=1);
			sum+=power;
		}
		if(wavelength<=1024.0) CHECK_NEAR(sum,1,1e-12);
		else CHECK(sum>=0 && sum<=1+1e-12);
		if(wavelength>=1792.0) CHECK(sum==0);
	}
	for(double join:joins) for(unsigned c=0;c<Cascades;++c) {
		const double step=1e-5,mid=BandPower(c,join);
		const double left=BandPower(c,join-step),right=BandPower(c,join+step);
		CHECK(std::abs(left-right)<1e-7);
		// Each adjoining constant segment has derivative zero. Check both sides,
		// so a merely continuous triangular fade cannot satisfy this contract.
		CHECK(std::abs((mid-left)/step)<1e-5);
		CHECK(std::abs((right-mid)/step)<1e-5);
	}
	// Direction of the crossfades and no gap or duplicate full-strength band.
	for(unsigned i=0;i<100;++i) {
		const double fine=24.0+16.0*i/100,medium=128.0+128.0*i/100,longer=1024.0+768.0*i/100;
		CHECK(BandPower(2,fine+.16)<=BandPower(2,fine));
		CHECK(BandPower(1,fine+.16)>=BandPower(1,fine));
		CHECK(BandPower(0,medium+1.28)>=BandPower(0,medium));
		CHECK(BandPower(1,medium+1.28)<=BandPower(1,medium));
		CHECK(BandPower(0,longer+7.68)<=BandPower(0,longer));
	}
	CHECK(BandPower(0,180.0)>0 && BandPower(1,180.0)>0);
	CHECK(BandPower(1,32.0)>0 && BandPower(2,32.0)>0);
	CHECK(BandPower(0,32.0)==0 && BandPower(2,180.0)==0);
}

TEST(fft_generated_spectrum_has_normalized_separated_directional_energy)
{
    // A/B experiment only: clean statistics have a separate spectrum oracle in the water target.
    if(WaterCleanSpectrum::Enabled())return;
	using namespace WaterFftSpectrum;
	const std::vector<float> initial=InitialSpectrum(),again=InitialSpectrum();
	CHECK(initial==again); // repeated generation must not consume gameplay RNG/state
	const unsigned n=Resolution,texels=n*n;
	CHECK_EQ(initial.size(),size_t(texels*Cascades*4));
	if(initial.size()!=texels*Cascades*4) return;
	double energy[Cascades]={},slope[Cascades]={},broad[Cascades]={};
	double directionCos[Cascades]={},directionSin[Cascades]={};
	bool finite=true,zeroSpecial=true,support=true,oneWay=true,paired=true;
	unsigned active[Cascades]={};
	const double axis=std::atan2(WindDirectionY,WindDirectionX);
	for(unsigned c=0;c<Cascades;++c) for(unsigned y=0;y<n;++y) for(unsigned x=0;x<n;++x) {
		const unsigned opposite=((n-y)%n)*n+(n-x)%n;
		const float *h=&initial[(c*texels+y*n+x)*4],*other=&initial[(c*texels+opposite)*4];
		double power=0;
		for(unsigned j=0;j<4;++j) {finite=finite && std::isfinite(h[j]);power+=double(h[j])*h[j];}
		if(x==0 || y==0 || (x==n/2 && y==n/2)) zeroSpecial=zeroSpecial && power==0;
		const double forward=double(h[0])*h[0]+double(h[1])*h[1];
		const double backward=double(h[2])*h[2]+double(h[3])*h[3];
		oneWay=oneWay && (forward==0 || backward==0);
		// h0(k) == conjugate(packed negative branch at -k), exactly after float stores.
		paired=paired && h[0]==other[2] && h[1]==-other[3] && h[2]==other[0] && h[3]==-other[1];
		const double kx=2*Pi*(int(x)-int(n/2))/Sizes[c],ky=2*Pi*(int(y)-int(n/2))/Sizes[c];
		const double k2=kx*kx+ky*ky;
		if(k2==0) continue;
		const double wavelength=2*Pi*WorldScale/std::sqrt(k2);
		// Independent generated-support checks: a broken generator cannot pass
		// merely because it and the BandPower function agree on the same mistake.
		const bool outside=(c==0 && (wavelength<=128.0 || wavelength>=1792.0)) ||
			(c==1 && (wavelength<=24.0 || wavelength>=256.0)) || (c==2 && wavelength>=40.0);
		if(outside) support=support && power==0;
		if(power==0) continue;
		++active[c];energy[c]+=power;slope[c]+=power*k2;
		if(wavelength>512) broad[c]+=power;
		const double angle=std::atan2(ky,kx)-axis;
		directionCos[c]+=power*std::cos(2*angle);directionSin[c]+=power*std::sin(2*angle);
	}
	CHECK(finite && zeroSpecial && support && oneWay && paired);
	double totalSlope=0;
	const auto &unresolved=WaterFftFiltering::SpectrumVariance();
	for(unsigned c=0;c<Cascades;++c) {
		CHECK(active[c]>100);
		CHECK(std::abs(std::sqrt(energy[c])*WorldScale-HeightRms[c])<HeightRms[c]*2e-7);
		// For angular power |cos(theta)|^p, the continuous axial second moment
		// is p/(p+2). This independent integral tests actual generated direction,
		// allowing finite seeded-grid variation without pinning exact coefficients.
		const double expectedMoment=DirectionPowers[c]/(DirectionPowers[c]+2);
		CHECK(std::abs(directionCos[c]/energy[c]-expectedMoment)<.08);
		CHECK(std::abs(directionSin[c]/energy[c])<.08);
		// Final mip averages the entire periodic field. With zero DC, all slope
		// power is unresolved: a stale M2 spectrum table must not silently survive.
		CHECK(std::abs(unresolved[Phases][c]-slope[c])<1e-10*(1+slope[c]));
		totalSlope+=slope[c];
	}
	// Broad swell must actually exist, while medium/fine cannot counterfeit it.
	CHECK(broad[0]/energy[0]>.25 && broad[0]/energy[0]<.55);
	CHECK(broad[1]==0 && broad[2]==0);
	CHECK(energy[0]>3*energy[1] && energy[1]>10*energy[2]);
	// Guard against recovering old height by amplifying the high-frequency slope.
	CHECK(std::sqrt(totalSlope)<.15 && std::sqrt(slope[2])<.10);
	printf("  FFT bands: height RMS %.8g/%.8g/%.8g; slope RMS %.8g/%.8g/%.8g; long power >512 %.3f%%\n",
		std::sqrt(energy[0])*WorldScale,std::sqrt(energy[1])*WorldScale,std::sqrt(energy[2])*WorldScale,
		std::sqrt(slope[0]),std::sqrt(slope[1]),std::sqrt(slope[2]),100*broad[0]/energy[0]);
}

TEST(fft_generated_spectrum_preserves_real_field_and_energy_over_time)
{
    // A/B experiment only: full Hasselmann spreading has both propagation branches;
    // its seeded RMS is an ensemble budget, not the one-way Phillips time-invariant norm.
    if(WaterCleanSpectrum::Enabled())return;
	using namespace WaterFftSpectrum;using Complex=std::complex<double>;
	const auto initial=InitialSpectrum();const unsigned n=Resolution,texels=n*n;
	const double times[]={0.0,2.75,61.0};
	for(unsigned c=0;c<Cascades;++c) for(double seconds:times) {
		double packedEnergy=0,evolvedEnergy=0,maxConjugateError=0;
		for(unsigned y=0;y<n;++y) for(unsigned x=0;x<n;++x) {
			const float *h=&initial[(c*texels+y*n+x)*4];
			const float *other=&initial[(c*texels+((n-y)%n)*n+(n-x)%n)*4];
			const double kx=2*Pi*(int(x)-int(n/2))/Sizes[c],ky=2*Pi*(int(y)-int(n/2))/Sizes[c];
			// Independently evolve the actual packed coefficients with the retained
			// dispersion. Conjugate symmetry gives a real spatial inverse transform.
			const Complex phase=std::polar(1.0,std::sqrt(9.81*std::hypot(kx,ky))*seconds);
			const Complex forward(h[0],h[1]),backward(h[2],h[3]);
			const Complex evolved=forward*phase+backward*std::conj(phase);
			const Complex opposite=Complex(other[0],other[1])*phase+Complex(other[2],other[3])*std::conj(phase);
			maxConjugateError=(std::max)(maxConjugateError,std::abs(evolved-std::conj(opposite)));
			packedEnergy+=std::norm(forward)+std::norm(backward);evolvedEnergy+=std::norm(evolved);
		}
		CHECK(maxConjugateError<1e-12);
		CHECK(std::abs(packedEnergy-evolvedEnergy)<1e-12*(1+packedEnergy));
		CHECK(std::abs(std::sqrt(evolvedEnergy)*WorldScale-HeightRms[c])<HeightRms[c]*2e-7);
	}
}

TEST(fft_filter_variance_matches_independent_discrete_box_averages)
{
	using namespace WaterFftSpectrum;
	const int modes[][2]={{1,0},{3,2},{19,-11},{83,47}};
	double largest=0;
	for(unsigned cascade=0;cascade<Cascades;++cascade) for(const auto &mode:modes) {
		std::vector<float> input(Resolution*Resolution*Cascades*4,0);
		const unsigned x=mode[0]+Resolution/2,y=mode[1]+Resolution/2;
		float *v=&input[((cascade*Resolution+y)*Resolution+x)*4];v[0]=.75f;v[1]=.25f;
		const auto table=WaterFftFiltering::UnresolvedSlopeVariance(input);
		// Explicitly average complex samples of one Fourier mode over the texel box.
		// This oracle does not use the production sine-ratio transfer function.
		const double kx=2*Pi*mode[0]/Sizes[cascade],ky=2*Pi*mode[1]/Sizes[cascade];
		const double power=(.75*.75+.25*.25)*(kx*kx+ky*ky);
		for(unsigned level=0;level<WaterFftFiltering::Levels;++level) {
			const unsigned width=1u<<level;std::complex<double> ax=0,ay=0;
			for(unsigned i=0;i<width;++i) {
				ax+=std::polar(1.0,2*Pi*mode[0]*i/Resolution);
				ay+=std::polar(1.0,2*Pi*mode[1]*i/Resolution);
			}
			const double retained=std::norm(ax/double(width))*std::norm(ay/double(width));
			const double expected=power*(1-retained),error=std::abs(table[level][cascade]-expected);
			largest=(std::max)(largest,error);CHECK(error<1e-10*(1+power));
			for(unsigned c=0;c<Cascades;++c) if(c!=cascade) CHECK(table[level][c]==0);
		}
	}
	const auto &table=WaterFftFiltering::SpectrumVariance();
	CHECK(&table==&WaterFftFiltering::SpectrumVariance());
	for(unsigned c=0;c<Cascades;++c) {
		CHECK(table[0][c]==0 && table[8][c]>0);
		for(unsigned l=1;l<WaterFftFiltering::Levels;++l)
			CHECK(std::isfinite(table[l][c]) && table[l][c]>=table[l-1][c]-1e-12 && table[l][c]<=table[8][c]+1e-12);
	}
	printf("  FFT unresolved slope power: independent discrete box error %.9g; per-cascade zero-LOD and bounded mip hierarchy checked\n",largest);
}

TEST(every_generated_program_reaches_sdl3_gpu)
{
	const char * spirv_val = getenv("ZH_SPIRV_VAL");
	const bool validating = spirv_val != NULL && *spirv_val != '\0';
	if (!validating) {
		printf("  SKIPPED spirv-val: ZH_SPIRV_VAL is not set (CMake found no spirv-val; install spirv-tools)\n");
	}

	// Metal only.  On Linux the SPIR-V is the program, and spirv-val is the check there is.
	SDL_GPUDevice * device = NULL;
#if defined(__APPLE__)
	if (SDL_Init(SDL_INIT_VIDEO)) {
		device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL, false, NULL);
	}
	if (device == NULL) {
		printf("  SKIPPED Metal: no GPU device in this session (%s)\n", SDL_GetError());
	}
#endif
	const bool metal = device != NULL;

	Tally reference, extra;
	memset(&reference, 0, sizeof(reference));
	memset(&extra, 0, sizeof(extra));

	const std::vector<ShaderCase> cases = Shader_Cases();
	for (size_t i = 0; i < cases.size(); ++i) {
		const ShaderCase & c = cases[i];
		Tally & t = c.Reference ? reference : extra;
		++t.programs;

		std::string hlsl;
		if (!Shader_Case_Generate(c, SHADER_CASE_SDL3_GPU, hlsl)) {
			printf("  %s: the generator refused the SDL3 target\n", c.Name.c_str());
			CHECK(false);
			continue;
		}
		++t.generated;

		std::vector<unsigned char> spirv;
		std::string log;
		if (!SDL3_Compile_HLSL_To_SPIRV(hlsl, c.VertexStage, spirv, log)) {
			printf("  %s: HLSL -> SPIR-V failed:\n%s\n", c.Name.c_str(), log.c_str());
			CHECK(false);
			continue;
		}
		++t.compiled;

		if (validating) {
			std::string output;
			if (validate(spirv_val, spirv, output)) {
				++t.validated;
			}
			else {
				printf("  %s: spirv-val refused it:\n%s\n", c.Name.c_str(), output.c_str());
				CHECK(false);
			}
		}

		std::string msl;
		if (!SDL3_Translate_SPIRV_To_MSL(spirv, c.VertexStage, msl, log)) {
			printf("  %s: SPIR-V -> MSL failed: %s\n", c.Name.c_str(), log.c_str());
			CHECK(false);
			continue;
		}
		++t.translated;

		unsigned samplers = 0, uniform_buffers = 0;
		SDL3_Shader_Slots(spirv, c.VertexStage, samplers, uniform_buffers);
		std::string why;
		if (slots_kept(msl, samplers, why)) {
			++t.slots_kept;
		}
		else {
			printf("  %s: slot contract broken in its MSL: %s\n", c.Name.c_str(), why.c_str());
			CHECK(false);
		}

		if (metal) {
			SDL_GPUShader * shader = SDL3_Create_Shader(device, spirv, c.VertexStage, log);
			if (shader != NULL) {
				++t.accepted;
				SDL_ReleaseGPUShader(device, shader);
			}
			else {
				printf("  %s: Metal refused it: %s\n", c.Name.c_str(), log.c_str());
				CHECK(false);
			}
		}
	}

	print_tally("reference set", reference, validating, metal);
	print_tally("beyond it", extra, validating, metal);
	CHECK_EQ(reference.programs, 46u);
	CHECK(extra.programs > 0);

	if (device != NULL) {
		SDL_DestroyGPUDevice(device);
	}
	SDL_Quit();
}

TEST(every_vertex_program_links_with_every_pixel_program_it_can_meet)
{
#if !defined(__APPLE__)
	printf("  SKIPPED pipeline linking: Metal only; on Linux the stages are checked by spirv-val alone\n");
#else
	SDL_GPUDevice * device = NULL;
	if (SDL_Init(SDL_INIT_VIDEO)) {
		device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL, true, NULL);
	}
	if (device == NULL) {
		printf("  SKIPPED pipeline linking: no GPU device in this session (%s)\n", SDL_GetError());
		return;
	}

	struct Built
	{
		std::string name;
		std::string hlsl;
		SDL_GPUShader * shader;
		bool engine;
	};
	std::vector<Built> vertex, pixel;
	const std::vector<ShaderCase> cases = Shader_Cases();
	for (size_t i = 0; i < cases.size(); ++i) {
		Built built;
		built.name = cases[i].Name;
		std::vector<unsigned char> spirv;
		std::string log;
		if (!Shader_Case_Generate(cases[i], SHADER_CASE_SDL3_GPU, built.hlsl)
			|| !SDL3_Compile_HLSL_To_SPIRV(built.hlsl, cases[i].VertexStage, spirv, log)) {
			CHECK(false);
			continue;
		}
		built.shader = SDL3_Create_Shader(device, spirv, cases[i].VertexStage, log);
		built.engine = cases[i].Kind == SHADER_CASE_ENGINE;
		if (built.shader == NULL) {
			CHECK(false);
			continue;
		}
		(cases[i].VertexStage ? vertex : pixel).push_back(built);
	}

	unsigned pairs = 0, linked = 0;
	for (size_t v = 0; v < vertex.size(); ++v) {
		std::vector<SDL_GPUVertexAttribute> attributes;
		Uint32 pitch = 0;
		if (!vertex_layout(vertex[v].hlsl, attributes, pitch)) {
			printf("  %s: no vertex layout could be read from its Input structure\n", vertex[v].name.c_str());
			CHECK(false);
			continue;
		}
		SDL_GPUVertexBufferDescription buffer;
		SDL_zero(buffer);
		buffer.pitch = pitch;
		buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
		SDL_GPUColorTargetDescription target;
		SDL_zero(target);
		target.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;

		for (size_t p = 0; p < pixel.size(); ++p) {
			if (vertex[v].engine && pixel[p].engine) continue;	// the game never draws that pair
			++pairs;
			SDL_GPUGraphicsPipelineCreateInfo info;
			SDL_zero(info);
			info.vertex_shader = vertex[v].shader;
			info.fragment_shader = pixel[p].shader;
			info.vertex_input_state.vertex_buffer_descriptions = &buffer;
			info.vertex_input_state.num_vertex_buffers = 1;
			info.vertex_input_state.vertex_attributes = &attributes[0];
			info.vertex_input_state.num_vertex_attributes = (Uint32)attributes.size();
			info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
			info.target_info.color_target_descriptions = &target;
			info.target_info.num_color_targets = 1;
			SDL_ClearError();
			SDL_GPUGraphicsPipeline * pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
			if (pipeline != NULL) {
				++linked;
				SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
			}
			else {
				printf("  %s + %s: Metal refused the pipeline: %s\n", vertex[v].name.c_str(), pixel[p].name.c_str(), SDL_GetError());
				CHECK(false);
			}
		}
	}
	printf("  %zu vertex x %zu pixel programs: %u pairs the game can form, %u linked on Metal\n", vertex.size(), pixel.size(),
		pairs, linked);
	CHECK(pairs > 0);
	CHECK_EQ(linked, pairs);

	for (size_t i = 0; i < vertex.size(); ++i) SDL_ReleaseGPUShader(device, vertex[i].shader);
	for (size_t i = 0; i < pixel.size(); ++i) SDL_ReleaseGPUShader(device, pixel[i].shader);
	SDL_DestroyGPUDevice(device);
	SDL_Quit();
#endif
}

namespace {
float opticalChannel(const WaterOpticalModel::RGB &rgb,int channel)
{
	return channel==0?rgb.r:(channel==1?rgb.g:rgb.b);
}
float displayedBed(float bed,float scatter,float transmission)
{
	return std::pow(std::pow(bed,2.2f)*transmission+scatter*(1.0f-transmission),1.0f/2.2f);
}
float displayedBedContrast(float transmission,float scatter)
{
	return (displayedBed(0.65f,scatter,transmission)-displayedBed(0.25f,scatter,transmission))/0.4f;
}
}

TEST(water_optics_shores_and_unclassified_pools_keep_existing_shallow_transmission)
{
	using namespace WaterOpticalModel;
	for (float river:{0.0f,0.25f,0.5f,1.0f}) for (float distance:{0.0f,0.25f,2.0f,5.0f,10.0f,20.0f,80.0f}) {
		const float materialPath=distance*(2.4f+(1.0f-2.4f)*river);
		const RGB original={std::exp(-materialPath*0.065f),std::exp(-materialPath*0.026f),std::exp(-materialPath*0.019f)};
		for (float opacity:{0.0f,0.5f,0.75f,1.0f}) for (float depth:{0.25f,2.7f,3.0f,10.0f}) {
			const RGB shore=Transmission(distance,river,0.0f,depth,opacity);
			CHECK(memcmp(&shore,&original,sizeof(RGB))==0);
			const RGB unauthored=Transmission(distance,river,1.0f,depth,0.0f);
			CHECK(memcmp(&unauthored,&original,sizeof(RGB))==0);
		}
	}
	CHECK(std::abs(OffshoreExtinction(2.7f,0.75f)-(-std::log(0.25f)/2.7f))<0.000001f);
	CHECK(std::abs(OffshoreExtinction(3.0f,1.0f)-(-std::log(0.01f)/3.0f))<0.000001f);
	const RGB zero=Transmission(0,0,1,0,1);
	CHECK(zero.r==1 && zero.g==1 && zero.b==1);
	CHECK(std::abs(displayedBed(0.43f,0.028f,zero.g)-0.43f)<0.000001f);
}

TEST(water_optics_authored_extinction_uses_unscaled_physical_ray_length)
{
	using namespace WaterOpticalModel;
	for (float distance:{0.25f,1.0f,3.2f,10.0f,40.0f}) for (float river:{0.0f,0.5f,1.0f}) {
		const RGB base=Transmission(distance,river,0,2.7f,0.75f);
		const RGB offshore=Transmission(distance,river,1,2.7f,0.75f);
		const RGB halfway=Transmission(distance,river,0.5f,2.7f,0.75f);
		const float authored=std::exp(-distance*OffshoreExtinction(2.7f,0.75f));
		for (int channel=0;channel<3;++channel) {
			const float a=opticalChannel(base,channel),b=opticalChannel(offshore,channel),m=opticalChannel(halfway,channel);
			CHECK(std::abs(b-a*authored)<0.000001f);
			CHECK(m>=b && m<=a);
			CHECK(std::abs(m*m-a*b)<0.000001f); // Optical thickness interpolates, not display colour.
		}
	}
}

TEST(water_optics_transmission_is_finite_bounded_and_monotone)
{
	using namespace WaterOpticalModel;
	const float infinity=std::numeric_limits<float>::infinity(),nan=std::numeric_limits<float>::quiet_NaN();
	const float inputs[]={-infinity,nan,-3,0,0.1f,0.5f,1,3,100,infinity};
	for (float distance:inputs) for (float river:inputs) for (float offshore:inputs)
		for (float depth:inputs) for (float opacity:inputs) {
		const RGB t=Transmission(distance,river,offshore,depth,opacity);
		CHECK(std::isfinite(t.r) && std::isfinite(t.g) && std::isfinite(t.b));
		CHECK(t.r>=0 && t.r<=1 && t.g>=0 && t.g<=1 && t.b>=0 && t.b<=1);
	}
	for (float river:{0.0f,1.0f}) for (float offshore:{0.0f,0.5f,1.0f}) {
		RGB previous=Transmission(0,river,offshore,2.7f,0.75f);
		for (int i=1;i<=1000;++i) {
			const RGB current=Transmission(i*0.5f,river,offshore,2.7f,0.75f);
			CHECK(current.r<=previous.r && current.g<=previous.g && current.b<=previous.b);
			previous=current;
		}
	}
}

TEST(water_optics_deep_water_converges_without_a_180_unit_visibility_plateau)
{
	using namespace WaterOpticalModel;
	for (float river:{0.0f,1.0f}) {
		const RGB at180=Transmission(180,river,0,3,0),at360=Transmission(360,river,0,3,0),deep=Transmission(100000,river,0,3,0);
		CHECK(at360.r<at180.r && at360.g<at180.g && at360.b<at180.b);
		CHECK(deep.r<1e-30f && deep.g<1e-30f && deep.b<1e-30f);
		CHECK(std::abs(displayedBed(0.65f,0.041f,deep.b)-std::pow(0.041f,1.0f/2.2f))<0.000001f);
	}
	for (float distance:{0.0f,1.0f,10.0f,100.0f}) {
		const RGB t=Transmission(distance,0,1,3,1);
		// A bed already equal to the scattering radiance must not brighten/darken with distance.
		const float scatter=0.028f,displayScatter=std::pow(scatter,1.0f/2.2f);
		CHECK(std::abs(displayedBed(displayScatter,scatter,t.g)-displayScatter)<0.000001f);
	}
}

TEST(water_optics_authored_offshore_examples_hide_bed_in_display_space)
{
	using namespace WaterOpticalModel;
	const float scatter[3]={0.002f,0.028f,0.041f};
	// Optical interpretations of the maps' existing artistic settings: mission water at Z=7
	// has a ~10-unit ray, opacity .75 at reference depth 2.7; shell water at Z=21 has ~2.25
	// units of vertical depth and a ~3.2-unit ray, opacity 1 at reference depth 3.
	const float scenarios[][3]={{10.0f,0.75f,2.7f},{3.2f,1.0f,3.0f}};
	for (const auto &scenario:scenarios) {
		const RGB shore=Transmission(scenario[0],0,0,scenario[2],scenario[1]);
		const RGB offshore=Transmission(scenario[0],0,1,scenario[2],scenario[1]);
		for (int channel=0;channel<3;++channel) {
			CHECK(displayedBedContrast(opticalChannel(offshore,channel),scatter[channel])<0.05f);
			CHECK(displayedBedContrast(opticalChannel(offshore,channel),scatter[channel])<
				displayedBedContrast(opticalChannel(shore,channel),scatter[channel]));
		}
	}
}

TEST(water_material_clarity_restores_shallow_scenery_without_losing_depth_absorption)
{
    using namespace WaterOpticalModel;
    // SW's original floor is ~1.875 units below Z=5; the angled view has a longer ray.
    // Test material contrast, not just a coefficient: stonework must remain distinguishable.
    const RGB opaque=Transmission(3.2f,0,1,3,1);
    const RGB clear=Transmission(3.2f,0,1,3,1,.9f);
    const RGB source=ScatteringSource(0,1,1,.5f);
    CHECK(displayedBedContrast(clear.g,source.g)>.45f);
    CHECK(displayedBedContrast(clear.g,source.g)>5*displayedBedContrast(opaque.g,source.g));
    for(float clarity:{0.f,.5f,.9f,1.f}) {
        RGB previous=Transmission(0,0,1,3,1,clarity);
        for(float distance:{.25f,1.f,3.2f,10.f,50.f,500.f}) {
            const RGB current=Transmission(distance,0,1,3,1,clarity);
            CHECK(current.r<=previous.r && current.g<=previous.g && current.b<=previous.b);
            previous=current;
        }
        CHECK(previous.b<1e-9f);
    }
    const RGB natural=Transmission(12,0,0,3,1),maximum=Transmission(12,0,1,3,1,1);
    CHECK(memcmp(&natural,&maximum,sizeof(RGB))==0);
    for(float invalid:{-1.f,std::numeric_limits<float>::quiet_NaN()}) {
        const RGB unchanged=Transmission(3.2f,0,1,3,1,invalid);
        CHECK(memcmp(&opaque,&unchanged,sizeof(RGB))==0);
    }
}

TEST(water_clarity_geography_preserves_shelves_but_rejects_flat_offshore_basins)
{
    using namespace WaterOpticalModel;
    // Terrain samples from the two ruins locations: a raised bed surrounded by
    // lower wet terrain. The central shelf is fully eligible; the southern ledge fades.
    CHECK_EQ(ClarityEligibility(1.875f,5.0f,1),1.0f);
    const float southern=ClarityEligibility(3.275f,5.0f,1);
    CHECK(southern>.8f && southern<.9f);
    CHECK_EQ(ClarityEligibility(1.875f,1.875f,1),0.0f); // uniformly shallow open sea
    CHECK_EQ(ClarityEligibility(1.875f,2.375f,1),0.0f); // tiny height noise is not a shelf
    CHECK_EQ(ClarityEligibility(1.875f,1.875f,0),1.0f); // enclosed/nearshore shallow pool
    CHECK_EQ(ClarityEligibility(1.875f,1.875f,.25f),.75f);
    for (float offshore:{0.f,.5f,1.f}) for (float terrainDepth:{ClarityMaximumDepth,6.f,7.f,50.f}) {
        CHECK_EQ(ClarityEligibility(terrainDepth,terrainDepth+.625f,offshore),0.0f);
        CHECK_EQ(ClarityEligibility(terrainDepth,terrainDepth+100.f,offshore),0.0f);
    }
    // A short ray may hit a hull in deep water. Classification still uses the
    // terrain underneath it, leaving authored opacity intact for every hit distance.
    const float basin=ClarityEligibility(6.375f,7.f,1);
    for (float sceneRay:{.1f,.5f,3.2f,10.f}) {
        const RGB baseline=Transmission(sceneRay,0,1,3,1);
        const RGB classified=Transmission(sceneRay,0,1,3,1,.9f*basin);
        CHECK(memcmp(&baseline,&classified,sizeof(RGB))==0);
    }
    const float invalids[]={std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()};
    for (float invalid:invalids) {
        CHECK_EQ(ClarityEligibility(invalid,5,1),0.0f);
        CHECK_EQ(ClarityEligibility(2,invalid,1),0.0f);
        CHECK_EQ(ClarityEligibility(2,5,invalid),0.0f);
    }
}

TEST(water_clarity_geography_blends_continuously_across_depth_relief_and_offshore)
{
    using namespace WaterOpticalModel;
    float previousDepth=1,previousRelief=0,previousOffshore=1;
    for (int i=0;i<=400;++i) {
        const float t=i/400.f;
        const float depth=ClarityEligibility(2.5f+3*t,4.5f+3*t,1);
        const float relief=ClarityEligibility(2,2+.5f+t,1);
        const float offshore=ClarityEligibility(2,2,t);
        CHECK(depth>=0 && depth<=previousDepth && previousDepth-depth<.004f);
        CHECK(relief>=previousRelief && relief<=1 && relief-previousRelief<.004f);
        CHECK(offshore>=0 && offshore<=previousOffshore && previousOffshore-offshore<.004f);
        previousDepth=depth;previousRelief=relief;previousOffshore=offshore;
    }
    CHECK_EQ(previousDepth,0.0f);
    CHECK_EQ(previousRelief,1.0f);
    CHECK_EQ(previousOffshore,0.0f);
    // Moving either input through a threshold cannot introduce a visible step.
    const float epsilon=.0001f;
    for (float depth:{ClarityShallowDepth,ClarityMaximumDepth})
        CHECK_NEAR(ClarityEligibility(depth-epsilon,depth+2,1),ClarityEligibility(depth+epsilon,depth+2,1),.00001f);
    for (float relief:{ClarityReliefStart,ClarityReliefFull})
        CHECK_NEAR(ClarityEligibility(2,2+relief-epsilon,1),ClarityEligibility(2,2+relief+epsilon,1),.00001f);
}

TEST(water_optical_ray_correction_preserves_camera_rays_and_zero_offshore)
{
	using namespace WaterOpticalModel;
	for (float vz:{.25f,.5f,.8f,1.0f}) for (float delta:{-3.0f,-.7f,0.0f,.4f,2.0f})
		for (float offshore:{0.0f,.25f,.5f,1.0f}) {
			const float vx=std::sqrt(1-vz*vz),shift=RayShift(delta,vz,offshore,7,100,100);
			const float x=5+vx*shift,z=12+vz*shift;
			// Independent intersection with a horizontal analytic surface: sufficient room to both
			// the camera and the scene means the new point must land exactly at its blended height.
			CHECK(std::abs(z-(12+delta*offshore))<0.000003f);
			CHECK(std::abs((x-5)*vz-(z-12)*vx)<0.000003f); // parallel to the same camera ray
			const float sceneX=5-vx*100,sceneZ=12-vz*100;
			const float distance=std::sqrt((x-sceneX)*(x-sceneX)+(z-sceneZ)*(z-sceneZ));
			CHECK(std::abs(distance-(100+shift))<0.00003f);
			if (offshore==0) {
				CHECK(shift==0 && x==5 && z==12);
				const RGB before=Transmission(100,0,0,3,.75f),after=Transmission(100+shift,0,0,3,.75f);
				CHECK(before.r==after.r && before.g==after.g && before.b==after.b);
			}
		}
}

TEST(water_optical_ray_correction_cannot_cross_scene_hits_or_the_camera)
{
	using namespace WaterOpticalModel;
	for (float delta:{-1000000.0f,-100.0f,-1.0f,0.0f,1.0f,100.0f,1000000.0f})
		for (float vz:{-.8f,0.0f,.001f,.05f,.2f,.8f,1.0f})
			for (float offshore:{0.0f,.25f,.5f,1.0f})
				for (float hit:{0.0f,.01f,.08f,.2f,2.0f,50.0f})
					for (float camera:{0.0f,.04f,.08f,.3f,12.0f,100.0f}) {
						const float shift=RayShift(delta,vz,offshore,7,hit,camera);
						CHECK(std::isfinite(shift));
						CHECK(std::abs(shift)<=70.00001f); // 2*7 height / .2 grazing denominator
						CHECK(hit+shift>=std::min(hit,RaySurfaceMargin)-0.00001f);
						CHECK(camera-shift>=std::min(camera,RaySurfaceMargin)-0.00001f);
						if (vz<=0 || offshore==0) CHECK(shift==0);
					}
	const float nan=std::numeric_limits<float>::quiet_NaN(),inf=std::numeric_limits<float>::infinity();
	for (float invalid:{nan,inf,-inf}) {
		CHECK(RayShift(invalid,.8f,1,7,10,100)==0);
		CHECK(RayShift(1,invalid,1,7,10,100)==0);
		CHECK(std::isfinite(RayShift(-1,.8f,1,7,invalid,100)));
		CHECK(std::isfinite(RayShift(1,.8f,1,7,10,invalid)));
		CHECK(std::isfinite(RayShift(1,.8f,invalid,7,10,100)));
		CHECK(std::isfinite(RayShift(1,.8f,1,invalid,10,100)));
	}
}

TEST(water_optical_ray_correction_keeps_submerged_objects_clearer_than_the_bed)
{
	using namespace WaterOpticalModel;
	// An object lies .25 along the rendered camera ray and the terrain lies 4 units away. The
	// analytic trough would move the surface 2.5 units along that ray, behind the close object.
	const float objectShift=RayShift(-2,.8f,1,7,.25f,100),bedShift=RayShift(-2,.8f,1,7,4,100);
	const float objectGap=.25f+objectShift,bedGap=4+bedShift;
	CHECK(std::abs(objectGap-.08f)<0.000001f && std::abs(bedGap-1.5f)<0.000001f);
	const RGB object=Transmission(objectGap,0,1,3,.75f),bed=Transmission(bedGap,0,1,3,.75f);
	CHECK(object.r>bed.r && object.g>bed.g && object.b>bed.b);
	// Armed control reproduces the old bug: a length() taken after passing the hit becomes
	// positive again and makes the near object *darker* than the farther bed.
	const RGB crossed=Transmission(std::abs(.25f-2.5f),0,1,3,.75f);
	CHECK(crossed.r<bed.r && crossed.g<bed.g && crossed.b<bed.b);
	CHECK(RayShift(-2,.8f,1,7,.03f,100)==0); // preserve a hit closer than the safety margin
	CHECK(std::abs(RayShift(2,.8f,1,7,10,.3f)-.22f)<0.000001f);
}

TEST(water_optics_shared_hlsl_compiles_and_translates_without_gpu_execution)
{
	std::string hlsl=WaterOpticalModel::GetHlslSource();
	hlsl+="float4 main(float4 position : SV_Position) : SV_Target { float shift=WaterOpticalRayShift(position.x,.8,position.z,7,10,100); return float4(WaterOpticalTransmission(abs(position.x), position.y, position.z, 2.7, 0.75), shift); }\n";
	std::vector<unsigned char> spirv;
	std::string log,msl;
	const bool compiled=SDL3_Compile_HLSL_To_SPIRV(hlsl,false,spirv,log);
	if (!compiled) printf("  water optics HLSL compilation failed: %s\n",log.c_str());
	CHECK(compiled);
	if (!compiled) return;
	const char *spirvVal=getenv("ZH_SPIRV_VAL");
	if (spirvVal && *spirvVal) {
		std::string output;
		const bool valid=validate(spirvVal,spirv,output);
		if (!valid) printf("  water optics SPIR-V validation failed: %s\n",output.c_str());
		CHECK(valid);
	}
	const bool translated=SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,log);
	if (!translated) printf("  water optics MSL translation failed: %s\n",log.c_str());
	CHECK(translated);
}

TEST(water_source_zero_path_keeps_transmitted_scene_independent_of_face_lighting)
{
    using namespace WaterOpticalModel;
    const RGB scene={.17f,.38f,.61f};
    unsigned oldControls=0;
    for(float river:{0.0f,.25f,1.0f})for(float rawOcean:{0.0f,.5f,1.0f})
    for(float daylight:{0.0f,.5f,1.0f})for(float face:{0.0f,.25f,1.0f})for(float caustic:{.82f,1.0f,1.55f}) {
        const float offshore=rawOcean*(1-river);
        const RGB source=ScatteringSource(river,offshore,daylight,face);
        const RGB body=Body(scene,Transmission(0,river,offshore,3,.75f),source,caustic,1);
        for(int c=0;c<3;++c)CHECK(std::abs(opticalChannel(body,c)-opticalChannel(scene,c)*caustic)<1e-6f);
        // The pre-fix face multiplier also scales scene at T=1; an offshore face must expose it.
        if(offshore==1 && face==0) {
            const float oldRed=scene.r*caustic*.4f;
            CHECK(std::abs(body.r-oldRed)>.05f);++oldControls;
        }
    }
    CHECK(oldControls>0);
}

TEST(water_source_face_lighting_does_not_change_transmitted_object_contrast)
{
    using namespace WaterOpticalModel;
    const RGB a={.72f,.51f,.29f},b={.12f,.08f,.04f};
    for(float path:{.1f,1.0f,4.0f,12.0f})for(float offshore:{0.0f,.4f,1.0f})
    for(float caustic:{.82f,1.0f,1.55f}) {
        const RGB t=Transmission(path,0,offshore,3,.75f);
        RGB contrasts[2];
        for(int f=0;f<2;++f) {
            const RGB source=ScatteringSource(0,offshore,1,float(f));
            const RGB ba=Body(a,t,source,caustic,1),bb=Body(b,t,source,caustic,1);
            contrasts[f]={ba.r-bb.r,ba.g-bb.g,ba.b-bb.b};
            for(int c=0;c<3;++c) {
                const float expected=(opticalChannel(a,c)-opticalChannel(b,c))*opticalChannel(t,c)*caustic;
                CHECK(std::abs(opticalChannel(contrasts[f],c)-expected)<2e-6f);
            }
        }
        CHECK(std::abs(contrasts[0].r-contrasts[1].r)<2e-6f);
        CHECK(std::abs(contrasts[0].g-contrasts[1].g)<2e-6f);
        CHECK(std::abs(contrasts[0].b-contrasts[1].b)<2e-6f);
    }
}

TEST(water_source_deep_limit_fallback_and_radiance_equilibrium)
{
    using namespace WaterOpticalModel;
    const RGB scene={.71f,.31f,.13f};
    for(float river:{0.0f,1.0f})for(float ocean:{0.0f,.5f,1.0f})for(float face:{0.0f,.4f,1.0f}) {
        const float offshore=ocean*(1-river);
        const RGB source=ScatteringSource(river,offshore,.7f,face);
        for(float path:{0.0f,.1f,3.0f,20.0f,100000.0f}) {
            const RGB t=Transmission(path,river,offshore,3,.75f);
            const RGB equilibrium=Body(source,t,source,1,1),fallback=Body(scene,t,source,1.5f,0);
            for(int c=0;c<3;++c) {
                CHECK(std::abs(opticalChannel(equilibrium,c)-opticalChannel(source,c))<1e-7f);
                CHECK(std::abs(opticalChannel(fallback,c)-opticalChannel(source,c))<1e-7f);
            }
            if(path>1000) {
                const RGB deep=Body(scene,t,source,1.5f,1);
                for(int c=0;c<3;++c)CHECK(std::abs(opticalChannel(deep,c)-opticalChannel(source,c))<1e-7f);
            }
        }
    }
}

TEST(water_source_context_is_continuous_and_does_not_gate_offshore_twice)
{
    using namespace WaterOpticalModel;
    const RGB clear=MaterialSource(0,0),ocean=MaterialSource(0,1),river=MaterialSource(1,0);
    // Migration checks pin existing art endpoints; they intentionally do not derive expected
    // values from the new preset constants, which would allow an accidental retint to self-pass.
    CHECK(std::abs(clear.r-.002f)<1e-8f && std::abs(clear.g-.028f)<1e-8f && std::abs(clear.b-.041f)<1e-8f);
    CHECK(std::abs(ocean.r-.002f)<1e-8f && std::abs(ocean.g-.035f)<1e-8f && std::abs(ocean.b-.075f)<1e-8f);
    CHECK(river.r==clear.r && river.g==clear.g && river.b==clear.b);
    RGB previous=clear;
    for(int i=1;i<=100;++i) {
        const float offshore=i/100.0f;const RGB current=MaterialSource(0,offshore);
        for(int c=0;c<3;++c) {
            const float lo=opticalChannel(clear,c),hi=opticalChannel(ocean,c),value=opticalChannel(current,c);
            CHECK(value>=std::min(lo,hi)-1e-8f && value<=std::max(lo,hi)+1e-8f);
            CHECK(std::abs(value-opticalChannel(previous,c))<=std::abs(hi-lo)/100+1e-7f);
        }
        previous=current;
    }
    // Valid continuous context: river .4 + effective offshore .6 = 1. River currently shares
    // the clear source, so changing the river share cannot shrink this already-gated ocean share.
    const RGB partial=MaterialSource(.4f,.6f),ungated=MaterialSource(0,.6f);
    CHECK(std::abs(partial.r-ungated.r)<1e-8f && std::abs(partial.g-ungated.g)<1e-8f && std::abs(partial.b-ungated.b)<1e-8f);
    const RGB capped=MaterialSource(1,1);CHECK(capped.r==river.r && capped.g==river.g && capped.b==river.b);
    // Shared source colour does not erase the existing river/standing-water transmission distinction.
    const RGB riverT=Transmission(5,1,0,3,.75f),poolT=Transmission(5,0,0,3,.75f);
    CHECK(riverT.r>poolT.r && riverT.g>poolT.g && riverT.b>poolT.b);
}

TEST(water_hull_slices_actual_triangles_at_water_not_the_deck_or_collision_box)
{
	using namespace WaterHullModel;
	// An asymmetric, tapered hull widens from 10 below water to 30 at its elevated deck.
	// At z=0 its waterline must be exactly half way: width20, not the deck/collision width30.
	const Point outline[]={{-40,-10},{20,-10},{40,0},{20,10},{-40,10}};
	std::vector<Point> intersections;
	for(unsigned i=0;i<5;++i) {
		const Point a=outline[i],b=outline[(i+1)%5];
		const Point3 lowA={a.x,a.y,-5},lowB={b.x,b.y,-5};
		const Point3 highA={a.x,a.y*3,5},highB={b.x,b.y*3,5};
		CHECK(SliceTriangle(lowA,lowB,highB,intersections));
		CHECK(SliceTriangle(lowA,highB,highA,intersections));
	}
	const Polygon hull=BuildPolygon(intersections);
	// The slanted bow quad is not planar: its authored triangle diagonal intersects at
	// (30,15), outside the straight line joining (40,0) and (20,20). Keep that real mesh kink.
	CHECK(hull.count==6 && hull.error<0.0001f);
	CHECK(std::abs(SignedDistance({30,15},hull))<0.0001f);
	CHECK(std::abs(SignedDistance({0,20},hull))<0.0001f);
	CHECK(std::abs(SignedDistance({0,25},hull)-5)<0.0001f);
	CHECK(std::abs(SignedDistance({0,0},hull)+20)<0.0001f);
	CHECK(SignedDistance({38,10},hull)>0); // pointed bow, not a rectangular collision box
	CHECK(SignedDistance({-38,10},hull)<0); // broad stern retained
	const Polygon wrongDeck=BuildPolygon({{-40,-30},{20,-30},{40,0},{20,30},{-40,30}});
	CHECK(SignedDistance({0,25},wrongDeck)<0); // armed deck-footprint control
	std::vector<Point> dry;
	CHECK(SliceTriangle({0,0,1},{1,0,2},{0,1,3},dry));CHECK(dry.empty());
	CHECK(SliceTriangle({0,0,0},{10,0,0},{0,10,0},dry));CHECK(BuildPolygon(dry).count==3);
}

TEST(water_hull_contours_have_bounded_cost_and_report_simplification_error)
{
	using namespace WaterHullModel;
	std::vector<Point> ellipse;
	for(unsigned i=0;i<256;++i) {
		const float angle=float(i)*6.28318530718f/256;
		ellipse.push_back({283.0f*std::cos(angle),36.0f*std::sin(angle)});
	}
	const Polygon reduced=BuildPolygon(ellipse);
	CHECK(reduced.count==MaxVertices && reduced.error>0 && reduced.error<6);
	float independentlyMeasured=0;
	for(Point p:ellipse) independentlyMeasured=std::max(independentlyMeasured,SignedDistance(p,reduced));
	CHECK(std::abs(independentlyMeasured-reduced.error)<0.0001f);
	for(unsigned i=0;i<reduced.count;++i) {
		const Point p=reduced.points[i];
		CHECK(p.x*p.x/(283*283)+p.y*p.y/(36*36)<1.00001f);
	}
	CHECK(BuildPolygon({{0,0},{1,1},{2,2}}).count==0);
	CHECK(BuildPolygon({{0,0},{0,0},{0,0}}).count==0);
	ellipse.resize(MaxSlicePoints+1);CHECK(BuildPolygon(ellipse).count==0);
	std::vector<Point> full(MaxSlicePoints);
	CHECK(!SliceTriangle({0,0,-1},{1,0,1},{0,1,1},full));CHECK(full.size()==MaxSlicePoints);
	std::vector<Point> invalid;
	CHECK(!SliceTriangle({0,0,0},{1,std::numeric_limits<float>::quiet_NaN(),0},{0,1,0},invalid));
}

TEST(water_hull_packing_rotation_damping_and_distinct_water_levels)
{
	using namespace WaterHullModel;
	Hull hull;
	hull.data[0][0]=3028;hull.data[0][1]=588;hull.data[0][2]=7;hull.data[0][3]=4;
	hull.data[1][0]=0;hull.data[1][1]=-1;hull.data[1][2]=100;hull.data[1][3]=20;
	const Point p[]={{-100,-20},{100,-20},{100,20},{-100,20}};
	for(unsigned i=0;i<4;++i) {hull.data[4+i/2][(i%2)*2]=p[i].x;hull.data[4+i/2][(i%2)*2+1]=p[i].y;}
	CHECK(Damping(hull,3028,588,7)==0);
	CHECK(Damping(hull,3028,588,9)==1); // another water plane cannot flatten this one
	CHECK(Damping(hull,3052.5f,588,7)==0.5f);
	CHECK(Damping(hull,3057,588,7)==1);
	CHECK(Damping(hull,10000,10000,7)==1);
	for(float blend:{0.0f,.25f,.5f,1.0f}) {
		const float atten=1+(Damping(hull,3052.5f,588,7)-1)*blend;
		CHECK(std::abs(atten-(1-.5f*blend))<0.000001f);
	}
	const Point bowWorld={3028,488};
	const Point local=LocalPoint(hull,bowWorld.x,bowWorld.y);
	CHECK(local.x==100 && local.y==0); // authored negative-X bow can become positive local bow
	CHECK(sizeof(Hull)==RegistersPerHull*16);
}

TEST(water_hull_shared_distance_hlsl_compiles_and_translates)
{
	std::string hlsl="cbuffer Hulls : register(b0, space3) { float4 HullData[80]; };\n";
	hlsl+=WaterHullModel::GetHlslSource();
	hlsl+="float4 main(float4 position : SV_Position) : SV_Target { return WaterHullSignedDistance(position.xy,70,12); }\n";
	std::vector<unsigned char> spirv;std::string log,msl;
	const bool compiled=SDL3_Compile_HLSL_To_SPIRV(hlsl,false,spirv,log);
	if(!compiled) printf("  hull HLSL compilation failed: %s\n",log.c_str());
	CHECK(compiled);if(!compiled) return;
	const bool translated=SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,log);
	if(!translated) printf("  hull HLSL MSL translation failed: %s\n",log.c_str());
	CHECK(translated);
}

TEST(water_macro_swell_gradients_and_curvature_include_warp_and_packet_derivatives)
{
	using namespace WaterSurfaceModel;
	unsigned gradientControls=0,curvatureControls=0;
	for(float time:{0.0f,1.7f,12.0f,38.0f}) for(float x:{-80.0f,0.0f,17.0f}) for(float y:{-21.0f,0.0f,43.0f}) {
		const OceanSurface s=EvaluateOceanSwell(x,y,time);
		const float step=.125f;
		const float xp=EvaluateOceanSwell(x+step,y,time).height,xm=EvaluateOceanSwell(x-step,y,time).height;
		const float yp=EvaluateOceanSwell(x,y+step,time).height,ym=EvaluateOceanSwell(x,y-step,time).height;
		CHECK(std::abs((xp-xm)/(2*step)-s.dx)<.0015f);
		CHECK(std::abs((yp-ym)/(2*step)-s.dy)<.0015f);
		CHECK(std::abs((xp+xm+yp+ym-4*s.height)/(step*step)-s.laplacian)<.0015f);
		const float q0=x*.0241f+y*.0157f-time*.23f+.4f,q1=x*-.0173f+y*.0299f-time*.19f+2.1f;
		const float s0=std::sin(q0),s1=std::sin(q1),px=x+5*s0,py=y+4*s1,envelope=.86f+.14f*s0*s1;
		float wrongX=0,wrongY=0,wrongLaplacian=0,height=0;
#define TEST_MACRO_SWELL(kx,ky,amplitude,omega,phase) if((kx)*(kx)+(ky)*(ky)<.18f) { \
		const float p=px*(kx)+py*(ky)-time*(omega)+(phase),sn=std::sin(p),cs=std::cos(p); \
		height+=(amplitude)*(sn+.16f*sn*cs); \
		const float derivative=(amplitude)*(cs+.16f*(cs*cs-sn*sn)); \
		wrongX+=derivative*(kx);wrongY+=derivative*(ky); \
		wrongLaplacian+=(amplitude)*(-sn-.64f*sn*cs)*((kx)*(kx)+(ky)*(ky)); }
		WATER_OCEAN_MODES(TEST_MACRO_SWELL)
#undef TEST_MACRO_SWELL
		CHECK(std::abs(height*envelope-s.height)<.000001f);
		if(std::max(std::abs(wrongX*envelope-s.dx),std::abs(wrongY*envelope-s.dy))>.002f) ++gradientControls;
		if(std::abs(wrongLaplacian*envelope-s.laplacian)>.002f) ++curvatureControls;
	}
	CHECK(gradientControls>=8 && curvatureControls>=8);
}

TEST(foam_environment_positive_quadrature_preserves_energy_without_renormalizing)
{
	using namespace WaterFoamEnvironment;
	const Table white=Build([](Vector){return RGB{1,1,1};});
	const Table dark=Build([](Vector){return RGB{0,0,0};});
	// Independent analytic irradiance: for L(w)=1+.5*w.z, E/pi=1+n.z/3.
	// A coloured HDR environment also proves neither radiance nor irradiance is saturated.
	const Table gradient=Build([](Vector w){const double a=1+.5*w.z;return RGB{2*a,.75*a,3.5*a};});
	double maximumLoss=0,maximumWhiteLoss=0;unsigned finiteBinLosses=0;
	for(unsigned i=0;i<256;++i) {
		const double z=1-2*(i+.5)/256,phase=i*2.399963229728653,r=std::sqrt(1-z*z);
		const Vector n={r*std::cos(phase),r*std::sin(phase),z};
		const RGB unit=Evaluate(white,n),black=Evaluate(dark,n),colour=Evaluate(gradient,n);
		CHECK(unit.r>=0 && unit.g>=0 && unit.b>=0);
		CHECK(unit.r<=1.00002 && unit.g<=1.00002 && unit.b<=1.00002);
		CHECK(black.r==0 && black.g==0 && black.b==0);
		const double exact=1+z/3,values[3]={colour.r/2,colour.g/.75,colour.b/3.5};
		for(double value:values) {
			CHECK(std::isfinite(value) && value>=0 && value<=exact+.00002);
			const double loss=(exact-value)/exact;if(loss>maximumLoss)maximumLoss=loss;
		}
		if(1-unit.r>maximumWhiteLoss)maximumWhiteLoss=1-unit.r;
		if(1-unit.r>.001)++finiteBinLosses;
	}
	// Retain the measured finite-bin loss. A renormalized approximation could pass
	// positivity while incorrectly increasing the current bright cloud's incident energy.
	CHECK(finiteBinLosses>64);
	CHECK(maximumLoss<.10 && maximumWhiteLoss<.10);
	const RGB up=Evaluate(white,{0,0,1}),down=Evaluate(white,{0,0,-1});
	CHECK(std::abs(up.r-1)<1e-12 && std::abs(down.r-1)<1e-12);
	printf("  foam environment constant/linear maximum finite-bin losses %.6g/%.6g\n",maximumWhiteLoss,maximumLoss);
}

TEST(foam_environment_canonical_rotation_daylight_and_generated_constants_are_stable)
{
	using namespace WaterFoamEnvironment;
	CHECK(&CachedTable()==&CachedTable());
	CHECK(&HlslSource()==&HlslSource());
	CHECK(HlslSource().find("waterFoamSkyMoments[144]")!=std::string::npos);
	CHECK(HlslSource().find("i<48")!=std::string::npos);
	// Rotate sun azimuth and normal together. Adding the inverse of oceanSky's small
	// sun-axis bias retains exactly the same canonical direction at every orientation.
	const Vector canonical={.3,.4,std::sqrt(.75)};
	const RGB expected=Evaluate(CachedTable(),canonical);
	for(double angle:{0.0,.2,1.7,3.1,5.4})for(double day:{0.0,.4,1.0}) {
		const double x=std::cos(angle),y=std::sin(angle),scale=.06+.94*day;
		const Vector normal={canonical.x*x-canonical.y*y,canonical.x*y+canonical.y*x,canonical.z};
		const RGB actual=Evaluate(normal,{x-.00001,y,.45},day);
		CHECK(std::abs(actual.r-expected.r*scale)<1e-12);
		CHECK(std::abs(actual.g-expected.g*scale)<1e-12);
		CHECK(std::abs(actual.b-expected.b*scale)<1e-12);
	}
	// All normals, including overturned FFT tangents, receive nonnegative radiance.
	for(unsigned i=0;i<128;++i) {
		const double z=1-2*(i+.5)/128,phase=i*2.399963229728653,r=std::sqrt(1-z*z);
		const RGB value=Evaluate(CachedTable(),{r*std::cos(phase),r*std::sin(phase),z});
		CHECK(std::isfinite(value.r) && value.r>=0 && std::isfinite(value.g) && value.g>=0 && std::isfinite(value.b) && value.b>=0);
	}
}

#include "Platform/WaterShoreOverlay.h"
TEST(authored_surf_wrapper_compiles_with_original_fixed_function_fog_and_alpha)
{
    CombinerDescription d={};d.StageCount=2;d.PixelPipeline.FogEnabled=true;
    d.PixelPipeline.AlphaTestEnabled=true;d.PixelPipeline.AlphaFunction=FF_CMP_GREATER;
    for(unsigned i=0;i<2;++i) {
        auto &s=d.Stages[i];s.TextureBound=true;s.TextureCoordinateIndex=i;
        s.ColourOperation=FF_TOP_MODULATE;s.ColourArgument1=FF_TA_TEXTURE;s.ColourArgument2=FF_TA_CURRENT;
        s.AlphaOperation=i==0?FF_TOP_MODULATE:FF_TOP_SELECTARG2;s.AlphaArgument1=FF_TA_TEXTURE;s.AlphaArgument2=FF_TA_CURRENT;
    }
    std::string source;CHECK(CombinerShader_Generate(d,COMBINER_SHADER_TARGET_D3D11,source));
    const std::string original=source;CHECK(WaterShoreOverlay::WrapPixel(source));
    CHECK(source.find("shoreOriginalPixel(input)")!=std::string::npos);
    CHECK(source.find("result.a*=1-shoreReplacement")!=std::string::npos);
    CHECK(SDL3_Shader_Retarget(source,false));
    std::vector<unsigned char> spirv;std::string log,msl;
    const bool compiled=SDL3_Compile_HLSL_To_SPIRV(source,false,spirv,log);
    if(!compiled)printf("  authored surf wrapper: %s\n",log.c_str());CHECK(compiled);if(!compiled)return;
    unsigned samplers=0,buffers=0;SDL3_Shader_Slots(spirv,false,samplers,buffers);
    CHECK(samplers<=8 && buffers==1);
    CHECK(SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,log));
    std::string bad="not a generated combiner";const std::string saved=bad;
    CHECK(!WaterShoreOverlay::WrapPixel(bad));CHECK(bad==saved);
}


#if defined(__linux__)
// Full Modern shader integration, including its optional production diagnostics.
TEST(shore_source_terms_reports_actual_front_and_is_absent_from_normal_source)
{
    struct RestoreDebug {
        bool had;std::string value;
        RestoreDebug(){const char*p=getenv("ZH_WATER_DEBUG");had=p!=nullptr;value=p?p:"";}
        ~RestoreDebug(){if(had)setenv("ZH_WATER_DEBUG",value.c_str(),1);else unsetenv("ZH_WATER_DEBUG");}
    }restore;
    for(auto program:{ENGINE_SHADER_WATER_TRAPEZOID,ENGINE_SHADER_WATER_RIVER}) {
        PixelPipelineDescription description={};std::string normal,diagnostic;
        CHECK(unsetenv("ZH_WATER_DEBUG")==0);
        CHECK(EngineShader_Pixel_Program(program,description,normal,COMBINER_SHADER_TARGET_SDL3_GPU));
        CHECK(setenv("ZH_WATER_DEBUG","shore-source-terms",1)==0);
        CHECK(EngineShader_Pixel_Program(program,description,diagnostic,COMBINER_SHADER_TARGET_SDL3_GPU));
        const std::string start="\n    // Shore source attribution (M5i):";
        const std::string finish="    // End shore source attribution. Only the opt-in diagnostic recomputes residence.\n";
        const size_t begin=diagnostic.find(start),end=diagnostic.find(finish,begin);
        CHECK(begin!=std::string::npos&&end!=std::string::npos);
        if(begin==std::string::npos||end==std::string::npos)continue;
        const std::string block=diagnostic.substr(begin,end+finish.size()-begin);
        CHECK(block.find("waterShoreFrontFresh(shoreRate,sourceTermsFront.y)")!=std::string::npos);
        CHECK(block.find("shoreSupport)*fixedShoreFront.x")!=std::string::npos);
        CHECK(block.find("waterShoreFresh(")==std::string::npos); // no accidental old-cap normalization
        CHECK(block.find("fixedShoreRate/ShoreMaximumRate,finalShoreCoverage,1.0)")!=std::string::npos);
        std::string stripped=diagnostic;stripped.erase(begin,end+finish.size()-begin);
        CHECK(stripped==normal);CHECK(normal.find("sourceTermsFront")==std::string::npos);
        std::vector<unsigned char>spirv;std::string log;
        const bool compiled=SDL3_Compile_HLSL_To_SPIRV(diagnostic,false,spirv,log);
        if(!compiled)printf("  actual shore-source-terms program %d: %s\n",int(program),log.c_str());
        CHECK(compiled);
    }
}

TEST(screen_reflection_resolves_environment_over_live_setting)
{
    using namespace WaterScreenReflection;
    Mode parsed=Mirror;
    CHECK(!Parse(nullptr,parsed));CHECK(parsed==Mirror);
    CHECK(!Parse("",parsed));CHECK(!Parse("unknown",parsed));CHECK(parsed==Mirror);
    struct EnvironmentMode { const char *value;Mode mode; };
    const EnvironmentMode recognised[]={
        {"legacy",Mirror},{"mirror",Mirror},{"0",Mirror},{"ssr",ScreenSpace},{"1",ScreenSpace},
        {"replace",ScreenSpace},{"hybrid",Hybrid},{"path",PathTraced},{"path-traced",PathTraced},{"nomirror",SkyOnly}
    };
    for(const auto &environment:recognised) {
        CHECK(Parse(environment.value,parsed));CHECK(parsed==environment.mode);
        for(int setting:{std::numeric_limits<int>::min(),-1,0,1,2,3,4,std::numeric_limits<int>::max()})
            CHECK(Resolve(environment.value,setting)==environment.mode);
    }
    for(const char *environment:{static_cast<const char *>(nullptr),"","unknown","MIRROR"}) {
        CHECK(Resolve(environment,0)==Mirror);
        CHECK(Resolve(environment,1)==ScreenSpace);
        CHECK(Resolve(environment,2)==Hybrid);
        CHECK(Resolve(environment,3)==PathTraced);
        CHECK(Resolve(environment,4)==PathTraced);
        for(int setting:{std::numeric_limits<int>::min(),-1,5,std::numeric_limits<int>::max()})
            CHECK(Resolve(environment,setting)==Hybrid);
    }
    // Resolve reads the setting each time; neither it nor Next consults process state.
    CHECK(Resolve(nullptr,Next(Resolve(nullptr,2)))==PathTraced);
    CHECK(Resolve(nullptr,Next(Resolve(nullptr,3)))==Mirror);
    CHECK(Resolve(nullptr,Next(Resolve(nullptr,4)))==Mirror);
    CHECK(Resolve("nomirror",2,true,true)==PathTraced); // Explicit CLI precedence.
    CHECK(Resolve("path",4,false,true)==SkyOnly);
    CHECK(IsPathTraced(PathTraced) && IsPathTraced(HardwarePathTraced) && !IsPathTraced(Hybrid));
    CHECK(EffectivePathMode(HardwarePathTraced,false)==PathTraced);
    CHECK(EffectivePathMode(HardwarePathTraced,true)==HardwarePathTraced);
    CHECK(EffectivePathMode(Hybrid,false)==Hybrid);
    CHECK(Resolve(nullptr,Next(Resolve(nullptr,0)))==ScreenSpace);
}

TEST(screen_reflection_cycles_the_four_live_modes_without_sky_only)
{
    using namespace WaterScreenReflection;
    Mode mode=PathTraced;
    for(unsigned cycle=0;cycle<5;++cycle) {
        mode=Next(mode);CHECK(mode==Mirror);
        mode=Next(mode);CHECK(mode==ScreenSpace);
        mode=Next(mode);CHECK(mode==Hybrid);
        mode=Next(mode);CHECK(mode==PathTraced);
    }
    CHECK(Next(SkyOnly)==Mirror);
}

TEST(screen_reflection_is_a_runtime_choice_and_compiles)
{
    struct SavedOption {
        const char *key;bool had;std::string value;
        explicit SavedOption(const char *k):key(k),had(getenv(k)!=nullptr),value(getenv(k)?getenv(k):""){}
        ~SavedOption(){if(had)setenv(key,value.c_str(),1);else unsetenv(key);}
    } ssr("ZH_WATER_SSR"),debug("ZH_WATER_DEBUG");
    using namespace WaterScreenReflection;
    CHECK(Resolve(nullptr,2)==Hybrid);
    CHECK(UsesMirror(Mirror)&&UsesMirror(Hybrid)&&!UsesMirror(ScreenSpace)&&!UsesMirror(SkyOnly));
    CHECK(Traces(ScreenSpace)&&Traces(Hybrid)&&!Traces(Mirror)&&!Traces(SkyOnly));
    CHECK(!UsesMirror(PathTraced)&&!Traces(PathTraced));
    CHECK(!UsesMirror(HardwarePathTraced)&&!Traces(HardwarePathTraced));
    CHECK(MirrorSize(HardwarePathTraced)==MirrorSize(PathTraced));
    for(auto program:{ENGINE_SHADER_WATER_TRAPEZOID,ENGINE_SHADER_WATER_RIVER}) {
        PixelPipelineDescription description={};std::string normal,other;
        CHECK(unsetenv("ZH_WATER_DEBUG")==0);CHECK(unsetenv("ZH_WATER_SSR")==0);
        CHECK(EngineShader_Pixel_Program(program,description,normal,COMBINER_SHADER_TARGET_SDL3_GPU));
        // The material register's reserved lane gates the trace per draw; a mode is not a program.
        CHECK(normal.find("waterScreenReflection(world, view, environmentNormal")!=std::string::npos);
        CHECK(normal.find("MaterialParameters.w>0.5")!=std::string::npos);
        for(const char *mode:{"legacy","mirror","ssr","hybrid","nomirror"}) {
            CHECK(setenv("ZH_WATER_SSR",mode,1)==0);
            CHECK(EngineShader_Pixel_Program(program,description,other,COMBINER_SHADER_TARGET_SDL3_GPU));
            CHECK(other==normal);
        }
        for(const char *view:{"","ssr","ssr-hit","ssr-mix"}) {
            if(*view) CHECK(setenv("ZH_WATER_DEBUG",view,1)==0); else CHECK(unsetenv("ZH_WATER_DEBUG")==0);
            std::string traced;
            CHECK(EngineShader_Pixel_Program(program,description,traced,COMBINER_SHADER_TARGET_SDL3_GPU));
            std::vector<unsigned char>spirv;std::string log;
            const bool compiled=SDL3_Compile_HLSL_To_SPIRV(traced,false,spirv,log);
            if(!compiled)printf("  ZH_WATER_DEBUG=%s program %d: %s\n",view,int(program),log.c_str());
            CHECK(compiled);
        }
    }
}

TEST(coastal_surf_optional_texture_contract_compiles_with_exact_hull_contact)
{
    // Exercise both branches explicitly rather than relying on the test process's
    // ambient environment. Keep the existing larger shader matrix unchanged.
    struct SavedOption {
        const char *key;bool had;std::string value;
        explicit SavedOption(const char *k):key(k),had(getenv(k)!=nullptr),value(getenv(k)?getenv(k):""){}
        ~SavedOption(){if(had)setenv(key,value.c_str(),1);else unsetenv(key);}
    } surf("ZH_WATER_SURF_GPU"),contact("ZH_WATER_HULL_CONTACT"),lift("ZH_WATER_BOW_LIFT"),
      shoulder("ZH_WATER_BOW_SHOULDER"),crest("ZH_WATER_COAST_CREST"),debug("ZH_WATER_DEBUG");
    CHECK(unsetenv("ZH_WATER_DEBUG")==0);
    CHECK(setenv("ZH_WATER_BOW_LIFT","floor",1)==0);
    CHECK(setenv("ZH_WATER_BOW_SHOULDER","contour",1)==0);
    CHECK(setenv("ZH_WATER_COAST_CREST","1",1)==0);
    PixelPipelineDescription pipeline={};
    for(unsigned hull=0;hull<2;++hull) {
        CHECK(setenv("ZH_WATER_HULL_CONTACT",hull?"mesh":"0",1)==0);
        std::string riverWithoutSurf,flatWithoutSurf;
        for(unsigned enabled=0;enabled<2;++enabled) {
            CHECK(setenv("ZH_WATER_SURF_GPU",enabled?"1":"0",1)==0);
            for(unsigned river=0;river<2;++river) {
                std::string pixel,log,msl,why;std::vector<unsigned char>spirv;
                const bool generated=EngineShader_Pixel_Program(river?ENGINE_SHADER_WATER_RIVER:ENGINE_SHADER_WATER_TRAPEZOID,
                    pipeline,pixel,COMBINER_SHADER_TARGET_SDL3_GPU);
                CHECK(generated);if(!generated)continue;
                if(!enabled){if(river)riverWithoutSurf=pixel;else flatWithoutSurf=pixel;}
                if(enabled&&river)CHECK(pixel==riverWithoutSurf); // river source exactly independent of surf switch
                CHECK((pixel.find("float gpuCoastFoam=")!=std::string::npos)==bool(enabled&&!river));
                const bool compiled=SDL3_Compile_HLSL_To_SPIRV(pixel,false,spirv,log);
                if(!compiled)printf("coastal surf shader hull%u surf%u river%u: %s\n",hull,enabled,river,log.c_str());
                CHECK(compiled);if(!compiled)continue;
                unsigned samplers=0,buffers=0;SDL3_Shader_Slots(spirv,false,samplers,buffers);
                CHECK_EQ(samplers,enabled&&!river?16u:15u);CHECK_EQ(buffers,hull?4u:1u);
                const char *validator=getenv("ZH_SPIRV_VAL");
                if(validator&&*validator)CHECK(validate(validator,spirv,log));
                const bool translated=SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,log);
                CHECK(translated);if(translated)CHECK(slots_kept(msl,samplers,why));
            }
        }
        // Only the exact token opts in; unset and misleading values retain the
        // same generated flat program as the explicit off mode, not merely its slots.
        for(const char *value:{static_cast<const char *>(nullptr),"true","01"}) {
            if(value)CHECK(setenv("ZH_WATER_SURF_GPU",value,1)==0);else CHECK(unsetenv("ZH_WATER_SURF_GPU")==0);
            std::string pixel;CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,pixel,COMBINER_SHADER_TARGET_SDL3_GPU));
            CHECK(pixel==flatWithoutSurf);
        }
    }
}

TEST(water_mesh_contact_diagnostics_compile_with_the_shared_contact_material)
{
    struct SavedOption {
        const char *key;bool had;std::string value;
        explicit SavedOption(const char *k):key(k),had(getenv(k)!=nullptr),value(getenv(k)?getenv(k):""){}
        ~SavedOption(){if(had)setenv(key,value.c_str(),1);else unsetenv(key);}
    } contact("ZH_WATER_HULL_CONTACT"),debug("ZH_WATER_DEBUG");
    CHECK(unsetenv(contact.key)==0);
    PixelPipelineDescription pipeline={};
    for(const char *mode:{"contact-mesh-query","contact-mesh-sources"}) {
        CHECK(setenv(debug.key,mode,1)==0);
        std::string pixel,log,msl,why;std::vector<unsigned char> spirv;
        CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,pixel,COMBINER_SHADER_TARGET_SDL3_GPU));
        const bool compiled=SDL3_Compile_HLSL_To_SPIRV(pixel,false,spirv,log);
        if(!compiled)printf("mesh contact diagnostic %s: %s\n",mode,log.c_str());
        CHECK(compiled);if(!compiled)continue;
        unsigned samplers=0,buffers=0;SDL3_Shader_Slots(spirv,false,samplers,buffers);
        CHECK_EQ(buffers,4u);
        const char *validator=getenv("ZH_SPIRV_VAL");
        if(validator && *validator)CHECK(validate(validator,spirv,log));
        CHECK(SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,log));
        CHECK(slots_kept(msl,samplers,why));
    }
}

TEST(water_plain_launch_matches_explicit_validated_settings)
{
    struct SavedOption {
        const char *key;bool had;std::string value;
        explicit SavedOption(const char *k):key(k),had(getenv(k)!=nullptr),value(getenv(k)?getenv(k):""){}
        ~SavedOption(){if(had)setenv(key,value.c_str(),1);else unsetenv(key);}
    } contact("ZH_WATER_HULL_CONTACT"),lift("ZH_WATER_BOW_LIFT"),
      shoulder("ZH_WATER_BOW_SHOULDER"),debug("ZH_WATER_DEBUG");
    const char *keys[]={contact.key,lift.key,shoulder.key};
    const char *modes[]={"mesh","floor","contour"};
    auto configure=[&](unsigned disabled,bool explicitModes) {
        for(unsigned i=0;i<3;++i) {
            if(disabled&(1u<<i))CHECK(setenv(keys[i],"0",1)==0);
            else if(explicitModes)CHECK(setenv(keys[i],modes[i],1)==0);
            else CHECK(unsetenv(keys[i])==0);
        }
        CHECK(WaterHullVisual::Enabled()==!(disabled&1u));
        CHECK(WaterBowLift::Enabled()==!(disabled&2u));
        CHECK(WaterBowShoulder::Enabled()==!(disabled&4u));
    };
    VertexPipelineDescription description=shader_cases_detail::plain_vertex();
    description.FVF=0x252;description.LightingEnabled=false;description.StageCount=4;
    for(unsigned i=0;i<4;++i) {
        description.Stages[i].TextureCoordinateIndex=i<2?i:0;
        description.Stages[i].TextureTransformFlags=FF_TTFF_DISABLE;
    }
    std::string fixedVertex;
    CHECK(VertexShader_Generate(description,VERTEX_SHADER_TARGET_D3D11,fixedVertex));
    PixelPipelineDescription pipeline={};
    // Check each independent opt-out as well as the ordinary all-enabled launch.
    // Complete generated programs must match, including diagnostics and resource layouts.
    for(unsigned disabled=0;disabled<8;++disabled) {
        configure(disabled,false);std::string defaultVertex=fixedVertex;
        CHECK(WaterFftSampling::WrapVertex(defaultVertex));
        configure(disabled,true);std::string explicitVertex=fixedVertex;
        CHECK(WaterFftSampling::WrapVertex(explicitVertex));
        CHECK(defaultVertex==explicitVertex);
        for(const char *mode:{static_cast<const char *>(nullptr),"contact-mesh","bow-retention",
            "contact-mesh-query","contact-mesh-sources"}) {
            if(mode)CHECK(setenv(debug.key,mode,1)==0);else CHECK(unsetenv(debug.key)==0);
            for(auto program:{ENGINE_SHADER_WATER_TRAPEZOID,ENGINE_SHADER_WATER_RIVER}) {
                configure(disabled,false);std::string defaultPixel;
                CHECK(EngineShader_Pixel_Program(program,pipeline,defaultPixel,COMBINER_SHADER_TARGET_SDL3_GPU));
                configure(disabled,true);std::string explicitPixel;
                CHECK(EngineShader_Pixel_Program(program,pipeline,explicitPixel,COMBINER_SHADER_TARGET_SDL3_GPU));
                CHECK(defaultPixel==explicitPixel);
            }
        }
    }
    // Preserve the previous interpretation of explicit non-matching values.
    for(const char *value:{"","0","off","true","invalid"}) {
        for(const char *key:keys)CHECK(setenv(key,value,1)==0);
        CHECK(!WaterHullVisual::Enabled());CHECK(!WaterBowLift::Enabled());CHECK(!WaterBowShoulder::Enabled());
    }
}
#endif // __linux__

TEST(fft_low_tier_preserves_energy_reality_and_filtering)
{
    using namespace WaterFftSpectrum;
    for(unsigned resolution:{64u,128u}) {
        const auto configuration=ForResolution(resolution);
        const unsigned phases=resolution==64?6:7;
        CHECK(configuration.resolution==resolution && configuration.phases==phases && configuration.levels==phases+1);
        CHECK(ForResolution(0).resolution==256);
        const auto initial=InitialSpectrum(configuration),butterfly=Butterfly(configuration);
        CHECK(initial==InitialSpectrum(configuration));
        CHECK(initial.size()==resolution*resolution*3*4 && butterfly.size()==resolution*phases*4);
        const auto &variance=WaterFftFiltering::SpectrumVariance(configuration);
        for(unsigned c=0;c<Cascades;++c) {
            double energy=0,slope=0;const unsigned n=configuration.resolution;
            for(unsigned y=0;y<n;++y) for(unsigned x=0;x<n;++x) {
                const float *h=&initial[((c*n+y)*n+x)*4];
                const float *opposite=&initial[((c*n+(n-y)%n)*n+(n-x)%n)*4];
                CHECK(h[0]==opposite[2] && h[1]==-opposite[3]);
                CHECK(h[2]==opposite[0] && h[3]==-opposite[1]);
                double power=0;for(unsigned i=0;i<4;++i) {CHECK(std::isfinite(h[i]));power+=double(h[i])*h[i];}
                if(x==0 || y==0 || (x==n/2 && y==n/2)) CHECK(power==0);
                const double kx=2*Pi*(int(x)-int(n/2))/Sizes[c],ky=2*Pi*(int(y)-int(n/2))/Sizes[c];
                energy+=power;slope+=power*(kx*kx+ky*ky);
            }
            if(!(WaterCleanSpectrum::Enabled() && WaterCleanSpectrum::SpectrumSplit()))
                CHECK(std::abs(std::sqrt(energy)*WorldScale-HeightRms[c])<HeightRms[c]*2e-7);
            CHECK(std::abs(variance[phases][c]-slope)<1e-10*(1+slope));
            CHECK(variance[0][c]==0);
            for(unsigned level=configuration.levels;level<WaterFftFiltering::Levels;++level)CHECK(variance[level][c]==0);
        }
        CHECK(ButterflyHlsl(configuration).find("/"+std::to_string(phases)+".0,")!=std::string::npos);
        const std::string filtering=WaterFftFiltering::Source(configuration);
        CHECK(filtering.find(WaterTuning::Enabled()?"#define fftLostSlopeVariance WaterTuningVariance":"fftLostSlopeVariance["+std::to_string(configuration.levels)+"]")!=std::string::npos);
        CHECK(filtering.find("*"+std::to_string(resolution)+".0/")!=std::string::npos);
        CHECK(filtering.find("level,"+std::to_string(phases-1)+")")!=std::string::npos);
    }
}

TEST(fft_three_tier_preferences_and_variance_caches)
{
    using namespace WaterFftSpectrum;
    struct Restore {WaterPerformanceSettings::Configuration saved=WaterPerformanceSettings::Applied();
        ~Restore(){WaterPerformanceSettings::Applied()=saved;}} restore;
    CHECK(WaterPerformanceSettings::Configuration().requestedFftResolution==256);
    for(int detail:{0,1,2,-1,3}) {
        WaterPerformanceSettings::Apply(true,detail,WaterPerformanceSettings::Full);
        CHECK(WaterPerformanceSettings::Applied().requestedFftResolution==(detail==0?64u:detail==1?128u:256u));
    }
    for(bool clean:{false,true}) {
        const WaterFftFiltering::VarianceTable *cached[3]={};unsigned tier=0;
        for(unsigned resolution:{64u,128u,256u}) {
            const auto config=ForResolution(resolution);
            const auto expected=WaterFftFiltering::UnresolvedSlopeVariance(InitialSpectrum(config,clean),config);
            const auto &actual=WaterFftFiltering::SpectrumVariance(config,clean);
            CHECK(actual==expected);cached[tier++]=&actual;
        }
        CHECK(cached[0]!=cached[1] && cached[0]!=cached[2] && cached[1]!=cached[2]);
        tier=0;for(unsigned resolution:{64u,128u,256u})
            CHECK(&WaterFftFiltering::SpectrumVariance(ForResolution(resolution),clean)==cached[tier++]);
    }
}

TEST(fft_low_full_producer_stages_compile)
{
    const auto config=WaterFftSpectrum::ForResolution(64);
    for(const std::string &source:{WaterFftSpectrum::SpectrumHlsl(),WaterFftSpectrum::ButterflyHlsl(config),WaterFftSpectrum::PostHlsl()}) {
        std::vector<unsigned char> spirv;std::string error;
        const bool compiled=SDL3_Compile_HLSL_To_SPIRV(source,false,spirv,error);
        if(!compiled)printf("full FFT64 producer: %s\n",error.c_str());
        CHECK(compiled);
        const char *validator=getenv("ZH_SPIRV_VAL");
        if(compiled && validator && *validator)CHECK(validate(validator,spirv,error));
    }
}

TEST(fft_headed_producer_variants_keep_original_slots_with_four_outputs)
{
    using namespace WaterFftSpectrum;
    for (unsigned resolution :{64u, 128u, 256u}) {
        const auto config = ForResolution(resolution);
        for (const std::string & source :{SpectrumHlsl(true), ButterflyHlsl(config, true), PostHlsl(true)}) {
            CHECK(source.find("v0") == std::string::npos
                && source.find("v1") == std::string::npos);
            CHECK(source.find("v2 : SV_Target0") != std::string::npos
                && source.find("v5 : SV_Target3") != std::string::npos);
            std::vector<unsigned char> spirv;
            std::string log;
            const bool compiled = SDL3_Compile_HLSL_To_SPIRV(source, false, spirv, log);
            if (!compiled)
                printf("headed FFT%u producer: %s\n", resolution, log.c_str());
            CHECK(compiled);
            const char *validator = getenv("ZH_SPIRV_VAL");
            if (compiled && validator && *validator)
                CHECK(validate(validator, spirv, log));
        }
    }
}

#if defined(__linux__)
TEST(water_analytic_remainder_elision_keeps_exact_seams_and_swell_derivatives)
{
    SavedShaderOption debug("ZH_WATER_DEBUG");
    struct RestoreQuality {
        WaterPerformanceSettings::Configuration saved=WaterPerformanceSettings::Applied();
        ~RestoreQuality(){WaterPerformanceSettings::Applied()=saved;}
    } restore;
    CHECK(unsetenv(debug.name)==0);
    PixelPipelineDescription pipeline={};
    for(unsigned low=0;low<2;++low) {
        auto &quality=WaterPerformanceSettings::Applied();quality=WaterPerformanceSettings::Configuration();
        if(low){quality.sceneReflections=false;quality.refraction=WaterPerformanceSettings::Refraction::Off;}
        for(auto program:{ENGINE_SHADER_WATER_TRAPEZOID,ENGINE_SHADER_WATER_RIVER}) {
            std::string source,error,msl,why;std::vector<unsigned char> spirv;
            CHECK(EngineShader_Pixel_Program(program,pipeline,source,COMBINER_SHADER_TARGET_SDL3_GPU));
            CHECK(source.find("#define WATER_ANALYTIC_ELISION 1")!=std::string::npos);
            const size_t gradient=source.find("float2 fftWeightSlope=fftParameterGradient(fftWeight,parameterDx,parameterDy);");
            const size_t branch=source.find("[branch] if(analyticRemainder)");
            CHECK(gradient!=std::string::npos && branch!=std::string::npos && gradient<branch);
            CHECK(source.find("|| fftWeight!=1.0 || any(fftWeightSlope!=0.0)")!=std::string::npos);
            CHECK(source.find("waterOceanSurface(wavePosition,time,oceanSwell,analyticRemainder)")!=std::string::npos);
            CHECK(source.find("fwidth(crestSlope)")!=std::string::npos);
            const bool compiled=SDL3_Compile_HLSL_To_SPIRV(source,false,spirv,error);
            if(!compiled)printf("analytic remainder low%d program%d: %s\n",low,int(program),error.c_str());
            CHECK(compiled);if(!compiled)continue;
            unsigned samplers=0,buffers=0;SDL3_Shader_Slots(spirv,false,samplers,buffers);
            const char *validator=getenv("ZH_SPIRV_VAL");
            if(validator&&*validator)CHECK(validate(validator,spirv,error));
            CHECK(SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,error));
            CHECK(slots_kept(msl,samplers,why));
        }
    }
}

TEST(water_material_profiles_compile_preserve_coverage_and_shared_defaults)
{
    using namespace WaterMaterialProfile;
    struct Restore {
        Mode mode=Applied();WaterPerformanceSettings::Configuration quality=WaterPerformanceSettings::Applied();
        ~Restore() {Applied()=mode;WaterPerformanceSettings::Applied()=quality;}
    } restore;
    SavedShaderOption debug("ZH_WATER_DEBUG"),surf("ZH_WATER_SURF_GPU");
    CHECK(unsetenv("ZH_WATER_DEBUG")==0);
    WaterPerformanceSettings::Applied()=WaterPerformanceSettings::Configuration();
    PixelPipelineDescription pipeline={};
    pipeline.AlphaTestEnabled=true;pipeline.AlphaFunction=FF_CMP_GREATER;pipeline.FogEnabled=true;
    for(bool coastal:{false,true}) {
        if(coastal) CHECK(setenv("ZH_WATER_SURF_GPU","1",1)==0);
        else CHECK(unsetenv("ZH_WATER_SURF_GPU")==0);
        for(auto program:{ENGINE_SHADER_WATER_TRAPEZOID,ENGINE_SHADER_WATER_RIVER}) {
            Applied()=Full;std::string baseline,shared;
            CHECK(EngineShader_Pixel_Program(program,pipeline,baseline,COMBINER_SHADER_TARGET_SDL3_GPU));
            CHECK(EngineShader_Pixel_Program(program,pipeline,shared,COMBINER_SHADER_TARGET_D3D11));
            const size_t coverage=baseline.find("    float4 current;");
            CHECK(coverage!=std::string::npos);
            for(unsigned i=0;i<Count;++i) {
                Applied()=Mode(i);Mode parsed=Count;
                CHECK(Parse(Name(Applied()),parsed) && parsed==Applied());
                std::string source,error,d3d;std::vector<unsigned char> spirv;
                CHECK(EngineShader_Pixel_Program(program,pipeline,source,COMBINER_SHADER_TARGET_SDL3_GPU));
                const bool compiled=SDL3_Compile_HLSL_To_SPIRV(source,false,spirv,error);
                if(!compiled) printf("material profile %s coastal%d program%d: %s\n",Name(Applied()),coastal,program,error.c_str());
                CHECK(compiled);
                if(program==ENGINE_SHADER_WATER_RIVER)
                    CHECK((source.find("float focused=riverCausticFocus(")!=std::string::npos)
                        ==(Applied()!=NoCaustics && Applied()!=ConstantSurface));
                const size_t tail=source.find("    float4 current;");
                CHECK(tail!=std::string::npos);
                if(tail!=std::string::npos && coverage!=std::string::npos)
                    CHECK(source.substr(tail)==baseline.substr(coverage));
                if(Applied()==Full) CHECK(source==baseline);
                CHECK(EngineShader_Pixel_Program(program,pipeline,d3d,COMBINER_SHADER_TARGET_D3D11));
                CHECK(d3d==shared);
                // Confirm the compiler actually removes selected expensive sampled inputs.
                if(compiled && (Applied()==ConstantSurface || Applied()==NoSkyReflection || Applied()==NoSeabedDetail)) {
                    spvc_context context=NULL;CHECK(spvc_context_create(&context)==SPVC_SUCCESS);
                    if(context) {
                        std::vector<SpvId> words(spirv.size()/sizeof(SpvId));memcpy(words.data(),spirv.data(),spirv.size());
                        spvc_parsed_ir ir=NULL;spvc_compiler compiler=NULL;spvc_resources resources=NULL;spvc_set active=NULL;
                        bool reflected=spvc_context_parse_spirv(context,words.data(),words.size(),&ir)==SPVC_SUCCESS
                            && spvc_context_create_compiler(context,SPVC_BACKEND_NONE,ir,SPVC_CAPTURE_MODE_TAKE_OWNERSHIP,&compiler)==SPVC_SUCCESS
                            && spvc_compiler_get_active_interface_variables(compiler,&active)==SPVC_SUCCESS
                            && spvc_compiler_create_shader_resources_for_active_variables(compiler,&resources,active)==SPVC_SUCCESS;
                        const spvc_reflected_resource *images=NULL;size_t count=0;
                        reflected=reflected && spvc_resources_get_resource_list_for_type(resources,SPVC_RESOURCE_TYPE_SEPARATE_IMAGE,&images,&count)==SPVC_SUCCESS;
                        CHECK(reflected);bool depth=false;
                        if(reflected) for(size_t j=0;j<count;++j) {
                            const std::string name=images[j].name;
                            if(Applied()==ConstantSurface || Applied()==NoSkyReflection) CHECK(name!="Texture1");
                            if(Applied()==ConstantSurface || Applied()==NoSeabedDetail) CHECK(name!="Texture7");
                            if(Applied()==ConstantSurface) CHECK(name!="Texture5");
                            depth|=name=="Texture6";
                        }
                        CHECK(depth);spvc_context_destroy(context);
                    }
                }
            }
            Applied()=Full;std::string restored;
            CHECK(EngineShader_Pixel_Program(program,pipeline,restored,COMBINER_SHADER_TARGET_SDL3_GPU));
            CHECK(restored==baseline);
        }
    }
    Mode unchanged=Full;CHECK(!Parse("low",unchanged) && unchanged==Full);
}

TEST(water_protected_sampling_source_hashes)
{
    if(WaterCleanSpectrum::Enabled())return;
    uint64_t hash=1469598103934665603ull;
    const auto add=[&](const std::string &source){for(unsigned char c:source){hash^=c;hash*=1099511628211ull;}};
    for(bool lift:{false,true})for(bool shoulder:{false,true})for(bool array:{false,true})for(bool heading:{false,true}) {
        add(WaterFftSampling::VertexSource(lift,shoulder,array,heading));
        for(unsigned resolution:{128u,256u})add(WaterFftSampling::PixelSource(lift,shoulder,array,WaterFftSpectrum::ForResolution(resolution),heading));
    }
    // All sampling variants include the bounded displacement and the speed-dependent near wake.
    const uint64_t expected=WaterFftSampling::SharedEnabled()?0x4cdf31cd93bb4545ull:
        WaterFftSampling::WindRequested()?0x9001faa30ce75bffull:0x5a6d5f5f34228ec7ull;
    CHECK(hash==expected);
}

// The 48 high-quality Clean FFT sources include the contact gradient and foam
// determinant evaluated on the wind-scaled, bounded wave surface.
TEST(water_clean_high_sampling_source_hash)
{
    if(!WaterCleanSpectrum::Enabled() || WaterCleanProfile::Key(WaterCleanProfile::Environment()) ||
        WaterTuning::Enabled() || std::getenv("ZH_WATER_CLEAN_OPT") || std::getenv("ZH_WATER_SHORE_FORCE"))return;
    struct Restore {WaterCleanProfile::Flags flags=WaterCleanProfile::Get();
        ~Restore(){WaterCleanProfile::Applied()=flags;}} restore;
    WaterCleanProfile::Apply(true,true,true,true);
    uint64_t hash=1469598103934665603ull;
    const auto add=[&](const std::string &source){for(unsigned char c:source){hash^=c;hash*=1099511628211ull;}};
    for(bool lift:{false,true})for(bool shoulder:{false,true})for(bool array:{false,true})for(bool main:{false,true}) {
        add(WaterFftSampling::VertexSource(lift,shoulder,array,true,main));
        for(unsigned resolution:{128u,256u})
            add(WaterFftSampling::PixelSource(lift,shoulder,array,WaterFftSpectrum::ForResolution(resolution),true,false,main));
    }
    const std::string sample = WaterFftSampling::VertexSource(false, false, false, true, true);
    CHECK(sample.find("tanh(clamp(d/fftDisplacementBound,-10.0,10.0))") != std::string::npos);
    const uint64_t expected = 0x3706ead76766895dull;
    if (hash != expected) printf("Clean FFT sampling source hash: 0x%016llx\n", (unsigned long long)hash);
    CHECK(hash == expected);
}

static void checkCleanSpecialized(const char *view);
TEST(water_material_profiles_compile_with_every_public_water_tier)
{
    using namespace WaterMaterialProfile;
    struct Restore {
        Mode profile=Applied();WaterPerformanceSettings::Configuration quality=WaterPerformanceSettings::Applied();
        ~Restore() {Applied()=profile;WaterPerformanceSettings::Applied()=quality;}
    } restore;
    SavedShaderOption debug("ZH_WATER_DEBUG"),surf("ZH_WATER_SURF_GPU");
    CHECK(unsetenv("ZH_WATER_DEBUG")==0);CHECK(unsetenv("ZH_WATER_SURF_GPU")==0);
    PixelPipelineDescription pipeline={};
    pipeline.AlphaTestEnabled=true;pipeline.AlphaFunction=FF_CMP_GREATER;pipeline.FogEnabled=true;
    unsigned variants=0;
    for(unsigned resolution:{64u,128u,256u}) for(unsigned refraction=0;refraction<3;++refraction)
        for(bool reflections:{false,true}) for(auto program:{ENGINE_SHADER_WATER_TRAPEZOID,ENGINE_SHADER_WATER_RIVER})
            for(unsigned profile=0;profile<Count;++profile) {
                auto &quality=WaterPerformanceSettings::Applied();quality.activeFftResolution=resolution;
                quality.refraction=WaterPerformanceSettings::Refraction(refraction);quality.sceneReflections=reflections;
                Applied()=Mode(profile);std::string source,error;std::vector<unsigned char> spirv;
                CHECK(EngineShader_Pixel_Program(program,pipeline,source,COMBINER_SHADER_TARGET_SDL3_GPU));
                const bool compiled=SDL3_Compile_HLSL_To_SPIRV(source,false,spirv,error);
                if(!compiled) printf("profile/tier %s/%u/%u/%u program%d: %s\n",Name(Applied()),resolution,refraction,reflections,program,error.c_str());
                CHECK(compiled);++variants;
                if(WaterCleanSpectrum::Enabled() && program==ENGINE_SHADER_WATER_TRAPEZOID)checkCleanSpecialized("tier");
            }
    CHECK(variants==252);
}

TEST(water_performance_tiers_compile_both_materials_and_preserve_shared_defaults)
{
    struct Restore { WaterPerformanceSettings::Configuration saved=WaterPerformanceSettings::Applied();
        ~Restore() {WaterPerformanceSettings::Applied()=saved;} } restore;
    PixelPipelineDescription pipeline={};
    std::string d3dBaseline;
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,d3dBaseline,COMBINER_SHADER_TARGET_D3D11));
    for(unsigned resolution:{64u,128u,256u}) for(unsigned refraction=0;refraction<3;++refraction) for(bool reflections:{false,true}) {
        auto &settings=WaterPerformanceSettings::Applied();settings.activeFftResolution=resolution;
        settings.refraction=WaterPerformanceSettings::Refraction(refraction);settings.sceneReflections=reflections;
        for(auto program:{ENGINE_SHADER_WATER_TRAPEZOID,ENGINE_SHADER_WATER_RIVER}) {
            std::string source,error;std::vector<unsigned char> spirv;
            CHECK(EngineShader_Pixel_Program(program,pipeline,source,COMBINER_SHADER_TARGET_SDL3_GPU));
            const bool compiled=SDL3_Compile_HLSL_To_SPIRV(source,false,spirv,error);
            if(!compiled) printf("water tier %u/%u/%u program%d: %s\n",resolution,refraction,reflections,program,error.c_str());
            CHECK(compiled);
            const bool riverGlints=program==ENGINE_SHADER_WATER_RIVER && reflections
                && refraction!=WaterPerformanceSettings::Off;
            CHECK((source.find("float glintFacing=")!=std::string::npos)==riverGlints);
            if (compiled) {
                std::string msl; unsigned samplers = 0, buffers = 0;
                SDL3_Shader_Slots(spirv, false, samplers, buffers);
                CHECK(SDL3_Translate_SPIRV_To_MSL(spirv, false, msl, error));
                for (int slot : msl_indices(msl, "texture")) CHECK(slot >= 0 && unsigned(slot) < samplers);
                for (int slot : msl_indices(msl, "sampler")) CHECK(slot >= 0 && unsigned(slot) < samplers);
            }
            if(compiled && !reflections && refraction==WaterPerformanceSettings::Off) {
                spvc_context context=NULL;CHECK(spvc_context_create(&context)==SPVC_SUCCESS);
                if(context) {
                    std::vector<SpvId> words(spirv.size()/sizeof(SpvId));memcpy(words.data(),spirv.data(),spirv.size());
                    spvc_parsed_ir ir=NULL;spvc_compiler compiler=NULL;spvc_resources resources=NULL;spvc_set active=NULL;
                    bool reflected=spvc_context_parse_spirv(context,words.data(),words.size(),&ir)==SPVC_SUCCESS
                        && spvc_context_create_compiler(context,SPVC_BACKEND_NONE,ir,SPVC_CAPTURE_MODE_TAKE_OWNERSHIP,&compiler)==SPVC_SUCCESS
                        && spvc_compiler_get_active_interface_variables(compiler,&active)==SPVC_SUCCESS
                        && spvc_compiler_create_shader_resources_for_active_variables(compiler,&resources,active)==SPVC_SUCCESS;
                    const spvc_reflected_resource *images=NULL;size_t count=0;
                    reflected=reflected && spvc_resources_get_resource_list_for_type(resources,SPVC_RESOURCE_TYPE_SEPARATE_IMAGE,&images,&count)==SPVC_SUCCESS;
                    CHECK(reflected);bool depth=false;
                    if(reflected) for(size_t i=0;i<count;++i) {
                        const std::string name=images[i].name;
                        CHECK(name!="Texture1" && name!="Texture5" && name!="Texture7");
                        depth|=name=="Texture6";
                    }
                    CHECK(depth);spvc_context_destroy(context);
                }
            }
        }
        std::string d3d;
        CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,d3d,COMBINER_SHADER_TARGET_D3D11));
        CHECK(d3d==d3dBaseline);
    }
}
#endif

TEST(fft_heading_opt_out_preserves_original_shared_shader_text)
{
    // Unheaded sampling with shared material wind resistance: all bow/shoulder/array combinations and tiers.
    // This also protects the coastal incident decoder's source-text surgery contract.
    uint64_t hash = 14695981039346656037ull;
    auto append = [&](const std::string & source) {
        for (unsigned char byte : source) {
            hash ^= byte;
            hash *= 1099511628211ull;
        }
    };
    for (bool bow :{false, true})
        for (bool shoulder :{false, true})
            for (bool array :{false, true}) {
                const std::string vertex = WaterFftSampling::VertexSource(bow, shoulder, array);
                CHECK(vertex == WaterFftSampling::VertexSource(bow, shoulder, array, false));
                append(vertex);
                for (unsigned resolution :{128u, 256u, 512u}) {
                    const auto config = WaterFftSpectrum::ForResolution(resolution);
                    const std::string pixel = WaterFftSampling::PixelSource(bow, shoulder, array, config);
                    CHECK(pixel == WaterFftSampling::PixelSource(bow, shoulder, array, config, false));
                    append(pixel);
                    const std::string headed = WaterFftSampling::PixelSource(bow, shoulder, array, config, true);
                    const size_t begin = pixel.find("struct FftMapSamples"),
                        end = pixel.find("FftSurface fftRawSurface", begin);
                    CHECK(headed.find(pixel.substr(begin, end - begin)) != std::string::npos);
                }
            }
    const uint64_t expected = 0xcfa2c384c44c7d6full;
    if (hash != expected) printf("Unheaded FFT sampling source hash: 0x%016llx\n", (unsigned long long)hash);
    CHECK(hash == expected);
}

TEST(fft_heading_keeps_coastal_incident_decoder_unrotated_and_compilable)
{
    for (bool array :{false, true}) {
        std::string source, error;
        std::vector<unsigned char> spirv;
        CHECK(WaterCoastalIncident::PixelSource(source, array));
        CHECK(source.find("FftHeadingTexture") == std::string::npos);
        const bool compiled = SDL3_Compile_HLSL_To_SPIRV(source, false, spirv, error);
        if (!compiled)
            printf("coastal incident: %s\n", error.c_str());
        CHECK(compiled);
    }
}

#if defined(__linux__)
TEST(fft_open_sea_changes_only_the_pixel_local_fields_early_return)
{
    const std::string setup = "precise FftLocalFields fields=(FftLocalFields)0;fields.legacyGain=float3(1,0,0);";
    auto earlyReturn = [&](const std::string &full, const std::string &open) {
        const size_t at = full.find(setup);
        CHECK(at != std::string::npos);
        if (at == std::string::npos)
            return;
        std::string expected = full;
        expected.insert(at + setup.size(), "return fields;");
        CHECK(open == expected);
    };
    for (unsigned resolution : {128u, 256u, 512u}) {
        earlyReturn(WaterFftSampling::LocalSource(resolution), WaterFftSampling::LocalSource(resolution, true));
        earlyReturn(WaterFftSampling::HeadingSource(false, resolution),
            WaterFftSampling::HeadingSource(false, resolution, true));
        CHECK(WaterFftSampling::HeadingSource(true, resolution)
            == WaterFftSampling::HeadingSource(true, resolution, true));
        for (bool bow : {false, true})
            for (bool shoulder : {false, true})
                for (bool array : {false, true}) {
                    const auto config = WaterFftSpectrum::ForResolution(resolution);
                    const auto full = WaterFftSampling::PixelSource(bow, shoulder, array, config, true);
                    CHECK(full == WaterFftSampling::PixelSource(bow, shoulder, array, config, true, false));
                    earlyReturn(full, WaterFftSampling::PixelSource(bow, shoulder, array, config, true, true));
                    CHECK(WaterFftSampling::PixelSource(bow, shoulder, array, config, false)
                        == WaterFftSampling::PixelSource(bow, shoulder, array, config, false, true));
                }
    }
    // Frozen before the split: all existing full pixel and vertex sources, including heading.
    uint64_t hash = 14695981039346656037ull;
    auto append = [&](const std::string &source) {
        for (unsigned char byte : source)
            hash = (hash ^ byte) * 1099511628211ull;
    };
    for (bool bow : {false, true})
        for (bool shoulder : {false, true})
            for (bool array : {false, true})
                for (bool heading : {false, true}) {
                    append(WaterFftSampling::VertexSource(bow, shoulder, array, heading));
                    for (unsigned resolution : {128u, 256u, 512u})
                        append(WaterFftSampling::PixelSource(bow, shoulder, array,
                            WaterFftSpectrum::ForResolution(resolution), heading));
                }
    // A/B experiment only: the frozen hash guards the default; wind intentionally changes these programs.
    if (!WaterFftSampling::OneMediumWindEnabled()) CHECK(hash == 0xf9efcf17fb55bd85ull);
    SavedShaderOption fft("ZH_WATER_FFT"), debug("ZH_WATER_DEBUG");
    CHECK(unsetenv(fft.name) == 0);
    CHECK(unsetenv(debug.name) == 0);
    PixelPipelineDescription pipeline = {};
    std::string full, open, explicitFull;
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, full,
        COMBINER_SHADER_TARGET_SDL3_GPU));
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, explicitFull,
        COMBINER_SHADER_TARGET_SDL3_GPU, false));
    CHECK(full == explicitFull);
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, open,
        COMBINER_SHADER_TARGET_SDL3_GPU, true));
    earlyReturn(full, open);
    std::vector<unsigned char> spirv;
    std::string error, msl, why;
    const bool compiled = SDL3_Compile_HLSL_To_SPIRV(open, false, spirv, error);
    if (!compiled)
        printf("open sea pixel: %s\n", error.c_str());
    CHECK(compiled);
    if (compiled) {
        const char *validator = getenv("ZH_SPIRV_VAL");
        if (validator && *validator)
            CHECK(validate(validator, spirv, error));
        unsigned samplers = 0, buffers = 0;
        SDL3_Shader_Slots(spirv, false, samplers, buffers);
        CHECK(SDL3_Translate_SPIRV_To_MSL(spirv, false, msl, error));
        CHECK(slots_kept(msl, samplers, why));
    }
    for (auto program : {ENGINE_SHADER_WATER_RIVER, ENGINE_SHADER_WATER_CLASSIC_TRAPEZOID, ENGINE_SHADER_TERRAIN}) {
        CHECK(EngineShader_Pixel_Program(program, pipeline, full, COMBINER_SHADER_TARGET_SDL3_GPU));
        CHECK(EngineShader_Pixel_Program(program, pipeline, open, COMBINER_SHADER_TARGET_SDL3_GPU, true));
        CHECK(full == open);
    }
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, full, COMBINER_SHADER_TARGET_D3D11));
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, open, COMBINER_SHADER_TARGET_D3D11, true));
    CHECK(full == open);
}

TEST(fft_heading_linux_bindings_compile_and_leave_d3d_and_rivers_unheaded)
{
    SavedShaderOption fft("ZH_WATER_FFT"), debug("ZH_WATER_DEBUG");
    CHECK(unsetenv(debug.name) == 0);
    CHECK(unsetenv(fft.name) == 0);
    PixelPipelineDescription pipeline = {};
    VertexPipelineDescription description = shader_cases_detail::plain_vertex();
    description.FVF = 0x252;
    description.LightingEnabled = false;
    description.StageCount = 4;
    for (unsigned i = 0; i < 4; ++i) {
        description.Stages[i].TextureCoordinateIndex = i < 2 ? i : 0;
        description.Stages[i].TextureTransformFlags = FF_TTFF_DISABLE;
    }
    for (bool array :{false, true}) {
        std::string vertex;
        CHECK(VertexShader_Generate(description, VERTEX_SHADER_TARGET_D3D11, vertex));
        CHECK(WaterFftSampling::WrapVertex(vertex, false, false, array, true));
        CHECK(SDL3_Shader_Retarget(vertex, true));
        std::vector<unsigned char> spirv;
        std::string error;
        const bool compiled = SDL3_Compile_HLSL_To_SPIRV(vertex, true, spirv, error);
        if (!compiled)
            printf("headed vertex: %s\n", error.c_str());
        CHECK(compiled);
        if (compiled) {
            const char *validator=getenv("ZH_SPIRV_VAL");
            if(validator && *validator)CHECK(validate(validator,spirv,error));
            unsigned samplers = 0, buffers = 0;
            SDL3_Shader_Slots(spirv, true, samplers, buffers);
            // SDL3_Shader_Slots scans every decorated binding, including unused
            // declarations. Clean non-nodepth emits D at 5 and rotation at 6 even
            // for noshore/flatvertex; the descriptor span does not count executed reads.
            const bool cacheBindings=WaterCleanSpectrum::Enabled() && !WaterCleanProfile::Get().nodepth;
            const unsigned expectedSamplers=cacheBindings?7u:5u;
            CHECK((vertex.find("FftCleanDepth : register(t5")!=std::string::npos)==cacheBindings);
            CHECK((vertex.find("FftCleanRotation : register(t6")!=std::string::npos)==cacheBindings);
            if(samplers!=expectedSamplers)printf("headed vertex array%d sampler span: actual %u expected %u\n",int(array),samplers,expectedSamplers);
            CHECK_EQ(samplers, expectedSamplers);
            CHECK_EQ(buffers, 2u);
            std::string msl, why;
            CHECK(SDL3_Translate_SPIRV_To_MSL(spirv, true, msl, error));
            CHECK(slots_kept(msl, samplers, why));
        }
    }
    std::string pixel, river, d3d;
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, pixel,
        COMBINER_SHADER_TARGET_SDL3_GPU));
    CHECK(pixel.find("FftHeadingTexture") != std::string::npos);
    CHECK(pixel.find("legacyWave=fftLocalAnalyticWave(legacyWave,localAnalyticGain)") != std::string::npos);
    CHECK(pixel.find("oceanWave=fftLocalAnalyticWave(oceanWave,localAnalyticGain)") != std::string::npos);
    CHECK(pixel.find("shoreRippleSlope+=fftLocalShoreRippleHeight(wavePosition,time)*localAnalyticGain.yz") != std::string::npos);
    const std::string field = WaterFftSampling::HeadingSource(false);
    // Legacy A/B remain exact in the first two slots of each five-texel cell.
    CHECK(field.find("FftHeadingTexture.SampleLevel(FftHeadingSampler,centre,0)") != std::string::npos);
    CHECK(field.find("FftHeadingTexture.SampleLevel(FftHeadingSampler,centre+float2(texel.x,0),0)") != std::string::npos);
    CHECK(field.find("[unroll] for(int y=0;y<2;++y) [unroll] for(int x=0;x<2;++x)") != std::string::npos);
    CHECK(field.find("FftHeadingTexture.Load") == std::string::npos);
    CHECK(field.find("weight>0?value/weight:0") != std::string::npos);
    // Broad swell and medium chop retain refraction; fine ripples use one stable wind rotation.
    CHECK(pixel.find("fftAccumulateHeading") == std::string::npos);
    CHECK(pixel.find("fftAccumulateChop(medium,p,lod,swell.rotation0,swell.weights.x)") != std::string::npos);
    CHECK(pixel.find("fine=fftWindSurface(p,0)") != std::string::npos);
    CHECK(WaterFftSampling::HeadingPixelSource().find("Texture12.SampleLevel(Sampler12,q/(13.0*fftWorldScale),lod)") != std::string::npos);
    const std::string chop = WaterFftSampling::HeadingPixelSource();
    if(!WaterCleanSpectrum::Enabled())CHECK(chop.find("Texture8.") == std::string::npos
        && chop.find("Texture9.") == std::string::npos);
    CHECK(chop.find("fftSwell(p,lod.x)") != std::string::npos);
    CHECK(chop.find("value.contactIncident=") != std::string::npos);
    CHECK(chop.find("value.incidentCompression=") != std::string::npos);
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_RIVER, pipeline, river,
        COMBINER_SHADER_TARGET_SDL3_GPU));
    CHECK(river.find("FftHeadingTexture") == std::string::npos);
    CHECK(river.find("fftLocalAnalyticWave") == std::string::npos);
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, d3d, COMBINER_SHADER_TARGET_D3D11));
    CHECK(d3d.find("FftHeadingTexture") == std::string::npos);
    CHECK(d3d.find("fftLocalAnalyticWave") == std::string::npos);
    std::vector<unsigned char> spirv;
    std::string error;
    const bool compiled = SDL3_Compile_HLSL_To_SPIRV(pixel, false, spirv, error);
    if (!compiled)
        printf("headed pixel: %s\n", error.c_str());
    CHECK(compiled);
    if (compiled) {
        const char *validator=getenv("ZH_SPIRV_VAL");
        if(validator && *validator)CHECK(validate(validator,spirv,error));
        unsigned samplers = 0, buffers = 0;
        SDL3_Shader_Slots(spirv, false, samplers, buffers);
        const char *surf = getenv("ZH_WATER_SURF_GPU");
        CHECK_EQ(samplers, surf && strcmp(surf, "1") == 0 ? 16u : 15u);
        std::string msl, why;
        CHECK(SDL3_Translate_SPIRV_To_MSL(spirv, false, msl, error));
        CHECK(slots_kept(msl, samplers, why));
    }
}

TEST(fft_local_water_preserves_original_swell_medium_and_compiles_numerical_fixture)
{
    // A/B experiment only: retain all frozen comparisons for the default evaluator.
    if (!WaterFftSampling::OneMediumWindEnabled()) {
    for (bool vertex :{false, true})
        for (unsigned resolution :{128u, 256u}) {
            std::string original = WaterHeadingLegacyReference::HeadingSource(vertex, resolution);
            WaterLocalWaveTest::ReplaceAll(original, "(width/2)",
                "(width/5)");
            WaterLocalWaveTest::ReplaceAll(original, "width/2-1",
                "width/5-1");
            WaterLocalWaveTest::ReplaceAll(original, "at.x*2,at.y",
                "at.x*5,at.y");
            WaterLocalWaveTest::ReplaceAll(original,
                "    // The FFT cascades, the waves actually seen moving at game scale, follow the refracted\n"
                "    // direction in 45-degree sectors. The field turns gradually and never flips across a channel,\n"
                "    // so the pairwise sector cross-fade stays spread out. Unreached water keeps the prevailing wind.",
                "    // Medium FFT chop follows the refracted direction in 45-degree sectors. The field turns\n"
                "    // gradually and never flips across a channel, so the pairwise cross-fade stays spread out.\n"
                "    // Fine FFT ripples use the map's prevailing rotation independently of this local field.");
            const std::string current = WaterFftSampling::HeadingSource(vertex, resolution);
            CHECK(current.compare(0, original.size(), original) == 0);
        }
    // Compare unchanged calculations to the immutable pre-local-water evaluator.
    // Only remove its old fine-cascade contribution and add the single wind call.
    auto function = [](const std::string & source, const char *signature) {
        const size_t begin = source.find(signature), end = source.find("\n}\n", begin);
        CHECK(begin != std::string::npos && end != std::string::npos);
        return begin == std::string::npos || end == std::string::npos ? std::string() : source.substr(begin,
            end + 3 - begin);
    };
    std::string originalVertex = WaterHeadingLegacyReference::HeadingVertexSource();
    WaterLocalWaveTest::ReplaceAll(originalVertex, "float3 fftRawDisplacement(float2 p)",
        "float3 fftLegacyDisplacement(float2 p)");
    const std::string vertex = WaterFftSampling::HeadingVertexSource();
    std::string mediumVertex = function(originalVertex, "float3 fftChopDisplacement(");
    WaterLocalWaveTest::ReplaceAll(mediumVertex,
        "    float3 c=FftDisplacement2.SampleLevel(FftSampler2,q/(13.0*fftWorldScale),0).xyz;\n", "");
    WaterLocalWaveTest::ReplaceAll(mediumVertex, "(b.xzy+c.xzy)",
        "b.xzy");
    CHECK(function(vertex, "float3 fftChopDisplacement(") == mediumVertex);
    std::string legacyVertex = function(originalVertex, "float3 fftLegacyDisplacement(");
    WaterLocalWaveTest::ReplaceAll(legacyVertex, "    return result;",
        "    result+=fftWindDisplacement(p);\n    return result;");
    CHECK(function(vertex, "float3 fftLegacyDisplacement(") == legacyVertex);
    const std::string windVertex = function(vertex, "float3 fftWindDisplacement(");
    CHECK(windVertex.find("sincos(FftParameters.w,r.y,r.x)") != std::string::npos);
    CHECK(windVertex.find("FftDisplacement2.SampleLevel(FftSampler2,q/(13.0*fftWorldScale),0)") != std::string::npos);
    CHECK(windVertex.find("swell") == std::string::npos);
    std::string originalPixel = WaterHeadingLegacyReference::HeadingPixelSource();
    WaterLocalWaveTest::ReplaceAll(originalPixel, "fftRawAndShadingSurface",
        "fftLegacyAndShadingSurface");
    WaterLocalWaveTest::ReplaceAll(originalPixel, "fftRawSurface",
        "fftLegacySurface");
    const std::string pixel = WaterFftSampling::HeadingPixelSource();
    std::string mediumPixel = function(originalPixel, "void fftAccumulateChop(");
    WaterLocalWaveTest::ReplaceAll(mediumPixel, "inout FftSurface medium,inout FftSurface fine,",
        "inout FftSurface medium,");
    for (const char *line :{
        "    float4 c=Texture12.SampleLevel(Sampler12,q/(13.0*fftWorldScale),lod.z);\n",
        "    float4 cd=Texture13.SampleLevel(Sampler13,q/(13.0*fftWorldScale),lod.z);\n",
        "    x=float3(cd.z,c.w,cd.x)*float3(-1.5,-1.5,1);y=float3(c.w,cd.w,cd.y)*float3(-1.5,-1.5,1);\n",
        "    fine.displacement+=w*fftRotateVector(c.xzy*float3(-1.5,-1.5,1)*fftWorldScale,r);\n",
        "    fine.derivativeX+=w*fftRotateVector(r.x*x-r.y*y,r);\n",
        "    fine.derivativeY+=w*fftRotateVector(r.y*x+r.x*y,r);\n"})
        WaterLocalWaveTest::ReplaceAll(mediumPixel, line, "");
    CHECK(function(pixel, "void fftAccumulateChop(") == mediumPixel);
    // The composition arithmetic is unchanged; sampling moved into reusable
    // per-cascade helpers, so filtered evaluation can retain resolved samples.
    const std::string oldSurface = function(originalPixel, "FftSurface fftSwellSurface(");
    const std::string composition = function(pixel, "FftSurface fftComposeSwellSurface(");
    const std::string compositionBegin = "    // Broad swell and medium chop carry ambient breaking and contact wash";
    CHECK(oldSurface.substr(oldSurface.find(compositionBegin)) == composition.substr(composition.find(compositionBegin)));
    const std::string paired = function(pixel, "void fftLegacyAndShadingSurface(");
    CHECK(paired.find("if(lod.y>0.0)medium=fftMediumSurface(p,lod,swell)") != std::string::npos);
    CHECK(paired.find("if(lod.z>0.0)fine=fftWindSurface(p,lod.z)") != std::string::npos);
    CHECK(paired.find("physical=fftComposeSwellSurface(medium,fine,swell);shading=physical") != std::string::npos);
    CHECK(paired.find("shading=fftSwellSurface") == std::string::npos);
    const std::string windPixel = function(pixel, "FftSurface fftWindSurface(");
    CHECK(windPixel.find("sincos(FftParameters.w,r.y,r.x)") != std::string::npos);
    CHECK(windPixel.find("Texture12.SampleLevel(Sampler12,q/(13.0*fftWorldScale),lod)") != std::string::npos);
    CHECK(windPixel.find("Texture13.SampleLevel(Sampler13,q/(13.0*fftWorldScale),lod)") != std::string::npos);
    CHECK(windPixel.find("fine.derivativeX=fftRotateVector(r.x*x-r.y*y,r)") != std::string::npos);
    CHECK(windPixel.find("fine.derivativeY=fftRotateVector(r.y*x+r.x*y,r)") != std::string::npos);
    CHECK(windPixel.find("swell") == std::string::npos);
    CHECK(windPixel.find("contactIncident") == std::string::npos);
    CHECK(windPixel.find("incidentCompression") == std::string::npos);
    }
    const std::string local = WaterFftSampling::LocalSource();
    CHECK(local.find("fftMediumModes") == std::string::npos);
    CHECK(local.find("fftPacket") == std::string::npos);
    CHECK(local.find("float3(13,21,31)") == std::string::npos);
    CHECK(local.find("fftStreamAdvected") != std::string::npos);
    CHECK(local.find("k*field.phase") == std::string::npos);
    CHECK(local.find("velocity*elapsedGradient.x") != std::string::npos);
    CHECK(local.find("bankBytes-128.0") != std::string::npos);
    CHECK(local.find("influence[i]>0.0?") != std::string::npos);
    CHECK(local.find("fftStreamProject(velocity,velocityX,velocityY,shore,shoreX,shoreY)") != std::string::npos);
    CHECK(local.find("shoreX*remove+shore*(removeSlope*dx)") != std::string::npos);
    CHECK(local.find("fields.influence.x==0.0") != std::string::npos);
    SavedShaderOption crest("ZH_WATER_COAST_CREST"), fft("ZH_WATER_FFT");
    CHECK(setenv(crest.name, "1", 1) == 0);
    CHECK(unsetenv(fft.name) == 0);
    PixelPipelineDescription pipeline = {};
    std::string coastalSource, coastalError;
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, coastalSource,
        COMBINER_SHADER_TARGET_SDL3_GPU));
    CHECK(coastalSource.find("coastalCorrection=fftLocalAnalyticWave(coastalCorrection,localAnalyticGain)") != std::string::npos);
    std::vector<unsigned char> coastalSpirv;
    const bool coastCompiled = SDL3_Compile_HLSL_To_SPIRV(coastalSource, false, coastalSpirv, coastalError);
    if (!coastCompiled)
        printf("local analytic coastal correction: %s\n", coastalError.c_str());
    CHECK(coastCompiled);
    // A/B experiment only: the clean three-band evaluator is compiled in the dedicated view test.
    if(WaterCleanSpectrum::Enabled())return;
    for (unsigned resolution :{128u, 256u}) {
        std::string source = WaterLocalWaveTest::PixelSource(64, resolution);
        // A/B experiment only: the assembled fixture needs the production struct extension.
        if (WaterFftSampling::OneMediumWindEnabled()) {
            WaterLocalWaveTest::ReplaceAll(source,"struct FftSurface {","struct FftSurface {float mediumBreakFoam;");
            WaterLocalWaveTest::ReplaceAll(source,"fftLocalSurface(original,f,","fftLocalSurface(p,original,f,");
            WaterLocalWaveTest::ReplaceAll(source,"fftLocalSurface(original,route,","fftLocalSurface(p,original,route,");
        }
        std::vector<unsigned char> spirv;
        std::string error, msl;
        const bool compiled = SDL3_Compile_HLSL_To_SPIRV(source, false, spirv, error);
        if (!compiled)
            printf("local water reference fixture tier %u: %s\n", resolution, error.c_str());
        CHECK(compiled);
        if (compiled)
            CHECK(SDL3_Translate_SPIRV_To_MSL(spirv, false, msl, error));
    }
}
#endif

#include "Platform/HazardCloudCore.h"
#include "../GameEngineDevice/Source/Renderer/LegacyAdapter/SdlHazardCloudSharedShader.h"

TEST(direct3d11_modern_water_source_matches_the_material_controls_baseline)
{
	// Both retain the optional ford field. Only rivers carry the moving bands and glints.
	// Both programs include the shared receiver-plane correction for sun shadows.
	const uint64_t expected[] = {2685142326808769076ull, 8843399693760812313ull};
	unsigned index = 0;
	for (auto program : {ENGINE_SHADER_WATER_TRAPEZOID, ENGINE_SHADER_WATER_RIVER}) {
		PixelPipelineDescription pipeline = {}; std::string source;
		CHECK(EngineShader_Pixel_Program(program, pipeline, source, COMBINER_SHADER_TARGET_D3D11));
		CHECK(source.find("waterHullBowWash(local-bow,")!=std::string::npos);
		CHECK(source.find("input.Position.xy *= waterPixelScale();")!=std::string::npos);
		CHECK(source.find("const float minOpacity=0.02;")!=std::string::npos);
		CHECK(source.find("if(packed.a<=minOpacity) return 0;")!=std::string::npos);
		CHECK(source.find("direction=waterFoamRecordedDirection(")!=std::string::npos);
		CHECK(source.find("waterFord(world.xy,baseLevel,surfaceTerrainHeight,")!=std::string::npos);
		CHECK((source.find("riverCausticFocus(")!=std::string::npos)==(program==ENGINE_SHADER_WATER_RIVER));
		CHECK(source.find("physicalRotor")==std::string::npos);
		CHECK(source.find("waterRotorPhysical")==std::string::npos);
		uint64_t hash = 14695981039346656037ull;
		for (unsigned char value : source) { hash ^= value; hash *= 1099511628211ull; }
		if (hash != expected[index]) printf("Modern D3D11 water source %u hash: %llu\n", index, (unsigned long long)hash);
		CHECK(hash == expected[index++]);
	}
}

#if defined(__linux__)
TEST(aircraft_ripple_screen_bounds_are_conservative)
{
    float packet[WaterAircraftRipple::Registers][4]={}; packet[0][0]=1;
    packet[2][0]=0; packet[2][1]=0; packet[2][2]=0; packet[2][3]=0.1f;
    float m[16]={};m[0]=m[5]=m[10]=m[15]=1;
    const float viewport[4]={0.5f,0.5f,100,100};
    WaterAircraftScissor::Rect out{}, clip={0,0,100,100};
    CHECK(WaterAircraftScissor::Project(packet,m,viewport,clip,out));
    CHECK(out.x<=45 && out.y<=45 && out.x+out.w>=56 && out.y+out.h>=56);
    packet[2][0]=4;
    CHECK(WaterAircraftScissor::Project(packet,m,viewport,clip,out));
    CHECK(out.w==0);
    m[15]=-1;
    CHECK(!WaterAircraftScissor::Project(packet,m,viewport,clip,out));
}

TEST(aircraft_ripple_screen_bounds_reject_unprojectable_inputs)
{
    float packet[WaterAircraftRipple::Registers][4] = {};
    packet[0][0] = 1;
    packet[WaterAircraftRipple::HeaderRegisters][3] = 0.1f;
    float m[16] = {};
    m[0] = m[5] = m[10] = m[15] = 1;
    const float viewport[4] = {0, 0, 100, 100};
    const WaterAircraftScissor::Rect clip = {0, 0, 100, 100};
    WaterAircraftScissor::Rect out{};
    const WaterAircraftScissor::Rect overflowing = {(std::numeric_limits<int32_t>::max)() - 10, 0, 100, 100};
    CHECK(!WaterAircraftScissor::Project(packet, m, viewport, overflowing, out));
    const float invalidViewport[4] = {0, 0, std::numeric_limits<float>::quiet_NaN(), 100};
    CHECK(!WaterAircraftScissor::Project(packet, m, invalidViewport, clip, out));
    // Positive centre W is insufficient when the event box straddles the eye plane.
    m[11] = 1;
    CHECK(!WaterAircraftScissor::Project(packet, m, viewport, clip, out));
}

TEST(water_fft_turn_current_advects_incident_samples_in_both_stages)
{
    using namespace WaterFftSampling;
    CHECK(EncodeTurnDrift(0xffa13421u,0,0)==0x80a13480u);
    CHECK(EncodeTurnDrift(0x00a13400u,-1.5f,2.25f)==0xc8a13450u);
    if(!Enabled())return;
    for(bool main:{false,true}) {
        if(main && !WaterCleanSpectrum::Enabled())continue;
        PixelPipelineDescription pipeline={};
        std::string pixel;
        CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,pixel,COMBINER_SHADER_TARGET_SDL3_GPU,false,main));
        CHECK(pixel.find("fftSurface(turn,wavePosition,")!=std::string::npos);
        CHECK(pixel.find("p-turn.drift,context.depth,shadingLod")!=std::string::npos ||
            pixel.find("fftRawAndShadingSurface(p-turn.drift,shadingLod,value,shading)")!=std::string::npos);
        CHECK(pixel.find("fftApplyTurn(value,turn)")!=std::string::npos);
        CHECK(pixel.find("fftApplyTurn(shading,turn)")!=std::string::npos);
        CHECK(pixel.find("input.Diffuse.a=SunColour.w-2.0")!=std::string::npos);
        for(bool lift:{false,true}) {
            VertexPipelineDescription desc=shader_cases_detail::plain_vertex();
            desc.FVF=0x252;desc.StageCount=4;
            std::string vertex;
            CHECK(VertexShader_Generate(desc,VERTEX_SHADER_TARGET_D3D11,vertex));
            CHECK(WrapVertex(vertex,lift,false,true,true,main));
            CHECK(vertex.find("fftTurnGain(drift)*fftRawDisplacement(p-drift")!=std::string::npos);
            CHECK(vertex.find("drift,parameter,input.TexCoord1.y")!=std::string::npos);
            CHECK(vertex.find("vesselGeneratedWave(p,level,WaterParameters.x")!=std::string::npos);
        }
    }
}

TEST(aircraft_ripple_debug_compiles_only_when_selected)
{
    SavedShaderOption debug("ZH_WATER_DEBUG");
    PixelPipelineDescription pipeline={}; std::string ordinary,diagnostic;
    CHECK(unsetenv(debug.name)==0);
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,ordinary,COMBINER_SHADER_TARGET_SDL3_GPU));
    CHECK(setenv(debug.name,"aircraft-ripples",1)==0);
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,diagnostic,COMBINER_SHADER_TARGET_SDL3_GPU,false,false,false,true));
    const char *combinedSlope="saturate(length((aircraftSlope+physicalRotorSlope))*4.0)";
    CHECK(ordinary.find(combinedSlope)==std::string::npos);
    CHECK(ordinary.find("waterRotorPhysicalSurface()")!=std::string::npos);
    CHECK(ordinary.find("AircraftRippleHeader")==std::string::npos);
    CHECK(ordinary.find("current=float4(physicalRotorHeight,")==std::string::npos);
    CHECK(diagnostic.find(combinedSlope)!=std::string::npos);
    CHECK(diagnostic.find("physicalRotorSurface && c.x==0.0 && c.w==1.0")!=std::string::npos);
    checkCompiledWaterUniformLayout(diagnostic,false,"CombinerConstants",WaterHullVisual::Enabled());
    CHECK(setenv(debug.name,"aircraft-reflection",1)==0);
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,diagnostic,COMBINER_SHADER_TARGET_SDL3_GPU,false,false,false,true));
    CHECK(diagnostic.find("saturate(length(reflectedRotorSlope)*4.0)")!=std::string::npos);
    CHECK(diagnostic.find("passingCrests")==std::string::npos);
    CHECK(setenv(debug.name,"aircraft-interference",1)==0);
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,diagnostic,COMBINER_SHADER_TARGET_SDL3_GPU,false,false,false,true));
    CHECK(diagnostic.find("aircraftAddCrest(passingCrests")!=std::string::npos);
    CHECK(diagnostic.find("float change=combinedCrest-max(")!=std::string::npos);
    checkCompiledWaterUniformLayout(diagnostic,false,"CombinerConstants",WaterHullVisual::Enabled());
    // Physical tails need their diagnostic without any live event packet. Neither
    // diagnostic changes the ordinary release variant or its packet-free layout.
    for(const char *view:{"rotor-surface","rotor-surface-terms"}) {
        CHECK(setenv(debug.name,view,1)==0);
        CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,diagnostic,COMBINER_SHADER_TARGET_SDL3_GPU));
        CHECK(diagnostic.find("AircraftRippleHeader")==std::string::npos);
        CHECK(diagnostic.find("physicalRotorSlope")!=std::string::npos);
        CHECK(diagnostic.find(strcmp(view,"rotor-surface")==0
            ? "current=float4(saturate(physicalRotorHeight/3.0)"
            : "current=float4(physicalRotorHeight,continuousHeight,physicalRotorSlope)")!=std::string::npos);
        checkCompiledWaterUniformLayout(diagnostic,false,"CombinerConstants",WaterHullVisual::Enabled());
    }
    CHECK(unsetenv(debug.name)==0);
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,diagnostic,COMBINER_SHADER_TARGET_SDL3_GPU));
    CHECK(ordinary==diagnostic);
}

TEST(physical_rotor_packets_select_ordinary_water_without_hiding_analytic_events)
{
    using namespace WaterAircraftRipple;
    float packet[Registers][4]={};
    CHECK(!HasAnalyticEvents(packet,2,0));
    CHECK(!HasAnalyticEvents(nullptr,2,0));
    packet[0][0]=1;
    float *kind=packet[HeaderRegisters+2];kind[3]=1;
    CHECK(!HasAnalyticEvents(packet,2,0));
    CHECK(!HasAnalyticEvents(packet,3,0));
    for(float mode:{0.f,1.f,1.5f,2.5f,3.5f,std::numeric_limits<float>::quiet_NaN()})
        CHECK(HasAnalyticEvents(packet,mode,0));
    for(float river:{-1.f,1.f,std::numeric_limits<float>::quiet_NaN()})
        CHECK(HasAnalyticEvents(packet,2,river));
    // Jets, crashes, unadmitted rotors and old captures retain the full analytic
    // packet. Only exact physical admission on a supported draw can omit it.
    for(float eventKind:{-1.f,1.f,2.f,std::numeric_limits<float>::quiet_NaN()}) {
        kind[0]=eventKind;CHECK(HasAnalyticEvents(packet,2,0));
    }
    kind[0]=0;
    for(float admission:{0.f,.75f,2.f,std::numeric_limits<float>::quiet_NaN()}) {
        kind[3]=admission;CHECK(HasAnalyticEvents(packet,2,0));
    }
    kind[3]=1;packet[HeaderRegisters][0]=std::numeric_limits<float>::infinity();
    CHECK(HasAnalyticEvents(packet,2,0));packet[HeaderRegisters][0]=0;
    for(float count:{1.5f,float(MaxEvents+1),std::numeric_limits<float>::infinity()}) {
        packet[0][0]=count;CHECK(HasAnalyticEvents(packet,2,0));
    }
    packet[0][0]=float(MaxEvents);
    for(unsigned i=0;i<MaxEvents;++i) packet[HeaderRegisters+i*EventRegisters+2][3]=1;
    CHECK(!HasAnalyticEvents(packet,2,0));
    float *last=packet[HeaderRegisters+(MaxEvents-1)*EventRegisters+2];
    for(float eventKind:{1.f,2.f}) {
        last[0]=eventKind;CHECK(HasAnalyticEvents(packet,2,0));
    }
    last[0]=0;last[3]=0;CHECK(HasAnalyticEvents(packet,2,0));last[3]=1;
    for(const char *debug:{"aircraft-ripples","aircraft-reflection","aircraft-interference"})
        CHECK(HasAnalyticEvents(packet,2,0)||IsDiagnostic(debug));
    CHECK(!IsDiagnostic("normal")&&!IsDiagnostic("rotor-surface"));
    packet[0][0]=0;
    CHECK(!HasAnalyticEvents(packet,0,0));
}

TEST(physical_rotor_foam_transport_preserves_obstacles_and_visibility)
{
    using WaterAircraftRipple::EncodeSurfaceFoam;
    const unsigned colour=0xa572c93bu;
    struct Case {float coverage;unsigned expected;};
    const Case cases[]={{-1.f,0},{0.f,0},{.125f,32},{.5f,128},{1.f,255},{2.f,255},
        {std::numeric_limits<float>::quiet_NaN(),0}};
    for(const auto &test:cases) {
        const unsigned encoded=EncodeSurfaceFoam(colour,test.coverage);
        CHECK((encoded&0xffff00ffu)==(colour&0xffff00ffu));
        CHECK(((encoded>>8)&255)==test.expected);
    }
}

TEST(physical_rotor_foam_uses_the_common_fresh_vessel_material)
{
    SavedShaderOption debug("ZH_WATER_DEBUG");CHECK(unsetenv(debug.name)==0);
    PixelPipelineDescription pipeline={};
    // The clean-main specialization rewrites the generated material as text.
    // Exercise that actual source, the idle/scissored variant and river compatibility.
    for(bool clean:{false,true}) for(bool aircraft:{false,true})
        for(auto program:{ENGINE_SHADER_WATER_TRAPEZOID,ENGINE_SHADER_WATER_RIVER}) {
            if(clean && (!WaterCleanSpectrum::Enabled() || program==ENGINE_SHADER_WATER_RIVER))continue;
            std::string source;
            CHECK(EngineShader_Pixel_Program(program,pipeline,source,COMBINER_SHADER_TARGET_SDL3_GPU,
                false,clean,false,aircraft));
            CHECK(source.find("coverage=(OpticalParameters.w==3.0 && WaterParameters.y<0.5) || waterAircraftMeshSurface()")!=std::string::npos);
            CHECK(source.find("waterAircraftMeshSurface() ? (input.Diffuse.b*255.0-128.0)/63.0 : input.TexCoord0.y")!=std::string::npos);
            CHECK(source.find("max(waterRotorPhysicalFoam(input.Diffuse.g),waterAircraftFoam(wavePosition,baseLevel))")!=std::string::npos);
            CHECK(source.find("if((channels&8u)!=0u) recorded.a=sample.x")!=std::string::npos);
            CHECK(source.find("return waterFoamHistoryTile(uv,1u).a;")!=std::string::npos);
            const size_t cluster=source.find("rotorFoam=waterFoamContactPatches(wavePosition,rotorFoam,foamFootprint,time)");
            const size_t dose=source.find("freshFoam=max(freshFoam,rotorFoam)");
            const size_t material=source.find("vesselFoam=waterFoamMicroCoverage(wavePosition,vesselFoam,foamFootprint,foamAge,time)");
            CHECK(cluster<dose && dose<material && material!=std::string::npos);
            CHECK(source.find("rotorFoam*=smoothstep(0.0,1.5,depth)*saturate(input.Diffuse.r)")!=std::string::npos);
            CHECK(source.find("vesselFoam*=smoothstep(0.0,0.006,hullEffects.z)")!=std::string::npos);
            CHECK((source.find("AircraftRippleHeader")!=std::string::npos)==aircraft);
            checkCompiledWaterUniformLayout(source,false,"CombinerConstants",WaterHullVisual::Enabled());
        }
}

TEST(aircraft_ripple_variants_keep_idle_water_free_of_aircraft_work)
{
    SavedShaderOption debug("ZH_WATER_DEBUG");
    CHECK(unsetenv(debug.name)==0);
    PixelPipelineDescription pipeline={};
    for(auto program:{ENGINE_SHADER_WATER_TRAPEZOID,ENGINE_SHADER_WATER_RIVER}) {
        std::string idle,active;
        CHECK(EngineShader_Pixel_Program(program,pipeline,idle,COMBINER_SHADER_TARGET_SDL3_GPU));
        CHECK(EngineShader_Pixel_Program(program,pipeline,active,COMBINER_SHADER_TARGET_SDL3_GPU,
            false,false,false,true));
        CHECK(idle.find("AircraftRippleHeader")==std::string::npos);
        CHECK(idle.find("rotorWaterPath")==std::string::npos);
        CHECK(idle.find("rotorBedGradient")==std::string::npos);
        CHECK(idle.find("crestReflection")==std::string::npos);
        CHECK(active.find("AircraftRippleHeader")!=std::string::npos);
        // A river cannot use the ocean swell, shore fit or vessel history.
        // Both programs still need river wakes, and only the active one
        // evaluates shell crests and suspended sediment.
        for (const auto *source : {&idle, &active}) {
            const bool river=program==ENGINE_SHADER_WATER_RIVER;
            CHECK((source->find("float offshore = 0.0;")!=std::string::npos)==river);
            CHECK((source->find("WaveCage cage=(WaveCage)0;")!=std::string::npos)==river);
            CHECK((source->find("float3 historyFoam=0;")!=std::string::npos)==river);
            CHECK((source->find("float shoreRippleWeight=0.0;")!=std::string::npos)==river);
            CHECK((source->find("unitWake=riverUnitWake(")!=std::string::npos)==(river && WaterFftSampling::Enabled()));
            CHECK((source->find("waterReaction(reaction,")!=std::string::npos)==(source==&active));
            CHECK((source->find("scene=waterBedReaction(")!=std::string::npos)==(source==&active));
        }
        checkCompiledWaterUniformLayout(idle,false,"CombinerConstants",WaterHullVisual::Enabled());
        checkCompiledWaterUniformLayout(active,false,"CombinerConstants",WaterHullVisual::Enabled());
    }
}

TEST(screen_reflection_modes_are_bounded_and_selected_per_draw)
{
	using namespace WaterScreenReflection;
	CHECK(Resolve(nullptr,0) == Mirror && Resolve(nullptr,1) == ScreenSpace && Resolve(nullptr,2) == Hybrid);
	CHECK(Resolve(nullptr,-1) == Hybrid && Resolve(nullptr,99) == Hybrid);
	for (int setting = 0; setting < 5; ++setting) CHECK(Resolve(nullptr,setting, false) == SkyOnly);
	CHECK(UsesMirror(Mirror) && UsesMirror(Hybrid) && !UsesMirror(ScreenSpace) && !UsesMirror(SkyOnly));
	CHECK(Traces(ScreenSpace) && Traces(Hybrid) && !Traces(Mirror) && !Traces(SkyOnly));
	for (auto program : {ENGINE_SHADER_WATER_TRAPEZOID, ENGINE_SHADER_WATER_RIVER}) {
		PixelPipelineDescription pipeline = {}; std::string source;
		CHECK(EngineShader_Pixel_Program(program, pipeline, source, COMBINER_SHADER_TARGET_SDL3_GPU));
		CHECK(source.find("waterScreenReflection(world, view, environmentNormal") != std::string::npos);
		CHECK(source.find("MaterialParameters.w>0.5") != std::string::npos);
		CHECK(source.find("waterMirrorFiltered(reflectionUV+distortion") != std::string::npos);
		CHECK(source.find("SsrRayAddresses") == std::string::npos);
		std::string raySource;
		CHECK(EngineShader_Pixel_Program(program, pipeline, raySource, COMBINER_SHADER_TARGET_SDL3_GPU,
			false, false, true));
		CHECK(raySource.find("uint4 SsrRayAddresses;") != std::string::npos);
		CHECK(raySource.find("ZHR_WaterRayFirstStep") != std::string::npos);
	}
	CHECK(MirrorSize(Mirror) == 512 && MirrorSize(Hybrid) == 1024);
	CHECK(MirrorSize(Mirror, 0) == 256 && MirrorSize(Hybrid, 0) == 512);
}
#endif

TEST(sdl_authored_lod_coverage_compiles_for_the_main_view)
{
	CombinerDescription description = {};
	description.StageCount = 1;
	description.Stages[0].ColourOperation = FF_TOP_SELECTARG1;
	description.Stages[0].AlphaOperation = FF_TOP_SELECTARG1;
	description.Stages[0].ColourArgument1 = FF_TA_TEXTURE;
	description.Stages[0].AlphaArgument1 = FF_TA_TEXTURE;
	description.Stages[0].TextureBound = true;
	description.DrawEffect = DRAW_EFFECT_LOD;
	std::string generated, log;
	std::vector<unsigned char> spirv;
	CHECK(CombinerShader_Generate(description, COMBINER_SHADER_TARGET_SDL3_GPU, generated));
	CHECK(generated.find("current = effect_lod(") != std::string::npos);
	CHECK(SDL3_Compile_HLSL_To_SPIRV(generated, false, spirv, log));
}

TEST(sdl_cloak_caster_fits_the_eight_slot_draw_contract)
{
	for (unsigned textured = 0; textured < 2; ++textured) {
		CombinerDescription description = {};
		description.StageCount = 1;
		description.Stages[0].ColourOperation = FF_TOP_SELECTARG1;
		description.Stages[0].AlphaOperation = FF_TOP_SELECTARG1;
		description.Stages[0].ColourArgument1 = textured ? FF_TA_TEXTURE : FF_TA_DIFFUSE;
		description.Stages[0].AlphaArgument1 = description.Stages[0].ColourArgument1;
		description.Stages[0].TextureBound = textured != 0;
		description.DrawEffect = DRAW_EFFECT_CLOAK_SHADOW;
		std::string generated;
		CHECK(CombinerShader_Generate(description, COMBINER_SHADER_TARGET_SDL3_GPU, generated));
		// The cosmetic cloak's scene texture is outside SDL's eight-slot layout.
		// Ordered caster coverage must not inherit that unused declaration.
		CHECK(generated.find("SceneColour") == std::string::npos);
		CHECK(generated.find("effect_cloak_shadow") != std::string::npos);
		for (unsigned depth_only = 0; depth_only < 2; ++depth_only) {
			std::string hlsl = generated;
			if (depth_only) {
				// Compile the same depth-only entry point used by Sun_Pixel_Program.
				const std::string entry = "float4 main(Input input) : SV_Target";
				const size_t at = hlsl.find(entry);
				CHECK(at != std::string::npos);
				if (at == std::string::npos) continue;
				hlsl.replace(at, entry.size(), "float4 sunCasterPixel(Input input)");
				hlsl += "\nvoid main(Input input) { sunCasterPixel(input); }\n";
			}
			std::vector<unsigned char> spirv;
			std::string log;
			const bool compiled = SDL3_Compile_HLSL_To_SPIRV(hlsl, false, spirv, log);
			CHECK(compiled);
			if (!compiled) {
				printf("  cloak caster: %s\n", log.c_str());
				continue;
			}
			unsigned samplers = 0, uniforms = 0;
			SDL3_Shader_Slots(spirv, false, samplers, uniforms);
			CHECK(samplers <= 8);
			CHECK_EQ(uniforms, 1u);
		}
	}
}

TEST(shared_cloud_programs_compile_validate_and_translate)
{
	using HazardCloudShared::ShaderPass;
	const char *validator = getenv("ZH_SPIRV_VAL");
	std::vector<std::pair<std::string, bool>> programs = {
		{HazardCloud::vertexShader(), true},
		{HazardCloud::emberVertexShader(true), true},
		{HazardCloud::emberPixelShader(true), false}
	};
	for (unsigned pass = 0; pass < unsigned(ShaderPass::Count); ++pass)
		programs.push_back({HazardCloudShared::sharedPixelShader(static_cast<ShaderPass>(pass)), false});
	for (const auto &program : programs) {
		std::vector<unsigned char> spirv;
		std::string log, msl;
		const bool compiled = SDL3_Compile_HLSL_To_SPIRV(program.first, program.second, spirv, log);
		CHECK(compiled);
		if (!compiled) { printf("shared cloud shader: %s\n", log.c_str()); continue; }
		if (validator && *validator) CHECK(validate(validator, spirv, log));
		else printf("SKIPPED shared cloud spirv-val: validator unavailable\n");
		CHECK(SDL3_Translate_SPIRV_To_MSL(spirv, program.second, msl, log));
		unsigned samplers = 0, uniforms = 0;
		SDL3_Shader_Slots(spirv, program.second, samplers, uniforms);
		CHECK_EQ(uniforms, program.first == HazardCloud::vertexShader() ? 0u : 1u);
	}
}

#if defined(__linux__)
// A/B experiment only: compile each new view through ShaderCross and retain the sampler contract.
TEST(water_medium_experiment_depth_bands_breaking_and_debug_views_compile)
{
    SavedShaderOption debug("ZH_WATER_DEBUG");
    const bool medium=WaterFftSampling::OneMediumWindEnabled();
    PixelPipelineDescription pipeline={};
    for(const char *view:{"medium-depth","band-gains","break-foam","field-offshore","field-depth",
        "field-heading","field-phase","field-sectors","wave-masks","wave-masks2",
        "shared-amplitude","shared-direction","shared-height",
        "clean-bands","clean-jacobian","clean-roughness","clean-shore","clean-height"}) {
        CHECK(setenv(debug.name,view,1)==0);
        std::string source,error,msl,why;std::vector<unsigned char> spirv;
        CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,source,COMBINER_SHADER_TARGET_SDL3_GPU));
        CHECK((source.find("#define WATER_ONE_MEDIUM 1")!=std::string::npos)==medium);
        CHECK(source.find("mediumTerrainHeight")==std::string::npos);
        if(medium) {
            CHECK(source.find("float4 fftMediumDepthField(float2 p)")!=std::string::npos);
            CHECK(source.find("crest-0.20*D")!=std::string::npos);
            CHECK(source.find("fftMediumFlowSurface")!=std::string::npos);
        }
        // A/B experiment only: CLEAN takes precedence; all three unrotated bands are live.
        if(WaterCleanSpectrum::Enabled()) {
            CHECK(!WaterFftSampling::SharedEnabled());
            CHECK(source.find("fftCleanAndShadingSurface(p,cleanDepth,lod,physical,shading)")!=std::string::npos);
            CHECK(source.find("if (mediumDepthField.w>0.5) localTerrain=1.0;")!=std::string::npos);
            CHECK(source.find("fftCleanLook.z*unresolvedSlopeVariance")!=std::string::npos);
            CHECK((source.find("spectral.shadingDisplacement.z)/heightRms")!=std::string::npos)==!WaterCleanProfile::Get().nosss);
        }
        if(WaterFftSampling::SharedEnabled()) {
            CHECK(source.find("FftSharedWave fftSharedWave(float2 p,float footprint)")!=std::string::npos);
            CHECK(source.find("side+2*at.y+word/4")!=std::string::npos);
            CHECK(source.find("if(mediumDepthField.w>0.5) {analyticRemainder=false;waveModel=1.0;}")!=std::string::npos);
            CHECK(source.find("if (mediumDepthField.w>0.5) localTerrain=1.0;")!=std::string::npos);
            CHECK(source.find("mediumBreakFoam=(mediumDepthField.w>0.5?0.0:spectral.mediumBreakFoam)")!=std::string::npos);
        } else CHECK(source.find("FftSharedWave")==std::string::npos);
        const bool compiled=SDL3_Compile_HLSL_To_SPIRV(source,false,spirv,error);
        if(!compiled)printf("medium debug %s: %s\n",view,error.c_str());
        CHECK(compiled);if(!compiled)continue;
        unsigned samplers=0,buffers=0;SDL3_Shader_Slots(spirv,false,samplers,buffers);
        const char *validator=getenv("ZH_SPIRV_VAL");
        if(validator&&*validator)CHECK(validate(validator,spirv,error));
        CHECK(SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,error));
        CHECK(slots_kept(msl,samplers,why));
        CHECK(samplers<=16);
        if(WaterCleanSpectrum::Enabled())checkCleanSpecialized(view);
    }
}
#endif

#if defined(__linux__)
TEST(water_clean_live_tuning_nondefault)
{
    if(!WaterTuning::Enabled())return;
    using namespace WaterTuning;
    struct Restore {Values saved=Current();~Restore(){Apply(saved);}} restore;
    Values defaults;Apply(defaults);
    const auto defaultConfig=WaterFftSpectrum::ForResolution(128);
    CHECK(WaterFftSpectrum::InitialSpectrum(defaultConfig,true)==WaterFftSpectrum::CleanInitialSpectrum(
        defaultConfig,WaterCleanSpectrum::Settings(),WaterCleanSpectrum::SpectrumSplit()));
    Values changed=Parse("wind_speed=19\nfetch=80000\nswell=1.8\ntravel_angle=70\ntravel_mode=manual\n"
        "height_long=2.4\nheight_medium=1.1\nheight_fine=.32\nsplit=spectrum\nchop_long=.8\nchop_short=2.1\n"
        "wave_speed=.9\ndepth_long=35\ndepth_medium=17\ndepth_fine=7\ncrest_color=.6\nfoam_threshold=.88\nglint=3.2\n"
        "sea2_share=.4\nsea2_angle=70\nsea2_wavelength=800\nsea2_spread=3\nspread=2\nshore_turn=.8\nshore_reach=1200\nshore_tile=850\nshore_sharp=5\nshore_bands=long_medium\nshore_max_turn=35\nheading_follow=.35\n",
        Current(),[](unsigned,const char*){CHECK(false);});
    const auto config=WaterFftSpectrum::ForResolution(128);
    const auto before=WaterFftSpectrum::InitialSpectrum(config,true);
    const auto oldVariance=WaterFftFiltering::SpectrumVariance(config,true);
    PixelPipelineDescription pipeline={};std::string original;
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,original,COMBINER_SHADER_TARGET_SDL3_GPU));
    CHECK(Apply(changed)==Count-1); // spectrum split is already the approved default
    CHECK(before!=WaterFftSpectrum::InitialSpectrum(config,true));
    CHECK(oldVariance!=WaterFftFiltering::SpectrumVariance(config,true));
    for(bool split:{false,true}) {
        changed.value[Split]=split;Apply(changed);
        for(unsigned resolution:{64u,128u,256u}) {
            const auto tier=WaterFftSpectrum::ForResolution(resolution);
            const auto initial=WaterFftSpectrum::InitialSpectrum(tier,true);
            const auto rms=WaterFftSpectrum::SpectrumHeightRms(initial);
            CHECK(WaterFftFiltering::SpectrumVariance(tier,true)==WaterFftFiltering::UnresolvedSlopeVariance(initial,tier));
            double total=0,target=0;
            for(unsigned c=0;c<3;++c) {
                total+=rms[c]*rms[c];target+=changed.value[HeightLong+c]*changed.value[HeightLong+c];
                if(!split)CHECK_NEAR(rms[c],changed.value[HeightLong+c],1e-6);
            }
            CHECK_NEAR(total,target,1e-5);
        }
    }
    std::string source,log;std::vector<unsigned char> spirv;
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,source,COMBINER_SHADER_TARGET_SDL3_GPU));
    // Values live in the uploaded block: no material source/key changes while dragging.
    CHECK(source==original);
    CHECK(source.find("WaterTuningDepth.x,mediumDepth")!=std::string::npos);
    CHECK(source.find("#define fftLostSlopeVariance WaterTuningVariance")!=std::string::npos);
    CHECK(SDL3_Compile_HLSL_To_SPIRV(source,false,spirv,log));
    checkCompiledWaterUniformLayout(source,false,"CombinerConstants",WaterHullVisual::Enabled());
    VertexPipelineDescription vertexDescription=shader_cases_detail::plain_vertex();
    vertexDescription.FVF=0x252;vertexDescription.StageCount=4;
    CHECK(VertexShader_Generate(vertexDescription,VERTEX_SHADER_TARGET_D3D11,source));
    CHECK(WaterFftSampling::WrapVertex(source,false,false,true,true));
    CHECK(SDL3_Shader_Retarget(source,true));
    CHECK(SDL3_Compile_HLSL_To_SPIRV(source,true,spirv,log));
    checkCompiledWaterUniformLayout(source,true,"WaterVertexParameters",false);
    // Speed edits retain phase at the preceding frame's time.
    const float phase=WaterFftSampling::PhaseTime(10);
    changed.value[WaveSpeed]=.3;Apply(changed);
    CHECK_NEAR(WaterFftSampling::PhaseTime(10),phase,1e-5);
    CHECK_NEAR(WaterFftSampling::PhaseTime(11),phase+.3,1e-5);
}
#endif

#if defined(__linux__)
static void checkCleanSamplerBindings(const std::vector<unsigned char> &spirv,bool vertex,bool array)
{
    std::vector<SpvId> words(spirv.size()/4);memcpy(words.data(),spirv.data(),spirv.size());
    spvc_context context=NULL;CHECK(spvc_context_create(&context)==SPVC_SUCCESS);if(!context)return;
    spvc_parsed_ir ir=NULL;spvc_compiler compiler=NULL;spvc_resources resources=NULL;
    const bool parsed=spvc_context_parse_spirv(context,words.data(),words.size(),&ir)==SPVC_SUCCESS
        && spvc_context_create_compiler(context,SPVC_BACKEND_NONE,ir,SPVC_CAPTURE_MODE_TAKE_OWNERSHIP,&compiler)==SPVC_SUCCESS
        && spvc_compiler_create_shader_resources(compiler,&resources)==SPVC_SUCCESS;
    CHECK(parsed);
    if(parsed) {
        const spvc_reflected_resource *images=NULL;size_t count=0;
        CHECK(spvc_resources_get_resource_list_for_type(resources,SPVC_RESOURCE_TYPE_SEPARATE_IMAGE,&images,&count)==SPVC_SUCCESS);
        std::map<unsigned,std::string> occupied;
        for(size_t i=0;i<count;++i) {
            const std::string name=images[i].name;const unsigned slot=spvc_compiler_get_decoration(compiler,images[i].id,SpvDecorationBinding);
            CHECK(slot<16);CHECK(occupied.emplace(slot,name).second);
            if(name=="FftCleanDepth")CHECK_EQ(slot,vertex?5u:(array?12u:5u));
            if(name=="FftCleanRotation")CHECK_EQ(slot,vertex?6u:(array?13u:6u));
            if(name=="FftHeadingTexture")CHECK_EQ(slot,vertex?4u:(array?11u:14u));
        }
    }
    spvc_context_destroy(context);
}
static void checkCleanSpecialized(const char *view)
{
    PixelPipelineDescription pipeline={};std::string source,error,msl;std::vector<unsigned char> spirv;
    const char *validator=getenv("ZH_SPIRV_VAL");
    CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,source,COMBINER_SHADER_TARGET_SDL3_GPU,false,true));
    for(const char *forbidden:{"waterOceanSurface(","waterWave(","waterShoreWave(","waterShoreWaveFront(",
        "fftSwell(","fftLocalArrival(","fftLocalWaves(","fftMediumFlow(","fftChopSurface(",
        "analyticRemainder","waveModel","mediumDepthField.w","context.depth.w","cleanDepth.w"}) {
        if(source.find(forbidden)!=std::string::npos)printf("specialized %s retained %s\n",view,forbidden);
        CHECK(source.find(forbidden)==std::string::npos);
    }
    CHECK(source.find("return float4(1e9,0,0,1);")!=std::string::npos);
    if(WaterCleanShore::Enabled()) {
        CHECK(source.find("t.collapsed=")!=std::string::npos);
        CHECK(source.find("tiles.angleGradient.x")!=std::string::npos);
        const auto &opt=WaterCleanOpt::Get();
        if(opt.stream) {
            CHECK(source.find("float2 vertex[3]")==std::string::npos);
            CHECK(source.find("float2 rotation[3]")==std::string::npos);
            CHECK(source.find("float angle[3]")==std::string::npos);
            CHECK(source.find("return float4(1,0,0,1);")!=std::string::npos);
            CHECK(source.find("v.rotation=fftTileRotation(tiles,i).xy;")!=std::string::npos);
            CHECK(source.find("fftShoreStreamSurface(")!=std::string::npos || opt.fused);
        } else CHECK(source.find("t.rotation[i]=float2(1,0);t.angle[i]=0;")!=std::string::npos);
        CHECK((source.find("[loop]for(int i=0;i<3;++i)")!=std::string::npos ||
            source.find("[loop] for(int i=0;i<(tiles.collapsed?1:3);++i)")!=std::string::npos)==opt.loop);
        CHECK((source.find("min16float3")!=std::string::npos)==opt.half);
        CHECK((source.find("if(band==2) {d.xy=0;x.xy=0;y.xy=0;}")!=std::string::npos)==opt.finelite);
        if(opt.fused)CHECK(source.find("fftShoreAddPair(physical,shading,v,")!=std::string::npos);
    }
    if(!WaterCleanProfile::Get().nomips)CHECK(source.find("shadingLod*=step(0.25,shadingLod);")!=std::string::npos);
    if(strcmp(view,"none")==0)checkCompiledWaterUniformLayout(source,false,"CombinerConstants",source.find("float4 VisualHullMeta")!=std::string::npos);
    const bool compiled=SDL3_Compile_HLSL_To_SPIRV(source,false,spirv,error);
    if(!compiled)printf("specialized clean material %s: %s\n",view,error.c_str());CHECK(compiled);
    if(compiled) {
        checkCleanSamplerBindings(spirv,false,true);
        if(validator&&*validator)CHECK(validate(validator,spirv,error));
        CHECK(SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,error));
        if(strcmp(view,"none")==0) {
            unsigned instructions=0;uint32_t bound=0;memcpy(&bound,spirv.data()+12,4);
            for(size_t i=5;i<spirv.size()/4;) {
                uint32_t op;memcpy(&op,spirv.data()+4*i,4);if(!(op>>16))break;
                ++instructions;i+=op>>16;
            }
            printf("clean main %s: %zu SPIR-V words, %u instructions, ID bound %u (not hardware registers)\n",
                WaterCleanOpt::Describe(WaterCleanOpt::Get()).c_str(),spirv.size()/4,instructions,bound);
        }
        if(WaterCleanShore::Enabled() && WaterCleanOpt::Get().half) {
            bool relaxed=false;
            for(size_t i=5;i<spirv.size()/4;) {
                const auto word=[&](size_t j) {uint32_t w;memcpy(&w,spirv.data()+4*j,4);return w;};
                const uint32_t op=word(i),count=op>>16;
                if((op&0xffff)==71 && count>=3 && word(i+2)==0)relaxed=true; // OpDecorate RelaxedPrecision
                if(!count)break;i+=count;
            }
            CHECK(relaxed);
        }
    }
    if(strcmp(view,"none")!=0)return;
    for(bool array:{false,true})for(bool lift:{false,true}) {
        source=WaterFftSampling::PixelSource(lift,WaterBowShoulder::Enabled(),array,WaterFftSpectrum::ForResolution(128),true,false,true);
        std::string standalone=WaterFftSampling::UniformSource("WaterTest",0);
        if(array)standalone+="Texture2DArray OceanMaps : register(t8);SamplerState OceanSampler : register(s8);\n";
        else for(unsigned i=8;i<14;++i)standalone+="Texture2D Texture"+std::to_string(i)+" : register(t"+std::to_string(i)+");SamplerState Sampler"+std::to_string(i)+" : register(s"+std::to_string(i)+");\n";
        standalone+=source+"\nfloat4 main(float2 p:TEXCOORD0):SV_Target {FftSurface v=fftSurface(p,WaterParameters.w,1);return float4(v.displacement+v.shadingDerivativeX+v.shadingDerivativeY+v.unresolvedSlopeVariance,1);}";
        CHECK(SDL3_Shader_Retarget(standalone,false));
        bool ok=SDL3_Compile_HLSL_To_SPIRV(standalone,false,spirv,error);
        if(!ok)printf("specialized maps array%d lift%d: %s\n",int(array),int(lift),error.c_str());CHECK(ok);
        if(ok){checkCleanSamplerBindings(spirv,false,array);if(validator&&*validator)CHECK(validate(validator,spirv,error));CHECK(SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,error));}
        VertexPipelineDescription vertex=shader_cases_detail::plain_vertex();vertex.FVF=0x252;vertex.StageCount=4;
        CHECK(VertexShader_Generate(vertex,VERTEX_SHADER_TARGET_D3D11,source));
        CHECK(WaterFftSampling::WrapVertex(source,lift,WaterBowShoulder::Enabled(),array,true,true));
        CHECK(source.find("context.depth.w")==std::string::npos);
        CHECK(source.find("fftSwell(")==std::string::npos && source.find("fftLocalArrival(")==std::string::npos);
        CHECK(source.find("originalHeight=0;")!=std::string::npos);
        CHECK(SDL3_Shader_Retarget(source,true));
        ok=SDL3_Compile_HLSL_To_SPIRV(source,true,spirv,error);
        if(!ok)printf("specialized vertex array%d lift%d: %s\n",int(array),int(lift),error.c_str());CHECK(ok);
        if(ok){checkCleanSamplerBindings(spirv,true,array);if(validator&&*validator)CHECK(validate(validator,spirv,error));CHECK(SDL3_Translate_SPIRV_To_MSL(spirv,true,msl,error));}
    }
}

TEST(water_clean_profile_and_shore_compile)
{
    if(!WaterCleanSpectrum::Enabled())return;
    const auto &flags=WaterCleanProfile::Get();const char *validator=getenv("ZH_SPIRV_VAL");
    SavedShaderOption debug("ZH_WATER_DEBUG");
    for(const char *view:{"none","clean-shore","clean-height","clean-bands","clean-jacobian","clean-roughness"}) {
        CHECK(setenv(debug.name,view,1)==0);
        checkCleanSpecialized(view);
        PixelPipelineDescription pipeline={};std::string source,error,msl,why;std::vector<unsigned char> spirv;
        CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pipeline,source,COMBINER_SHADER_TARGET_SDL3_GPU));
        if(WaterCleanShore::Enabled()) {
            CHECK(source.find("float shoreAngle=clamp(delta*fftShoreSettings.x*smoothstep(.02,.15,field.z)*(1-smoothstep(0,fftShoreSettings.y,field.w)),-fftShoreMaxTurn,fftShoreMaxTurn);")!=std::string::npos);
            CHECK(source.find("float2 g=fftSwellField(t.vertex[i]).yz;")!=std::string::npos);
            CHECK(source.find("t.angle[i]=fftHeadingFollow*delta;")!=std::string::npos);
            CHECK(source.find("t.angle[i]+=shoreAngle;")!=std::string::npos);
            CHECK(source.find("if(fftHeadingFollow==0 && fftShoreSettings.x==0)return t;")!=std::string::npos);
            CHECK(source.find("width/5")==std::string::npos && source.find("width/6")==std::string::npos);
            CHECK(source.find("float2(at.x*7,at.y)")!=std::string::npos);
            CHECK(source.find("if(!fftShoreFine) {samples.c=")!=std::string::npos);
            CHECK(source.find("if(fftShoreFine)fftShorePairedBand(physical,shading,p,tiles,2,lod.z,")!=std::string::npos);
            CHECK(source.find("physical=fftShoreSurface(p,depth,0,tiles);shading=physical;")==std::string::npos);
            CHECK(source.find("if(any(lod>0))shading=fftShoreSurface(p,depth,lod,tiles);")==std::string::npos);
            CHECK(source.find("FftSurface shadingBand=physicalBand;")!=std::string::npos);
            CHECK(source.find("if(lod>0) {")!=std::string::npos);
            CHECK(source.find("if(!fftShoreLong && lod.x>0)")!=std::string::npos);
            CHECK(source.find("if(!fftShoreFine && lod.z>0)")!=std::string::npos);
            CHECK(source.find("fftShoreFinish(physical);fftShoreFinish(shading);")!=std::string::npos);
            CHECK(source.find("FftCleanRotation.SampleLevel(FftCleanRotationSampler,")!=std::string::npos);
            CHECK(source.find("t.rotation[i]=cached.xy;t.angle[i]=cached.z;")!=std::string::npos);
            CHECK(source.find("all(cacheIndex>=0) && all(cacheIndex<int2(rotationWidth,rotationHeight))")!=std::string::npos);
            CHECK(source.find("fftRotate(p-tiles.vertex[i],inverseRotation)")!=std::string::npos);
            CHECK(source.find("fftShoreDebug(cleanContext.tiles)")!=std::string::npos || strcmp(view,"clean-shore")!=0);
            if(!flags.nomips)CHECK(source.find("fftShadingVariance(float3(0,0,lod.z))*fineGain.x*fineGain.x")!=std::string::npos);
            if(WaterTuning::Enabled()) {
                CHECK(source.find("#define fftHeadingFollow WaterTuningChop.z")!=std::string::npos);
                CHECK(source.find("#define fftShoreMaxTurn WaterTuningHeading.w")!=std::string::npos);
                CHECK(source.find("#define fftShoreFine (WaterTuningHeading.z>1.5)")!=std::string::npos);
            } else {
                const auto bands=WaterCleanShore::Get().bands;
                CHECK(source.find(std::string("static const bool fftShoreLong=")+(bands>=1?"true;":"false;"))!=std::string::npos);
                CHECK(source.find(std::string("static const bool fftShoreFine=")+(bands>=2?"true;":"false;"))!=std::string::npos);
            }
        }
        CHECK(source.find("FftCleanContext cleanContext=fftCleanContext(wavePosition);")!=std::string::npos);
        CHECK(source.find("float4 mediumDepthField=cleanContext.depth;")!=std::string::npos);
        CHECK(source.find("horizontalScale,cleanContext)")!=std::string::npos);
        CHECK(source.find("fftRawAndShadingSurface(reflected.samplePosition,shadingLod,incident,shadingIncident)")!=std::string::npos);
        if(!flags.nodepth) {
            CHECK(source.find("FftCleanDepth : register(t12")!=std::string::npos);
            CHECK(source.find("FftCleanRotation : register(t13")!=std::string::npos);
            CHECK(source.find("(cell+.5)/float2(width,height),0).r")!=std::string::npos);
            CHECK(source.find("(coefficients.xy+coefficients.z*f.yx)*scale*inside")!=std::string::npos);
            CHECK(source.find("if(width<2 || height<2)return fftCleanLegacyDepthField(p);")!=std::string::npos);
            CHECK(source.find("float4 fftCleanLegacyDepthField(float2 p)")!=std::string::npos);
        }
        if(strcmp(view,"none")==0)checkCompiledWaterUniformLayout(source,false,"CombinerConstants",source.find("float4 VisualHullMeta")!=std::string::npos);
        const bool compiled=SDL3_Compile_HLSL_To_SPIRV(source,false,spirv,error);
        if(!compiled)printf("clean profile pixel %s: %s\n",view,error.c_str());CHECK(compiled);
        if(compiled) {
            checkCleanSamplerBindings(spirv,false,true);
            unsigned samplers=0,buffers=0;SDL3_Shader_Slots(spirv,false,samplers,buffers);CHECK(samplers<=16);
            if(validator&&*validator)CHECK(validate(validator,spirv,error));
            const bool translated=SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,error);if(!translated)printf("clean pixel MSL: %s\n",error.c_str());CHECK(translated);CHECK(slots_kept(msl,samplers,why));
        }
        if(flags.nomips)CHECK(source.find("float3 shadingLod=0;")!=std::string::npos);
        if(flags.nodepth) {const auto p=source.find("float4 fftMediumDepthField(");const auto e=source.find("float3 fftMediumGain",p);CHECK(source.substr(p,e-p).find("SampleLevel")==std::string::npos);}
        if(flags.noshore || flags.nodepth)CHECK(source.find("FftShoreTiles")==std::string::npos);
        if(flags.nosss)CHECK(source.find("float crestColour=")==std::string::npos);
        if(flags.nofoam)CHECK(source.find("float cleanWidth=")==std::string::npos);
        // Both texture representations must lose long reads before the array rewrite.
        for(bool array:{false,true}) {
            source=WaterFftSampling::PixelSource(false,WaterBowShoulder::Enabled(),array,WaterFftSpectrum::ForResolution(128),true);
            if(flags.nolong) {
                CHECK(source.find("Texture8.SampleLevel(")==std::string::npos);CHECK(source.find("Texture9.SampleLevel(")==std::string::npos);
                CHECK(source.find("samples.a=fftMap0(")==std::string::npos);CHECK(source.find("samples.ad=fftMap1(")==std::string::npos);
            }
            if(!flags.nodepth) {
                CHECK(source.find(std::string("FftCleanDepth : register(t")+(array?"12)":"5)"))!=std::string::npos);
                CHECK(source.find(std::string("FftCleanRotation : register(t")+(array?"13)":"6)"))!=std::string::npos);
            }
            CHECK(source.find(std::string("FftHeadingTexture : register(t")+(array?"11)":"14)"))!=std::string::npos);
            std::string standalone=WaterFftSampling::UniformSource("WaterTest",0);
            if(array)standalone+="Texture2DArray OceanMaps : register(t8);SamplerState OceanSampler : register(s8);\n";
            else {
                for(unsigned i=8;i<14;++i)standalone+="Texture2D Texture"+std::to_string(i)+" : register(t"+std::to_string(i)+");SamplerState Sampler"+std::to_string(i)+" : register(s"+std::to_string(i)+");\n";
                WaterFftSampling::CleanReplace(source,"FftHeadingTexture : register(t11)","FftHeadingTexture : register(t14)");
                WaterFftSampling::CleanReplace(source,"FftHeadingSampler : register(s11)","FftHeadingSampler : register(s14)");
            }
            standalone+=source+"\nfloat4 main(float2 p:TEXCOORD0):SV_Target0 {FftSurface v=fftSurface(p,WaterParameters.w,1.0);return float4(v.displacement+v.shadingDerivativeX+v.shadingDerivativeY+v.unresolvedSlopeVariance,1);}";
            CHECK(SDL3_Shader_Retarget(standalone,false));
            error.clear();bool standaloneCompiled=SDL3_Compile_HLSL_To_SPIRV(standalone,false,spirv,error);
            if(!standaloneCompiled)printf("clean standalone array%d: %s\n",int(array),error.c_str());CHECK(standaloneCompiled);
            if(standaloneCompiled) {
                checkCleanSamplerBindings(spirv,false,array);
                unsigned samplers=0,buffers=0;SDL3_Shader_Slots(spirv,false,samplers,buffers);CHECK(samplers<=16);
                if(validator&&*validator)CHECK(validate(validator,spirv,error));
                const bool translated=SDL3_Translate_SPIRV_To_MSL(spirv,false,msl,error);if(!translated)printf("clean pixel MSL: %s\n",error.c_str());CHECK(translated);CHECK(slots_kept(msl,samplers,why));
            }
            // WrapVertex independently compiles the stage sharing tile rotations.
            VertexPipelineDescription vertex=shader_cases_detail::plain_vertex();vertex.FVF=0x252;vertex.StageCount=4;
            CHECK(VertexShader_Generate(vertex,VERTEX_SHADER_TARGET_D3D11,source));
            CHECK(WaterFftSampling::WrapVertex(source,false,false,array,true));CHECK(SDL3_Shader_Retarget(source,true));
            CHECK(source.find("FftCleanContext cleanContext=fftCleanContext(parameter);")!=std::string::npos);
            CHECK(source.find("if(cleanContext.depth.w>0.5)originalHeight=0;")!=std::string::npos);
            if(!flags.nodepth) {
                CHECK(source.find("FftCleanDepth : register(t5")!=std::string::npos);
                CHECK(source.find("FftCleanRotation : register(t6")!=std::string::npos);
            }
            if(array && strcmp(view,"none")==0)checkCompiledWaterUniformLayout(source,true,"WaterVertexParameters",false);
            error.clear();const bool vertexCompiled=SDL3_Compile_HLSL_To_SPIRV(source,true,spirv,error);
            if(!vertexCompiled)printf("clean profile vertex: %s\n",error.c_str());CHECK(vertexCompiled);
            if(vertexCompiled) {
                checkCleanSamplerBindings(spirv,true,array);
                unsigned samplers=0,buffers=0;SDL3_Shader_Slots(spirv,true,samplers,buffers);CHECK(samplers<=16);
                if(validator&&*validator)CHECK(validate(validator,spirv,error));
                CHECK(SDL3_Translate_SPIRV_To_MSL(spirv,true,msl,error));CHECK(slots_kept(msl,samplers,why));
            }
            if(flags.nolong)CHECK(source.find("FftDisplacement0.SampleLevel(")==std::string::npos);
            if(WaterCleanShore::Enabled())CHECK(source.find("if(fftShoreFine)c=fftShoreVertexBand(p,tiles,2);")!=std::string::npos);
            if(flags.flatvertex) {
                const std::string entry=WaterCleanShore::Enabled()?"float3 fftCleanPreparedDisplacement(float2 p,float4 depth,FftShoreTiles tiles) {":"float3 fftCleanDisplacement(float2 p,float4 depth) {";
                CHECK(source.find(entry+"\n    return 0;")!=std::string::npos);
            }
        }
    }
}

#endif

#if defined(__linux__)
TEST(water_clean_quality_live_variants_compile_and_restore)
{
    if(!WaterCleanSpectrum::Enabled())return;
    struct Restore {WaterCleanProfile::Flags flags=WaterCleanProfile::Get();
        ~Restore(){WaterCleanProfile::Applied()=flags;}} restore;
    SavedShaderOption debug("ZH_WATER_DEBUG");CHECK(unsetenv(debug.name)==0);
    const auto environment=WaterCleanProfile::Environment();
    WaterCleanProfile::Apply(true,true,true,true);
    const auto highVertex=WaterFftSampling::VertexSource(false,false,true,true,true);
    const auto highPixel=WaterFftSampling::PixelSource(false,false,true,WaterFftSpectrum::ForResolution(256),true,false,true);
    for(unsigned settings:{3u,2u,1u,0u,1u,2u,3u}) {
        const bool shore=(settings&1)!=0,filtering=(settings&2)!=0;
        WaterCleanProfile::Apply(shore,filtering,true,true);
        CHECK(WaterCleanProfile::Get().nomips==(environment.nomips || !filtering));
        CHECK(WaterCleanProfile::Get().noshore==(environment.noshore || !shore));
        // Exercises specialized pixel and both array/independent-map vertex stages,
        // SPIR-V validation when available, translation and actual sampler bindings.
        checkCleanSpecialized("none");
    }
    CHECK(WaterFftSampling::VertexSource(false,false,true,true,true)==highVertex);
    CHECK(WaterFftSampling::PixelSource(false,false,true,WaterFftSpectrum::ForResolution(256),true,false,true)==highPixel);
    for(bool modern:{false,true})for(bool clean:{false,true})if(!modern || !clean) {
        WaterCleanProfile::Apply(false,false,modern,clean);
        CHECK(WaterCleanProfile::Key(WaterCleanProfile::Get())==WaterCleanProfile::Key(environment));
    }
}

#endif // __linux__

TEST(sdl_clarity_uses_only_terrain_and_skips_deep_samples)
{
	PixelPipelineDescription pipeline = {}; std::string source;
	CHECK(EngineShader_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, source, COMBINER_SHADER_TARGET_SDL3_GPU));
	const size_t first=source.find("float waterTerrainClarity("), last=source.find("float terrainWaveAttenuation(", first);
	CHECK(first!=std::string::npos && last!=std::string::npos && last>first);
	if (first==std::string::npos || last==std::string::npos || last<=first) return;
	const std::string helper=source.substr(first,last-first);
	CHECK(helper.find("terrainDepth>=WaterOpticalClarityMaximumDepth) return 0.0")!=std::string::npos);
	CHECK(helper.find("directions[i]*80.0")!=std::string::npos);
	CHECK(helper.find("directions[i]*160.0")!=std::string::npos);
	CHECK(helper.find("if(nearHeight<baseLevel)")!=std::string::npos);
	CHECK(helper.find("vesselHullDamping(")==std::string::npos);
	CHECK(helper.find("scenePosition(")==std::string::npos);
	CHECK(source.find("waterTerrainClarity(world.xy,baseLevel,surfaceTerrainHeight,offshore*(1.0-ford.w))")!=std::string::npos);
	CHECK(source.find("offshore, OpticalParameters.x, OpticalParameters.y, terrainClarity)")!=std::string::npos);
}
