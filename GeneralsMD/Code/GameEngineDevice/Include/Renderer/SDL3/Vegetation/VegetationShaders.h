#pragma once
namespace veg::shader {
// One disjoint write per changed clump. A uint4 packs four destination
// indices. The array of 32-byte plant records follows the padded header.
constexpr char scatter[]=R"(
StructuredBuffer<uint4> Changes : register(t0,space0);
RWStructuredBuffer<uint4> Plants : register(u0,space1);
cbuffer Edits : register(b0,space2) { uint Count; };
[numthreads(64,1,1)]
void main(uint3 tid:SV_DispatchThreadID) {
    uint i=tid.x;
    if(i>=Count) return;
    uint dst=Changes[i/4][i%4]*2;
    uint src=(Count+3)/4+i*2;
    Plants[dst]=Changes[src];
    Plants[dst+1]=Changes[src+1];
}
)";

// The directory and page payloads share a texture. Keeping them separate
// from plant storage lets a falling tree affect every LOD without rebaking.
constexpr char surface[]=R"(
#ifdef SURFACE_VERTEX
Texture2D<float4> Imprint:register(t0,space0);
SamplerState Linear:register(s0,space0);
#else
#ifdef GROUND_IMPRESSIONS
Texture2D<float4> Imprint:register(t0,space2);
SamplerState Linear:register(s0,space2);
#else
Texture2D<float4> Imprint:register(t1,space2);
SamplerState Linear:register(s1,space2);
#endif
#endif
float4 samplePage(float2 page,float2 local,float2 layout) {
    float2 uv=(page-1)*34+float2(1,layout.x+1)+local*32;
    return Imprint.SampleLevel(Linear,uv*float2(1./544,layout.y),0);
}
#if defined(SURFACE_VERTEX) || defined(GROUND_IMPRESSIONS)
float2 pageAt(float2 origin) {
    return round(Imprint.Load(int3(origin,0)).rg*255);
}
float4 impression(float4 coords,out float4 scar) {
    scar=0;
#ifdef GAME_VEGETATION
    if(coords.w<=0) return 0;
    float4 address=round(Imprint.Load(int3(floor(coords.xy),0))*255);
    float2 page=address.rg;
    uint slot=uint(address.b)+uint(address.a)*256;
    if(slot) {
        --slot;
        float2 uv=float2(slot%54,-int(1+slot/54))*10+1+frac(coords.xy)*8;
        scar=Imprint.SampleLevel(Linear,float2(0,1)+uv*float2(1./544,coords.w),0);
    }
#else
    float2 page=pageAt(floor(coords.xy));
#endif
    if(page.x==0) return float4(0,0,0,0);
    float4 a=samplePage(page,frac(coords.xy),coords.zw);
    return float4((a.rg*255-128)/127,a.ba);
}
#endif
)";
constexpr char common[]=R"(
cbuffer View : register(b0,space1) {
    float4 Eye, Right, Up, Forward;
    float4 Params;  // sun, field spread, field cutoff, field lean
    float4 Detail;  // game: instance base, directory width, motion blend, far field or fern flag
    float4 Wind[11];
    float4 Marks; // world offset, reciprocal tile width, directory rows, reciprocal texture height
#ifdef GAME_VEGETATION
    float4 Fog, LightDir[3], Diffuse[3], Ambient; // LightDir[0].w: exposure row. Ambient.w: field fade.
    float4 Bends[2]; // previous/current world origin, reciprocal spacing, first row
    float4 BendSizes; // previous and current extents in texels
    float4 Breeze; // prevailing XY direction, phase, intensity
    float4 FloodRows[2];
#endif
};
#ifdef GAME_VEGETATION
#ifdef SURFACE_VERTEX
Texture2D<float4> Shroud:register(t1,space0);
SamplerState FogSampler:register(s1,space0);
Texture2D<float4> FloodMap:register(t2,space0);
SamplerState FloodSampler:register(s2,space0);
float visibility(float2 xy) {return Shroud.SampleLevel(FogSampler,(xy+Fog.xy)*Fog.zw,0).r;}
// Decode GrassNormal and apply the same three terrain lights as lightOn().
// Only the slope and unlit paint persist across a camera move.
float2 grassNormalXY(uint base,uint flags) {
    uint bits=((base>>24)&127u)|((flags>>29)<<7);
    return (float2(bits&31u,bits>>5)-16.)/(15.*1.41421356);
}
float3 grassLight(uint base,uint flags) {
    float2 xy=grassNormalXY(base,flags);
    float3 n=float3(xy,sqrt(saturate(1-dot(xy,xy))));
    return saturate(Ambient.xyz
        +Diffuse[0].xyz*saturate(dot(n,LightDir[0].xyz))
        +Diffuse[1].xyz*saturate(dot(n,LightDir[1].xyz))
        +Diffuse[2].xyz*saturate(dot(n,LightDir[2].xyz)));
}
// Sample both rectangles at the same world root even when the moving
// group changes bounds. An empty snapshot blends to undisturbed wind.
float4 bendAt(float2 root,float4 rect,float2 size) {
    float2 cell=(root-rect.xy)*rect.z;
    if(any(cell<.5) || any(cell>size-.5)) return 0;
    cell.y+=rect.w;
    float4 m=Imprint.SampleLevel(Linear,cell*float2(1./544,Marks.w),0);
    return float4((m.rg*255-128)/127,m.ba);
}
float4 unitBend(float2 root) {
    if(Bends[0].w+Bends[1].w==0) return 0;
    return lerp(bendAt(root,Bends[0],BendSizes.xy),bendAt(root,Bends[1],BendSizes.zw),Detail.z);
}
// Sample the gust at the root, so every vertex of a clump and both
// representations of the field bend together. Unit pressure takes priority.
float4 meadowWind(float2 root,float4 ambient,float give) {
    float2 v=Breeze.xy, perp=float2(-v.y,v.x);
    float along=dot(v,root), crosswind=dot(perp,root);
    float ridge=sin(.031*along+.089*crosswind+1.5*sin(.057*crosswind));
    float crest=sin(Breeze.z-.049*along+.47*ridge+.74*sin(.105*crosswind));
    float ripple=sin(2.*Breeze.z-.078*along+.048*crosswind);
    float flex=.135+.092*ridge+(.068+.18*min(.4,Breeze.w))*crest+.028*ripple;
    // The small local waves should settle too. At the usual script
    // intensity (.055 radians) they already have their full range.
    float rippleWeight=saturate(Breeze.w*20.);
    float2 bend=ambient.xy*(1.+.18*give)+give*rippleWeight*(flex*v+.043*perp*ridge);
    float z=sqrt(max(.55,1.-dot(bend,bend)))-1.;
    return float4(bend,z,ambient.w+give*rippleWeight*(.026*crest+.008*ripple));
}
float4 grassSway(float4 m,float4 wind) {
    // Vertical shortening for the .56 and .80 horizontal tilts.
    float drop=.171507*(m.a-m.b)+.4*m.b;
    return wind*(1-m.a)+float4(m.xy,-drop,0);
}
#endif
#endif
#if defined(WINTER) || defined(GAME_VEGETATION)
// A thin layer buries the bases of blades. The same world-space root drives
// the tracks and soot for both the expanded and instanced topologies.
void frost(float height,inout float3 p,inout float3 colour) {
    float luma=dot(colour,float3(.26,.58,.16));
    float tips=smoothstep(.08,1.9,height);
    p.z-=height*.51;
    float3 dry=lerp(float3(.30,.315,.295),float3(.64,.625,.50),luma);
    colour=lerp(dry,float3(.85,.92,1.)*(.86+.29*luma),.60+.36*tips);
}
#endif
float4 sheet(float2 world) { return float4((world+Marks.x)*Marks.y,Marks.zw); }
#ifdef SURFACE_VERTEX
void press(float4 mask,float height,inout float3 p,inout float3 colour) {
    float load=saturate(max(length(mask.xy),mask.z));
    p.xy+=mask.xy*height*.85;
    p.z-=load*height*.94+(mask.w>.86?8:0);
    colour=lerp(colour,float3(.085,.058,.033),saturate(mask.z*1.27));
    // Tiny hot stalks stay visible against the ash without lighting the entire stamp.
    float glow=mask.w*mask.w*smoothstep(.63,.93,mask.z);
    colour+=float3(.58,.144,.019)*glow;
}
#ifndef GAME_VEGETATION
void press(float2 root,float height,inout float3 p,inout float3 colour) {
    float4 scar;
    press(impression(sheet(root),scar),height,p,colour);
}
#else
// Fold living plants during exposure. A muted straw colour distinguishes
// toxin damage from black ash. Gamma leaves a stronger purple-brown tint.
float wiltPlant(float3 root,inout float3 p,inout float3 colour) {
    if(LightDir[0].w<=0) return 0;
    float2 cell=clamp(sheet(root.xy).xy,.5,float2(Detail.y,Marks.z)-.5);
    cell.y+=LightDir[0].w;
    float3 dose=Imprint.SampleLevel(Linear,cell*float2(1./544,Marks.w),0).rgb;
    float load=max(max(dose.r*.68,dose.g*.8),dose.b);
    float height=max(0.,p.z-root.z);
    p.z-=height*load*.58;
    p.xy+=float2(.32,-.12)*height*load;
    float value=dot(colour,float3(.26,.6,.14));
    float3 dry=lerp(float3(1.22,1.,.44),float3(1.01,.71,.66),dose.g);
    dry=lerp(dry,float3(.96,.49,.76),dose.b);
    colour=lerp(colour,dry*(.04+.83*value),load);
    return load;
}
// All vertices of a burned plant collapse to its root. Only the broken
// fringe retains short stubble, with neither sway nor moving highlights.
void charPlant(float burn,float3 root,inout float3 p,inout float3 colour) {
    p=lerp(p,root,smoothstep(0.,.62,burn));
    colour=lerp(colour,float3(.054,.043,.036),smoothstep(0.,.16,burn));
}
#endif
#endif
struct Input {
    [[vk::location(0)]] float3 p:POSITION;
    [[vk::location(1)]] float3 a:NORMAL;
    [[vk::location(2)]] float4 c:COLOR0;
    [[vk::location(3)]] float2 t:TEXCOORD0;
};
float4 project(float3 p) {
#ifdef GAME_VEGETATION
    float4 q=float4(p,1);
    return float4(dot(q,Eye),dot(q,Right),dot(q,Up),dot(q,Forward));
#else
    float3 d=p-Eye.xyz;
    float z=dot(d,Forward.xyz);
    return float4(dot(d,Right.xyz),dot(d,Up.xyz),z*1.0001-1,z);
#endif
}
struct UVOut {
    float4 p:SV_Position;
    [[vk::location(0)]] float2 uv:TEXCOORD0;
    [[vk::location(1)]] float4 c:COLOR0;
};
UVOut swayingBlade(float3 p,float3 colour,float height,float facing,float tip,float4 sway,float2 uv) {
    UVOut o;
    o.p=project(p+height*sway.xyz);
    o.uv=uv;
    float gleam=saturate(.39+.82*facing+1.85*sway.w);
    float detail=1-.5*saturate((o.p.w-78)/175);
    o.c=float4(colour*(1+Params.x*detail*(.44*facing+.18*tip*gleam*gleam)),1);
    return o;
}
)";

