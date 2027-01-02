// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic packages run everywhere. ZH_MOD_FIXTURES opts into private, original
// downloads on a developer's machine. Never put game data in a test package.
#include "Common/ModManager.h"
#include "../Mods/Package.h"
#include "ZLib/zlib.h"
#include <cstdlib>
#include <algorithm>
#include <array>
#ifdef _WIN32
#include "Common/ModProfile.h"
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
#ifdef _WIN32
        path=fs::absolute(path).lexically_normal();
#endif
        expect(fs::create_directory(path),"Temporary directory already exists.");
    }
    ~Temp()
    {
        std::error_code ec;
#ifdef _WIN32
        // Test the ordinary path, but let cleanup reach long history filenames.
        // Otherwise MinGW's remove_all can keep retrying the same entry.
        const auto &name=path.native();
        if (name.compare(0,4,L"\\\\?\\") && name.compare(0,4,L"\\\\.\\")) {
            fs::remove_all(name.compare(0,2,L"\\\\")==0 ? L"\\\\?\\UNC\\"+name.substr(2) : L"\\\\?\\"+name,ec);
            return;
        }
#endif
        fs::remove_all(path,ec);
    }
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
    unsigned method = 8;
};
std::string makeZip(const std::vector<ZipFile> &files, const std::string &stub = {})
{
    std::string out = stub, directory;
    for (auto &file : files) {
        bool compressed = !file.deflated.empty();
        const auto &packed = compressed ? file.deflated : file.data;
        auto metadata = little(20)+little(compressed ? file.method : 0, 2)+little(0)+little(checksum(file.data))+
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

std::string rarRecord(char type, unsigned flags, const std::string &body)
{
    auto h = type+little(flags, 2)+little(unsigned(body.size())+7, 2)+body;
    return little(checksum(h), 2)+h;
}
std::string rarFile(const std::string &name, const std::string &data, unsigned flags = 0x80c0, bool store = false)
{
    // A tiny non-solid RAR 3 stream consisting only of literals. The first
    // 255 symbols have eight-bit codes. Byte 255 and the terminator use nine.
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
    if (store) packed = data;
    auto file = little(unsigned(packed.size()))+little(unsigned(data.size()))+char(2)+little(checksum(data))+
              little(0)+char(store ? 20 : 29)+char(store ? 0x30 : 0x33)+little(unsigned(name.size()), 2)+
              little((flags&0xe0)==0xe0 ? 16 : 32)+name;
    return rarRecord(0x74,flags,file)+packed;
}
std::string rarSfx(const std::string &records)
{
    return std::string("MZRar!\x1a\x07\0",9)+rarRecord(0x73,0,std::string(6,'\0'))+
           records+rarRecord(0x7b,0x4000,{});
}
std::string rarInstaller(const std::string &name, const std::string &data)
{
    return rarSfx(rarFile(name,data));
}

std::string vint(size_t n)
{
    std::string result;
    while (n >= 128) {
        result += char(128|(n&127));
        n >>= 7;
    }
    return result+char(n);
}

// Single-volume RAR5 with UTF-8 paths, stored data and per-file CRCs.
std::string rar5(std::initializer_list<std::pair<std::string,std::string>> files, bool split = false)
{
    auto block = [](const std::string &body) {
        auto header = vint(body.size())+body;
        return little(checksum(header))+header;
    };
    std::string out("Rar!\x1a\x07\x01\0",8);
    out += block(little(split ? 0x010001 : 1,3));
    for (const auto &[name,data] : files)
        out += block("\2\2"+vint(data.size())+char(4)+vint(data.size())+char(32)+little(checksum(data))+
                     little(0,2)+vint(name.size())+name)+data;
    return out+block(little(0x0405,3));
}

std::string fromHex(const std::string &digits)
{
    std::string result;
    for (size_t at=0; at<digits.size(); at+=2)
        result += char(std::stoul(digits.substr(at,2),nullptr,16));
    return result;
}

// Minimal non-executable stubs and CRC-protected Inno metadata pages.
std::string innoSetup(const std::string &chunks, const std::string &info, const std::string &locations,
                      bool compressed, bool modern = false)
{
    auto table = [&](const std::string &data) {
        std::string pages;
        for (size_t i=0; i<data.size(); i+=4096) {
            auto page = data.substr(i,4096);
            pages += little(checksum(page))+page;
        }
        auto header = little(unsigned(pages.size()));
        if (modern) header += little(0);
        header += char(compressed);
        return little(checksum(header))+header+pages;
    };
    std::string out(128,0);
    out.replace(0,2,"MZ");
    out.replace(64,8,"rDlPtS07");
    out += chunks;
    const auto metadata = unsigned(out.size());
    std::string version = modern ? "Inno Setup Setup Data (6.7.0)" : "Inno Setup Setup Data (5.1.2)";
    version.resize(modern ? 117 : 64);
    out += version+table(info)+table(locations);
    if (modern) {
        out.replace(104,16,little(metadata)+little(0)+little(128)+little(0));
        return out;
    }
    // 5.1.2 has a copy of the loader magic inside the stub. The real
    // offset table follows the metadata and has its own checksum.
    const auto offset = unsigned(out.size());
    out.replace(48,12,"Inno"+little(offset)+little(~offset));
    auto loader = "rDlPtS07\x87" "eVx"+little(offset+40)+std::string(12,'\0')+little(metadata)+little(128);
    return out+loader+little(checksum(loader));
}

// This raw LZMA1 chunk (Python lzma with a 2 MiB dictionary) expands to
// "MZ", 65538 'a' bytes and "xyz" in three files.
std::string innoInstaller(const std::string &name, bool badDigest = false)
{
    const auto packed = fromHex("5d00002000002696889ed70f842648a485310de681cbe115081dc6f7a8fddbd0"
                                "8d01522cc21197b91c59a60ed5eb4c46f6c793b4de1b5ede97c444d7762cbea9"
                                "4778f021c7e3c264e79d6d476d80636cd2ea65a35b3c619fffe2468000");
    const auto archive = big("Data\\INI\\Rules.ini","fixture");
    std::string info(4100,'\0'), locations;
    auto wide = [](unsigned n){ return little(n)+little(0); };
    auto add = [&](std::string relative, unsigned offset, unsigned size, const char *digest, bool solid) {
        auto path = "{app}\\"+relative;
        const std::string language = solid ? "" : "english";
        info += little(0)+little(unsigned(path.size()))+path+std::string(12,'\0')+
                little(unsigned(language.size()))+language+std::string(32,'\0')+
                little(unsigned(locations.size()/69))+std::string(12,'\0')+little(65535,2)+std::string(5,'\0');
        locations += wide(0)+little(solid ? 0 : unsigned(packed.size()+4))+wide(offset)+wide(size)+
                     wide(unsigned(solid ? packed.size() : archive.size()))+fromHex(digest)+
                     std::string(16,'\0')+char(solid ? 0x82 : 2);
    };
    add("Setup.exe",0,2,"ac6ad5d9b99757c3a878f2d275ace198",true);
    add(name,2,65538,"48947dddfafe0359d192b752451bf123",true);
    add("Data\\Scripts\\Scripts.ini",65540,3,"d16fb36f0911f878998c136191af705e",true);
    add("BlitzEnglish.Blitz",0,unsigned(archive.size()),"3ab035556eeba7601003061b28e21611",false);
    if (badDigest) locations[69+36] ^= 1;
    return innoSetup("zlb\x1a"+packed+"zlb\x1a"+archive,info,locations,false);
}

// A synthetic FinalBIG directory. Empty records use zero for both fields.
std::string finalBig(const std::vector<std::pair<std::string,std::string>> &members)
{
    auto be = [](unsigned n) {
        auto s = little(n);
        std::reverse(s.begin(),s.end());
        return s;
    };
    unsigned offset = 24;
    for (const auto &member : members) offset += 9+unsigned(member.first.size());
    std::string directory, data;
    for (const auto &[name,contents] : members) {
        directory += be(contents.empty() ? 0 : offset+unsigned(data.size())) + be(unsigned(contents.size())) + name + '\0';
        data += contents;
    }
    return "BIGF"+little(offset+unsigned(data.size()))+be(unsigned(members.size()))+be(offset-1)+
           directory+"L231"+std::string(4,'\0')+data;
}

void bigLayouts(const fs::path &root)
{
    Progress progress;
    const auto bundle = root/"dual";
    const auto base = bundle/"Command and Conquer Generals";
    const auto zh = bundle/"Command and Conquer Generals Zero Hour";
    const auto patch = finalBig({{"Data\\*",""},{"Art\\W3D\\A.w3d","one"},{"Art\\W3D\\B.w3d","two"}});
    put(base/"INI.big",big("Data\\INI\\Base.ini","base"));
    put(zh/"INIZH.big",big("Data\\INI\\Game.ini","zh"));
    put(zh/"PatchZH.big",patch);
    put(zh/"FAQ/Options.rar","unused");
    put(zh/"Generals.exe","unused");
    auto stage = [&](const fs::path &source, const char *name) {
        const auto out = root/name;
        fs::create_directories(out);
        extract(source,out,progress);
        return out;
    };
    rejected([&]{ stage(bundle,"unknown"); });
    put(zh/"Data/Scripts/SkirmishScripts AI renewal 9.1.28.scb","ai");
    const auto selected = stage(bundle,"selected");
    const auto direct = stage(zh,"direct");
    const auto raptor = inspect(selected);
    expect(raptor.digest == inspect(direct).digest && raptor.members.size() == 3 &&
           raptor.members.count("art/w3d/a.w3d") && raptor.members.count("art/w3d/b.w3d") &&
           raptor.members.count("data/ini/game.ini") && raptor.loose.size() == 1 &&
           !fs::exists(selected/"INI.big") && !fs::exists(selected/"Generals.exe") && !fs::exists(selected/"FAQ") &&
           get(selected/"PatchZH.big") == patch && get(zh/"PatchZH.big") == patch,
           "Project Raptor bundle selection or empty marker handling failed.");
    put(bundle/"Other/Extra.big",big("Data\\Extra.ini","other"));
    rejected([&]{ stage(bundle,"ambiguous"); });

    const auto bad = root/"invalid";
    auto rejectBig = [&](const std::string &name, const std::string &bytes) {
        put(bad/name,bytes);
        rejected([&]{ inspect(bad); });
        fs::remove(bad/name);
    };
    rejectBig("Other.big",patch);
    rejectBig("Other.big",big("\\Data\\INI\\x.ini","bad"));
    rejectBig("PatchZH.big",finalBig({{"Data\\*","file"},{"Data\\ok.ini","ok"}}));
    rejectBig("PatchZH.big",finalBig({{"Data\\*.ini",""},{"Data\\ok.ini","ok"}}));
    auto offsetMarker = patch;
    offsetMarker[19] = 1;
    rejectBig("PatchZH.big",offsetMarker);

    const auto escalated = root/"virtual-root";
    const auto commands = finalBig({{"\\Data\\INI\\CommandSet.ini","CommandSet Test\n15 = Good\nEnd\n"},
                                    {"\\Data\\Patch.str","protected"},{"Data\\INI\\Test.ini","ok"}});
    put(escalated/"!!!ZHECommandSet.big",commands);
    put(escalated/"!!!SoundEffects.big",big("\\Data\\Audio\\test.wav","audio"));
    auto mount = inspect(escalated);
    expect(mount.members.size() == 3 && mount.members.count("data/ini/commandset.ini") &&
           mount.members.count("data/ini/test.ini") && mount.members.count("data/audio/test.wav") &&
           !mount.members.count("data/patch.str") && mount.blocker.empty() &&
           get(escalated/"!!!ZHECommandSet.big") == commands,"Zero Hour Escalated virtual paths failed.");
    put(escalated/"!!!ZHECommandSet.big",big("\\Data\\INI\\CommandSet.ini","28 = TooMany\n"));
    expect(!inspect(escalated).blocker.empty(),"Virtual command set escaped slot checks.");
    for (const auto *path : {"\\\\Data\\x.ini","/Data/x.ini","\\Data/x.ini","\\Art\\x.ini","\\Data\\..\\x.ini",
                             "\\Data\\C:\\x.ini","\\Data\\\\x.ini","\\Data\\CON.ini"})
        rejectBig("!!!ZHECommandSet.big",big(path,"bad"));
    rejectBig("!!!ZHECommandSet.big",finalBig({{"\\Data\\x.ini","one"},{"data/x.INI","two"}}));
}

void packageSizeLimits(const fs::path &root)
{
    // Model a large HD download without allocating or writing gigabytes.
    std::vector<Package::Entry> files = {{"README.txt",1024}};
    for (unsigned i=0; i<100; ++i)
        files.push_back({"Mod files/Art"+std::to_string(i)+".big",Package::GiB});
    Package::selectDataFiles(files);
    expect(files.size()==100,"Large mod inventory lost game files.");
    files.push_back({"Extra.big",1});
    rejected([&]{ Package::selectDataFiles(files); });
    files = {{"Large.big",7*Package::GiB/2}};
    Package::selectDataFiles(files);
    expect(files.size()==1,"A 3.5 GiB archive should be accepted.");
    ++files.front().size;
    rejected([&]{ Package::selectDataFiles(files); });

    Progress progress;
    Package::Writer writer{root,progress,{},100*Package::GiB-1};
    auto oneByte = [](const Package::ByteSink &sink) {
        const unsigned char byte = 1;
        sink(&byte,1);
    };
    writer.put("Data/Last.ini",1,oneByte);
    rejected([&]{ writer.put("Data/Extra.ini",1,oneByte); });
    expect(progress.bytes==1 && !fs::exists(root/"Data/Extra.ini"),"Wrote beyond the mod size limit.");
}

void packageFormats(const fs::path &root)
{
    bigLayouts(root/"layouts");
    packageSizeLimits(root/"sizes");
    Progress progress;
    unsigned sequence = 0;
    auto unpack = [&](const std::string &bytes) {
        auto source = root/"input.bin";
        auto target = root/("format-"+std::to_string(++sequence));
        put(source,bytes);
        fs::create_directory(target);
        extract(source,target,progress);
        return target;
    };
    auto reject = [&](const std::string &bytes, const char *reason = nullptr) {
        try { unpack(bytes); } catch (const std::exception &e) {
            if (reason) expect(std::string(e.what()).find(reason)!=std::string::npos,"Wrong archive error.");
            return;
        }
        throw std::runtime_error("Accepted invalid format fixture "+std::to_string(sequence));
    };
    // The stub contains a misleading PK signature. Cover both SFX offset conventions.
    const std::string stub = "MZstubPK\3\4unused";
    const std::vector<ZipFile> files = {{"Wrapper/Readme.txt","Inno Setup",{}},{"Wrapper/Data/INI/Rules.ini","ok",{}},
        {"Wrapper/Run.exe","MZ",{}},{"Wrapper/Data/bad.dll","MZ",{}},{"Wrapper/Data/Patch.str","ignored",{}}};
    for (const auto &sfx : {stub+makeZip(files),makeZip(files,stub)}) {
        auto dir = unpack(sfx);
        expect(get(dir/"Data/INI/Rules.ini")=="ok" && !fs::exists(dir/"Run.exe") &&
               !fs::exists(dir/"Data/bad.dll") && !fs::exists(dir/"Data/Patch.str"),"Wrong ZIP SFX selection.");
    }
    auto wrapped = unpack(makeZip({{"Download.exe",stub+makeZip(files),{}}}));
    expect(get(wrapped/"Data/INI/Rules.ini")=="ok" && !fs::exists(wrapped/".installer-data"),"Wrapped ZIP SFX failed.");
    reject(stub+zip("Data/../Rules.ini"));
    reject(stub+zip("Data/CON.ini"));
    reject(stub+zip("C:\\Data\\Rules.ini"));
    reject(stub+makeZip({{"nested.exe",stub+makeZip(files),{}}}));
    reject(makeZip({{"Data/A.ini","a",{}},{"data/a.ini","b",{}}},stub));
    auto mismatched = stub+zip("Data/Valid.ini");
    mismatched[mismatched.find("Valid.ini")] = 'X';
    reject(mismatched);
    auto encrypted = stub+zip("Data/Valid.ini");
    encrypted[encrypted.find("PK\1\2")+8] |= 1;
    reject(encrypted);
    auto corrupt = stub+makeZip(files);
    corrupt[corrupt.find("ok")] ^= 1;
    reject(corrupt);
    reject(corrupt.substr(0,corrupt.size()-1));

    // Crash of War 0.73 has untagged CP936 filenames, including backups
    // alongside active data. Keep local-header lookup in the original bytes.
    const std::string backup = "\xb1\xb8\xb7\xdd", chinese = "\xd6\xd0\xce\xc4";
    const auto cow = unpack(makeZip({
        {"CoW/!CoWGameUI.big",big("Data\\INI\\UI.ini","ui"),{}},
        {"CoW/Data/Scripts/SkirmishScripts.scb","live",{}},
        {"CoW/Data/Scripts/"+backup+"/SkirmishScripts.scb","old",{}},
        {"CoW/Data/Scripts/"+backup+"/MultiplayerScripts.scb","old",{}},
        {"CoW/Maps/"+backup+"/Test/Test.map","old",{}},
        {"CoW/Maps/"+backup+"/Test/Test.tga","old",{}},
        {"CoW/Window/Menus/MultiplayerLoadScreen_"+backup+".wnd","old",{}},
        {"CoW/Tools/\xd7\xa2\xb2\xe1\xb1\xed\xd0\xde\xb8\xb4/Setup.exe","MZ",{}}
    }));
    expect(inspect(cow).fileDigests.size() == 2 && get(cow/"Data/Scripts/SkirmishScripts.scb") == "live" &&
           !fs::exists(cow/"Tools"),"Crash of War backup or tool selected as game data.");
    auto names = unpack(makeZip({{"Wrap/Data/"+chinese+".ini","gbk",{}},
        {"Wrap/Data/\x81\x5c.ini","trail",{}},{u8"Wrap/Data/\u5907\u4efd.ini","utf8",{}},
        {chinese+".txt","ignored",{}}}));
    expect(inspect(names).contains(u8"data/\u4e2d\u6587.ini") &&
           get(names/fs::u8path(u8"Data/\u4e2d\u6587.ini")) == "gbk" &&
           get(names/fs::u8path(u8"Data/\u4e57.ini")) == "trail" &&
           get(names/fs::u8path(u8"Data/\u5907\u4efd.ini")) == "utf8","Incorrect ZIP filename decoding.");
    auto alias = unpack(makeZip({{chinese+"\\BlitzINI.Blitz",big("Data\\INI\\A.ini","a"),{}}},stub));
    expect(inspect(alias).contains("data/ini/a.ini"),"ZIP source bytes lost during archive rename.");
    reject(makeZip({{"Data/"+chinese+".ini","a",{}},{u8"Data/\u4e2d\u6587.ini","b",{}}}));
    reject(zip("Data/"+chinese+"/../x.ini"));
    reject(zip("\\Data\\INI\\x.ini"));
    auto tagged = [](const std::string &name) {
        auto bytes = zip(name);
        bytes[7] |= 8;
        bytes[bytes.find("PK\1\2")+9] |= 8;
        return bytes;
    };
    expect(get(unpack(tagged(u8"Data/\u4e2d\u6587.ini"))/fs::u8path(u8"Data/\u4e2d\u6587.ini")) == "123456789",
           "Tagged UTF-8 ZIP path changed.");
    reject(tagged("Data/"+chinese+".ini"),"Invalid ZIP filename encoding");
    reject(tagged("Data/\xf4\x90\x80\x80.ini"),"Invalid ZIP filename encoding");
    auto mismatch = zip("Wrap/Data/"+chinese+".ini");
    mismatch[mismatch.find(chinese)] ^= 1;
    reject(mismatch,"Mismatched ZIP filenames");

    // Dynamic Deflate64 block produced by 7-Zip. The fixed block exercises
    // code 285 with a 16-bit length followed by a distance of exactly 65536.
    std::string repeated;
    for (unsigned i=0; i<500; ++i) repeated += "TestData";
    ZipFile dynamic{"Data/Dynamic.ini",repeated,
        fromHex("e5c5310d00000800a07246b0808709b4fface1060fd9b3515bfcfcfcfcfcfcfcfcfcfcfcfcfcfcfc6f3e"),9};
    ZipFile fixed{"Data/Fixed.ini",std::string(65539,'A'),fromHex("731ce5ff07c0ffff0300"),9};
    ZipFile stored{"Data/Stored.ini","abc",fromHex("010300fcff616263"),9};
    // The one-bit literal tree has only 'A' and end-of-block, with no distances.
    ZipFile simple{"Data/One.ini","A",fromHex("05c081080000000020b6fda54e"),9};
    auto dir = unpack(makeZip({dynamic,fixed,stored,simple}));
    for (const auto &file : {dynamic,fixed,stored,simple})
        expect(get(dir/file.name)==file.data,"Wrong Deflate64 output.");
    // Same output with incomplete code-length and literal trees, respectively.
    for (auto bad : {"05c0010900000000a06cf62f2502","05c081080000008000b6fda50e01"})
        reject(makeZip({{simple.name,simple.data,fromHex(bad),9}}));
    for (auto bad : {fromHex("731c150000c0ffff0300"),fixed.deflated+char(0),
                     fixed.deflated.substr(0,9),fromHex("07"),fromHex("010300ffff616263")})
        reject(makeZip({{fixed.name,fixed.data,bad,9}}));
    fixed.data.pop_back();
    reject(makeZip({fixed}));

    const auto archive = big("Data\\INI\\Rules.ini","fixture");
    const std::vector<ZipFile> renamed = {
        {"Base/BlitzArt.blitz",archive,{}},{"Base/BlitzEnglish.Blitz",archive,{}},
        {"Base/BlitzFrench.blitz",archive,{}},{"Base/launcher.blitz","MZ",{}}
    };
    for (const auto &file : renamed) put(root/"source"/file.name,file.data);
    fs::create_directory(root/"staged");
    extract(root/"source",root/"staged",progress);
    for (auto base : {root/"staged",unpack(makeZip(renamed))}) {
        expect(get(base/"BlitzArt.big")==archive && get(base/"BlitzEnglish.big")==archive &&
               std::distance(fs::directory_iterator(base),fs::directory_iterator{})==2,
               "Wrong selection of Blitzkrieg II archives.");
    }
    expect(get(root/"source/Base/BlitzArt.blitz")==archive,"Changed source archive during import.");
    auto rar = rarSfx(rarFile("Files\\Data","",0x80e0,true)+rarFile("Files\\Data\\Scripts\\A.scb","script")+
                      rarFile("Files\\game.big",archive)+rarFile("Files\\Data\\B.ini","B",0x8000,true)+
                      rarFile("Files\\launcher.exe","MZ"));
    rar.insert(2,49152-2,'x');
    dir = unpack(rar);
    expect(get(dir/"game.big")==archive && get(dir/"Data/Scripts/A.scb")=="script" &&
           get(dir/"Data/B.ini")=="B" && !fs::exists(dir/"launcher.exe"),"Wrong RAR SFX selection.");
    reject(rarInstaller("Data/../traversal.ini","text"));
    reject(rarSfx(rarFile("..\\bad","",0x80e0,true)+rarFile("Data/good.ini","ok")));
    reject(rarSfx(rarFile("Data/a.ini","a")+rarFile("Data/A.ini","b")));
    reject(rarSfx(rarFile("A/one.big",archive)+rarFile("B/two.big",archive)));
    reject(rarSfx(rarFile("Data/X.ini","text",0x80c4)));
    reject(rarSfx(rarFile("Data/X.ini","text",0x80d0)));
    reject(rar.substr(0,rar.size()-7));
    auto damaged = rarSfx(rarFile("Data/X.ini","text",0x8000,true));
    damaged[damaged.find("text")] ^= 1;
    reject(damaged);
    dir = unpack(rarSfx(rarFile("!00_ra3_datafile_z0.big",archive)+rarFile("Data/Scripts/A.scb","duplicate")));
    expect(get(dir/"!00_RA3_DataFile_Z0.big")==archive && !fs::exists(dir/"Data"),"RA3 script copies imported.");

    // Ordinary archives have no executable prefix. An SFX may contain
    // literal signatures inside its stub, ahead of the real data.
    auto plain = rar.substr(49152);
    const std::string decoy = stub+plain.substr(0,7)+"stub"+std::string("Rar!\x1a\x07\x01\0",8)+
                              "stub7z\xbc\xaf\x27\x1c"+std::string(65536,'x');
    const std::string elf = "\177ELFstub";
    for (const auto &bytes : {plain,decoy+plain,elf+plain}) {
        auto folder = unpack(bytes);
        expect(get(folder/"game.big")==archive && get(folder/"Data/Scripts/A.scb")=="script",
               "Legacy RAR archive or SFX failed.");
    }
    dir = unpack(rarSfx(rarFile("!00_ra3_datafile_z0.big",archive)+rarFile("Data/Add.ini","add")).substr(2));
    expect(get(dir/"Data/Add.ini")=="add","Applied installer-specific filtering to a standalone RAR.");
    reject(rarSfx(rarFile("Data/Split.ini","first",0x80c2,true)),"multi-volume");
    auto five = rar5({{"Sub/Data/INI/Test.ini",std::string(259,'v')},{"Sub/example.big",archive},
                      {"Sub/Launcher.exe","MZ"},{"Sub/Data/Patch.str","skip"}});
    for (const auto &bytes : {five,decoy+five,elf+five}) {
        auto folder = unpack(bytes);
        expect(get(folder/"Data/INI/Test.ini")==std::string(259,'v') && get(folder/"example.big")==archive &&
               !fs::exists(folder/"Launcher.exe") && !fs::exists(folder/"Data/Patch.str"),"Wrong RAR5 output.");
    }
    reject(rar5({{"../Data/out.ini","outside"}}));
    reject(rar5({{"Data/A.ini","a"},{"Data/a.ini","b"}}));
    reject(rar5({{"A/one.big",archive},{"B/two.big",archive}}));
    reject(rar5({{"Data/Split.ini","first"}},true),"multi-volume");
    reject(five.substr(0,five.size()-1));
    reject(decoy+five.substr(0,five.size()-8));
    auto badFive = five;
    badFive.at(badFive.find("vvvv")) ^= 1;
    reject(badFive);
    badFive = five;
    badFive.at(badFive.find("Test.ini")) ^= 1;
    reject(badFive);

    // 7-Zip -m0=LZMA2:d=64k -ms=on -mhc=on with a compressed directory,
    // two data files and ignored launcher, DLL and interface files.
    auto seven = fromHex(
        "377abcaf271c000421380deee600000000000000220000000000000015a0e5a7e01b1200355d00331a4b"
        "7813eab51bd4bd3a391173a6f9072ca8e9a9e5281dd88659889ae44af304541286980899a57f727aafe9"
        "8beda3dd6374be00000000813307ae0fd1c5948ca090a0775eba570d80ef24dbefb807dbfa7bfde21b43"
        "06431c9ea062b0aa673cac1db3fe171226b97e8b1ae500f3b7c5742481ba6f371e2b8c355fc326f9d666"
        "cf6b87525ea770adb139adfa0c7df2600a7b870c29330c0a2a72e1d8ebc952e7d63d25690c3b994956a6"
        "ef2c6f7443cc8b04a2b668a25ba8c28dd9903a065ca99c5dbe69b573b4625ba2ed6b2253ea12c04279e1"
        "cc16732edac0cdf2ae0017063d010980a900070b01000123030101055d001000000c819a0a01a20c1f6b"
        "0000");
    std::string expected;
    for (unsigned i=0; i<777; ++i) expected += "fixture";
    for (const auto &bytes : {seven,decoy+seven,elf+seven,rar5({{"setup.exe",stub+seven}}),
                              rar5({{"install.run",elf+seven}})}) {
        auto folder = unpack(bytes);
        expect(get(folder/"Data/INI/Rules.ini")==expected && get(folder/"Data/Other.ini")==expected.substr(0,212*7) &&
               !fs::exists(folder/"Launcher.exe") && !fs::exists(folder/"Data/skip.dll") &&
               !fs::exists(folder/"Data/Patch.str") && !fs::exists(folder/".installer-data"),"Wrong 7z output.");
    }
    reject(seven.substr(0,seven.size()-1));
    seven[39] ^= 1;
    reject(seven);
    // A stored file with a UTF-16 filename must survive an ASCII process locale.
    const auto utf8 = u8"Data/\u00c9\u03b2\u4e2d.ini";
    auto unicode = fromHex(
        "377abcaf271c0004c1c7d8e604000000000000004600000000000000870d47337574663801040600010904"
        "00070b01000101000c0400080a01813bf83500000501111b0044006100740061002f00c900b2032d4e2e00"
        "69006e0069000000190015060100200000000000");
    for (const auto &bytes : {unicode,rar5({{utf8,"utf8"}})})
        expect(get(unpack(bytes)/fs::u8path(utf8))=="utf8","Archive filename changed during extraction.");
    // Same file with encrypted data and a readable directory.
    reject(fromHex(
        "377abcaf271c000469b1ddb9100000000000000066000000000000004b1f836bdd9873953bc8de37fe6ade77"
        "2bfab27a0104060001091000070b0100022406f1070112530f70393c999166c37255679f1b8327a0140100"
        "01000c040400080a01813bf835000005011903000000111b0044006100740061002f00c900b2032d4e2e00"
        "69006e0069000000190015060100200000000000"));
    reject(decoy+rar5({{"nested.exe",stub+five}}));
    reject(elf+rar5({{"nested.sfx",elf+five}}));
    reject(elf+"no archive");
    reject(rar5({{"one.exe","MZ"},{"two.exe","MZ"}}));

    const std::string name = "Data\\INI\\Large.ini";
    auto inno = innoInstaller(name);
    dir = unpack(inno);
    expect(get(dir/"Data/INI/Large.ini")==std::string(65538,'a') && get(dir/"Data/Scripts/Scripts.ini")=="xyz" &&
           get(dir/"BlitzEnglish.big")==archive && !fs::exists(dir/"Setup.exe"),"Wrong legacy Inno output.");
    reject(innoInstaller("Data\\..\\bad.ini"));
    reject(innoInstaller(name,true));
    // Corrupt the loader pointer, LZMA end marker, metadata page and loader CRC.
    for (auto pos : {size_t(52),inno.find("zlb\x1a",132)-1,inno.find("Large.ini"),inno.size()-1}) {
        auto bad = inno;
        bad.at(pos) ^= 1;
        reject(bad);
    }
    // Python lzma-compressed metadata for a single file, Data\INI\Small.ini.
    // 5.1.2 uses a 32 MiB LZMA1 dictionary even for this three-byte file.
    auto legacy = innoSetup("zlb\x1a"+fromHex("5d0000000200309888a44a8e9ffff6638000"),
        fromHex("5d00002000000068847ef47a2f8150cccc6542b4966b6b99a133fb9738599a139e4e567b374d356f188f8faf963b11458fffff8fe60000"),
        fromHex("5d0000200000006e004b8c4a0306b16143a71f0e95fc42b4b85604e4384ca376628ac90cb6b7ffff9ea60000"),true);
    auto modern = innoSetup("zlb\x1a"+fromHex("1001000261626300"),
        fromHex("5d00002000001800300f6003203f07bb361e4be662fdfd46cee419d5aca6a15e67e292b131622913c73da1053c2f3c23fffff445c000"),
        fromHex("5d0000200000006e084b6c49d7968acce259c28a14d2468156924329e8c7cb1e98cb3dbce5b49df579aabf270a6b334f7cb40706c42b8b86fffe394800"),true,true);
    expect(get(unpack(legacy)/"Data/INI/Small.ini")=="abc","Compressed Inno 5.1.2 metadata failed.");
    expect(get(unpack(modern)/"Data/INI/Small.ini")=="abc","Compressed Inno 6.7 metadata failed.");
    reject("MZunknown");
}

struct SmartFile {
    std::string name, data;
    char flag = '1';
};

std::vector<SmartFile> contra009Files(const std::string &data)
{
    std::vector<SmartFile> items;
    for (unsigned i = 0; i < 4; ++i) {
        auto prefix = std::string(i+1,'!')+"Contra009Final"+(i ? "_Patch"+std::to_string(i) : "");
        items.push_back({prefix+".ctr",data});
        items.push_back({prefix+(i == 3 ? "_EN_Legacy.ctr" : "_EN.ctr"),data});
        items.push_back({prefix+"_EngVO.ctr",data});
        if (i >= 2) items.push_back({prefix+"_GameData.ctr",data});
    }
    items.push_back({"!Contra009Final_NewMusic.ctr",data});
    items.push_back({"!!!!Contra009Final_Patch3_EN_Leikeze.ctr",data});
    items.push_back({"Data\\INI\\Disabled.ini","disabled"});
    items.push_back({"generals.ctr","MZ"});
    return items;
}

// A stored LZX frame in one cabinet or split across two cabinets.
std::string smartInstaller(const std::vector<SmartFile> &items, unsigned continued = 1, unsigned shortcuts = 0)
{
    std::vector<std::string> fields(122+7*shortcuts);
    fields[0] = "Smart Install Maker v. 5.04";
    fields[28] = "Example mod";
    fields[67] = std::to_string(items.size());
    fields[91] = "@$&%04\\Uninstall.exe";
    fields[92] = "@$&%04\\Uninstall.ini";
    fields[121] = std::to_string(shortcuts);
    for (unsigned i = 0; i < shortcuts; ++i) {
        fields[122+7*i] = "Shortcut.lnk";
        fields[123+7*i] = "@$&%04\\Data\\INI\\Shortcut.ini";
    }
    std::string metadata, contents, files[2];
    for (auto &f : fields) metadata += f+'\0';
    for (unsigned i = 0; i < items.size(); ++i) {
        const auto &payload = items[i].data;
        metadata += "@$&%04\\"+items[i].name+std::string("\0" "2\0",3)+items[i].flag+'\0';
        auto entry = little(unsigned(payload.size()))+little(unsigned(contents.size()));
        auto tail = std::string(6,'\0')+std::to_string(i)+'\0';
        bool split = i >= items.size()-continued;
        files[0] += entry+little(split ? 0xfffe : 0, 2)+tail;
        if (split) files[1] += entry+little(0xfffd, 2)+tail;
        contents += payload;
    }
    metadata += std::string("English\0",8);
    unsigned length = unsigned(contents.size());
    unsigned header = 0x30000000 | (length<<4);
    auto frame = little(header>>16, 2)+little(header, 2)+little(1)+little(1)+little(1)+contents;
    if (length&1) frame.push_back(0);
    auto cabinet = [&](unsigned i, const std::string &part) {
        auto sizes = little(unsigned(part.size()), 2)+little(i || !continued ? length : 0, 2);
        std::string sum = sizes;
        for (unsigned k = 0; k < part.size(); ++k) {
            auto j = k < part.size()/4*4 ? k%4 : part.size()-1-k;
            sum[j] ^= part[k];
        }
        std::string link;
        if (continued) link = i ? std::string("0000.tmp\0Disk1\0", 15) : std::string("0001.tmp\0Disk2\0", 15);
        unsigned offset = 44+unsigned(link.size()), first = offset+unsigned(files[i].size());
        return little(0)+little(first+8+unsigned(part.size()))+little(0)+little(offset)+little(0)+
               little(0x0103, 2)+little(1, 2)+little(i ? continued : unsigned(items.size()), 2)+
               little(continued ? (i ? 1 : 2) : 0, 2)+little(0, 2)+
               little(i, 2)+link+little(first)+little(1, 2)+little(0x1503, 2)+files[i]+sum+sizes+part;
    };
    unsigned end = 2+unsigned(metadata.size());
    auto wide = [](unsigned v){return little(v)+little(0);};
    auto payload = continued ? cabinet(0, frame.substr(0, 10))+cabinet(1, frame.substr(10)) : cabinet(0, frame);
    return "MZ"+metadata+"stub"+payload+wide(2)+wide(4)+wide(end)+wide(end+4)+little(0x0401);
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
void packageResolution(const fs::path &root)
{
    Manager library(root/"package-library",root/"package-vanilla");
    Progress progress;
    auto import = [&](const char *name, const char *archive, const char *member, const char *value) {
        const auto source = root/"package-inputs"/name;
        put(source/archive,big(member,value));
        return library.importMod(source,progress);
    };
    const auto base = import("base","obsolete.big","Data/INI/Object/Retired.ini","old");
    const auto patch = import("patch","patch.big","Data/INI/Keep.ini","patch");
    const auto child = import("child","child.big","Data/INI/Child.ini","child");
    const auto leaf = import("leaf","leaf.big","Data/Scripts/SkirmishScripts.scb","leaf script");
    auto rules = [](const Mod &m, const char *version) { PackageRules r; r.digest=m.digest; r.version=version; return r; };
    auto baseRules = rules(base,"1"); library.definePackage(baseRules);
    auto patchRules = rules(patch,"2"); patchRules.requirements.push_back({base.digest,"1"}); library.definePackage(patchRules);
    // Replacing the archive removes retired members even across an intermediate layer.
    const auto replacement=import("replacement","OBSOLETE.BIG","Data/INI/Current.ini","new");
    auto changed=rules(replacement,"3"); changed.requirements.push_back({patch.digest,"2"});
    library.configure(replacement.id,changed);
    for (bool launch : {false,true}) {
        const auto preview=library.preview(replacement.id,{},launch);
        expect(preview.mount.archives.size()==2 && preview.mount.contains("Data/INI/Current.ini") &&
               preview.mount.contains("Data/INI/Keep.ini") && !preview.mount.contains("Data/INI/Object/Retired.ini") &&
               !preview.mount.sources.count("data/ini/object/retired.ini"),
               "A replacement archive retained old entries from an earlier layer.");
    }
    expect(library.preview(base.id).mount.contains("Data/INI/Object/Retired.ini"),
           "Replacing an inherited archive changed the original profile.");
    auto childRules = rules(child,"3"); childRules.requirements.push_back({patch.digest,"2"});
    childRules.exclusions.push_back({patch.digest,"obsolete.big"}); library.definePackage(childRules);
    auto leafRules = rules(leaf,"4"); leafRules.requirements.push_back({child.digest,"3"});
    leafRules.providers["data/scripts/skirmishscripts.scb"] = leaf.digest;
    library.configure(leaf.id,leafRules);
    auto resolved = library.preview(leaf.id);
    expect(resolved.order.size()==4 && resolved.order.front().digest==base.digest &&
           resolved.order.back().digest==leaf.digest && !resolved.mount.contains("Data/INI/Object/Retired.ini") &&
           resolved.mount.archives.size()==3 && resolved.mount.contains("Data/INI/Keep.ini") &&
           resolved.mount.sources.at("data/scripts/skirmishscripts.scb")==leaf.digest,
           "Recursive ordering, named-layer exclusion or required source failed.");
    expect(library.preview(base.id).mount.contains("Data/INI/Object/Retired.ini"),"Branch exclusion altered the parent.");
    expect(serializeRules(parseRules(serializeRules(leafRules)))==serializeRules(leafRules),"Rules round trip failed.");
    auto bundle=parseRuleBundle(library.exportRules(leafRules));
    expect(bundle.size()==4 && bundle.front().digest==base.digest && bundle.back().digest==leaf.digest,
           "Exported choices omitted reusable parent definitions.");
    const auto before = serializeRules(library.profileRules(leaf.id));
    auto wrong = leafRules; wrong.requirements[0].digest=std::string(64,'0');
    rejected([&]{library.configure(leaf.id,wrong);});
    wrong=leafRules; wrong.requirements[0].version="missing";
    rejected([&]{library.configure(leaf.id,wrong);});
    wrong=leafRules; wrong.providers["data/scripts/skirmishscripts.scb"]=base.digest;
    bool diagnosed=false;
    try { library.configure(leaf.id,wrong); }
    catch (const std::exception &e) {
        const std::string text=e.what();
        diagnosed=text.find("leaf.big")!=text.npos && text.find(leaf.digest)!=text.npos && text.find(base.digest)!=text.npos;
    }
    expect(diagnosed,"Provider diagnostic omitted actual archive/digest or expected package.");
    wrong=leafRules; wrong.providers["data/ini/missing.ini"]=leaf.digest;
    diagnosed=false;
    try { library.configure(leaf.id,wrong); }
    catch (const std::exception &e) {diagnosed=std::string(e.what()).find("actual missing")!=std::string::npos;}
    expect(diagnosed,"Missing required provider was not identified as missing.");
    wrong=leafRules; wrong.requirements.push_back({leaf.digest,"4"});
    rejected([&]{library.configure(leaf.id,wrong);});
    expect(serializeRules(library.profileRules(leaf.id))==before,"Failed resolution changed the working profile.");
    const auto retained = library.packageContent(base.digest);
    library.remove(base.id,true,{});
    expect(fs::is_directory(retained) && library.preview(leaf.id).order.size()==4,
           "Removing a parent discarded a referenced version.");
    const auto affected = library.affectedProfiles(base.digest);
    expect(std::find(affected.begin(),affected.end(),leaf.id)!=affected.end(),"Affected profiles omitted a transitive dependent.");
    // A diamond includes the common parent once. Conflicting siblings need
    // explicit order even when their archives have unrelated filenames.
    const auto left = import("left","left.big","Data/INI/Shared.ini","left");
    const auto right = import("right","right.big","Data/INI/Shared.ini","right");
    auto l = rules(left,"L"); l.requirements.push_back({patch.digest,"2"}); library.definePackage(l);
    auto r = rules(right,"R"); r.requirements.push_back({patch.digest,"2"}); library.definePackage(r);
    auto diamond = leafRules; diamond.requirements={{left.digest,"L"},{right.digest,"R"}};
    auto conflict = library.preview(leaf.id,diamond);
    expect(!conflict.conflicts.empty() && conflict.order.size()==5,"Shared dependency or sibling conflict check failed.");
    rejected([&]{library.configure(leaf.id,diamond);});
    diamond.ordered=true;
    library.configure(leaf.id,diamond);
    resolved=library.preview(leaf.id);
    expect(resolved.conflicts.empty() && resolved.mount.sources.at("data/ini/shared.ini")==right.digest &&
           resolved.mount.overrides.at("data/ini/shared.ini").size()==2,"Explicit sibling ordering failed.");
    const auto cycleA = import("cycle-a","a.big","Data/INI/A.ini","A");
    const auto cycleB = import("cycle-b","b.big","Data/INI/B.ini","B");
    auto ca=rules(cycleA,"A"), cb=rules(cycleB,"B");
    ca.requirements={{cycleB.digest,"B"}}; cb.requirements={{cycleA.digest,"A"}};
    library.definePackage(ca); library.definePackage(cb);
    rejected([&]{library.preview(cycleA.id,ca);});
    auto excluded=diamond; excluded.exclusions.push_back({patch.digest,"missing.big"});
    rejected([&]{library.configure(leaf.id,excluded);});
    const auto layeredFingerprint=resolved.mount.digest;
    auto alternatives=library.history(leaf.id);
    auto previous=std::find_if(alternatives.begin(),alternatives.end(),[&](const ProfileVersion &v){return v.rules.version=="4" && v.rules.requirements.size()==1;});
    expect(previous!=alternatives.end(),"Package edits discarded earlier resolution rules.");
    library.select(leaf.id);
    const auto committed=serializeRules(library.profileRules(leaf.id));
    put(library.root()/"Mods.ini.tmp/failure","block catalog replacement");
    auto uncommitted=diamond; uncommitted.version="uncommitted";
    rejected([&]{library.configure(leaf.id,uncommitted);});
    expect(serializeRules(library.profileRules(leaf.id))==committed,"Failed configuration replaced its accepted rule revision.");
    rejected([&]{library.restore(leaf.id,previous->fingerprint,progress);});
    expect(library.read().selected==leaf.id && serializeRules(library.profileRules(leaf.id))==committed &&
           library.preview(leaf.id).mount.digest==layeredFingerprint,"A catalog write failure changed content or accepted package choices.");
    fs::remove_all(library.root()/"Mods.ini.tmp");
    library.restore(leaf.id,previous->fingerprint,progress);
    expect(library.preview(leaf.id).order.size()==4,"Restore did not recover the original package graph.");
    library.restore(leaf.id,layeredFingerprint,progress);
    expect(library.preview(leaf.id).mount.digest==layeredFingerprint,"Restore changed the pinned graph fingerprint.");
    auto copy=library.clone(leaf.id,"Layered clone",progress);
    expect(library.preview(copy.id).mount.digest==resolved.mount.digest,"Clone lost its package pins.");
    put(root/"layered-patch/Data/INI/Added.ini","additional data");
    const auto updated=library.applyPatch(copy.id,root/"layered-patch",progress);
    const auto updatedMount=library.preview(copy.id);
    expect(updatedMount.order.size()==resolved.order.size() &&
           updatedMount.mount.sources.at("data/scripts/skirmishscripts.scb")==updated.digest &&
           updatedMount.mount.requiredProviders.at("data/scripts/skirmishscripts.scb")==updated.digest &&
           library.preview(leaf.id).mount.digest==resolved.mount.digest,
           "Patching a layered clone dropped dependencies, provider pins or sibling isolation.");
}

void renamedPackages(const fs::path &root)
{
    const auto source=root/"canonical-package";
    put(source/"original.big",big("Data/INI/Content.ini","same asset bytes"));
    const auto inspected=inspect(source);
    PackageRules rules; rules.digest=inspected.digest; rules.version="fixture 1"; rules.files=inspected.fileDigests;
    Manager library(root/"renamed-library",root/"renamed-vanilla");
    library.definePackage(rules); // Metadata can arrive before the actual assets.
    const auto renamed=root/"download-renamed.gib";
    put(renamed,get(source/"original.big"));
    Progress progress;
    const auto imported=library.importMod(renamed,progress);
    expect(imported.digest==inspected.digest && fs::exists(library.content(imported.id)/"original.big") &&
           fs::exists(renamed) && library.profileRules(imported.id).files==rules.files,
           "A content-pinned file table did not recognize a renamed package archive.");
    expect(library.importMod(source,progress).id==imported.id,"Canonical reimport failed to deduplicate a renamed package.");
    expect(serializeRules(parseRules(serializeRules(rules)))==serializeRules(rules),"File digest rules did not round trip.");
    const auto revision=library.root()/"rule-versions"/(library.read().find(imported.id)->ruleStamp+".ini");
    const auto text=get(revision);
    put(revision,text+"\n");
    rejected([&]{library.preview(imported.id);});
    put(revision,text);
    expect(library.preview(imported.id).order.size()==1,"Could not reopen the exact accepted rule revision.");
}

void noSpace(const fs::path &root)
{
#ifndef _WIN32
    expect(std::getenv("GM_MOD_SPACE_SHIM")!=nullptr,"Run the low-space test through run_mod_enospc_check.py.");
    Manager library(root/"space-library",root/"space-base");Progress p;
    put(root/"space-source/Data/INI/Keep.ini","base bytes");
    const auto original=library.importMod(root/"space-source",p);
    put(library.profile(original.id)/"Options.ini","source preferences");
    const auto first=library.clone(original.id,"First",p), second=library.clone(original.id,"Second",p);
    library.select(first.id);
    put(root/"space-patch/Data/INI/Keep.ini","changed bytes");
    const auto committed=get(library.root()/"Mods.ini");
    setenv("GM_MOD_TEST_ENOSPC","1",1);
    bool cloneFailed=false, patchFailed=false, moveFailed=false;
    try { library.clone(original.id,"Cancelled low-space clone",p); }
    catch (const std::exception &e) {cloneFailed=std::string(e.what()).find("Not enough free space")!=std::string::npos;}
    try { library.applyPatch(first.id,root/"space-patch",p); }
    catch (const std::exception &e) {patchFailed=std::string(e.what()).find("Not enough free space")!=std::string::npos;}
    try { library.moveMod(original.id,root,p); }
    catch (const std::exception &e) {moveFailed=std::string(e.what()).find("Not enough free space")!=std::string::npos;}
    unsetenv("GM_MOD_TEST_ENOSPC");
    expect(std::getenv("GM_MOD_TEST_SPACE_SEEN") && cloneFailed && patchFailed && moveFailed,
           "Filesystem space failure was not exercised.");
    expect(get(library.root()/"Mods.ini")==committed && library.read().mods.size()==3 &&
           !fs::exists(root/("generals-modernized-"+original.id)) &&
           get(library.root()/"profiles"/original.id/"Options.ini")=="source preferences" &&
           inspect(library.content(original.id)).digest==original.digest &&
           inspect(library.content(first.id)).digest==original.digest && inspect(library.content(second.id)).digest==original.digest &&
           get(library.profile(first.id)/"Options.ini")=="source preferences",
           "A low-space clone, patch or move changed a committed profile or sibling.");
    for (const auto &entry:fs::directory_iterator(library.root())) {
        const auto name=entry.path().filename().string();
        expect(name.find("stage-")!=0 && name.find("clone-")!=0,"Low-space operation leaked partial staging/profile state.");
    }
    std::cout<<"ENOSPC clone, patch and move rollback PASS: three profiles and settings unchanged.\n";
    setenv("GM_MOD_TEST_MARKER_REMOVE_FAIL","1",1);
    const auto committedClone=library.clone(original.id,"Committed despite marker cleanup",p);
    unsetenv("GM_MOD_TEST_MARKER_REMOVE_FAIL");
    expect(std::getenv("GM_MOD_TEST_MARKER_SEEN") && library.read().find(committedClone.id) &&
           get(library.profile(committedClone.id)/"Options.ini")=="source preferences" &&
           fs::exists(library.root()/("clone-"+committedClone.id)),
           "Post-publication marker cleanup failure removed a committed clone.");
    std::string active;library.launch(false,active);library.ready();
    expect(library.read().find(committedClone.id) && !fs::exists(library.root()/("clone-"+committedClone.id)),
           "Healthy startup did not preserve and clean the committed clone.");
    std::cout<<"Post-publication marker cleanup failure PASS: committed clone preserved.\n";
#endif
}

void cloneTransactions(const fs::path &root)
{
    Manager library(root/"clone-transactions",root/"clone-base");Progress p;
    put(root/"clone-transaction-source/Data/INI/Keep.ini","bytes");
    const auto base=library.importMod(root/"clone-transaction-source",p);
    const std::string incomplete="111111111111111111111111";
    expect(base.id!=incomplete,"Unexpected fixture ID collision.");
    fs::copy(library.content(base.id),library.content(incomplete),fs::copy_options::recursive);
    put(library.profile(incomplete)/"Options.ini","uncommitted preferences");
    put(library.root()/"profile-rules"/(incomplete+".ini"),serializeRules(library.profileRules(base.id)));
    put(library.root()/("clone-"+incomplete),incomplete);
    std::string active;
    library.launch(false,active);
    expect(!library.read().find(incomplete) && !fs::exists(library.content(incomplete)) &&
           !fs::exists(library.profile(incomplete)) && !fs::exists(library.root()/("clone-"+incomplete)),
           "An uncommitted clone was resurrected by orphan recovery.");
    const auto committed=library.clone(base.id,"Published clone",p);
    put(library.profile(committed.id)/"Options.ini","committed preferences");
    put(library.root()/("clone-"+committed.id),committed.id);
    library.launch(false,active);
    expect(library.read().find(committed.id)->label()=="Published clone" &&
           get(library.profile(committed.id)/"Options.ini")=="committed preferences" &&
           fs::exists(library.content(committed.id)) && !fs::exists(library.root()/("clone-"+committed.id)),
           "A committed clone marker removed published profile data.");
    put(library.root()/("clone-"+committed.id),committed.id);
    put(library.root()/"Mods.ini","damaged catalog");
    rejected([&]{library.launch(false,active);});
    expect(fs::exists(library.root()/("clone-"+committed.id)) && fs::exists(library.content(committed.id)) &&
           get(library.profile(committed.id)/"Options.ini")=="committed preferences",
           "A damaged catalog caused destructive clone-marker cleanup.");
}

void selectionVerification(const fs::path &root)
{
    Manager library(root/"verified-library",root/"verified-base");Progress p;
    put(root/"verified-a/Data/INI/Value.ini","A");put(root/"verified-b/Data/INI/Value.ini","B");
    const auto a=library.importMod(root/"verified-a",p), b=library.importMod(root/"verified-b",p);
    const auto before=get(library.root()/"Mods.ini");
    auto checked=library.verifySelection(a.id,FilePriority::Game,WaterRendering::Disabled,CloudRendering::Disabled,
                                         BloomBoxRendering::Disabled,p);
    expect(get(library.root()/"Mods.ini")==before && library.read().selected.empty(),"Readonly verification mutated the catalog.");
    library.select(std::move(checked));
    expect(library.read().selected==a.id && library.read().find(a.id)->priority==FilePriority::Game &&
           library.read().find(a.id)->bloomBox==BloomBoxRendering::Disabled,
           "Verified selection failed to commit its requested settings.");
    auto stale=library.verifySelection(b.id,FilePriority::Mod,{},{},{},p);
    library.select(a.id,FilePriority::Mod);
    rejected([&]{library.select(std::move(stale));});
    expect(library.read().selected==a.id && library.read().find(a.id)->priority==FilePriority::Mod,
           "A stale verification ignored a catalog priority change.");
    p.cancel=true;
    rejected([&]{library.verifySelection(b.id,{},{},{},{},p);});p.cancel=false;
    put(library.content(b.id)/"Data/INI/Value.ini","changed after import");
    rejected([&]{library.verifySelection(b.id,{},{},{},{},p);});
    expect(library.read().selected==a.id,"Failed verification changed the selected profile.");
    const auto rules=library.profileRules(a.id);
    library.exportRules(a.id,rules,{"original source preview"});
    const auto bundle=library.profile(a.id)/"PackageRules.ini", report=library.profile(a.id)/"PackageSources.txt";
    const auto savedBundle=get(bundle), savedReport=get(report);
    auto cycle=rules;cycle.requirements.push_back({a.digest,""});
    rejected([&]{library.exportRules(a.id,cycle,{"bad preview"});});
    expect(get(bundle)==savedBundle && get(report)==savedReport,"Failed export validation truncated a good file.");
    put(library.profile(a.id)/"PackageRules.ini.tmp/failure","block atomic replacement");
    rejected([&]{library.exportRules(a.id,rules,{"new preview"});});
    expect(get(bundle)==savedBundle && get(report)==savedReport,"Failed export publication truncated a good file.");
    fs::remove_all(library.profile(a.id)/"PackageRules.ini.tmp");
}

void unicodeProfiles(const fs::path &root)
{
    Manager library(root/"unicode-library",root/"unicode-base");Progress p;
    put(root/"unicode-data/Data/INI/Keep.ini","bytes");
    const auto mod=library.importMod(root/"unicode-data",p);
    const std::string name = u8"RotR \u2013 \u65e5\u672c\u8a9e \U0001f600";
    library.rename(mod.id,name);
    expect(library.read().find(mod.id)->label()==name,"UTF-8 profile name did not round trip through Mods.ini.");
    const std::string copyName = u8"\u041a\u043e\u043f\u0438\u044f \u2013 \u6d4b\u8bd5";
    const auto copy = library.clone(mod.id,copyName,p);
    expect(library.read().find(copy.id)->label()==copyName,"UTF-8 clone name changed during persistence.");
    std::string bmp, supplementary;
    for (int i = 0; i < 96; ++i) bmp += u8"\u754c";
    for (int i = 0; i < 48; ++i) supplementary += u8"\U0001f600";
    library.rename(mod.id,bmp);expect(library.read().find(mod.id)->label()==bmp,"Name limit counted UTF-8 bytes instead of text units.");
    library.rename(mod.id,supplementary);expect(library.read().find(mod.id)->label()==supplementary,"Supplementary Unicode name failed to round trip.");
    rejected([&]{library.rename(mod.id,bmp+u8"\u754c");});
    rejected([&]{library.rename(mod.id,supplementary+u8"\U0001f600");});
    rejected([&]{library.rename(mod.id,"bad\xc0\xaf");});
    rejected([&]{library.rename(mod.id,"bad\xed\xa0\x80");});
}

void legacyRemoval(const fs::path &root)
{
    Manager library(root/"legacy-removal",root/"legacy-vanilla");Progress p;
    put(root/"legacy-asset/Data/INI/Keep.ini","retained legacy bytes");
    const auto mod=library.importMod(root/"legacy-asset",p);
    put(library.profile(mod.id)/"Save/Kept.sav","history probe");
    fs::remove_all(library.root()/"packages"); // pre-1.3 storage had only mods/<id>
    library.remove(mod.id,false,{});
    expect(inspect(library.packageContent(mod.digest)).digest==mod.digest &&
           get(library.profile(mod.id)/"Save/Kept.sav")=="history probe" && !fs::exists(library.content(mod.id)),
           "Legacy profile removal discarded its only referenced package version.");
}

void restoreDeletedMod(const fs::path &root)
{
    using Deleted = Manager::DeletedMod;
    const auto home=root/"restore-library", vanilla=root/"restore-vanilla";
    Manager library(home,vanilla);
    Progress p;
    const auto source=root/"restore-source", patch=root/"restore-patch", parent=root/"restore-parent";
    put(source/"Data/INI/Base.ini","original");
    put(patch/"Data/INI/Update.ini",std::string(8192,'u'));
    put(parent/"Data/INI/Parent.ini","parent");
    const auto first=library.importMod(source,p);
    const auto mod=library.applyPatch(first.id,patch,p);
    const auto other=library.importMod(parent,p);
    auto rules=library.profileRules(mod.id);
    rules.requirements={library.pin(other.id)};
    library.configure(mod.id,rules);
    library.rename(mod.id,"My profile");
    library.select(mod.id,FilePriority::Game,WaterRendering::Disabled,CloudRendering::Disabled,BloomBoxRendering::Disabled);
    const auto digest=library.preview(mod.id).mount.digest;
    const auto versions=library.history(mod.id).size();
    const auto user=library.profile(mod.id);
    put(user/"Options.ini","settings");
    put(user/"Save/Keep.sav","save");
    put(user/"ArchivedReplays/Keep.rep","replay");
    rejected([&]{library.restoreDeleted(mod.id,p);});
    rejected([&]{library.restoreDeleted("",p);});
    library.remove(mod.id,true,mod.id);
    auto rows=library.deletedMods();
    expect(rows.size()==1 && rows[0].state==Deleted::PendingRemoval,"Cannot undo a queued removal.");
    library.restoreDeleted(mod.id,p);
    expect(library.read().pendingRemoval.empty() && !library.read().deleteProfile &&
           library.read().selected==mod.id && library.deletedMods().empty() &&
           get(user/"Save/Keep.sav")=="save","Undo left a pending profile deletion.");
    library.select(other.id);
    library.remove(mod.id,false,{});
    fs::remove_all(source);
    fs::remove_all(patch);
    Manager reopened(home,vanilla);
    rows=reopened.deletedMods();
    const auto plan=reopened.reclaimable();
    const auto original=get(home/"Mods.ini");
    expect(rows.size()==1 && rows[0].id==mod.id && rows[0].name=="My profile" &&
           rows[0].state==Deleted::WithProfile && plan.bytes,"Missing retained profile.");
    p.cancel=true;
    rejected([&]{reopened.restoreDeleted(mod.id,p);});
    p.cancel=false;
    put(home/"Mods.ini.tmp"/"blocked","keep");
    rejected([&]{reopened.restoreDeleted(mod.id,p);});
    fs::remove_all(home/"Mods.ini.tmp");
    const auto file=reopened.packageContent(mod.digest)/"Data/INI/Update.ini";
    put(file,"changed");
    rejected([&]{reopened.restoreDeleted(mod.id,p);});
    expect(get(home/"Mods.ini")==original && !fs::exists(reopened.content(mod.id)) && get(file)=="changed" &&
           get(user/"Save/Keep.sav")=="save","Failed restore changed the library, snapshot or saves.");
    put(file,std::string(8192,'u'));
    const auto restored=reopened.restoreDeleted(mod.id,p);
    expect(restored.id==mod.id && restored.installed && restored.label()=="My profile" &&
           restored.priority==FilePriority::Game && restored.water==WaterRendering::Disabled &&
           restored.clouds==CloudRendering::Disabled && restored.bloomBox==BloomBoxRendering::Disabled &&
           reopened.history(mod.id).size()==versions &&
           reopened.preview(mod.id).mount.digest==digest && reopened.read().selected==other.id &&
           reopened.deletedMods().empty() && !reopened.reclaimable().bytes &&
           get(user/"Options.ini")=="settings" && get(user/"Save/Keep.sav")=="save" &&
           get(user/"ArchivedReplays/Keep.rep")=="replay","Restore lost profile identity, files or choices.");
    rejected([&]{reopened.reclaim(plan);});
    const auto clone=reopened.clone(mod.id,"Shared files",p);
    reopened.remove(clone.id,true,{});
    expect(!reopened.reclaimable().bytes && reopened.deletedMods().at(0).state==Deleted::ModOnly,
           "A deleted clone with shared files was hidden or promised a deleted profile.");
    reopened.restoreDeleted(clone.id,p);
    expect(reopened.read().find(mod.id) && reopened.read().find(clone.id) && !fs::exists(reopened.profile(clone.id)),
           "Restored the wrong clone or recreated deleted user files.");
    reopened.remove(clone.id,false,{});
    reopened.remove(mod.id,false,{});
    reopened.reclaim(reopened.reclaimable());
    expect(reopened.deletedMods().empty(),"Reclaimed content was offered for recovery.");
    rejected([&]{reopened.restoreDeleted(mod.id,p);});
    expect(get(user/"Save/Keep.sav")=="save","Restoring a reclaimed mod changed the retained saves.");
}

void reclaimSpace(const fs::path &root)
{
    Manager library(root/"reclaim-library",root/"reclaim-vanilla");
    Progress p;
    const auto source = root/"reclaim-source";
    const auto asset = "Data/INI/Original.ini";
    const std::string data(65536,'a');
    put(source/asset,data);
    auto mod = library.importMod(source,p);
    mod = library.rename(mod.id,"Original");
    const auto profile = library.profile(mod.id);
    put(profile/"Save/Kept.sav","save");
    put(profile/"ArchivedReplays/Kept.rep","replay");
    put(profile/"Options.ini","settings");
    const auto clone = library.clone(mod.id,"Clone",p);
    const auto original = library.packageContent(mod.digest);
    library.remove(clone.id,true,{});
    expect(!library.reclaimable().bytes,"Offered to delete an installed clone's files.");

    // The old package now belongs only to a removed clone and the installed
    // profile's history. The new package shares the unchanged original file.
    put(root/"reclaim-patch/Data/INI/New.ini",std::string(32768,'b'));
    const auto patched = library.applyPatch(mod.id,root/"reclaim-patch",p);
    const auto latest = library.packageContent(patched.digest);
    expect(!library.reclaimable().bytes,"Offered to delete a restorable version.");
    library.remove(mod.id,false,mod.id);
    expect(!library.reclaimable().bytes,"Offered to delete a mounted version before restart.");
    std::string active;
    library.launch(false,active);
    const auto unrelated = library.root()/"packages"/std::string(64,'f')/"personal.txt";
    put(unrelated,"unknown");
    const auto catalog = get(library.root()/"Mods.ini");
    p.cancel = true;
    rejected([&]{library.reclaimable(&p);});
    p.cancel = false;
    auto plan = library.reclaimable();
    expect(plan.bytes && plan.profiles==std::vector<std::string>{"Original","Clone"} &&
           get(original/asset)==data && get(latest/asset)==data,"Preview missed a removed version or changed files.");
    if (fs::equivalent(original/asset,latest/asset)) {
        const auto external = root/"still-linked.ini";
        fs::create_hard_link(original/asset,external);
        const auto shared = library.reclaimable();
        expect(shared.bytes < plan.bytes && shared.bytes>0,"Incorrect accounting for shared package files.");
        rejected([&]{library.reclaim(plan);});
        fs::remove(external);
    }
#ifndef _WIN32
    fs::create_directory_symlink(profile,latest/"link");
    rejected([&]{library.reclaim(plan);});
    fs::remove(latest/"link");
#endif
    expect(fs::exists(original) && fs::exists(latest),"A failed check partially deleted the preview.");
    library.reclaim(plan);
    expect(!fs::exists(original) && !fs::exists(latest) && !library.reclaimable().bytes &&
           get(library.root()/"Mods.ini")==catalog && get(unrelated)=="unknown" && get(source/asset)==data &&
           get(profile/"Save/Kept.sav")=="save" && get(profile/"ArchivedReplays/Kept.rep")=="replay" &&
           get(profile/"Options.ini")=="settings","Cleanup crossed the package boundary or left unused versions.");
    put(root/"reclaim-patch"/asset,data);
    const auto restored = library.importMod(root/"reclaim-patch",p);
    expect(restored.id==mod.id && restored.digest==patched.digest && get(profile/"Save/Kept.sav")=="save",
           "Reimport after cleanup did not reconnect the retained profile.");
    library.remove(restored.id,false,{});
    plan = library.reclaimable();
    library.importMod(root/"reclaim-patch",p);
    rejected([&]{library.reclaim(plan);});
    expect(fs::exists(latest),"Stale preview removed a reinstalled mod.");
}

void reclaimDependencies(const fs::path &root)
{
    Manager library(root/"reclaim-deps",root/"reclaim-deps-base");
    Progress p;
    auto add = [&](const std::string &name) {
        const auto source = root/"reclaim-inputs"/name;
        put(source/"Data/INI"/(name+".ini"),std::string(8192,name.front()));
        return library.importMod(source,p);
    };
    const auto a=add("a"), b=add("b"), mid=add("mid"), top=add("top"), unused=add("unused");
    auto require = [&](const Mod &child, const Mod &parent) {
        auto rules=library.profileRules(child.id);
        rules.requirements={library.pin(parent.id)};
        library.configure(child.id,rules);
    };
    require(mid,a);
    require(top,mid);
    const auto first=library.preview(top.id).mount.digest;
    require(mid,b);
    require(top,mid);
    for (const auto &mod : {a,b,mid,unused}) library.remove(mod.id,true,{});
    const auto plan=library.reclaimable();
    expect(plan.profiles==std::vector<std::string>{"unused"},"Missed a pinned dependency in a current or saved version.");
    library.reclaim(plan);
    expect(library.preview(top.id).order.front().digest==b.digest,"Cleanup broke a transitive dependency.");
    library.restore(top.id,first,p);
    expect(library.preview(top.id).order.front().digest==a.digest,"Cleanup broke a historical dependency revision.");
}

void moveProfile(const fs::path &root)
{
    const auto home=root/"move-library", vanilla=root/"move-vanilla";
    Manager library(home,vanilla);
    Progress p;
    const auto source=root/"move-original", patch=root/"move-patch", other=root/"move-other";
    const std::string data(65536,'a');
    put(source/"Data/INI/Base.ini",data);
    put(patch/"Data/INI/Extra.ini",std::string(8192,'b'));
    put(other/"Data/INI/Other.ini","unrelated");
    const auto base=library.importMod(source,p);
    const auto original=library.content(base.id), profile=library.profile(base.id);
    const auto mod=library.applyPatch(base.id,patch,p);
    const auto sibling=library.importMod(other,p);
    library.rename(mod.id,"My version");
    put(profile/"Options.ini","settings");
    put(profile/"Save/Move.sav","save");
    put(profile/"ArchivedReplays/Move.rep","replay");
    fs::create_directories(profile/"Maps");
    library.select(mod.id);
    const auto catalog=get(home/"Mods.ini");
    const auto disk=root/"Other disk";
    fs::create_directory(disk);
    const auto marker=home/"locations"/(mod.id+".ini");
    rejected([&]{library.moveMod("",disk,p);});
    rejected([&]{library.moveMod(mod.id,original,p);});
    put(root/"move-game/INIZH.big","game");
    rejected([&]{library.moveMod(mod.id,root/"move-game",p);});
    p.cancel=true;
    rejected([&]{library.moveMod(mod.id,disk,p);});
    p.cancel=false;
#ifndef _WIN32
    fs::create_directory_symlink(other,profile/"link");
    rejected([&]{library.moveMod(mod.id,disk,p);});
    fs::remove(profile/"link");
#endif
    // Block the last atomic write, after copying and verifying every file.
    put(home/"locations"/(mod.id+".ini.tmp")/"blocked","keep");
    rejected([&]{library.moveMod(mod.id,disk,p);});
    expect(!fs::exists(marker) && fs::is_empty(disk) && get(profile/"Save/Move.sav")=="save" &&
           get(original/"Data/INI/Base.ini")==data && get(home/"Mods.ini")==catalog,
           "Failed move changed the original profile or published an incomplete copy.");
    fs::remove_all(home/"locations"/(mod.id+".ini.tmp"));

    expect(library.moveMod(mod.id,disk,p),"Could not clean up the old mod.");
    Manager reopened(home,vanilla);
    const auto moved=reopened.content(mod.id), user=reopened.profile(mod.id);
    const auto location=moved.parent_path().parent_path();
    expect(location.parent_path()==fs::canonical(disk) && user==location/"profiles"/mod.id &&
           get(user/"Options.ini")=="settings" && get(user/"Save/Move.sav")=="save" &&
           get(user/"ArchivedReplays/Move.rep")=="replay" && fs::is_directory(user/"Maps") &&
           get(moved/"Data/INI/Base.ini")==data && !fs::exists(original) && !fs::exists(profile) &&
           !fs::exists(home/"packages"/mod.digest) && !fs::exists(home/"packages"/base.digest) &&
           get(home/"Mods.ini")==catalog && get(source/"Data/INI/Base.ini")==data,
           "Move lost profile data, changed identity or left private package files behind.");
    rejected([&]{reopened.moveMod(mod.id,disk,p);});
    std::string active;
    expect(reopened.launch(false,active).digest==mod.digest && active==mod.id,"Moved mod did not launch after restart.");
    reopened.ready();
    fs::rename(location,disk/"disconnected");
    rejected([&]{reopened.profile(mod.id);});
    rejected([&]{reopened.remove(mod.id,true,{});});
    expect(!fs::exists(location) && get(home/"Mods.ini")==catalog,"Missing drive triggered a destructive fallback.");
    reopened.select(sibling.id);
    expect(reopened.launch(false,active).digest==sibling.digest && reopened.content(sibling.id)==home/"mods"/sibling.id,
           "Offline storage prevented launching an unrelated profile.");
    reopened.ready();
    fs::rename(disk/"disconnected",location);
    reopened.restore(mod.id,base.digest,p);
    expect(reopened.applyPatch(mod.id,patch,p).digest==mod.digest && reopened.content(mod.id)==moved,
           "Restore or patch moved the profile back to local storage.");
    reopened.importMod(source,p,mod.id);
    expect(reopened.moveMod(mod.id,root,p) && !fs::exists(location),"Moving a mod a second time left its old location.");
    const auto newPath=reopened.content(mod.id);
    reopened.remove(mod.id,false,{});
    const auto transferred=newPath.parent_path().parent_path();
    fs::rename(transferred,disk/"unplugged");
    expect(reopened.deletedMods().at(0).state==Manager::DeletedMod::Unavailable,"Missing drive offered recovery.");
    rejected([&]{reopened.restoreDeleted(mod.id,p);});
    fs::rename(disk/"unplugged",transferred);
    reopened.restoreDeleted(mod.id,p);
    expect(reopened.content(mod.id)==newPath && fs::is_directory(newPath) &&
           get(reopened.profile(mod.id)/"Save/Move.sav")=="save","Recovery ignored the moved mod's disk.");
    reopened.remove(mod.id,false,{});
    reopened.reclaim(reopened.reclaimable());
    rejected([&]{reopened.packageContent(base.digest);});
    expect(reopened.importMod(source,p).id==mod.id && reopened.content(mod.id)==newPath &&
           get(reopened.profile(mod.id)/"Save/Move.sav")=="save","Reimport lost the selected disk or profile.");

    const auto copy=reopened.clone(sibling.id,"Independent",p);
    const auto shared=reopened.packageContent(sibling.digest);
    expect(reopened.moveMod(copy.id,disk,p) && fs::is_directory(shared) &&
           reopened.preview(sibling.id).mount.digest==sibling.digest && reopened.content(copy.id)!=newPath,
           "Moving one clone changed another profile or removed shared files.");
    put(home/"Mods.ini","damaged");
    rejected([&]{reopened.launch(false,active);});
    expect(reopened.read().find(mod.id) && reopened.read().find(copy.id) && reopened.read().selected.empty() &&
           reopened.content(mod.id)==newPath,"Catalog recovery lost a moved mod or selected it automatically.");
}

void inheritedBlockers(const fs::path &root)
{
    Manager library(root/"blocker-library",root/"blocker-base");Progress p;
    put(root/"blocked-parent/Data/INI/CommandSet.ini","CommandSet Probe\n 28 = Command_Probe\nEnd\n");
    const auto parent=library.importMod(root/"blocked-parent",p);
    expect(!parent.blocker.empty(),"Blocked command set fixture did not exceed the supported grid.");
    put(root/"fixed-child/Data/INI/CommandSet.ini","CommandSet Probe\n 1 = Command_Probe\nEnd\n");
    const auto child=library.importMod(root/"fixed-child",p);
    PackageRules rules;rules.digest=child.digest;rules.requirements={{parent.digest,""}};
    library.configure(child.id,rules);
    expect(library.preview(child.id).mount.blocker.empty(),"Overridden parent command set blocked a valid child.");
    rejected([&]{library.select(parent.id);});
    put(root/"unfixed-child/Data/INI/Other.ini","other");
    const auto unfixed=library.importMod(root/"unfixed-child",p);
    rules.digest=unfixed.digest;
    rejected([&]{library.configure(unfixed.id,rules);});
}

void pinnedRecipes(const fs::path &root)
{
    Manager library(root/"recipe-library",root/"recipe-base"); Progress p;
    auto asset=[&](const char *name,const char *member) {
        const auto source=root/"recipe-inputs"/name;
        put(source/(std::string(name)+".big"),big(member,name));
        return library.importMod(source,p);
    };
    auto definition=[](const Mod &mod,const char *version) {PackageRules r;r.digest=mod.digest;r.version=version;return r;};
    const auto a=asset("a","Data/INI/Value.ini"), b=asset("b","Data/INI/Value.ini");
    auto ar=definition(a,"A"), br=definition(b,"B");
    library.definePackage(ar);library.configure(a.id,ar);
    library.definePackage(br);library.configure(b.id,br);
    const auto mid=asset("mid","Data/INI/Mid.ini");
    auto mr=definition(mid,"M");mr.requirements={{a.digest,"A"}};
    library.definePackage(mr);library.configure(mid.id,mr);
    const auto oldMid=library.preview(mid.id).mount.digest;
    auto pinned=mr;pinned.requirements={library.pin(a.id)};library.configure(mid.id,pinned);
    expect(library.preview(mid.id).mount.digest==oldMid,"Recipe pin syntax changed an equivalent effective fingerprint.");
    const auto left=asset("left","Data/INI/Left.ini"), right=asset("right","Data/INI/Right.ini");
    auto lr=definition(left,"L"), rr=definition(right,"R");
    lr.requirements={{mid.digest,"M"}};
    rr.requirements={library.pin(mid.id)};
    library.definePackage(lr);library.definePackage(rr);
    const auto top=asset("top","Data/INI/Top.ini");
    auto tr=definition(top,"T");tr.requirements={{left.digest,"L"},{right.digest,"R"}};tr.ordered=true;
    library.configure(top.id,tr);
    const auto before=library.preview(top.id);
    expect(before.order.size()==5 && before.mount.sources.at("data/ini/value.ini")==a.digest,
           "Mixed global and exact recipe references failed to share one parent.");
    const auto bundle=parseRuleBundle(library.exportRules(tr));
    expect(bundle.size()==6,"Bundle omitted an alternate immutable recipe for the same assets.");
    Manager imported(root/"recipe-imported",root/"recipe-imported-base");
    for (const auto &r:bundle) imported.definePackage(r);
    for (const char *name:{"a","mid","left","right","top"}) imported.importMod(root/"recipe-inputs"/name,p);
    const auto catalog=imported.read();
    const auto found=std::find_if(catalog.mods.begin(),catalog.mods.end(),[&](const Mod &m){return m.digest==top.digest;});
    expect(found!=catalog.mods.end() && imported.preview(found->id).mount.digest==before.mount.digest,
           "Deep rule bundle did not reproduce the same pinned graph against separately imported assets.");
    auto alternate=mr;alternate.requirements={library.pin(b.id)};
    library.configure(mid.id,alternate);
    expect(library.preview(top.id).mount.digest==before.mount.digest,"Editing a parent profile changed an already pinned child.");
    library.importMod(root/"recipe-inputs/mid",p,mid.id);
    expect(library.preview(mid.id).mount.sources.at("data/ini/value.ini")==b.digest,
           "Repair reset a profile's accepted recipe to the shared package default.");
    const auto accepted = library.preview(mid.id).mount.digest;
    put(library.profile(mid.id)/"Save/Keep.sav","recorded with B");
    library.remove(mid.id,false,{});
    const auto reinstalled = library.importMod(root/"recipe-inputs/mid",p);
    expect(reinstalled.id == mid.id && library.preview(mid.id).mount.digest == accepted &&
           get(library.profile(mid.id)/"Save/Keep.sav") == "recorded with B",
           "Reinstalling a retained profile lost the package choices needed by its saves.");
    const auto tail=asset("tail","Data/INI/Tail.ini");
    auto vr=definition(tail,"V");vr.requirements={library.pin(mid.id)};
    library.definePackage(vr);library.configure(tail.id,vr);
    const auto variant=library.preview(tail.id);
    expect(variant.order.size()==3 && variant.mount.sources.at("data/ini/value.ini")==b.digest,
           "New child did not inherit the selected profile's local parent choices.");
    const auto bad=asset("bad","Data/INI/Bad.ini");
    auto conflict=definition(bad,"bad");conflict.requirements={{left.digest,"L"},{tail.digest,"V"}};conflict.ordered=true;
    rejected([&]{library.configure(bad.id,conflict);});
    library.restore(mid.id,oldMid,p);
    expect(library.preview(mid.id).mount.digest==oldMid && library.preview(tail.id).mount.digest==variant.mount.digest,
           "History restore altered another profile's exact dependency recipe.");
}

void rollbackHistory(const fs::path &root)
{
    const auto source=root/"base-mod", patch=root/"update";
    put(source/"Data/INI/Test.ini","original");
    put(patch/"Data/INI/Test.ini","patched");
    Progress progress;
    Manager library(root/"library",root/"vanilla");
    const auto original=library.importMod(source,progress);
    const auto record=library.root()/"history"/original.id/(original.digest+".ini");
    // Simulate an unwritable history entry even on hosts with elevated privileges.
    auto temp=record;
    temp+=".tmp";
    put(temp/"occupied","keep");
    rejected([&]{library.applyPatch(original.id,patch,progress);});
    expect(library.read().find(original.id)->digest==original.digest &&
           get(library.content(original.id)/"Data/INI/Test.ini")=="original" &&
           get(temp/"occupied")=="keep","A failed rollback snapshot published a patch.");
    fs::remove_all(temp);
    put(record,"incomplete version");
    rejected([&]{library.applyPatch(original.id,patch,progress);});
    expect(library.preview(original.id).mount.digest==original.digest && get(record)=="incomplete version",
           "An invalid history record was accepted as a backup.");
    fs::remove(record);
    // A missing install can still be repaired by reimporting its original package.
    fs::remove_all(library.content(original.id));
    expect(library.importMod(source,progress).id==original.id,"A missing profile could not be repaired.");

#ifdef _WIN32
    // Exercise both the .ini.tmp boundary and a final .ini beyond MAX_PATH.
    for (size_t length : {259u,260u,263u,267u}) {
        const auto tail=fs::path("history")/original.id/(original.digest+".ini.tmp");
        const auto fixed=(root/"x"/tail).native().size()-1;
        if (fixed>=length) continue;
        const auto home=root/std::string(length-fixed,'x');
        Manager deep(home,root/"vanilla");
        const auto base=deep.importMod(source,progress);
        const auto clone=deep.clone(base.id,"Patch target",progress);
        put(deep.profile(clone.id)/"Options.ini","my settings");
        const auto updated=deep.applyPatch(clone.id,patch,progress);
        expect(updated.digest!=base.digest,"Patch did not change the cloned profile.");
        Manager reopened(home,root/"vanilla");
        reopened.restore(clone.id,base.digest,progress);
        expect(reopened.preview(clone.id).mount.digest==base.digest &&
               reopened.preview(base.id).mount.digest==base.digest &&
               get(reopened.profile(clone.id)/"Options.ini")=="my settings",
               "Rollback on a long Windows path changed profile contents or preferences.");
    }
#endif
}

void profileIdentity(const fs::path &root)
{
    Manager library(root/"identity-library",root/"identity-vanilla");
    put(root/"identity-source/Data/INI/Test.ini","base");
    put(root/"identity-source/Data/INI/Keep.ini","unchanged");
    Progress progress;
    const auto original = library.importMod(root/"identity-source",progress);
    put(library.profile(original.id)/"Options.ini","personal settings");
    put(library.profile(original.id)/"Hotkeys.ini","custom keys");
    put(library.profile(original.id)/"Save/History.sav","history");
    library.rename(original.id,"My base");
    auto first = library.clone(original.id,"First variant",progress);
    auto second = library.clone(original.id,"Second variant",progress);
    expect(first.id != original.id && second.id != first.id && library.read().mods.size() == 3,
           "Clones did not receive independent identities.");
    expect(fs::equivalent(library.content(first.id)/"Data/INI/Test.ini",library.content(original.id)/"Data/INI/Test.ini"),
           "Clone did not share unchanged content.");
    expect(get(library.profile(first.id)/"Options.ini") == "personal settings" &&
           !fs::exists(library.profile(first.id)/"Save") && !fs::exists(library.profile(first.id)/"Replays"),
           "Clone settings or history isolation failed.");
    expect(get(library.profile(first.id)/"Hotkeys.ini")=="custom keys", "Clone omitted custom hotkey preferences.");
    put(library.profile(first.id)/"Hotkeys.ini","independent keys");
    expect(get(library.profile(original.id)/"Hotkeys.ini")=="custom keys", "Clone shared writable hotkey preferences.");
    put(root/"identity-patch/Data/INI/Test.ini","changed");
    library.applyPatch(first.id,root/"identity-patch",progress);
    expect(fs::equivalent(library.content(first.id)/"Data/INI/Keep.ini",library.content(original.id)/"Data/INI/Keep.ini"),
           "Patching a clone copied unchanged base files instead of sharing them.");
    expect(get(library.content(original.id)/"Data/INI/Test.ini") == "base" &&
           get(library.content(second.id)/"Data/INI/Test.ini") == "base" &&
           library.read().find(first.id)->label() == "First variant", "Patch changed a sibling or profile name.");
    library.importMod(root/"identity-source",progress,first.id);
    expect(library.read().find(first.id)->digest == original.digest && library.read().find(first.id)->label() == "First variant",
           "Explicit replacement selected a matching sibling.");
    expect(library.importMod(root/"identity-source",progress).id == original.id,
           "Regular reimport failed to deduplicate.");
    progress.cancel = true;
    rejected([&]{library.clone(original.id,"Cancelled",progress);});
    expect(library.read().mods.size() == 3,"Cancelled clone was published.");
    progress.cancel = false;
    const auto versions = library.history(first.id);
    auto changed = std::find_if(versions.begin(),versions.end(),[&](const ProfileVersion &v){return v.rules.digest != original.digest;});
    expect(changed != versions.end(),"Updating a clone discarded its previous pinned rules.");
    library.restore(first.id,changed->fingerprint,progress);
    expect(get(library.content(first.id)/"Data/INI/Test.ini")=="changed" &&
           library.read().find(first.id)->label()=="First variant" &&
           get(library.profile(first.id)/"Options.ini")=="personal settings", "Restoring a version changed profile identity or preferences.");
    library.restore(first.id,original.digest,progress);
    expect(get(library.content(first.id)/"Data/INI/Test.ini")=="base", "Could not restore the original profile files.");
    library.remove(first.id,true,{});
    expect(get(library.content(second.id)/"Data/INI/Test.ini") == "base" &&
           get(library.profile(original.id)/"Save/History.sav") == "history", "Removing a clone changed its sibling.");
    rejected([&]{library.rename(original.id,"bad\nname");});
    rejected([&]{library.rename(original.id,"   ");});
    Manager reopened(library.root(),root/"identity-vanilla");
    expect(reopened.read().find(original.id)->label() == "My base", "Profile name did not survive restart.");
    reopened.remove(original.id,false,{});
    const auto existing = reopened.importMod(root/"identity-source",progress);
    expect(existing.id == second.id && !reopened.read().find(original.id) &&
           get(reopened.profile(original.id)/"Save/History.sav") == "history",
           "A normal reimport revived a removed profile despite an installed duplicate.");
}

void emptyArchives(const fs::path &root)
{
    Manager library(root/"empty-archive-library",root/"base");
    Progress progress;
    auto empty=[](unsigned size, unsigned boundary) {
        std::string out="BIGF"+little(size)+std::string(4,'\0');
        for (int i=3; i>=0; --i) out.push_back(char(boundary>>(i*8)));
        return out;
    };
    const auto header=empty(16,16);
    const auto marker=empty(24,23)+std::string("L225\0\0\0\0",8);
    const auto source=root/"Empty placeholders";
    put(source/"Rules.big",big("Data\\INI\\Useful.ini","actual rules"));
    put(source/"Empty.big",header);
    put(source/"Placeholder.gib",marker);
    const auto imported=library.importMod(source,progress);
    const auto mount=inspect(library.content(imported.id));
    expect(mount.entries==1 && mount.archives.size()==3 && mount.contains("data/ini/useful.ini"),
           "Valid empty BIG placeholders lost the actual mod content.");
    const auto raw=root/"OnlyEmpty.big";
    put(raw,marker);
    rejected([&]{library.importMod(raw,progress);});
    auto damaged=marker; damaged.back()=1;
    for (const auto &bad : {empty(16,15),empty(24,24)+std::string("L225\0\0\0\0",8),
                           damaged,header+"trailing",marker.substr(0,23)}) {
        put(source/"Placeholder.gib",bad);
        rejected([&]{library.importMod(source,progress);});
    }
    expect(inspect(library.content(imported.id)).digest==imported.digest,
           "Malformed empty BIG damaged the working profile.");
    // A familiar filename must never enable general duplicate acceptance.
    const auto name=std::string("Maps\\MapCache.ini");
    const auto offset=16+2*(9+unsigned(name.size()));
    auto be=[](unsigned n) { std::string out; for (int i=3;i>=0;--i) out.push_back(char(n>>(8*i))); return out; };
    const auto duplicate=std::string("BIGF")+little(offset+6)+be(2)+be(offset)+
        be(offset)+be(3)+name+'\0'+be(offset+3)+be(3)+name+'\0'+"oldnew";
    for (const auto *filename : {"Unrecognized.big","!!!SHW_Intrnl_Maps.gib"}) {
        const auto path=root/filename;
        put(path,duplicate);
        rejected([&]{library.importMod(path,progress);});
    }
}

void genLauncherFolders(const fs::path &root)
{
    Manager library(root/"genlauncher-library",root/"base");
    Progress progress;
    const auto mod=root/"genlauncher-source/GLM/C&C Shockwave";
    const auto base=mod/"1.201 GenLauncher Fix 1";
    const auto patch=mod/"Patches/C&C Shockwave Public Beta/1.25 Beta 8";
    const auto addon=mod/"Addons/Control Bar/1.0";
    const auto old=big("Data\\INI\\Base.ini","unchanged base");
    const auto update=big("Data\\INI\\Updated.ini","patch rules");
    put(base/"!Shw_ini.gib",old);
    put(base/"Data/Movies/Intro.bik","base movie");
    put(base/"Launcher.exe","MZ");
    put(base/"!Shw_ini.gib.GOF","original camera backup");
    put(patch/"!Shw_ini.gib",update);
    put(patch/"!!!SHW_Intrnl_Main.gib",big("Data\\Generals.str",
        "Version:Format2\n\"ShockWave V1.25 Beta 8, Zerohour Version %d.%d\"\nEND\n"));
    put(addon/"!!ControlBar.big",big("Window\\ControlBar.wnd","optional"));
    put(mod/"Executables/Helper/1.0/Native.ini","not game content");
    put(mod/"unfinished.GLTC/!Incomplete.gib",big("Data\\INI\\Incomplete.ini","partial"));
    const auto exact=library.importMod(base,progress);
    const auto imported=library.importMod(mod,progress);
    expect(library.importMod(fs::path(mod.u8string()+"/"),progress).digest==imported.digest,
           "GenLauncher discovery changed with a trailing directory separator.");
    expect(imported.digest==exact.digest &&
           get(library.content(imported.id)/"!Shw_ini.gib")==old &&
           !fs::exists(library.content(imported.id)/"!!ControlBar.big") &&
           !fs::exists(library.content(imported.id)/"!Incomplete.gib"),
           "GenLauncher parent mixed base, patch, add-on or incomplete versions.");
    const auto copy=library.clone(imported.id,"Beta clone",progress);
    put(library.profile(imported.id)/"Save/Kept.sav","base save");
    put(library.profile(copy.id)/"Save/Kept.sav","clone save");
    // Selecting a patch's parent is safe only while it contains one version.
    const auto changed=library.applyPatch(copy.id,patch.parent_path(),progress);
    expect(changed.digest!=imported.digest && changed.name=="ShockWave 1.25 Beta 8" &&
           get(library.content(copy.id)/"!Shw_ini.gib")==update &&
           get(library.content(copy.id)/"Data/Movies/Intro.bik")=="base movie" &&
           get(library.content(imported.id)/"!Shw_ini.gib")==old &&
           get(library.profile(imported.id)/"Save/Kept.sav")=="base save" &&
           get(library.profile(copy.id)/"Save/Kept.sav")=="clone save",
           "GenLauncher patch lost unchanged files or changed its sibling profile.");
    const auto before=get(library.root()/"Mods.ini");
    put(mod/"1.201 older/!Shw_ini.gib",old);
    rejected([&]{library.importMod(mod,progress);});
    rejected([&]{library.importMod(mod.parent_path(),progress);});
    rejected([&]{library.importMod(mod/"unfinished.GLTC",progress);});
    put(patch.parent_path()/"1.25 Beta 7/!Shw_ini.gib",old);
    rejected([&]{library.applyPatch(copy.id,patch.parent_path(),progress);});
    put(mod/"Addons/Second option/1.0/!!Second.big",big("Data\\INI\\Option.ini","option"));
    rejected([&]{library.importMod(mod/"Addons",progress);});
    expect(get(library.root()/"Mods.ini")==before && inspect(library.content(copy.id)).digest==changed.digest,
           "Ambiguous GenLauncher selection changed a working profile.");
    // Version folders remain selectable even when other versions coexist.
    expect(library.importMod(base,progress).digest==imported.digest,
           "Explicit GenLauncher base version was not selectable.");
    const auto option=library.importMod(addon.parent_path(),progress);
    expect(inspect(library.content(option.id)).archives.size()==1,
           "Explicit GenLauncher add-on parent did not select its single version.");
    const auto legacy=root/"genlauncher-source/GenLauncherModifications/Another Mod";
    put(legacy/"1.0/Data/INI/OnlyLoose.ini","loose base");
    put(legacy/"Patches/Fix/1.0/Data/INI/OnlyLoose.ini","optional patch");
    const auto loose=library.importMod(legacy,progress);
    expect(get(library.content(loose.id)/"Data/INI/OnlyLoose.ini")=="loose base",
           "Historical GenLauncher folder or loose-only base discovery failed.");
    Manager reopened(library.root(),root/"base");
    reopened.select(imported.id);
    reopened.select(copy.id);
    expect(reopened.preview(imported.id).mount.digest==imported.digest &&
           reopened.preview(copy.id).mount.digest==changed.digest,
           "GenLauncher profile selection changed after reopening.");
}

void patching(const fs::path &root)
{
    Manager library(root/"patch-library",root/"base");
    Progress p;
    const auto source = root/"Example Mod", patch = root/"update.zip";
    put(source/"Data/INI/Rules.ini","old");
    put(source/"Data/INI/Keep.ini","untouched");
    put(source/"Models.gib",big("Art\\W3D\\Old.w3d","old"));
    const auto base = library.importMod(source,p,{},FilePriority::Game,WaterRendering::Disabled,
                                        CloudRendering::Disabled);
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
    expect(library.applyPatch(old.id,patch,p).digest == patched.digest, "Cannot patch an independent profile to an existing version.");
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
    put(root/"!Shw_INI.gib",big("Data\\INI\\Object\\ArmorGeneral.ini","other"));
    auto other = library.importMod(root/"!Shw_INI.gib",p);
    rejected([&]{library.applyPatch(other.id,patch,p);});
    const auto beta=root/"PB2";
    put(beta/"!!Rotr_Intrnl_AI.gib",big("Data\\Scripts\\New.scb","PB2"));
    put(beta/"!!Rotr_Intrnl_INI.gib",big("Data\\INI\\Beta.ini","PB2"));
    put(beta/"!!Rotr_Intrnl_Main.gib",big("Art\\W3D\\Model.w3d","model"));
    put(beta/"!!Rotr_Intrnl_Eng.gib",strings("ROTR 1.87 PB 2.0"));
    const auto standalone=library.importMod(beta,p);
    expect(library.preview(standalone.id).mount.blocker.find("1.86")!=std::string::npos,
           "PB2 without its parent did not explain how to install the missing base.");
    rejected([&]{library.select(standalone.id);});
    rejected([&]{library.applyPatch(base.id,beta,p);});
    const auto retained=library.clone(base.id,"Original",p);
    auto updated = library.applyPatch(base.id,patch,p);
    library.select(base.id);
    std::string id;
    const auto data = library.launch(false,id);
    library.ready();
    expect(id==base.id && data.family==ModFamily::RiseOfTheReds && updated.name=="Rise of the Reds 1.86" &&
           data.title==updated.name && data.contains("Data/Audio/Tracks/ROTR_Shell.mp3") &&
           data.members.at("data/ini/rules.ini")==0 && data.archives.size()==5,
           "The combined ROTR release lost its version, priority or base content.");

    const auto han=root/"Hanpatch";
    put(han/"!!!!!!!!!Hanpatch_v331_Core.big",big("Data\\INI\\Han.ini","33.1"));
    put(han/"!!!!!!!!!Hanpatch_v331_Lang.big",big("Data\\Generals.str",
        "Version:Format2\r\n\"ZH V%d.%02d, ROTR 1.87 PB 2.0, Hanpatch v33.1\"\r\nEND\r\n"));
    const auto epa=root/"EPA";
    put(epa/"!!!!!!!!!!ROTRJapan3BPack1.big",big("Data\\INI\\Japan.ini","Japan"));
    put(epa/"!!!!!!!!!!ROTRJapan3BPack3.big",strings("ROTR 1.87 PB 2.0"));
    put(epa/"!!!!!!!!!!ROTRJapanScripts.big",big("Data\\Scripts\\SkirmishScripts.scb","EPA"));
    const auto pb=library.clone(base.id,"RotR",p);
    for (const auto &addOn:{han,epa}) {
        rejected([&]{library.applyPatch(pb.id,addOn,p);});
        expect(library.read().find(pb.id)->digest==updated.digest,"Wrong-base patch modified the target.");
    }
    const auto installed=library.applyPatch(pb.id,beta,p);
    const auto published=library.preview(pb.id).mount;
    expect(installed.name=="Rise of the Reds 1.87 PB 2.0" && installed.label()=="RotR" &&
           published.archives.size()==7 && published.contains("Data/Scripts/New.scb") &&
           !published.contains("Data/Scripts/AI.scb") && !published.contains("info.txt") &&
           published.contains("Data/INI/Rules.ini") && !fs::exists(library.content(pb.id)/"!Rotr_INI.gib") &&
           library.preview(base.id).mount.contains("Data/Scripts/AI.scb") &&
           library.preview(retained.id).mount.contains("info.txt"),
           "Applying PB2 left obsolete data in the clone or changed a base release.");
    expect(library.applyPatch(pb.id,beta,p).digest==installed.digest,"PB2 was not repeatable.");
    const auto h=library.clone(pb.id,"RotR with Hanpatch",p), e=library.clone(pb.id,"RotR EPA",p);
    const auto patched=library.applyPatch(h.id,han,p);
    const auto alliance=library.applyPatch(e.id,epa,p);
    const auto hm=library.preview(h.id).mount, em=library.preview(e.id).mount, original=library.preview(pb.id).mount;
    expect(patched.name=="Rise of the Reds 1.87 PB 2.0 + Hanpatch 33.1" && patched.label()==h.label() &&
           alliance.name=="Rise of the Reds 1.87 PB 2.0 + EPA" && alliance.label()==e.label() &&
           hm.contains("Data/INI/Han.ini") && !hm.contains("Data/INI/Japan.ini") &&
           em.contains("Data/INI/Japan.ini") && !em.contains("Data/INI/Han.ini") &&
           !original.contains("Data/INI/Japan.ini") && !original.contains("Data/INI/Han.ini") &&
           original.digest==published.digest,"Submod patch selection leaked between cloned profiles.");

    // A layered 1.86 profile must also suppress obsolete data in its 1.85 parent.
    PackageRules first;
    first.digest=retained.digest; first.version="1.85";
    library.configure(retained.id,first);
    fs::path staged=root/"staged-update";
    extract(patch,staged,p);
    PackageRules second;
    second.digest=inspect(staged).digest; second.version="1.86";
    second.requirements={library.pin(retained.id)};
    library.definePackage(second);
    const auto layered=library.importMod(patch,p);
    const auto copy=library.clone(layered.id,"Layered update",p);
    library.applyPatch(copy.id,beta,p);
    const auto view=library.preview(copy.id);
    expect(view.mount.archives.size()==published.archives.size() &&
           view.mount.members.size()==published.members.size() &&
           library.profileRules(copy.id).version=="1.87 PB 2.0" &&
           library.profileRules(layered.id).version=="1.86" &&
           !view.mount.contains("info.txt") && view.mount.contains("Data/Scripts/New.scb") &&
           !view.mount.contains("Data/Scripts/AI.scb"),"Updating a layered 1.86 exposed retired base files.");
}

void directImports(const fs::path &root)
{
    Manager manager(root/"direct", root/"base");
    Progress progress;
    const auto beta=root/"ShockWave Beta";
    put(beta/"!!!SHW_Intrnl_Main.gib",big("Data\\INI\\Shock.ini","settings"));
    put(beta/"!!!SHW_Intrnl_Art.gib",big("Art\\Textures\\Image.tga","art"));
    put(beta/"!!!SHW_Intrnl_Maps.gib",big("Maps\\Lagoon\\Lagoon.map","map"));
    const auto standalone=manager.importMod(beta,progress);
    const auto missing=manager.preview(standalone.id).mount.blocker;
    expect(missing.find("ShockWave 1.201")!=std::string::npos && missing.find("Apply Patch")!=std::string::npos,
           "The Beta 8 archive set alone did not identify its required base.");
    rejected([&]{manager.select(standalone.id);});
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

    auto data = big("Data\\INI\\Object\\CyberneticGeneral.ini","fixture");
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
    auto folder = root/"contra-folder";
    for (const auto &entry : files) put(folder/fs::u8path(entry.name),entry.data);
    auto folderMod = manager.importMod(folder,progress);
    expect(folderMod.digest == mod.digest && folderMod.id == mod.id,
           "Contra ZIP and folder imports select different content.");
    fs::rename(folder/"Wrapper/!ContraXBeta2_AI.ctr",folder/"Wrapper/!ContraXBeta2_AI.big");
    expect(manager.importMod(folder,progress).digest==mod.digest,"Mixed activated/raw Contra archives changed folder selection.");
    for (const auto &entry:files) {
        auto path=folder/fs::u8path(entry.name);
        auto activated=path; activated.replace_extension(".big");
        if (fs::exists(path) && path.extension()==".ctr" && fs::exists(manager.content(mod.id)/activated.filename())) fs::rename(path,activated);
    }
    expect(manager.importMod(folder,progress).digest==mod.digest,"Already activated Contra archives changed folder selection.");
    put(folder/"Wrapper/!!!ContraAddon.big",big("Data/INI/ContraAddon.ini","add-on"));
    const auto addon = manager.importMod(folder,progress);
    const auto addonMount = inspect(manager.content(addon.id));
    expect(addonMount.archives.size()==14 && addonMount.contains("Data/INI/ContraAddon.ini") &&
           !fs::exists(manager.content(addon.id)/"generals.ctr") && !fs::exists(manager.content(addon.id)/"Contra_Launcher.exe"),
           "Contra folder add-on import included launcher files or omitted game data.");
    auto optional=root/"contra-options";
    const auto fog=optional/"!!ContraXBeta2_DisableFogEffects.ctr";
    put(fog,big("Art/Textures/Fog.tga","fog option"));
    put(optional/"generals.ctr","MZ launcher");
    const auto explicitOption=manager.importMod(optional,progress);
    expect(inspect(manager.content(explicitOption.id)).archives.size()==1 &&
           manager.importMod(fog,progress).digest==explicitOption.digest,
           "Explicit known Contra data add-on was omitted or included the launcher.");
    put(root/"!!ContraXBeta2_DisableWaterEffects.ctr","MZ launcher");
    rejected([&]{manager.importMod(root/"!!ContraXBeta2_DisableWaterEffects.ctr",progress);});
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
    const auto ra3Data = big("Data\\INI\\Object\\GC_Soviet_Barracks.ini","fixture");
    auto rar = rarInstaller(ra3, ra3Data);
    put(installer, rar);
    mod = manager.importMod(installer, progress);
    expect(mod.name == "RA3 v1.0 Full" && inspect(manager.content(mod.id)).family == ModFamily::RA3 &&
           get(manager.content(mod.id)/ra3) == ra3Data,"RA3 extraction failed.");
    reject(installer, rarInstaller("../"+ra3, data));
    reject(installer, rar.substr(0, rar.size()-1));
    rar[rar.size()-12] ^= 1;
    reject(installer, rar);

    auto contra = contra009Files(data);
    auto smart = smartInstaller(contra,1,1);
    put(installer, smart);
    mod = manager.importMod(installer, progress);
    mount = inspect(manager.content(mod.id));
    expect(mod.name == "Contra 009 Final Patch 3" && mount.family == ModFamily::Contra &&
           mount.archives.size() == 15 && mount.loose.empty() &&
           get(manager.content(mod.id)/"!Contra009Final.big") == data,"Split cabinet import failed.");
    smart[smart.size()-40] ^= 1;
    reject(installer, smart);
    contra.push_back(contra.front());
    reject(installer,smartInstaller(contra));
    contra.pop_back();
    contra.erase(contra.begin());
    reject(installer,smartInstaller(contra)); // The loose INI must not enable a partial Contra set.
    reject(installer,"MZSmart Install Maker v. 5.04"+std::string(36,'\xff'));

    // A large directory, an empty INI and two continued records. Filtered
    // files must still consume their own bytes in the solid LZX stream.
    std::vector<SmartFile> generic = {
        {"Mod\\Art.big",data}, {"Mod\\Data\\INI\\Empty.ini",""},
        {"Mod\\Window\\Menus\\OptionsMenu.wnd","protected"}, {"Mod\\Data\\Patch.str","protected"},
        {"Launcher.exe","MZ",'0'}, {"Mod\\Data\\helper.dll","MZ"}, {"Unknown.ctr",data}
    };
    generic.resize(254,{"unused.tmp","skip"});
    generic.push_back({"Mod\\Data\\INI\\Rules.ini","rules",'0'});
    generic.push_back({"Mod\\Maps\\Sample\\Sample.map","map"});
    auto mixed = smartInstaller(generic,2,2);
    put(installer,mixed);
    mod = manager.importMod(installer,progress);
    const auto content = manager.content(mod.id);
    mount = inspect(content);
    expect(mount.family == ModFamily::Other && mount.archives.size() == 1 && mount.loose.size() == 3 &&
           get(content/"Art.big") == data && fs::file_size(content/"Data/INI/Empty.ini") == 0 &&
           get(content/"Data/INI/Rules.ini") == "rules" && get(content/"Maps/Sample/Sample.map") == "map",
           "Smart Install game files or cabinet IDs changed during filtering.");
    put(installer,smartInstaller({{"Data\\INI\\Only.ini","loose"}}));
    mod = manager.importMod(installer,progress);
    expect(get(manager.content(mod.id)/"Data/INI/Only.ini") == "loose","Loose-only Smart Install import failed.");
    put(installer,smartInstaller({{"Content.BIG",data}},0));
    mod = manager.importMod(installer,progress);
    expect(get(manager.content(mod.id)/"Content.BIG") == data,"Single cabinet BIG import failed.");

    // The first repeated file must match even when the final record is intact.
    auto repeated = mixed.rfind(std::string("254\0",4))-16;
    for (unsigned offset : {0u,4u,8u,16u}) {
        auto bad = mixed;
        bad.at(repeated+offset) ^= 1;
        reject(installer,bad);
    }
    auto badCount = mixed;
    badCount.at(badCount.find("256")+2) = 'x';
    reject(installer,badCount);
    reject(installer,smartInstaller({{"Data\\..\\Bad.ini","bad"}}));
    reject(installer,smartInstaller({{"@$&%01\\Bad.big",data}}));
    reject(installer,smartInstaller({{"Data\\Test.ini","bad",'9'}}));
    reject(installer,smartInstaller({{"A.big",data},{"a.big",data}}));
    reject(installer,smartInstaller({{"A\\one.big",data},{"B\\Data\\Two.ini","two"}}));
    reject(installer,smartInstaller({{"Launcher.exe","MZ"},{"generals.ctr","MZ"}}));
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
        const auto member = stem == "!ZHE8INI_99" ? "Data/INI/Object/America/Vehicles/StrykerICV.ini" :
                                                   "Data/INI/"+stem+".ini";
        add(stem+".ZhE",stem+".big",big(member,stem));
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
           data.contains("Data/INI/Object/America/Vehicles/StrykerICV.ini") && data.contains("Data/Scripts/SkirmishScripts.scb"),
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

void familyDetection(const fs::path &root)
{
    const struct {
        ModFamily family;
        const char *archive, *first, *second;
    } cases[] = {
        {ModFamily::Contra,"!!Contra010Final_Patch8.big","CyberneticGeneral.ini","AssaultGeneral.ini"},
        {ModFamily::RA3,"Red Alert 3-v2.big","GC_Alied_Airport.ini","GC_Soviet_Barracks.ini"},
        {ModFamily::Reborn,"Reborn_Omega_v2_Data.pak","Reborn.ini","USAVanilla.ini"},
        {ModFamily::ShockWave,"!!!Shock-Wave_1.30.gib","ArmorGeneral.ini","SalvageGeneral.ini"},
        {ModFamily::RiseOfTheReds,"Rise_of_the_Reds_2.0.big","Europe/Buildings/Barracks.ini","CountryFlags.ini"},
        {ModFamily::RedAlertRedux,"01_CCRARDXINI.gib","Allied/AlliedBuilding.ini","Soviet/SovietBuilding.ini"},
        {ModFamily::TiberianDawnRedux,"Tiberian Dawn Redux 2.tdr","GDI/GDIBuilding.ini","Nod/NodBuilding.ini"},
        {ModFamily::OperationFirestorm,"OFS_Beta_INI.big","SocomGeneral.ini","SecretWeaponGeneral.ini"},
        {ModFamily::ColdWarCrisis,"_470_cWc.big","Cold War Crisis/USA/Buildings/CWCusFortM2.ini",
         "Cold War Crisis/Russia/Infantry/CWCruInfAssault.ini"},
        {ModFamily::ZeroHourEnhanced,"!ZHE10INI_42.big","0Generic/105mmAntiTankMissile.ini","China/Vehicles/Macaque.ini"},
        {ModFamily::Revolution,"Generals-Revolution_4.big","RevolutionHulk.ini","RevolutionProp.ini"}
    };
    for (const auto &test : cases) {
        const auto input = root/"Detection"/test.archive;
        const auto archive = input/test.archive;
        const std::string objects = "Data/INI/Object/";
        put(archive,big("Data/INI/Weapon.ini","shared"));
        expect(inspect(input,nullptr,true).family == ModFamily::Other,"A filename alone enabled an adapter.");
        put(archive,big(objects+test.first,"first"));
        const auto named = inspect(input);
        expect(named.family == test.family && !named.title.empty() && inspect(input,nullptr,true).family == test.family,
               "Import and launch should recognize a renamed release with its object table.");
        fs::rename(archive,input/"unknown.big");
        expect(inspect(input).family == ModFamily::Other,"One borrowed file identified a whole conversion.");
        put(input/objects/test.second,"second");
        expect(inspect(input,nullptr,true).family == test.family,"Missed mixed loose and archived definitions.");
        expect(inspect(input,nullptr,true,{"unknown.big"}).family == ModFamily::Other,
               "Excluded archive contributed to compatibility detection.");
        fs::remove(input/"unknown.big");
        put(input/objects/test.first,"loose");
        expect(inspect(input).family == test.family,"Missed a loose-only conversion.");
    }

    const auto mixed = root/"MixedFamilies";
    put(mixed/"!ContraBand.big",big("Data/INI/Object/FlameGeneral.ini","borrowed"));
    put(mixed/"_469_CWC.big",big("Data/INI/CommandSet.ini","; unrelated"));
    expect(inspect(mixed).family == ModFamily::Other,"Matched a partial word or trusted an exact filename.");
    put(mixed/"_469_CWC.big",big("Data/INI/Object/Cold War Crisis/USA/Buildings/CWCusFortM2.ini","fort"));
    put(mixed/"!!ContraXBeta3_INI.big",big("Data/INI/Object/CyberneticGeneral.ini","general"));
    const auto conflict = inspect(mixed,nullptr,true);
    expect(conflict.family == ModFamily::Other && conflict.title.empty() && conflict.adapted.empty(),
           "A conflicting package selected an adapter by archive order.");

    // A partial patch may carry its identity only in the winning string table.
    const auto patch = root/"VersionOverride";
    put(patch/"!SHW_v2.gib",big("Data/Generals.str","Version:Format2\n\"ShockWave V2.0, test\"\nEND\n"));
    put(patch/"strings.big",big("Data/Generals.str","Version:Format2\n\"ShockWave V1.2, test\"\nEND\n"));
    expect(inspect(patch).title == "ShockWave 2.0","Read the lower-priority release label.");
    put(patch/"Data/Generals.str","Version:Format2\n\"Custom\"\nEND\n");
    expect(inspect(patch,nullptr,true).family == ModFamily::Other,"A hidden version label enabled an adapter.");

    // A pre-existing selection has no saved family, and its display name can
    // be unrelated to its content. No installer or import runs on this path.
    const auto user = root/"DetectedProfile", library = user/"generals-modernized";
    const std::string id = "1234567890abcdef12345678";
    const auto content = library/"mods"/id;
    put(content/"Cold-War_Crisis Remastered.big",big("Data/INI/Object/Cold War Crisis/USA/Buildings/CWCusFortTOW.ini","fort"));
    const auto digest = inspect(content).digest;
    put(library/"Mods.ini","[Mods]\nActiveMod="+id+"\nRemove=\nMod="+id+" "+digest+" 1 \"My copy\" \"\" mod\n"
        "DisplayName="+id+" \"Contra X\"\n");
    Manager manager(library,user);
    put(manager.profile(id)/"Save/Keep.sav","kept");
    std::string active;
    const auto mounted = manager.launch(false,active);
    manager.ready();
    expect(active == id && mounted.digest == digest && mounted.family == ModFamily::ColdWarCrisis &&
           manager.read().find(id)->label() == "Contra X" && get(manager.profile(id)/"Save/Keep.sav") == "kept",
           "Launch did not recognize an existing profile in place.");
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
    put(ofs/"!OFS_ALPHA_ini.big",big("Data/INI/Object/SocomGeneral.ini","test"));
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
    put(redux/"Data/INI/Object/Allied/AlliedBuilding.ini","; Allied buildings");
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
std::string waterSurface(bool reordered = false, unsigned mapping = 0x120300, const std::string &name = "OCEANFX")
{
    auto word = [](unsigned n) { return std::string{char(n),char(n>>8),char(n>>16),char(n>>24)}; };
    auto chunk = [&](unsigned type, const std::string &data, bool nested = false) {
        return word(type) + word(unsigned(data.size()) | (nested ? 0x80000000u : 0)) + data;
    };
    const auto zero = word(0), one = word(0x3f800000);
    std::string header(116,'\0');
    header.replace(0,4,word(0x40002));
    header.replace(8,10,"REFLECTION");
    header.replace(24,name.size(),name);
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

void tiledReflections(const fs::path &root)
{
    const auto input = root/"tiles";
    const auto loose = input/"Art/W3D/WtrGrid.w3d";
    auto chunk = [](unsigned id, const std::string &data, bool nested = false) {
        return little(id) + little(unsigned(data.size()) | (nested ? 0x80000000u : 0)) + data;
    };
    const auto zero = little(0);
    auto tile = [&](char index, unsigned flags, unsigned shader = 0, bool small = false) {
        const auto edge = little(small ? 0x41800000 : 0x43c80000); // 16 or 400 world units
        std::string header(116,'\0');
        header.replace(8,5,std::string("TILE")+index);
        header.replace(24,7,"WTRGRID");
        header.replace(40,8,little(2)+little(4));
        header.replace(88,8,edge+edge);
        auto mesh = chunk(0x1f,header) + chunk(2,zero+zero+zero+edge+zero+zero+zero+edge+zero+edge+edge+zero);
        mesh += chunk(0x28,little(1)+little(1)+little(2)+little(2));
        std::string shaders(32,'\0');
        shaders[5] = 3; // EnvBump is available, but only shader zero actually uses it.
        shaders[21] = 1;
        mesh += chunk(0x29,shaders);
        mesh += chunk(0x2a,chunk(0x2b,chunk(0x2d,little(flags)+std::string(28,'\0')),true),true);
        std::string textures;
        for (std::string name : {"Noise.tga","Sky.dds"})
            textures += chunk(0x31,chunk(0x32,name+'\0'),true);
        mesh += chunk(0x30,textures,true);
        auto stage = [&](unsigned id) { return chunk(0x48,chunk(0x49,little(id)),true); };
        mesh += chunk(0x38,chunk(0x39,zero)+chunk(0x3a,little(shader))+stage(0)+stage(1),true);
        return chunk(0,mesh,true);
    };
    // Models with a hierarchy and many meshes exceed the small quad scan limit.
    const auto first = chunk(0x100,std::string(9000,'\0'),true) + tile('A',0x120d00);
    const auto grid = first + tile('B',0x120d00);
    put(input/"art.big",big("Art\\W3D\\WtrGrid.w3d",grid));
    auto mod = inspect(input);
    expect(inspectEffects(input,"English").supportsWater() && mod.waterSummary().envBump &&
           mod.hideWaterModel("WtrGrid",true) && !mod.hideWaterModel("WtrGrid",false),
           "Sky-only EnvBump grid missed in an archive or preview.");
    mod.water = WaterRendering::Disabled;
    expect(mod.hideWaterModel("WtrGrid",true) && mod.hideWaterModel("WtrGrid",false),
           "Disabling mod water effects left a tiled EnvBump surface visible.");
    for (auto mapping : {0x120100u,0x121200u,0x120400u}) {
        put(loose,first+tile('B',mapping));
        expect(inspectEffects(input,"English").water.envBump && inspect(input).hideWaterModel("WtrGrid",true),
               "Loose world-space and environment tiles must also be detected.");
    }
    auto renamed = grid;
    for (auto pos = renamed.find("WTRGRID"); pos != renamed.npos; pos = renamed.find("WTRGRID"))
        renamed.replace(pos,7,"TILESET");
    Mount neutral;
    neutral.indexWaterModel("tileset",{renamed.begin(),renamed.end()});
    expect(!neutral.hideWaterModel("tileset",true),"A flat EnvBump mesh alone is insufficient.");
    for (auto pos = renamed.find("Noise.tga"); pos != renamed.npos; pos = renamed.find("Noise.tga"))
        renamed.replace(pos,9,"Water.tga");
    neutral.indexWaterModel("tileset",{renamed.begin(),renamed.end()});
    expect(neutral.hideWaterModel("tileset",true),"A water grid must not depend on a model name.");
    auto missingCorner = grid;
    missingCorner.replace(missingCorner.rfind(little(0x43c80000)),4,zero);
    for (const auto &invalid : {first+tile('B',0x120d00,1),first+tile('B',0x000d00),
                                first+tile('B',0x120d00,0,true),missingCorner,
                                grid.substr(0,grid.size()-1),std::string(9000,'x')}) {
        put(loose,invalid);
        expect(!inspectEffects(input,"English").water.layers && inspect(input).waterModels.empty(),
               "An unrelated or invalid mesh must veto the complete overlay, including an archive fallback.");
    }
}

void reflectionEffects(const fs::path &root)
{
    const auto input = root/"reflection";
    const auto name = "Art\\W3D\\OceanFx.w3d";
    const auto data = waterSurface();
    put(input/"art.big",big(name,data));
    put(input/"later.big",big(name,"not the winning model"));
    const auto mod = inspect(input);
    const auto on = WaterRendering::Enabled;
    const auto off = WaterRendering::Disabled;
    const auto overlay = mod.waterModel("OceanFX");
    expect(!mod.reduxArt && overlay.layers == 3 && inspectEffects(input,"English").water.replaceModern &&
           !mod.waterModel("OceanFxHull").layers && !mod.waterModel(nullptr).layers,
           "Did not recognize a repackaged reflection surface by its materials.");
    expect(!mod.hideWaterModel("OceanFx",false) && mod.hideWaterModel("OceanFx",true) &&
           !mod.hideWaterModel("OceanFxHull",true),"Only Modern replaces a projected reflection plane.");
    for (auto mode : {on,off}) {
        const WaterOverlay modernOnly{1,true,false};
        expect(overlay.hide(mode,true) && overlay.hide(mode,false) == (mode == off) &&
               modernOnly.hide(mode,true) && !modernOnly.hide(mode,false) &&
               !WaterOverlay{}.hide(mode,false) && !WaterOverlay{}.hide(mode,true),
               "Only the Classic EnvBump surface should respond to the mod setting.");
    }
    const auto loose = input/"Art/W3D/OceanFx.w3d";
    put(loose,waterSurface(true));
    expect(inspect(input).waterSummary().replaceModern && inspectEffects(input,"English").water.replaceModern,
           "Reflection detection must be independent of material pass order.");
    auto renamed = data;
    renamed.replace(renamed.find("WaterReflection2.DDS"),20,"RippleHeightMap1.tga");
    renamed.replace(renamed.find("watersurfacebubbles02.tga"),25,"cloud-reflection-haze.tga");
    renamed.replace(renamed.find("REFLECTION"),10,"FLAT_PLANE");
    put(loose,renamed);
    auto generic = inspect(input);
    expect(generic.hideWaterModel("oceanfx",true) && !generic.hideWaterModel("oceanfx",false),
           "A renamed water material needs no package or texture whitelist.");
    generic.water = off;
    expect(generic.hideWaterModel("oceanfx",true) && generic.hideWaterModel("oceanfx",false),
           "The disabled setting missed a renamed EnvBump water surface.");
    renamed.replace(renamed.find("water06"),7,"lava_06");
    renamed.replace(renamed.find("waterripples"),12,"molten_stone");
    put(loose,renamed);
    expect(!inspectEffects(input,"English").water.layers,"A non-water EnvBump quad must stay visible.");
    auto lava = waterSurface(false,0x121000);
    lava.replace(lava.find("water06"),7,"lava_06");
    lava.replace(lava.find("waterripples"),12,"molten_stone");
    lava.replace(lava.find("watersurfacebubbles02.tga"),25,"cloud-reflection-haze.tga");
    put(loose,lava);
    expect(!inspectEffects(input,"English").water.layers,"A shared reflection input must not classify lava as water.");
    put(loose,waterSurface(false,0x120400));
    const auto effects = inspectEffects(input,"English");
    const auto &unknown = effects.water;
    expect(unknown.layers == 3 && !effects.supportsWater() && !unknown.replaceModern && !unknown.envBump &&
           !unknown.hide(on,true) && !unknown.hide(off,true) && !unknown.hide(off,false),
           "A reflection without an identified EnvBump surface must stay visible.");
    auto different = data;
    different.replace(different.find("WaterReflection2.DDS"),20,"WaterReflection2.xyz");
    put(loose,different);
    expect(!inspectEffects(input,"English").water.replaceModern,"A shared bubbles texture is not sufficient to hide a layer.");
    Mount art;
    art.members["art/textures/effect.tga"] = 0;
    expect(art.preferTga("Effect.TGA","English") && !art.preferTga("effect.dds","English") &&
           !art.preferTga("other.tga","English"),"An authored TGA takes priority over a retail DDS only for the matching stem.");
    art.priority = FilePriority::Game;
    expect(!art.preferTga("effect.tga","English"),"Game priority must retain retail lookup.");
    art.priority = FilePriority::Mod;
    art.loose["art/textures/effect.dds"] = "custom.dds";
    expect(!art.preferTga("effect.tga","English"),"A mod DDS must remain available.");
    art.loose["data/german/art/textures/title.tga"] = "title.tga";
    expect(art.preferTga("title.tga","German") && !art.preferTga("title.tga","English"),
           "Localized overrides must be scoped to the selected language.");
    for (const auto &invalid : {data.substr(0,data.size()-1),data+data,std::string(9000,'a')}) {
        put(loose,invalid);
        expect(!inspectEffects(input,"English").water.layers && inspect(input).waterModels.empty(),
               "An invalid or compound model must not inherit the archived pass mask.");
    }
}

void startTestProfile(const fs::path &user)
{
#ifdef _WIN32
    // Match the ANSI path and trailing separator supplied by EarlyOptions.
    const auto path = WinSteam::engineFile(user.native());
    expect(!path.empty() && _putenv_s("ZH_USER_DATA_DIR",path.c_str())==0,"Cannot set the test user directory.");
    startup(path+"\\",false);
#else
    setenv("ZH_USER_DATA_DIR",user.c_str(),1);
    startup(user.string(),false);
#endif
}

#ifdef _WIN32
void windowsUserDirectory(const fs::path &root)
{
    // Pick a name representable on this Windows locale.
    for (const auto *name : {L"Jos\u00e9", L"\u0418\u0432\u0430\u043d", L"\u6771\u4eac"}) {
        const auto user = root/name;
        const auto path = WinSteam::engineFile(user.native());
        if (path.empty() || WinSteam::nativePath(path) != user.native()) continue;
        put(user/"Options.ini","Resolution = 1024 768\n");
        startTestProfile(user);
        expect(manager().root()==user/"generals-modernized","Startup changed the Windows user directory.");

        const auto folder = root/"sample-folder", archive = root/"sample.zip";
        put(archive,zip("Data/INI/Zip.ini"));
        put(folder/"Data/INI/Loose.ini","loose");
        put(folder/"Sample.big",big("Data/INI/Archive.ini","packed"));
        Progress progress;
        const auto zipped = manager().importMod(archive,progress);
        const auto unpacked = manager().importMod(folder,progress);
        const auto catalog = manager().read();
        expect(catalog.find(zipped.id) && catalog.find(unpacked.id) && catalog.mods.size()==2,
               "ZIP or folder import failed under a non-ASCII Windows user directory.");

        manager().select(unpacked.id);
        startTestProfile(user);
        expect(running()==unpacked.id && active(),"Could not start the imported mod.");
        const fs::path profile = WinSteam::nativePath(profileOverride());
        expect(fs::equivalent(profile,manager().profile(unpacked.id)) &&
               get(profile/"Options.ini")=="Resolution = 1024 768\n","Wrong Windows mod profile.");
        expect(get(WinSteam::nativePath(current().loose.at("data/ini/loose.ini")))=="loose" &&
               get(WinSteam::nativePath(current().archives.at(0)))==get(folder/"Sample.big"),
               "The engine could not open the imported files.");
        menuReady();
        startup(path+"\\",true);
        return;
    }
    std::cout << "SKIP Windows user directory test: no sample name fits the active code page.\n";
}
#endif

void reduxCampaigns(const fs::path &root)
{
    const std::string ini = "Campaign GLA\n CampaignNameLabel = CAMPAIGN:GLA\nEnd\n";
    const auto redAlert = root/"Allied", dawn = root/"GDI", other = root/"OtherStories";
    put(redAlert/"00_CCRARDXART.gib",big("Data/INI/Campaign.ini",ini));
    put(redAlert/"Data/INI/Object/Allied/AlliedBuilding.ini","; Allied buildings");
    put(dawn/"00_CCTDRDXART.tdr",big("Data/INI/Object/GDI/GDIBuilding.ini","; GDI buildings"));
    expect(!inspect(dawn,nullptr,true).campaignMenu,"Artwork alone changed the campaign menu.");
    put(dawn/"Data/INI/Campaign.ini",ini);
    put(other/"Data/INI/Campaign.ini",ini);
    const auto ra = inspect(redAlert,nullptr,true), td = inspect(dawn,nullptr,true);
    const auto *menu = ra.campaignMenu;
    expect(menu && menu == td.campaignMenu && menu->hideUnusedChallenge && menu->hideRetailCampaigns,
           "The Redux conversions did not share their campaign layout.");
    expect(std::string(menu->rows[0].slot) == "USA" && std::string(menu->rows[1].slot) == "China" &&
           std::string(menu->rows[2].slot) == "GLA" && std::string(menu->rows[2].label) == "GUI:Generals_Challenge" &&
           std::string(menu->rows[2].tooltip) == "TOOLTIP:Campaign3","Incorrect Special Operations route.");
    expect(!inspect(other,nullptr,true).campaignMenu && !inspect(redAlert).campaignMenu &&
           ra.adapted.empty() && td.adapted.empty() && ra.digest == inspect(redAlert).digest,
           "Campaign layout leaked into other mods or modified the imported data.");

    const auto user = root/"story-user";
    Manager library(user/"generals-modernized",user);
    Progress progress;
    const auto base = library.importMod(redAlert,progress);
    const auto parent = library.pin(base.id);
    put(root/"Addon/Data/INI/Other.ini","; inherit campaigns");
    for (const auto &source : {root/"Addon",other}) {
        const auto addon = library.importMod(source,progress);
        auto rules = library.profileRules(addon.id);
        rules.requirements = {parent};
        const auto layered = library.preview(addon.id,rules,true).mount;
        expect(layered.reduxArt && layered.campaignMenu == (source == other ? nullptr : menu),
               "The campaign menu did not follow the winning Campaign.ini.");
    }
    library.select(base.id,FilePriority::Game);
    startTestProfile(user);
    menuReady();
    expect(current().campaignMenu == menu,"The launch lost the campaign layout.");
    resolveFilePriority([](const char *name) { return std::string(name) == "data/ini/campaign.ini"; });
    expect(!current().campaignMenu,"The game won Campaign.ini but kept the mod's menu.");
}

// A single additive skylight quad, with the texture and shader bound to pass zero.
std::string bloomBoxPlane(const std::string &texture = "Skylight.tga", bool additive = true)
{
    auto chunk = [](unsigned type, const std::string &bytes, bool nested = false) {
        return little(type) + little(unsigned(bytes.size()) | (nested ? 0x80000000u : 0)) + bytes;
    };
    const auto zero = little(0), one = little(0x3f800000);
    std::string header(116,'\0'), shader(16,'\0');
    header.replace(8,5,"BOX01");
    header.replace(24,8,"BLOOMBOX");
    header.replace(40,8,little(2)+little(4));
    header.replace(88,8,one+one);
    shader[3] = additive ? 1 : 0;
    const auto vertices = zero+zero+zero+one+zero+zero+zero+one+zero+one+one+zero;
    const auto textures = chunk(0x30,chunk(0x31,chunk(0x32,texture+'\0'),true),true);
    const auto pass = chunk(0x38,chunk(0x3a,zero)+chunk(0x48,chunk(0x49,zero),true),true);
    return chunk(0,chunk(0x1f,header)+chunk(2,vertices)+chunk(0x29,shader)+textures+pass,true);
}

void bloomBoxEffects(const fs::path &root)
{
    const auto input = root/"ForGenerals", user = root/"bloom-user";
    const auto model = "Art/W3D/BloomBox.w3d";
    const auto plane = bloomBoxPlane();
    put(input/"0forGeneralsArt.big",big(model,plane));
    put(input/"Art/Textures/Skylight.tga","lighting");
    expect(inspect(input).modelAlias("rtb-bloombox").empty(),"Aliased a name without the mod's definitions.");
    put(input/"0forGeneralsINI.big",big("Data\\INI\\Object\\NaturePhenomenon.ini","; cloud objects"));
    auto data = inspect(input,nullptr,true);
    expect(data.hasBloomBox && inspectEffects(input,"English").bloomBox &&
           data.modelAlias("rtb-bloombox") == "bloombox" && data.modelAlias("rtb-bloombox_d").empty() &&
           data.modelAlias("rtb-bloombox.rtb-bloombox").empty() && data.modelAlias("bloombox").empty(),
           "Failed to limit the missing BloomBox alias to the original model.");
    const auto lighting = inspectEffects(input,"English");
    expect(!lighting.cloudTexture && lighting.supportsClouds() && !lighting.supportsWater(),
           "A supported Modern shadow switch does not require a Classic tile.");
    expect(!data.reduxArt && !data.campaignMenu && !data.replaceWaterOverlays(true) && data.controlsModernClouds(),
           "Sharing a lighting plane must not activate other Redux adapters.");
    put(input/"Art/W3D/RTB-BloomBox.w3d","a real replacement");
    expect(inspect(input).modelAlias("rtb-bloombox").empty(),"An authored RTB model must win.");
    fs::remove(input/"Art/W3D/RTB-BloomBox.w3d");
    for (const auto &other : {plane.substr(0,plane.size()-1),bloomBoxPlane("Other.tga"),
                             bloomBoxPlane("Skylight.tga",false),plane+plane,std::string(1,'x')}) {
        put(input/model,other);
        const auto override = inspect(input,nullptr,true);
        expect(!override.hasBloomBox && !inspectEffects(input,"English").bloomBox &&
               !override.controlsModernClouds() && override.modelAlias("rtb-bloombox").empty(),
               "An overridden, malformed or unrelated model inherited the archived overlay.");
    }
    fs::remove(input/model);

    Manager library(user/"generals-modernized",user);
    Progress p;
    const auto mod = library.importMod(input,p);
    library.select(mod.id);
    startTestProfile(user);
    menuReady();
    expect(current().hasBloomBox && !current().hideBloomBox() && current().allowsCloudShadows(true) &&
           current().modelAlias("rtb-bloombox") == "bloombox","Installed profile lost the overlay on launch.");
    for (auto clouds : {CloudRendering::Enabled,CloudRendering::Disabled})
        for (auto lighting : {BloomBoxRendering::Enabled,BloomBoxRendering::Disabled}) {
            manager().select(mod.id,{},{},clouds,lighting);
            expect(current().hideBloomBox() == (lighting == BloomBoxRendering::Disabled) &&
                   current().allowsCloudShadows(true) == (clouds == CloudRendering::Enabled) &&
                   current().allowsCloudShadows(false) && current().clouds == clouds &&
                   current().water == WaterRendering::Enabled && current().digest == mod.digest,
                   "BloomBox affected the shadow switch, water preference or save identity.");
        }
    startTestProfile(user);
    menuReady();
    expect(current().hideBloomBox() && !current().allowsCloudShadows(true) &&
           library.importMod(input,p).bloomBox == BloomBoxRendering::Disabled,
           "Restart or reimport lost the BloomBox setting.");
    const auto clone = library.clone(mod.id,"Independent lighting",p);
    expect(clone.bloomBox == BloomBoxRendering::Disabled,"Clone lost BloomBox settings.");
    manager().select(clone.id,{},{},{},BloomBoxRendering::Enabled);
    expect(current().hideBloomBox() && library.read().find(mod.id)->bloomBox == BloomBoxRendering::Disabled,
           "An inactive profile changed live lighting.");

    const auto child = root/"different-bloom";
    put(child/model,"different model");
    const auto patch = library.importMod(child,p);
    auto rules = library.profileRules(patch.id);
    rules.requirements = {library.pin(mod.id)};
    const auto layered = library.preview(patch.id,rules,true);
    expect(!layered.mount.hasBloomBox && layered.mount.modelAlias("rtb-bloombox").empty(),
           "An unrelated layer inherited BloomBox detection from the replaced parent file.");
    library.select(mod.id,FilePriority::Game);
    startTestProfile(user);
    resolveFilePriority([](const char *path) { return std::string(path) == "art/w3d/bloombox.w3d"; });
    expect(!current().hasBloomBox && !current().hideBloomBox() && !current().controlsModernClouds(),
           "Game file priority retained the displaced lighting model.");
    menuReady();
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
    expect(isBloomBoxModel("BloomBox") && isBloomBoxModel("bLoOmBoX") &&
           !isBloomBoxModel(nullptr) && !Mount{}.hideBloomBox(),"Incorrect cloud match.");
    for (auto model : {"","Bloom","BLOOMBOX_D","BloomBoxCrate","WaterReflect","Cloud"})
        expect(!isBloomBoxModel(model),"Unrelated model would be hidden as a cloud.");
    for (const std::string base : {"OceanWaterReflectionPlane","WaterReflectionPlane"})
        for (const std::string suffix : {"","Small","Long","Medium","Big","Huge"})
            expect(isReduxWaterPlane((base+suffix).c_str()),"Missed a Redux water obstacle.");
    for (auto name : {"","WaterReflection","WaterReflectionPlaneBridge","OceanWaterReflectionPlaneLonger","OceanRock"})
        expect(!isReduxWaterPlane(name),"Skipped an unrelated water obstacle.");
    expect(!isReduxWaterPlane(nullptr),"Matched a missing template.");

    const auto ini = root/"ini-only";
    put(ini/"Data/INI/Object/GDI/GDIBuilding.ini","; GDI buildings");
    const auto empty = inspectEffects(ini,"English");
    expect(!empty.supportsWater() && !empty.supportsClouds() && !empty.bloomBox,
           "INI-only packages must report unsupported effects without failing inspection.");
    put(ini/"Data/INI/Object/NOD/NODBuilding.ini","; Nod buildings");
    const auto redux = inspectEffects(ini,"English");
    expect(!redux.cloudTexture && !redux.bloomBox && redux.supportsClouds() &&
           inspect(ini).effectSummary("English").supportsClouds(),
           "The preview and mount must agree on Redux shadows without a custom tile.");
    const auto clouds = root/"clouds";
    put(clouds/"Art/W3D/BloomBox.w3d","unrelated model");
    expect(!inspectEffects(clouds,"English").cloudTexture,"A model name is not a cloud texture.");
    put(clouds/"Data/English/Art/Textures/TSCloudMed.dds","localized");
    expect(inspectEffects(clouds,"English").supportsClouds() && !inspectEffects(clouds,"French").supportsClouds(),
           "Cloud preview ignored the active language.");
    put(clouds/"Art/Textures/TSCloudMed.dds","neutral");
    expect(inspectEffects(clouds,"French").cloudTexture,"Missed a loose cloud texture.");

    const auto user = root/"water-user";
    Manager library(user/"generals-modernized",user);
    Progress p;
    put(root/"RA/00_CCRARDXART.gib",big("Art\\W3D\\OCNWATRREF_H.w3d",waterSurface(false,0x120300,"OCNWATRREF_H")));
    put(root/"TD/00_CCTDRDXART.tdr",big("Art\\W3D\\WATERREFLECT.w3d",waterSurface(false,0x120300,"WATERREFLECT")));
    put(root/"RA/Data/INI/Object/Allied/AlliedBuilding.ini","; Allied buildings");
    put(root/"TD/Data/INI/Object/GDI/GDIBuilding.ini","; GDI buildings");
    put(root/"Other/Art.big",big("Art\\W3D\\OCNWATRREF_H.w3d","ocean"));
    put(root/"RA/Clouds.big",big("Art\\Textures\\TSCloudMed.dds","clouds"));
    put(root/"RA/Art/W3D/BloomBox.w3d",bloomBoxPlane());
    put(root/"TD/Art/W3D/BloomBox.w3d",bloomBoxPlane());
    const auto ra = library.importMod(root/"RA",p);
    const auto preview = inspectEffects(library.content(ra.id),"English");
    expect(preview.supportsWater() && preview.cloudTexture && preview.supportsClouds() && preview.bloomBox &&
           inspect(library.content(ra.id)).effectSummary("English").cloudTexture,
           "The combined preview missed archived mod effects.");
    const auto td = library.importMod(root/"TD",p,{},FilePriority::Mod,WaterRendering::Disabled);
    const auto other = library.importMod(root/"Other",p);
    auto unrelated = inspect(library.content(other.id));
    expect(!unrelated.replaceWaterOverlays(true) && !unrelated.hideBloomBox(),
           "Affected an unrelated archive or Vanilla.");
    unrelated.clouds = CloudRendering::Disabled;
    unrelated.bloomBox = BloomBoxRendering::Disabled;
    expect(!unrelated.hideBloomBox() &&
           unrelated.allowsCloudShadows(false) && unrelated.allowsCloudShadows(true),
           "Disabling mod clouds hid another mod's models or generated shadows.");
    expect(library.read().find(ra.id)->water == WaterRendering::Enabled &&
           library.importMod(root/"TD",p).water == WaterRendering::Disabled,"Water options leaked or reset.");
    library.select(td.id);
    std::string id;
    const auto disabled = library.launch(false,id);
    library.ready();
    expect(disabled.hideWaterModel("WaterReflect",false) && disabled.hideWaterModel("WaterReflect",true) &&
           !disabled.hideWaterModel("WaterRipples",false) && disabled.digest == td.digest,
           "Disabling mod water effects must hide the EnvBump plane and keep local effects and save identity.");
    expect(disabled.clouds == CloudRendering::Enabled &&
           !disabled.hideBloomBox() && disabled.allowsCloudShadows(true),
           "A water-only catalog entry must retain Redux lighting and enable clouds.");
    const auto duplicate = library.importMod(root/"TD",p,{},{},{},CloudRendering::Disabled);
    expect(duplicate.id == td.id && duplicate.water == WaterRendering::Disabled &&
           library.read().find(td.id)->clouds == CloudRendering::Disabled,
           "Reimport failed to save clouds independently.");
    put(root/"TD/Data/INI/Extra.ini","update");
    const auto updated = library.importMod(root/"TD",p,td.id);
    expect(updated.water == WaterRendering::Disabled && updated.clouds == CloudRendering::Disabled,
           "Mod update reset rendering preferences.");
    library.select(ra.id);
    startTestProfile(user);
    menuReady();
    expect(current().replaceWaterOverlays(true) && !current().replaceWaterOverlays(false),
           "Only Modern Water should replace Redux water by default.");
    expect(!current().hideBloomBox() &&
           current().allowsCloudShadows(true) && current().allowsCloudShadows(false),
           "Redux must keep its lighting and allow shadows in both modes by default.");
    expect(!isReduxWaterOverlay("BLOOMBOX"),"Mistook a cloud for a water overlay.");
    manager().select(ra.id,{},{},{},BloomBoxRendering::Disabled);
    expect(current().hideBloomBox() && current().allowsCloudShadows(true) && current().allowsCloudShadows(false),
           "Disabling Redux lighting suppressed cloud shadows.");
    manager().select(ra.id,{},{},{},BloomBoxRendering::Enabled);
    manager().select(ra.id,{},{},CloudRendering::Disabled);
    expect(current().replaceWaterOverlays(true) && !current().replaceWaterOverlays(false) &&
           !current().hideBloomBox() &&
           !current().allowsCloudShadows(true) && current().allowsCloudShadows(false) &&
           current().digest == ra.digest && library.read().find(ra.id)->clouds == CloudRendering::Disabled &&
           library.read().find(ra.id)->water == WaterRendering::Enabled,
           "Live cloud preference changed water or save identity.");
    manager().select(ra.id,{},WaterRendering::Disabled,CloudRendering::Enabled);
    expect(current().replaceWaterOverlays(true) && current().hideWaterModel("OCNWATRREF_H",false) &&
           !current().hideBloomBox() && current().allowsCloudShadows(true) &&
           current().digest == ra.digest &&
           library.read().find(ra.id)->water == WaterRendering::Disabled,"Live water preference was lost.");
    manager().select(td.id,{},WaterRendering::Enabled);
    expect(current().water == WaterRendering::Disabled && !current().hideBloomBox() && current().allowsCloudShadows(true),
           "A pending mod selection affected the running mod.");
    startTestProfile(user);
    menuReady();
    expect(current().hideWaterModel("WaterReflect",true) && !current().hideWaterModel("WaterReflect",false) &&
           !current().hideBloomBox() &&
           !current().allowsCloudShadows(true) && current().allowsCloudShadows(false) &&
           current().digest == updated.digest,"TD Redux did not restore both settings on restart.");
    manager().select(td.id,{},WaterRendering::Disabled);
    expect(current().hideWaterModel("WaterReflect",false) && current().hideWaterModel("WaterReflect",true) &&
           !current().hideBloomBox() &&
           !current().allowsCloudShadows(true) && current().allowsCloudShadows(false) && current().digest == updated.digest &&
           library.read().find(ra.id)->water == WaterRendering::Disabled,
           "Disabling reflections changed clouds, save identity or another mod.");
    const auto reimported = library.importMod(root/"TD",p);
    expect(reimported.water == WaterRendering::Disabled &&
           reimported.clouds == CloudRendering::Disabled,"Lost the new preference on reimport.");
    startTestProfile(user);
    menuReady();
    expect(current().water == WaterRendering::Disabled && !current().hideBloomBox() && !current().allowsCloudShadows(true),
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
    put(input/"Data/INI/Object/Reborn.ini","; Reborn");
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
    // The optional cloud field follows water, including for a cloud-only change.
    for (auto suffix : {"", " auto", " auto auto", " auto preserve", " preserve preserve"}) {
        put(settings,std::string(legacy).insert(legacy.rfind(" mod")+4,suffix));
        const auto migrated = library.read();
        expect(migrated.find(id)->water == WaterRendering::Enabled &&
               migrated.find(id)->clouds == CloudRendering::Enabled &&
               migrated.find(id)->bloomBox == BloomBoxRendering::Enabled,
               "Legacy profiles must keep all mod effects enabled.");
    }
    library.select(id,{},{},{},BloomBoxRendering::Disabled);
    expect(get(settings).find(" mod auto auto disable-bloombox\n") != std::string::npos &&
           library.read().find(id)->water == WaterRendering::Enabled &&
           library.read().find(id)->clouds == CloudRendering::Enabled &&
           library.read().find(id)->bloomBox == BloomBoxRendering::Disabled,
           "Saving BloomBox alone displaced another effect.");
    put(settings,std::string(legacy).insert(legacy.rfind(" mod")+4," auto auto broken"));
    rejected([&]{library.read();});
    put(settings,legacy);
    library.select(id,{},{},CloudRendering::Disabled);
    expect(get(settings).find(" mod auto disable-clouds\n") != std::string::npos &&
           library.read().find(id)->water == WaterRendering::Enabled &&
           library.read().find(id)->clouds == CloudRendering::Disabled,
           "Saving clouds alone displaced the water preference.");
    library.select(id,{},WaterRendering::Disabled);
    expect(get(settings).find(" mod disable-reflections disable-clouds\n") != std::string::npos &&
           library.read().find(id)->clouds == CloudRendering::Disabled &&
           library.read().find(id)->bloomBox == BloomBoxRendering::Enabled,
           "Disabling water and clouds changed BloomBox.");
    library.select(id,{},{},{},BloomBoxRendering::Disabled);
    expect(get(settings).find(" mod disable-reflections disable-clouds disable-bloombox\n") != std::string::npos &&
           library.read().find(id)->bloomBox == BloomBoxRendering::Disabled,
           "Failed to save all three disabled effects.");
    put(settings,std::string(legacy).insert(legacy.rfind(" mod")+4," disable-reflections preserve"));
    library.select(id);
    expect(library.read().find(id)->water == WaterRendering::Disabled &&
           library.read().find(id)->clouds == CloudRendering::Enabled,
           "Migrating legacy clouds changed disabled water effects.");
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
    startTestProfile(user);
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
    put(library.root()/"Starting","another process startup marker");
    menuReady();
    expect(fs::exists(library.root()/"Starting"),"Repeated menuReady removed another startup marker.");
    fs::remove(library.root()/"Starting");
    startTestProfile(user);
    resolveFilePriority([](const char *path) { return std::string(path) == "data/ini/locomotor.ini"; });
    expect(!current().contains("Data/INI/Object/Extra.ini") && !current().adapted.count("data/ini/object/extra.ini") &&
           current().contains("Data/Cursors/Extra.ani"),"Mixed in objects that need the mod's locomotors.");
    menuReady();
    library.select(id,FilePriority::Mod);
    expect(current().priority == FilePriority::Game,"Changing the selection modified the running mount.");
    startTestProfile(user);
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
    put(input/"Data/INI/Object/Reborn.ini","; Reborn");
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
    auto &story = files["data/ini/campaign.ini"];
    story = "Campaign GLA_Gen\n PlayerFaction = CampaignSide\n Mission First\n"
            " DisplayName GUI:Opening\n PlayerFaction FactionGLA\n EnemyFaction1 FactionChina\n"
            " AllyFaction1 Ally\n EnemyFaction2 Second\n LocationNameLabelCM LOCATION:City\n"
            " WorldMapMarkerX 200\n WorldMapMarkerY 64\n End\nEnd\n"
            "Campaign TRAINING\nEnd\nCampaign CHALLENGE_1\nEnd\n";
    auto &challenge = files["data/ini/challengemode.ini"];
    challenge = "ChallengeGenerals\n GeneralPersona12\n PlayerTemplate = FactionGLA\n End\nEnd\n";
    adaptReborn(files);
    for (auto field : {"Campaign GLA_Gen", "ChapterButton = ButtonGLAGen", "MenuSlot = GEN_GLA",
                       "PlayerFaction = CampaignSide", "ChapterName = GUI:Opening", "ChapterPlayer = FactionGLA",
                       "ChapterLocation = LOCATION:City", "ChapterEnemy = FactionChina", "ChapterAlly = Ally",
                       "ChapterEnemy2 = Second", "ChapterMarkerX = 50%", "ChapterMarkerY = 25%",
                       "ChapterButton = ButtonTRAINING", "MenuSlot = TRAINING", "Campaign CHALLENGE_1\nEnd"})
        expect(story.find(field) != std::string::npos, "Missing Reborn campaign translation.");
    expect(challenge.find("GeneralPersona12") != std::string::npos &&
           challenge.find("PlayerTemplate = FactionGLA") != std::string::npos, "Lost the extra general.");
    expect(files[child].find("MaxHealth = 150") != std::string::npos &&
           files[child].find("InitialHealth = 90") != std::string::npos &&
           files[child].find("MaxHealth = 100") == std::string::npos &&
           files[parent].find("MaxHealth = 100") != std::string::npos,"Broken Reborn inheritance.");
    files[child] = "ObjectInherit Loop Loop\nEnd\n";
    rejected([&]{adaptReborn(files);});
}

bool realProfileChain(const fs::path &root, const fs::path &fixtures)
{
    // Optional private inputs remain read-only. A developer may supply an
    // extracted full base release through ZH_MOD_PROFILE_BASE.
    fs::path baseSource=fixtures/"ROTRBeta_185.zip";
    if (const char *provided=std::getenv("ZH_MOD_PROFILE_BASE"); provided && *provided) baseSource=fs::u8path(provided);
    const auto update=fixtures/"ROTR_187_PB_2_0.zip", childSource=fixtures/"Epa10Final_December2026";
    if (!fs::exists(baseSource) || !fs::exists(update) || !fs::exists(childSource)) {
        std::cout<<"SKIP profile chain: full RotR base, 1.87 package or EPA folder unavailable.\n";
        return false;
    }
    Manager library(root/"real-profile-library",root/"real-profile-vanilla");
    Progress p;
    auto base=library.importMod(baseSource,p);
    library.rename(base.id,"Fixture stable");
    put(library.profile(base.id)/"Options.ini","fixture preferences");
    put(library.profile(base.id)/"Save/Probe.sav","fixture history probe");
    const auto first=library.clone(base.id,"Fixture first",p), second=library.clone(base.id,"Fixture second",p);
    put(library.profile(first.id)/"Options.ini","first independent preferences");
    put(library.profile(second.id)/"Options.ini","second independent preferences");
    library.select(first.id,FilePriority::Mod,WaterRendering::Enabled,CloudRendering::Disabled);
    library.select(second.id,FilePriority::Mod,WaterRendering::Disabled,CloudRendering::Enabled);
    Manager reopened(library.root(),root/"real-profile-vanilla");
    for (const auto &id:{base.id,first.id,second.id,base.id}) {
        reopened.select(id);
        std::string active;
        const auto mount=reopened.launch(false,active);
        reopened.ready();
        expect(active==id && mount.digest==base.digest,"Fresh three-profile split lost identity or compatibility after switching.");
    }
    const auto profiles=reopened.read();
    expect(get(reopened.profile(base.id)/"Options.ini")=="fixture preferences" &&
           get(reopened.profile(first.id)/"Options.ini")=="first independent preferences" &&
           get(reopened.profile(second.id)/"Options.ini")=="second independent preferences" &&
           profiles.find(first.id)->water==WaterRendering::Enabled && profiles.find(first.id)->clouds==CloudRendering::Disabled &&
           profiles.find(second.id)->water==WaterRendering::Disabled && profiles.find(second.id)->clouds==CloudRendering::Enabled &&
           profiles.find(base.id)->water==WaterRendering::Enabled && profiles.find(base.id)->clouds==CloudRendering::Enabled,
           "Three fresh profile preferences leaked between variants.");
    std::cout<<"THREE_PROFILE_SWITCH PASS independent settings and identical content fingerprint\n";
    PackageRules baseRules; baseRules.digest=base.digest; baseRules.version=base.name;
    library.definePackage(baseRules);
    auto parent=base;
    if (base.name=="Rise of the Reds 1.85" && fs::exists(fixtures/"ROTR_Patch_186.zip")) {
        const auto staging=root/"raw-186";
        fs::create_directory(staging);
        extract(fixtures/"ROTR_Patch_186.zip",staging,p);
        const auto raw=inspect(staging);
        PackageRules upgrade; upgrade.digest=raw.digest; upgrade.version="1.86";
        upgrade.requirements={{base.digest,baseRules.version}};
        library.definePackage(upgrade);
        parent=library.importMod(fixtures/"ROTR_Patch_186.zip",p);
        expect(library.preview(parent.id).order.size()==2,"Raw patch manifest did not inherit its base.");
    }
    auto patch=library.importMod(update,p);
    PackageRules patchRules; patchRules.digest=patch.digest; patchRules.version="1.87 PB 2.0";
    patchRules.requirements={{parent.digest,library.packageRules(parent.digest).version}};
    patchRules.exclusions={{parent.digest,"!rotr_ai.gib"},{parent.digest,"!rotr_ini.gib"}};
    library.configure(patch.id,patchRules); library.definePackage(patchRules);
    auto child=library.importMod(childSource,p);
    PackageRules childRules; childRules.digest=child.digest; childRules.version="1.0";
    childRules.requirements={{patch.digest,patchRules.version}};
    childRules.providers["data/scripts/skirmishscripts.scb"]=child.digest;
    library.configure(child.id,childRules);
    const auto preview=library.preview(child.id);
    for (const auto &archive:preview.mount.archives) {
        const auto name=key(fs::path(archive).filename().string());
        expect(name!="!rotr_ai.gib" && name!="!rotr_ini.gib","Excluded parent archive survived the real chain.");
    }
    bool blocker=false, patchArchive=false;
    for (const auto &archive:preview.mount.archives) {
        const auto name=key(fs::path(archive).filename().string());
        blocker=blocker || name=="!rotr_blckr.gib";
        patchArchive=patchArchive || name=="!!rotr_patch.gib";
    }
    expect(blocker && patchArchive,"Required RotR blocker or 1.86 patch archive was excluded.");
    expect(preview.mount.archives.size()==20 && !preview.mount.contains("whatsthis.txt"),
           "The old RotR patch archive was indexed alongside its replacement.");
    for (const auto &member:preview.mount.members)
        expect(member.first.size()<14 || member.first.substr(member.first.size()-14)!="/chaparral.ini", "Obsolete Chaparral.ini remained in the mount index.");
    expect(preview.mount.sources.at("data/scripts/skirmishscripts.scb")==child.digest &&
           preview.mount.members.size()==22085 && library.read().find(base.id)->label()=="Fixture stable" &&
           library.read().find(first.id)->digest==base.digest && library.read().find(second.id)->digest==base.digest &&
           get(library.profile(first.id)/"Options.ini")=="first independent preferences" && !fs::exists(library.profile(first.id)/"Save"),
           "Real package chain or independent clone state differs from the baseline.");
    auto choices=childRules; choices.version="fixture alternative";
    library.configure(child.id,choices);
    library.restore(child.id,preview.mount.digest,p);
    expect(library.preview(child.id).mount.digest==preview.mount.digest,"Real profile could not restore exact recorded choices.");
    put(library.profile(child.id)/"Options.ini","EPA independent preferences");
    put(library.profile(child.id)/"Save/Probe.sav","EPA save probe");
    put(library.profile(child.id)/"Replays/Probe.rep","EPA replay probe");
    const auto affected=library.affectedProfiles(patch.digest);
    expect(std::find(affected.begin(),affected.end(),child.id)!=affected.end(),"Removal warning omitted the real EPA dependent.");
    library.remove(patch.id,true,{});
    Manager reopenedAfterRemoval(library.root(),root/"real-profile-vanilla");
    reopenedAfterRemoval.select(base.id);
    reopenedAfterRemoval.select(child.id);
    expect(reopenedAfterRemoval.preview(child.id).mount.digest==preview.mount.digest &&
           get(reopenedAfterRemoval.profile(base.id)/"Options.ini")=="fixture preferences" &&
           get(reopenedAfterRemoval.profile(base.id)/"Save/Probe.sav")=="fixture history probe" &&
           get(reopenedAfterRemoval.profile(child.id)/"Options.ini")=="EPA independent preferences" &&
           get(reopenedAfterRemoval.profile(child.id)/"Save/Probe.sav")=="EPA save probe" &&
           get(reopenedAfterRemoval.profile(child.id)/"Replays/Probe.rep")=="EPA replay probe",
           "Removing a parent discarded pinned packages or crossed profile settings/history.");
    std::cout<<"D5_PARENT_REMOVAL PASS affected profile listed, parent/child reopened, independent settings and history retained\n";
    std::cout<<"PROFILE_CHAIN "<<preview.order.size()<<" layers "<<preview.mount.archives.size()<<" archives "
             <<preview.mount.members.size()<<" members "<<preview.mount.digest<<'\n';
    return true;
}

bool realPatch(const fs::path &root)
{
    const auto basePath=std::getenv("ZH_MOD_PATCH_BASE"), patchPath=std::getenv("ZH_MOD_PATCH_SOURCE");
    if (!basePath || !*basePath || !patchPath || !*patchPath ||
        !fs::exists(fs::u8path(basePath)) || !fs::exists(fs::u8path(patchPath))) {
        std::cout<<"SKIP set ZH_MOD_PATCH_BASE and ZH_MOD_PATCH_SOURCE to original base/patch inputs\n";
        return false;
    }
    Manager manager(root/"patch-fixture-library",root/"base");
    Progress progress;
    const auto base=manager.importMod(fs::u8path(basePath),progress,{},FilePriority::Mod);
    const auto original=inspect(manager.content(base.id));
    const auto patched=manager.clone(base.id,"Patched fixture",progress);
    const auto sibling=manager.clone(base.id,"Unchanged fixture",progress);
    const std::array<std::string,3> ids={base.id,patched.id,sibling.id};
    for (size_t i=0;i<ids.size();++i) {
        put(manager.profile(ids[i])/"Options.ini","fixture options "+std::to_string(i));
        put(manager.profile(ids[i])/"Save/Probe.sav","fixture save "+std::to_string(i));
        put(manager.profile(ids[i])/"Replays/Probe.rep","fixture replay "+std::to_string(i));
        manager.select(ids[i]);
    }
    const auto changed=manager.applyPatch(patched.id,fs::u8path(patchPath),progress);
    expect(changed.id==patched.id && changed.digest!=base.digest,"Real patch did not update only its target profile.");
    const auto updated=inspect(manager.content(patched.id));
    for (const auto &archive:updated.archives) {
        const auto name=key(fs::u8path(archive).filename().u8string());
        if (name!="!!!shw_intrnl_maps.gib" && name!="!!!shw_intrnl_maps.big") continue;
        const auto data=get(fs::u8path(archive));
        expect(changed.name=="ShockWave 1.25 Beta 8","Real ShockWave beta retained the base version title.");
        expect(data.size()==32827928 && static_cast<unsigned char>(data[11])==193,
               "Known ShockWave beta archive was not normalized to its 193 unique records.");
        // Independently normalized original: only the index changes; every
        // payload offset, length and byte remains the publisher's original.
        expect(updated.fileDigests.at(name)=="02e199ba62bde33e3dc0e43dc52b3d72a37799ecd877eb02c10d288d75eace4e",
               "ShockWave beta normalization changed payload bytes or the expected canonical index.");
        expect(updated.archives.at(updated.members.at("maps/mapcache.ini"))==archive,
               "ShockWave beta MapCache did not override the base.");
        // The final repeated entry is the newer 309390-byte map cache.
        expect(data.find(std::string("\x01\xd0\x27\xd4\x00\x04\xb8\x8e",8)+"Maps\\MapCache.ini")!=data.npos,
               "ShockWave beta normalization did not retain the final MapCache record.");
    }
    auto winner=[&](const std::string &name) {
        return key(fs::u8path(updated.archives.at(updated.members.at(name))).filename().u8string());
    };
    if (const auto expected=std::getenv("ZH_MOD_PATCH_STRINGS_PROVIDER"))
        expect(winner("data/generals.str")==key(expected),"Unexpected real patch language provider.");
    if (const auto expected=std::getenv("ZH_MOD_PATCH_RULES_PROVIDER"))
        expect(winner("data/ini/gamedata.ini")==key(expected),"Unexpected real patch rules provider.");
    Manager reopened(manager.root(),root/"base");
    for (size_t i=0;i<ids.size();++i) {
        reopened.select(ids[i]);
        const auto mount=reopened.preview(ids[i]).mount;
        expect(mount.digest==(ids[i]==patched.id ? changed.digest : base.digest),
               "Reopened real patch profile lost its exact fingerprint.");
        if (ids[i]!=patched.id)
            expect(mount.archives.size()==original.archives.size() && mount.entries==original.entries,
                   "Real patch changed an unpatched sibling inventory.");
        expect(get(reopened.profile(ids[i])/"Options.ini")=="fixture options "+std::to_string(i) &&
               get(reopened.profile(ids[i])/"Save/Probe.sav")=="fixture save "+std::to_string(i) &&
               get(reopened.profile(ids[i])/"Replays/Probe.rep")=="fixture replay "+std::to_string(i),
               "Real patch crossed profile preferences or history.");
    }
    const auto versions=reopened.history(patched.id);
    expect(std::any_of(versions.begin(),versions.end(),[&](const ProfileVersion &v){return v.fingerprint==base.digest;}),
           "Real patch did not retain its pre-patch version.");
    reopened.restore(patched.id,base.digest,progress);
    expect(reopened.preview(patched.id).mount.digest==base.digest &&
           get(reopened.profile(patched.id)/"Save/Probe.sav")=="fixture save 1",
           "Real patch version restore lost content or match history.");
    std::cout<<"PATCH_FIXTURE base="<<base.digest<<" patched="<<changed.digest
             <<" archives="<<original.archives.size()<<"->"<<updated.archives.size()
             <<" entries="<<original.entries<<"->"<<updated.entries
             <<" clone/sibling/reopen/restore/preferences/history PASS\n";
    return true;
}

void revolutionLaunch(const fs::path &root, const Mod &mod, const Mount &imported)
{
    // Reopen an existing selection. There is no patch step or installer on the launch path.
    Manager reopened(root/"library",root/"base");
    const std::string damage = "data/ini/damagefx.ini", weapons = "data/ini/object/weaponobjects.ini";
    const auto fx = get(imported.loose.at(damage)), objects = get(imported.loose.at(weapons));
    std::string id;
    const auto launched = reopened.launch(false,id);
    reopened.ready();
    expect(id == mod.id && launched.digest == mod.digest && imported.adapted.empty() &&
           launched.family == ModFamily::Revolution && launched.adapted.size() == 2,
           "Revolution launch changed the package identity or missed its runtime fixes.");
    // Compare both full translations with the independently tested 3.00 patch.
    const auto &fixedFx = launched.adapted.at(damage), &fixedObjects = launched.adapted.at(weapons);
    expect(checksum(fixedFx) == 0xb487d937 && checksum(fixedObjects) == 0xd26ffe8e,
           "Revolution damage effects or invisible drone differ from the tested fix.");
    expect(get(imported.loose.at(damage)) == fx && get(imported.loose.at(weapons)) == objects,
           "Revolution launch changed the installed INIs.");

    // A user fix to one file must not disable the other fix or be overwritten.
    const auto copy = root/"revolution-variants";
    put(copy/damage,fx);
    put(copy/weapons,objects);
    expect(inspect(copy,nullptr,true).adapted.empty(),"Applied Revolution fixes to another mod.");
    put(copy/"data/ini/object/RevolutionHulk.ini","; marker");
    put(copy/damage,fixedFx);
    const auto partial = inspect(copy,nullptr,true);
    expect(partial.adapted.size() == 1 && partial.adapted.at(weapons) == fixedObjects,
           "Revolution did not respect a corrected DamageFX.ini.");
    put(copy/weapons,fixedObjects);
    expect(inspect(copy,nullptr,true).adapted.empty(),"Reapplied a completed Revolution patch.");
    auto edited = objects;
    edited.back() = ' ';
    put(copy/weapons,edited);
    put(copy/damage,fx);
    const auto custom = inspect(copy,nullptr,true);
    expect(custom.adapted.size() == 1 && custom.adapted.at(damage) == fixedFx,
           "Revolution replaced a same-size customization or missed the original damage effects.");
}

bool realPackages(const fs::path &root, const fs::path &source, const std::string &suite)
{
    Manager manager(root/"library",root/"base");
    struct Fixture { const char *file, *digest; size_t archives, entries, loose; ModFamily family; };
    const std::vector<Fixture> original = {
        Fixture{"ShockWaveV1201.zip","c0149e5c366f620d74af3cd6a8e73a7539d2a42668e52cbfb795c707ac33442b",13,6642,10,ModFamily::ShockWave},
        Fixture{"ROTRBeta_185.zip","f67f0982f6427441bb0401f67f20f346bd36db18336a15748bea1268cfae2994",14,11807,1,ModFamily::RiseOfTheReds},
        Fixture{"Zero_Hour_Reborn_Omega_1.08_Setup.exe","16ae47f2b96bc769fe115a552cc303ca3c4808c708bdc516a63c33b53b115ceb",4,7535,88,ModFamily::Reborn}
    };
    // Expected digests come from independently extracted, data-only packages.
    const Fixture contra009{"Contra009Setup.exe","2552b0125e99dd685a78e8768907a0076f1226fe3b4173572faeb7048d4ec611",15,12196,0,ModFamily::Contra};
    const std::vector<Fixture> contraAndRA3 = {
        Fixture{"ContraXBeta2.zip","3a0ddadd6d086ee1fe55de4cdfd2437c20cb3f50403ce73fc20b0ffd5dc23262",13,14399,0,ModFamily::Contra},
        contra009,
        Fixture{"ra3_Installer_v10Full.exe","988f8ad9dbe6f689b4b6b1c7abed3269f7434cb88a8b430c37512b572f801b9d",1,2328,0,ModFamily::RA3}
    };
    const std::vector<Fixture> smartInstall = {
        contra009,
        Fixture{"RevolutionSetup.exe","eb912c099d26dd6ae300f37b47c3b034c7203c1211176443333406bb3223fa19",9,9146,2206,ModFamily::Revolution}
    };
    const auto &fixtures = suite == "--sim-fixtures" ? smartInstall :
                           suite == "--direct-fixtures" ? contraAndRA3 : original;
    for (const auto &f : fixtures) {
        if (!fs::exists(source/f.file)) {
            std::cout<<"SKIP fixture unavailable: "<<f.file<<'\n';
            return false;
        }
    }
    for (const auto &f : fixtures) {
        Progress p;
        auto mod = manager.importMod(source/f.file,p);
        auto data = inspect(manager.content(mod.id));
        expect(mod.digest==f.digest && data.entries==f.entries && data.archives.size()==f.archives &&
               data.loose.size()==f.loose && data.family==f.family, "Private fixture inventory mismatch.");
        if (f.family == ModFamily::Contra) {
            expect(data.modelAlias("abppatriot_ds") == "abppatriot_sd" &&
                   data.modelAlias("ubsalvf_sn") == "ubsalvf_ns" &&
                   data.modelAlias("ubsalvf_snd.ubsalvf_snd") == "ubsalvf_nsd.ubsalvf_nsd" &&
                   data.modelAlias("ubsalvf_sne.ubsalvf_sne") == "ubsalvf_nse.ubsalvf_nse",
                   "Contra snow variants not resolved from the original package.");
        }
        if (f.family == ModFamily::ShockWave || f.family == ModFamily::RiseOfTheReds) {
            const bool shock = f.family == ModFamily::ShockWave;
            auto member = shock ? "art/textures/snsuserinterface512_001.tga" : "data/audio/tracks/rotr_shell.mp3";
            auto provider = key(fs::path(data.archives.at(data.members.at(member))).filename().string());
            expect(provider == (shock ? "!!0shwptchicon.gib" : "!rotr_audio.gib"),"Wrong override winner.");
        }
        expect(mod.blocker.empty(), "Supported data was marked unavailable.");
        manager.select(mod.id);
        if (f.family == ModFamily::Revolution) revolutionLaunch(root,mod,data);
        std::cout << f.file << " " << mod.digest << '\n';
        const auto patch = source/"ROTR_Patch_186.zip";
        if (data.family == ModFamily::RiseOfTheReds && fs::exists(patch)) {
            auto updated = manager.applyPatch(mod.id,patch,p);
            expect(updated.id == mod.id && updated.name == "Rise of the Reds 1.86" &&
                   updated.digest == "d6a2657ae2218f80b8f10a2df828ae5141fa3febb0fe3a99d77ab16cd5d64293",
                   "Unexpected patched ROTR release.");
        }
    }
    return true;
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
        if (argc==2 && std::string(argv[1])=="--package-formats") {
            packageFormats(temp.path/"formats");
        } else if (argc==2 && std::string(argv[1])=="--patch-fixtures") {
            if (!realPatch(temp.path)) return 77;
        } else if (argc==2 && std::string(argv[1])=="--rollback-history") {
            rollbackHistory(temp.path);
        } else if (argc==2 && std::string(argv[1])=="--enospc") {
#ifdef _WIN32
            return 77;
#else
            noSpace(temp.path);
#endif
        } else if (argc == 2 && (std::string(argv[1]) == "--fixtures" || std::string(argv[1])=="--direct-fixtures" ||
                                 std::string(argv[1])=="--sim-fixtures" || std::string(argv[1])=="--profile-fixtures")) {
            auto directory = std::getenv("ZH_MOD_FIXTURES");
            if (!directory || !*directory) return 77;
            if (std::string(argv[1])=="--profile-fixtures") {
                if (!realProfileChain(temp.path,directory)) return 77;
            } else if (!realPackages(temp.path,directory,argv[1])) return 77;
        } else if (((argc==4 || argc==5) && std::string(argv[1])=="--prepare-game-test") ||
                   (argc==4 && std::string(argv[1])=="--prepare-effects-test")) {
            // Only accept an empty, newly allocated test profile.
            fs::path user = argv[2];
            expect(fs::is_directory(user) && fs::is_empty(user),"Game test requires an empty directory.");
            Manager manager(user/"generals-modernized",user);
            Progress progress;
            auto game = manager.importMod(argv[3],progress);
            if (std::string(argv[1])=="--prepare-effects-test") {
                // Same content digest, different effective files. Leave both profiles inactive.
                manager.clone(game.id,"Sibling",progress);
                put(temp.path/"Parent/Art/Textures/TSCloudMed.dds","preview");
                const auto parent = manager.importMod(temp.path/"Parent",progress);
                auto rules = manager.profileRules(game.id);
                rules.requirements.push_back(manager.pin(parent.id));
                manager.configure(game.id,rules);
                manager.select("");
            } else manager.select(game.id);
            if (argc==5) {
                const auto removed = manager.importMod(argv[4],progress);
                manager.remove(removed.id,false,{});
            }
            std::cout << game.id << '\n';
        } else {
#ifdef _WIN32
            windowsUserDirectory(temp.path/"windows-user");
#endif
            packageFormats(temp.path/"formats");
            synthetic(temp.path);
            rollbackHistory(temp.path);
            profileIdentity(temp.path);
            renamedPackages(temp.path);
            pinnedRecipes(temp.path);
            inheritedBlockers(temp.path);
            legacyRemoval(temp.path);
            restoreDeletedMod(temp.path);
            reclaimSpace(temp.path);
            reclaimDependencies(temp.path);
            moveProfile(temp.path);
            unicodeProfiles(temp.path);
            selectionVerification(temp.path);
            cloneTransactions(temp.path);
            packageResolution(temp.path);
            emptyArchives(temp.path);
            genLauncherFolders(temp.path);
            patching(temp.path);
            rotrPatch(temp.path);
            directImports(temp.path);
            zeroHourEnhanced(temp.path);
            modArtwork(temp.path);
            familyDetection(temp.path);
            modelCompatibility(temp.path);
            extendedCommands(temp.path);
            reflectionEffects(temp.path);
            tiledReflections(temp.path);
            reduxCampaigns(temp.path);
            bloomBoxEffects(temp.path);
            reduxEffects(temp.path);
            filePriority(temp.path);
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
