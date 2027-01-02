// SPDX-License-Identifier: GPL-3.0-or-later
#include "Common/ModManager.h"
#include "Common/ModProfile.h"
#include "Package.h"
#include "Storage.h"
#include "sha256.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#include "winsteam.h"
#include <windows.h>
#include <shlobj.h>
#endif

namespace Mods {
namespace {
std::unique_ptr<Manager> store;
Mount mount;
std::string activeId, notice;
bool restartRequested = false;
bool startupPending = false;

void check(bool ok, const char *reason)
{
    if (!ok) throw std::runtime_error(reason);
}

bool hex(const std::string &id, size_t n = 24)
{
    return id.size() == n && id.find_first_not_of("0123456789abcdef") == id.npos;
}

using Storage::plain;

void folder(const fs::path &path)
{
    plain(path);
    fs::create_directories(path);
    check(fs::is_directory(path), "Mod storage is unavailable.");
}

bool installedGame(const fs::path &path)
{
    return fs::exists(path/"INIZH.big") || fs::exists(path/"INI.big") ||
           fs::exists(path/"TexturesZH.big") || fs::exists(path/"Textures.big") ||
           fs::exists(path/"inizh.big") || fs::exists(path/"ini.big") || fs::exists(path/"textures.big");
}

std::string readLocation(const fs::path &file)
{
    plain(file);
    check(fs::is_regular_file(file) && fs::file_size(file)<=4096,
          "Mod storage is unavailable. Reconnect the drive and try again.");
    std::ifstream in(file,std::ios::binary);
    check(bool(in), "Cannot read the mod storage location.");
    return std::string(std::istreambuf_iterator<char>(in),{});
}

std::string storageName(const std::string &id) { return "generals-modernized-"+id; }

fs::path storedPackage(const std::vector<fs::path> &stores, const std::string &digest)
{
    for (const auto &root : stores) {
        const auto path = root/"packages"/digest;
        plain(path.parent_path());
        plain(path);
        if (fs::is_directory(path)) return path;
    }
    return {};
}

fs::path historyFolder(const fs::path &directory, const std::string &id)
{
    const auto path=directory/"history"/id;
#ifdef _WIN32
    // The 64-digit fingerprint plus .ini.tmp can cross MAX_PATH even when
    // the profile, packages and final .ini fit. Use the same absolute path
    // for writing and enumerating versions, including UNC storage.
    const auto &name=path.native();
    if (name.size()+1+64+8>=MAX_PATH && name.compare(0,4,L"\\\\?\\") && name.compare(0,4,L"\\\\.\\")) {
        if (name.compare(0,2,L"\\\\")==0) return L"\\\\?\\UNC\\"+name.substr(2);
        return L"\\\\?\\"+name;
    }
#endif
    return path;
}

void atomicWrite(const fs::path &file, const std::string &text)
{
    auto temp = file;
    temp += ".tmp";
    plain(file);
    plain(temp);
    fs::remove(temp);
    std::ofstream out(temp,std::ios::binary);
    out << text;
    out.close();
    check(bool(out), "Could not write mod settings.");
#ifdef _WIN32
    check(MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0,
          "Could not replace mod settings.");
#else
    fs::rename(temp,file);
#endif
}

void seed(const fs::path &vanilla, const fs::path &profile)
{
    if (fs::exists(profile)) return;
    folder(profile);
    std::ifstream settings(vanilla/"Options.ini");
    std::string line, preferences;
    while (std::getline(settings,line)) {
        auto sep = line.find('=');
        if (sep == line.npos) continue;
        auto name = key(line.substr(0,sep));
        name.erase(std::remove_if(name.begin(),name.end(),[](char c){return c==' ' || c=='\t';}),name.end());
        if (name=="resolution" || name=="windowmode" || name=="musicvolume" ||
            name=="sfxvolume" || name=="sfx3dvolume" || name=="voicevolume" || name=="gamma" ||
            name=="staticgamelod" || name=="classicgraphics")
            preferences += line + "\n";
    }
    if (!preferences.empty()) atomicWrite(profile/"Options.ini",preferences);
}

bool profileName(const std::string &name)
{
    // The entry gadget stores at most 96 UTF-16 units. Count decoded units,
    // not UTF-8 bytes, while rejecting malformed UTF-8 and control characters.
    if(name.empty() || name.size()>96*3) return false;
    size_t units=0;bool visible=false;
    for(size_t i=0;i<name.size();) {
        const auto first=static_cast<unsigned char>(name[i++]);
        uint32_t point=first;unsigned trailing=0;uint32_t minimum=0;
        if(first>=0xc2 && first<=0xdf) {point=first&31;trailing=1;minimum=0x80;}
        else if(first>=0xe0 && first<=0xef) {point=first&15;trailing=2;minimum=0x800;}
        else if(first>=0xf0 && first<=0xf4) {point=first&7;trailing=3;minimum=0x10000;}
        else if(first>=0x80) return false;
        if(i+trailing>name.size()) return false;
        for(unsigned part=0;part<trailing;++part) {
            const auto next=static_cast<unsigned char>(name[i++]);
            if((next&0xc0)!=0x80) return false;
            point=(point<<6)|(next&63);
        }
        if(point<minimum || point>0x10ffff || (point>=0xd800 && point<=0xdfff) || point<32 ||
           (point>=0x7f && point<0xa0) || point==0x2028 || point==0x2029) return false;
        units+=point>0xffff ? 2 : 1;
        if(units>96) return false;
        visible=visible || point!=' ';
    }
    return visible;
}

std::string clean(std::string s)
{
    for (char &c : s) if (static_cast<unsigned char>(c) < 32) c = ' ';
    if (s.size()>96) {
        size_t end=96;
        while(end && (static_cast<unsigned char>(s[end])&0xc0)==0x80) --end;
        s.resize(end);
    }
    return s;
}

std::string freshId(const Library &catalog)
{
    std::random_device random;
    for (;;) {
        std::ostringstream out;
        for (int i = 0; i < 3; ++i) out << std::hex << std::setfill('0') << std::setw(8) << uint32_t(random());
        const auto id = out.str();
        if (std::none_of(catalog.mods.begin(),catalog.mods.end(),[&](const Mod &m){return m.id == id;})) return id;
    }
}

std::string effectiveFingerprint(const std::string &digest, FilePriority priority)
{
    if (priority == FilePriority::Mod) return digest;
    Sha256 hash;
    const auto identity = "game-priority:"+digest;
    hash.Update(identity.data(),identity.size());
    unsigned char bytes[32]; char text[65];
    hash.Final(bytes); Sha256::Hex(bytes,text);
    return text;
}

std::string catalogRevision(const fs::path &directory)
{
    const auto path=directory/"Mods.ini";
    plain(directory);plain(path);
    if (!fs::exists(path)) return "missing";
    check(fs::is_regular_file(path) && fs::file_size(path)<=1024*1024, "Mod catalog is unavailable.");
    std::ifstream input(path,std::ios::binary);
    check(bool(input), "Cannot read mod catalog.");
    const auto text=std::string(std::istreambuf_iterator<char>(input),{});
    Sha256 hash;hash.Update(text.data(),text.size());
    unsigned char bytes[32];char result[65];hash.Final(bytes);Sha256::Hex(bytes,result);
    return result;
}

std::string recipeDigest(const PackageRules &rules)
{
    const auto text=serializeRules(rules);
    Sha256 hash; hash.Update(text.data(),text.size());
    unsigned char bytes[32]; char stamp[65]; hash.Final(bytes); Sha256::Hex(bytes,stamp);
    return stamp;
}

PackageRules freezeRecipes(const Manager &manager, const PackageRules &requested,
                          const std::function<std::string(const PackageRules &)> &record)
{
    std::map<std::string,PackageRules> cached;
    std::set<std::string> chain;
    std::function<PackageRules(const PackageRules &)> visit=[&](const PackageRules &rules) {
        check(!chain.count(rules.digest), "Cannot pin a dependency cycle.");
        const auto definition=serializeRules(rules);
        const auto found=cached.find(definition);
        if(found!=cached.end()) return found->second;
        chain.insert(rules.digest);
        auto pinned=rules;
        for(auto &parent:pinned.requirements) {
            const auto version=visit(manager.packageRules(parent.digest,parent.ruleStamp));
            parent.ruleStamp=record(version);
        }
        chain.erase(rules.digest);
        cached.emplace(definition,pinned);
        return pinned;
    };
    return visit(requested);
}

// Managed content is never edited in place. A clone shares file extents; patches
// construct a fresh tree and atomically replace only the selected profile.
void shareFiles(const fs::path &source, const fs::path &dest, Progress &progress)
{
    for (const auto &entry : fs::recursive_directory_iterator(source)) {
        Package::poll(&progress);
        plain(entry.path());
        if (entry.is_directory()) continue;
        check(entry.is_regular_file(), "Unsupported file in managed content.");
        const auto target = dest/entry.path().lexically_relative(source);
        folder(target.parent_path());
        std::error_code error;
        fs::create_hard_link(entry.path(),target,error);
        if (error) {
            check(fs::space(dest).available >= entry.file_size(), "Not enough free space for this clone.");
            fs::copy_file(entry.path(),target);
        }
        Package::advance(progress,entry.file_size());
    }
}

// A patch or clone can share files with several snapshots. Count an allocation
// once, and only when this cleanup would unlink its last directory entry.
struct ReclaimSize {
    std::map<Storage::FileId,uint64_t> links;