constexpr char instanced[]=R"(
#ifdef GAME_VEGETATION
StructuredBuffer<uint4> Plants : register(t3,space0);
#elif defined(SURFACE_VERTEX)
StructuredBuffer<uint4> Plants : register(t1,space0);
#else
StructuredBuffer<uint4> Plants : register(t0,space0);
#endif
static const float tau=6.28318530718;
uint hashSite(uint seed,uint salt) {
    uint h=seed^(salt*0xcb1ab31fu);
    h^=h>>16; h*=0x7feb352du; h^=h>>15; h*=0x846ca68bu;
    return h^(h>>16);
}
float unit(uint value) { return (value>>8)*(1./16777216.); }
float rnd(uint seed,uint salt) { return unit(hashSite(seed,salt)); }
float3 rgb(uint c) { return float3(c&255u,(c>>8)&255u,(c>>16)&255u)/255.; }
float2 direction(float a) { float s,c; sincos(a,s,c); return float2(c,s); }
float2 perpendicular(float2 d) { return float2(-d.y,d.x); }
static const float widths[6]={1,1.75,1.07,.90,.83,.86};
static const float leans[6]={1,1.45,.80,1.10,.64,1.33};
static const float3 petals[4]={float3(1,.97,.83),float3(1,.73,.13),float3(.77,.63,.98),float3(1,.96,.89)};

