// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic packages run everywhere. ZH_MOD_FIXTURES opts into private, original
// downloads on a developer's machine. Never put game data in a test package.
#include "Common/ModManager.h"
#include "ZLib/zlib.h"
#include <cstdlib>
#ifdef _WIN32
#include "winsteam.h"
#endif
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>

using namespace Mods;
namespace {
void expect(bool value, const char *why)
{
    if (!value) throw std::runtime_error(why);
}
template<class F> void rejected(F run)
{
    try { run(); } catch (const std::exception &) { return; }
    throw std::runtime_error("Accepted an invalid import or selection.");
}
struct Temp {
    fs::path path;
    Temp() : path(fs::temp_directory_path()/("gm-mod-test-"+std::to_string(std::random_device{}())))
    {
        expect(fs::create_directory(path),"Temporary directory already exists.");
    }
    ~Temp() { std::error_code ec; fs::remove_all(path,ec); }
};
void put(const fs::path &path, const std::string &text)
{
    fs::create_directories(path.parent_path());
    std::ofstream out(path,std::ios::binary);
    out << text;
    out.close();
    expect(bool(out),"Cannot write test fixture.");
}
std::string get(const fs::path &path)
{
    std::ifstream in(path,std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in),{});
}
std::string big(const std::string &name, const std::string &data)
{
    std::string out="BIGF";
    auto be = [&](unsigned n) {
        for (int i=3; i>=0; --i) out.push_back(char(n>>(i*8)));
    };
    auto offset = unsigned(25+name.size());
    unsigned size = offset+unsigned(data.size());
    for (int i=0; i<4; ++i) out.push_back(char(size>>(i*8)));
    be(1); be(offset); be(offset); be(unsigned(data.size()));
    return out + name + '\0' + data;
}
// Single stored entry and the standard CRC-32 check vector.
std::string zip(const std::string &name)
{
    std::string out;
    auto word = [&](unsigned v, int n=2) {
        for (int i=0; i<n; ++i) out.push_back(char(v>>(i*8)));
    };
    auto metadata = [&]() {
        word(20); word(0); word(0); word(0); word(0); word(0xcbf43926,4);
        word(9,4); word(9,4); word(unsigned(name.size())); word(0);
    };
    word(0x04034b50,4); metadata(); out += name; out += "123456789";
    auto offset = unsigned(out.size());
    word(0x02014b50,4); word(20); metadata();
    word(0); word(0); word(0); word(0,4); word(0,4); out += name;
    auto size = unsigned(out.size())-offset;
    word(0x06054b50,4); word(0,4); word(1); word(1); word(size,4); word(offset,4); word(0);
    return out;
}
// Clickteam's file table is compressed separately from the stored payloads.
std::string clickteam(const std::string &extendedName, size_t prefix = 84)
{
    auto word = [](size_t n) {
        return std::string{char(n), char(n>>8), char(n>>16), char(n>>24)};
    };
    std::string table = word(4), payload;
    auto add = [&](unsigned flags, size_t header, const std::string &name, const std::string &data) {
        std::string record(header,'\0');
        record[8] = char(flags);
        record.replace(24,12,word(data.size()) + word(payload.size()) + word(data.size()+1));
        // Binary timestamps contain bytes that would be illegal in a path.
        if (header >= 64) record.replace(header-24,24,24,'\1');
        record += name + '\0';
        record.replace(0,4,word(record.size()));
        table += record;
        payload += '\0' + data;
    };
    add(0,40,"Uninstall.exe","unused");
    add(0x08,64,"Example.TDR",big("Data\\INI\\Example.ini","example"));
    add(0x8e,84,"DebugWindow.dll","unused");
    add(0x8e,prefix,extendedName,"loose");
    std::string packed(table.size()*2,'\0');
    uLongf size = packed.size();
    expect(compress(reinterpret_cast<Bytef *>(packed.data()), &size,
                    reinterpret_cast<const Bytef *>(table.data()), table.size()) == Z_OK,
           "Cannot compress Clickteam test table.");
    packed.resize(size);
    return "MZwww.clickteam.comwwgT00" + word(0x143a) + word(size+5) + word(table.size()) + '\1' +
           packed + word(0x7f7f) + word(payload.size()) + word(payload.size()) + payload;
}
void synthetic(const fs::path &root)
{
    Manager manager(root/"manager",root/"vanilla");
    auto input = root/"My mod";
    const std::string vanilla = "Resolution = 1024 768\nMap = Vanilla\n";
    put(root/"vanilla/Options.ini",vanilla);
    put(root/"vanilla/Save/Same.sav","vanilla");
    auto member = "Data\\INI\\Example.ini";
    put(input/"content/!b.gib",big(member,"b"));
    put(input/"content/!!a.big",big(member,"a"));
    put(input/"content/Data/INI/Example.ini","loose");
    put(input/"content/Data/Movies/Test.bik","movie");
    put(input/"content/Launcher.exe","not executable");
    put(input/"content/Data/bad.dll","not loadable");
    put(input/"content/Window/Menus/OptionsMenuClassic.wnd","protected");
    Progress p;
    auto mod = manager.importMod(input,p);
    expect(manager.read().selected.empty(),"Import changed the selection.");
    expect(manager.importMod(input,p).id==mod.id && manager.read().mods.size()==1,"Duplicate mod.");
    manager.select(mod.id);
    std::string active;
    auto mount = manager.launch(false,active);
    expect(active==mod.id && mount.archives.size()==2 && mount.entries==2 && mount.loose.size()==2,"Wrong files mounted.");
    expect(fs::path(mount.archives[0]).filename()=="!!a.big","Archive priority.");
    expect(get(mount.loose.at(key(member)))=="loose" && mount.members.count(key(member)),"Missing loose override.");
    expect(matches("example.ini","*.ini") && !matches("example.ini","*.bik"),"Glob matching.");
    auto profile = manager.profile(active);
    expect(get(profile/"Options.ini")=="Resolution = 1024 768\n","Imported gameplay settings.");
    put(profile/"Options.ini","different");
    put(profile/"Save/Same.sav","mod");
    put(profile/"Replays/Test.rep","replay");
    // Stale marker means that launch never reached the menu.
    rejected([&]{manager.launch(false,active);});
    expect(manager.read().selected.empty(),"Recovery did not reset the selection.");
    manager.select(mod.id);
    manager.launch(true,active);
    expect(active.empty() && manager.read().selected==mod.id,"Manual recovery changed persistent choice.");
    manager.launch(false,active);
    manager.ready();
    expect(get(profile/"Options.ini")=="different","Reseeded an existing profile.");
    manager.remove(mod.id,false,active);
    expect(fs::exists(manager.content(mod.id)),"Deleted a mounted mod.");
    manager.launch(false,active);
    expect(active.empty() && !fs::exists(manager.content(mod.id)) && get(profile/"Save/Same.sav")=="mod",
           "Deferred removal touched the profile.");
    auto again = manager.importMod(input,p);
    expect(again.id==mod.id && get(profile/"Replays/Test.rep")=="replay","Lost retained data.");
    manager.remove(again.id,true,{});
    expect(!fs::exists(profile) && get(root/"vanilla/Options.ini")==vanilla &&
           get(root/"vanilla/Save/Same.sav")=="vanilla" && get(input/"content/Data/INI/Example.ini")=="loose",
           "Cross-profile write or source deletion.");
    rejected([&]{manager.remove("",true,{});});
    rejected([&]{manager.select("../vanilla");});
    rejected([&]{manager.profile("../vanilla");});
    auto raw = root/"raw.big";
    put(raw,big(member,"data"));
    auto single = manager.importMod(raw,p);
    expect(fs::exists(manager.content(single.id)/"raw.big"),"Raw archive not copied.");
    manager.select(single.id);
    put(manager.content(single.id)/"raw.big",big(member,"edit"));
    rejected([&]{manager.launch(false,active);});
    expect(manager.read().selected.empty(),"Changed content failed to recover.");
    expect(manager.importMod(raw,p).id == single.id,"Repair changed the profile.");
    manager.select(single.id);
    manager.launch(false,active);
    manager.ready();
    put(manager.root()/"stage-123/dangling","cleanup");
    put(manager.root()/"stage-personal/file","keep");
    put(manager.root()/"Mods.ini","damaged");
    rejected([&]{manager.launch(false,active);});
    expect(active.empty() && manager.read().selected.empty() && manager.read().find(single.id) &&
           !fs::exists(manager.root()/"stage-123") && fs::exists(manager.root()/"stage-personal/file"),
           "Catalog or staging recovery failed.");
    fs::remove_all(manager.root()/"stage-personal");
    auto package = root/fs::u8path("Mod-\xc3\xb1.zip");
    auto plainZip = zip("Wrapper/DaTa/INI/Example.ini");
    put(package,plainZip);
    auto loose = manager.importMod(package,p);
    expect(get(manager.content(loose.id)/"DaTa/INI/Example.ini")=="123456789","Loose ZIP import.");
    plainZip[plainZip.find("123456789")] = 'X';
    put(package,plainZip);
    rejected([&]{manager.importMod(package,p);});
    put(manager.profile(loose.id)/"Save/Kept.sav","saved");
    put(package,zip("Wrapper/Data/INI/Update.ini"));
    auto update = manager.importMod(package,p,loose.id);
    expect(update.id==loose.id && update.digest!=loose.digest &&
           fs::exists(manager.content(loose.id)/"Data/INI/Update.ini") &&
           !fs::exists(manager.content(loose.id)/"DaTa/INI/Example.ini") &&
           get(manager.profile(loose.id)/"Save/Kept.sav")=="saved","Update replaced the profile.");
    auto backup = manager.root()/("backup-"+loose.id);
    fs::rename(manager.content(loose.id),backup);
    put(manager.content(loose.id)/"Data/INI/Update.ini","unfinished");
    manager.launch(false,active);
    expect(get(manager.content(loose.id)/"Data/INI/Update.ini")=="123456789" &&
           !fs::exists(backup),"Update recovery lost the previous version.");
    put(package,zip("Wrapper/DaTa/INI/Example.ini"));
    auto older = manager.importMod(package,p);
    expect(older.id != loose.id && older.digest == loose.digest,"Cannot install the older release separately.");
    put(package,zip("../Data/INI/Example.ini"));
    rejected([&]{manager.importMod(package,p);});
    put(package,zip("Data/CON.ini"));
    rejected([&]{manager.importMod(package,p);});
    put(raw,big("../escape","bad"));
    rejected([&]{manager.importMod(raw,p);});
    put(raw,"BIGF");
    rejected([&]{manager.importMod(raw,p);});
    put(root/"bad.zip","PK\003\004");
    rejected([&]{manager.importMod(root/"bad.zip",p);});
    put(root/"bad.exe","MZ??");
    rejected([&]{manager.importMod(root/"bad.exe",p);});
    auto installer = root/"example.exe";
    put(installer,clickteam("Data\\Loose.ini"));
    auto installed = manager.content(manager.importMod(installer,p).id);
    auto data = inspect(installed);
    expect(data.archives.size()==1 && data.members.count(key(member)) &&
           data.loose.size()==1 && get(installed/"Data/Loose.ini")=="loose" &&
           !fs::exists(installed/"DebugWindow.dll"),"Clickteam metadata or TDR import failed.");
    put(installer,clickteam("Data\\bad?.ini"));
    rejected([&]{manager.importMod(installer,p);});
    put(installer,clickteam("Data\\Loose.ini",64));
    rejected([&]{manager.importMod(installer,p);});
    p.cancel=true;
    rejected([&]{manager.importMod(input,p);});
    for (const auto &entry : fs::directory_iterator(manager.root()))
        expect(entry.path().filename().string().find("stage-")!=0,"Leaked staging files.");
    p.cancel=false;
    put(root/"steam/INIZH.big","retail");
    Manager unsafe(root/"steam/manager",root/"vanilla");
    rejected([&]{unsafe.importMod(input,p);});
    expect(!fs::exists(root/"steam/manager"),"Wrote to retail root.");
#ifndef _WIN32
    fs::create_directory_symlink(root/"vanilla",input/"content/link");
    rejected([&]{manager.importMod(input,p);});
#endif
}
void modArtwork(const fs::path &root)
{
    Manager manager(root/"artwork",root/"base");
    const auto input = root/"skin";
    put(input/"Data/Cursors/Pointer.ani","pointer");
    put(input/"UI.big",big("Data\\Cursors\\Scroll0.ani","scroll"));
    put(input/"Art.big",big("Art\\Textures\\SCSmShellUserInterface512_001.dds","atlas"));
    put(input/"Data/English/Art/Textures/Banner.tga","banner");
    Progress p;
    const auto mod = manager.importMod(input,p);
    manager.select(mod.id);
    std::string id;
    const auto mount = manager.launch(false,id);
    expect(mount.contains("data\\cursors\\POINTER.ANI") && mount.contains("Data/Cursors/Scroll0.ANI") &&
           !mount.contains("Data/Cursors/Scroll1.ani"),"Loose or archived cursor lookup failed.");
    expect(mount.hasTexture("SCSmShellUserInterface512_001.tga","German") &&
           mount.hasTexture("Banner.tga","english") && !mount.hasTexture("Banner.tga","German") &&
           !mount.hasTexture("GeneralsModernizedTitles.tga","English"),"Incorrect mod artwork lookup.");
    manager.ready();
}