    uint64_t add(const fs::path &file)
    {
        const auto info = Storage::fileInfo(file);
        return info.links==1 || ++links[info.id]==info.links ? info.allocated : 0;
    }
};

std::set<std::string> archiveNames(const Mount &data)
{
    std::set<std::string> names;
    for (const auto &path : data.archives) names.insert(key(fs::path(path).filename().u8string()));
    return names;
}

// The 1.86 installer uses the same INI archive name as a full release, but
// lacks the models, audio and other base assets. Never publish it by itself.
bool rotr186Patch(const Mount &data)
{
    if (data.title != "Rise of the Reds 1.86" || data.archives.size() != 4) return false;
    const auto names=archiveNames(data);
    return names.count("!!rotr_patch.gib") && names.count("!rotr_ai.gib") &&
           names.count("!rotr_english.gib") && names.count("!rotr_ini.gib");
}

bool rotrPublicBeta(const std::set<std::string> &names)
{
    return names.count("!!rotr_intrnl_main.gib") && names.count("!!rotr_intrnl_ai.gib") &&
           names.count("!!rotr_intrnl_eng.gib") && names.count("!!rotr_intrnl_ini.gib");
}

// A patch may be imported first so a profile can be configured later. Only
// check the playable view, after applying its dependencies and exclusions.
std::string missingPatchBase(const Mount &data)
{
    const auto names=archiveNames(data);
    if (names.count("!!!shw_intrnl_main.gib") && names.count("!!!shw_intrnl_art.gib") &&
        names.count("!!!shw_intrnl_maps.gib") && !names.count("!shww3d.gib") && !names.count("!shwaudio.gib"))
        return "ShockWave Beta 8 needs the full ShockWave 1.201 mod. Clone that profile and use Apply Patch.";
    const bool beta=rotrPublicBeta(names);
    if (!beta && names.count("!!!!!!!!!hanpatch_v331_core.big") && names.count("!!!!!!!!!hanpatch_v331_lang.big"))
        return "Hanpatch 33.1 needs Rise of the Reds 1.87 PB 2.0. Clone that profile and use Apply Patch.";
    if (!beta && names.count("!!!!!!!!!!rotrjapan3bpack1.big") && names.count("!!!!!!!!!!rotrjapanscripts.big"))
        return "EPA 1.0 needs Rise of the Reds 1.87 PB 2.0. Clone that profile and use Apply Patch.";
    if (beta && !names.count("!rotr_w3d.gib") && !names.count("!rotr_audio.gib"))
        return "Rise of the Reds 1.87 PB 2.0 needs the full 1.86 mod. Clone that profile and use Apply Patch.";
    return {};
}

struct Staging {
    fs::path path;
    Staging(const fs::path &directory, const fs::path &source)
        : path(directory/("stage-" + std::to_string(std::random_device{}())))
    {
        if (fs::is_directory(source)) {
            auto parent = fs::weakly_canonical(directory);
            while (parent != parent.root_path()) {
                check(!fs::equivalent(source,parent), "Choose a mod folder outside the manager's parent tree.");
                parent = parent.parent_path();
            }
        }
        check(fs::create_directory(path), "Cannot create mod staging directory.");
    }
    ~Staging() { std::error_code ec; fs::remove_all(path,ec); }
};
} // namespace

const Mod *Library::find(const std::string &id) const
{
    for (const auto &m : mods) if (m.id == id && m.installed) return &m;
    return nullptr;
}

Manager::Manager(fs::path root, fs::path vanilla) :
    directory(fs::absolute(root).lexically_normal()), base(std::move(vanilla)) {}

void Manager::prepare() const
{
    plain(directory);
    auto p = fs::weakly_canonical(directory);
    while (p != p.root_path()) {
        check(!installedGame(p), "Choose mod storage outside the game installation.");
        p = p.parent_path();
    }
    folder(directory);
    folder(directory/"mods");
    folder(directory/"profiles");
    folder(directory/"packages");
    folder(directory/"package-rules");
    folder(directory/"profile-rules");
    folder(directory/"history");
    folder(directory/"rule-versions");
}

fs::path Manager::content(const std::string &id) const
{
    auto path = storage(id)/"mods"/id;
    plain(path.parent_path());
    plain(path);
    return path;
}

fs::path Manager::profile(const std::string &id) const
{
    auto path = storage(id)/"profiles"/id;
    plain(path.parent_path());
    plain(path);
    return path;
}

// Keep the catalog and recipes local. A missing drive must never redirect
// writes to a new, empty profile or to a different disk at the same mount.
fs::path Manager::storage(const std::string &id) const
{
    check(hex(id), "Invalid mod ID.");
    const auto file = directory/"locations"/(id+".ini");
    plain(file.parent_path());
    plain(file);
    if (!fs::exists(file)) return directory;
    const auto record = readLocation(file);
    check(record.size()>25 && hex(record.substr(0,24)) && record[24]=='\n' &&
          record.find('\0')==record.npos, "Invalid mod storage record.");
    const auto root = fs::u8path(record.substr(25));
    check(root.is_absolute() && root.lexically_normal()==root && root.filename()==storageName(id),
          "Invalid mod storage path.");
    plain(root);
    check(readLocation(root/"Storage.id")==record && fs::canonical(root)==root,
          "This drive does not contain the expected mod. Reconnect the original drive.");
    for (const auto *name : {"mods","profiles","packages"}) {
        plain(root/name);
        check(fs::is_directory(root/name), "The mod storage folder is incomplete.");
    }
    return root;
}

std::vector<fs::path> Manager::packageStores(const Library &catalog) const
{
    std::vector<fs::path> stores{directory};
    for (const auto &mod : catalog.mods) {
        try {
            const auto root = storage(mod.id);
            if (root!=directory) stores.push_back(root);
        } catch (const std::runtime_error &) {
            // An offline profile must not block unrelated mods or cleanup.
        }
    }
    return stores;
}

Library Manager::read() const
{
    Library catalog;
    auto path = directory/"Mods.ini";
    plain(directory);
    plain(path);
    if (!fs::exists(path)) return catalog;
    check(fs::file_size(path) <= 1024*1024, "Mod catalog is too large.");
    std::ifstream in(path);
    std::string line;
    std::set<std::string> ids;
    check(bool(std::getline(in,line)) && line=="[Mods]", "Cannot read Mods.ini.");
    while (std::getline(in,line)) {
        if (line.compare(0,10,"ActiveMod=")==0) catalog.selected=line.substr(10);
        else if (line.compare(0,7,"Remove=")==0) catalog.pendingRemoval=line.substr(7);
        else if (line=="DeleteProfile=1") catalog.deleteProfile=true;
        else if (line.compare(0,4,"Mod=")==0) {
            std::istringstream row(line.substr(4));
            Mod m;
            check(bool(row >> m.id >> m.digest >> m.installed >> std::quoted(m.name) >> std::quoted(m.blocker)) &&
                  hex(m.id) && hex(m.digest,64) && ids.insert(m.id).second, "Invalid mod catalog entry.");
            // Older catalogs omit this field and already use mod overrides.
            std::string priority;
            if (row >> priority) {
                check(priority == "game" || priority == "mod", "Invalid mod file priority.");
                if (priority == "game") m.priority = FilePriority::Game;
                std::string water;
                if (row >> water) {
                    // Both legacy "auto" and "preserve" enable the mod's Classic Water effects.
                    if (water == "disable-reflections") m.water = WaterRendering::Disabled;
                    else check(water == "auto" || water == "preserve", "Invalid water rendering setting.");
                    std::string clouds;
                    if (row >> clouds) {
                        // Both legacy choices kept the mod's clouds in Classic.
                        if (clouds == "disable-clouds") m.clouds = CloudRendering::Disabled;
                        else check(clouds == "auto" || clouds == "preserve", "Invalid cloud rendering setting.");
                        std::string bloomBox;
                        if (row >> bloomBox) {
                            if (bloomBox == "disable-bloombox") m.bloomBox = BloomBoxRendering::Disabled;
                            else check(bloomBox == "auto", "Invalid BloomBox rendering setting.");
                        }
                    }
                }
            }
            catalog.mods.push_back(m);
        } else if (line.compare(0,10,"RuleStamp=") == 0) {
            std::istringstream row(line.substr(10));
            std::string id, stamp;
            check(bool(row >> id >> stamp) && hex(stamp,64), "Invalid profile rule stamp.");
            auto it=std::find_if(catalog.mods.begin(),catalog.mods.end(),[&](const Mod &m){return m.id==id;});
            check(it!=catalog.mods.end(), "Missing profile for rule stamp.");
            it->ruleStamp=stamp;
        } else if (line.compare(0,12,"DisplayName=") == 0) {
            std::istringstream row(line.substr(12));
            std::string id, name;
            check(bool(row >> id >> std::quoted(name)), "Invalid profile display name.");
            auto it = std::find_if(catalog.mods.begin(),catalog.mods.end(),[&](const Mod &m){return m.id == id;});
            check(it != catalog.mods.end() && (name.empty() || profileName(name)), "Invalid profile display name.");
            it->displayName = name;
        } else throw std::runtime_error("Unrecognized entry in Mods.ini.");
    }
    check((catalog.selected.empty() || catalog.find(catalog.selected)) &&
          (catalog.pendingRemoval.empty() || catalog.find(catalog.pendingRemoval)) && in.eof(),
          "Invalid mod selection in Mods.ini.");
    return catalog;
}

void Manager::save(const Library &catalog) const
{
    std::ostringstream text;
    text << "[Mods]\nActiveMod=" << catalog.selected << "\nRemove=" << catalog.pendingRemoval << '\n';
    if (catalog.deleteProfile) text << "DeleteProfile=1\n";
    for (const auto &m : catalog.mods) {
        text << "Mod=" << m.id << ' ' << m.digest << ' ' << m.installed << ' '
             << std::quoted(m.name) << ' ' << std::quoted(m.blocker)
             << (m.priority == FilePriority::Game ? " game" : " mod");
        // Keep earlier fields explicit only when a later effect is overridden.
        const bool hideBloomBox = m.bloomBox == BloomBoxRendering::Disabled;
        if (m.water == WaterRendering::Disabled) text << " disable-reflections";
        else if (m.clouds == CloudRendering::Disabled || hideBloomBox) text << " auto";
        if (m.clouds == CloudRendering::Disabled) text << " disable-clouds";
        else if (hideBloomBox) text << " auto";
        if (hideBloomBox) text << " disable-bloombox";
        text << '\n';
        if (!m.ruleStamp.empty()) text << "RuleStamp=" << m.id << ' ' << m.ruleStamp << '\n';
        if (!m.displayName.empty()) text << "DisplayName=" << m.id << ' ' << std::quoted(m.displayName) << '\n';
    }
    atomicWrite(directory/"Mods.ini",text.str());
}

Mod Manager::importMod(const fs::path &file, Progress &progress, const std::string &replace,
                       std::optional<FilePriority> priority, std::optional<WaterRendering> water,
                       std::optional<CloudRendering> clouds, std::optional<BloomBoxRendering> bloomBox)
{
    prepare();
    auto catalog = read();
    const auto work = replace.empty() ? directory : storage(replace);
    Staging stage(work,file);
    extract(file,stage.path,progress);
    auto data = inspect(stage.path,&progress);
    if (!fs::exists(directory/"package-rules"/(data.digest+".ini"))) {
        std::optional<PackageRules> match;
        std::multiset<std::string> actual;
        for (const auto &file : data.fileDigests) actual.insert(file.second);
        for (const auto &entry : fs::directory_iterator(directory/"package-rules")) {
            plain(entry.path());
            const auto filename = entry.path().filename().string();
            if (filename.size()!=68 || filename.substr(64)!=".ini" || !hex(filename.substr(0,64),64)) continue;
            const auto candidate = packageRules(filename.substr(0,64));
            if (candidate.files.empty() || candidate.files.size()!=data.fileDigests.size()) continue;
            std::multiset<std::string> expected;
            for (const auto &file : candidate.files) expected.insert(file.second);
            if (expected != actual) continue;
            check(!match, "Several package versions match these renamed files. Import their canonical filenames instead.");
            match = candidate;
        }
        if (match) {
            Staging canonical(work,{});
            std::map<std::string,std::string> remaining = data.fileDigests;
            std::map<std::string,fs::path> paths;
            for (const auto &entry : fs::recursive_directory_iterator(stage.path)) if (entry.is_regular_file())
                paths.emplace(key(entry.path().lexically_relative(stage.path).generic_u8string()),entry.path());
            for (const auto &expected : match->files) {
                auto found = remaining.find(expected.first);
                if (found == remaining.end() || found->second != expected.second)
                    found = std::find_if(remaining.begin(),remaining.end(),[&](const auto &file){return file.second==expected.second;});
                check(found != remaining.end(), "Cannot identify a renamed package file.");
                const auto target = canonical.path/fs::u8path(expected.first);
                folder(target.parent_path());
                fs::rename(paths.at(found->first),target);
                remaining.erase(found);
            }
            data = inspect(canonical.path,&progress);
            check(data.digest == match->digest, "Renamed files do not reproduce the pinned package digest.");
            std::swap(stage.path,canonical.path);
        }
    }
    const auto rules = packageRules(data.digest);
    const bool hasManifest = fs::exists(directory/"package-rules"/(data.digest+".ini"));
    check(!rotr186Patch(data) || !rules.requirements.empty(),
          "Select Rise of the Reds 1.85 and use Apply Patch for this update, or import its pinned dependency rules first.");
    Mod next{{}, data.title.empty() ? clean(file.stem().u8string()) : data.title,
             data.digest, data.blocker};
    bool repair = false;
    if (!replace.empty()) {
        const auto *target = catalog.find(replace);
        check(target && replace != activeId && replace != catalog.pendingRemoval,
              "Switch to Vanilla before updating this profile.");
        next.id = replace;
    } else {
        // Several profiles can share a package. A removed profile may come
        // first in the catalog, but an installed copy takes precedence.
        const Mod *retained = nullptr;
        for (const auto &m : catalog.mods) {
            if (m.digest != data.digest) continue;
            if (!m.installed) {
                if (!retained) retained = &m;
                continue;
            }
            if (m.id == catalog.pendingRemoval) continue;
            next.id = m.id;
            if (fs::exists(content(m.id))) {
                bool intact = false;
                try { intact = inspect(content(m.id),&progress).digest == m.digest; }
                catch (const std::runtime_error &) { Package::poll(&progress); }
                if (intact) {
                    Package::poll(&progress);
                    if (priority || water || clouds || bloomBox) {
                        for (auto &entry : catalog.mods) if (entry.id == m.id) {
                            if (priority) entry.priority = *priority;
                            if (water) entry.water = *water;
                            if (clouds) entry.clouds = *clouds;
                            if (bloomBox) entry.bloomBox = *bloomBox;
                        }
                        save(catalog);
                    }
                    return *read().find(m.id);
                }
            }
            check(m.id != activeId, "Switch to Vanilla before repairing this profile.");
            repair = true;
            break;
        }
        if (next.id.empty()) {
            const auto *pending = catalog.find(catalog.pendingRemoval);
            check(!pending || pending->digest != data.digest, "Restart to finish removing this profile before importing it again.");
            next.id = retained ? retained->id : freshId(catalog);
        }
    }
    auto it = std::find_if(catalog.mods.begin(), catalog.mods.end(),[&](const Mod &m){return m.id==next.id;});
    if (it != catalog.mods.end()) { next.displayName = it->displayName; if (it->digest==next.digest) next.ruleStamp=it->ruleStamp; }
    next.priority = priority.value_or(it == catalog.mods.end() ? FilePriority::Mod : it->priority);
    next.water = water.value_or(it == catalog.mods.end() ? WaterRendering::Enabled : it->water);
    next.clouds = clouds.value_or(it == catalog.mods.end() ? CloudRendering::Enabled : it->clouds);
    next.bloomBox = bloomBox.value_or(it == catalog.mods.end() ? BloomBoxRendering::Enabled : it->bloomBox);
    auto accepted=rules;
    const bool sameVersion=it!=catalog.mods.end() && it->digest==data.digest;
    const bool preserveRecipe=sameVersion && (!it->ruleStamp.empty() || fs::exists(directory/"profile-rules"/(it->id+".ini")));
    if (preserveRecipe) accepted=savedRules(*it);
    if (hasManifest || preserveRecipe) {
        const auto resolved = resolve(next,stage.path,accepted,false,&progress);
        if (!resolved.conflicts.empty()) throw std::runtime_error(resolved.conflicts.front());
        accepted=freezeRecipes(*this,accepted,[&](const PackageRules &version){return storeRules(version);});
    }
    publish(catalog,next,stage.path,repair || next.id == replace,progress,hasManifest || preserveRecipe ? &accepted : nullptr);
    return *read().find(next.id);
}

std::string serializeRules(const PackageRules &rules)
{
    std::ostringstream out;
    out << "[PackageRules 1]\nPackage=" << rules.digest << "\nVersion=" << std::quoted(rules.version)
        << "\nAPI=" << rules.api << "\nOrdered=" << rules.ordered << '\n';
    for (const auto &r : rules.requirements) {
        out << "Require=" << r.digest << ' ' << std::quoted(r.version);
        if (!r.ruleStamp.empty()) out << ' ' << r.ruleStamp;
        out << '\n';
    }
    for (const auto &e : rules.exclusions) out << "Exclude=" << e.package << ' ' << std::quoted(e.path) << '\n';
    for (const auto &p : rules.files) out << "File=" << std::quoted(p.first) << ' ' << p.second << '\n';
    for (const auto &p : rules.providers) out << "Provider=" << std::quoted(p.first) << ' ' << p.second << '\n';
    return out.str();
}

PackageRules parseRules(const std::string &text)
{
    check(text.size() <= 1024*1024, "Package rules are too large.");
    std::istringstream input(text);
    std::string line;
    check(bool(std::getline(input,line)) && line == "[PackageRules 1]", "Unsupported package rules format.");
    PackageRules result;
    std::set<std::string> fields, requirements, exclusions;
    auto path = [](const std::string &name) {
        check(!name.empty() && name.size() <= 240 && std::none_of(name.begin(),name.end(),[](unsigned char c){return c < 32;}) &&
              key(name) == name && name.front() != '/' && name.find(':') == name.npos &&
              name.find("..") == name.npos, "Invalid package rule path.");
    };
    while (std::getline(input,line)) {
        if (line.empty()) continue;
        auto equals = line.find('=');
        check(equals != line.npos, "Invalid package rule.");
        auto field = line.substr(0,equals);
        std::istringstream row(line.substr(equals+1));
        if (field == "Require") {
            PackageRequirement r;
            check(bool(row >> r.digest >> std::quoted(r.version)) && hex(r.digest,64) &&
                  requirements.insert(r.digest).second, "Invalid or duplicate package requirement.");
            row >> std::ws;
            if (!row.eof()) check(bool(row >> r.ruleStamp) && hex(r.ruleStamp,64), "Invalid dependency rule revision.");
            result.requirements.push_back(r);
        } else if (field == "Exclude") {
            PackageExclusion e;
            check(bool(row >> e.package >> std::quoted(e.path)) && hex(e.package,64), "Invalid package exclusion.");
            path(e.path);
            check(exclusions.insert(e.package+":"+e.path).second, "Duplicate package exclusion.");
            result.exclusions.push_back(e);
        } else if (field == "File") {
            std::string name, digest;
            check(bool(row >> std::quoted(name) >> digest) && hex(digest,64), "Invalid package file digest.");
            path(name);
            check(result.files.emplace(name,digest).second, "Duplicate package file rule.");
        } else if (field == "Provider") {
            std::string name, digest;
            check(bool(row >> std::quoted(name) >> digest) && hex(digest,64), "Invalid required provider.");
            path(name);
            check(result.providers.emplace(name,digest).second, "Duplicate required provider.");
        } else {
            check(fields.insert(field).second, "Duplicate package rule field.");
            if (field == "Package") check(bool(row >> result.digest) && hex(result.digest,64), "Invalid package digest.");
            else if (field == "Version") check(bool(row >> std::quoted(result.version)) && result.version == clean(result.version), "Invalid package version.");
            else if (field == "API") check(bool(row >> result.api) && result.api == 1, "Unsupported package API version.");
            else if (field == "Ordered") {
                int order = -1;
                check(bool(row >> order) && (order == 0 || order == 1), "Invalid package ordering.");
                result.ordered = order != 0;
            } else throw std::runtime_error("Unknown package rule: " + field);
        }
        row >> std::ws;
        check(row.eof(), "Trailing data in package rule.");
    }
    check(hex(result.digest,64) && fields.count("API") && fields.count("Version"), "Incomplete package rules.");
    return result;
}

std::vector<PackageRules> parseRuleBundle(const std::string &text)
{
    check(!text.empty() && text.size() <= 1024*1024, "Package rules are too large or empty.");
    std::vector<PackageRules> result;
    std::set<std::string> definitions;
    size_t start=0;
    while (start < text.size()) {
        auto next=text.find("\n[PackageRules 1]",start+1);
        if (next!=text.npos) ++next;
        auto rules=parseRules(text.substr(start,next==text.npos ? next : next-start));
        check(definitions.insert(serializeRules(rules)).second, "Duplicate definition in package rule bundle.");
        result.push_back(std::move(rules));
        if (next==text.npos) break;
        start=next;
    }
    return result;
}

std::string Manager::exportRules(const PackageRules &rootRules) const
{
    std::string text;
    std::set<std::string> visited, chain;
    std::function<void(const PackageRules &)> visit=[&](const PackageRules &rules) {
        check(!chain.count(rules.digest), "Cannot export a dependency cycle.");
        const auto definition=serializeRules(rules);
        if (!visited.insert(definition).second) return;
        chain.insert(rules.digest);
        for (const auto &parent:rules.requirements) visit(packageRules(parent.digest,parent.ruleStamp));
        chain.erase(rules.digest);
        text+=definition;
    };
    visit(rootRules);
    check(text.size() <= 1024*1024, "Package rule bundle is too large.");
    return text;
}

fs::path Manager::packageContent(const std::string &digest) const
{
    check(hex(digest,64), "Invalid package digest.");
    const auto catalog = read();
    const auto path = storedPackage(packageStores(catalog),digest);
    if (!path.empty()) return path;
    // Upgrade an existing library lazily; original profile folders remain valid.
    for (const auto &m : catalog.mods) if (m.installed && m.digest == digest) return content(m.id);
    throw std::runtime_error("Missing package " + digest);
}

void Manager::exportRules(const std::string &id, const PackageRules &rules, const std::vector<std::string> &preview) const
{
    const auto catalog=read();
    check(catalog.find(id)!=nullptr, "Select an installed profile to export.");
    // Finish validation/serialization before opening any destination. Each
    // replacement uses the same atomic publication as the library catalog.
    const auto bundle=exportRules(rules);
    std::string report="Recipe revision: "+recipeDigest(rules)+"\n";
    for (const auto &line:preview) report+=line+"\n";
    const auto user=profile(id);
    folder(user);
    atomicWrite(user/"PackageRules.ini",bundle);
    if (!preview.empty()) atomicWrite(user/"PackageSources.txt",report);
}

PackageRules Manager::packageRules(const std::string &digest, const std::string &ruleStamp) const
{
    check(hex(digest,64), "Invalid package digest.");
    check(ruleStamp.empty() || hex(ruleStamp,64), "Invalid dependency rule revision.");
    const auto path = ruleStamp.empty() ? directory/"package-rules"/(digest+".ini") : directory/"rule-versions"/(ruleStamp+".ini");
    plain(path.parent_path());
    plain(path);
    if (!fs::exists(path)) {
        check(ruleStamp.empty(), "Pinned dependency rule revision is missing.");
        PackageRules rules; rules.digest = digest; return rules;
    }
    check(fs::file_size(path) <= 1024*1024, "Package rules are too large.");
    std::ifstream in(path,std::ios::binary);
    check(bool(in), "Cannot read package rules.");
    const auto text=std::string(std::istreambuf_iterator<char>(in),{});
    auto rules = parseRules(text);
    if (!ruleStamp.empty()) {
        Sha256 hash; hash.Update(text.data(),text.size());
        unsigned char bytes[32]; char actual[65]; hash.Final(bytes); Sha256::Hex(bytes,actual);
        check(ruleStamp==actual, "Pinned dependency rule revision changed.");
    }
    check(rules.digest == digest, "Package rule digest does not match its version.");
    return rules;
}

PackageRequirement Manager::pin(const std::string &id)
{
    prepare();
    const auto catalog=read();
    const auto *mod=catalog.find(id);
    check(mod != nullptr && id != catalog.pendingRemoval, "Select an installed parent profile.");
    const auto rules=freezeRecipes(*this,profileRules(id),[&](const PackageRules &version){return storeRules(version);});
    return {mod->digest,rules.version,storeRules(rules)};
}

PackageRules Manager::profileRules(const std::string &id) const
{
    const auto catalog = read();
    const auto *mod = catalog.find(id);
    check(mod != nullptr, "Select an installed profile.");
    return savedRules(*mod);
}

// Reinstalling a removed package must use the same choices recorded with its
// saves. Such a profile still has a catalog row but is hidden by Library::find.
PackageRules Manager::savedRules(const Mod &mod) const
{
    if (!mod.ruleStamp.empty()) return packageRules(mod.digest,mod.ruleStamp);
    const auto path = directory/"profile-rules"/(mod.id+".ini");
    plain(path.parent_path());
    plain(path);
    if (fs::exists(path)) {
        check(fs::file_size(path) <= 1024*1024, "Profile rules are too large.");
        std::ifstream in(path,std::ios::binary);
        check(bool(in), "Cannot read profile rules.");
        const auto text=std::string(std::istreambuf_iterator<char>(in),{});
        auto rules = parseRules(text);
        if (rules.digest == mod.digest) return rules;
    }
    return packageRules(mod.digest);
}

void Manager::definePackage(const PackageRules &rules)
{
    prepare();
    const auto valid = parseRules(serializeRules(rules));
    const auto path = directory/"package-rules"/(valid.digest+".ini");
    storeRules(valid);
    if (fs::exists(path)) { packageRules(valid.digest); }
    else {
        // Registering reusable rules must not silently change the effective
        // choices of profiles imported before those rules were available.
        const auto catalog = read();
        for (const auto &mod : catalog.mods) if (mod.installed && mod.digest == valid.digest) {
            const auto choices = directory/"profile-rules"/(mod.id+".ini");
            plain(choices);
            if (!fs::exists(choices)) atomicWrite(choices,serializeRules(profileRules(mod.id)));
        }
        atomicWrite(path,serializeRules(valid));
    }
}

PackagePreview Manager::preview(const std::string &id, const std::optional<PackageRules> &overrideRules, bool forLaunch, Progress *progress) const
{
    const auto catalog = read();
    const auto *mod = catalog.find(id);
    check(mod != nullptr, "Select an installed profile.");
    return resolve(*mod,content(id),overrideRules ? *overrideRules : profileRules(id),forLaunch,progress);
}

PackagePreview Manager::resolve(const Mod &mod, const fs::path &rootPath, const PackageRules &requestedRules,
                                bool forLaunch, Progress *progress) const
{
    Package::poll(progress);
    auto rootRules = parseRules(serializeRules(requestedRules));
    check(rootRules.digest == mod.digest, "Rules require a different root package version.");
    PackagePreview result;
    std::map<std::string,PackageRules> rules;
    std::map<std::string,std::set<std::string>> ancestors;
    std::vector<std::string> chain;
    std::set<std::string> done, definitions;
    auto effectiveRules=[](PackageRules value) {
        for (auto &dependency:value.requirements) dependency.ruleStamp.clear();
        return serializeRules(value);
    };
    std::function<void(const PackageRules &)> visit = [&](const PackageRules &r) {
        auto cycle = std::find(chain.begin(),chain.end(),r.digest);
        if (cycle != chain.end()) {
            std::string error = "Package dependency cycle: ";
            for (const auto &item : chain) error += item + " -> ";
            throw std::runtime_error(error+r.digest);
        }
        const bool shared=done.count(r.digest)!=0;
        if (shared)
            check(effectiveRules(rules.at(r.digest))==effectiveRules(r),
                  ("Incompatible dependency rule revisions for package "+r.digest+"; first "+recipeDigest(rules.at(r.digest))+"; requested "+recipeDigest(r)).c_str());
        if (!definitions.insert(serializeRules(r)).second) return;
        chain.push_back(r.digest);
        for (const auto &dependency : r.requirements) {
            try {
                const auto parent = packageRules(dependency.digest,dependency.ruleStamp);
                check(dependency.version.empty() || dependency.version == parent.version,
                      ("Required package version "+dependency.version+" does not match "+(parent.version.empty() ? "unversioned definition" : parent.version)).c_str());
                packageContent(parent.digest);
                visit(parent);
                ancestors[r.digest].insert(parent.digest);
                ancestors[r.digest].insert(ancestors[parent.digest].begin(),ancestors[parent.digest].end());
            } catch (const std::exception &e) {
                throw std::runtime_error(r.digest + " -> " + dependency.digest + " (" + dependency.version + "): " + e.what());
            }
        }
        chain.pop_back();
        if (shared) return;
        rules[r.digest] = r;
        result.order.push_back({r.digest,r.version,recipeDigest(r)});
        done.insert(r.digest);
    };
    visit(rootRules);
    std::vector<PackageExclusion> requestedExclusions;
    std::set<std::string> matchedExclusions;
    for (const auto &entry : rules) for (const auto &e : entry.second.exclusions) {
        check(ancestors[entry.first].count(e.package) != 0, "An exclusion must name an inherited package.");
        requestedExclusions.push_back(e);
    }
    // Validate full package pins before filtering. Exclusions happen before any
    // archive is opened, so obsolete objects cannot reappear in directory scans.
    std::map<std::string,Mount> layers;
    std::map<std::string,std::set<std::string>> replacedArchives;
    bool replaced = false;
    for (auto it = result.order.rbegin(); it != result.order.rend(); ++it) {
        const auto &version = *it;
        const auto location = version.digest == mod.digest ? rootPath : packageContent(version.digest);
        const auto validated = Package::fingerprint(location,progress);
        check(validated.digest == version.digest, ("Package digest changed: " + version.digest).c_str());
        for (const auto &file : rules.at(version.digest).files) {
            const auto found = validated.fileDigests.find(file.first);
            check(found != validated.fileDigests.end() && found->second == file.second, "Pinned package file digest changed.");
        }
        std::vector<std::string> excluded;
        std::set<std::string> files;
        for (const auto &e : requestedExclusions) {
            if (version.digest != e.package && !ancestors[e.package].count(version.digest)) continue;
            if (files.empty()) for (const auto &entry:validated.fileDigests) files.insert(entry.first);
            if (files.count(e.path)) {
                excluded.push_back(e.path);
                matchedExclusions.insert(e.package+":"+e.path);
            }
        }
        // A patch replaces a same-path archive as a whole, as Apply Patch
        // does on disk. Mounting both leaks members deleted by the patch
        // (e.g. the previous !!Rotr_Patch.gib in the 1.85 -> 1.86 update).
        // Independent add-ons still participate in normal conflict resolution.
        for (const auto &name : replacedArchives[version.digest]) {
            if (validated.fileDigests.count(name) && std::find(excluded.begin(),excluded.end(),name)==excluded.end()) {
                excluded.push_back(name);
                replaced=true;
            }
        }
        auto layer=inspect(location,progress,forLaunch,excluded,false);
        for (const auto &path : layer.archives) {
            const auto name=key(fs::path(path).lexically_relative(location).generic_u8string());
            for (const auto &parent : ancestors[version.digest])
                replacedArchives[parent].insert(name);
        }
        layers.emplace(version.digest,std::move(layer));
    }
    for (const auto &e : requestedExclusions)
        check(matchedExclusions.count(e.package+":"+e.path) != 0,
              ("Excluded file is missing from inherited package "+e.package+": "+e.path).c_str());
    // Child first; explicit sibling order is last requirement first. One index
    // supplies opens, listings, provenance and the conflict preview.
    for (auto it = result.order.rbegin(); it != result.order.rend(); ++it) {
        const auto &layer = layers.at(it->digest);
        result.mount.entries += layer.entries;
        const size_t offset = result.mount.archives.size();
        result.mount.archives.insert(result.mount.archives.end(),layer.archives.begin(),layer.archives.end());
        auto source = [&](const std::string &path) {
            auto &providers = result.mount.overrides[path];
            if (std::find(providers.begin(),providers.end(),it->digest) == providers.end()) providers.push_back(it->digest);
            result.mount.sources.emplace(path,it->digest);
        };
        for (const auto &file : layer.members) {
            source(file.first);
            if (!result.mount.loose.count(file.first)) result.mount.members.emplace(file.first,file.second+offset);
        }
        for (const auto &file : layer.loose) {
            source(file.first);
            if (!result.mount.members.count(file.first)) result.mount.loose.emplace(file);
            // Loose data wins over an archive within the same package.
            if (result.mount.sources[file.first] == it->digest) {
                result.mount.loose[file.first] = file.second;
            }
        }
        for (const auto &file : layer.adapted) {
            const auto found = result.mount.sources.find(file.first);
            if (found == result.mount.sources.end() || found->second == it->digest) {
                result.mount.adapted.emplace(file);
                result.mount.sources.emplace(file.first,it->digest);
            }
        }
        for (const auto &entry : layer.fileOrigins) {
            auto &origins = result.mount.fileOrigins[entry.first];
            origins.insert(origins.end(),entry.second.begin(),entry.second.end());
        }
        for (const auto &water : layer.waterModels) {
            const auto source=result.mount.sources.find("art/w3d/"+water.first+".w3d");
            if (source!=result.mount.sources.end() && source->second==it->digest) result.mount.waterModels.emplace(water);
        }
        if (layer.hasBloomBox && result.mount.sources.at("art/w3d/bloombox.w3d") == it->digest)
            result.mount.hasBloomBox = true;
        if (result.mount.family == ModFamily::Other && layer.family != ModFamily::Other) result.mount.family = layer.family;
        result.mount.reduxArt = result.mount.reduxArt || layer.reduxArt;
        // An add-on may inherit the artwork but supply its own campaigns.
        const auto campaigns = result.mount.sources.find("data/ini/campaign.ini");
        if (campaigns != result.mount.sources.end() && campaigns->second == it->digest)
            result.mount.campaignMenu = layer.campaignMenu;
        if (result.mount.title.empty()) result.mount.title = layer.title;
        const auto commandSet=result.mount.sources.find("data/ini/commandset.ini");
        if (!layer.blocker.empty() && commandSet!=result.mount.sources.end() && commandSet->second==it->digest)
            result.mount.blocker = layer.blocker;
    }
    for (const auto &entry : result.mount.overrides) if (entry.second.size() > 1) {
        const auto &providers = entry.second;
        for (size_t a = 0; a < providers.size(); ++a) for (size_t b = a+1; b < providers.size(); ++b) {
            if (ancestors[providers[a]].count(providers[b]) || ancestors[providers[b]].count(providers[a])) continue;
            bool ordered = false;
            for (const auto &r : rules) if (r.second.ordered && ancestors[r.first].count(providers[a]) && ancestors[r.first].count(providers[b])) ordered = true;
            if (!ordered) result.conflicts.push_back(entry.first+": "+providers[a]+" overrides "+providers[b]+"; choose an explicit add-on order.");
        }
    }
    for (const auto &version : result.order)
        for (const auto &provider : rules.at(version.digest).providers)
            result.mount.requiredProviders[provider.first] = provider.second;
    for (const auto &provider : result.mount.requiredProviders) {
        const auto found = result.mount.sources.find(provider.first);
        if (found == result.mount.sources.end() || found->second != provider.second) {
            std::string actual=found==result.mount.sources.end() ? "missing" : found->second;
            const auto origins=result.mount.fileOrigins.find(provider.first);
            if (origins!=result.mount.fileOrigins.end() && !origins->second.empty()) actual+=" from "+origins->second.front();
            throw std::runtime_error("Wrong required file provider: "+provider.first+"; expected "+provider.second+"; actual "+actual);
        }
    }
    // Keep the fingerprint of legacy single imports unchanged. Layered profiles
    // pin package versions, order, exclusions, provider rules and file choices.
    if (result.order.size() == 1 && rootRules.exclusions.empty() && rootRules.providers.empty() && rootRules.files.empty() && rootRules.version.empty())
        result.mount.digest = mod.digest;
    else {
        Sha256 digest;
        if (replaced) {
            // A save made with both archive versions mounted is incompatible.
            constexpr char marker[] = "whole-archive-replacement-v1";
            digest.Update(marker,sizeof marker);
        }
        for (const auto &version : result.order) {
            auto effective=rules.at(version.digest);
            for (auto &dependency:effective.requirements) dependency.ruleStamp.clear();
            const auto text = serializeRules(effective);
            digest.Update(text.data(),text.size());
        }
        unsigned char bytes[32]; char text[65];
        digest.Final(bytes); Sha256::Hex(bytes,text);
        result.mount.digest = text;
    }
    if (result.mount.blocker.empty()) result.mount.blocker=missingPatchBase(result.mount);
    result.mount.title = mod.name;
    result.mount.priority = mod.priority;
    result.mount.water = mod.water;
    result.mount.clouds = mod.clouds;
    result.mount.bloomBox = mod.bloomBox;
    return result;
}

void Manager::configure(const std::string &id, const PackageRules &rules, Progress *progress)
{
    prepare();
    check(id != activeId, "Switch to Vanilla and restart before changing package choices.");
    const auto checked = preview(id,rules,false,progress);
    if (!checked.conflicts.empty()) throw std::runtime_error(checked.conflicts.front());
    if (!checked.mount.blocker.empty()) throw std::runtime_error(checked.mount.blocker);
    // Retain all referenced versions before a profile can depend on them.
    Progress localProgress;
    auto &operation = progress ? *progress : localProgress;
    const auto local = storage(id);
    for (const auto &version : checked.order) {
        // Shared parents stay available even when a removable disk is offline.
        const auto &root = version.digest==rules.digest ? local : directory;
        const auto target = root/"packages"/version.digest;
        if (fs::exists(target)) continue;
        Staging stage(root,{});
        shareFiles(packageContent(version.digest),stage.path,operation);
        fs::rename(stage.path,target);
    }
    const auto catalog = read();
    const auto *mod = catalog.find(id);
    remember(*mod,profileRules(id),preview(id,{},false,progress).mount);
    Package::poll(progress);
    const auto accepted=freezeRecipes(*this,rules,[&](const PackageRules &version){return storeRules(version);});
    auto updated=read();
    for (auto &entry:updated.mods) if (entry.id==id) entry.ruleStamp=storeRules(accepted);
    Package::poll(progress);
    save(updated);
}

std::vector<std::string> Manager::affectedProfiles(const std::string &digest) const
{
    check(hex(digest,64), "Invalid package digest.");
    std::vector<std::string> result;
    for (const auto &m : read().mods) if (m.installed) {
        std::set<std::string> visited;
        std::function<bool(const PackageRules &)> uses = [&](const PackageRules &rules) {
            if (rules.digest == digest) return true;
            if (!visited.insert(rules.digest).second) return false;
            for (const auto &parent : rules.requirements) if (uses(packageRules(parent.digest,parent.ruleStamp))) return true;
            return false;
        };
        if (uses(profileRules(m.id))) result.push_back(m.id);
    }
    return result;
}

std::string Manager::storeRules(const PackageRules &requested) const
{
    const auto rules=parseRules(serializeRules(requested));
    const auto text=serializeRules(rules);
    Sha256 digest; digest.Update(text.data(),text.size());
    unsigned char bytes[32]; char stamp[65]; digest.Final(bytes); Sha256::Hex(bytes,stamp);
    const auto path=directory/"rule-versions"/(std::string(stamp)+".ini");
    plain(path);
    if (fs::exists(path)) {
        std::ifstream in(path,std::ios::binary);
        check(std::string(std::istreambuf_iterator<char>(in),{})==text, "Pinned profile rule revision changed.");
    } else atomicWrite(path,text);
    return stamp;
}

static ProfileVersion readVersion(const fs::path &path, const std::string &fingerprint)
{
    check(fs::is_regular_file(path) && fs::file_size(path)<=1024*1024, "Invalid profile version record.");
    std::ifstream input(path,std::ios::binary);
    std::string header, priority;
    check(bool(std::getline(input,header)) && header=="[ProfileVersion 1]" &&
          bool(std::getline(input,priority)) && (priority=="Priority=game" || priority=="Priority=mod"),
          "Invalid profile version record.");
    ProfileVersion version;
    version.fingerprint=fingerprint;
    version.priority=priority=="Priority=game" ? FilePriority::Game : FilePriority::Mod;
    version.rules=parseRules(std::string(std::istreambuf_iterator<char>(input),{}));
    return version;
}

void Manager::remember(const Mod &mod, const PackageRules &rules, const Mount &mount) const
{
    const auto fingerprint = effectiveFingerprint(mount.digest,mod.priority);
    check(hex(fingerprint,64), "Invalid profile fingerprint.");
    const auto path = historyFolder(directory,mod.id)/(fingerprint+".ini");
    folder(path.parent_path());
    plain(path);
    if (fs::exists(path)) {
        const auto version=readVersion(path,fingerprint);
        check(version.rules.digest==mod.digest && version.priority==mod.priority, "Invalid profile version record.");
        return;
    }
    const auto accepted=freezeRecipes(*this,rules,[&](const PackageRules &version){return storeRules(version);});
    atomicWrite(path,std::string("[ProfileVersion 1]\nPriority=")+
                (mod.priority == FilePriority::Mod ? "mod\n" : "game\n")+serializeRules(accepted));
}

std::vector<ProfileVersion> Manager::history(const std::string &id) const
{
    check(hex(id), "Invalid profile ID.");
    std::vector<ProfileVersion> result;
    const auto path = historyFolder(directory,id);
    plain(path.parent_path()); plain(path);
    if (!fs::exists(path)) return result;
    for (const auto &entry : fs::directory_iterator(path)) {
        plain(entry.path());
        const auto name = entry.path().filename().string();
        if (name.size()!=68 || name.substr(64)!=".ini" || !hex(name.substr(0,64),64)) continue;
        result.push_back(readVersion(entry.path(),name.substr(0,64)));
    }
    return result;
}

Mod Manager::restore(const std::string &id, const std::string &fingerprint, Progress &progress)
{
    prepare();
    check(id != activeId, "Switch to Vanilla and restart before restoring this profile.");
    auto catalog = read();
    const auto *installed = catalog.find(id);
    check(installed && id != catalog.pendingRemoval, "Select an installed profile.");
    auto versions = history(id);
    auto version = std::find_if(versions.begin(),versions.end(),[&](const ProfileVersion &v){return v.fingerprint==fingerprint;});
    check(version != versions.end(), "This pinned profile version is unavailable.");
    Mod next = *installed;
    next.digest=version->rules.digest;
    next.priority=version->priority;
    const auto source = packageContent(next.digest);
    auto data=inspect(source,&progress);
    check(data.digest==next.digest, "Pinned package files changed. Reimport this version before restoring.");
    if (!data.title.empty()) next.name=data.title;
    next.blocker=data.blocker;
    const auto resolved=resolve(next,source,version->rules,false,&progress);
    check(resolved.conflicts.empty(), "Pinned package choices have unresolved conflicts.");
    check(effectiveFingerprint(resolved.mount.digest,next.priority)==fingerprint, "Pinned package rules changed.");
    Staging stage(storage(id),{});
    shareFiles(source,stage.path,progress);
    publish(catalog,next,stage.path,true,progress,&version->rules);
    return *read().find(next.id);
}

Mod Manager::rename(const std::string &id, const std::string &name)
{
    prepare();
    auto catalog = read();
    check(profileName(name),
          "Enter a profile name of 1 to 96 characters without control characters.");
    for (auto &m : catalog.mods) if (m.id == id && m.installed) {
        m.displayName = name;
        save(catalog);
        return m;
    }
    throw std::runtime_error("Select an installed profile to rename.");
}

Mod Manager::clone(const std::string &id, const std::string &name, Progress &progress)
{
    prepare();
    auto catalog = read();
    const auto *source = catalog.find(id);
    check(source && id != catalog.pendingRemoval, "Select an installed profile to clone.");
    check(profileName(name),
          "Enter a profile name of 1 to 96 characters without control characters.");
    check(inspect(content(id),&progress).digest == source->digest, "Profile content changed. Repair it before cloning.");
    Mod next = *source;
    next.id = freshId(catalog);
    next.displayName = name;
    Staging stage(directory,{});
    shareFiles(content(id),stage.path,progress);
    // Preferences are copied, while match history starts empty. Publish the
    // catalog last so a cancelled operation never exposes a partial profile.
    auto user = profile(next.id);
    auto marker = directory/("clone-"+next.id);
    try {
        atomicWrite(marker,next.id);
        folder(user);
        if (!fs::exists(profile(id)/"Options.ini")) { fs::remove(user); seed(base,user); }
        for (const auto *name : {"Options.ini","Hotkeys.ini","HotkeysRedAlert.ini","HotkeysGrid.ini"}) {
            const auto settings=profile(id)/name;
            plain(settings);
            if (!fs::exists(settings)) continue;
            check(fs::is_regular_file(settings) && fs::file_size(settings)<=1024*1024,
                  "Profile preferences are too large or unavailable.");
            check(fs::space(user).available >= fs::file_size(settings), "Not enough free space for cloned preferences.");
            fs::copy_file(settings,user/name,fs::copy_options::overwrite_existing);
        }
        atomicWrite(directory/"profile-rules"/(next.id+".ini"),serializeRules(profileRules(id)));
        publish(catalog,next,stage.path,false,progress);
    } catch (...) {
        std::error_code error;
        fs::remove_all(user,error);
        fs::remove(marker,error);
        fs::remove(directory/"profile-rules"/(next.id+".ini"),error);
        throw;
    }
    // Publication committed the clone. Cleanup failure must never roll back
    // its user folder; a later healthy startup can remove this owned marker.
    std::error_code error;
    fs::remove(marker,error);
    return next;
}

Mod Manager::applyPatch(const std::string &id, const fs::path &file, Progress &progress)
{
    prepare();
    auto catalog = read();
    const auto *installed = catalog.find(id);
    check(installed && id != catalog.pendingRemoval, "Select an installed mod to patch.");
    check(id != activeId, "Switch to Vanilla and restart before patching this mod.");
    const auto original = content(id);
    Staging stage(storage(id),file);
    extract(file,stage.path,progress);
    auto rules=profileRules(id);
    std::set<std::string> omitted;
    {
        const auto patch = inspect(stage.path,&progress);
        const auto originalMod = inspect(original,&progress);
        check(originalMod.digest == installed->digest, "Mod files changed. Reimport the mod before patching.");
        check(patch.family == ModFamily::Other || originalMod.family == ModFamily::Other ||
              patch.family == originalMod.family, "This patch belongs to a different mod.");
        if (rotr186Patch(patch)) {
            check(originalMod.title == "Rise of the Reds 1.85" || originalMod.title == patch.title,
                  "This patch requires Rise of the Reds 1.85.");
            if (!rules.version.empty()) rules.version="1.86";
        }
        if (patch.title=="Rise of the Reds 1.87 PB 2.0" && patch.archives.size()==4 &&
            rotrPublicBeta(archiveNames(patch))) {
            check(originalMod.title=="Rise of the Reds 1.86" || originalMod.title==patch.title,
                  "Apply the Rise of the Reds 1.86 update before 1.87 PB 2.0.");
            // The public beta supersedes these two archives under new names.
            // Keep every other base file, including !!Rotr_Patch and !Rotr_Blckr.
            omitted={"!rotr_ai.gib","!rotr_ini.gib"};
            // When 1.86 is itself layered over 1.85, omitting the files from
            // staging alone would make the old copies visible again.
            for (const auto &parent:rules.requirements) {
                for (const auto &entry:fs::directory_iterator(packageContent(parent.digest))) {
                    const auto name=key(entry.path().filename().u8string());
                    if (omitted.count(name) && std::none_of(rules.exclusions.begin(),rules.exclusions.end(),
                        [&](const PackageExclusion &e){return e.package==parent.digest && e.path==name;}))
                        rules.exclusions.push_back({parent.digest,name});
                }
            }
            if (!rules.version.empty()) rules.version="1.87 PB 2.0";
        }
    }

    Package::retainBaseFiles(original,stage.path,progress,omitted);
    const auto merged = inspect(stage.path,&progress);
    if (!merged.blocker.empty()) throw std::runtime_error(merged.blocker);
    check(!rotr186Patch(merged), "This patch requires the full Rise of the Reds 1.85 mod.");
    if (merged.digest == installed->digest) return *installed;
    // A patch must stay with the selected profile, even when the same release
    // has already been imported as a separate mod.

    Mod next = *installed;
    next.digest = merged.digest;
    next.ruleStamp.clear();
    next.blocker.clear();
    if (!merged.title.empty()) next.name = merged.title;
    rules.digest=merged.digest;
    for (auto &provider:rules.providers) if (provider.second==installed->digest) provider.second=merged.digest;
    if (!rules.files.empty()) rules.files=merged.fileDigests;
    const auto resolved=resolve(next,stage.path,rules,false,&progress);
    if (!resolved.conflicts.empty()) throw std::runtime_error(resolved.conflicts.front());
    if (!resolved.mount.blocker.empty()) throw std::runtime_error(resolved.mount.blocker);
    const auto accepted=freezeRecipes(*this,rules,[&](const PackageRules &version){return storeRules(version);});
    publish(catalog,next,stage.path,true,progress,&accepted);
    return *read().find(next.id);
}

void Manager::publish(Library &catalog, const Mod &next, const fs::path &input, bool replace, Progress &progress, const PackageRules *nextRules) const
{
    auto target = content(next.id);
    const auto root = storage(next.id);
    // A repair or reimport only discovers the profile after extraction. The
    // final rename and its rollback must stay on the destination filesystem.
    std::optional<Staging> relocated;
    if (input.parent_path()!=root) {
        relocated.emplace(root,fs::path{});
        shareFiles(input,relocated->path,progress);
    }
    const auto &stage = relocated ? relocated->path : input;
    // A version survives profile updates/removal. All copies share read-only
    // file contents; publication always replaces directory entries.
    auto retain = [&](const fs::path &source, const std::string &digest) {
        const auto version = root/"packages"/digest;
        plain(version);
        if (fs::exists(version)) {
            bool intact = false;
            try { intact = inspect(version,&progress).digest == digest; }
            catch (const std::runtime_error &) { Package::poll(&progress); }
            if (intact) return;
            // A repaired import also replaces a damaged package snapshot. Other
            // profile directories keep their own entries and still validate on use.
            plain(version);
            fs::remove_all(version);
        }
        Staging snapshot(root,{});
        shareFiles(source,snapshot.path,progress);
        fs::rename(snapshot.path,version);
    };
    if (const auto *previous = catalog.find(next.id)) {
        bool intact = false;
        try { intact = fs::exists(target) && inspect(target,&progress).digest == previous->digest; }
        catch (const std::runtime_error &) {
            // Reimporting the same package can repair an unreadable install.
            if (previous->digest!=next.digest) throw;
            Package::poll(&progress);
        }
        if (intact) {
            // A working profile must remain restorable before we replace it.
            const auto rules=savedRules(*previous);
            remember(*previous,rules,resolve(*previous,target,rules,false,&progress).mount);
            retain(target,previous->digest);
        }
    }
    retain(stage,next.digest);
    check(!progress.cancel, "Import cancelled.");
    Mod published=next;
    if (nextRules) published.ruleStamp=storeRules(*nextRules);
    commitContent(catalog,published,stage,replace);
}

void Manager::commitContent(Library &catalog, const Mod &published, const fs::path &stage, bool replace) const
{
    const auto target = content(published.id);
    const auto backup = stage.parent_path()/("backup-" + published.id);
    bool exists = fs::exists(target);
    if (exists) {
        check(replace && !fs::exists(backup), "Mod folder already exists.");
        fs::rename(target,backup);
    }
    try {
        fs::rename(stage,target);
        auto it = std::find_if(catalog.mods.begin(), catalog.mods.end(),[&](const Mod &m){return m.id==published.id;});
        if (it == catalog.mods.end()) catalog.mods.push_back(published);
        else *it = published;
        save(catalog);
    } catch (...) {
        if (fs::exists(target)) fs::rename(target,stage);
        if (exists) fs::rename(backup,target);
        throw;
    }
    if (exists) fs::remove_all(backup);
}

Manager::Selection Manager::verifySelection(const std::string &id, std::optional<FilePriority> priority,
                                              std::optional<WaterRendering> water, std::optional<CloudRendering> clouds,
                                              std::optional<BloomBoxRendering> bloomBox, Progress &progress) const
{
    Selection checked;
    checked.origin=directory;
    checked.revision=catalogRevision(directory);
    checked.catalog=read();
    checked.id=id;checked.priority=priority;checked.water=water;checked.clouds=clouds;checked.bloomBox=bloomBox;
    if (!id.empty()) {
        const auto *mod=checked.catalog.find(id);
        check(mod && id!=checked.catalog.pendingRemoval && fs::is_directory(content(id)), "This mod is unavailable.");
        if (!mod->blocker.empty()) throw std::runtime_error(mod->blocker);
        checked.rules=profileRules(id);
        const auto resolved=resolve(*mod,content(id),checked.rules,false,&progress);
        if (!resolved.conflicts.empty()) throw std::runtime_error(resolved.conflicts.front());
        if (!resolved.mount.blocker.empty()) throw std::runtime_error(resolved.mount.blocker);
        checked.digest=resolved.mount.digest;
    }
    Package::poll(&progress);
    check(catalogRevision(directory)==checked.revision, "Profiles changed while checking. Accept again to verify the current selection.");
    return checked;
}

void Manager::select(const std::string &id, std::optional<FilePriority> priority,
                     std::optional<WaterRendering> water, std::optional<CloudRendering> clouds,
                     std::optional<BloomBoxRendering> bloomBox)
{
    Progress progress;
    select(verifySelection(id,priority,water,clouds,bloomBox,progress));
}

void Manager::select(Selection checked)
{
    prepare();
    check(checked.origin==directory && catalogRevision(directory)==checked.revision,
          "Profiles changed after verification. Accept again to verify the current selection.");
    auto &library=checked.catalog;
    if (!checked.id.empty()) {
        auto mod=std::find_if(library.mods.begin(),library.mods.end(),[&](const Mod &item){return item.id==checked.id && item.installed;});
        check(mod!=library.mods.end(), "This mod is unavailable.");
        if (checked.priority && *checked.priority!=mod->priority) {
            Mount previous;previous.digest=checked.digest;
            remember(*mod,checked.rules,previous);
        }
        if (checked.priority) mod->priority=*checked.priority;
        if (checked.water) mod->water=*checked.water;
        if (checked.clouds) mod->clouds=*checked.clouds;
        if (checked.bloomBox) mod->bloomBox=*checked.bloomBox;
    }
    library.selected=checked.id;
    save(library);
    // The UI commits on its main thread. Verification workers never access
    // the live mount or active profile globals.
    if (this==store.get() && !checked.id.empty() && checked.id==activeId) {
        if (checked.water) mount.water=*checked.water;
        if (checked.clouds) mount.clouds=*checked.clouds;
        if (checked.bloomBox) mount.bloomBox=*checked.bloomBox;
    }
}

void Manager::remove(const std::string &id, bool eraseProfile, const std::string &running)
{
    prepare();
    auto catalog = read();
    check(catalog.find(id)!=nullptr, "Cannot remove this selection.");
    if (id == running) {
        catalog.selected.clear();
        catalog.pendingRemoval = id;
        catalog.deleteProfile = eraseProfile;
        save(catalog);
        return;
    }
    if (catalog.selected == id) catalog.selected = running;
    if (catalog.pendingRemoval == id) {
        catalog.pendingRemoval.clear();
        catalog.deleteProfile = false;
    }
    auto files = content(id);
    // Older libraries predate the shared version pool. Removing such a
    // profile must not discard the only assets referenced by its recordings.
    const auto *previous=catalog.find(id);
    const auto root=storage(id);
    const auto version=root/"packages"/previous->digest;
    plain(version);
    if (!fs::exists(version) && fs::is_directory(files)) {
        Progress progress;
        Staging snapshot(root,{});
        shareFiles(files,snapshot.path,progress);
        fs::rename(snapshot.path,version);
    }
    auto user = profile(id);
    for (auto &m : catalog.mods) if (m.id == id) m.installed = false;
    save(catalog);
    fs::remove_all(files);
    if (eraseProfile) fs::remove_all(user);
}

std::vector<Manager::DeletedMod> Manager::deletedMods(Progress *progress) const
{
    const auto catalog = read();
    const auto stores = packageStores(catalog);
    std::vector<DeletedMod> result;
    for (const auto &mod : catalog.mods) {
        Package::poll(progress);
        if (mod.id==catalog.pendingRemoval) {
            result.push_back({mod.id,mod.label(),DeletedMod::PendingRemoval});
        } else if (!mod.installed) {
            try {
                const auto user = profile(mod.id);
                // Reclaim keeps catalog rows for later reimport. Only offer
                // recovery when the actual installed version is still stored.
                if (storedPackage(stores,mod.digest).empty()) continue;
                result.push_back({mod.id,mod.label(),fs::is_directory(user) ?
                                  DeletedMod::WithProfile : DeletedMod::ModOnly});
            } catch (const std::runtime_error &) {
                result.push_back({mod.id,mod.label(),DeletedMod::Unavailable});
            }
        }
    }
    return result;
}

Mod Manager::restoreDeleted(const std::string &id, Progress &progress)
{
    prepare();
    const auto revision = catalogRevision(directory);
    auto catalog = read();
    const auto it = std::find_if(catalog.mods.begin(),catalog.mods.end(),[&](const Mod &m){return m.id==id;});
    check(it!=catalog.mods.end() && (!it->installed || id==catalog.pendingRemoval), "Select a deleted mod.");
    Package::poll(&progress);
    if (id==catalog.pendingRemoval) {
        // The running profile and its saves are still intact until restart.
        catalog.pendingRemoval.clear();
        catalog.deleteProfile=false;
        if (catalog.selected.empty()) catalog.selected=id;
        save(catalog);
        return *it;
    }

    const auto root = storage(id);
    const auto user = profile(id);
    check(!fs::exists(user) || fs::is_directory(user), "The mod profile folder is unavailable.");
    check(!fs::exists(content(id)), "The mod folder already exists. Check its files before restoring.");
    // Prefer the profile's own disk so shared files can be linked in place.
    auto source = storedPackage({root},it->digest);
    if (source.empty()) source = storedPackage(packageStores(catalog),it->digest);
    check(!source.empty(), "The mod files are no longer available. Reimport this version.");
    Staging stage(root,{});
    shareFiles(source,stage.path,progress);
    Mod restored = *it;
    restored.installed = true;
    // Verify the staged bytes and the exact dependency choices. Leave the
    // retained snapshot, profile and next-launch selection untouched.
    const auto checked = resolve(restored,stage.path,savedRules(restored),false,&progress);
    if (!checked.conflicts.empty()) throw std::runtime_error(checked.conflicts.front());
    restored.blocker = checked.mount.blocker;
    Package::poll(&progress);
    check(catalogRevision(directory)==revision && storage(id)==root, "Mods changed during recovery. Try again.");
    commitContent(catalog,restored,stage.path,false);
    return restored;
}

std::set<std::string> Manager::requiredPackages(const Library &catalog, const std::string &except,
                                                Progress *progress) const
{
    std::set<std::string> keep;
    std::set<std::pair<std::string,std::string>> visited;
    std::vector<PackageRequirement> parents;
    auto protect = [&](const PackageRules &rules) {
        keep.insert(rules.digest);
        for (const auto &parent : rules.requirements)
            if (visited.emplace(parent.digest,parent.ruleStamp).second) parents.push_back(parent);
    };
    for (const auto &mod : catalog.mods) {
        Package::poll(progress);
        if (!mod.installed || mod.id==except) continue;
        // Includes the running profile while its removal awaits restart.
        protect(savedRules(mod));
        for (const auto &version : history(mod.id)) protect(version.rules);
    }
    // Different revisions of a shared parent may pin different ancestors.
    while (!parents.empty()) {
        Package::poll(progress);
        const auto parent = std::move(parents.back());
        parents.pop_back();
        protect(packageRules(parent.digest,parent.ruleStamp));
    }
    return keep;
}

bool Manager::moveMod(const std::string &id, const fs::path &parent, Progress &progress)
{
    prepare();
    const auto revision = catalogRevision(directory);
    const auto catalog = read();
    const auto *mod = catalog.find(id);
    check(mod && id!=catalog.pendingRemoval, "Select an installed mod to move.");
    check(id!=activeId, "Switch to Vanilla and restart before moving the running mod.");
    const auto source = storage(id);
    check(fs::is_directory(content(id)), "The installed mod folder is missing.");
    plain(parent);
    check(fs::is_directory(parent), "Choose an existing folder for this mod.");
    const auto chosen = fs::canonical(parent);
    for (auto p=chosen; ; p=p.parent_path()) {
        check(!fs::equivalent(p,directory) && !fs::exists(p/"Storage.id") && !installedGame(p),
              "Choose a folder outside the game and existing mod storage.");
        if (p==p.root_path()) break;
    }
    const auto destination = chosen/storageName(id);
    plain(destination);
    check(!fs::exists(destination), "This folder already contains the mod. Choose a different folder.");
    check((destination/"profiles"/id).string().size()+1<1024, "Choose a shorter mod storage path.");

    // A shared snapshot in the local library must stay there for other
    // profiles. Private snapshots move with their owner, including old patches.
    const auto keep = requiredPackages(catalog,id,&progress);
    std::set<std::string> versions{mod->digest};
    for (const auto &version : history(id)) versions.insert(version.rules.digest);
    std::vector<fs::path> trees{fs::path("mods")/id,fs::path("profiles")/id};
    for (const auto &digest : versions) {
        if (source==directory && keep.count(digest)) continue;
        const auto tree = fs::path("packages")/digest;
        if (!activeId.empty() && keep.count(digest)) {
            const auto uses = affectedProfiles(digest);
            check(std::find(uses.begin(),uses.end(),activeId)==uses.end() || !fs::exists(source/tree),
                  "Switch to Vanilla and restart before moving files used by the running mod.");
        }
        trees.push_back(tree);
    }
    const auto location = directory/"locations"/(id+".ini");
    folder(location.parent_path());
    const auto record = freshId({})+"\n"+destination.u8string();
    const bool clean = Storage::transfer(source,destination,trees,progress,[&] {
        check(catalogRevision(directory)==revision && storage(id)==source,
              "The mod library changed during the move. Try again.");
        atomicWrite(destination/"Storage.id",record);
        // This single replacement switches content, profile and snapshots
        // together. Until it succeeds the entire old tree is still usable.
        atomicWrite(location,record);
    });
    if (source!=directory && clean) {
        std::error_code error;
        for (const auto *name : {"mods","profiles","packages","Storage.id"}) fs::remove(source/name,error);
        fs::remove(source,error);
        if (error) return false;
    }
    return clean;
}

Manager::ReclaimPlan Manager::reclaimable(Progress *progress) const
{
    ReclaimPlan plan;
    plan.origin = directory;
    plan.revision = catalogRevision(directory);
    const auto catalog = read();
    const auto keep = requiredPackages(catalog,{},progress);

    // Only consider versions belonging to known, removed profiles. A missing
    // catalog or an unrecognized folder is never evidence that files are unused.
    std::map<std::string,std::set<std::string>> removed;
    for (const auto &mod : catalog.mods) if (!mod.installed) {
        removed[mod.digest].insert(mod.id);
        for (const auto &version : history(mod.id)) removed[version.rules.digest].insert(mod.id);
    }

    ReclaimSize size;
    std::set<std::string> affected;
    for (const auto &root : packageStores(catalog)) for (const auto &[digest,ids] : removed) {
        if (keep.count(digest)) continue;
        const auto path = root/"packages"/digest;
        plain(path.parent_path());
        plain(path);
        if (!fs::is_directory(path)) continue;
        for (const auto &entry : fs::recursive_directory_iterator(path)) {
            Package::poll(progress);
            plain(entry.path());
            if (entry.is_directory()) continue;
            check(entry.is_regular_file(), "Unsupported file in managed content.");
            plan.bytes += size.add(entry.path());
            ++plan.files;
        }
        plan.packages.push_back(path);
        affected.insert(ids.begin(),ids.end());
    }
    for (const auto &mod : catalog.mods)
        if (affected.count(mod.id)) plan.profiles.push_back(mod.label());
    check(catalogRevision(directory)==plan.revision, "Mods changed during the scan. Check again.");
    return plan;
}

void Manager::reclaim(const ReclaimPlan &plan) const
{
    // Confirmation can sit open while the library changes. Resolve every
    // reference again and delete only the package directories we just checked.
    const auto current = reclaimable();
    check(current.bytes && current.origin==plan.origin && current.revision==plan.revision &&
          current.packages==plan.packages && current.profiles==plan.profiles &&
          current.files==plan.files && current.bytes==plan.bytes,
          "Mod files changed. Check reclaimable space again.");
    for (const auto &path : current.packages) {
        plain(path.parent_path());
        plain(path);
        fs::remove_all(path);
    }
}

Mount Manager::launch(bool vanillaOnly, std::string &id)
{
    id.clear();
    if (vanillaOnly || !fs::exists(directory)) return {};
    if (!fs::exists(directory/"Mods.ini") && !fs::exists(directory/"mods") && !fs::exists(directory/"locations")) return {};
    prepare();
    // The launch lock is held and no import worker has been started yet.
    // Only the manager's numeric staging directories may be discarded.
    auto clearStaging = [](const fs::path &root) {
        for (const auto &entry : fs::directory_iterator(root)) {
            auto name = entry.path().filename().u8string();
            if (name.compare(0,6,"stage-") || name.size() <= 6 || name.size() > 16 ||
                name.find_first_not_of("0123456789",6) != name.npos || !entry.is_directory()) continue;
            plain(entry.path());
            fs::remove_all(entry.path());
        }
    };
    clearStaging(directory);
    Library catalog;
    bool corrupt = false;
    try {
        catalog = read();
    } catch (const std::runtime_error &) {
        auto file = directory/"Mods.ini";
        plain(file);
        check(fs::is_regular_file(file),"Cannot read Mods.ini.");
        auto backup = directory/("Mods.ini.damaged-" + std::to_string(std::random_device{}()));
        check(!fs::exists(backup),"Cannot back up Mods.ini.");
        fs::rename(file,backup);
        corrupt = true;
    }
    // A clone marker is an incomplete transaction until its catalog row is
    // present. Handle it before ordinary orphan recovery can index that tree.
    // A damaged catalog cannot establish ownership; preserve everything then.
    if (!corrupt) for (const auto &entry:fs::directory_iterator(directory)) {
        const auto name=entry.path().filename().u8string();
        if (name.compare(0,6,"clone-")!=0 || !hex(name.substr(6))) continue;
        plain(entry.path());
        if (!entry.is_regular_file() || entry.file_size()!=24) continue;
        std::ifstream marker(entry.path(),std::ios::binary);
        const auto cloneId=name.substr(6);
        const auto owner=std::string(std::istreambuf_iterator<char>(marker),{});
        marker.close(); // Windows must release the read handle before deleting the marker.
        if (owner!=cloneId) continue;
        const bool committed=std::any_of(catalog.mods.begin(),catalog.mods.end(),[&](const Mod &m){return m.id==cloneId;});
        if (!committed) {
            fs::remove_all(content(cloneId));
            fs::remove_all(profile(cloneId));
            fs::remove(directory/"profile-rules"/(cloneId+".ini"));
        }
        std::error_code error;
        fs::remove(entry.path(),error);
    }
    // A crash between rename and publication can leave a complete copy
    // without a catalog row. Re-index it, never auto-select recovered data.
    bool changed = corrupt;
    auto recover = [&](const std::string &key) {
        if (!hex(key) || std::any_of(catalog.mods.begin(), catalog.mods.end(),
            [&](const Mod &m) { return m.id == key; })) return;
        try {
            auto data = inspect(content(key));
            catalog.mods.push_back({key,data.title.empty() ? "Recovered " + key.substr(0,8) : data.title,
                                    data.digest,data.blocker});
            changed = true;
        } catch (const std::runtime_error &) {
            // An invalid orphan must not prevent use of the other mods.
        }
    };
    for (const auto &entry : fs::directory_iterator(directory/"mods")) recover(entry.path().filename().u8string());
    const auto locations = directory/"locations";
    plain(locations);
    if (fs::is_directory(locations)) for (const auto &entry : fs::directory_iterator(locations))
        if (entry.path().extension()==".ini") recover(entry.path().stem().u8string());
    if (changed) save(catalog);
    if (corrupt) {
        ready();
        throw std::runtime_error("Damaged Mods.ini backed up. Check the recovered mods before selecting one.");
    }
    if (!catalog.pendingRemoval.empty()) {
        bool online = true;
        try { storage(catalog.pendingRemoval); }
        catch (const std::runtime_error &) { online = false; }
        if (online) {
            remove(catalog.pendingRemoval,catalog.deleteProfile,{});
            catalog = read();
        }
    }
    for (const auto &item : catalog.mods) {
        if (!item.installed) continue;
        fs::path root;
        try { root = storage(item.id); }
        catch (const std::runtime_error &) { continue; } // Offline. Activation reports the missing drive.
        if (root!=directory) clearStaging(root);
        auto backup = root/("backup-"+item.id);
        if (!fs::exists(backup)) continue;
        plain(backup);
        auto path = content(item.id);
        auto matches = [&](const fs::path &dir) {
            try { return fs::exists(dir) && inspect(dir).digest == item.digest; }
            catch (const std::runtime_error &) { return false; }
        };
        if (matches(path)) fs::remove_all(backup);
        else if (matches(backup)) {
            fs::remove_all(path);
            fs::rename(backup,path);
        }
    }
    // Upgrade old 18-slot / BIGR compatibility decisions in place. Do not
    // unlock an already imported copy if its content has since changed.
    bool refreshed = false;
    for (auto &item : catalog.mods) {
        if (!item.installed || (item.blocker.find("This engine supports 18 slots.") == std::string::npos &&
            item.blocker.find("BIGR data imported.") != 0)) continue;
        try {
            auto data = inspect(content(item.id));
            item.blocker = data.digest == item.digest ? data.blocker : "Mod files changed. Please reimport.";
        } catch (const std::runtime_error &) {
            item.blocker = "Mod files unavailable. Please reimport.";
        }
        refreshed = true;
    }
    if (refreshed) save(catalog);
    if (catalog.selected.empty()) {
        ready();
        return {};
    }
    auto marker = directory/"Starting";
    try {
        check(!fs::exists(marker),"Previous mod startup was interrupted. Running Vanilla.");
        auto mod = catalog.find(catalog.selected);
        check(mod && mod->blocker.empty(),"Mod cannot be activated.");
        auto resolution = preview(mod->id,{},true);
        check(resolution.conflicts.empty(), resolution.conflicts.empty() ? "" : resolution.conflicts.front().c_str());
        auto result = std::move(resolution.mount);
        check(result.blocker.empty(), "Mod files changed. Please reimport.");
        result.priority = mod->priority;
        result.water = mod->water;
        result.clouds = mod->clouds;
        result.bloomBox = mod->bloomBox;
        remember(*mod,profileRules(mod->id),result);
        result.digest = effectiveFingerprint(result.digest,result.priority);
        auto user = profile(mod->id);
        seed(base,user);
        atomicWrite(user/".write-test","ok");
        fs::remove(user/".write-test");
        atomicWrite(marker,mod->id);
        id = mod->id;
        return result;
    } catch (...) {
        catalog.selected.clear();
        save(catalog);
        ready();
        throw;
    }
}

void Manager::ready() { fs::remove(directory/"Starting"); }

Manager &manager()
{
    if (!store) throw std::runtime_error("No user data directory available.");
    return *store;
}
const Mount &current() { return mount; }
void resolveFilePriority(const std::function<bool(const char *)> &gameHasFile)
{
    if (mount.priority != FilePriority::Game) return;
    // The engine loads Data/INI/Object recursively as one table. Conversions
    // split it across files with new names that depend on their replacement
    // factions and locomotors. Keep that table together when the game wins it.
    auto objectIni = [](const std::string &path) {
        return path.rfind("data/ini/object/",0) == 0 && path.compare(path.size()-4,4,".ini") == 0;
    };
    auto replacesObjects = [&](const auto &entry) {
        const auto &path = entry.first;
        return (objectIni(path) || path == "data/ini/locomotor.ini" || path == "data/ini/playertemplate.ini") &&
               gameHasFile(path.c_str());
    };
    const bool gameObjects = std::any_of(mount.members.begin(),mount.members.end(),replacesObjects) ||
                             std::any_of(mount.loose.begin(),mount.loose.end(),replacesObjects);
    // Filter the launch index, never the imported files. All readers (including
    // cursors, movies and menu art) then agree with open, stat and enumeration.
    auto filter = [&](auto &files) {
        for (auto it = files.begin(); it != files.end();) {
            if ((gameObjects && objectIni(it->first)) || gameHasFile(it->first.c_str())) {
                mount.adapted.erase(it->first);
                it = files.erase(it);
            } else ++it;
        }
    };
    filter(mount.members);
    filter(mount.loose);
    if (!mount.contains("data/ini/campaign.ini")) mount.campaignMenu = nullptr;
    if (!mount.contains("art/w3d/bloombox.w3d")) mount.hasBloomBox = false;
    for (auto it = mount.waterModels.begin(); it != mount.waterModels.end();) {
        if (!mount.contains("art/w3d/"+it->first+".w3d")) it = mount.waterModels.erase(it);
        else ++it;
    }
}
const std::string &running() { return activeId; }
const std::string &message() { return notice; }

void startup(const std::string &vanilla, bool vanillaOnly)
{
    startupPending = false;
    profileOverride()[0] = 0;
    try {
#ifdef _WIN32
        // EarlyOptions supplies the engine's ANSI path. MinGW interprets a
        // narrow filesystem path as UTF-8, so pass it the native wide name.
        const auto path = WinSteam::nativePath(vanilla);
        check(!path.empty(), "Cannot decode the Windows user data directory.");
#else
        std::string path = vanilla;
        // The engine appends a Windows separator even to a POSIX directory.
        if (!path.empty() && path.back() == '\\') path.pop_back();
        while (path.size() > 1 && path.back() == '/') path.pop_back();
#endif
        fs::path base = fs::absolute(path), root;
        if (const char *forced = std::getenv("ZH_USER_DATA_DIR"); forced && *forced)
            root = base/"generals-modernized";
        else {
#ifdef _WIN32
            wchar_t local[MAX_PATH];
            check(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,0,local)),
                  "Local AppData is unavailable.");
            root = fs::path(local)/"GeneralsModernized";
#else
            root = base.parent_path()/"generals-modernized";
#endif
        }
        store = std::make_unique<Manager>(root,base);
        mount = store->launch(vanillaOnly,activeId);
        startupPending = !activeId.empty();
        if (activeId.empty()) return;
#ifdef _WIN32
        // Keep inspection and storage paths native until the final handoff
        // to the engine's narrow file APIs.
        auto enginePath = [](const fs::path &file) {
            auto name = WinSteam::engineFile(file.native());
            check(!name.empty(), "Cannot represent a mod path in the Windows code page.");
            return name;
        };
        for (auto &archive : mount.archives) archive = enginePath(archive);
        for (auto &file : mount.loose) file.second = enginePath(file.second);
        const auto dir = enginePath(store->profile(activeId))+"\\";
#else
        const auto dir = store->profile(activeId).string()+"\\";
#endif
        check(dir.size()<1024, "Mod profile path is too long.");
        std::strcpy(profileOverride(),dir.c_str());
    } catch (const std::exception &e) {
        startupPending = false;
        activeId.clear();
        mount = {};
        notice = e.what();
        std::fprintf(stderr,"Mods: %s\n",notice.c_str());
    }
}

void requestRestart() { restartRequested = true; }
bool restarting() { return restartRequested; }

void menuReady()
{
    if (!startupPending) return;
    startupPending = false;
    try { manager().ready(); }
    catch (const std::exception &e) { notice=e.what(); }
}
} // namespace Mods
