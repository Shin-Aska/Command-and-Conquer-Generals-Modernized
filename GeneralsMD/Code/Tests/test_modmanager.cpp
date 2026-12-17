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
std::string little(unsigned value, unsigned bytes = 4)
{
    std::string out;
    for (unsigned i = 0; i<bytes; ++i) out.push_back(char(value>>(i*8)));
    return out;
}
unsigned checksum(const std::string &data)
{
    return unsigned(crc32(0, reinterpret_cast<const Bytef *>(data.data()), unsigned(data.size())));
}
struct ZipFile {
    std::string name, data, deflated;
};
std::string makeZip(const std::vector<ZipFile> &files)
{
    std::string out, directory;
    for (auto &file : files) {
        bool compressed = !file.deflated.empty();
        const auto &packed = compressed ? file.deflated : file.data;
        auto metadata = little(20)+little(compressed ? 8 : 0, 2)+little(0)+little(checksum(file.data))+
                      little(unsigned(packed.size()))+little(unsigned(file.data.size()))+
                      little(unsigned(file.name.size()));
        directory += little(0x02014b50)+little(20, 2)+metadata+std::string(10,'\0')+
                   little(unsigned(out.size()))+file.name;
        out += little(0x04034b50)+metadata+file.name+packed;
    }
    auto count = little(unsigned(files.size()), 2);
    return out+directory+little(0x06054b50)+little(0)+count+count+little(unsigned(directory.size()))+
           little(unsigned(out.size()))+little(0, 2);
}
std::string zip(const std::string &name)
{
    return makeZip({{name,"123456789",{}}});
}

