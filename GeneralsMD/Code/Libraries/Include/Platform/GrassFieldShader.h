#pragma once

// The instanced and expanded field meshes use the same eight rows of the
// tuft atlas. Sample the resting root so panning and bending leave the
// patches, the taller stands and the flower colours fixed to the terrain.
static constexpr char GrassFieldShader[] = R"(
float fieldVariation(float2 root) {
    float band=.48+.23*sin(root.x*.046+root.y*.023)+.19*sin(root.y*.071-root.x*.017)
                  +.10*sin(root.x*.102-root.y*.083);
    float ribbon=smoothstep(.29,.82,band);
    float2 cell=root/float2(64.,49.)+4.38;
    float2 t=smoothstep(0.,1.,frac(cell));
    float4 key=dot(floor(cell),float2(1.9,45.35))+float4(0.,1.9,45.35,47.25);
    float4 broad=frac(sin(key)*13424.77);
    float drift=lerp(lerp(broad.x,broad.y,t.x),lerp(broad.z,broad.w,t.x),t.y);
    return smoothstep(.18,.77,drift*.77+.23*ribbon);
}

struct GrassField {
    float2 bend;
    float clump;
    float3 colour;
    float bloom;
};
GrassField grassField(float2 root, uint row, uint variant, float variation, float tip,
                      float4 breeze, float3 sun) {
    GrassField f;
    bool shortGrass=row==2 || row==7;
    bool grain=row==4 || (row==6 && variant>=4);
    bool dry=row==5;
    f.bloom=row==3 && variant>=4 ? 1. : 0.;
    float give=shortGrass?.42:row==0?.56:dry?.62:row==1?.74:1.;
    float tuft=.5+.28*sin(dot(root,float2(.152,.093)))+.22*sin(dot(root,float2(.045,-.214)));
    f.clump=max(f.bloom, give*smoothstep(.42,.78,.58*tuft+.42*variation));

    // A curling front and its trailing ripple travel along the map breeze.
    // Integer multiples of the sway phase keep the motion continuous at 2 pi.
    float2 axis=breeze.xy, across=float2(-axis.y,axis.x);
    float along=dot(root,axis), lateral=dot(root,across);
    float front=breeze.z-.042*along+1.18*sin(.047*lateral)+.52*sin(.084*lateral+.013*along);
    float wave=.72*sin(front)+.28*sin(2.*front+.048*lateral);
    float gust=wave*give*min(1.55,breeze.w*18.);
    f.bend=axis*(.16*gust);

    // Warm the ripe patches without turning dry stems or crops green.
    float3 green=lerp(float3(.82,.99,1.06),float3(1.18,1.06,.96),variation);
    float3 straw=lerp(float3(1.,.96,.98),float3(1.16,1.06,.93),variation);
    float3 pigment=grain || dry ? straw : row==0 ? float3(1.,1.04,.98) : green;

    // Light the windward tips and attenuate the roots under taller neighbours.
    // sun.xy points towards the light, sun.z is the live daylight strength.
    float facing=dot(axis,sun.xy);
    float sheen=gust*(.22+.14*facing)+.07*max(0.,gust)*abs(facing);
    float shade=lerp(.70-.13*f.clump,1.02+.15*sun.z,tip);
    f.colour=pigment*shade*(1.+sun.z*sheen);
    return f;
}
)";
