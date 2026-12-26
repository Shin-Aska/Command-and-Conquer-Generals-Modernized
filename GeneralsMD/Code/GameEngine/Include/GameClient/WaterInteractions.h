#pragma once
#include "Platform/VegetationEffects.h"
#include "Platform/WaterInteractions.h"

class Snapshot;
struct Coord3D;

namespace WaterInteractions {
bool enabled();
void reset();
Snapshot *snapshot();
bool empty();

// Call only at the client read barrier or in an after-tick callback.
void hit(const Coord3D &at,const VegetationEffects::Hit &hit,bool fallback=false);
void beginFields(int now);
void field(const Coord3D &at,const VegetationEffects::Hit &hit,int born,int expires,
           unsigned owner,bool underwater,float level);
void publish();
const Frame &published();
}
