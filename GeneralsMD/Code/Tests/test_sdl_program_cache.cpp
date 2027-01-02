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

// The program cache (Renderer/SDL3/SdlProgramCache, A3c) on this machine's GPU, with descriptions
// built by the device's own resolve from state set through D3D9 calls:
//   - the device's defaults make a vertex and a pixel program the device accepts, with one uniform
//     buffer each and at least one texture slot for the modulated stage;
//   - every colour operation the generator implements (ffshader.h's list, as D3D9 values) makes a pixel
//     program, and the three light types a vertex program: each compiles to something the device takes;
//   - asking again is a cache hit, the same shader, nothing built;
//   - a description the generator refuses (a bump stage without a following sample) is a refusal with its reason, kept, and not tried
//     again;
//   - the slot lines: slot n is n and n, and a line moves one slot's texture and sampler.
//
// WHAT THIS DOES NOT PROVE: that the programs compute the right thing.  That is the reference's (A3b).

#include "Platform/ModernWaterBuild.h"
#include "PosixDevice9.h"
#include "SdlGpuFrame.h"
#include "SdlProgramCache.h"
#include "ffshader.h"
#include "ffvertex.h"
#include "engineshader.h"
#include "Platform/EngineShaderName.h"
#include "Platform/WaterPerformanceSettings.h"
#include "Platform/WaterMaterialProfile.h"
#include "Platform/WaterCleanSpectrum.h"
#include "Platform/WaterCleanProfile.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <string.h>

static int failures = 0;

#define CHECK(condition) \
	do { if (!(condition)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); } } while (0)

static PosixDevice9 *make_device(IDirect3D9 *&d3d)
{
	d3d = Direct3DCreate9(D3D_SDK_VERSION);
	D3DPRESENT_PARAMETERS parameters;
	memset(&parameters, 0, sizeof(parameters));
	parameters.BackBufferWidth = 64;
	parameters.BackBufferHeight = 64;
	parameters.BackBufferFormat = D3DFMT_X8R8G8B8;
	parameters.Windowed = 1;
	parameters.EnableAutoDepthStencil = 1;
	parameters.AutoDepthStencilFormat = D3DFMT_D24S8;
	IDirect3DDevice9 *device = NULL;
	if (d3d == NULL || Render_Failed(d3d->CreateDevice(0, D3DDEVTYPE_HAL, NULL, 0, &parameters, &device))) return NULL;
	return static_cast<PosixDevice9 *>(device);
}

static void check_slot_lines()
{
	std::vector<int> textures, samplers;
	Sdl_Read_Slot_Lines("float4 main() {}\n", 3, textures, samplers);
	CHECK(textures.size() == 3 && textures[2] == 2 && samplers[2] == 2);
	Sdl_Read_Slot_Lines("// SDL3 slot 6: texture t4, sampler state s1\n// SDL3 slot 4: texture t4, sampler state s0\n", 7, textures, samplers);
	CHECK(textures[6] == 4 && samplers[6] == 1 && textures[4] == 4 && samplers[4] == 0 && textures[5] == 5 && samplers[5] == 5);
}