// Minimal W3D chunks, independently serialized in the on-disk order. The
// model and package names intentionally have no connection to Redux.
std::string waterSurface(bool reordered = false, unsigned mapping = 0x120300)
{
    auto word = [](unsigned n) { return std::string{char(n),char(n>>8),char(n>>16),char(n>>24)}; };
    auto chunk = [&](unsigned type, const std::string &data, bool nested = false) {
        return word(type) + word(unsigned(data.size()) | (nested ? 0x80000000u : 0)) + data;
    };
    const auto zero = word(0), one = word(0x3f800000);
    std::string header(116,'\0');
    header.replace(0,4,word(0x40002));
    header.replace(8,10,"REFLECTION");
    header.replace(24,7,"OCEANFX");
    header.replace(40,8,word(2)+word(4));
    header.replace(88,8,one+one);
    auto mesh = chunk(0x1f,header) + chunk(2,zero+zero+zero+one+zero+zero+zero+one+zero+one+one+zero);
    mesh += chunk(0x28,word(3)+word(3)+word(2)+word(5));
    std::string materials, textures;
    for (unsigned flags : {0x120400u,mapping,0x30300u})
        materials += chunk(0x2b,chunk(0x2d,word(flags)+std::string(28,'\0')),true);
    for (std::string name : {"water06.tga","waterripples.TGA","WaterReflection2.DDS",
                             "watersurfacebubbles02.tga","skyreflect09.TGA"})
        textures += chunk(0x31,chunk(0x32,name+'\0'),true);
    mesh += chunk(0x2a,materials,true) + chunk(0x30,textures,true);
    auto stage = [&](unsigned id) { return chunk(0x48,chunk(0x49,word(id)),true); };
    const auto surface = chunk(0x38,chunk(0x39,word(0))+stage(0)+stage(1),true);
    const auto projected = chunk(0x38,chunk(0x39,word(1))+stage(2)+stage(3),true);
    const auto sky = chunk(0x38,chunk(0x39,word(2))+stage(4),true);
    return chunk(0,mesh+surface+(reordered ? sky+projected : projected+sky),true);
}

