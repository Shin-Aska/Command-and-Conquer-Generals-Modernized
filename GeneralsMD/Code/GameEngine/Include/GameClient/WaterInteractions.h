#pragma once
#include "Platform/VegetationEffects.h"
#include "Platform/WaterInteractions.h"

class AsciiString;
class Snapshot;
class DamageInfo;
class Object;
class ParticleSystem;
class WeaponTemplate;
struct Coord3D;
namespace WaterFoamParticlePolicy { enum class Vessel; }

namespace WaterInteractions {
bool enabled();
void reset();
Snapshot *snapshot();
bool empty();

// Shared by the hull renderer and the death path for low-hover landing craft.
WaterFoamParticlePolicy::Vessel vesselRole(const Object &object);
unsigned takeWreckEmitterAge(unsigned drawable);
void resumeWreckEmitter(ParticleSystem &system,unsigned age);

// Logic entry points copy the object's dimensions and defer all client work.
void waterEntry(const Object &body,const Coord3D &from,const Coord3D &to,float downStep,
                const WeaponTemplate *weapon=nullptr,const Coord3D *path=nullptr,unsigned steps=0);
void beforeGroundImpact(const Object &body,float ground);
void damBreak(const Object &dam,bool fromSave=false);
void flooded(const Object &object);
bool floodedStructure(const Object *building,const DamageInfo *damage=nullptr);
void structureDeath(const Object &building,const DamageInfo &damage);
void structureDebris(unsigned source,const AsciiString &model);
void vesselDeath(const Object &ship);
void vesselWreck(const Object &parent,const Object &wreck);

// Call only at the client read barrier or in an after-tick callback.
bool damOutlet(ParticleSystem &system,const Coord3D &at,float level);
bool debrisSplash(const Coord3D &at);
// Link a projectile's visible blast to its crossing, then match the
// stationary fields it created using their producer ID at first attachment.
bool blastOrigin(unsigned source,const Coord3D &at,Coord3D &surface);
bool fieldOrigin(unsigned owner,const Coord3D &at,Coord3D &surface,float &depth);
void hit(const Coord3D &at,const VegetationEffects::Hit &hit,bool fallback=false);
void advanceUndrawnTick();
void beginFields(int now);
void field(const Coord3D &at,const VegetationEffects::Hit &hit,int born,int expires,
           unsigned owner,bool underwater,float level);
void publish();
const Frame &published();
}
