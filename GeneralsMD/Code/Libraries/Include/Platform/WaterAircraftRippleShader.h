#pragma once

namespace WaterAircraftRipple {
// Projected mode 1 predates this transport and used UV0.y for material V.
// Mode 2 explicitly carries the final supported physical height in that lane.
// Mode 3 additionally carries local foam coverage in diffuse green. Fixed
// meshes use mode -1 to keep both material UVs and carry height in diffuse blue.
// The flood grid (-2) also carries this height when a wake crosses it (-3).
// Both stages use these markers even when no live aircraft packet remains.
inline const char *PhysicalSource()
{
    return R"HLSL(
bool waterAircraftMeshSurface()
{
    return OpticalParameters.w==-1.0 || OpticalParameters.w==-3.0;
}
bool waterRotorPhysicalSurface()
{
    return ((OpticalParameters.w==2.0 || OpticalParameters.w==3.0) && WaterParameters.y<0.5)
        || waterAircraftMeshSurface();
}
float waterRotorPhysicalFoam(float payload)
{
    bool coverage=(OpticalParameters.w==3.0 && WaterParameters.y<0.5) || waterAircraftMeshSurface();
    return coverage ? saturate(payload) : 0.0;
}
float waterRotorPhysicalHeight(float payload)
{
    return (OpticalParameters.w==2.0 || OpticalParameters.w==3.0) && WaterParameters.y<0.5 ? payload : 0.0;
}
// Limit only the additional signed offset. A zero field must never repair or
// flatten unrelated baseline waves when their own local support is tighter.
float waterRotorBoundedOffset(float height,float baseline,float low,float high)
{
    return clamp(height,min(0.0,low-baseline),max(0.0,high-baseline));
}
)HLSL";
}

