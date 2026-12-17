// SPDX-License-Identifier: GPL-3.0-or-later
#include "Common/ModManager.h"
#include "Common/ModProfile.h"
#include "Package.h"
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
#include <windows.h>
#include <shlobj.h>
#endif

namespace Mods {
namespace {
std::unique_ptr<Manager> store;
Mount mount;
std::string activeId, notice;
bool restartRequested = false;

void check(bool ok, const char *reason)
{
    if (!ok) throw std::runtime_error(reason);
}

bool hex(const std::string &id, size_t n = 24)
{
    return id.size() == n && id.find_first_not_of("0123456789abcdef") == id.npos;
}

void plain(const fs::path &path)
{
    check(!fs::is_symlink(fs::symlink_status(path)), "Mod storage cannot use a link.");
#ifdef _WIN32
    auto flags = GetFileAttributesW(path.c_str());
    check(flags == INVALID_FILE_ATTRIBUTES || !(flags & FILE_ATTRIBUTE_REPARSE_POINT),
          "Mod storage cannot use a junction.");
#endif
}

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

std::string clean(std::string s)
{
    for (char &c : s) if (static_cast<unsigned char>(c) < 32) c = ' ';
    return s.substr(0,96);
}

// The 1.86 installer uses the same INI archive name as a full release, but
// lacks the models, audio and other base assets. Never publish it by itself.
bool rotr186Patch(const Mount &data)
{
    if (data.title != "Rise of the Reds 1.86" || data.archives.size() != 4) return false;
    std::set<std::string> names;
    for (const auto &path : data.archives) names.insert(key(fs::path(path).filename().u8string()));
    return names.count("!!rotr_patch.gib") && names.count("!rotr_ai.gib") &&
           names.count("!rotr_english.gib") && names.count("!rotr_ini.gib");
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
}

fs::path Manager::content(const std::string &id) const
{
    check(hex(id), "Invalid mod ID.");
    auto path = directory/"mods"/id;
    plain(path.parent_path());
    plain(path);
    return path;
}

fs::path Manager::profile(const std::string &id) const
{
    check(hex(id), "Invalid profile ID.");
    auto path = directory/"profiles"/id;
    plain(path.parent_path());
    plain(path);
    return path;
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
                    if (water == "preserve") m.water = WaterRendering::Preserve;
                    else if (water == "disable-reflections") m.water = WaterRendering::DisableReflections;
                    else check(water == "auto", "Invalid water rendering setting.");
                    std::string clouds;
                    if (row >> clouds) {
                        check(clouds == "auto" || clouds == "preserve", "Invalid cloud rendering setting.");
                        if (clouds == "preserve") m.clouds = CloudRendering::Preserve;
                    }
                }
            }
            catalog.mods.push_back(m);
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
        // Older catalogs stop at the priority or water field. Keep the
        // water position explicit when only clouds are overridden.
        if (m.water == WaterRendering::DisableReflections) text << " disable-reflections";
        else if (m.water == WaterRendering::Preserve) text << " preserve";
        else if (m.clouds == CloudRendering::Preserve) text << " auto";
        if (m.clouds == CloudRendering::Preserve) text << " preserve";
        text << '\n';
    }
    atomicWrite(directory/"Mods.ini",text.str());
}

