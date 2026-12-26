#pragma once

namespace veg::shader {
// Slice a world-space ellipsoid into a 3D density grid. Stack the 40 layers
// in a single column of 96 x 96 slices. Summation happens before projection.
constexpr char deposit[]=R"(
cbuffer Field : register(b0,space1) {
    float4 Origin, Cell;
};
StructuredBuffer<float4> Sources:register(t0,space0);
struct Slice {
    float4 position:SV_Position;
    [[vk::location(0)]] float4 local:TEXCOORD0;
};
Slice main(uint vertex:SV_VertexID,uint instance:SV_InstanceID) {
    float4 source=Sources[instance*2], extent=Sources[instance*2+1];
    // The draw covers the tallest emitter. Begin each instance at its
    // first possible slice instead of walking up from the atlas floor.
    uint layer=uint(max(0.,floor((source.z-extent.z-Origin.z)/Cell.z+.5)))+vertex/4;
    float z=Origin.z+(float(layer)+.5)*Cell.z-source.z;
    Slice o;
    o.position=float4(0,0,0,1);
    o.local=0;
    if(layer<40 && abs(z)<extent.z) {
        uint corner=vertex%4;
        float2 dir=float2(corner==1||corner==2,corner>=2)*2-1;
        float2 center=source.xy-Origin.xy+float2(extent.w*z,0);
        float2 cornerXY=clamp((center+dir*extent.xy*(source.w>0?1.92:1.))/Cell.xy,1.,95.);
        float2 uv=(cornerXY+float2(0,layer*96))/float2(96,3840);
        o.position.xy=(uv-.5)*float2(2,-2);
        o.local=float4((cornerXY*Cell.xy-center)/extent.xy,z/extent.z,source.w);
    }
    return o;
}
)";
constexpr char depositPixel[]=R"(
float4 main([[vk::location(0)]] float4 local:TEXCOORD0):SV_Target0 {
#ifdef BLACK_NAPALM
    bool blue=local.w>=4.;
    if(blue) local.w-=4.;
#endif
    float taper=local.w>0?1+.28*max(0.,local.z):1;
    float3 p=float3(local.xy*taper,local.z);
    float radial=saturate(1-dot(p,p));
    // Cold droplets have no heat or glow. The blue lane normally holds
    // at most the soot's skylight (or the blue share of the flame).
    if(local.w<=-4.) {
        float mist=(-4.-local.w)*radial*radial;
        return float4(0.,mist*.46,mist,0.);
    }
    float heat=max(local.w,0)*radial;
    float soot=max(-local.w,0)*radial*radial;
    float sky=saturate(.52+dot(local.xyz,float3(-.62,-.35,.88)));
    float ambient=saturate(1.-dot(local.xyz*local.xyz,float3(.275,.275,1.)));
    float glow=heat*.26+.135*ambient*ambient*max(0.,local.w);
#ifdef BLACK_NAPALM
    // Accumulate colour per voxel, so opposing Dragons can use different upgrades.
    return float4(heat*radial,soot,blue?glow:0.,glow);
#else
    return float4(heat*radial,soot,soot*sky,glow);
#endif
}
)";
// One conservative ray interval per block of pixels. A MAX blend unions
// contributions from every intersecting source, even when they overlap.
// The second interval covers just the incandescent part, for finer steps.
constexpr char intervals[]=R"(
cbuffer Uniforms : register(b0,space1) {
    float4 Origin, Cell, Eye, Right, Up, Forward, Flow;
};
StructuredBuffer<float4> Sources:register(t0,space0);
struct Bounds {
    float4 p:SV_Position;
    [[vk::location(0)]] float3 ray:TEXCOORD0;
    [[vk::location(1)]] nointerpolation float4 center:TEXCOORD1;
    [[vk::location(2)]] nointerpolation float3 radius:TEXCOORD2;
    [[vk::location(3)]] nointerpolation float4 range:TEXCOORD3;
};
Bounds main(uint vertex:SV_VertexID,uint instance:SV_InstanceID) {
    float4 pos=Sources[2*instance],r=Sources[2*instance+1];
    float3 d=pos.xyz-Origin.xyz-Eye.xyz;
    float z=dot(d,Forward.xyz);
    // Include shear, flow distortion, trilinear support and the extent of
    // a full low-resolution pixel. Do not clip a tongue on a tile seam.
    float3 margin=float3(4.55,4.55,2.1)+Cell.xyz;
    float3 box=r.xyz*float3(pos.w>0?1.92:1.,pos.w>0?1.92:1.,1)+margin;
    float3 tight=box;
    box.x+=abs(r.w)*r.z;
    float3 pad=(max(0.,z)+dot(abs(Forward.xyz),box))*(abs(Right.xyz)*Right.w+abs(Up.xyz)*Up.w);
    box+=pad;
    float3 horizontal=Right.xyz/dot(Right.xyz,Right.xyz);
    float3 vertical=Up.xyz/dot(Up.xyz,Up.xyz);
    float2 mid=float2(dot(d,horizontal),dot(d,vertical));
    float2 halfSize=float2(dot(box,abs(horizontal)),dot(box,abs(vertical)));
    float depth=dot(box,abs(Forward.xyz));
    float2 corner=float2(vertex==1||vertex==2,vertex>=2)*2-1;
    float2 offset=mid+halfSize*corner;
    float2 ndc=offset/max(1.,z+sign(-corner*offset)*depth);
    Bounds o;
    o.p=float4(ndc,0,1);
    o.ray=Forward.xyz+Right.xyz*ndc.x+Up.xyz*ndc.y;
    o.center=float4(d,pos.w);
    // Undo the emitter's shear in the ray. The bounds only need the
    // extra reach of a displaced sample, not a full height of wind drift.
    o.ray.x-=r.w*o.ray.z;
    o.center.x-=r.w*o.center.z;
    o.radius=tight+pad;
    o.radius.x+=abs(r.w)*(margin.z+pad.z);
    o.range=float4(Eye.w,1./(Forward.w-Eye.w),.92*r.xy);
    return o;
}
)";
constexpr char intervalsPixel[]=R"(
float4 main([[vk::location(0)]] float3 ray:TEXCOORD0,
            [[vk::location(1)]] nointerpolation float4 center:TEXCOORD1,
            [[vk::location(2)]] nointerpolation float3 radius:TEXCOORD2,
            [[vk::location(3)]] nointerpolation float4 range:TEXCOORD3):SV_Target0 {
    float3 inverse=1/max(abs(ray),.000001);
    float3 extent=radius*inverse;
    float3 mid=center.xyz*inverse*sign(ray);
    float3 first=mid-extent,last=mid+extent;
    float start=max(first.x,max(first.y,first.z)),end=min(last.x,min(last.y,last.z));
    clip(end-max(1.,start));
    float2 span=(float2(start,end)-range.x)*range.y;
    span=float2(1-span.x,span.y)+.004;
    float2 heat=0;
    if(center.w>0) {
        // Remove only the halo from the hot interval. Keep the full
        // padding for flow, interpolation and the block's footprint.
        float2 pad=range.zw*inverse.xy;
        float2 lo=first.xy+pad,hi=last.xy-pad;
        float h0=max(max(lo.x,lo.y),first.z),h1=min(min(hi.x,hi.y),last.z);
        if(h0<h1) heat=float2(1.-(h0-range.x)*range.y,(h1-range.x)*range.y)+.004;
    }
    return float4(span,heat);
}
)";
constexpr char screen[]=R"(
struct Screen {
    float4 p:SV_Position;
    [[vk::location(0)]] float2 uv:TEXCOORD0;
};
Screen main(uint v:SV_VertexID) {
    Screen o;
    o.uv=float2(v==1?2:0,v==2?2:0);
    o.p=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);
    return o;
}
)";
constexpr char integrate[]=R"(
cbuffer Light : register(b0,space3) {
    float4 Origin, Cell, Eye, Right, Up, Forward, Flow;
    float4 Depth, Screen; // world depth = y / (x - sample), viewport origin and extent in UV
    float4 Rays; // reciprocal grid size, first pixel of the active window
};
Texture2D<float4> Volume:register(t0,space2);
SamplerState Linear:register(s0,space2);
Texture2D<float4> Turbulence:register(t1,space2);
SamplerState WrapNoise:register(s1,space2);
Texture2D<float> SceneDepth:register(t2,space2);
SamplerState Point:register(s2,space2);
Texture2D<float4> Ranges:register(t3,space2);
SamplerState Nearest:register(s3,space2);