static void check_terrain_relief_programs(SdlProgramCache &cache)
{
#if ZH_VULKAN_WATER
    PixelPipelineDescription plain={};plain.TerrainRelight=true;
    PixelPipelineDescription relief=plain;relief.TerrainRelief=true;
    const auto checkBinding=[](const SdlProgram &program) {
        CHECK(program.Shader!=nullptr);
        CHECK(program.SamplerSlots>10);
        CHECK(program.SlotTexture.size()>10 && program.SlotSampler.size()>10);
        if(program.SlotTexture.size()>10 && program.SlotSampler.size()>10) {
            // The relief image has its own t10/s10 GPU pair, but inherits the
            // terrain atlas's stage-0 filtering/addressing instead of stage 10.
            CHECK(program.SlotTexture[10]==10);
            CHECK(program.SlotSampler[10]==0);
        }
    };
    for(auto engine:{ENGINE_SHADER_TERRAIN,ENGINE_SHADER_TERRAIN_NOISE,
            ENGINE_SHADER_TERRAIN_NOISE_2,ENGINE_SHADER_ROAD_NOISE_2}) {
        const SdlProgram &base=cache.Engine_Pixel_Program(engine,plain);
        const SdlProgram &bump=cache.Engine_Pixel_Program(engine,relief);
        CHECK(base.Shader && bump.Shader!=base.Shader && bump.Key!=base.Key);
        checkBinding(bump);
        const unsigned built=cache.Programs_Built();
        CHECK(&cache.Engine_Pixel_Program(engine,plain)==&base);
        CHECK(&cache.Engine_Pixel_Program(engine,relief)==&bump);
        CHECK(cache.Programs_Built()==built);
    }
    CombinerDescription generated={};generated.StageCount=1;generated.PixelPipeline=plain;
    auto &stage=generated.Stages[0];stage.TextureBound=true;
    stage.ColourOperation=FF_TOP_MODULATE;stage.ColourArgument1=FF_TA_TEXTURE;stage.ColourArgument2=FF_TA_DIFFUSE;
    stage.AlphaOperation=FF_TOP_SELECTARG1;stage.AlphaArgument1=FF_TA_TEXTURE;
    const SdlProgram &base=cache.Pixel_Program(generated);
    generated.PixelPipeline=relief;const SdlProgram &bump=cache.Pixel_Program(generated);
    CHECK(base.Shader && bump.Shader!=base.Shader && bump.Key!=base.Key);
    checkBinding(bump);
    const unsigned built=cache.Programs_Built();
    CHECK(&cache.Pixel_Program(generated)==&bump);
    generated.PixelPipeline=plain;CHECK(&cache.Pixel_Program(generated)==&base);
    CHECK(cache.Programs_Built()==built);
    printf("sdl_program_cache_selfcheck: terrain relief native t10/atlas sampler binding, generated/shipped variants and cache reuse checked\n");
#endif
}

struct WaterShaderNameProbe : PosixDevice9 { using PosixDevice9::Engine_Name_Of; };

static void check_live_water_style_programs(PosixDevice9 *device,SdlProgramCache &cache)
{
    const RenderUInt32 tokens[]={0xffff0101u,0x0000ffffu};
    IDirect3DPixelShader9 *shader=NULL;
    CHECK(device->CreatePixelShader(tokens,&shader)==D3D_OK);
    if (!shader) return;
    CHECK(device->SetPixelShader(shader)==D3D_OK);
    PixelPipelineDescription pipeline={};
    const char *names[]={"river water ps.1.1","classic river water ps.1.1",
        "trapezoid water ps.1.1","classic trapezoid water ps.1.1"};
    const SdlProgram *programs[4]={};
    const unsigned built=cache.Programs_Built();
    for (unsigned pass=0;pass<32;++pass) for (unsigned style=0;style<4;++style) {
        PosixDevice_Name_Shader(shader,names[style]);
        IDirect3DPixelShader9 *bound=NULL;
        CHECK(device->GetPixelShader(&bound)==D3D_OK && bound==shader);
        const auto engine=EngineShader_From_File(WaterShaderNameProbe::Engine_Name_Of(bound).c_str());
        if (bound) bound->Release();
        const SdlProgram &program=cache.Engine_Pixel_Program(engine,pipeline);
        CHECK(program.Shader!=NULL);
        if (!pass) programs[style]=&program;
        CHECK(&program==programs[style]);
#if ZH_VULKAN_WATER
        if (style&1) CHECK(program.SamplerSlots==6 && program.UniformBuffers==1);
        else CHECK(program.SamplerSlots>6);
#else
        CHECK(program.SamplerSlots==6 && program.UniformBuffers==1);
#endif
    }
    CHECK(cache.Programs_Built()==built+4);
    CHECK(programs[0]->Shader!=programs[1]->Shader && programs[2]->Shader!=programs[3]->Shader);
    device->SetPixelShader(NULL);shader->Release();
    printf("sdl_program_cache_selfcheck: 128 water style changes on the same bound shader, four distinct cached GPU programs, no recompiles on return\n");
}

