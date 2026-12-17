// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Platform/WaterFftSampling.h"

namespace WaterRiverFft {
// The mesh already scrolls V and spans half a U repeat between banks.
// All river shaders use the same coordinates, including the extra drift
// only when the renderer actually bound the faster FFT surface.
inline const char *FlowSource() {
    return R"HLSL(
static const float riverExtraDrift=0.0075;
float2 riverCurrent(float2 uv,float fft) {
    return float2(2.0*uv.x,uv.y-fft*riverExtraDrift*WaterParameters.x);
}
)HLSL";
}

// River V already scrolls along the ordered bank pairs. Express both FFT
// bands in that frame so the same crests pass from pool to ford and turn
// with the channel. Sampling shorter wavelengths scales heights equally.
inline const char *CommonSource() {
    return R"HLSL(
static const float2 riverScale=float2(4.0,2.25);
float2 riverPosition(float2 uv) {
    float2 travel=FftParameters.zw;
    float2 flow=riverCurrent(uv,1.0);
    return (flow.y*travel+flow.x*float2(-travel.y,travel.x))*256.0;
}
float2 riverWeights(float damping) {
    // Short ripples reach farther up the shallows. Both vanish at the bank.
    float medium=sqrt(saturate(damping));
    return float2(medium,sqrt(medium))*modernWaterWindGain(MaterialSurface.w);
}
float2 riverHeights(float2 p) {
    float medium=OceanMaps.SampleLevel(OceanSampler,float3(p*riverScale.x/(103.0*fftWorldScale),2),0).y;
    float fine=OceanMaps.SampleLevel(OceanSampler,float3(p*riverScale.y/(13.0*fftWorldScale),4),0).y;
    return float2(medium,fine)*fftWorldScale/riverScale;
}
)HLSL";
}

inline bool WrapVertex(std::string &source) {
    const std::string entry="Output main(Input input)";
    const auto at=source.find(entry);
    if (at==std::string::npos || source.find("float2 TexCoord1")==std::string::npos ||
        source.find("float4 Diffuse")==std::string::npos) return false;
    source.replace(at,entry.size(),"Output waterFixedVertex(Input input)");
    source+=WaterFftSampling::UniformSource("WaterVertexParameters",1);
    source+=WaterFftSampling::CommonSource();
    source+=R"HLSL(
Texture2DArray OceanMaps : register(t0);
SamplerState OceanSampler : register(s0);
)HLSL";
    source+=FlowSource();
    source+=CommonSource();
    source+=R"HLSL(
Output main(Input input)
{
    float2 heights=riverHeights(riverPosition(input.TexCoord0));
    float height=dot(heights,riverWeights(input.TexCoord1.x));
    // Preserve the existing fixed mesh's signed aircraft disturbance.
    float rotor=OpticalParameters.w==-1.0 ? (input.Diffuse.b*255.0-128.0)/63.0 : 0.0;
    input.Position.z=input.TexCoord1.y+tanh(height)+rotor;
    return waterFixedVertex(input);
}
)HLSL";
    return true;
}

inline std::string PixelSource() {
    return std::string(CommonSource())+R"HLSL(
// Decode the height derivatives and horizontal compression in layers 3/5.
// Convert them back through the local bank coordinates, including the
// derivative of the near-bank fade, without depending on camera direction.
float4 riverSurface(float2 uv,float damping,float2 dx,float2 dy) {
    float2 p=riverPosition(uv);
    float2 px=fftParameterGradient(p.x,dx,dy),py=fftParameterGradient(p.y,dx,dy);
    float footprint=max(length(ddx(p)),length(ddy(p)));
    float2 weights=riverWeights(damping);
    float2 heights=riverHeights(p);
    float height=tanh(dot(heights,weights));
    float4 medium=fftMap3(p*riverScale.x/(103.0*fftWorldScale),fftShadingLod(footprint*riverScale.x).y);
    float4 fine=fftMap5(p*riverScale.y/(13.0*fftWorldScale),fftShadingLod(footprint*riverScale.y).z);
    float4 field=medium*weights.x+fine*weights.y;
    float2 slope=field.x*px+field.y*py+heights.x*fftParameterGradient(weights.x,dx,dy)
        +heights.y*fftParameterGradient(weights.y,dx,dy);
    return float4(height,slope*(1.0-height*height),field.z+field.w);
}
)HLSL";
}
} // namespace WaterRiverFft