#ifdef GAME_VEGETATION
UVOut main([[vk::location(0)]] uint vertex:TEXCOORD0,uint instance:SV_InstanceID) {
#else
UVOut main(uint vertex:SV_VertexID,uint instance:SV_InstanceID) {
#endif
    uint slot=(uint(Detail.x)+instance)*2;
    float4 anchor=asfloat(Plants[slot]);
    uint4 material=Plants[slot+1];
    uint seed=material.z,flags=material.w,kind=flags&7u;
#ifdef GAME_VEGETATION
    // See planting::GrassForm and Grass::bladeFlags.
    uint form=(flags>>9)&7u;
    float stretch=((flags>>12)&15u)/15.;
    bool meadow=form==1, fine=form==2, bloom=form==4, dormant=form==5;
    bool seeded=form==3 || dormant, crop=form==6;
#endif
    float2 leaf=0; // Neutral texel for stalks.
    float3 p=anchor.xyz, col;
    float facing=0,tip=0,shade=1;
    float ao=((flags>>17)&255u)/255.;
#ifdef CROP_LEAVES
    {
        // Match GrassArt::Crop::grow. Attach the veins to each leaf before
        // applying the vehicle, wind and damage transforms.
        uint k=vertex/8,part=vertex%8;
        float2 dir=direction(tau*(rnd(seed,36)+k*.382+.04*rnd(seed,41+k)));
        float lift=(k<4?.05:.70)+.25*rnd(seed,51+k);
        float h=anchor.w*(.86+.26*rnd(seed,61+k));
        float reach=h*(1.12-.72*lift);
        float w=h*(.31+.10*rnd(seed,71+k));
        float light=.82+.27*rnd(seed,91+k);
        float3 low=rgb(material.x),high=rgb(material.y);
        if(part==0) {
            leaf=0;
            col=low;
            shade=ao;
        } else if(part==7) {
            leaf=float2(0,1.16);
            p+=float3(dir*reach,h*(.42+.65*lift));
            col=high;
        } else {
            bool outer=part>3;
            float side=float((part-1)%3)-1.;
            leaf=float2(side,outer?.79:.35);
            p.xy+=dir*(reach*(outer?.78:.39))+perpendicular(dir)*(side*w*(outer?.83:1.));
            p.z+=h*((outer?.59+.29*lift:.41+.12*lift)+(side==0?.08:0.));
            col=lerp(low,high,outer?.91:.56)*(side==0?1.04:side<0?.91:1.);
        }
        uint tile=1+(seed+k)%3;
        leaf=.5*(float2(tile&1,tile>>1)+float2(.5,.08)+leaf*float2(.4,.72));
        col*=light*grassLight(material.x,flags);
        facing=(LightDir[0].z-dot(dir,LightDir[0].xy)*lift)*.52-.24;
    }
#else
    if (vertex<35) {
        uint k=vertex/5,part=vertex%5;
        float2 dir=direction(tau*(rnd(seed,36)+k*.382+.1*rnd(seed,41+k)));
        float h=anchor.w*(.50+.68*rnd(seed,51+k));
        float lean=(.14+.42*rnd(seed,81+k))*leans[kind];
        float w=(.10+.09*rnd(seed,71+k))*widths[kind];
#ifdef GAME_VEGETATION
        if(meadow) {w*=.49; lean*=.69; h*=.99+.11*stretch;}
        if(fine) {w*=.61; lean*=1.19;}
        if(seeded) {w*=.87; lean*=.76;}
        if(bloom) w*=.93;
#endif
        float side=(part==4?0:((part&1)?-1:1))*(part<2?1:.69);
        p.xy+=dir*(.33*rnd(seed,61+k)+h*lean*(part==4?1:part>=2?.23:0))
              +perpendicular(dir)*w*side;
        p.z+=h*(part==4?1:part>=2?.66:0);
        uint variant=hashSite(seed,91+k);
        col=lerp(rgb(material.x),rgb(material.y),part==4?1:part>=2?.69:0)*(.80+.34*unit(variant));
        if (part<2) shade=ao;
        // The low bits left over from brightness select and mirror one of
        // the two strips. Match GrassArt::Blade before any motion is applied.
        float across=16+32*(variant&1)+side*((variant&2)?-14.:14.);
        leaf=float2(across,56+56*(part==4?1:part>=2?.66:0))/256.;
#ifdef GAME_VEGETATION
        col*=grassLight(material.x,flags);
        facing=dot(normalize(float3(-dir,lean)),LightDir[0].xyz)-.26;
#else
        facing=dot(normalize(float3(-dir,lean)),float3(-.55,-.31,.78))-.26;
#endif
        tip=part==4?1:part>=2?.48:0;
    } else {
        float2 dir=direction(tau*rnd(seed,107));
        float h=anchor.w*(1.13+.33*rnd(seed,108));
        float3 side=float3(perpendicular(dir)*.047,0),delta=float3(dir*h*.2,h);
        float3 head=p+delta;
        uint value=hashSite(seed,109);
        float rand=unit(value);
        if(vertex<39) {
            if(vertex<37) {p+=side*(vertex==35?-1:1);col=float3(.31,.39,.095);shade=ao;}
            else {p=head+side*(vertex==37?.55:-.55);col=float3(.77,.71,.31);}
        } else if(kind==3) {
            float radius=.32+.19*rand;
            float2 petal=0;
#ifdef GAME_VEGETATION
            if(bloom) radius*=1.08;
#endif
            p=head+float3(0,0,radius*.18);
            col=float3(1,.73,.13);
            if(vertex!=39) {
                float2 rot=direction(tau*rand),a=direction(tau*((vertex-40)/3)/5.);
                float3 u=float3(rot,.34),v=float3(perpendicular(rot),-.25);
                uint part=(vertex-40)%3;
                petal=a*(part==0?.275:1)+perpendicular(a)*(part==0?-.2:part==1?.54:-.54);
                p=head+(u*petal.x+v*petal.y+float3(0,0,part==0?0:.15))*radius;
                col=petals[(value>>8)&3u];
                col=part==0 ? col*.74+float3(1,.68,.13)*.26 : col*(part==1?1:.93);
            }
            leaf=(float2(40,24)+17*petal)/256.;
        } else {
            float3 axis=normalize(delta);
            col=float3(.96,.84,.51);
            p=head+axis*.39+side*((2.4+1.65*rand)*(vertex==40?1:-1));
            if(vertex==39) {p=head;col=float3(.77,.71,.31);}
            if(vertex==41) {p=head+axis*(.83+.49*rand);col=float3(1,.93,.66);}
            float2 grain=float2(vertex==40?1:vertex==42?-1:0,vertex==39?0:vertex==41?1:.38);
            leaf=(float2(96,16)+float2(24,96)*grain)/256.;
        }
    }
#endif
    float stiff=kind==1||kind==2?.36:kind==5?.20:0;
#ifdef GAME_VEGETATION
    if((material.x>>31)==0) {
        if(dormant) {
            // Warm straw at the base, frost only at the exposed tips.
            float t=smoothstep(.18,2.4,p.z-anchor.z);
            float3 straw=lerp(float3(.398,.373,.308),float3(.85,.866,.868),t);
            col=lerp(col,straw,.58+.19*t);
            p.z-=max(0.,p.z-anchor.z)*.09;
        } else frost(p.z-anchor.z,p,col);
    }
    shade*=visibility(anchor.xy);
#else
    col=saturate(col*(((flags>>9)&255u)/192.));
#endif
#ifdef WINTER
    frost(p.z-anchor.z,p,col);
#endif
#ifdef GAME_VEGETATION
    float4 scar;
    float4 mask=impression(sheet(anchor.xy),scar);
    press(mask,p.z-anchor.z,p,col);
    stiff=max(stiff,wiltPlant(anchor.xyz,p,col));
    charPlant(scar.b,anchor.xyz,p,col);
    float4 sway=0;
    if(scar.b==0) {
        float give=meadow?.97:fine?.34:seeded?.78:bloom?.66:crop?.70:.23;
        float4 wind=Wind[(flags>>25)&15u]*(1-stiff);
        sway=grassSway(unitBend(anchor.xy),meadowWind(anchor.xy,wind,give*(1.-stiff)*(.78+.32*stretch)));
        sway=floodSway(floodBend(anchor.xyz,FloodRows[0],FloodRows[1]),sway);
    }
#else
#ifdef SURFACE_VERTEX
    press(anchor.xy,p.z-anchor.z,p,col);
#endif
    float4 sway=Wind[flags>>25]*(1-stiff);
#endif
    UVOut o=swayingBlade(p,col*shade,p.z-anchor.z,facing,tip,sway,leaf);
#ifdef GAME_VEGETATION
    o.c.a=(material.y>>24)/255.;
#endif
    return o;
}
)";

