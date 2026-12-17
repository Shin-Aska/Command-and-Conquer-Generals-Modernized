// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace WaterRiverWake {
inline const char *PixelSource() {
    return R"HLSL(
// Solve grad(U).velocity=0 and grad(V).velocity=scroll in world space.
// V advances by .002 * 30 * .2 on the CPU plus the FFT's extra drift.
// Following constant U carries the wake around bends and across rotated banks.
float2 riverWakeVelocity(float2 uv,float2 dx,float2 dy) {
    float2 u=fftParameterGradient(uv.x,dx,dy),v=fftParameterGradient(uv.y,dx,dy);
    float det=u.x*v.y-u.y*v.x;
    float2 flow=abs(det)>1e-10 ? float2(-u.y,u.x)*((0.012+riverExtraDrift)/det) : 0;
    return flow*min(1.0,12.0/max(length(flow),0.001));
}

// xy are surface slopes, z is fresh aerated water, w is signed crest lighting.
float4 riverUnitWake(float2 p,float level,float2 uv,float2 dx,float2 dy,float footprint) {
    int count=(int)HullData[0].x;
    [branch] if(count==0) return 0;
    float2 flow=riverWakeVelocity(uv,dx,dy);
    float4 extent=ContactHullData[0];
    [branch] if(any(p<extent.xy) || any(p>extent.zw)) return 0;
    float2 advected=256.0*riverCurrent(uv,1.0);
    float noise=oceanNoise(advected*0.44);
    float flecks=oceanNoise(advected*1.21);
    float swell=oceanNoise(advected*0.14);
    float jitter=(noise-0.5)+0.35*(flecks-0.5)+1.3*(swell-0.5);
    float4 wake=0;
    [loop] for(int i=1;i<=count;++i) {
        float4 source=HullData[i];
        float age=source.z,width=abs(source.w);
        float2 delta=p-source.xy-flow*age;
        float reach=width+12.0+14.0*age;
        if(dot(delta,delta)>reach*reach) continue;
        float4 motion=ContactHullData[i];
        if(abs(level-motion.w)>2.0) continue;
        float q,fade,churn;
        float2 radial;
        if(width==0.0) {
            // An alternating footfall sends out a short capillary wave packet.
            float r=length(delta);
            radial=delta/max(r,0.05);
            q=(r-0.6-9.5*age+0.55*jitter)/(0.52+0.38*age+0.48*footprint);
            fade=motion.z*(1.0-smoothstep(0.08,1.35,age));
            churn=0.45*exp2(-0.38*r*r-6.0*age);
        } else {
            // Overlap short cross sections along the path. Correct the local
            // age along each segment so successive flanks form one moving V.
            float2 velocity=source.w<0.0?motion.xy:motion.xy-flow;
            float speed=max(length(velocity),1.0);
            float2 axis=velocity/speed,normal=float2(-axis.y,axis.x);
            float along=dot(delta,axis),side=dot(delta,normal);
            if(source.w<0.0) {
                // Compressed, aerated arc just ahead of the front wheels or tracks.
                float nose=max(0.0,along)*1.48;
                float r=length(float2(nose,side));
                radial=(normal*side+axis*nose)/max(r,0.1);
                q=(r-1.13*width+0.86*jitter)/(1.0+0.45*footprint);
                fade=motion.z*smoothstep(-6.0,0.0,along);
                churn=0.91*exp2(-0.25*(q+0.9)*(q+0.9))*(0.25+flecks);
            } else {
                if(abs(along)>7.0) continue;
                float t=max(0.0,age-along/speed);
                radial=normal*sign(side);
                float track=abs(side)-width;
                float spread=t*(13.5-2.45*t);
                q=(track-0.85-spread+(0.85+1.1*t)*jitter)/(0.94+0.52*t+0.5*footprint);
                fade=motion.z*(1.0-smoothstep(0.1,2.0,t))*(1.0-smoothstep(0.0,6.5,abs(along)));
                fade*=0.59+0.65*swell;
                float tread=(track+1.1+2.2*jitter)/(2.15+1.35*t);
                churn=exp2(-tread*tread-1.25*t)*(0.18+1.22*flecks);
            }
        }
        float crest=exp2(-q*q)+0.32*exp2(-1.2*(q+3.4)*(q+3.4));
        float trough=exp2(-(q+1.6)*(q+1.6));
        float ripple=crest-0.78*trough;
        wake.xy+=radial*(fade*(0.17*ripple+0.2*churn*jitter));
        wake.z=max(wake.z,fade*(churn+crest*(width>0.0?0.58:0.26))*(0.28+0.95*noise));
        wake.w+=fade*((0.105+0.105*noise)*crest-0.25*trough);
    }
    return clamp(wake,float4(-0.36,-0.36,0,-0.38),float4(0.36,0.36,0.86,0.32));
}
)HLSL";
}
} // namespace WaterRiverWake