void reflectionEffects(const fs::path &root)
{
    const auto input = root/"reflection";
    const auto name = "Art\\W3D\\OceanFx.w3d";
    const auto data = waterSurface();
    put(input/"art.big",big(name,data));
    put(input/"later.big",big(name,"not the winning model"));
    const auto mod = inspect(input);
    const auto automatic = WaterRendering::Automatic;
    const auto off = WaterRendering::DisableReflections;
    const auto keep = WaterRendering::Preserve;
    const auto overlay = mod.waterModel("OceanFX");
    expect(!mod.reduxArt && overlay.layers == 3 && inspectWater(input).streaks == 2 &&
           !mod.waterModel("OceanFxHull").layers && !mod.waterModel(nullptr).layers,
           "Did not recognize a repackaged reflection surface by its materials.");
    expect(!overlay.hide(automatic,false) && overlay.hiddenPasses(automatic,false) == 2 &&
           overlay.hide(automatic,true),"Automatic must retain the Classic surface and sky passes.");
    for (bool modern : {false,true})
        expect(!overlay.hide(keep,modern) && !overlay.hiddenPasses(keep,modern) &&
               overlay.hide(off,modern) && !WaterOverlay{}.hide(off,modern),
               "Incorrect water setting for the selected style.");
    const auto loose = input/"Art/W3D/OceanFx.w3d";
    put(loose,waterSurface(true));
    expect(inspect(input).waterSummary().streaks == 4 && inspectWater(input).streaks == 4,
           "The loose model's bindings must determine which pass to skip.");
    put(loose,waterSurface(false,0x120400));
    const auto unknown = inspectWater(input);
    expect(unknown.layers == 3 && !unknown.streaks && !unknown.hide(automatic,true) && unknown.hide(off,false),
           "A different projection is opt-in only.");
    auto different = data;
    different.replace(different.find("WaterReflection2.DDS"),20,"WaterReflection2.xyz");
    put(loose,different);
    expect(!inspectWater(input).streaks,"A shared bubbles texture is not sufficient to hide a layer.");
    for (const auto &invalid : {data.substr(0,data.size()-1),data+data,std::string(9000,'a')}) {
        put(loose,invalid);
        expect(!inspectWater(input).layers && inspect(input).waterModels.empty(),
               "An invalid or compound model must not inherit the archived pass mask.");
    }
}