static void check_clean_water_quality_programs(PosixDevice9 *device,SdlProgramCache &cache)
{
#if ZH_VULKAN_WATER
    if(!WaterCleanSpectrum::Enabled())return;
    struct Restore {WaterCleanProfile::Flags flags=WaterCleanProfile::Get();
        ~Restore(){WaterCleanProfile::Applied()=flags;}} restore;
    device->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX2);
    device->SetRenderState(D3DRS_LIGHTING,0);device->SetRenderState(D3DRS_FOGENABLE,0);
    VertexPipelineDescription vertex={};CHECK(device->Build_Vertex_Description(vertex));
    PixelPipelineDescription pixel={};
    const SdlProgram *vertices[4][2]={},*pixels[4]={};unsigned keys[4]={};
    const auto *classic=&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_CLASSIC_TRAPEZOID,pixel);
    for(int quality:{3,2,1,0}) {
        WaterCleanProfile::Apply((quality&1)!=0,(quality&2)!=0,true,true);keys[quality]=WaterCleanProfile::Key(WaterCleanProfile::Get());
        CHECK(WaterCleanProfile::Get().noshore==(WaterCleanProfile::Environment().noshore || !(quality&1)));
        CHECK(WaterCleanProfile::Get().nomips==(WaterCleanProfile::Environment().nomips || !(quality&2)));
        pixels[quality]=&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pixel,false,true);
        CHECK(pixels[quality]->Shader);
        for(int array:{0,1}) {
            vertices[quality][array]=&cache.Water_Vertex_Program(vertex,array!=0,true);
            CHECK(vertices[quality][array]->Shader);
        }
        CHECK(&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_CLASSIC_TRAPEZOID,pixel)==classic);
    }
    const auto built=cache.Programs_Built();
    for(unsigned repeat=0;repeat<4;++repeat)for(int quality:{0,2,1,3}) {
        WaterCleanProfile::Apply((quality&1)!=0,(quality&2)!=0,true,true);
        CHECK(&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,pixel,false,true)==pixels[quality]);
        PixelPipelineDescription equivalentPixel=pixel;equivalentPixel.AlphaFunction=D3DCMP_ALWAYS;
        CHECK(&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,equivalentPixel,false,true)==pixels[quality]);
        for(int array:{0,1}) {
            CHECK(&cache.Water_Vertex_Program(vertex,array!=0,true)==vertices[quality][array]);
            VertexPipelineDescription equivalentVertex=vertex;equivalentVertex.FogVertexMode=D3DFOG_LINEAR;
            CHECK(&cache.Water_Vertex_Program(equivalentVertex,array!=0,true)==vertices[quality][array]);
            for(int other=0;other<4;++other)
                CHECK((vertices[quality][array]==vertices[other][array])==(keys[quality]==keys[other]));
        }
        for(int other=0;other<4;++other)CHECK((pixels[quality]==pixels[other])==(keys[quality]==keys[other]));
    }
    CHECK(cache.Programs_Built()==built);
#endif
}

