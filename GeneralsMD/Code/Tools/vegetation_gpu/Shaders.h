#pragma once
#include "Vegetation/VegetationShaders.h"
// The indexed clump program uses the game's shape math and a shared index
// pattern per topology. It needs no transient vertex stream or instance matrix.
namespace veg::shader {
constexpr char expanded[]=R"(
UVOut main(Input i) {
    float3 p=i.p,c=i.c.rgb;
#ifdef WINTER
    frost(i.p.z-i.a.z,p,c);
#endif
#ifdef SURFACE_VERTEX
    press(i.p.xy,p.z-i.a.z,p,c);
#endif
    // Decode GrassArt::Vertex as in the game's expanded grass shader.
    float facing=i.c.a<1 ? (255*i.c.a-127)/127.-.26 : 0;
    float tip=i.c.a<1 ? (i.t.y>.40?1:i.t.y>.30?.48:0) : 0;
    float4 sway=Wind[uint(i.a.x)]*(1-frac(i.a.x)*4);
    return swayingBlade(p,c*i.a.y,p.z-i.a.z,facing,tip,sway,i.t);
}
)";
constexpr char ground[]=R"(
struct Land {
    float4 p:SV_Position;
    [[vk::location(0)]] float4 uv:TEXCOORD0;
    [[vk::location(1)]] float4 weights:COLOR0;
    [[vk::location(2)]] float4 tile:TEXCOORD1;
#ifdef SURFACE_VERTEX
    [[vk::location(3)]] float4 sheet:TEXCOORD2;
    [[vk::location(4)]] nointerpolation float4 page:TEXCOORD3;
    [[vk::location(5)]] float4 burn:TEXCOORD4;
#endif
};
Land main(Input i) {
    Land o; o.p=project(i.p);
    o.uv=float4(i.t,i.p.xy);
    o.weights=i.c; o.tile=float4(i.a,1./Detail.z);
#ifdef WINTER
    // Continuous drifts in world space. The terrain already supplies fine
    // texture, painted boundaries and the original slope lighting.
    float2 q=i.p.xy;
    o.weights.a=.48+.19*sin(dot(q,float2(.021,.038)))+.16*sin(dot(q,float2(-.047,.031)))
                       +.12*sin(dot(q,float2(.087,.014)))+.05*sin(q.x*.212+q.y*.272);
#endif
#ifdef SURFACE_VERTEX
    o.sheet=sheet(i.p.xy);
    o.burn=float4((i.p.xy-Params.xy)*Params.z,Params.w,Detail.w);
    // groundMesh owns four vertices per cell. Look up the page at the
    // cell center so all corners agree, including shared page boundaries.
    float2 origin=floor(o.sheet.xy+(.5-i.t)*.25);
    o.page=float4(origin,pageAt(origin));
#endif
    return o;
}
)";
constexpr char texture[]=R"(
Texture2D<float4> T:register(t0,space2);
SamplerState S:register(s0,space2);
// The 92-texel field has two wrapping texels inside the mip guard.
float scorchNoise(float2 at) {
    return T.SampleLevel(S,(float2(274,146)+frac(at)*92)/512,0).g;
}
)";
constexpr char groundPixel[]=R"(
float3 atTile(float t,float2 uv,float rows) {
    float tile=floor(t+.5);
    float2 a=float2(tile-32*floor(tile/32),floor(tile/32));
    return T.Sample(S,(a+(1+uv*32)/34)*float2(1./32,rows)).rgb;
}
float4 main([[vk::location(0)]] float4 uv:TEXCOORD0,[[vk::location(1)]] float4 c:COLOR0,
            [[vk::location(2)]] float4 tiles:TEXCOORD1
#ifdef SURFACE_PIXEL
            ,[[vk::location(3)]] float4 coords:TEXCOORD2
            ,[[vk::location(4)]] nointerpolation float4 page:TEXCOORD3
            ,[[vk::location(5)]] float4 burn:TEXCOORD4
#endif
            ):SV_Target0 {
    float3 base=lerp(atTile(tiles.x,uv.xy,tiles.w),atTile(tiles.y,uv.xy,tiles.w),c.r);
    base=lerp(base,atTile(tiles.z,uv.xy,tiles.w),c.g)*(c.b/.75);
    // The source has only 32 texels per cell. Resolve fine ground grain
    // at close zoom, fading each octave before it becomes subpixel.
    float2 footprint=fwidth(uv.zw);
    float step=max(footprint.x,footprint.y);
    if(step<.26) {
        float grit=(soilNoise(uv.zw*2.9)-.5)*(1.-smoothstep(.09,.26,step));
        float sand=(soilNoise(uv.zw*7.2)-.5)*(1.-smoothstep(.04,.14,step));
        base*=1.+.18*grit+.19*sand;
    }
#ifdef WINTER
    float grain=dot(base,float3(.29,.58,.13));
    float3 drift=lerp(float3(.595,.692,.785),float3(.903,.934,.955),.12+.85*c.a);
    base=drift*(.84+.30*grain+.61*(c.b-.75));
#endif
#ifdef SURFACE_PIXEL
    if(page.z==0) return float4(base,1);
    float4 mark=samplePage(page.zw,coords.xy-page.xy,coords.zw);
    float3 original=base;
#ifdef WINTER
    // Trampled snow packs down before the darker soil shows through.
    // Smooth the ragged melt edge using the contact mask's existing soot.
    float pressure=saturate(length((mark.xy*255-128)/127));
    float wet=smoothstep(.09,.53,mark.z);
    float3 slush=lerp(base,base*float3(.51,.62,.72),pressure*.76);
    float3 soil=lerp(float3(.084,.069,.063),float3(.34,.285,.231),grain)*(1.15-.62*mark.z);
    base=lerp(slush,soil,wet);
#else
    float grain=dot(base,float3(.29,.58,.13));
    float3 soil=base*float3(.29,.19,.16)+float3(.051,.027,.025);
    base=lerp(base,soil,saturate(mark.z*1.24));
#endif
    if(burn.z>0 && mark.z>0 && dot(burn.xy,burn.xy)<1.) {
        float4 scar=falloutSoil(burn.xy,grain,mark.z,burn.w);
        float pressure=saturate(length((mark.xy*255-128)/127));
        float damage=smoothstep(.015,.54,.72*mark.z+.28*pressure);
        float3 edge=lerp(original,scar.rgb,damage*scar.a);
        base=lerp(base,edge,burn.z);
    }
    if(mark.w<.86) base+=float3(.23,.047,.004)*mark.w*mark.w*smoothstep(.46,.93,mark.z);
#endif
    return float4(base,1);
}
)";
constexpr char field[]=R"(
UVOut main(Input i) {
    UVOut o;
    float h=i.p.z-i.a.z;
    float2 offset=float2(floor(i.a.y)/64,(frac(i.a.y)-.5)*8);
    float3 p=i.p+h*Wind[uint(i.a.x)].xyz*(1-frac(i.a.x)*4);
    p.xy+=offset*Params.y+normalize(Forward.xy)*(h>.001?Params.w:0);
    float3 c=2*i.c.rgb;
#ifdef WINTER
    frost(h,p,c);
    h=p.z-i.a.z;
#endif
#ifdef SURFACE_VERTEX
    press(i.p.xy-offset,h,p,c);
#endif
    o.p=project(p); o.uv=i.t;
    o.c=float4(c,Params.z);
    return o;
}
)";
constexpr char fieldPixel[]=R"(
float4 main([[vk::location(0)]] float2 uv:TEXCOORD0,[[vk::location(1)]] float4 c:COLOR0):SV_Target0 {
    float4 a=T.Sample(S,uv);clip(a.a-c.a);
#ifdef WINTER
    float shade=.57+.59*dot(a.rgb,float3(.28,.59,.13));
    return float4(c.rgb*shade*float3(.95,.98,1.),1);
#else
    return float4(a.rgb*c.rgb,1);
#endif
}
)";
constexpr char contact[]=R"(
UVOut main(Input i) {
    UVOut o;o.p=project(i.p);o.uv=i.t;o.c=Detail.yyyy;return o;
}
)";
constexpr char contactPixel[]=R"(
float4 main([[vk::location(0)]] float2 uv:TEXCOORD0,[[vk::location(1)]] float4 c:COLOR0):SV_Target0 {
    return float4(0,0,0,c.x*T.Sample(S,uv).r);
}
)";
constexpr char overlay[]=R"(
UVOut main(Input i) {
    UVOut o; o.p=float4(i.p,1); o.uv=i.t; o.c=i.c; return o;
}
)";
constexpr char overlayPixel[]=R"(
float4 main([[vk::location(0)]] float2 uv:TEXCOORD0,[[vk::location(1)]] float4 c:COLOR0):SV_Target0 {
    return c;
}
)";

