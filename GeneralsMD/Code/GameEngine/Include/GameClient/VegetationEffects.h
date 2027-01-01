#pragma once
#include "Platform/VegetationEffects.h"

class Object;
class Weapon;
class WeaponTemplate;

namespace VegetationEffects {
void load();
Hit detonation(const WeaponTemplate& weapon,Area area,const Object* source);
Hit fieldWeapon(const Weapon &gun,const Object &owner);
bool fieldHasEffect(const Object &owner,Effect effect);
} // namespace VegetationEffects