static void check_water_vertex_storage_variants(PosixDevice9 *device,SdlProgramCache &cache)
{
    device->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX2);
    device->SetRenderState(D3DRS_LIGHTING,0);
    device->SetRenderState(D3DRS_FOGENABLE,0);
    VertexPipelineDescription description={};
    const bool described=device->Build_Vertex_Description(description);CHECK(described);if(!described)return;
    const unsigned before=cache.Programs_Built();
    const auto *legacy=&cache.Water_Vertex_Program(description,false);
    const auto *array=&cache.Water_Vertex_Program(description,true);
    CHECK(legacy->Shader!=NULL && array->Shader!=NULL);
    CHECK(legacy!=array && legacy->Shader!=array->Shader && legacy->Key!=array->Key);
    // The slot count is highest reflected binding + 1. Clean depth is t5;
    // rotation is reserved at t6 even when shore/vertex work is disabled.
    // The compiler retains both declarations in the reflected slot layout.
    if(WaterCleanSpectrum::Enabled() && !WaterCleanProfile::Get().nodepth) {
        const unsigned expected=7u;
        CHECK(legacy->SamplerSlots==expected);
        CHECK(legacy->SlotTexture.size()==expected && legacy->SlotSampler.size()==expected);
        if(legacy->SlotTexture.size()==expected && legacy->SlotSampler.size()==expected) {
            CHECK(legacy->SlotTexture[5]==5 && legacy->SlotSampler[5]==5);
            CHECK(legacy->SlotTexture[6]==6 && legacy->SlotSampler[6]==6);
        }
    } else CHECK(legacy->SamplerSlots >= 3 && legacy->SamplerSlots <= 5);
	CHECK(array->SamplerSlots==legacy->SamplerSlots);
    CHECK(legacy->UniformBuffers==2 && array->UniformBuffers==2);
    CHECK(cache.Programs_Built()==before+2);
    CHECK(&cache.Water_Vertex_Program(description)==legacy);
    const unsigned built=cache.Programs_Built();
    for(unsigned repeat=0;repeat<32;++repeat) {
        CHECK(&cache.Water_Vertex_Program(description,false)==legacy);
        CHECK(&cache.Water_Vertex_Program(description,true)==array);
    }
    // FogVertexMode is omitted from the canonical key when fog is disabled.
    // Different bytes must still find the correct storage variant in the string map.
    VertexPipelineDescription equivalent=description;
    equivalent.FogVertexMode=description.FogVertexMode==D3DFOG_LINEAR?D3DFOG_NONE:D3DFOG_LINEAR;
    CHECK(memcmp(&description,&equivalent,sizeof(description))!=0);
    CHECK(VertexShader_Key(description)==VertexShader_Key(equivalent));
    CHECK(&cache.Water_Vertex_Program(equivalent,false)==legacy);
    CHECK(&cache.Water_Vertex_Program(equivalent,true)==array);
    CHECK(&cache.Water_Vertex_Program(description,false)==legacy);
    CHECK(&cache.Water_Vertex_Program(description,true)==array);
    CHECK(cache.Programs_Built()==built);
    printf("sdl_program_cache_selfcheck: FFT independent/array vertex variants distinct; default legacy, alternating byte hits and canonical string-map revisits reuse matching shaders\n");
}

static void check_shore_program_canonical_cache(SdlProgramCache &cache)
{
	CombinerDescription description = {};
	description.StageCount = 1;
	description.Stages[0].ColourOperation = D3DTOP_MODULATE;
	description.Stages[0].ColourArgument1 = D3DTA_TEXTURE;
	description.Stages[0].ColourArgument2 = D3DTA_DIFFUSE;
	description.Stages[0].AlphaOperation = D3DTOP_SELECTARG1;
	description.Stages[0].AlphaArgument1 = D3DTA_TEXTURE;
	description.Stages[0].TextureBound = true;
	description.PixelPipeline.AlphaFunction = D3DCMP_ALWAYS;
	const std::string key = CombinerShader_Key(description);
	const unsigned builtBefore = cache.Programs_Built();
	const SdlProgram &program = cache.Shore_Pixel_Program(description);
	SDL_GPUShader *const shader = program.Shader;
	CHECK(shader != NULL && cache.Programs_Built() == builtBefore + 1);
	const double compiling = cache.Milliseconds_Compiling();
	const unsigned uses = program.Uses;
	// These bytes differ but are outside StageCount: neither the shader nor its
	// canonical key reads them. A byte-cache miss must reuse the existing shader.
	for (unsigned i = 1; i <= 8; ++i) {
		CombinerDescription varied = description;
		varied.Stages[MAXIMUM_COMBINER_STAGES - 1].ColourArgument0 = i;
		CHECK(CombinerShader_Key(varied) == key);
		const SdlProgram &again = cache.Shore_Pixel_Program(varied);
		CHECK(&again == &program && again.Shader == shader);
		CHECK(cache.Programs_Built() == builtBefore + 1);
		CHECK(cache.Milliseconds_Compiling() == compiling);
	}
	// The normal device resolver copies AlphaFunction even with alpha testing
	// disabled. That real render-state change must not compile another program.
	CombinerDescription alphaFunction = description;
	alphaFunction.PixelPipeline.AlphaFunction = D3DCMP_GREATER;
	CHECK(CombinerShader_Key(alphaFunction) == key);
	const SdlProgram &alphaProgram = cache.Shore_Pixel_Program(alphaFunction);
	CHECK(&alphaProgram == &program && alphaProgram.Shader == shader);
	CHECK(cache.Programs_Built() == builtBefore + 1);
	CHECK(cache.Milliseconds_Compiling() == compiling);
	CHECK(cache.Shore_Pixel_Program(description).Shader == shader);
	CHECK(program.Uses == uses + 10);

	// Refusals share the canonical fallback too; do not repeatedly regenerate
	// or recount a rejected program merely because unused state differs.
	description.ShadowReceiving = true;
	const unsigned refusedBefore = cache.Programs_Refused();
	const SdlProgram &refused = cache.Shore_Pixel_Program(description);
	CHECK(refused.Shader == NULL && cache.Programs_Refused() == refusedBefore + 1);
	const unsigned refusedUses = refused.Uses;
	description.Stages[MAXIMUM_COMBINER_STAGES - 1].ColourArgument0 = 99;
	const SdlProgram &refusedAgain = cache.Shore_Pixel_Program(description);
	CHECK(&refusedAgain == &refused && refusedAgain.Shader == NULL);
	CHECK(cache.Programs_Refused() == refusedBefore + 1 && refusedAgain.Uses == refusedUses + 1);
}

