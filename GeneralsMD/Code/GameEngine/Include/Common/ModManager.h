// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace Mods {
namespace fs = std::filesystem;
struct Mod {
    std::string id, name, digest, blocker;
    bool installed = true;
};
struct Library {
    std::string selected, pendingRemoval;
    bool deleteProfile = false;
    std::vector<Mod> mods;
    const Mod *find(const std::string &id) const;
};
struct Progress {
    std::atomic<bool> cancel{false};
    std::atomic<uint64_t> bytes{0};
};
struct Mount {
    std::vector<std::string> archives;
    std::map<std::string, size_t> members; // game path -> first archive index
    std::map<std::string, std::string> loose;
    std::map<std::string, std::string> adapted; // runtime-only translations of selected INI files
    std::string digest, blocker, title;
    size_t entries = 0;
};
std::string key(std::string path);
bool matches(const std::string &name, const std::string &pattern);
bool protectedAsset(const std::string &path);
Mount inspect(const fs::path &content, Progress *progress = nullptr, bool forLaunch = false);
void adaptReborn(std::map<std::string, std::string> &files);
void extract(const fs::path &source, const fs::path &staging, Progress &progress);

class Manager {
public:
    Manager(fs::path root, fs::path vanilla);
    const fs::path &root() const { return directory; }
    fs::path content(const std::string &id) const;
    fs::path profile(const std::string &id) const;
    Library read() const;
    Mod importMod(const fs::path &source, Progress &progress, const std::string &replace = {});
    void select(const std::string &id);
    void remove(const std::string &id, bool eraseProfile, const std::string &running);
    Mount launch(bool vanillaOnly, std::string &id);
    void ready();
private:
    fs::path directory, base;
    void prepare() const;
    void save(const Library &catalog) const;
};

// Only startup changes the current mount. UI operations affect the next process.
Manager &manager();
const Mount &current();
const std::string &running();
const std::string &message();
void startup(const std::string &vanilla, bool vanillaOnly);
void menuReady();
void requestRestart();
bool restarting();
} // namespace Mods
