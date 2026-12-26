#pragma once

// The ordinary water program stays unchanged when the event packet is empty.
// The active variant uses the existing water normal, reflection and foam paths.
namespace WaterInteractions {
inline const char *ShadingSource() {
    return R"HLSL(
struct SurfaceReaction {
    float2 slope;
    float foam;
    float trough;
    float boil;
    float clock;
    float4 stain;
};
// Two pressure waves can share a packet slot in a barrage. Use the same
// profile as Event::front and Event::width on the displaced mesh.
float2 pressureProfile(float radius,float t) {
    return float2(radius*(0.045+0.9*t*(1.45-0.45*t)),0.032*radius+min(0.055*radius,2.4));
}
float3 fieldTint(float kind) {
    // Green toxin, blue Beta, violet Gamma, yellow-green radiation.
    return kind<5.5 ? float3(0.19,0.67,0.17) : kind<6.5 ? float3(0.10,0.52,0.92)
         : kind<7.5 ? float3(0.65,0.19,0.78) : float3(0.62,0.72,0.12);
}
// Keep the radial limit in sync with Event::bedRadius.
float2 pressureBed(float2 delta,float reach,float gain,float t,float noise) {
    float radius=max(2.0,(reach-19.0)*0.39);
    float d2=dot(delta,delta);
    [branch] if(d2>=radius*radius) return 0;
    float r=sqrt(d2)/radius+noise;
    float fade=gain*(1.0-smoothstep(0.32,1.0,t));
    float front=0.28+0.5*smoothstep(0.0,0.6,t);
    return fade*float2(1.0-smoothstep(0.04,front,r),1.0-smoothstep(0.0,0.24,abs(r-front)));
}
// A transient disturbance belongs on the actual refracted bed. The surface
// loop sees a different point on the view ray. Reuse its bounded packet and
// the bed's own gravel samples, without a second texture or a simulation.
float3 waterBedReaction(float3 scene,float2 p,float level,float depth,float terrain,float grain) {
    float visibility=terrain*smoothstep(0.05,0.9,depth)*(1.0-smoothstep(3.0,36.0,depth));
    float4 bounds=AircraftRippleHeader[0];
    [branch] if(bounds.y<=0.0 || visibility<=0.0 || any(abs(p-bounds.zw)>bounds.y)) return scene;
    float2 sediment=0; // Dark disturbed centre and pale suspended silt.
    float4 stain=0;
    float grainOffset=(grain-0.5)*0.23;
    [loop] for(int i=0;i<(int)bounds.x && i<aircraftRippleMaxEvents;++i) {
        int j=i*aircraftRippleEventRegisters;
        float4 a=AircraftRippleEvents[j], b=AircraftRippleEvents[j+1], c=AircraftRippleEvents[j+2];
        if(abs(level-a.z)>2.0 || c.x<2.5) continue;
        float2 delta=p-a.xy;
        if(c.x==3.0 && c.w>0.0) {
            sediment=max(sediment,pressureBed(delta,a.w,c.z,c.y,grainOffset));
            sediment=max(sediment,pressureBed(p-b.xy,b.z,c.w,b.w,grainOffset));
            continue;
        }
        float t=c.y>0.0 ? saturate(b.w/c.y) : 0.0;
        if(c.x==3.0) {
            sediment=max(sediment,pressureBed(delta,a.w,b.z,t,grainOffset));
        } else {
            float d2=dot(delta,delta);
            if(d2>=a.w*a.w) continue;
            float weight=b.z*(1.0-smoothstep(0.28,1.0,sqrt(d2)/a.w+grainOffset));
            // Heat stirs pale sediment. A live cloud tints the bottom
            // only while its damage field is present.
            if(c.x==4.0) sediment.y=max(sediment.y,weight*(1.0-smoothstep(0.25,1.0,t)));
            else if(weight>stain.a) stain=float4(fieldTint(c.x),weight);
        }
    }
    // Modulate light already reaching the terrain. Overlapping rounds do
    // not accumulate white rings or illuminate the bottom through fog.
    float value=dot(scene,float3(0.2126,0.7152,0.0722));
    float3 bed=scene*(1.0-0.70*saturate(sediment.x));
    bed+=value*float3(0.98,0.80,0.50)*saturate(sediment.y)*(0.4+grain);
    bed=lerp(bed,bed*(0.24+2.05*stain.rgb),saturate(stain.a)*(0.56+0.32*grain));
    return lerp(scene,bed,visibility);
}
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
        if(x>2.2 || x< -7.0) return;
        float fine=oceanNoise(p*0.26+float2(1.7,-2.1)*t);
        float patch=oceanNoise(p*0.065+float2(-0.72,0.43)*t);
        x+=0.69*(patch-0.5)+0.31*(fine-0.5);
        float fade=gain*(1.0-smoothstep(0.49,1.0,t));
        float crest=exp2(-5.3*x*x);
        // A dark hollow and a second breaking edge keep the wave readable
        // in sun glare as well as over pale sand. Overlap by height, not
        // by adding a white disc for every round in a salvo.
        float tail=x+2.25;
        float hollow=exp2(-2.1*(x+1.15)*(x+1.15));
        float following=exp2(-3.1*tail*tail)*smoothstep(0.06,0.22,t);
        float back=x+4.85;
        float wake=exp2(-1.8*back*back)*smoothstep(0.12,0.36,t);
        float resolved=1.0-smoothstep(0.9,2.8,footprint/width);
        r.slope+=radial*((x+1.15)*hollow*0.31-x*crest*1.18-tail*following*0.43-back*wake*0.21)*fade*resolved;
        r.trough=max(r.trough,saturate(hollow*fade));
        float lace=smoothstep(0.18,0.78,0.58*fine+0.42*patch);
        float lip=crest*(0.24+0.76*lace)+following*(0.04+0.28*lace)+0.12*wake*lace;
        float froth=(1.0-smoothstep(0.0,0.36,t))*(1.0-smoothstep(0.0,0.36,q))*fine;
        r.foam=max(r.foam,saturate((1.17*lip+froth)*fade));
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
        // Tints end with the actual field. No permanent water texture.
        float3 tint=fieldTint(kind);
        float opacity=mask*(0.36+0.52*patch)*(kind>7.5 ? 0.63 : 1.0);
        if(opacity>r.stain.a) r.stain=float4(tint,opacity);
        mask*=kind>7.5 ? 0.30 : 0.55;
    }
    if(mask>r.boil) {r.boil=mask; r.clock=age;}
}
)HLSL";
}
}