int main()
{
	check_slot_lines();
	if (!SDL_Init(SDL_INIT_VIDEO)) {
		printf("sdl_program_cache_selfcheck: SKIP - SDL_Init: %s\n", SDL_GetError());
		return 77;
	}
	std::string error;
	SdlGpuFrame *frame = SdlGpuFrame::Create(NULL, 16, 16, error);
	if (frame == NULL) {
		printf("sdl_program_cache_selfcheck: SKIP - no GPU device here: %s\n", error.c_str());
		return 77;
	}
	IDirect3D9 *d3d = NULL;
	PosixDevice9 *device = make_device(d3d);
	CHECK(device != NULL);
	if (device == NULL) return 1;
	device->SetFVF(D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX1);
	// A texture at stage 0: with none bound, a stage whose COLORARG1 is the texture ends the cascade and
	// every operation below would resolve to the one diffuse program.
	IDirect3DTexture9 *texture = NULL;
	CHECK(device->CreateTexture(4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, NULL) == D3D_OK);
	device->SetTexture(0, texture);

	SdlProgramCache *cache_owner = new SdlProgramCache(frame->Device());
	SdlProgramCache &cache = *cache_owner;
	CombinerDescription combiner;
	VertexPipelineDescription vertex;

	device->Build_Combiner_Description(combiner);
	CHECK(device->Build_Vertex_Description(vertex));
	const SdlProgram &pixel = cache.Pixel_Program(combiner);
	const SdlProgram &vertex_program = cache.Vertex_Program(vertex);
	CHECK(pixel.Shader != NULL && vertex_program.Shader != NULL);
	CHECK(pixel.SamplerSlots >= 1 && pixel.UniformBuffers == 1 && vertex_program.UniformBuffers == 1);
	CHECK(pixel.SlotTexture.size() == pixel.SamplerSlots && pixel.SlotTexture[0] == 0 && pixel.SlotSampler[0] == 0);
	const unsigned int built = cache.Programs_Built();
	CHECK(built == 2);

	// A hit: the same shader, nothing built.
	const SdlProgram &again = cache.Pixel_Program(combiner);
	CHECK(again.Shader == pixel.Shader && cache.Programs_Built() == built && again.Uses == 2);

	// Every colour operation the generator implements, stage 0 over the texture and the diffuse colour.
	static const RenderUInt32 OPERATIONS[] = {
		D3DTOP_SELECTARG1, D3DTOP_SELECTARG2, D3DTOP_MODULATE, D3DTOP_MODULATE2X, D3DTOP_MODULATE4X,
		D3DTOP_ADD, D3DTOP_ADDSIGNED, D3DTOP_ADDSIGNED2X, D3DTOP_SUBTRACT, D3DTOP_ADDSMOOTH,
		D3DTOP_BLENDDIFFUSEALPHA, D3DTOP_BLENDTEXTUREALPHA, D3DTOP_BLENDFACTORALPHA, D3DTOP_BLENDCURRENTALPHA,
		D3DTOP_BLENDTEXTUREALPHAPM, D3DTOP_MODULATEALPHA_ADDCOLOR, D3DTOP_MODULATECOLOR_ADDALPHA,
		D3DTOP_MODULATEINVALPHA_ADDCOLOR, D3DTOP_MODULATEINVCOLOR_ADDALPHA, D3DTOP_DOTPRODUCT3,
		D3DTOP_MULTIPLYADD, D3DTOP_LERP, D3DTOP_PREMODULATE };
	const unsigned int count = sizeof(OPERATIONS) / sizeof(OPERATIONS[0]);
	unsigned int compiled = 0;
	for (unsigned int i = 0; i < count; ++i) {
		device->SetTextureStageState(0, D3DTSS_COLOROP, OPERATIONS[i]);
		device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
		device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
		device->SetTextureStageState(0, D3DTSS_COLORARG0, D3DTA_TFACTOR);
		device->Build_Combiner_Description(combiner);
		const SdlProgram &program = cache.Pixel_Program(combiner);
		if (program.Shader != NULL) {
			++compiled;
		}
		else {
			printf("  operation %u refused: %s\n", (unsigned)OPERATIONS[i], program.Refusal.c_str());
		}
	}
	CHECK(compiled == count);
	CHECK(cache.Programs_Built() >= built + count - 1);	// one program per operation (MODULATE was built above)

	// The three light types.
	D3DLIGHT9 light;
	memset(&light, 0, sizeof(light));
	static const D3DLIGHTTYPE TYPES[] = { D3DLIGHT_DIRECTIONAL, D3DLIGHT_POINT, D3DLIGHT_SPOT };
	for (int i = 0; i < 3; ++i) {
		light.Type = TYPES[i];
		device->SetLight(0, &light);
		device->LightEnable(0, 1);
		CHECK(device->Build_Vertex_Description(vertex));
		const SdlProgram &program = cache.Vertex_Program(vertex);
		CHECK(program.Shader != NULL);
	}

	// The projected and ordinary UV signatures must never share a shader. The
	// animated matrix is draw data and must never create another shader.
	device->SetTexture(1, texture);
	device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	device->SetTextureStageState(1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
	device->SetTextureStageState(1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_BUMPENVMAP);
	device->Build_Combiner_Description(combiner);
	CHECK(device->Build_Vertex_Description(vertex));
	const auto &ordinary = cache.Pixel_Program(combiner);
	const auto &ordinaryVertex = cache.Vertex_Program(vertex);
	CHECK(ordinary.Shader && ordinaryVertex.Shader);
	CHECK(ordinary.SamplerSlots >= 2 && ordinary.SlotTexture[0] == 0 && ordinary.SlotTexture[1] == 1);
	device->SetTextureStageState(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3 | D3DTTFF_PROJECTED);
	device->Build_Combiner_Description(combiner);
	CHECK(device->Build_Vertex_Description(vertex));
	const auto &projected = cache.Pixel_Program(combiner);
	const auto &projectedVertex = cache.Vertex_Program(vertex);
	CHECK(projected.Shader && &projected != &ordinary && projectedVertex.Shader && &projectedVertex != &ordinaryVertex);
	device->SetTextureStageState(0, D3DTSS_BUMPENVMAT00, 0x3f800000);
	device->Build_Combiner_Description(combiner);
	CHECK(&cache.Pixel_Program(combiner) == &projected);
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_BUMPENVMAPLUMINANCE);
	device->Build_Combiner_Description(combiner);
	const auto &lit = cache.Pixel_Program(combiner);
	CHECK(lit.Shader && &lit != &projected);
	combiner.ShadowReceiving = true;
	CHECK(cache.Pixel_Program(combiner).Shader);
	device->SetTextureStageState(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	device->SetTextureStageState(1, D3DTSS_TEXCOORDINDEX, 1);
	device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
	device->SetTexture(1, NULL);

	// A dangling bump operation is still a refusal, kept when asked twice.
	device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_BUMPENVMAP);
	device->Build_Combiner_Description(combiner);
	const unsigned int refused_before = cache.Programs_Refused();
	const SdlProgram &refused = cache.Pixel_Program(combiner);
	CHECK(refused.Shader == NULL && refused.Refusal.find("EnvBump") != std::string::npos);
	CHECK(refused.Refusal.find("stage 0") != std::string::npos);
	const SdlProgram &refused_again = cache.Pixel_Program(combiner);
	CHECK(refused_again.Shader == NULL && cache.Programs_Refused() == refused_before + 1);

	check_live_water_style_programs(device,cache);
    const auto savedWater=WaterPerformanceSettings::Applied();
    const SdlProgram *tiers[18]={};unsigned tier=0;PixelPipelineDescription waterPipeline={};
    for(unsigned resolution:{64u,128u,256u}) for(unsigned refraction=0;refraction<3;++refraction) for(bool reflections:{false,true}) {
        auto &settings=WaterPerformanceSettings::Applied();settings.activeFftResolution=resolution;
        settings.refraction=WaterPerformanceSettings::Refraction(refraction);settings.sceneReflections=reflections;
        tiers[tier]=&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,waterPipeline);
        CHECK(tiers[tier]->Shader!=NULL);
        for(unsigned prior=0;prior<tier;++prior) CHECK(tiers[prior]!=tiers[tier]);
        CHECK(&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,waterPipeline)==tiers[tier]);++tier;
    }
    const auto builtTiers=cache.Programs_Built();tier=0;
    // A flood can draw before any FFT allocation. Revisit the warmed programs
    // through the render settings alone, without publishing an ocean first.
    WaterPerformanceSettings::Applied()=WaterPerformanceSettings::Configuration{};
    for(int detail=0;detail<3;++detail) for(int refraction=0;refraction<3;++refraction) for(bool reflections:{false,true}) {
        WaterPerformanceSettings::Apply(reflections,detail,refraction);
        CHECK(&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,waterPipeline)==tiers[tier++]);
    }
    CHECK(cache.Programs_Built()==builtTiers);WaterPerformanceSettings::Applied()=savedWater;
    printf("sdl_program_cache_selfcheck: all 18 water detail byte-cache variants distinct; revisits reuse shaders\n");