inline const char *ShadingSource()
{
    return R"HLSL(
float rotorShoreClearance(float2 p)
{
    float2 uv=(p+TerrainParameters.xx+5.0)/max(TerrainParameters.y,1.0);
    return 100.0*Texture4.SampleLevel(Sampler4,uv,0).g;
}

// Walk between two water points. The 10-unit grid gives the distance to a dry
// vertex. Leave a margin for interpolation and diagonal error when skipping ahead.
float rotorWaterPath(float2 receiver,float2 source,float distance,float level,float sourceLevel,float shoreDistance)
{
    bool hasShore=OpticalParameters.z>0.5;
    if(!hasShore && TerrainParameters.w<0.5) return 1.0;
    float minStep=max(5.0,distance/32.0);
    float travel=hasShore ? max(minStep,shoreDistance*0.85-7.0) : minStep;
    float transmission=1.0;
    [loop] for(int i=0;i<32 && travel<distance;++i) {
        float t=travel/distance;
        float2 p=lerp(receiver,source,t);
        float clearance=hasShore ? rotorShoreClearance(p) : 0.0;
        if(hasShore) transmission=min(transmission,smoothstep(1.0,8.0,clearance));
        if(clearance<12.0 && TerrainParameters.w>0.5)
            transmission=min(transmission,smoothstep(0.0,1.5,lerp(level,sourceLevel,t)-terrainHeight(p)));
        if(transmission<=0.0) break;
        travel+=max(minStep,clearance*0.85-7.0);
    }
    return transmission;
}

static const float aircraftHoverSlopePerHeight=0.43;
// Use the receiver's existing, wind-scaled FFT slope. Apply the visible blend
// and local damping before resolving activity so calm and fallback water agree.
float rotorFftActivity(float2 incidentSlope,float fftInfluence)
{
    return smoothstep(0.025,0.24,length(incidentSlope)*saturate(fftInfluence));
}

float rotorOuterGain(float fftActivity)
{
    return lerp(1.0,0.18,fftActivity);
}

// One travelling wave train for the incident and reflected paths. The incident
// displacement controls phase on both paths so the crests agree at the bank.
// Signed slope along the final heading, signed height, and height envelope.
float3 rotorHoverWave(float2 incidentDelta,float distance,float2 heading,float2 dx,float2 dy,
    float time,float seed,float coreRadius,float radius,float innerStrength,float outerStrength,float outerGain)
{
    float phasePerPixel=30.0/coreRadius*max(abs(dot(dx,heading)),abs(dot(dy,heading)));
    float resolved=1.0-smoothstep(1.5,3.14,phasePerPixel);
    float coreQ=distance/coreRadius;
    float bend=sin(dot(incidentDelta,float2(0.042,0.028))-time*0.83+seed);
    float crossChop=cos(dot(incidentDelta,float2(-0.024,0.057))+time*1.17-seed);
    float phase=30.0*coreQ-21.0*time+seed+0.9*bend+0.55*crossChop;
    float exposure=smoothstep(-0.8,0.8,0.5*(bend+crossChop));
    float arc=resolved*(0.55+0.45*exposure);
    float core=innerStrength*(1.0-smoothstep(0.55,1.0,coreQ));
    // Keep the first crests legible beside the spray. Farther out, parts of each
    // crest fade sooner as the same two slow variations that bend the wave drift past.
    float reach=distance/radius;
    float outerArc=lerp(1.0,0.12+0.88*exposure*exposure,smoothstep(0.32,0.76,reach));
    // The short rotor waves lose coherence on the moving sea. Couple all three
    // signed outputs together, preserving phase and the near-source core slope.
    float outer=outerGain*0.67*outerStrength*smoothstep(0.34,0.70,coreQ)*(1.0-smoothstep(0.30,1.0,reach))*outerArc;
    float sine,cosine;
    sincos(phase,sine,cosine);
    return arc*float3(cosine*(core+aircraftHoverSlopePerHeight*outer),outer*sine,outer);
}

// Resolve the crest highlight from the superposed height. Opposite phases can
// flatten the surface. In-phase crests can brighten beyond a single crest.
float rotorCrestCoverage(float height,float envelope)
{
    if(envelope<=0.00001) return 0.0;
    float tip=smoothstep(0.42*envelope,0.97*envelope,height);
    return saturate(tip*clamp(height,envelope,1.7*envelope));
}

struct AircraftCrests {
    float height;
    float envelope;
    float strongestSingleCrest; // Only read by the interference diagnostic.
};

void aircraftAddCrest(inout AircraftCrests waves,float height,float envelope)
{
    waves.height+=height;
    waves.envelope=max(waves.envelope,envelope);
    waves.strongestSingleCrest=max(waves.strongestSingleCrest,rotorCrestCoverage(height,envelope));
}

// The flyover, moving rotor and impact profiles retain their signed slope for
// the surface normal. The interference view also reads their height and envelope.
float3 aircraftTravellingWave(float phase,float amplitude)
{
    float sine,cosine;
    sincos(phase,sine,cosine);
    return amplitude*float3(cosine,sine,1.0);
}

float3 aircraftImpactWave(float q,float age)
{
    float expansion=exp(-age*0.8);
    float front=0.08+0.76*(1.0-expansion);
    float crest=1.0-smoothstep(0.035,0.13,abs(q-front));
    float wake=0.22*(1.0-smoothstep(0.06,0.24,abs(q-(front-0.19))));
    float fade=1.0-smoothstep(2.8,4.0,age);
    float2 s,c;
    sincos(float2((q-front)*35.0,(q-front+0.19)*30.0),s,c);
    float slope=dot(float2(crest,wake),s);
    float height=-dot(float2(crest,wake),c);
    return fade*float3(slope,height,crest+wake);
}

// Mirror the receiver in the local bank. The length of this straight segment
// is the sum of the two wet legs. Confirm land at their common point: extending
// a bank's tangent past a sandbar tip would manufacture a return in open water.
float rotorBankReturn(float2 receiver,float2 source,float2 bankNormal,float bankDistance,
    float level,float sourceLevel,float radius,out float2 incidentDelta,out float2 heading,out float distance)
{
    float2 delta=receiver-source;
    incidentDelta=delta-2.0*bankDistance*bankNormal;
    distance=length(incidentDelta);
    heading=reflect(incidentDelta/max(distance,0.001),bankNormal);
    float incidence=dot(heading,bankNormal);
    if(distance>=radius || incidence<=0.12 || bankDistance-dot(delta,bankNormal)<=0.0) return 0.0;
    float returnLeg=bankDistance/incidence;
    float2 contact=receiver-heading*returnLeg;
    float contactLevel=lerp(level,sourceLevel,returnLeg/max(distance,0.001));
    float2 landProbe=contact-8.0*bankNormal;
    float land=TerrainParameters.w>0.5 ? smoothstep(-0.5,1.0,terrainHeight(landProbe)-contactLevel) : 0.0;
    if(OpticalParameters.z>0.5)
        land=max(land,1.0-smoothstep(1.0,7.0,rotorShoreClearance(landProbe)));
    if(land<=0.0) return 0.0;

    // Leave the last half grid cell to the contact test above. Checking both
    // legs keeps another tongue of land from reflecting a wave through a bend.
    float2 wetContact=contact+5.0*bankNormal;
    float visibility=rotorWaterPath(wetContact,source,length(source-wetContact),contactLevel,sourceLevel,0.0);
    if(visibility>0.0)
        visibility*=rotorWaterPath(wetContact,receiver,length(receiver-wetContact),contactLevel,level,0.0);
    return 0.52*land*visibility*smoothstep(0.12,0.70,incidence)*(1.0-smoothstep(26.0,64.0,bankDistance));
}
)HLSL";
}
}