void reduxEffects(const fs::path &root)
{
    for (const std::string base : {"OCNWATRREF","waterreflect"})
        for (const std::string suffix : {"","_N","_S","_sn","_L","_Ln","_M","_MN","_b","_BN","_H","_HN"})
            expect(isReduxWaterOverlay((base+suffix).c_str()),"Missed a Redux reflection model.");
    for (auto model : {"","OCN","WATERREFLECT_","OCNWATRREF_X","WATERREFLECT_HULL","WATERREFLECT_NN",
                       "WATERREFLECT_HN1","Waterfall","OCNWATRREFLECTION","WATERRIPPLES"})
        expect(!isReduxWaterOverlay(model),"Unrelated model would be hidden.");
    expect(!isReduxWaterOverlay(nullptr) && !Mount{}.replaceWaterOverlays(true),"Affected Vanilla.");
    expect(isReduxCloudOverlay("BloomBox") && isReduxCloudOverlay("bLoOmBoX") &&
           !isReduxCloudOverlay(nullptr) && !Mount{}.replaceCloudOverlays(true),"Incorrect cloud match.");
    for (auto model : {"","Bloom","BLOOMBOX_D","BloomBoxCrate","WaterReflect","Cloud"})
        expect(!isReduxCloudOverlay(model),"Unrelated model would be hidden as a cloud.");
    for (const std::string base : {"OceanWaterReflectionPlane","WaterReflectionPlane"})
        for (const std::string suffix : {"","Small","Long","Medium","Big","Huge"})
            expect(isReduxWaterPlane((base+suffix).c_str()),"Missed a Redux water obstacle.");
    for (auto name : {"","WaterReflection","WaterReflectionPlaneBridge","OceanWaterReflectionPlaneLonger","OceanRock"})
        expect(!isReduxWaterPlane(name),"Skipped an unrelated water obstacle.");
    expect(!isReduxWaterPlane(nullptr),"Matched a missing template.");

    const auto user = root/"water-user";
    Manager library(user/"generals-modernized",user);
    Progress p;
    put(root/"RA/00_CCRARDXART.gib",big("Art\\W3D\\OCNWATRREF_H.w3d","ocean"));
    put(root/"TD/00_CCTDRDXART.tdr",big("Art\\W3D\\WATERREFLECT.w3d","lake"));
    put(root/"Other/Art.big",big("Art\\W3D\\OCNWATRREF_H.w3d","ocean"));
    const auto ra = library.importMod(root/"RA",p);
    const auto td = library.importMod(root/"TD",p,{},FilePriority::Mod,WaterRendering::Preserve);
    const auto other = library.importMod(root/"Other",p);
    const auto unrelated = inspect(library.content(other.id));
    expect(!unrelated.replaceWaterOverlays(true) && !unrelated.replaceCloudOverlays(true) &&
           !unrelated.suppressPropShadow("OCNWATRREF_H") &&
           !unrelated.suppressPropShadow("BloomBox") && !Mount{}.suppressPropShadow("BloomBox"),
           "Affected an unrelated archive or Vanilla.");
    expect(library.read().find(ra.id)->water == WaterRendering::Automatic &&
           library.importMod(root/"TD",p).water == WaterRendering::Preserve,"Water options leaked or reset.");
    library.select(td.id);
    std::string id;
    const auto kept = library.launch(false,id);
    library.ready();
    expect(kept.suppressPropShadow("BloomBox") && kept.suppressPropShadow("WATERREFLECT_H") &&
           !kept.replaceWaterOverlays(true) && kept.digest == td.digest,
           "Preserve changed the image policy or save identity.");
    expect(kept.replaceCloudOverlays(true) && !kept.replaceCloudOverlays(false),
           "A water-only catalog entry must default to automatic clouds.");
    const auto duplicate = library.importMod(root/"TD",p,{},{},{},CloudRendering::Preserve);
    expect(duplicate.id == td.id && duplicate.water == WaterRendering::Preserve &&
           library.read().find(td.id)->clouds == CloudRendering::Preserve,
           "Reimport failed to save clouds independently.");
    put(root/"TD/Data/INI/Extra.ini","update");
    const auto updated = library.importMod(root/"TD",p,td.id);
    expect(updated.water == WaterRendering::Preserve && updated.clouds == CloudRendering::Preserve,
           "Mod update reset rendering preferences.");
    library.select(ra.id);
#ifdef _WIN32
    _putenv_s("ZH_USER_DATA_DIR",user.string().c_str());
#else
    setenv("ZH_USER_DATA_DIR",user.c_str(),1);
#endif
    startup(user.string(),false);
    menuReady();
    expect(current().replaceWaterOverlays(true) && !current().replaceWaterOverlays(false),
           "Automatic must follow the active water renderer.");
    expect(current().replaceCloudOverlays(true) && !current().replaceCloudOverlays(false),
           "Automatic clouds must follow Modern graphics.");
    expect(current().suppressPropShadow("BLOOMBOX") && current().suppressPropShadow("OCNWATRREF_HN") &&
           !isReduxWaterOverlay("BLOOMBOX"),"Redux effect shadows must be independent of water visibility.");
    for (auto model : {"BloomBoxCrate","BLOOMBOX_D","WATERREFLECT_HULL","PMCnvsShd",""})
        expect(!current().suppressPropShadow(model),"Suppressed the shadow of an unrelated prop.");
    expect(!current().suppressPropShadow(nullptr),"Matched an unnamed model.");
    manager().select(ra.id,{},{},CloudRendering::Preserve);
    expect(current().replaceWaterOverlays(true) && !current().replaceCloudOverlays(true) &&
           current().digest == ra.digest && library.read().find(ra.id)->clouds == CloudRendering::Preserve &&
           library.read().find(ra.id)->water == WaterRendering::Automatic,
           "Live cloud preference changed water or save identity.");
    manager().select(ra.id,{},WaterRendering::Preserve,CloudRendering::Automatic);
    expect(!current().replaceWaterOverlays(true) && current().replaceCloudOverlays(true) && current().digest == ra.digest &&
           library.read().find(ra.id)->water == WaterRendering::Preserve,"Live water preference was lost.");
    manager().select(td.id,{},WaterRendering::Automatic);
    expect(!current().replaceWaterOverlays(true) && current().replaceCloudOverlays(true),
           "A pending mod selection affected the running mod.");
    startup(user.string(),false);
    menuReady();
    expect(current().replaceWaterOverlays(true) && !current().replaceCloudOverlays(true) &&
           current().digest == updated.digest,"TD Redux did not restore both settings on restart.");
    manager().select(td.id,{},WaterRendering::DisableReflections);
    expect(current().replaceWaterOverlays(false) && current().replaceWaterOverlays(true) &&
           !current().replaceCloudOverlays(true) && current().digest == updated.digest &&
           library.read().find(ra.id)->water == WaterRendering::Preserve,
           "Disabling reflections changed clouds, save identity or another mod.");
    const auto reimported = library.importMod(root/"TD",p);
    expect(reimported.water == WaterRendering::DisableReflections &&
           reimported.clouds == CloudRendering::Preserve,"Lost the new preference on reimport.");
    startup(user.string(),false);
    menuReady();
    expect(current().water == WaterRendering::DisableReflections && !current().replaceCloudOverlays(true),
           "Failed to reload custom reflection and cloud preferences together.");
}

