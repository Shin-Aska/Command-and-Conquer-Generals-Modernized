// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace Mods {
namespace fs = std::filesystem;
enum class FilePriority { Mod, Game };
enum class WaterRendering { Enabled, Disabled };
enum class CloudRendering { Enabled, Disabled };
enum class BloomBoxRendering { Enabled, Disabled };
enum class ModFamily {
    Other, Contra, RA3, Reborn, ShockWave, RiseOfTheReds, RedAlertRedux, TiberianDawnRedux,
    OperationFirestorm, ColdWarCrisis, ZeroHourEnhanced, Revolution
};

// One decorative water surface. Day/night and size variants of the same
// surface are alternatives, not additional layers in the compatibility UI.
struct WaterOverlay {
    unsigned layers = 0;
    bool replaceModern = false;
    bool envBump = false;
    bool hide(WaterRendering mode, bool modern) const {
        // Modern Water always replaces overlapping surfaces. The mod setting
        // controls only identified EnvBump water surfaces in Classic Water.
        return layers && (modern ? (envBump || replaceModern) : (envBump && mode == WaterRendering::Disabled));
    }
};
struct EffectSummary {
    WaterOverlay water;
    bool cloudTexture = false;
    bool bloomBox = false;
    bool modernClouds = false;

    // These are profile settings. Offer a switch if it works in either mode.
    bool supportsWater() const { return water.hide(WaterRendering::Disabled, false); }
    bool supportsClouds() const { return cloudTexture || modernClouds; }
};
struct Mod {
    std::string id, name, digest, blocker;
    std::string ruleStamp; // Immutable accepted rule revision; empty reads legacy profile choices.
    std::string displayName; // Profile label; empty keeps the detected package title.
    const std::string &label() const { return displayName.empty() ? name : displayName; }
    bool installed = true;
    FilePriority priority = FilePriority::Mod;
    WaterRendering water = WaterRendering::Enabled;
    CloudRendering clouds = CloudRendering::Enabled;
    BloomBoxRendering bloomBox = BloomBoxRendering::Enabled;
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
struct PackageRequirement { std::string digest, version, ruleStamp; };
struct PackageExclusion { std::string package, path; };
struct PackageRules {
    std::string digest, version;
    unsigned api = 1;
    bool ordered = false; // Explicit sibling conflict order, dependencies listed first to last.
    std::vector<PackageRequirement> requirements;
    std::vector<PackageExclusion> exclusions;
    std::map<std::string,std::string> files; // canonical package path -> file content digest
    std::map<std::string,std::string> providers; // game path -> required package digest
};
std::string serializeRules(const PackageRules &rules);
PackageRules parseRules(const std::string &text);
std::vector<PackageRules> parseRuleBundle(const std::string &text);

// Presentation of the three native story slots, in display order. Labels
// and tooltips are string keys. Campaign IDs and mission links stay intact.
struct CampaignMenu {
    struct Row { const char *slot, *label, *tooltip; };
    Row rows[3];
    bool hideUnusedChallenge;
    bool hideRetailCampaigns;
};

struct Mount {
    std::vector<std::string> archives;
    std::map<std::string, size_t> members; // game path -> first archive index
    std::map<std::string, std::string> loose;
    std::map<std::string, std::string> adapted; // runtime-only INI translations and W3D variants
    std::string digest, blocker, title;
    std::map<std::string,std::string> fileDigests; // canonical package path -> content digest (inspection)
    std::map<std::string,std::string> requiredProviders; // normalized game path -> pinned required package
    std::map<std::string,std::vector<std::string>> fileOrigins; // winning loose file/archive first
    std::map<std::string,std::string> sources; // winning game path -> package digest
    std::map<std::string,std::vector<std::string>> overrides; // winning source first
    size_t entries = 0;
    FilePriority priority = FilePriority::Mod;
    WaterRendering water = WaterRendering::Enabled;
    CloudRendering clouds = CloudRendering::Enabled;
    BloomBoxRendering bloomBox = BloomBoxRendering::Enabled;
    bool hasBloomBox = false; // Verified skylight plane in the winning W3D file.
    bool reduxArt = false;
    ModFamily family = ModFamily::Other;
    const CampaignMenu *campaignMenu = nullptr; // static adapter of the winning Campaign.ini
    std::map<std::string, WaterOverlay, std::less<>> waterModels;

