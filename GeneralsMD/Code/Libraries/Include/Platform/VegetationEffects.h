#pragma once
#include "Platform/WeaponMark.h"

#include <algorithm>
#include <cmath>
#include <string_view>

// A cosmetic description. Never retain a weapon, template, or object across
// the logic/render boundary. All distances are in world units.
namespace VegetationEffects {
enum class Effect { Auto, Off, Blast, Heavy, Flame, Poison, Beta, Gamma, Radiation, BlueFlame };

inline bool flame(Effect e) { return e==Effect::Flame || e==Effect::BlueFlame; }

struct Rule {
    Effect effect=Effect::Auto;
    float radius=0, scar=-1, wave=-1;
};

struct Area {
    Effect family;
    float damage, radius, secondaryDamage=0, secondaryRadius=0;
    float force=0, shockRadius=0;

    float core() const { return damage>0 && radius>0 ? radius : 0; }
    float reach() const { return (std::max)(core(),secondaryDamage>0 ? secondaryRadius : 0.f); }
};

struct Hit {
    Effect effect=Effect::Off;
    float radius=0, scar=0, wave=0;
    WeaponMark::Kind kind=WeaponMark::Heavy;
    bool timedFlame=false; // Repeated damage from one live patch, not a fresh impact.

    // A fuel-air detonation can reach the ground from above it. Project the
    // sphere onto the ground, keeping the old tolerance for ground contacts.
    bool project(float altitude) {
        if (!std::isfinite(altitude) || altitude < -15.f || radius<=0) return false;
        if (altitude<=15.f) return true;
        if (flame(effect) || altitude>=radius) return false;
        const float ratio=altitude/radius;
        const float scale=std::sqrt(1.f-ratio*ratio);
        radius*=scale;
        wave*=scale;
        scar*=scale;
        if (scar<6.f) scar=0;
        return radius>=4;
    }
};

inline char fold(char c) { return c>='A' && c<='Z' ? char(c+('a'-'A')) : c; }
inline bool equal(std::string_view a,std::string_view b) {
    return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin(),
        [](char x,char y) { return fold(x)==fold(y); });
}

inline bool toxin(Effect e) {
    return e==Effect::Poison || e==Effect::Beta || e==Effect::Gamma;
}

// Tune the core from the damage *in that band*. A large weak outer ring
// must not turn a tiny high-damage warhead into a map-sized permanent scar.
inline Hit resolve(const Area& a,std::string_view name,const Rule& rule={}) {
    const float reach=a.reach();
    if (!(reach>0) || !std::isfinite(reach)) return {};
    const float core=a.core()>0 ? a.core() : reach;
    const float damage=a.core()>0 ? a.damage : a.secondaryDamage;
    if (!std::isfinite(damage)) return {};
    Effect e=rule.effect==Effect::Auto ? a.family : rule.effect;
    if (e==Effect::Blast && rule.effect==Effect::Auto) {
        // The delivery charge only disperses gas. The actual timed hazard
        // supplies the radius, palette and expiry independently.
        if (equal(name,"AnthraxBombWeapon") || equal(name,"AnthraxGammaBombWeapon")) e=Effect::Off;
        // Some bombs concentrate most of their damage in a small core,
        // surrounded by a second band that is itself destructive.
        else if (damage>=250 && (core>=45 || (core>=20 && a.secondaryRadius>=45 &&
                 a.secondaryDamage>=100))) e=Effect::Heavy;
        else if (reach<8 || damage<1) e=Effect::Off;
    }
    const float r=rule.radius>0 ? rule.radius : (std::min)(reach,300.f);
    Hit hit{e,r};
    if (flame(e)) {
        hit.kind=WeaponMark::Heat;
        // Use the damaging footprint, independent of the size of the flame art.
        // An explicit zero still leaves a temporary scorch that can recover.
        hit.scar=rule.scar>=0 ? rule.scar : (r>=4 ? (std::min)(r,96.f) : 0.f);
        return hit;
    }
    if (e!=Effect::Blast && e!=Effect::Heavy) return hit;

    const float body=rule.radius>0 ? r : (std::min)(core,r);
    const float strength=std::clamp((damage-250.f)/750.f,0.f,1.f);
    // An authored shock adds pressure independently of the size of the
    // blackened centre. Use the original INI force at every simulation rate.
    const float shock=a.force>0 && a.shockRadius>0
        ? a.shockRadius*(.55f+.45f*(std::min)(1.f,a.force/150.f)) : 0.f;
    const float outer=(std::min)(r*.6f,body*2.4f);
    hit.wave=body>=18.f ? (std::max)(body*(1.05f+.35f*strength),outer) : 0.f;
    hit.wave=(std::max)(hit.wave,shock);
    if (e==Effect::Heavy) {
        hit.scar=std::clamp(body*(.50f+.32f*strength),6.f,96.f);
        // Preserve existing saved SCUD palettes and crater proportions.
        // A renamed or entirely new missile still gets the generic reaction.
        if (equal(name,"ScudStormDamageWeapon")) hit.kind=WeaponMark::Scud;
        else if (equal(name,"ScudStormDamageWeaponUpgraded")) hit.kind=WeaponMark::Beta;
        else if (equal(name,"Chem_ScudStormDamageWeaponGamma")) hit.kind=WeaponMark::Gamma;
        else if (equal(name,"Demo_ScudStormDamageWeapon")) hit.kind=WeaponMark::Demolition;
        if (hit.kind!=WeaponMark::Heavy) {
            hit.scar=std::clamp(.9f*body,6.f,96.f);
            hit.wave=(std::max)(hit.scar*1.35f,shock);
        }
        if (hit.kind==WeaponMark::Demolition) hit.wave=(std::max)(hit.wave,hit.scar*1.6f);
    }
    hit.wave=rule.wave>=0 ? rule.wave : (std::min)(220.f,hit.wave);
    if (rule.scar>=0) hit.scar=rule.scar;
    return hit;
}
} // namespace VegetationEffects