void filePriority(const fs::path &root)
{
    const auto user = root/"priority-user";
    Manager library(user/"generals-modernized",user);
    const auto input = root/"priority-mod";
    put(input/"Data/INI/Mouse.ini","loose");
    put(input/"Data/Cursors/Extra.ani","extra");
    put(input/"RebornOmega_Data.pak",big("Data\\INI\\Mouse.ini","archived"));
    put(input/"Art.big",big("Art\\Textures\\Logo.dds","logo"));
    put(input/"Extra.big",big("Data\\INI\\Object\\Extra.ini","Object Extra\nEnd\n"));
    put(input/"Data/INI/Locomotor.ini","Locomotor ExtraLoco\nEnd\n");
    Progress progress;
    const auto mod = library.importMod(input,progress,{},FilePriority::Game);
    expect(mod.priority == FilePriority::Game && library.read().find(mod.id)->priority == FilePriority::Game,
           "Import did not remember game priority.");
    library.select(mod.id);
    std::string id;
    auto first = library.launch(false,id);
    library.ready();
    expect(first.priority == FilePriority::Game && first.digest != mod.digest &&
           library.read().find(id)->digest == mod.digest,"Priority changed content identity or reused a save stamp.");
    expect(library.importMod(input,progress).priority == FilePriority::Game,"Duplicate reset file priority.");
    library.importMod(input,progress,{},FilePriority::Mod);
    auto second = library.launch(false,id);
    library.ready();
    expect(second.priority == FilePriority::Mod && second.digest == mod.digest &&
           library.read().mods.size() == 1,"Duplicate import ignored a new priority or changed the profile.");

    const auto settings = library.root()/"Mods.ini";
    auto legacy = get(settings);
    legacy.erase(legacy.rfind(" mod"),4);
    put(settings,legacy);
    expect(library.read().find(id)->priority == FilePriority::Mod,"Legacy catalog lost mod overrides.");
    library.select(id,FilePriority::Game);
    put(input/"Data/Cursors/Extra.ani","updated");
    const auto updated = library.importMod(input,progress,id);
    expect(updated.priority == FilePriority::Game && updated.id == id, "Update lost file priority.");
    put(root/"other.big",big("Data\\INI\\Own.ini","other"));
    const auto other = library.importMod(root/"other.big",progress);
    expect(other.priority == FilePriority::Mod && library.read().find(id)->priority == FilePriority::Game,
           "File priority leaked between mods.");

    // Exercise the startup-only filter with a game index containing both a
    // loose/archived collision and a texture that exists only in an archive.
#ifdef _WIN32
    _putenv_s("ZH_USER_DATA_DIR",user.string().c_str());
#else
    setenv("ZH_USER_DATA_DIR",user.c_str(),1);
#endif
    startup(user.string(),false);
    expect(running() == id && current().contains("Data/INI/Mouse.ini") &&
           current().adapted.count("data/ini/mouse.ini"),"Test mod failed to start.");
    resolveFilePriority([](const char *path) {
        const std::string name(path);
        return name == "data/ini/mouse.ini" || name == "art/textures/logo.dds";
    });
    expect(!current().contains("Data/INI/Mouse.ini") && !current().adapted.count("data/ini/mouse.ini") &&
           !current().hasTexture("Logo.tga","English") && current().contains("Data/Cursors/Extra.ani") &&
           current().contains("Data/INI/Object/Extra.ini") && current().adapted.count("data/ini/object/extra.ini"),
           "Game priority kept an override or discarded a mod-only file.");
    menuReady();
    startup(user.string(),false);
    resolveFilePriority([](const char *path) { return std::string(path) == "data/ini/locomotor.ini"; });
    expect(!current().contains("Data/INI/Object/Extra.ini") && !current().adapted.count("data/ini/object/extra.ini") &&
           current().contains("Data/Cursors/Extra.ani"),"Mixed in objects that need the mod's locomotors.");
    menuReady();
    library.select(id,FilePriority::Mod);
    expect(current().priority == FilePriority::Game,"Changing the selection modified the running mount.");
    startup(user.string(),false);
    resolveFilePriority([](const char *) { return true; });
    expect(current().contains("Data/INI/Mouse.ini") && current().hasTexture("Logo.tga","English") &&
           current().digest == updated.digest, "Restoring mod overrides lost files or save compatibility.");
    menuReady();
}