Mod Manager::importMod(const fs::path &file, Progress &progress, const std::string &replace,
                       std::optional<FilePriority> priority, std::optional<WaterRendering> water,
                       std::optional<CloudRendering> clouds)
{
    prepare();
    auto catalog = read();
    Staging stage(directory,file);
    extract(file,stage.path,progress);
    auto data = inspect(stage.path,&progress);
    check(!rotr186Patch(data), "Select Rise of the Reds 1.85 and use Apply Patch for this update.");
    Mod next{data.digest.substr(0,24), data.title.empty() ? clean(file.stem().u8string()) : data.title,
             data.digest, data.blocker};
    bool repair = false;
    for (auto &m : catalog.mods) {
        if (m.digest != data.digest) continue;
        if (m.installed && fs::exists(content(m.id))) {
            // Re-import also repairs a managed copy damaged after publication.
            bool intact = false;
            try {
                intact = inspect(content(m.id),&progress).digest == m.digest;
            } catch (const std::runtime_error &) {
                check(!progress.cancel, "Import cancelled.");
            }
            if (intact) {
                if ((priority && *priority != m.priority) || (water && *water != m.water) ||
                    (clouds && *clouds != m.clouds)) {
                    check(!progress.cancel, "Import cancelled.");
                    if (priority) m.priority = *priority;
                    if (water) m.water = *water;
                    if (clouds) m.clouds = *clouds;
                    save(catalog);
                }
                return m;
            }
            check(m.id != activeId, "Switch to Vanilla before repairing this mod.");
            repair = true;
        }
        next.id = m.id;
        break;
    }
    if (!replace.empty() && !repair) {
        check(catalog.find(replace) && replace != activeId, "Switch to Vanilla before updating this mod.");
        next.id = replace;
    }
    // An earlier version can be imported separately after a confirmed update.
    // The updated profile already owns the original digest's ID in that case.
    if (replace.empty() && !repair) {
        for (const auto &m : catalog.mods) {
            if (m.id != next.id || m.digest == next.digest) continue;
            next.id = next.digest.substr(24,24);
            check(!catalog.find(next.id), "Conflicting mod identities.");
            break;
        }
    }
    auto it = std::find_if(catalog.mods.begin(), catalog.mods.end(),[&](const Mod &m){return m.id==next.id;});
    next.priority = priority.value_or(it == catalog.mods.end() ? FilePriority::Mod : it->priority);
    next.water = water.value_or(it == catalog.mods.end() ? WaterRendering::Automatic : it->water);
    next.clouds = clouds.value_or(it == catalog.mods.end() ? CloudRendering::Automatic : it->clouds);
    publish(catalog,next,stage.path,repair || next.id == replace,progress);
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
    Staging stage(directory,file);
    extract(file,stage.path,progress);
    {
        const auto patch = inspect(stage.path,&progress);
        const auto originalMod = inspect(original,&progress);
        check(originalMod.digest == installed->digest, "Mod files changed. Reimport the mod before patching.");
        check(patch.family == ModFamily::Other || originalMod.family == ModFamily::Other ||
              patch.family == originalMod.family, "This patch belongs to a different mod.");
        if (rotr186Patch(patch))
            check(originalMod.title == "Rise of the Reds 1.85" || originalMod.title == patch.title,
                  "This patch requires Rise of the Reds 1.85.");
    }

    Package::retainBaseFiles(original,stage.path,progress);
    const auto merged = inspect(stage.path,&progress);
    if (!merged.blocker.empty()) throw std::runtime_error(merged.blocker);
    check(!rotr186Patch(merged), "This patch requires the full Rise of the Reds 1.85 mod.");
    if (merged.digest == installed->digest) return *installed;
    // A patch must stay with the selected profile, even when the same release
    // has already been imported as a separate mod.
    for (const auto &m : catalog.mods)
        check(!m.installed || m.digest != merged.digest, "The patched version is already installed separately.");
    Mod next = *installed;
    next.digest = merged.digest;
    next.blocker.clear();
    if (!merged.title.empty()) next.name = merged.title;
    publish(catalog,next,stage.path,true,progress);
    return next;
}

void Manager::publish(Library &catalog, const Mod &next, const fs::path &stage, bool replace, Progress &progress) const
{
    auto target = content(next.id);
    auto backup = directory/("backup-" + next.id);
    check(!progress.cancel, "Import cancelled.");
    bool exists = fs::exists(target);
    if (exists) {
        check(replace && !fs::exists(backup), "Mod folder already exists.");
        fs::rename(target,backup);
    }
    try {
        fs::rename(stage,target);
        auto it = std::find_if(catalog.mods.begin(), catalog.mods.end(),[&](const Mod &m){return m.id==next.id;});
        if (it == catalog.mods.end()) catalog.mods.push_back(next);
        else *it = next;
        save(catalog);
    } catch (...) {
        if (fs::exists(target)) fs::rename(target,stage);
        if (exists) fs::rename(backup,target);
        throw;
    }
    if (exists) fs::remove_all(backup);
}

