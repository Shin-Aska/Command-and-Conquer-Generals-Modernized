#include "GameClient/VegetationEffects.h"
#include "Platform/VegetationEffectsConfig.h"
#include "Platform/HazardCloudPolicy.h"
#include "Common/FileSystem.h"
#include "Common/file.h"
#include "Common/ThingTemplate.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/Object.h"
#include "GameLogic/Module/FireWeaponUpdate.h"

#include <cstdio>

namespace VegetationEffects {
namespace {
Rules rules;

Effect family(DamageType type) {
    switch (type) {
        case DAMAGE_EXPLOSION:
        case DAMAGE_AURORA_BOMB:
        case DAMAGE_LAND_MINE:
        case DAMAGE_JET_MISSILES:
        case DAMAGE_STEALTHJET_MISSILES:
        case DAMAGE_INFANTRY_MISSILE: return Effect::Blast;
        case DAMAGE_FLAME:
        case DAMAGE_MOLOTOV_COCKTAIL: return Effect::Flame;
        case DAMAGE_POISON: return Effect::Poison;
        case DAMAGE_RADIATION: return Effect::Radiation;
        default: return Effect::Auto;
    }
}
}

void load() {
    rules={};
    // The active mod's loose files and BIG members take the usual precedence.
    const char* path="Data\\INI\\VegetationEffects.ini";
    File* file=TheFileSystem->openFile(path,File::READ|File::BINARY);
    if (!file) return;
    const Int size=file->size();
    const bool bounded=size>=0 && size<=1024*1024;
    std::string text(bounded ? size : 0,'\0');
    const bool complete=bounded && (!size || file->read(text.data(),size)==size);
    file->close();
    std::string error;
    if (!complete || !parse(text,rules,error)) {
        std::fprintf(stderr,"VegetationEffects: %s: %s. Using automatic rules.\n",path,
            complete ? error.c_str() : "invalid file size or incomplete read");
    } else if (!rules.weapons.empty() || !rules.fields.empty()) {
        std::fprintf(stderr,"VegetationEffects: loaded %zu weapon and %zu field overrides\n",
            rules.weapons.size(),rules.fields.size());
    }
}

static Hit describe(const WeaponTemplate& weapon,Area area,const char* field) {
    if (!(weapon.getAntiMask()&WEAPON_ANTI_GROUND) ||
        !(weapon.getAffectsMask()&(WEAPON_AFFECTS_ALLIES|WEAPON_AFFECTS_ENEMIES|WEAPON_AFFECTS_NEUTRALS)))
        return {};
    area.family=family(weapon.getDamageType());
    // A damaging beam trail heats water for its actual lifetime. Its land
    // trail is handled by the launcher, including the spaces between pulses.
    const bool beam=field && weapon.getDamageType()==DAMAGE_PARTICLE_BEAM;
    if (beam) area.family=Effect::Flame;
    if (area.family==Effect::Auto && rules.weapons.empty() && (!field || rules.fields.empty())) return {};
    if (!field && rules.weapons.empty() && (toxin(area.family) || area.family==Effect::Radiation)) return {};
    const auto name=weapon.getName();
    const auto rule=rules.lookup(name.str(),field ? field : "");
    if (area.family==Effect::Auto && rule.effect==Effect::Auto) return {};
    if (field && rule.effect==Effect::Auto && area.family==Effect::Poison) {
        // Most mods preserve the death type when renaming the weapon and
        // its owner. Older fields can still use their original colour hint.
        if (weapon.getDeathType()==DEATH_POISONED_GAMMA) area.family=Effect::Gamma;
        else if (weapon.getDeathType()==DEATH_POISONED_BETA) area.family=Effect::Beta;
        else {
            const int palette=HazardCloudPolicy::paletteForOwner(field);
            if (palette==3) area.family=Effect::Gamma;
            else if (palette==2) area.family=Effect::Beta;
        }
    }
    // The two stock flame patches share damage and death types. Preserve
    // the upgrade's palette without requiring that name for other emitters.
    if (field && rule.effect==Effect::Auto && area.family==Effect::Flame &&
        (equal(field,"FireFieldUpgradedSmall") || equal(name.str(),"SmallFireFieldWeaponUpgraded")))
        area.family=Effect::BlueFlame;
    auto hit=resolve(area,name.str(),rule);
    if (beam && rule.effect==Effect::Auto) hit.kind=WeaponMark::Beam;
    // An unrecognised or tiny effect leaves the old art-driven fallback
    // available. An explicit opt-out must also suppress a matching FX blast.
    if (hit.effect==Effect::Off && rule.effect!=Effect::Off) return {};
    return hit;
}

Hit detonation(const WeaponTemplate& weapon,Area area,const Object* source) {
    // A timed emitter fires at its own position. Respect a Field opt-out
    // here too, so its periodic damage cannot keep scorching the same spot.
    const bool patch=source &&
        (source->isKindOf(KINDOF_CLEANUP_HAZARD) || source->isKindOf(KINDOF_NO_COLLIDE)) &&
        !source->isKindOf(KINDOF_PROJECTILE) && !source->isKindOf(KINDOF_AIRCRAFT);
    const auto name=patch && !rules.fields.empty() ? source->getTemplate()->getName() : AsciiString();
    auto hit=describe(weapon,area,!name.isEmpty() && rules.fields.find(name.str())!=rules.fields.end()
        ? name.str() : nullptr);
    if (patch && flame(hit.effect)) {
        // Water follows the live owner. Recording every FireWeaponUpdate
        // pulse would fill the impact history and boil after deletion.
        static const NameKeyType fire=NAMEKEY("FireWeaponUpdate"), life=NAMEKEY("LifetimeUpdate"),
            remove=NAMEKEY("DeletionUpdate");
        hit.timedFlame=source->findUpdateModule(fire) &&
            (source->findUpdateModule(life) || source->findUpdateModule(remove));
    }
    return hit;
}

Hit fieldWeapon(const Weapon &gun,const Object &owner) {
    const auto *weapon=gun.getTemplate();
    if(!weapon || weapon->getDamageType()==DAMAGE_HAZARD_CLEANUP || weapon->getProjectileTemplate()) return {};
    WeaponBonus bonus;
    gun.computeBonus(&owner,{},bonus);
    return describe(*weapon,{Effect::Auto,
        weapon->getPrimaryDamage(bonus),weapon->getPrimaryDamageRadius(bonus),
        weapon->getSecondaryDamage(bonus),weapon->getSecondaryDamageRadius(bonus)},owner.getTemplate()->getName().str());
}

// A field's art can be attached before its first damage pulse. Match its
// payload, including mod overrides, without firing it or assuming module order.
bool fieldHasEffect(const Object &owner,Effect effect) {
    static const NameKeyType fire=NAMEKEY("FireWeaponUpdate");
    for(auto **module=owner.getBehaviorModules();module && *module;++module) {
        if((*module)->getModuleNameKey()!=fire) continue;
        const auto *gun=static_cast<const FireWeaponUpdate *>(*module)->getFieldWeapon();
        if(!gun) continue;
        const auto hit=fieldWeapon(*gun,owner);
        if(hit.kind!=WeaponMark::Beam && (hit.effect==effect || (flame(effect) && flame(hit.effect)))) return true;
    }
    return false;
}
} // namespace VegetationEffects