void extendedCommands(const fs::path &root)
{
    Manager manager(root/"extended",root/"base");
    auto input = root/"Reborn";
    auto archive = input/"RebornOmega_Data.pak";
    auto commands = [](int number) {
        auto out = big("Data\\INI\\CommandSet.ini","CommandSet Test\n " + std::to_string(number) +
                       " = Command_Example\nEnd\n");
        out[3] = 'R';
        return out;
    };
    Progress progress;
    put(archive,commands(28));
    auto layout = "Window/Menus/SkirmishGameOptionsMenu.wnd";
    put(input/"interface.big",big(layout,"custom"));
    auto blocked = manager.importMod(input,progress);
    expect(blocked.blocker.find("28") != std::string::npos,"Allowed more than 27 commands.");
    rejected([&]{manager.select(blocked.id);});
    put(input/"Data/INI/CommandSet.ini","CommandSet Test\n 27 = Command_Last\nEnd\n");
    expect(inspect(input).blocker.empty(),"Lower priority archive overrode loose slots.");
    expect(inspect(input).members.count(key(layout)) &&
           !inspect(input,nullptr,true).members.count(key(layout)),
           "Reborn should use the native skirmish menu when launched.");
    put(input/"Data/INI/CommandSet.ini","CommandSet Test\n 28 = Command_Last\nEnd\n");
    put(archive,commands(27));
    expect(!inspect(input).blocker.empty(),"Loose command set bypassed the limit.");
    auto mod = manager.importMod(archive,progress);
    expect(mod.blocker.empty(),"Slot 27 was rejected.");
    auto catalog = get(manager.root()/"Mods.ini");
    auto pos = catalog.find("\"\"",catalog.find("Mod="+mod.id));
    expect(pos != std::string::npos,"No catalog record.");
    catalog.replace(pos,2,"\"Uses command slot 27. This engine supports 18 slots.\"");
    put(manager.root()/"Mods.ini",catalog);
    put(manager.profile(mod.id)/"Save/Kept.sav","kept");
    std::string id;
    manager.launch(false,id);
    manager.select(mod.id);
    auto mounted = manager.launch(false,id);
    expect(id == mod.id, "Failed to refresh an old import in place.");
    expect(get(manager.profile(id)/"Save/Kept.sav") == "kept", "Refresh changed a save.");
    expect(mounted.members.count("data/ini/commandset.ini") && !mounted.adapted.count("data/ini/commandset.ini")
           && get(manager.content(id)/archive.filename()) == commands(27),
           "Reborn command set must load unmodified.");
    manager.ready();

    const std::string child = "data/ini/object/a.ini", parent = "data/ini/object/z.ini";
    std::map<std::string,std::string> files{
        {child,"ObjectInherit Child Parent\n OverrideModule Health\n MaxHealth = 150\n End\nEnd\n"},
        {parent,"Object Parent\n Body = ActiveBody Health\n MaxHealth = 100\n InitialHealth = 90\n End\nEnd\n"}};
    adaptReborn(files);
    expect(files[child].find("MaxHealth = 150") != std::string::npos &&
           files[child].find("InitialHealth = 90") != std::string::npos &&
           files[child].find("MaxHealth = 100") == std::string::npos &&
           files[parent].find("MaxHealth = 100") != std::string::npos,"Broken Reborn inheritance.");
    files[child] = "ObjectInherit Loop Loop\nEnd\n";
    rejected([&]{adaptReborn(files);});
}