void Manager::select(const std::string &id, std::optional<FilePriority> priority,
                     std::optional<WaterRendering> water, std::optional<CloudRendering> clouds)
{
    prepare();
    auto library = read();
    if (!id.empty()) {
        auto m = std::find_if(library.mods.begin(),library.mods.end(),
                              [&](const Mod &item) { return item.id == id && item.installed; });
        check(m != library.mods.end() && id != library.pendingRemoval && fs::is_directory(content(id)),
              "This mod is unavailable.");
        if (!m->blocker.empty()) throw std::runtime_error(m->blocker);
        if (priority) m->priority = *priority;
        if (water) m->water = *water;
        if (clouds) m->clouds = *clouds;
    }
    library.selected = id;
    save(library);
    // No change to simulation inputs, archive lookup or save/replay identity.
    if (this == store.get() && !id.empty() && id == activeId) {
        if (water) mount.water = *water;
        if (clouds) mount.clouds = *clouds;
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
    auto user = profile(id);
    for (auto &m : catalog.mods) if (m.id == id) m.installed = false;
    save(catalog);
    fs::remove_all(files);
    if (eraseProfile) fs::remove_all(user);
}

Mount Manager::launch(bool vanillaOnly, std::string &id)
{
    id.clear();
    if (vanillaOnly || !fs::exists(directory)) return {};
    if (!fs::exists(directory/"Mods.ini") && !fs::exists(directory/"mods")) return {};
    prepare();
    // The launch lock is held and no import worker has been started yet.
    // Only the manager's numeric staging directories may be discarded.
    for (const auto &entry : fs::directory_iterator(directory)) {
        auto name = entry.path().filename().u8string();
        if (name.compare(0,6,"stage-") || name.size() <= 6 || name.size() > 16 ||
            name.find_first_not_of("0123456789",6) != name.npos || !entry.is_directory()) continue;
        plain(entry.path());
        fs::remove_all(entry.path());
    }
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
    // A crash between rename and publication can leave a complete copy
    // without a catalog row. Re-index it, never auto-select recovered data.
    bool changed = corrupt;
    for (const auto &entry : fs::directory_iterator(directory/"mods")) {
        auto key = entry.path().filename().u8string();
        if (!hex(key) || std::any_of(catalog.mods.begin(), catalog.mods.end(),
            [&](const Mod &m) { return m.id == key; })) continue;
        try {
            auto data = inspect(content(key));
            if (!corrupt && data.digest.substr(0,24) != key) continue;
            catalog.mods.push_back({key,data.title.empty() ? "Recovered " + key.substr(0,8) : data.title,
                                    data.digest,data.blocker});
            changed = true;
        } catch (const std::runtime_error &) {
            // An invalid orphan must not prevent use of the other mods.
        }
    }
    if (changed) save(catalog);
    if (corrupt) {
        ready();
        throw std::runtime_error("Damaged Mods.ini backed up. Check the recovered mods before selecting one.");
    }
    if (!catalog.pendingRemoval.empty()) {
        remove(catalog.pendingRemoval,catalog.deleteProfile,{});
        catalog = read();
    }
    for (const auto &item : catalog.mods) {
        auto backup = directory/("backup-"+item.id);
        if (!item.installed || !fs::exists(backup)) continue;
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
        auto result = inspect(content(mod->id),nullptr,true);
        check(result.blocker.empty() && result.digest==mod->digest, "Mod files changed. Please reimport.");
        result.priority = mod->priority;
        result.water = mod->water;
        result.clouds = mod->clouds;
        if (result.priority == FilePriority::Game) {
            // Saves and replays require the same effective rules. Keep the old
            // fingerprint for mod overrides and the catalog's content hash intact.
            Sha256 hash;
            const auto identity = "game-priority:" + result.digest;
            hash.Update(identity.data(),identity.size());
            unsigned char bytes[32];
            char hex[65];
            hash.Final(bytes);
            Sha256::Hex(bytes,hex);
            result.digest = hex;
        }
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
    for (auto it = mount.waterModels.begin(); it != mount.waterModels.end();) {
        if (!mount.contains("art/w3d/"+it->first+".w3d")) it = mount.waterModels.erase(it);
        else ++it;
    }
}
const std::string &running() { return activeId; }
const std::string &message() { return notice; }

void startup(const std::string &vanilla, bool vanillaOnly)
{
    try {
        std::string path = vanilla;
#ifndef _WIN32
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
        if (activeId.empty()) return;
        std::string dir = store->profile(activeId).string()+"\\";
        check(dir.size()<1024, "Mod profile path is too long.");
        std::strcpy(profileOverride(),dir.c_str());
    } catch (const std::exception &e) {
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
    if (!active()) return;
    try { manager().ready(); }
    catch (const std::exception &e) { notice=e.what(); }
}
} // namespace Mods