#if ZH_VULKAN_WATER
    const auto savedProfile=WaterMaterialProfile::Applied();
    const SdlProgram *profiles[WaterMaterialProfile::Count]={};
    const auto *terrain=&cache.Engine_Pixel_Program(ENGINE_SHADER_TERRAIN,waterPipeline);
    for(unsigned i=0;i<WaterMaterialProfile::Count;++i) {
        WaterMaterialProfile::Applied()=WaterMaterialProfile::Mode(i);
        profiles[i]=&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,waterPipeline);
        CHECK(profiles[i]->Shader!=NULL);
        for(unsigned j=0;j<i;++j) CHECK(profiles[j]!=profiles[i]);
        CHECK(&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,waterPipeline)==profiles[i]);
        // A disabled alpha test ignores AlphaFunction in the canonical string key.
        // Change those bytes to force the string-map path after the byte-cache miss.
        PixelPipelineDescription equivalent=waterPipeline;equivalent.AlphaFunction=D3DCMP_ALWAYS;
        CHECK(&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,equivalent)==profiles[i]);
        CHECK(&cache.Engine_Pixel_Program(ENGINE_SHADER_TERRAIN,waterPipeline)==terrain);
    }
    const auto builtProfiles=cache.Programs_Built();
    for(unsigned i=0;i<WaterMaterialProfile::Count;++i) {
        WaterMaterialProfile::Applied()=WaterMaterialProfile::Mode(i);
        CHECK(&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,waterPipeline)==profiles[i]);
    }
    CHECK(cache.Programs_Built()==builtProfiles);WaterMaterialProfile::Applied()=savedProfile;
    printf("sdl_program_cache_selfcheck: seven developer material profiles distinct in byte/string caches, canonical revisits reuse, terrain identity unchanged\n");