// A tiny non-solid RAR 3 stream consisting only of literals. The first
// 255 symbols have eight-bit codes. Byte 255 and the terminator use nine.
std::string rarInstaller(const std::string &name, const std::string &data)
{
    std::string packed;
    unsigned count = 0;
    auto emit = [&](unsigned value, unsigned n) {
        while (n--) {
            if (count%8 == 0) packed.push_back(0);
            packed.back() |= char(((value>>n)&1) << (7-count%8));
            ++count;
        }
    };
    emit(0, 2);
    for (int i = 0; i < 20; ++i) emit(i == 0 ? 1 : i == 8 || i == 9 ? 2 : 0, 4);
    for (int i = 0; i < 255; ++i) emit(2, 2);
    emit(15, 4);
    for (int i = 257; i < 404; ++i) emit(0, 1);
    for (unsigned char b : data) {
        if (b == 255) emit(510, 9);
        else emit(b, 8);
    }
    emit(511, 9);
    emit(1, 2);
    auto record = [](char type, unsigned flags, const std::string &body) {
        auto h = type+little(flags, 2)+little(unsigned(body.size())+7, 2)+body;
        return little(checksum(h), 2)+h;
    };
    auto file = little(unsigned(packed.size()))+little(unsigned(data.size()))+char(2)+little(checksum(data))+
              little(0)+char(29)+char(0x33)+little(unsigned(name.size()), 2)+little(32)+name;
    return std::string("MZRar!\x1a\x07\0", 9)+record(0x73, 0, std::string(6,'\0'))+
           record(0x74, 0x80c0, file)+packed+record(0x7b, 0,{});
}
// A stored LZX frame split between two Smart Install Maker cabinets.
std::string smartInstaller(const std::string &data)
{
    std::vector<std::string> names;
    for (unsigned i = 0; i < 4; ++i) {
        auto prefix = std::string(i+1,'!')+"Contra009Final"+(i ? "_Patch"+std::to_string(i) : "");
        names.push_back(prefix+".ctr");
        names.push_back(prefix+(i == 3 ? "_EN_Legacy.ctr" : "_EN.ctr"));
        names.push_back(prefix+"_EngVO.ctr");
        if (i >= 2) names.push_back(prefix+"_GameData.ctr");
    }
    names.push_back("!Contra009Final_NewMusic.ctr");
    names.resize(70,"generals.ctr");
    std::vector<std::string> fields(129);
    fields[0] = "Smart Install Maker v. 5.04";
    fields[67] = "70";
    std::string metadata, contents, files[2];
    for (auto &f : fields) metadata += f+'\0';
    for (unsigned i = 0; i < names.size(); ++i) {
        metadata += "@$&%04\\"+names[i]+std::string("\0" "2\0" "1\0", 5);
        auto payload = i < 15 ? data : std::string("MZ");
        auto entry = little(unsigned(payload.size()))+little(unsigned(contents.size()));
        auto tail = std::string(6,'\0')+std::to_string(i)+'\0';
        files[0] += entry+little(i == 69 ? 0xfffe : 0, 2)+tail;
        if (i == 69) files[1] = entry+little(0xfffd, 2)+tail;
        contents += payload;
    }
    unsigned length = unsigned(contents.size());
    unsigned header = 0x30000000 | (length<<4);
    auto frame = little(header>>16, 2)+little(header, 2)+little(1)+little(1)+little(1)+contents;
    if (length&1) frame.push_back(0);
    auto cabinet = [&](unsigned i, const std::string &part) {
        auto sizes = little(unsigned(part.size()), 2)+little(i ? length : 0, 2);
        std::string sum = sizes;
        for (unsigned k = 0; k < part.size(); ++k) {
            auto j = k < part.size()/4*4 ? k%4 : part.size()-1-k;
            sum[j] ^= part[k];
        }
        auto link = i ? std::string("0000.tmp\0Disk1\0", 15) : std::string("0001.tmp\0Disk2\0", 15);
        unsigned offset = 44+unsigned(link.size()), first = offset+unsigned(files[i].size());
        return little(0)+little(first+8+unsigned(part.size()))+little(0)+little(offset)+little(0)+
               little(0x0103, 2)+little(1, 2)+little(i ? 1 : 70, 2)+little(i ? 1 : 2, 2)+little(0, 2)+
               little(i, 2)+link+little(first)+little(1, 2)+little(0x1503, 2)+files[i]+sum+sizes+part;
    };
    unsigned end = 2+unsigned(metadata.size());
    auto wide = [](unsigned v){return little(v)+little(0);};
    return "MZ"+metadata+"stub"+cabinet(0, frame.substr(0, 10))+cabinet(1, frame.substr(10))+
           wide(2)+wide(4)+wide(end)+wide(end+4)+little(0x0401);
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
void patching(const fs::path &root)
{
    Manager library(root/"patch-library",root/"base");
    Progress p;
    const auto source = root/"Example Mod", patch = root/"update.zip";
    put(source/"Data/INI/Rules.ini","old");
    put(source/"Data/INI/Keep.ini","untouched");
    put(source/"Models.gib",big("Art\\W3D\\Old.w3d","old"));
    const auto base = library.importMod(source,p,{},FilePriority::Game,WaterRendering::DisableReflections,
                                        CloudRendering::Preserve);
    library.select(base.id);
    const auto content = library.content(base.id), profile = library.profile(base.id);
    put(profile/"Save/Keep.sav","save");
    put(profile/"Replays/Keep.rep","replay");
    put(profile/"Options.ini","settings");
    const auto before = get(library.root()/"Mods.ini");
    const auto update = makeZip({{"Patch/data/ini/RULES.ini","new",{}},
                                 {"Patch/MODELS.GIB",big("Art\\W3D\\New.w3d","new"),{}},
                                 {"Patch/Art/Textures/Extra.dds","extra",{}},
                                 {"Patch/Data/Patch.str","protected",{}},
                                 {"Patch/Launcher.exe","ignored",{}}});
    put(patch,update);
    rejected([&]{library.applyPatch("",patch,p);});
    rejected([&]{library.applyPatch(std::string(24,'0'),patch,p);});
    p.cancel = true;
    rejected([&]{library.applyPatch(base.id,patch,p);});
    p.cancel = false;
    put(content/"Data/INI/Rules.ini","edited");
    rejected([&]{library.applyPatch(base.id,patch,p);});
    put(content/"Data/INI/Rules.ini","old");
    for (const auto &invalid : {zip("../Data/Bad.ini"),zip("Data/Patch.str"),zip("Invalid.big"),
                                makeZip({{"Data/INI/CommandSet.ini","99 = BadSlot",{}}}),
                                makeZip({{"Data/X.ini","x",{}},{"data/x.ini","y",{}}})}) {
        put(patch,invalid);
        rejected([&]{library.applyPatch(base.id,patch,p);});
    }
    // Fail catalog publication after the directory swap. The previous copy
    // and profile must still work and a retry must be possible.
    put(patch,update);
    put(library.root()/"Mods.ini.tmp/occupied","do not remove");
    rejected([&]{library.applyPatch(base.id,patch,p);});
    fs::remove_all(library.root()/"Mods.ini.tmp");
    expect(get(library.root()/"Mods.ini")==before && inspect(content).digest==base.digest,
           "Failed patch changed the installed mod.");
    for (const auto &entry : fs::directory_iterator(library.root()))
        expect(entry.path().filename().string().find("stage-")!=0,"Patch leaked staging files.");

    const auto patched = library.applyPatch(base.id,patch,p);
    const auto catalog = library.read();
    const auto data = inspect(content);
    expect(patched.id == base.id && patched.name == base.name && patched.digest != base.digest &&
           catalog.selected == base.id && catalog.mods.size() == 1 && catalog.find(base.id)->digest == data.digest &&
           patched.priority == base.priority && patched.water == base.water && patched.clouds == base.clouds,
           "Patch lost the mod identity, selection or preferences.");
    expect(data.archives.size()==1 && data.loose.size()==3 && data.contains("Art/W3D/New.w3d") &&
           !data.contains("Art/W3D/Old.w3d") && get(data.loose.at("data/ini/rules.ini"))=="new" &&
           get(data.loose.at("data/ini/keep.ini"))=="untouched" && data.contains("Art/Textures/Extra.dds"),
           "Patch did not merge game paths case-insensitively.");
    expect(get(profile/"Save/Keep.sav")=="save" && get(profile/"Replays/Keep.rep")=="replay" &&
           get(profile/"Options.ini")=="settings" && get(source/"Data/INI/Rules.ini")=="old" && get(patch)==update,
           "Patch changed the profile or original package.");
    expect(library.applyPatch(base.id,patch,p).digest==patched.digest,"Reapplying a patch changed its contents.");
    const auto old = library.importMod(source,p);
    expect(old.id!=base.id && old.digest==base.digest,"Cannot reinstall the base release separately.");
    rejected([&]{library.applyPatch(old.id,patch,p);});
    expect(library.read().find(old.id)->digest==base.digest,"Duplicate patch switched profiles.");
    put(root/"extra-files/Data/INI/New.ini","added");
    library.applyPatch(base.id,root/"extra-files",p);
    expect(inspect(content).contains("Data/INI/New.ini"),"Folder patch not applied.");
    library.remove(base.id,false,base.id);
    rejected([&]{library.applyPatch(base.id,patch,p);});
}

void rotrPatch(const fs::path &root)
{
    Manager library(root/"rotr-library",root/"base");
    Progress p;
    const auto source = root/"ROTR", patch = root/"renamed-patch.zip";
    auto strings = [](const std::string &version) {
        return big("Data\\Generals.str","Version:Format2\r\n\""+version+", Zerohour Version %d.%d\"\r\nEND\r\n");
    };
    put(source/"!Rotr_INI.gib",big("Data\\INI\\Rules.ini","old"));
    put(source/"!Rotr_English.gib",strings("Rise Of The Reds Version 1.85 "));
    put(source/"!Rotr_Audio.gib",big("Data\\Audio\\Tracks\\ROTR_Shell.mp3","music"));
    put(source/"!!Rotr_Patch.gib",big("info.txt","placeholder"));
    auto base = library.importMod(source,p);
    expect(base.name=="Rise of the Reds 1.85","Base version not detected.");
    put(patch,makeZip({{"!Rotr_INI.gib",big("Data\\INI\\Rules.ini","new"),{}},
                       {"!Rotr_English.gib",strings("Rise of the Reds V1.86"),{}},
                       {"!Rotr_AI.gib",big("Data\\Scripts\\AI.scb","script"),{}},
                       {"!!Rotr_Patch.gib",big("Data\\INI\\Rules.ini","override"),{}}}));
    rejected([&]{library.importMod(patch,p);});
    rejected([&]{library.importMod(patch,p,base.id);});
    put(root/"!Shw_INI.gib",big("Data\\INI\\Other.ini","other"));
    auto other = library.importMod(root/"!Shw_INI.gib",p);
    rejected([&]{library.applyPatch(other.id,patch,p);});
    auto updated = library.applyPatch(base.id,patch,p);
    library.select(base.id);
    std::string id;
    const auto data = library.launch(false,id);
    library.ready();
    expect(id==base.id && data.family==ModFamily::RiseOfTheReds && updated.name=="Rise of the Reds 1.86" &&
           data.title==updated.name && data.contains("Data/Audio/Tracks/ROTR_Shell.mp3") &&
           data.members.at("data/ini/rules.ini")==0 && data.archives.size()==5,
           "The combined ROTR release lost its version, priority or base content.");
}

void directImports(const fs::path &root)
{
    Manager manager(root/"direct", root/"base");
    Progress progress;
    auto package = root/"renamed.zip", installer = root/"renamed.exe";
    auto reject = [&](const fs::path &source, const std::string &content) {
        auto catalog = get(manager.root()/"Mods.ini");
        put(source, content);
        rejected([&]{manager.importMod(source, progress);});
        expect(get(manager.root()/"Mods.ini") == catalog,"Invalid import changed the catalog.");
        for (auto &entry : fs::directory_iterator(manager.root()))
            expect(entry.path().filename().string().find("stage-") != 0,"Failed import left staging data.");
    };

    // Six nine-bit literals leave the end code flush with the final byte.
    ZipFile raw{"Data/INI/raw.ini","\xa0\xa1\xa2\xa3\xa4\xa5","\x5b\xb0\x70\xd1\xe2\x25\x4b\x01"};
    put(package, makeZip({raw}));
    auto mod = manager.importMod(package, progress);
    expect(get(manager.content(mod.id)/raw.name) == raw.data,"Valid raw deflate end code rejected.");
    raw.deflated.push_back(0);
    reject(package, makeZip({raw}));
    raw.deflated.resize(7);
    reject(package, makeZip({raw}));

    auto data = big("Data\\INI\\test.ini","fixture");
    std::vector<ZipFile> files{
        {"Wrapper/Contra_Launcher.exe","MZ",{}}, {"Wrapper/WorldBuilder.exe","MZ",{}},
        {"Wrapper/generals.ctr","MZ",{}}, {"Wrapper/!!ContraXBeta2_ControlBarPro.ctr","unused",{}},
        {"Wrapper/!ContraXBeta2_HotkeysOriginal_Russian.ctr","unused",{}},
        {"Wrapper/!!ContraXBeta2_ControlBarStandard.ctr", data,{}}
    };
    for (auto suffix : {"AI","Audio","GameData","HotkeysOriginal_English","INI","Maps","MusicEnhanced",
                      "Terrain","Textures","UnitVoicesEnglish","W3D","Window"})
        files.push_back({std::string("Wrapper/!ContraXBeta2_")+suffix+".ctr", data,{}});
    put(package, makeZip(files));
    mod = manager.importMod(package, progress);
    auto mount = inspect(manager.content(mod.id));
    expect(mod.name == "Contra X Beta 2" && mount.archives.size() == 13 && mount.loose.empty() &&
           fs::exists(manager.content(mod.id)/"!ContraXBeta2_INI.big"),"Contra X variant selection failed.");
    expect(mount.family == ModFamily::Contra && mount.modelAlias("abppatriot_ds").empty(),
           "Aliased a model without its replacement.");
    mount.members["art/w3d/abppatriot_sd.w3d"] = 0;
    mount.members["art/w3d/ubsalvf_ns.w3d"] = 0;
    expect(mount.modelAlias("abppatriot_ds") == "abppatriot_sd" &&
           mount.modelAlias("ubsalvf_sn.ubsalvf_sn") == "ubsalvf_ns.ubsalvf_ns" &&
           mount.modelAlias("ubsalvf_sn.another").empty(), "Wrong model or animation variant.");
    mount.loose["art/w3d/abppatriot_ds.w3d"] = "patched";
    expect(mount.modelAlias("abppatriot_ds").empty(), "Overrode an existing model.");
    mount.family = ModFamily::Other;
    expect(mount.modelAlias("ubsalvf_sn").empty(), "Applied Contra aliases to another mod.");
    files.push_back(files.back());
    reject(package, makeZip(files));
    files.pop_back();
    files.back().data = "MZ fake archive";
    reject(package, makeZip(files));
    files.pop_back();
    reject(package, makeZip(files));
    reject(package, zip("generals.ctr"));

    const std::string ra3 = "!00_RA3_DataFile_Z0.big";
    auto rar = rarInstaller(ra3, data);
    put(installer, rar);
    mod = manager.importMod(installer, progress);
    expect(mod.name == "RA3 v1.0 Full" && inspect(manager.content(mod.id)).family == ModFamily::RA3 &&
           get(manager.content(mod.id)/ra3) == data,"RA3 extraction failed.");
    reject(installer, rarInstaller("../"+ra3, data));
    reject(installer, rar.substr(0, rar.size()-1));
    rar[rar.size()-12] ^= 1;
    reject(installer, rar);

    auto smart = smartInstaller(data);
    put(installer, smart);
    mod = manager.importMod(installer, progress);
    mount = inspect(manager.content(mod.id));
    expect(mod.name == "Contra 009 Final Patch 3" && mount.family == ModFamily::Contra &&
           mount.archives.size() == 15 && mount.loose.empty() &&
           get(manager.content(mod.id)/"!Contra009Final.big") == data,"Split cabinet import failed.");
    smart[smart.size()-40] ^= 1;
    reject(installer, smart);
    reject(installer,"MZSmart Install Maker v. 5.04"+std::string(36,'\xff'));
}

void zeroHourEnhanced(const fs::path &root)
{
    Manager manager(root/"enhanced-library",root/"base");
    const auto build = root/"Enhanced"/"Build";
    Progress p;
    std::vector<ZipFile> converted, original;
    auto add = [&](const std::string &name, const std::string &target, const std::string &data) {
        put(build/name,data);
        original.push_back({"Build/"+name,data,{}});
        converted.push_back({target,data,{}});
    };
    auto archive = [&](const std::string &stem) {
        add(stem+".ZhE",stem+".big",big("Data\\INI\\"+stem+".ini",stem));
    };
    for (auto part : {"Audio_98","Audio_99","CameoHD_99","INI_99","IUI_99","Language_99","Maps_99",
                      "Music_99","Terrain_99","UIFHD_99","VM_99","Windows_99","WTR_97"})
        archive(std::string("!ZHE8")+part);
    for (int i=88; i<=99; ++i) archive("!ZHE8W3D_"+std::to_string(i));
    for (int i=89; i<=99; ++i) archive("!ZHE9Textures_"+std::to_string(i));
    add("ScriptsZH.big","ScriptsZH.big",big("Data\\Scripts\\Example.scb","AI"));
    add("Data/Scripts/SkirmishScripts.scb","Data/Scripts/SkirmishScripts.scb","loose");
    for (auto unused : {"!ZHE8CameoSD_99.zhe","!ZHE8IUI_97.zhe","!ZHE8IUI_98.zhe","!ZHE8UIHD_99.zhe",
                        "!ZHE8UIQHD_99.zhe","!ZHE8TexturesBaseHD_95.zhe","!ZHE8TexturesCivilianHD_99.zhe",
                        "!ZHE8Windows_98.zhe","!ZHE8WTR_98.zhe","!ZHE8WTR_99.zhe","Install_Final.zhe",
                        "ZHELauncher.exe","d3d9.dll","unknown.zhe"}) {
        put(build/unused,"unused");
        original.push_back({std::string("Build/")+unused,"unused",{}});
    }
    const auto mod = manager.importMod(build,p);
    const auto data = inspect(manager.content(mod.id));
    expect(mod.name=="Zero Hour Enhanced 1.0.0" && data.family==ModFamily::ZeroHourEnhanced &&
           data.archives.size()==37 && data.loose.size()==1 &&
           data.contains("Data/INI/!ZHE8INI_99.ini") && data.contains("Data/Scripts/SkirmishScripts.scb"),
           "Incomplete Zero Hour Enhanced folder import.");
    expect(get(build/"!ZHE8INI_99.ZhE")==get(manager.content(mod.id)/"!ZHE8INI_99.big") &&
           !fs::exists(build/"!ZHE8INI_99.big"),"Changed a Zero Hour Enhanced source archive.");
    put(root/"converted.zip",makeZip(converted));
    put(root/"wrapped.zip",makeZip(original));
    expect(manager.importMod(root/"converted.zip",p).digest==mod.digest &&
           manager.importMod(root/"wrapped.zip",p).digest==mod.digest &&
           manager.importMod(root/"Enhanced",p).digest==mod.digest && manager.read().mods.size()==1,
           "Zero Hour Enhanced packages did not share a profile.");

    // An archive already activated by the launcher should keep the same name and content.
    fs::rename(build/"!ZHE8Audio_98.ZhE",build/"!ZHE8Audio_98.big");
    expect(manager.importMod(build,p).digest==mod.digest,"Lost a preselected Enhanced archive.");
    const auto catalog = get(manager.root()/"Mods.ini");
    fs::rename(build/"ScriptsZH.big",build/"ScriptsZH.bak");
    rejected([&]{ manager.importMod(build,p); });
    fs::rename(build/"ScriptsZH.bak",build/"ScriptsZH.big");
    put(build/"!ZHE8INI_99.ZhE","MZ invalid archive");
    rejected([&]{ manager.importMod(build,p); });
    fs::remove(build/"!ZHE8INI_99.ZhE");
    rejected([&]{ manager.importMod(build,p); });
    original.push_back(original.front());
    put(root/"duplicate.zip",makeZip(original));
    rejected([&]{ manager.importMod(root/"duplicate.zip",p); });
    expect(get(manager.root()/"Mods.ini")==catalog,"Failed Enhanced import changed the catalog.");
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

void modelCompatibility(const fs::path &root)
{
    Mount retail;
    expect(retail.modelAlias("cbhigh01_s") == "cbhigh01" &&
           retail.modelAlias("cbhigh02_rsn") == "cbhigh02_rn" &&
           retail.modelAlias("cbhigh01_dsng.cbhigh01_dsng") == "cbhigh01_dng.cbhigh01_dng" &&
           retail.modelAlias("cbhigh02_ds.other").empty() && retail.modelAlias("cbhigh01_snack").empty() &&
           retail.modelAlias("cbhigh03_s").empty(), "Lost the high-rise state or changed unrelated art.");
    retail.members.emplace("art/w3d/cbhigh01_s.w3d",0);
    expect(retail.modelAlias("cbhigh01_s").empty(), "Overrode a supplied snow model.");

    const auto ofs = root/"Firestorm";
    put(ofs/"!OFS_ALPHA_ini.big",big("Data/INI/Object/dozer.ini","test"));
    put(ofs/"Art/W3D/NVHellhound.w3d","normal");
    put(ofs/"Art/W3D/UVSu24.w3d","complete aircraft");
    put(ofs/"Art/W3D/UVSu24_D.w3d","damaged aircraft");
    auto mod = inspect(ofs);
    expect(mod.family == ModFamily::OperationFirestorm && mod.modelAlias("bwtest") == "avconstdoz_a" &&
           mod.modelAlias("nvmulticopter.nvmulticopter") == "nvhellhound.nvhellhound" &&
           mod.modelAlias("nvmulticopter_d").empty() && mod.modelAlias("nvmulticopter.other").empty(),
           "Firestorm selected an unavailable model or changed an unrelated animation.");
    expect(mod.modelAlias("uvsu24w") == "none" && mod.modelAlias("uvsu24_a") == "uvsu24" &&
           mod.modelAlias("uvs24d") == "uvsu24_d" && mod.modelAlias("uvs24d_a.uvs24d_a") == "none",
           "Firestorm tried to duplicate the wings or animate a static model.");
    put(ofs/"Art/W3D/NVMultiCopter.w3d","restored");
    expect(inspect(ofs).modelAlias("nvmulticopter").empty(),"Supplied aircraft should win.");

    auto wheel = [](const std::string &name) {
        auto chunk = [](unsigned type, const std::string &data) {
            return little(type) + little(unsigned(data.size())) + data;
        };
        const std::string field = name + '\0';
        const std::string mesh = std::string(24,'\0') + field + std::string(76,'\0');
        const std::string part = little(1) + name + ".TIRE01" + std::string(10,'\0');
        return chunk(0x100,chunk(0x101,little(1)+field+std::string(16,'\0'))) +
               chunk(0,chunk(0x1f,mesh)+chunk(0x32,"SOVRADARJMR_W01.tga")) +
               chunk(0x700,chunk(0x701,little(1)+little(1)+field+field)+chunk(0x702,chunk(0x704,part)));
    };
    const auto redux = root/"Wheel";
    const auto source = "Art/W3D/SOVRADARJMR_W01D.w3d";
    const auto raw = wheel("SOVRADARJMR_W01");
    put(redux/"00_CCRARDXART.gib",big(source,raw));
    const auto imported = inspect(redux);
    const auto launched = inspect(redux,nullptr,true);
    expect(imported.adapted.empty() && imported.digest == launched.digest &&
           launched.modelAlias("sovradarjmr_w01d") == "sovradarjmrw01d" &&
           launched.modelAlias("sovradarjmr_w01").empty() &&
           launched.adapted.at("art/w3d/sovradarjmrw01d.w3d") == wheel("sovradarjmrw01d"),
           "Renaming a damaged wheel changed the texture, normal model or mod identity.");
    put(redux/source,raw.substr(0,raw.size()-1));
    expect(inspect(redux,nullptr,true).adapted.empty(),"Ignored a truncated loose replacement.");
    put(redux/source,wheel("OTHERHIERARCHY1"));
    expect(inspect(redux,nullptr,true).adapted.empty(),"Rewrote an unrelated hierarchy.");
    put(redux/source,raw);
    put(redux/"Art/W3D/sovradarjmrw01d.w3d","occupied");
    expect(inspect(redux,nullptr,true).adapted.empty(),"Overwrote an existing short model name.");
    put(root/"OtherWheel/art.big",big(source,raw));
    expect(inspect(root/"OtherWheel",nullptr,true).adapted.empty(),"Rewrote a non-Redux model.");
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
    expect(!unrelated.replaceWaterOverlays(true) && !unrelated.replaceCloudOverlays(true),
           "Affected an unrelated archive or Vanilla.");
    expect(library.read().find(ra.id)->water == WaterRendering::Automatic &&
           library.importMod(root/"TD",p).water == WaterRendering::Preserve,"Water options leaked or reset.");
    library.select(td.id);
    std::string id;
    const auto kept = library.launch(false,id);
    library.ready();
    expect(!kept.replaceWaterOverlays(true) && kept.digest == td.digest,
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
    expect(!isReduxWaterOverlay("BLOOMBOX"),"Mistook a cloud for a water overlay.");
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
    rejected([&]{library.applyPatch(id,root/"other.big",progress);});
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

void realPackages(const fs::path &root, const fs::path &source, bool direct)
{
    Manager manager(root/"library",root/"base");
    struct Fixture { const char *file, *digest; size_t archives, entries, loose; };
    const std::vector<Fixture> original = {
        Fixture{"ShockWaveV1201.zip","c0149e5c366f620d74af3cd6a8e73a7539d2a42668e52cbfb795c707ac33442b",13,6642,10},
        Fixture{"ROTRBeta_185.zip","f67f0982f6427441bb0401f67f20f346bd36db18336a15748bea1268cfae2994",14,11807,1},
        Fixture{"Zero_Hour_Reborn_Omega_1.08_Setup.exe","16ae47f2b96bc769fe115a552cc303ca3c4808c708bdc516a63c33b53b115ceb",4,7535,88}
    };
    // Expected digests come from independently extracted, data-only packages.
    const std::vector<Fixture> contraAndRA3 = {
        Fixture{"ContraXBeta2.zip","3a0ddadd6d086ee1fe55de4cdfd2437c20cb3f50403ce73fc20b0ffd5dc23262",13,14399,0},
        Fixture{"Contra009Setup.exe","2552b0125e99dd685a78e8768907a0076f1226fe3b4173572faeb7048d4ec611",15,12196,0},
        Fixture{"ra3_Installer_v10Full.exe","988f8ad9dbe6f689b4b6b1c7abed3269f7434cb88a8b430c37512b572f801b9d",1,2328,0}
    };
    for (const auto &f : direct ? contraAndRA3 : original) {
        Progress p;
        auto mod = manager.importMod(source/f.file,p);
        auto data = inspect(manager.content(mod.id));
        expect(mod.digest==f.digest && data.entries==f.entries && data.archives.size()==f.archives &&
               data.loose.size()==f.loose, "Private fixture inventory mismatch.");
        if (direct && f.archives > 1) {
            expect(data.modelAlias("abppatriot_ds") == "abppatriot_sd" &&
                   data.modelAlias("ubsalvf_sn") == "ubsalvf_ns" &&
                   data.modelAlias("ubsalvf_snd.ubsalvf_snd") == "ubsalvf_nsd.ubsalvf_nsd" &&
                   data.modelAlias("ubsalvf_sne.ubsalvf_sne") == "ubsalvf_nse.ubsalvf_nse",
                   "Contra snow variants not resolved from the original package.");
        }
        if (!direct && (f.archives == 13 || f.archives == 14)) {
            const bool shock = f.archives == 13;
            auto member = shock ? "art/textures/snsuserinterface512_001.tga" : "data/audio/tracks/rotr_shell.mp3";
            auto provider = key(fs::path(data.archives.at(data.members.at(member))).filename().string());
            expect(provider == (shock ? "!!0shwptchicon.gib" : "!rotr_audio.gib"),"Wrong override winner.");
        }
        expect(mod.blocker.empty(), "Supported data was marked unavailable.");
        manager.select(mod.id);
        std::cout << f.file << " " << mod.digest << '\n';
        const auto patch = source/"ROTR_Patch_186.zip";
        if (data.family == ModFamily::RiseOfTheReds && fs::exists(patch)) {
            auto updated = manager.applyPatch(mod.id,patch,p);
            expect(updated.id == mod.id && updated.name == "Rise of the Reds 1.86" &&
                   updated.digest == "d6a2657ae2218f80b8f10a2df828ae5141fa3febb0fe3a99d77ab16cd5d64293",
                   "Unexpected patched ROTR release.");
        }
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
        if (argc == 2 && (std::string(argv[1]) == "--fixtures" || std::string(argv[1])=="--direct-fixtures")) {
            auto directory = std::getenv("ZH_MOD_FIXTURES");
            if (!directory || !*directory) return 77;
            bool direct=std::string(argv[1])=="--direct-fixtures";
            if (direct && !fs::exists(fs::path(directory)/"ContraXBeta2.zip")) return 77;
            realPackages(temp.path,directory,direct);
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
            patching(temp.path);
            rotrPatch(temp.path);
            directImports(temp.path);
            zeroHourEnhanced(temp.path);
            modArtwork(temp.path);
            modelCompatibility(temp.path);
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
