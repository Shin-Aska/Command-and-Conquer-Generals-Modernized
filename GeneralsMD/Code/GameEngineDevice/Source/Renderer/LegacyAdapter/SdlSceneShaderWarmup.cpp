// SPDX-License-Identifier: GPL-3.0-or-later
// These scene effects are owned by w3ddevice, above the material and pipeline adapter.
#include "Platform/RenderWarmup.h"
#include "Platform/Skinning.h"
#include "Platform/HazardCloudCore.h"
#include "SdlHazardCloudSharedShader.h"
#include "sdl3shadercache.h"
#include "SdlPostShader.h"
#include "SdlReachOverlayShader.h"
#include "SdlReachOverlay.h"
#include "SdlGpuParticles.h"
#include "W3DDevice/GameClient/ParticleGpuShader.h"

void Collect_Render_Effect_Shaders()
{
    using ShaderCache::Register;
    using ShaderCache::Target;
    using ParticleGpuShader::Program;
    Register(Target::Compute, Skinning::Shader());
    Register(Target::Compute, ParticleGpuShader::Sdl(Program::Evaluate));
    Register(Target::Vertex, ParticleGpuShader::Sdl(Program::DrawVertex));
    Register(Target::Fragment, ParticleGpuShader::Sdl(Program::DrawPixel));
    Register(Target::Vertex, ParticleGpuShader::Sdl(Program::BlitVertex));
    Register(Target::Fragment, ParticleGpuShader::Sdl(Program::BlitPixel));
    Register(Target::Vertex, SdlReachShader::Vertex());
    Register(Target::Fragment, SdlReachShader::Pixel());
    std::string source;
    if (Sdl_Post_Vertex_Source(source)) Register(Target::Vertex, source);
    for (int i = 0; i < POST_SHADER_COUNT; ++i)
        if (Sdl_Post_Pixel_Source(PostShaderProgram(i), source)) Register(Target::Fragment, source);

    using HazardCloud::Pass;
    using HazardCloudShared::ShaderPass;
    Register(Target::Vertex, HazardCloud::vertexShader());
    Register(Target::Vertex, HazardCloud::emberVertexShader(true));
    Register(Target::Fragment, HazardCloud::emberPixelShader(true));
    for (auto pass : {Pass::Volume, Pass::Composite, Pass::Density, Pass::Lighting, Pass::Heat})
        Register(Target::Fragment, HazardCloud::pixelShader(pass, true));
    for (int i = 0; i < int(ShaderPass::Count); ++i)
        Register(Target::Fragment, HazardCloudShared::sharedPixelShader(ShaderPass(i)));
}

unsigned Prewarm_Map_Effects(IDirect3DDevice9 *device, bool particles, bool hdr)
{
    SdlGpuParticlesContext context;
    if (!PosixGpuParticles_Context(device, context)) return 1;
    unsigned failed = 0;
    if (particles && !SdlGpuParticles::Prewarm(context)) ++failed;
    const unsigned format = hdr ? unsigned(SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT) : SdlGpuFrame::Target_Format();
    if (context.Frame->Supports_Scene_Depth() && !SdlReachOverlay::Prewarm(*context.Frame, format)) ++failed;
    return failed;
}