#endif

    // Vertex variants choose array storage; pixel variants choose open-sea specialization.
    VertexPipelineDescription waterVertex={};waterVertex.FVF=0x252;waterVertex.StageCount=4;
    for(unsigned i=0;i<4;++i)waterVertex.Stages[i].TextureCoordinateIndex=i<2?i:0;
    const SdlProgram *waterVS[2][2]={},*waterPS[2][2]={};
    for(unsigned clean=0;clean<2;++clean)for(unsigned array=0;array<2;++array) {
        waterVS[clean][array]=&cache.Water_Vertex_Program(waterVertex,array,clean);
        waterPS[clean][array]=&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,waterPipeline,array,clean);
        CHECK(waterVS[clean][array]->Shader && waterPS[clean][array]->Shader);
        if(clean) {
            CHECK(waterVS[clean][array]!=waterVS[0][array]);
            CHECK(waterPS[clean][array]!=waterPS[0][array]);
        }
    }
    const unsigned builtProviders=cache.Programs_Built();
    for(unsigned clean=0;clean<2;++clean)for(unsigned array=0;array<2;++array) {
        CHECK(&cache.Water_Vertex_Program(waterVertex,array,clean)==waterVS[clean][array]);
        CHECK(&cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID,waterPipeline,array,clean)==waterPS[clean][array]);
    }
    CHECK(cache.Programs_Built()==builtProviders);
    printf("sdl_program_cache_selfcheck: array/open-sea and clean-main water vertex and pixel providers remain distinct and are reused\n");

	check_shore_program_canonical_cache(cache);


    {
        PixelPipelineDescription pipeline = {};
        const auto &full = cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline);
        const auto &settings = WaterPerformanceSettings::Applied();
        unsigned profile = 0;
