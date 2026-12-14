// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic packages run everywhere. ZH_MOD_FIXTURES opts into private, original
// downloads on a developer's machine. Never put game data in a test package.
#include "Common/ModManager.h"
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
            extendedCommands(temp.path);
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
