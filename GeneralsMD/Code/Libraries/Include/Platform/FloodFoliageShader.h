#pragma once

// Shared by the instanced plants and the expanded ground-cover meshes.
// Match WaterFlood::Field::foliage. Interpolate the two height bytes before
// decoding them, so a bank above the water never bends with the valley.
static constexpr char FloodFoliageShader[] = R"(
float3 floodBend(float3 root,float4 rowX,float4 rowY) {
    if(rowX.w==0.) return 0;
    float3 world=float3(root.xy,1.);
    float2 uv=float2(dot(world,rowX.xyz),dot(world,rowY.xyz));
    if(any(uv<0.) || any(uv>1.)) return 0;
    uv+=(.5-uv)*float2(rowX.w,rowY.w);
    float4 packed=FloodMap.SampleLevel(FloodSampler,uv,0)*255.;
    float level=dot(packed.ba,float2(256.,1.))/64.-512.;
    float2 bend=(packed.rg-128.)/127.*smoothstep(.5,4.,level-root.z);
    float force=length(bend);
    return force<.005 ? 0 : float3(bend,saturate(force));
}
float4 floodSway(float3 flow,float4 wind) {
    // The tips of fully submerged blades lie almost flat along the current.
    return wind*(1.-flow.z)+float4(.98*flow.xy,-.8*flow.z,0.);
}
)";