    bool contains(const std::string &path) const;
    std::string modelAlias(const char *lowerName) const;
    bool hasTexture(const std::string &filename, const std::string &language) const;
    bool preferTga(const std::string &filename, const std::string &language) const;
    void indexWaterModel(const std::string &name, const std::vector<unsigned char> &bytes);
    WaterOverlay waterModel(const char *model) const;
    WaterOverlay waterSummary() const;
    EffectSummary effectSummary(const std::string &language) const;
    bool hideWaterModel(const char *model, bool modern) const;
    bool replaceWaterOverlays(bool modern) const {
        return modern && reduxArt;
    }
    bool hideBloomBox() const {
        return hasBloomBox && bloomBox == BloomBoxRendering::Disabled;
    }
    bool controlsModernClouds() const {
        // GeneralsZH_forGenerals shares the lighting plane with Redux,
        // but does not use its water or campaign adapters.
        return reduxArt || hasBloomBox;
    }
    bool allowsCloudShadows(bool modern) const {
        // In Classic the switch selects the tile, not whether to draw shadows.
        return !modern || !controlsModernClouds() || clouds == CloudRendering::Enabled;
    }
};
bool isReduxWaterOverlay(const char *model);
bool isBloomBoxModel(const char *model);
bool isReduxWaterPlane(const char *objectTemplate);
std::string key(std::string path);
// Interpret a virtual BIG member name identically during inspection and mounting.
const char *bigMemberPath(const char *archive, const char *path);
bool matches(const std::string &name, const std::string &pattern);
bool protectedAsset(const std::string &path);
Mount inspect(const fs::path &content, Progress *progress = nullptr, bool forLaunch = false,
              const std::vector<std::string> &exclusions = {}, bool fingerprint = true);
EffectSummary inspectEffects(const fs::path &content, const std::string &language);
void adaptReborn(std::map<std::string, std::string> &files);
void extract(const fs::path &source, const fs::path &staging, Progress &progress);

struct ProfileVersion { std::string fingerprint; PackageRules rules; FilePriority priority = FilePriority::Mod; };
struct PackagePreview {
    Mount mount;
    std::vector<PackageRequirement> order; // parents first
    std::vector<std::string> conflicts;
};
class Manager {
public:
    struct DeletedMod {
        enum State { WithProfile, ModOnly, PendingRemoval, Unavailable };
        std::string id, name;
        State state;
    };
    struct ReclaimPlan {
        uint64_t bytes = 0;
        std::vector<std::string> profiles;
    private:
        friend class Manager;
        fs::path origin;
        std::string revision;
        std::vector<fs::path> packages;
        size_t files = 0;
    };
    class Selection {
        friend class Manager;
        Selection() = default;
        fs::path origin;
        Library catalog;
        PackageRules rules;
        std::string revision, id, digest;
        std::optional<FilePriority> priority;
        std::optional<WaterRendering> water;
        std::optional<CloudRendering> clouds;
        std::optional<BloomBoxRendering> bloomBox;
    public:
        Selection(Selection &&) = default;
        Selection &operator=(Selection &&) = default;
        Selection(const Selection &) = delete;
        ~Selection() = default;
    };
    Manager(fs::path root, fs::path vanilla);
    const fs::path &root() const { return directory; }
    fs::path content(const std::string &id) const;
    fs::path profile(const std::string &id) const;
    Library read() const;
    Mod importMod(const fs::path &source, Progress &progress, const std::string &replace = {},
                  std::optional<FilePriority> priority = {}, std::optional<WaterRendering> water = {},
                  std::optional<CloudRendering> clouds = {}, std::optional<BloomBoxRendering> bloomBox = {});
    fs::path packageContent(const std::string &digest) const;
    PackageRules packageRules(const std::string &digest, const std::string &ruleStamp = {}) const;
    PackageRequirement pin(const std::string &id);
    PackageRules profileRules(const std::string &id) const;
    std::string exportRules(const PackageRules &rules) const;
    void exportRules(const std::string &id, const PackageRules &rules, const std::vector<std::string> &preview) const;
    void definePackage(const PackageRules &rules);
    PackagePreview preview(const std::string &id, const std::optional<PackageRules> &rules = {}, bool forLaunch = false, Progress *progress = nullptr) const;
    void configure(const std::string &id, const PackageRules &rules, Progress *progress = nullptr);
    std::vector<std::string> affectedProfiles(const std::string &digest) const;
    std::vector<ProfileVersion> history(const std::string &id) const;
    Mod restore(const std::string &id, const std::string &fingerprint, Progress &progress);
    Mod rename(const std::string &id, const std::string &name);
    Mod clone(const std::string &id, const std::string &name, Progress &progress);
    Mod applyPatch(const std::string &id, const fs::path &source, Progress &progress);
    Selection verifySelection(const std::string &id, std::optional<FilePriority> priority,
                              std::optional<WaterRendering> water, std::optional<CloudRendering> clouds,
                              std::optional<BloomBoxRendering> bloomBox, Progress &progress) const;
    void select(Selection selection);
    void select(const std::string &id, std::optional<FilePriority> priority = {},
                std::optional<WaterRendering> water = {}, std::optional<CloudRendering> clouds = {},
                std::optional<BloomBoxRendering> bloomBox = {});
    void remove(const std::string &id, bool eraseProfile, const std::string &running);
    std::vector<DeletedMod> deletedMods(Progress *progress = nullptr) const;
    Mod restoreDeleted(const std::string &id, Progress &progress);
    // False means the verified destination is live but some old files remain.
    bool moveMod(const std::string &id, const fs::path &parent, Progress &progress);
    ReclaimPlan reclaimable(Progress *progress = nullptr) const;
    void reclaim(const ReclaimPlan &plan) const;
    Mount launch(bool vanillaOnly, std::string &id);
    void ready();
private:
    fs::path directory, base;
    fs::path storage(const std::string &id) const;
    std::vector<fs::path> packageStores(const Library &catalog) const;
    std::set<std::string> requiredPackages(const Library &catalog, const std::string &except, Progress *progress) const;
    void prepare() const;
    void save(const Library &catalog) const;
    PackageRules savedRules(const Mod &mod) const;
    PackagePreview resolve(const Mod &mod, const fs::path &rootPath, const PackageRules &rules, bool forLaunch, Progress *progress) const;
    std::string storeRules(const PackageRules &rules) const;
    void remember(const Mod &mod, const PackageRules &rules, const Mount &mount) const;
    void publish(Library &catalog, const Mod &next, const fs::path &stage, bool replace, Progress &progress,
                 const PackageRules *nextRules = nullptr) const;
    void commitContent(Library &catalog, const Mod &published, const fs::path &stage, bool replace) const;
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
