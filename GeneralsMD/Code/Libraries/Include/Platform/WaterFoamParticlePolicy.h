#pragma once
#include <cmath>

// Only the shipped surface-wake effects are replaced. Matching an arbitrary wave texture or
// every particle on a boat would also remove spray, weapons, smoke and mod-authored effects.
namespace WaterFoamParticlePolicy {
inline bool SameResource(const char *a,const char *b)
{
    if(!a || !b) return false;
    while(*a && *b) {
        const unsigned char ac=static_cast<unsigned char>(*a++),bc=static_cast<unsigned char>(*b++);
        const unsigned char lowerA=ac>='A' && ac<='Z' ? ac+('a'-'A') : ac;
        const unsigned char lowerB=bc>='A' && bc<='Z' ? bc+('a'-'A') : bc;
        if(lowerA!=lowerB) return false;
    }
    return *a==*b;
}
inline bool KnownSurfaceFoam(const char *name,const char *texture)
{
    return (SameResource(name,"AmphibWave") && SameResource(texture,"EXWave01.tga")) ||
        (SameResource(name,"AmphibWaveRest") && SameResource(texture,"EXShockWav.tga"));
}
enum class Vessel { Surface, Submerged, SurfaceShip, Carrier, Battleship, LandingCraft };
// The stock battleships and landing craft are ordinary VEHICLE objects.
// Do not promote other transports, arbitrary structures or mod replacements.
inline Vessel StockVessel(const char *objectTemplate)
{
    if(SameResource(objectTemplate,"AmphibiousTransport")) return Vessel::LandingCraft;
    if(SameResource(objectTemplate,"AmericaAircraftCarrier")) return Vessel::Carrier;
    if(SameResource(objectTemplate,"AmericaVehicleBattleShip") ||
        SameResource(objectTemplate,"AmericaVehicleBattleShipDemo") ||
        SameResource(objectTemplate,"AmericaVehicleBattleShipUSSBender")) return Vessel::Battleship;
    return Vessel::Surface;
}
inline Vessel VesselFor(bool redux,bool boat,bool stealthed,const char *objectTemplate,bool floatingVehicle=false)
{
    if(!boat) return Vessel::Surface;
    // Redux represents a dive with stealth while keeping the model at the surface.
    // Ordinary boats can also gain temporary stealth from other units.
    if(redux && stealthed && (SameResource(objectTemplate,"SovietVehicleAttackSub") ||
        SameResource(objectTemplate,"SovietVehicleMissileSub") ||
        SameResource(objectTemplate,"NODVehicleMissileSub") ||
        SameResource(objectTemplate,"BlkHndVehicleMissileSub"))) return Vessel::Submerged;
    // FloatUpdate already establishes a hull independently of its particles.
    // The draw pass still requires a matching, attached ripple and water contact.
    return floatingVehicle ? Vessel::SurfaceShip : Vessel::Surface;
}
// Optional attribution captures can also isolate the stock rings on other owners.
inline bool RippleDiagnosticEnabled(const char *value)
{
    return SameResource(value,"ripples");
}
inline bool BattleshipRipple(const char *name,const char *texture)
{
    return SameResource(name,"BattleShipWaterRipples") && SameResource(texture,"EXShockWav.tga");
}
inline bool ShipRipple(const char *name,const char *texture)
{
    return BattleshipRipple(name,texture) ||
        (SameResource(name,"AirCarrierWaterRipples") && SameResource(texture,"EXShockWav.tga"));
}
// Mods may describe a landing craft as a transport, or as a boat with
// passenger slots. A land vehicle that merely carries passengers isn't one.
inline Vessel HoverRole(bool waterOnly,bool amphibious,bool boat,bool transport,int passengerSlots)
{
    if(waterOnly && boat) return Vessel::Battleship;
    if(amphibious && (transport || (boat && passengerSlots>0))) return Vessel::LandingCraft;
    return Vessel::Surface;
}
inline bool MatchesHull(Vessel role,const char *name,const char *texture)
{
    if(role==Vessel::LandingCraft) return KnownSurfaceFoam(name,texture);
    return (role==Vessel::Battleship || role==Vessel::SurfaceShip) && BattleshipRipple(name,texture);
}
inline bool CarrierSurfaceWake(const char *name,const char *texture)
{
    return SameResource(texture,"EXWave01.tga") && (SameResource(name,"AirCarrierBowWake") ||
        SameResource(name,"AirCarrierSideWake") || SameResource(name,"AirCarrierPropWake"));
}
inline bool SuppressShipRipple(const char *name,const char *texture,bool diagnostic,
    bool ordinaryGroundParticle,bool attachedOwner,bool currentModernHull,
    bool mirrorPass,bool sameModernMirrorSurface,Vessel vessel=Vessel::Surface)
{
    if(!ordinaryGroundParticle || !attachedOwner || !(mirrorPass?sameModernMirrorSurface:currentModernHull))
        return false;
    if(vessel==Vessel::Carrier && CarrierSurfaceWake(name,texture)) return true;
    if(!ShipRipple(name,texture)) return false;
    if(diagnostic) return true;
    if(vessel==Vessel::Carrier) return SameResource(name,"AirCarrierWaterRipples");
    return MatchesHull(vessel,name,texture);
}
inline bool Replace(const char *name,const char *texture,bool ordinaryGroundParticle,
    bool attachedOwner,bool currentModernHull,bool mirrorPass)
{
    return ordinaryGroundParticle && attachedOwner && currentModernHull && !mirrorPass &&
        KnownSurfaceFoam(name,texture);
}
// Surface foam belongs to the reflecting interface itself. Drawing it into that
// interface's mirror duplicates it, even when the main view uses legacy particles.
inline bool SameMirrorSurface(bool activeModernMirror,bool visibleWetOwner,float ownerLevel,float mirrorLevel)
{
    return activeModernMirror && visibleWetOwner && std::isfinite(ownerLevel) &&
        std::isfinite(mirrorLevel) && std::abs(ownerLevel-mirrorLevel)<=0.1f;
}
inline bool ExcludeSelfReflection(const char *name,const char *texture,bool ordinaryGroundParticle,
    bool attachedOwner,bool sameModernMirrorSurface)
{
    return ordinaryGroundParticle && attachedOwner && sameModernMirrorSurface && KnownSurfaceFoam(name,texture);
}
}
