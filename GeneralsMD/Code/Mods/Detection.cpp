// SPDX-License-Identifier: GPL-3.0-or-later
#include "Package.h"
#include <algorithm>
#include <initializer_list>
#include <string_view>

namespace Mods::Package {
namespace {
struct Family {
    ModFamily id;
    const char *title;
    std::initializer_list<std::string_view> names;
    std::initializer_list<const char *> objects; // relative to Data/INI/Object
};

// Prefer definitions specific to the conversion over shared game tables or
// borrowed models. These paths are the same in loose and archived releases.
const Family families[] = {
    {ModFamily::Contra, "Contra", {"contra", "contrax"},
        {"cyberneticgeneral.ini", "assaultgeneral.ini", "flamegeneral.ini", "flam_chinasystem.ini"}},
    {ModFamily::RA3, "RA3", {"ra3", "redalert3"},
        {"gc_alied_airport.ini", "gc_soviet_barracks.ini", "gc_soviet_boris.ini"}},
    {ModFamily::Reborn, "Reborn Omega", {"reborn", "rebornomega", "zerohourreborn"},
        {"reborn.ini", "buildingextentions.ini", "usavanilla.ini"}},
    {ModFamily::ShockWave, "ShockWave", {"shw", "shockwave"},
        {"armorgeneral.ini", "salvagegeneral.ini", "specialweaponsgeneral.ini"}},
    {ModFamily::RiseOfTheReds, "Rise of the Reds", {"rotr", "riseofthereds", "hanpatch"},
        {"europe/buildings/barracks.ini", "russia/buildings/commandbunker.ini", "countryflags.ini"}},
    {ModFamily::RedAlertRedux, "Red Alert Redux", {"ccrardx", "raredux", "redalertredux"},
        {"allied/alliedbuilding.ini", "soviet/sovietbuilding.ini", "miscraobjects/oremines.ini"}},
    {ModFamily::TiberianDawnRedux, "Tiberian Dawn Redux", {"cctdrdx", "tdredux", "tiberiandawnredux"},
        {"gdi/gdibuilding.ini", "nod/nodbuilding.ini", "misctdobjects/tiberiumfields.ini"}},
    {ModFamily::OperationFirestorm, "Operation Firestorm", {"ofs", "operationfirestorm"},
        {"fortressgeneral.ini", "secretweapongeneral.ini", "socomgeneral.ini"}},
    {ModFamily::ColdWarCrisis, "Cold War Crisis", {"cwc", "coldwarcrisis"},
        {"cold war crisis/usa/buildings/cwcusfortm2.ini", "cold war crisis/usa/buildings/cwcusfortmortar.ini",
         "cold war crisis/usa/buildings/cwcusforttow.ini", "cold war crisis/russia/infantry/cwcruinfassault.ini"}},
    {ModFamily::ZeroHourEnhanced, "Zero Hour Enhanced", {"zhe", "zerohourenhanced"},
        {"0generic/105mmantitankmissile.ini", "america/vehicles/strykericv.ini", "china/vehicles/macaque.ini"}},
    {ModFamily::Revolution, "Generals Revolution Project", {"revolution", "generalsrevolution"},
        {"revolutionhulk.ini", "revolutionprop.ini", "render effect/revolutioneffect.ini"}}
};

// Ignore load-order punctuation, numeric prefixes and separators between
// words. Keep word boundaries so, for example, "contraband" isn't "Contra".
bool named(std::string_view file, std::string_view name)
{
    const auto first = file.find_first_of("abcdefghijklmnopqrstuvwxyz");
    if (first == file.npos) return false;
    file.remove_prefix(first);
    for (char c : name) {
        while (!file.empty() && std::string_view(" _-.!").find(file.front()) != file.npos)
            file.remove_prefix(1);
        if (file.empty() || file.front() != c) return false;
        file.remove_prefix(1);
    }
    if (file.empty() || file.front() < 'a' || file.front() > 'z') return true;
    if (file.size() > 1 && file[0] == 'v' && file[1] >= '0' && file[1] <= '9') return true;
    for (std::string_view suffix : {"alpha", "beta", "ini", "art", "data", "japan"})
        if (file.substr(0,suffix.size()) == suffix) return true;
    return false;
}

struct Release {
    ModFamily family = ModFamily::Other;
    std::string title;
};

// Parse the mod's own Version:Format2 label. These are also useful for
// partial SHW and ROTR patches that carry no faction definitions.
Release versionedRelease(const std::string &label)
{
    const std::string lower = key(label);
    std::string_view value(lower);
    if (value.find("\"rotr 1.87 pb 2.0,") == 0)
        return {ModFamily::RiseOfTheReds,"Rise of the Reds 1.87 PB 2.0"};
    if (value.find("\"zh v%d.%02d, rotr 1.87 pb 2.0, hanpatch v33.1\"") == 0)
        return {ModFamily::RiseOfTheReds,"Rise of the Reds 1.87 PB 2.0 + Hanpatch 33.1"};
    for (std::string_view prefix : {"\"rise of the reds version ", "\"rise of the reds v"}) {
        if (value.substr(0,prefix.size()) != prefix) continue;
        value.remove_prefix(prefix.size());
        const auto version = value.substr(0,value.find_first_of(" ,\""));
        if (version.size() >= 3 && version.size() <= 16 && version.find('.') != version.npos &&
            version.front() != '.' && version.back() != '.' && version.find("..") == version.npos &&
            version.find_first_not_of("0123456789.") == version.npos)
            return {ModFamily::RiseOfTheReds,"Rise of the Reds "+std::string(version)};
        return {};
    }
    constexpr std::string_view prefix = "\"shockwave v";
    if (value.substr(0,prefix.size()) != prefix) return {};
    const auto end = value.find_first_of(",\"\r\n",prefix.size());
    if (end == value.npos || end-prefix.size() > 48 || end == prefix.size()) return {};
    const auto version = label.substr(prefix.size(),end-prefix.size());
    if (version.front() < '0' || version.front() > '9' || version.find('.') == version.npos) return {};
    if (!std::all_of(version.begin(),version.end(),[](unsigned char c) {
        return (c>='0' && c<='9') || (c>='A' && c<='Z') || (c>='a' && c<='z') || c=='.' || c==' ' || c=='-';
    })) return {};
    return {ModFamily::ShockWave,"ShockWave "+version};
}

// Only a known release or its own version line can supply a version number.
std::string releaseTitle(const Family &family, const std::set<std::string> &files, const Release &release)
{
    if (release.family == family.id) {
        const auto &version = release.title;
        if (version == "Rise of the Reds 1.87 PB 2.0" && files.count("!!!!!!!!!!rotrjapan3bpack3.big"))
            return version+" + EPA";
        return version;
    }
    switch (family.id) {
    case ModFamily::Contra:
        if (files.count("!!!!contra009final_patch3.big")) return "Contra 009 Final Patch 3";
        if (files.count("!contraxbeta2_ini.big")) return "Contra X Beta 2";
        break;
    case ModFamily::ShockWave:
        if (files.count("!shw_ini.gib")) return "ShockWave 1.201";
        break;
    case ModFamily::RiseOfTheReds:
        if (files.count("!!!!!!!!!hanpatch_v331_core.big")) return "Hanpatch 33.1";
        if (files.count("!!!!!!!!!!rotrjapan3bpack3.big")) return "Rise of the Reds + EPA";
        break;
    case ModFamily::RA3:
        if (files.count("!00_ra3_datafile_z0.big")) return "RA3 v1.0 Full";
        break;
    case ModFamily::ZeroHourEnhanced:
        if (files.count("!zhe8ini_99.big")) return "Zero Hour Enhanced 1.0.0";
        break;
    default: break;
    }
    return family.title;
}
} // namespace

void identifyMod(Mount &mount, const std::string &version)
{
    std::set<std::string> files;
    for (const auto &archive : mount.archives)
        files.insert(key(fs::path(archive).filename().u8string()));

    const auto release = versionedRelease(version);
    const Family *match = nullptr;
    for (const auto &family : families) {
        unsigned evidence = 0;
        for (const auto *object : family.objects)
            if (mount.contains(std::string("data/ini/object/")+object)) ++evidence;
        if (release.family == family.id) ++evidence;
        if (family.id == ModFamily::Revolution && evidence && mount.contains("data/ini/damagefx.ini") &&
            mount.contains("data/ini/object/weaponobjects.ini")) ++evidence;

        // A name needs independent evidence. Two distinct markers also
        // recognize repacks with arbitrary filenames and loose-only mods.
        if (!evidence) continue;
        if (evidence == 1 && !std::any_of(files.begin(),files.end(),[&](const auto &file) {
            return std::any_of(family.names.begin(),family.names.end(),[&](auto name) { return named(file,name); });
        })) continue;
        if (match) return; // conflicting families: never pick by directory order
        match = &family;
    }
    if (!match) return;
    mount.family = match->id;
    mount.reduxArt = match->id == ModFamily::RedAlertRedux || match->id == ModFamily::TiberianDawnRedux;
    mount.title = releaseTitle(*match,files,release);
}
} // namespace Mods::Package