#if ZH_VULKAN_WATER
        profile = unsigned(WaterMaterialProfile::Applied());
#endif
        const std::string expected = std::string("engine:") + EngineShader_Name(ENGINE_SHADER_WATER_TRAPEZOID)
            + CombinerShader_Pipeline_Key(pipeline) + ":water:" + std::to_string(settings.activeFftResolution)
            + ":" + std::to_string(unsigned(settings.refraction)) + ":" + (settings.sceneReflections ? "1" : "0")
            + ":profile:" + std::to_string(profile)
            + ":clean-profile:" + std::to_string(WaterCleanSpectrum::Enabled()?WaterCleanProfile::Key(WaterCleanProfile::Get()):0);
        CHECK(full.Key == expected);
        CHECK(&full == &cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, false));
        const auto &open = cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, true);
        CHECK(open.Shader && open.Shader != full.Shader && open.Key == expected + ":open-sea");
        const auto built = cache.Programs_Built();
        for (unsigned i = 0; i < 8; ++i) {
            CHECK(&open == &cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline, true));
            CHECK(&full == &cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, pipeline));
        }
        PixelPipelineDescription equivalent = pipeline;
        equivalent.AlphaFunction = D3DCMP_ALWAYS;
        CHECK(&open == &cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, equivalent, true));
        CHECK(&full == &cache.Engine_Pixel_Program(ENGINE_SHADER_WATER_TRAPEZOID, equivalent));
        CHECK(cache.Programs_Built() == built);
    }

    check_terrain_relief_programs(cache);
	check_water_vertex_storage_variants(device,cache);
    check_clean_water_quality_programs(device,cache);

	printf("sdl_program_cache_selfcheck: %s, %u programs built in %.0f ms, %u refused\n",
		SDL_GetGPUDeviceDriver(frame->Device()), cache.Programs_Built(), cache.Milliseconds_Compiling(),
		cache.Programs_Refused());
	device->SetTexture(0, NULL);
	texture->Release();
	device->Release();
	d3d->Release();
	delete cache_owner;		// its shaders go before the GPU device that made them
	delete frame;
	SDL_Quit();
	if (failures != 0) {
		printf("sdl_program_cache_selfcheck: %d FAILED\n", failures);
		return 1;
	}
	return 0;
}
