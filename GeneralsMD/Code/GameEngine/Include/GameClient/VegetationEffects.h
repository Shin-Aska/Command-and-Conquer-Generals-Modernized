#pragma once
#include "Platform/VegetationEffects.h"

class Object;
class WeaponTemplate;

namespace VegetationEffects {
void load();
Hit detonation(const WeaponTemplate& weapon,Area area,const Object* source);
Hit fieldWeapon(const WeaponTemplate& weapon,Area area,const char* field);
} // namespace VegetationEffects