void realPackages(const fs::path &root, const fs::path &source)
{
    Manager manager(root/"library",root/"base");
    struct Fixture { const char *file, *digest; size_t archives, entries, loose; };
    for (auto f : {
        Fixture{"ShockWaveV1201.zip","c0149e5c366f620d74af3cd6a8e73a7539d2a42668e52cbfb795c707ac33442b",13,6642,10},
        Fixture{"ROTRBeta_185.zip","f67f0982f6427441bb0401f67f20f346bd36db18336a15748bea1268cfae2994",14,11807,1},
        Fixture{"Zero_Hour_Reborn_Omega_1.08_Setup.exe","16ae47f2b96bc769fe115a552cc303ca3c4808c708bdc516a63c33b53b115ceb",4,7535,88}
    }) {
        Progress p;
        auto mod = manager.importMod(source/f.file,p);
        auto data = inspect(manager.content(mod.id));
        expect(mod.digest==f.digest && data.entries==f.entries && data.archives.size()==f.archives &&
               data.loose.size()==f.loose, "Private fixture inventory mismatch.");
        if (f.archives == 13 || f.archives == 14) {
            const bool shock = f.archives == 13;
            auto member = shock ? "art/textures/snsuserinterface512_001.tga" : "data/audio/tracks/rotr_shell.mp3";
            auto provider = key(fs::path(data.archives.at(data.members.at(member))).filename().string());
            expect(provider == (shock ? "!!0shwptchicon.gib" : "!rotr_audio.gib"),"Wrong override winner.");
        }
        expect(mod.blocker.empty(), "Supported data was marked unavailable.");
        manager.select(mod.id);
        std::cout << f.file << " " << mod.digest << '\n';
    }
}
} // namespace

