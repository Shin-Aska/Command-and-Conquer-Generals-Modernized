// SPDX-License-Identifier: GPL-3.0-or-later
#include "Package.h"
#include "sha256.h"
#include <fstream>
#include <string_view>
#include <utility>

namespace Mods::Package {
namespace {
// Match the two loose 3.00 files independently. A patch or a later release
// can replace either one while the other still needs its original fix.
std::string original(const Mount &mount, const char *name, size_t size, const char *digest)
{
    const auto file = mount.loose.find(name);
    if (file == mount.loose.end()) return {};
    std::ifstream input(fs::path(file->second),std::ios::binary|std::ios::ate);
    require(bool(input),"Cannot read Revolution INI.");
    if (input.tellg() != std::streamoff(size)) return {};
    const auto data = read(input,0,size);
    Sha256 sha;
    sha.Update(data.data(),data.size());
    unsigned char bytes[32];
    char hex[65];
    sha.Final(bytes);
    Sha256::Hex(bytes,hex);
    if (std::string_view(hex) != digest) return {};
    return {data.begin(),data.end()};
}
} // namespace

void adaptRevolution(Mount &mount)
{
    constexpr auto damage = "data/ini/damagefx.ini";
    constexpr auto weapons = "data/ini/object/weaponobjects.ini";
    auto fx = original(mount,damage,39565,"8910d2ded3f06ed29004d89e8b99ba7dd4eee166e5fc4604aca0df2f7fc82ffe");
    if (!fx.empty()) {
        // EXTRA_8 and EXTRA_3 are death types. Only the two no-effect
        // pairs in InfantryDamageFX and EEA_TankDamageFX misuse them.
        for (const char *type : {"EXTRA_8", "EXTRA_3"}) {
            for (const char *field : {"  MajorFX", "  MinorFX"}) {
                const auto pos = fx.find(std::string(field)+"           = "+type+" None\r\n");
                require(pos != fx.npos,"Unrecognized Revolution damage effects.");
                fx.insert(pos,1,';');
            }
        }
        mount.adapted.emplace(damage,std::move(fx));
    }

    auto objects = original(mount,weapons,720923,"200eefdb43326a0823862e051f4653157e8fe03e549adb48bbf4adafb6571d50");
    if (!objects.empty()) {
        // EUAlertDrone is a sound trigger. Its only state was commented
        // out, but preloading still constructs the draw module.
        constexpr std::string_view disabled =
            ";    ConditionState = NONE\r\n;      Model = EXCreSphere1\r\n;    End\r\n";
        const auto pos = objects.find(disabled,objects.find("Object EUAlertDrone\r\n"));
        require(pos != objects.npos,"Unrecognized Revolution alert drone.");
        objects.replace(pos,disabled.size(),"    ConditionState = NONE\r\n      Model = None\r\n    End\r\n");
        mount.adapted.emplace(weapons,std::move(objects));
    }
}
} // namespace Mods::Package