constexpr char bladeFragment[]=R"(
Texture2D<float4> Leaves:register(t0,space2);
SamplerState Linear:register(s0,space2);
float4 main([[vk::location(0)]] float2 uv:TEXCOORD0,[[vk::location(1)]] float4 c:COLOR0):SV_Target0 {
    float4 leaf=Leaves.Sample(Linear,uv);
    clip(leaf.a-.5);
    return float4(c.rgb*(1.45*leaf.rgb),c.a);
}
)";

// The same rooted field records drive every pass. The dense cutout keeps its
// depth until its individual fade has finished. Only the crossover needs all
// three representations, and no instance data changes as the camera moves.
constexpr char fieldInstance[]=R"(
StructuredBuffer<uint4> Plants:register(t3,space0);
struct FieldOut {
    float4 p:SV_Position;
    [[vk::location(0)]] float2 uv:TEXCOORD0;
    [[vk::location(1)]] float4 c:COLOR0;
    [[vk::location(2)]] nointerpolation float4 phase:TEXCOORD1; // opacity, wheat or cutout visibility, far cover, blooms
};
uint fieldHash(float2 root) {
    uint j=asuint(root.x)*1664525u+asuint(root.y)*1013904223u;
    j^=j>>13; j*=2246822519u; j^=j>>16;
    return j;
}
float fieldPhase(float2 root,float fade) {
    // The root stays fixed even when the tuft sways. Reversing the camera
    // retraces the same curve, instead of dropping every depth sample at once.
    uint j=fieldHash(root);
    float rank=(float(j&65535u)+.5)/65536.;
    float t=fade+.03*fade*(1.-fade);
    return smoothstep(max(0.,rank-.22),min(1.,rank+.22),t);
}
FieldOut main([[vk::location(0)]] uint vertex:TEXCOORD0,uint instance:SV_InstanceID) {
    uint slot=(uint(Detail.x)+instance)*2;
    float4 anchor=asfloat(Plants[slot]);
    uint4 a=Plants[slot+1];
    float side=vertex>=2?1.:-1.;
    float h=(vertex&1u)?anchor.w:0;
    float width=1.;
    uint style=(a.w>>12)&7u;
    float fade=Ambient.w;
    bool extra=(a.w&(1u<<15))!=0, dormant=(a.w&(1u<<24))!=0;
    bool snow=(a.x>>31)==0;
    float2 bend=0;
    float3 tonal=1.;
    FieldOut o=(FieldOut)0;
    float visible=1.-(a.w&255u)/255.;
#ifdef FIELD_GROUND
    // Tint footprints overlap many neighbours. Sample a fixed fraction of
    // the roots with proportionally stronger opacity. Reserve the low hash
    // bits for the tuft fade so that its timing stays independent of tint.
    if(((fieldHash(anchor.xy)>>16)&3u)!=0u) {
        o.p=float4(0.,0.,-1.,1.);
        return o;
    }
#endif
#ifdef FIELD_FADING
    float phase=fieldPhase(anchor.xy,fade);
    if(phase>=1.) {
        o.p=float4(0.,0.,-1.,1.);
        return o;
    }
    h*=1.-.54*phase;
    o.phase.x=phase;
#elif defined(FIELD_GROUND) || defined(FIELD_DISTANT)
    bool wheat=style==4;
    float variation=fieldVariation(anchor.xy);
#ifdef FIELD_GROUND
    float amount=fade;
    o.phase.x=(wheat?.09:.052)*(.58+.75*variation)*.92*.7*fade*4.;
#else
    float amount=1.;
    float phase=fieldPhase(anchor.xy,fade);
    float opacity=(wheat?.27:.20)*(.75+.54*variation)*1.6;
    o.phase.x=opacity*lerp(fade,phase,.80);
    o.phase.y=wheat?1.:0.;
    if(dormant) o.phase.x*=.52;
#endif
    float3 gain=wheat?float3(1.09,1.04,.94):float3(1.03,1.04,.96);
    tonal=lerp(float3(1,1,1),gain*(.94+.12*variation),amount);
    width=lerp(1.,.84,amount);
    h*=lerp(1.,.77,amount);
#endif
    // Hold the fine companion stems between the larger stands while the
    // camera can still resolve them. Let their ground tint fade as before.
    if(extra) {
        float amountLeft=1.-smoothstep(.08,1.,fade);
#ifdef FIELD_DISTANT
        if(!snow && !dormant)
            amountLeft=lerp(amountLeft,1.-smoothstep(.70,1.,fade),Detail.w);
#endif
        h*=amountLeft;
        width*=amountLeft;
        o.phase.x*=amountLeft;
    }
    if(dormant) {
        h*=1.-.48*fade;
        width*=1.-.21*fade;
    }
    float4 scar;
    float4 mask=impression(sheet(anchor.xy),scar);
    float3 flow=floodBend(anchor.xyz,FloodRows[0],FloodRows[1]);
    float4 pressure=0;
    if(scar.b==0 && (h>0 || Detail.w>0)) pressure=unitBend(anchor.xy);
#if defined(FIELD_GROUND) || defined(FIELD_DISTANT)
    // The cutout and close blades never take this path. Keep dead, frosted
    // and flattened plants out of the moving highlights.
    if(Detail.w>0 && !extra && !dormant && !snow && scar.b==0) {
        float standing=1.-saturate(max(max(length(mask.xy),mask.z),pressure.a));
        float strength=Detail.w*standing*(1.-flow.z);
        float3 sun=float3(LightDir[0].xy,Params.x);
#ifdef FIELD_GROUND
        float tip=.46;
#else
        float tip=(vertex&1u) ? 1. : 0.;
#endif
        GrassField f=grassField(anchor.xy,style,(a.w>>9)&7u,variation,tip,Breeze,sun);
        tonal*=lerp(float3(1.,1.,1.),f.colour,strength);
#ifdef FIELD_GROUND
        o.phase.x=saturate(o.phase.x*(1.+strength*(2.6+.8*f.clump)));
        o.phase.z=strength*f.clump;
#else
        // Keep the existing, stable subset of roots. Only larger stands
        // and flower heads have to project above the surrounding grass.
        bend=strength*f.bend;
        width*=1.+strength*(.15+.13*f.clump);
        h*=1.+strength*(.13+.35*f.clump);
        // Establish the soft silhouette under the last few cutout tips.
        // At maximum zoom every tuft is already at its full opacity.
        o.phase.x=lerp(o.phase.x,opacity,.75*strength);
        o.phase.x=saturate(o.phase.x*(1.+strength*(.62+.32*f.clump)));
        o.phase.z=strength;
        o.phase.w=strength*f.bloom;
#endif
    }
#endif
    float2 delta=float2(int(a.y<<16)>>16,int(a.y)>>16)*(side/2048.)*width;
    float foot=anchor.z+side*asfloat(a.z)*width;
    float2 lean=Forward.xy/max(length(Forward.xy),.01);
    float3 p=float3(anchor.xy+delta*(1+Params.y)+lean*(h>0?Params.w*(1.-flow.z):0),foot+h);
    if(scar.b==0 && h>0) {
        float4 wind=Wind[(a.w>>25)&15u]*(1-((a.w>>16)&255u)/255.);
        float give=style==6?.96:style==7?.34:style==3?.65:style==4?.70:.23;
        wind=meadowWind(anchor.xy,wind,give*(1.-.83*fade));
#ifdef FIELD_DISTANT
        if(Detail.w>0) {
            wind.xy+=bend;
            wind.z=sqrt(max(.55,1.-dot(wind.xy,wind.xy)))-1.;
        }
#endif
        p+=floodSway(flow,grassSway(pressure,wind)).xyz*h;
    }
    float3 c=float3(a.x&255u,(a.x>>8)&255u,(a.x>>16)&255u)*(2./255.);
    c*=grassLight(a.x,a.w);
    if(snow && !dormant) frost(h,p,c);
    else if(snow) c=float3(.94,.87,.78);
    press(mask,p.z-foot,p,c);
    float wilt=wiltPlant(anchor.xyz,p,c);
    charPlant(scar.b,anchor.xyz,p,c);
    o.phase.zw*=1.-wilt;
#ifdef FIELD_DISTANT
    o.phase.xw*=visible;
#elif !defined(FIELD_GROUND)
    o.phase.y=visible;
#endif
#ifdef FIELD_GROUND
    // GrassNormal is halfway to vertical. Recover the local slope for a soft
    // ground footprint, bounding the gradient at steep edges.
    float2 plane=grassNormalXY(a.x,a.w);
    float d2=dot(plane,plane);
    float2 slope=-plane*2.*sqrt(max(.5,1.-d2))/max(.60,1.-2.*d2);
    // Trim the nearly transparent outer band without rescaling the falloff.
    o.uv=.88*float2(side,vertex&1u?1.:-1.);
    // Let the dense roots shade the ground away from the sun.
    float2 extent=o.uv*float2(6.4,5.9)-LightDir[0].xy*(1.8*Params.x*o.phase.z);
    o.p=project(anchor.xyz+float3(extent,dot(extent,slope)+.64));
    float3 body=style==1?float3(.205,.394,.14):style==2?float3(.342,.571,.192):
                style==3?float3(.355,.52,.15):style==4?float3(.58,.486,.149):float3(.69,.525,.242);
    if(style==6) body=float3(.286,.455,.152);
    if(style==7) body=float3(.286,.475,.167);
    o.phase.x*=1.-flow.z;
    if(dormant) o.phase.x*=.12;
    o.c=float4(c*body*tonal*visibility(anchor.xy),visible);
#else
    o.p=project(p);
    o.uv=(float2((a.w>>9)&7u,style)+float2(vertex>=2?.94:.06,h>0?.94:.06))*.125;
    o.c=float4(c*tonal*visibility(anchor.xy),snow?-Params.z:Params.z);
#endif
    return o;
}
)";
// The same leaf and branch mesh is reused at every site. Only a root,
// yaw, tint and size are streamed. The moving mask is sampled in world space.
constexpr char coverVertex[]=R"(
StructuredBuffer<uint4> Plants:register(t3,space0);
struct CoverOut {
    float4 p:SV_Position;
    [[vk::location(0)]] float2 uv:TEXCOORD0;
    [[vk::location(1)]] float3 colour:COLOR0;
    [[vk::location(2)]] nointerpolation float2 state:TEXCOORD1;
};
float3 orientCover(float3 p,float2 yaw,float2 axis,float2 fall) {
    float2 h=p.xy*yaw.x+float2(-p.y,p.x)*yaw.y;
    float along=dot(h,axis);
    return float3(h+axis*(along*(fall.y-1)+p.z*fall.x),p.z*fall.y-along*fall.x);
}
CoverOut main(Input i,uint instance:SV_InstanceID) {
    uint slot=(uint(Detail.x)+instance)*2;
    float4 root=asfloat(Plants[slot]);
    uint4 a=Plants[slot+1];
    float4 scar;
    float4 mask=impression(sheet(root.xy),scar);
    float load=length(mask.xy);
    float3 flow=floodBend(root.xyz,FloodRows[0],FloodRows[1]);
    if(flow.z>load) {
        mask.xy=flow.xy;
        load=flow.z;
    }
    float2 axis=mask.xy/max(.001,load),yaw,fall;
    sincos((a.z&255u)*.0245436926,yaw.y,yaw.x);
    sincos(saturate(load)*1.12,fall.x,fall.y);
    float3 n=orientCover(i.a,yaw,axis,fall);
    float variation=((a.z>>8)&255u)/255.;
    float3 local=i.p;
    float4 motion=0;
    if(scar.b==0) {
        motion=unitBend(root.xy)*(1-mask.z)*fall.y*(1.-flow.z);
        // orientCover rotates the whole mesh. Undo the planting yaw on the
        // weather bend so differently oriented shrubs lean downwind together.
        float2 wind=Wind[a.w>>25].xy;
        if(Params.w>0) wind=lerp(wind,float2(dot(wind,yaw),dot(wind,float2(-yaw.y,yaw.x))),Params.w);
        local.xy+=wind*local.z*local.z*.133*(1-mask.z)*fall.y*(1-motion.a)*(1.-flow.z);
    }
    float scale=root.w*(1-.47*saturate(load)-.25*mask.z);
    float3 branch=orientCover(local,yaw,axis,fall);
    if(motion.a>0) {
        // Unit travel is in world space, independent of the plant's yaw.
        float foot=motion.a-motion.b,vehicle=motion.b/max(.001,motion.a);
        if(Detail.w>0) {
            // Fern tips curl down, so use distance from the crown.
            float tip=saturate(dot(i.p,i.p)*2.4);
            branch.xy+=motion.xy*tip*lerp(.6,.95,vehicle);
            branch.z-=max(0,branch.z)*(.22*foot+.9*motion.b);
        } else {
            // The woody base stays planted. Taller, wider bushes resist
            // infantry and give less than small shrubs under a vehicle.
            float stiff=smoothstep(3.5,7.5,root.w);
            float flex=max(0,i.p.z)*saturate(i.p.z);
            float lean=lerp(lerp(.36,.09,stiff),lerp(.9,.44,stiff),vehicle);
            branch.xy+=motion.xy*flex*lean;
            branch.z-=flex*(lerp(.02,.002,stiff)*foot+lerp(.3,.065,stiff)*motion.b);
        }
    }
    float3 p=root.xyz+branch*scale;
    float3 col=i.c.rgb*lerp(float3(.77,.86,.84),float3(1.14,1.04,.91),variation);
    col*=.74+.31*saturate(local.z*1.12);
    float luma=dot(col,float3(.28,.59,.13));
    col=lerp(col,luma.xxx,.23)*float3(.99,.85,.78);
    if((a.x>>24)==0) {
        float upward=smoothstep(-.34,.64,n.z+.35*local.z);
        float snow=(i.c.a>.5?.26+.71*upward:.55*upward)*saturate(1-2.9*mask.z)*saturate(fall.y*1.7-.7);
        col=lerp(col,float3(.82,.9,.98),snow);
    }
    float key=dot(n,LightDir[0].xyz);
    float light=i.c.a>.5?.72+.50*key+.13*abs(key):.71+.47*key;
    float3 tint=float3(a.x&255u,(a.x>>8)&255u,(a.x>>16)&255u)/255.;
    col=lerp(col,float3(.082,.063,.052),saturate(mask.z*1.25))*max(.32,light);
    wiltPlant(root.xyz,p,col);
    charPlant(scar.b,root.xyz,p,col);
    CoverOut o;
    o.p=project(p);
    o.uv=i.t;
    o.colour=col*tint*visibility(root.xy);
    o.state=float2(max(mask.z,scar.b*3),i.c.a);
    return o;
}
)";
constexpr char coverFragment[]=R"(
Texture2D<float4> Atlas:register(t0,space2);
SamplerState Linear:register(s0,space2);
float4 main([[vk::location(0)]] float2 uv:TEXCOORD0,[[vk::location(1)]] float3 c:COLOR0,
            [[vk::location(2)]] nointerpolation float2 state:TEXCOORD1):SV_Target0 {
    float4 texel=Atlas.Sample(Linear,uv);
    if(state.y<.5) return float4(c*texel.rgb,1);
    clip(texel.a-.35);
    clip(.14+.64*texel.g-state.x);
    return float4(texel.rgb*c,1);
}
)";
constexpr char fieldFragment[]=R"(
#ifndef FIELD_GROUND
Texture2D<float4> Atlas:register(t0,space2);
SamplerState Linear:register(s0,space2);
#endif
float4 main([[vk::location(0)]] float2 uv:TEXCOORD0,[[vk::location(1)]] float4 c:COLOR0,
            [[vk::location(2)]] nointerpolation float4 phase:TEXCOORD1):SV_Target0 {
#ifdef FIELD_GROUND
    float w=saturate(1.-dot(uv,uv));
    return float4(c.rgb,c.a*phase.x*w*w);
#else
#ifdef FIELD_DISTANT
    // Soften subpixel cutouts without letting the neighbouring atlas tiles bleed in.
    float4 a=Atlas.SampleBias(Linear,uv,.09-.55*phase.z);
    float threshold=abs(c.w)-.065*.25;
    float2 local=frac(uv*8.);
    float inside=smoothstep(.055,.44,min(local.x,1.-local.x))*smoothstep(.055,.30,min(local.y,1.-local.y));
    a.a=lerp(a.a,max(a.a,(.38+.21*phase.y+.09*phase.z)*inside),.25+.23*phase.z);
    clip(a.a-max(.02,threshold-.25));
    float alpha=smoothstep(max(.02,threshold-.25),min(.999,threshold+.31),a.a)*phase.x;
#else
    float4 a=Atlas.Sample(Linear,uv);
#ifdef FIELD_FADING
    float coverage=(a.a-abs(c.w))/max(.01,1.-abs(c.w));
    float edge=coverage-1.01*phase.x;
    clip(edge);
    float alpha=phase.y*(1.-phase.x)*smoothstep(0.,max(.00001,.18*phase.x),edge);
#else
    clip(a.a-abs(c.w));
    float alpha=phase.y;
#endif
#endif
    float3 tint=c.w<0?float3(.95,.98,1.)*(.57+.59*dot(a.rgb,float3(.28,.59,.13))):a.rgb;
#ifdef FIELD_DISTANT
    // Restore petal colour only where the filtered tuft still covers the ground.
    float2 offset=(local-float2(.5,.68))*float2(4.,5.);
    float petal=phase.w*saturate(1.-dot(offset,offset));
    float3 flower=frac(uv.x*4.)<.5 ? float3(1.,.77,.24) : float3(1.,.89,.68);
    tint=lerp(tint,flower,.50*petal);
#endif
    return float4(c.rgb*tint,alpha);
#endif
}
)";
constexpr char markVertex[]=R"(
Texture2D<float4> Shroud:register(t0,space0);
SamplerState FogSampler:register(s0,space0);
struct MarkOut {
    float4 p:SV_Position;
    [[vk::location(0)]] float4 coords:TEXCOORD0;
    [[vk::location(1)]] float3 terrain:TEXCOORD1;
};
MarkOut main([[vk::location(0)]] float4 vertex:POSITION) {
    MarkOut o;
    o.p=project(vertex.xyz);
    o.coords=sheet(vertex.xy);
    // One signed material channel: snow above zero, submerged soil below.
    o.terrain=float3(saturate(vertex.w),Shroud.SampleLevel(FogSampler,(vertex.xy+Fog.xy)*Fog.zw,0).r,
                     saturate(-vertex.w));
    return o;
}
)";
constexpr char soil[]=R"(
float soilNoise(float2 p) {
    float2 c=floor(p),t=frac(p);
    t=t*t*(3.-2.*t);
    uint h=asuint((int)c.x)*0x8da6b343u+asuint((int)c.y)*0xd8163841u;
    uint4 a=h+uint4(0u,0x8da6b343u,0xd8163841u,0x65bceb84u);
    a=(a^(a>>16))*0x7feb352du;
    a=(a^(a>>15))*0x846ca68bu;
    float4 n=float4(a>>8)*(1./16777216.);
    return lerp(lerp(n.x,n.y,t.x),lerp(n.z,n.w,t.x),t.y);
}
#if defined(SURFACE_PIXEL) || defined(GROUND_IMPRESSIONS)
// Loose ash merges with exposed soil in uneven drifts. A low, oblique sun
// catches the far lip of the shallow impact bowl.
#ifdef GAME_VEGETATION
float4 falloutSoil(float2 world,float4 scar,float grain,float age) {
    // Blend the distance, not two unrelated sets of UVs. Sampling all
    // ash in world space also avoids a repeated pattern on adjacent hits.
    float2 p=world*.005;
    float r=1.-scar.a,soot=scar.b;
    float2 normal=scar.rg*2.-1.;
#else
float4 falloutSoil(float2 p,float grain,float soot,float age) {
    float r=length(p);
    float2 normal=p;
#endif
    float wide=soilNoise(p*7.3+19.2)-.5;
    float grit=soilNoise(p*41.3)-.5;
    float fines=soilNoise(p*152.)-.5;
#ifdef GAME_VEGETATION
    float streak=soilNoise(float2(p.x*51.+p.y*28.,p.y*19.-p.x*9.)+float2(wide,grit))-.5;
#else
    float2 ray=p/(.17+r)+float2(wide,grit)*.053;
    float streak=soilNoise(ray*40+p*11)-.5;
#endif
    float drift=soilNoise(p*17.+float2(grit,wide)*.68)-.5;
    float surface=wide*.40+drift*.31+grit*.23+fines*.19+streak*.14;
    float d=r+.23*surface;
    float core=1-smoothstep(.11,.43,d);
    float outer=smoothstep(.37,.97,d);
    float ridge=1-smoothstep(0.,.078,abs(d-.19));
    float sun=dot(normal/max(r,.06),float2(-.83,-.56));
#ifdef GAME_VEGETATION
    // Bare charcoal is visible all the way to the camera. Keep a narrow
    // dust lip without turning the middle of the blast into a white disc.
    float3 soil=lerp(float3(.094,.086,.083),float3(.205,.158,.12),outer);
    float3 ash=float3(.112,.107,.101)+.029*sun;
    float3 shade=lerp(soil,ash,core)+ridge*(.042-.061*sun);
    shade=shade*(.58+.42*grain+.21*soot+surface*1.24)
          +(.032*grit+.04*fines+.037*streak);
#else
    float3 coal=float3(.156,.131,.119);
    float3 soil=lerp(coal,float3(.306,.236,.168),outer);
    float3 ash=float3(.268,.254,.24)+.11*sun;
    float3 shade=lerp(soil,ash,core)+ridge*(.086-.112*sun);
    shade=shade*(.52+.55*grain+.32*soot+surface*1.7)
          +(.08*grit+.069*fines+.046*streak);
#endif
    // The front lights scattered fuel in the soil as the shock passes.
    // Age is zero for a cold scar, cleanup and the haze-only control.
    if(age>0.) {
        float advance=age-r*.74;
        float pulse=sin(age*3.3+wide*16.+grit*7.);
        float flash=1.-smoothstep(.8,4.8,advance);
        float fuel=saturate(.4+drift*1.35+grit*.73+streak*.51+pulse*.15);
        float heat=smoothstep(0.,.34,advance)*(1.-smoothstep(28.7,30.,age));
        float glow=(.085+.81*flash)*fuel+smoothstep(.55,.89,fuel)*(.22+.33*fines);
        shade+=float3(.87,.19,.016)*glow*heat*(1.-smoothstep(.76,1.,r));
    }
    float rim=1.-smoothstep(.76,1.,r+.24*wide+.18*streak+.09*drift);
    return float4(shade,.43+.57*rim);
}
#endif
)";
constexpr char markFragment[]=R"(
cbuffer Radiation:register(b0,space3) {
    float4 Zones[8]; // Centre in sheet units, reciprocal radius and age of live fallout only.
};
float grain(float2 p) {
    float3 q=frac(float3(p.xyx)*float3(.1031,.11369,.13787));
    q+=dot(q,q.yzx+19.19);
    return frac((q.x+q.y)*q.z);
}
float4 main([[vk::location(0)]] float4 coords:TEXCOORD0,[[vk::location(1)]] float3 terrain:TEXCOORD1):SV_Target0 {
    float4 permanent;
    float4 mask=impression(coords,permanent);
    float compact=saturate(length(mask.xy));
    float snow=terrain.x,light=terrain.y;
    float2 world=coords.xy*40;
    // Dampen fine detail as it shrinks below one pixel. The same grain stays
    // on each patch as the camera pans and across unrelated atlas pages.
    float pixel=max(length(ddx(world)),length(ddy(world)));
    float grit=(grain(floor(world*1.4))-.5)*(1-smoothstep(.35,1.2,pixel));
    float broken=(grain(floor(world*.48))-.5)*(1-smoothstep(1.,3.,pixel));
    // A tire leaves compressed powder, not a strip of melted soil. Areas
    // exposed to heat darken unevenly, retaining the underlying terrain detail.
    float melt=smoothstep(.14,.60,mask.z*(1+.34*broken+.48*grit));
    float ash=mask.z*lerp(.69,.77,snow)+snow*.14*melt;
    float trench=compact*lerp(.08,.20,snow);
    float opacity=(ash+trench*(1-ash))*(1+.25*grit+.16*broken);
    float3 powder=float3(.20,.235,.29);
    float3 earth=float3(.138,.106,.084)*(.84+.46*grit+.35*broken);
    float3 tint=lerp(earth*.59,lerp(powder,earth,melt),snow);
    opacity=min(.86,opacity);
    if(permanent.b>0) {
        float age=0;
        [loop] for(int i=0;i<8 && Zones[i].z>0;i++) {
            float2 offset=(world-Zones[i].xy)*Zones[i].z;
            if(dot(offset,offset)<1) age=Zones[i].w;
        }
        float detail=(soilNoise(world*2.4)-.5)*(1-smoothstep(.18,.55,pixel));
        float4 scar=falloutSoil(world,permanent,.5+detail,terrain.z>0 ? 0 : age);
        // Dark silt lies on the bottom before refraction. Keep some of the
        // original sand or gravel visible and never light it like hot ash.
        scar.rgb=lerp(scar.rgb,scar.rgb*float3(.71,.91,1.04)+float3(.018,.035,.04),terrain.z);
        scar.a*=1.-.19*terrain.z;
        float damage=smoothstep(0.,.76,permanent.b*(1+.24*grit+.16*broken));
        tint=lerp(tint,scar.rgb,damage);
        opacity=lerp(opacity,scar.a,damage);
    }
    return float4(tint*light,opacity*smoothstep(.015,.32,light));
}
)";
} // namespace veg::shader