float4 flowAt(float3 p) {
    float2 xy=1+frac(p.xy)*64;
    float z=frac(p.z-.5/64.)*64;
    uint i=uint(z),j=(i+1)%64;
    float2 a=xy*(1./528.)+float2(i%8,i/8)*.125;
    float2 b=xy*(1./528.)+float2(j%8,j/8)*.125;
    return lerp(Turbulence.SampleLevel(WrapNoise,a,0),Turbulence.SampleLevel(WrapNoise,b,0),frac(z))-.5;
}
float4 density(float3 texel) {
    // Stacking slices vertically keeps both taps one constant offset
    // apart. Clamping to texel centers keeps the outer slices separate.
    float z=clamp(texel.z-.5,0.,38.999);
    float2 a=clamp(texel.xy,.5,95.5)/float2(96,3840)+float2(0,floor(z)*(1./40.));
    float2 b=a+float2(0,1./40.);
    return lerp(Volume.SampleLevel(Linear,a,0),Volume.SampleLevel(Linear,b,0),frac(z));
}

float4 main([[vk::location(0)]] float2 uv:TEXCOORD0,float4 pixel:SV_Position):SV_Target0 {
    float2 rayPixel=pixel.xy+Rays.zw;
    uv=rayPixel*Rays.xy;
    float3 dir=Forward.xyz+Right.xyz*(2*uv.x-1)+Up.xyz*(1-2*uv.y);
    // Stop at the first opaque terrain, branch or vehicle surface.
    float4 bounds=Ranges.SampleLevel(Nearest,uv,0);
    if(bounds.r+bounds.g<1.) return 0;
    float depth=SceneDepth.SampleLevel(Point,Screen.xy+uv*Screen.zw,0);
    float width=Forward.w-Eye.w;
    float stop=Depth.y/max(.000001,Depth.x-depth);
    float end=min(Eye.w+bounds.g*width,stop);
    float front=Forward.w-bounds.r*width;
    float beginHeat=Forward.w-bounds.b*width;
    float endHeat=Eye.w+bounds.a*width;
    float speed=length(dir);
    float stepLength=Flow.z;
    float dt=stepLength/speed;
    // Anchor samples to the ray so moving the front bound cannot shift
    // a whole column of smoke. Hash the screen pixel, not the moving window.
    // A fixed PCG permutation avoids visible rows across bright flames.
    uint bits=uint(rayPixel.x)+1024u*uint(rayPixel.y);
    bits=bits*747796405u+2891336453u;
    uint value=((bits>>((bits>>28u)+4u))^bits)*277803737u;
    float jitter=float((value^(value>>22u))>>8u)*(1./16777216.);
    bool smokeOnly=bounds.a+bounds.b<1.;
    float outerStride=smokeOnly?4.5:3.;
    float coarse=outerStride*dt;
    // Stagger the three possible entry points, but stay close to the
    // center of each fine step. A smoke-only block can use a wider offset.
    float slot=3.*jitter;
    float offset=smokeOnly?2.25+(jitter-.5):floor(slot)+.5+(frac(slot)-.5)*.2;
    float start=coarse*floor(front/coarse)+dt*offset;
    if(end<=start) return 0;
    float3 velocity=float3(6.4*Flow.y,1,16.5);
    float3 drift=velocity*Flow.x;
    const float3 fineScale=float3(.092,.092,.024);
    float3 baseQ=(Eye.xyz+Origin.xyz-drift*1.44)*fineScale;
    float3 dirQ=dir*fineScale;
    float3 advectedEye=Eye.xyz+Origin.xyz-drift;
    float3 flowBase=advectedEye*float3(.022,.022,.012);
    float3 flowDir=dir*float3(.022,.022,.012);
    float3 invCell=rcp(Cell.xyz);
    float3 gridBase=Eye.xyz*invCell,gridDir=dir*invCell;
    float3 distortion=float3(9.,9.,4.)*invCell;
    float4 result=0;
    [loop] for(int i=0;i<160 && start<end;++i) {
        float sampleDepth=start;
        float4 flow=flowAt(flowBase+flowDir*start);
        float4 cell=density(gridBase+gridDir*start+flow.xyz*distortion);
        // Cross cool gaps in long steps, leaving a full step of lead-in
        // before the hot interval. Use integer strides through the halo
        // to keep the incandescent core on its fine sampling lattice.
        bool outside=start<beginHeat-5.*dt || start>endHeat;
        float stride=outside?(smokeOnly?4.5:5.):
                     cell.r+cell.a<.045?3.:cell.r<.016 && cell.a<.092?2.:1.;
        start+=stride*dt;
        [branch] if(cell.r+cell.g+cell.a<.014) continue;
        float segment=stepLength*stride;
        float3 halo=float3(.024,.0041,.0005)*cell.a;
#ifdef BLACK_NAPALM
        halo+=float3(-.023,.0019,.0235)*min(cell.a,cell.b);
#endif
        result.rgb+=halo*(1-result.a)*segment;
        float fuel=cell.r+.11*cell.a;
        if(fuel<.025 && cell.g<.011) continue;
        float3 twist=flow.xyz*float3(9.,9.,4.);
        float3 q=baseQ+dirQ*sampleDepth+twist*(.72*fineScale);
        float4 f=flowAt(q);
        float4 w=0;
        float fire=0;
        float3 flame=0;
        float blue=0;
#ifdef BLACK_NAPALM
        blue=saturate(cell.b/max(.001,cell.a));
#endif
        [branch] if(fuel>=.025) {
            w=flowAt(q*2.35+f.xyz*.43+flow.yxz*.34+Flow.x*.12);
            float waves=f.b+.69*flow.a+.38*f.r+.31*w.g;
            float flammable=smoothstep(.025,.37,fuel);
            float h=.69*cell.r+.24*cell.a+waves*1.56*flammable-.42;
            float flamelet=saturate(1.4-abs(f.g+.34*w.b+.27*flow.r)*5.3);
            fire=smoothstep(-.09,.29,h)*flammable*(.16+.9*flamelet);
            float heat=saturate(.26+.71*h+.27*flamelet+.35*w.b-.14*cell.a);
            float heat2=heat*heat;
            flame=float3(1.32,.032+1.28*heat2,.01+.58*heat2*heat2*heat);
#ifdef BLACK_NAPALM
            // Dark cobalt fringes and a white centre keep overlapping
            // Black Napalm tongues distinct against a dark map.
            flame=lerp(flame,float3(.055+1.02*heat2*heat2*heat,.08+1.08*heat2,1.32),blue);
#endif
        }
        float charcoal=smoothstep(-.06,.26,.037+1.15*flow.b+.61*f.a+.52*w.a);
        float soot=cell.g*charcoal*(1-.83*fire)*Flow.w;
#ifdef BLACK_NAPALM
        float sun=saturate(.60+.33*flow.b+.25*f.r);
        float vapor=saturate((cell.b-cell.a)/max(.015,cell.g));
#else
        float sky=cell.b/max(.015,cell.g);
        float sun=saturate(sky);
        float vapor=saturate(sky-1.);
#endif
        float light=.13+.42*sun+.26*f.g+.15*w.b-.16*cell.g;
        float3 smoke=max(.05,light)*float3(.96,.965,1.)+lerp(float3(1.36,.37,.074),float3(.15,.33,1.36),blue)*cell.a;
        smoke=lerp(smoke,float3(.82,.89,.95)*(.88+.21*flow.b+.17*f.g),vapor);
#ifdef WINTER
        // Backlit droplets scatter more light than soot. Only wall contacts
        // use the cold plume, never the independent spreading fire test.
        float mist=Origin.w*saturate(.94-.56*fire);
        smoke=lerp(smoke,float3(.78,.85,.93)*(.76+.37*sun+.15*f.g),mist);
#endif
        float k=fire*.95+soot*.28;
        float a=(1-exp2(-k*segment))*(1-result.a);
        result.rgb+=(flame*(fire*.95)+smoke*(soot*.28))*(a/max(k,.0001));
        result.a+=a;
        if(result.a>.985) break;
    }
    if(Cell.w>0 && stop<Forward.w && result.a<.97) {
        float4 incident=density(gridBase+gridDir*stop);
        float3 glow=float3(1.07,.33,.05)*incident.a;
#ifdef BLACK_NAPALM
        glow+=float3(-.97,.05,1.)*min(incident.a,incident.b);
#endif
        result.rgb+=(1-result.a)*glow;
    }
    return result;
}
)";
constexpr char composite[]=R"(
cbuffer Region : register(b0,space3) {float4 Crop, Offset;};
Texture2D<float4> Colour:register(t0,space2);
SamplerState Linear:register(s0,space2);
float4 main([[vk::location(0)]] float2 uv:TEXCOORD0):SV_Target0 {
    return Colour.SampleLevel(Linear,min(uv*Crop.xy-Offset.xy,Crop.zw),0);
}
)";
} // namespace veg::shader