int main(int argc, char **argv)
{
    try {
#ifdef _WIN32
        if (argc == 2 && std::string(argv[1]) == "--steam-roots") {
            // Use the same discovery and working directory as the staged game.
            const auto games = WinSteam::resolve();
            std::cout << fs::path(games.zeroHour).u8string() << '\n'
                      << fs::path(games.generals).u8string() << '\n';
            return 0;
        }
#endif
        Temp temp;
        if (argc == 2 && std::string(argv[1]) == "--fixtures") {
            auto directory = std::getenv("ZH_MOD_FIXTURES");
            if (!directory || !*directory) return 77;
            realPackages(temp.path,directory);
        } else if (argc==4 && std::string(argv[1])=="--prepare-game-test") {
            // Only accept an empty, newly allocated test profile.
            fs::path user = argv[2];
            expect(fs::is_directory(user) && fs::is_empty(user),"Game test requires an empty directory.");
            Manager manager(user/"generals-modernized",user);
            Progress progress;
            auto game = manager.importMod(argv[3],progress);
            manager.select(game.id);
            std::cout << game.id << '\n';
        } else {
            synthetic(temp.path);
            modArtwork(temp.path);
            extendedCommands(temp.path);
            reflectionEffects(temp.path);
            reduxEffects(temp.path);
            filePriority(temp.path);
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
