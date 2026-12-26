#pragma once

// The ordinary water program stays unchanged when the event packet is empty.
// The active variant uses the existing water normal, reflection and foam paths.
namespace WaterInteractions {
inline const char *ShadingSource() {
    return R"HLSL(
struct SurfaceReaction {
    float2 slope;
    float foam;
    float boil;
    float clock;
    float4 stain;
};
void waterReaction(inout SurfaceReaction r,float2 p,float2 delta,float radius,float2 crestShape,
                   float age,float life,float strength,float kind,float wet,float footprint)
{
    float d2=dot(delta,delta);
    if(wet<=0.0 || d2>=radius*radius) return;
    float d=sqrt(d2), q=d/radius;
    float2 radial=delta/max(d,0.01);
    float gain=strength*wet;
    if(kind<3.5) {
        // The slow broad crest also lifts the mesh. The fine trailing
        // ripples and the breaking lip are resolved in the water material.
        float t=saturate(age/max(life,0.01));
        float width=max(crestShape.y,0.01);
        float x=(d-crestShape.x)/width;
        if(x>2.2 || x< -5.0) return;
        float fine=oceanNoise(p*0.26+float2(0.48,-0.65)*age);
        float patch=oceanNoise(p*0.065+float2(-0.2,0.1)*age);
        x+=0.57*(patch-0.5)+0.29*(fine-0.5);
        float fade=gain*(1.0-smoothstep(0.44,1.0,t));
        float crest=exp2(-2.2*x*x);
        float tail=x+2.35;
        float trough=exp2(-1.35*tail*tail);
        float resolved=1.0-smoothstep(0.9,2.8,footprint/width);
        r.slope+=radial*(tail*trough*0.36-x*crest*1.13)*fade*resolved;
        float lip=(crest+0.32*trough)*smoothstep(0.14,0.69,0.58*fine+0.42*patch);
        float froth=(1.0-smoothstep(0.0,0.36,t))*(1.0-smoothstep(0.0,0.36,q))*fine;
        r.foam=max(r.foam,saturate((1.45*lip+froth)*fade));
        return;
    }
    float eddy=oceanNoise(p*0.092+float2(0.2,-0.13)*age);
    float patch=oceanNoise(p*0.036+float2(-0.1,0.055)*age+eddy*0.55);
    float mask=gain*(1.0-smoothstep(0.44,1.0,q+(patch-0.5)*0.34));
    if(kind<4.5) {
        if(life>0.0) mask*=1.0-smoothstep(0.32,1.0,age/life);
        float wave=sin(d*0.87-age*14.0+eddy*2.7);
        r.slope+=radial*(0.21*wave*mask);
        r.foam=max(r.foam,saturate(mask*smoothstep(0.34,0.83,eddy+0.14*wave)*0.89));
    } else {
        // Green toxin, blue Beta, violet Gamma, yellow-green radiation.
        // Tints end with the actual field. No permanent water texture.
        float3 tint=kind<5.5 ? float3(0.19,0.67,0.17) : kind<6.5 ? float3(0.10,0.52,0.92)
                   : kind<7.5 ? float3(0.65,0.19,0.78) : float3(0.62,0.72,0.12);
        float opacity=mask*(0.36+0.52*patch)*(kind>7.5 ? 0.63 : 1.0);
        if(opacity>r.stain.a) r.stain=float4(tint,opacity);
        mask*=kind>7.5 ? 0.30 : 0.55;
    }
    if(mask>r.boil) {r.boil=mask; r.clock=age;}
}
)HLSL";
}
}