constexpr char object[]=R"(
struct ObjectOut {
    float4 p:SV_Position;
    [[vk::location(0)]] float2 uv:TEXCOORD0;
    [[vk::location(1)]] float3 colour:COLOR0;
    [[vk::location(2)]] nointerpolation float2 state:TEXCOORD1;
};
StructuredBuffer<float4> Objects:register(t0,space0);
float3 orient(float3 p,float4 yaw,float2 fall) {
    float2 h=p.xy*yaw.x+float2(-p.y,p.x)*yaw.y;
    float axis=dot(h,yaw.zw);
    return float3(h+yaw.zw*(axis*(fall.y-1)+p.z*fall.x),p.z*fall.y-axis*fall.x);
}
ObjectOut main(Input i,uint instance:SV_InstanceID) {
    uint index=(uint(Detail.x)+instance)*3;
    float4 root=Objects[index], yaw=Objects[index+1], material=Objects[index+2];
    float3 local=i.p;
    float3 n=orient(i.a,yaw,material.xy);
    float tree=Detail.w;
    float leaves=i.c.a;
    float3 col=i.c.rgb;
    if(tree>.5) {
        float phase=material.w<0?-material.w-1:material.w;
        float wave=Wind[min(10u,1u+uint(10*phase))].x;
        local.x+=wave*local.z*local.z*.133*(1-material.z)*material.y;
        col*=lerp(float3(.77,.86,.84),float3(1.14,1.04,.91),phase);
        col*=.74+.31*saturate(local.z*1.12);
        if(tree>1.5) {
            float luma=dot(col,float3(.28,.59,.13));
            col=lerp(col,luma.xxx,.23)*float3(.99,.85,.78);
        }
#ifdef WINTER
        // Snow collects on upper boughs and slides off a falling tree.
        float upward=smoothstep(-.34,.64,n.z+.35*local.z);
        float crown=leaves>.5?.26+.71*upward:.55*upward;
        float cover=crown*saturate(1-2.9*material.z)*saturate(material.y*1.7-.7);
        col=lerp(col,float3(.82,.9,.98),cover);
#endif
    }
    float key=dot(n,Params.xyz);
    float light=leaves>.5?.72+.50*key+.13*abs(key):.71+.47*key;
    float3 coal=float3(.082,.063,.052);
    col=lerp(col,coal,saturate(material.z*1.25))*max(.32,light);
    if(tree>.5 && material.w<0) {
        float burn=material.z;
        float lift=smoothstep(0,.18,burn);
        float heat=saturate(.74+1.41*lift-local.z*1.72)*(1-smoothstep(.43,.96,burn));
        float rim=saturate(.73-.46*n.z+.24*key);
        col=lerp(col,col*float3(.93,.44,.16)+rim*float3(.68,.19,.021),heat);
    }
    ObjectOut o;
    o.p=project(root.xyz+orient(local,yaw,material.xy)*root.w);
    o.uv=i.t;
    // These are per-triangle flags. Interpolating them produced isolated
    // holes in the cutouts on perspective views near a material boundary.
    o.colour=col;
    o.state=float2(material.z,leaves<.5?(tree>1.5?-2.:-1.):tree>1.5?2.:material.w<0?1.:0.);
    return o;
}
)";
constexpr char objectPixel[]=R"(
float4 main([[vk::location(0)]] float2 uv:TEXCOORD0,[[vk::location(1)]] float3 c:COLOR0,
            [[vk::location(2)]] nointerpolation float2 state:TEXCOORD1):SV_Target0 {
    float4 texel=T.Sample(S,uv);
    if(state.y<0) return float4(state.y==-2?c*texel.rgb:c,1);
    clip(texel.a-.35);
    float3 colour=texel.rgb*c;
    if(state.x>0) {
        // Branches and individual leaves use a separate cutout atlas.
        float resistance=state.y==2?.14+.64*texel.g:.12+.54*scorchNoise(uv*5.3)+.29*texel.r;
        float left=resistance-state.x;
        clip(left);
        if(state.y==1) colour+=float3(.96,.31,.029)*(1-smoothstep(0,.095,left));
    }
    return float4(colour,1);
}
)";
constexpr char billboard[]=R"(
StructuredBuffer<uint4> Sprites:register(t0,space0);
float2 offsets(uint pair) {return float2(int(pair<<16)>>16,int(pair)>>16)*(1./128);}
struct EffectsOut {
    float4 p:SV_Position;
    [[vk::location(0)]] float2 uv:TEXCOORD0;
    [[vk::location(1)]] float4 c:COLOR0;
    [[vk::location(2)]] float fade:TEXCOORD1;
};
EffectsOut main(uint vertex:SV_VertexID,uint instance:SV_InstanceID) {
    uint4 data=Sprites[instance*2],axes=Sprites[instance*2+1];
    float3 center=asfloat(data.xyz);
    float2 mid=offsets(axes.y);
    float3 x=float3(offsets(axes.x),mid.x),y=float3(mid.y,offsets(axes.z));
    uint tile=axes.w>>16,tint=data.w;
    float2 uv=float2(vertex==1||vertex==2,vertex>=2);
    EffectsOut o;
    float3 pos=center+x*(uv.x*2-1)+y*(1-uv.y*2);
    o.p=project(pos);
    o.fade=(pos.z-offsets(axes.w).x)/max(.5,min(12.,length(y)*.65));
    o.uv=(float2(tile%4,tile/4)*128+1.5+uv*125)/512;
    o.c=float4(tint&255,(tint>>8)&255,(tint>>16)&255,tint>>24)/255.;
#ifdef WINTER
    // Remove the warm pigment baked into the dust tile. Restore the
    // cool light on the powder without changing the atlas or blend mode.
    if(tile==11) o.c=float4(1.03,1.16,1.39,saturate(1.42*o.c.a));
#endif
    return o;
}
)";
constexpr char billboardPixel[]=R"(
float4 main([[vk::location(0)]] float2 uv:TEXCOORD0,[[vk::location(1)]] float4 c:COLOR0,
            [[vk::location(2)]] float fade:TEXCOORD1):SV_Target0 {
    c.a*=smoothstep(0,1,fade);
    return T.Sample(S,uv)*c;
}
)";
} // namespace veg::shader
