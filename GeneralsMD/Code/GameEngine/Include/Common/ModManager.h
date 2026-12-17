// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Mods {
namespace fs = std::filesystem;
enum class FilePriority { Mod, Game };
enum class WaterRendering { Automatic, Preserve, DisableReflections };
enum class CloudRendering { Automatic, Preserve };
enum class ModFamily {
    Other, Contra, RA3, Reborn, ShockWave, RiseOfTheReds, RedAlertRedux, TiberianDawnRedux,
    OperationFirestorm, ColdWarCrisis
};

// One decorative water surface. Day/night and size variants of the same
// surface are alternatives, not additional layers in the compatibility UI.
struct WaterOverlay {
    unsigned layers = 0;
    unsigned char streaks = 0; // material passes that project white bands
    bool replaceModern = false;
    bool hide(WaterRendering mode, bool modern) const {
        return layers && (mode == WaterRendering::DisableReflections ||
                          (mode == WaterRendering::Automatic && modern && replaceModern));
    }
    unsigned char hiddenPasses(WaterRendering mode, bool modern) const {
        return mode == WaterRendering::Automatic && !modern ? streaks : 0;
    }
};
struct Mod {
    std::string id, name, digest, blocker;
    bool installed = true;
    FilePriority priority = FilePriority::Mod;
    WaterRendering water = WaterRendering::Automatic;
    CloudRendering clouds = CloudRendering::Automatic;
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
    std::map<std::string, std::string> adapted; // runtime-only INI translations and W3D variants
    std::string digest, blocker, title;
    size_t entries = 0;
    FilePriority priority = FilePriority::Mod;
    WaterRendering water = WaterRendering::Automatic;
    CloudRendering clouds = CloudRendering::Automatic;
    bool reduxArt = false;
    ModFamily family = ModFamily::Other;
    std::map<std::string, WaterOverlay, std::less<>> waterModels;

    bool contains(const std::string &path) const;
    std::string modelAlias(const char *lowerName) const;
    bool hasTexture(const std::string &filename, const std::string &language) const;
    bool suppressPropShadow(const char *model) const;
    void indexWaterModel(const std::string &name, const std::vector<unsigned char> &bytes);
    WaterOverlay waterModel(const char *model) const;
    WaterOverlay waterSummary() const;
    bool replaceWaterOverlays(bool modern) const {
        return reduxArt && (water == WaterRendering::DisableReflections ||
                            (modern && water == WaterRendering::Automatic));
    }
    bool replaceCloudOverlays(bool modern) const {
        return modern && reduxArt && clouds == CloudRendering::Automatic;
    }
};
bool isReduxWaterOverlay(const char *model);
bool isReduxCloudOverlay(const char *model);
bool isReduxWaterPlane(const char *objectTemplate);
std::string key(std::string path);
bool matches(const std::string &name, const std::string &pattern);
bool protectedAsset(const std::string &path);
Mount inspect(const fs::path &content, Progress *progress = nullptr, bool forLaunch = false);
WaterOverlay inspectWater(const fs::path &content);
void adaptReborn(std::map<std::string, std::string> &files);
void extract(const fs::path &source, const fs::path &staging, Progress &progress);

class Manager {
public:
    Manager(fs::path root, fs::path vanilla);
    const fs::path &root() const { return directory; }
    fs::path content(const std::string &id) const;
    fs::path profile(const std::string &id) const;
    Library read() const;
    Mod importMod(const fs::path &source, Progress &progress, const std::string &replace = {},
                  std::optional<FilePriority> priority = {}, std::optional<WaterRendering> water = {},
                  std::optional<CloudRendering> clouds = {});
    Mod applyPatch(const std::string &id, const fs::path &source, Progress &progress);
    void select(const std::string &id, std::optional<FilePriority> priority = {},
                std::optional<WaterRendering> water = {}, std::optional<CloudRendering> clouds = {});
    void remove(const std::string &id, bool eraseProfile, const std::string &running);
    Mount launch(bool vanillaOnly, std::string &id);
    void ready();
private:
    fs::path directory, base;
    void prepare() const;
    void save(const Library &catalog) const;
    void publish(Library &catalog, const Mod &next, const fs::path &stage, bool replace, Progress &progress) const;
};

// File changes affect the next process. Render-only preferences can change on Accept.
Manager &manager();
const Mount &current();
const std::string &running();
const std::string &message();
void startup(const std::string &vanilla, bool vanillaOnly);
// Resolve once against the completed game file index, before adding any mod archives.
void resolveFilePriority(const std::function<bool(const char *)> &gameHasFile);
void menuReady();
void requestRestart();
bool restarting();
} // namespace Mods
