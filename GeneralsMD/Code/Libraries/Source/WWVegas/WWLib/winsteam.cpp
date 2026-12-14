#include "winsteam.h"

#include <windows.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;
namespace {
bool regular(const fs::path &path)
{
    std::error_code error;
    return fs::is_regular_file(path, error);
}

fs::path utf8Path(const std::string &text)
{
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, nullptr, 0);
    if (length <= 1) return {};
    std::wstring path(length, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, &path[0], length);
    path.pop_back();
    return path;
}

// Steam writes one quoted key/value pair per line, with backslashes doubled.
std::vector<std::string> values(const fs::path &file, const char *key, bool legacyLibraries = false)
{
    std::ifstream input(file);
    std::vector<std::string> result;
    std::string line;
    while (std::getline(input, line)) {
        auto start = line.find_first_not_of(" \t");
        if (start == line.npos || line[start] != '"') continue;
        auto end = line.find('"', start + 1);
        if (end == line.npos) continue;
        auto name = line.substr(start + 1, end - start - 1);
        if (name != key && !(legacyLibraries && !name.empty() && name.find_first_not_of("0123456789") == name.npos)) continue;
        start = line.find_first_not_of(" \t", end + 1);
        if (start == line.npos || line[start] != '"') continue;
        std::string value;
        for (size_t i = start + 1; i < line.size(); ++i) {
            if (line[i] == '"') { result.push_back(value); break; }
            if (line[i] == '\\' && i + 1 < line.size() && (line[i + 1] == '\\' || line[i + 1] == '"')) ++i;
            value += line[i];
        }
    }
    return result;
}

fs::path gameFolder(const fs::path &apps, const char *manifest, const char *defaultName, const char *archive)
{
    auto names = values(apps / manifest, "installdir");
    names.emplace_back(defaultName);
    for (const auto &name : names) {
        const fs::path leaf = utf8Path(name);
        if (leaf.empty() || leaf != leaf.filename() || leaf == "." || leaf == "..") continue;
        auto dir = apps / "common" / leaf;
        if (regular(dir / archive)) return dir;
    }
    return {};
}

std::wstring registryPath(HKEY hive, const wchar_t *key, const wchar_t *name, DWORD view)
{
    wchar_t path[32768];
    DWORD bytes = sizeof(path);
    if (RegGetValueW(hive, key, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | view,
                     nullptr, path, &bytes) == ERROR_SUCCESS && fs::path(path).is_absolute())
        return path;
    return {};
}

// Two installers can overwrite the same EA InstallPath. Windows still has
// separate Installed Apps entries for them. Only the opt-in picker needs these.
void appendInstalledApps(HKEY hive, DWORD view, std::vector<WinSteam::Installs> &registrations)
{
    constexpr auto key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    HKEY apps;
    const REGSAM access = KEY_READ | (view == RRF_SUBKEY_WOW6432KEY ? KEY_WOW64_32KEY : KEY_WOW64_64KEY);
    if (RegOpenKeyExW(hive, key, 0, access, &apps) != ERROR_SUCCESS) return;
    for (DWORD i = 0; ; ++i) {
        wchar_t subkey[256], name[512];
        DWORD length = 256, bytes = sizeof(name);
        if (RegEnumKeyExW(apps, i, subkey, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        if (RegGetValueW(apps, subkey, L"DisplayName", RRF_RT_REG_SZ, nullptr, name, &bytes) != ERROR_SUCCESS)
            continue;
        if (FindStringOrdinal(FIND_FROMSTART, name, -1, L"Generals", -1, TRUE) < 0 &&
            FindStringOrdinal(FIND_FROMSTART, name, -1, L"Zero Hour", -1, TRUE) < 0) continue;
        const auto folder = registryPath(apps, subkey, L"InstallLocation", 0);
        if (!folder.empty()) registrations.push_back({folder, {}});
    }
    RegCloseKey(apps);
}

fs::path cleanFolder(fs::path path)
{
    if (!path.is_absolute()) return {};
    path = path.lexically_normal();
    return path.has_filename() ? path : path.parent_path();
}

const wchar_t *const expansions[] = {
    L"Command and Conquer Generals Zero Hour", L"Command & Conquer Generals Zero Hour",
    L"Command & Conquer Generals - Zero Hour", L"Command & Conquer(tm) Generals Zero Hour", L"Zero Hour"
};

fs::path baseFolder(const fs::path &folder, bool siblingsOnly = false)
{
    if (folder.empty()) return {};
    if (!siblingsOnly && regular(folder / "Textures.big")) return folder;
    for (const wchar_t *name : {L"Command and Conquer Generals", L"Command & Conquer Generals",
                                L"Command & Conquer(tm) Generals", L"Generals"}) {
        const auto dir = folder / name;
        if (regular(dir / "Textures.big")) return dir;
    }
    if (!siblingsOnly && regular(folder / "ZH_Generals" / "Textures.big")) return folder / "ZH_Generals";
    return {};
}

fs::path preferenceFile()
{
    if (const auto *dir = _wgetenv(L"ZH_USER_DATA_DIR"); dir && *dir)
        return fs::path(dir) / "generals-modernized" / "install-paths.txt";
    if (const auto *dir = _wgetenv(L"LOCALAPPDATA"); dir && *dir)
        return fs::path(dir) / "GeneralsModernized" / "install-paths.txt";
    return {};
}

struct EngineFolders {
    std::string zeroHour, generals;
};

EngineFolders &selected()
{
    static EngineFolders folders;
    return folders;
}

// Legacy engine file APIs take paths in the process ANSI code page.
std::string enginePath(fs::path path, bool directory = true)
{
    if (path.empty()) return {};
    path.make_preferred();
    const bool utf8 = GetACP() == CP_UTF8;
    auto encode = [utf8, directory](const std::wstring &name) -> std::string {
        const DWORD flags = utf8 ? 0 : WC_NO_BEST_FIT_CHARS;
        BOOL substituted = FALSE;
        int length = WideCharToMultiByte(CP_ACP, flags, name.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (length <= 1) return {};
        std::string result(length, '\0');
        if (!WideCharToMultiByte(CP_ACP, flags, name.c_str(), -1, &result[0], length,
                                 nullptr, utf8 ? nullptr : &substituted) || substituted) return {};
        if (directory) result.back() = '\\';
        else result.pop_back();
        return result;
    };
    auto result = encode(path.native());
    if (result.empty()) {
        wchar_t shortName[32768];
        DWORD count = GetShortPathNameW(path.c_str(), shortName, 32768);
        if (count && count < 32768) result = encode(shortName);
    }
    return result;
}

// The picker and the archive loader must agree about which pairs can be used.
// A local or merged archive takes precedence over any external directory.
bool prepareRoots(const fs::path &package, const WinSteam::Installs &games, EngineFolders &roots)
{
    if (!games.complete()) return false;
    const fs::path zh(games.zeroHour), base(games.generals);
    std::error_code ec;
    if (!package.empty() && regular(package / "Textures.big") && !fs::equivalent(package, base, ec)) return false;
    if (regular(zh / "Textures.big") && !fs::equivalent(zh, base, ec)) return false;
    roots = {enginePath(zh), enginePath(base)};
    if (roots.zeroHour.empty() || roots.generals.empty()) return false;
    if (!package.empty() && regular(package / "INIZH.big")) {
        if (!fs::equivalent(package, zh, ec)) return false;
        roots.zeroHour.clear(); // the package is already enumerated by the engine
    }
    return true;
}
}

WinSteam::Installs WinSteam::findInstalls(const std::wstring &clientPath, std::vector<Installs> *otherLibraries)
{
    const fs::path client(clientPath);
    std::vector<fs::path> libraries{client};
    for (const auto &value : values(client / "steamapps/libraryfolders.vdf", "path", true)) {
        auto path = utf8Path(value);
        if (path.is_absolute() && std::find(libraries.begin(), libraries.end(), path) == libraries.end())
            libraries.push_back(path);
    }
    Installs result;
    for (const auto &library : libraries) {
        auto apps = library / "steamapps";
        Installs libraryGames;
        if (otherLibraries || result.zeroHour.empty()) libraryGames.zeroHour = gameFolder(apps,
            "appmanifest_2732960.acf", "Command & Conquer Generals - Zero Hour", "INIZH.big").native();
        if (otherLibraries || result.generals.empty()) libraryGames.generals = gameFolder(apps,
            "appmanifest_2229870.acf", "Command and Conquer Generals", "Textures.big").native();
        if (result.zeroHour.empty()) result.zeroHour = libraryGames.zeroHour;
        else if (otherLibraries && !libraryGames.zeroHour.empty()) otherLibraries->push_back(libraryGames);
        if (result.generals.empty()) result.generals = libraryGames.generals;
        if (result.complete() && !otherLibraries) break;
    }
    return result;
}

WinSteam::Installs WinSteam::findFolders(const Installs &folders)
{
    // The EA app registers a collection directory for both games. Disc installs
    // usually register the two game directories themselves.
    const auto root = cleanFolder(folders.zeroHour);
    if (root.empty()) return {};
    fs::path zh = root;
    if (!regular(zh / "INIZH.big")) {
        for (const auto *name : expansions) {
            if (regular(root / name / "INIZH.big")) {
                zh = root / name;
                break;
            }
        }
        if (zh == root) return {};
    }
    fs::path base;
    if (!folders.generals.empty()) base = baseFolder(cleanFolder(folders.generals));
    else if (regular(zh / "Textures.big")) base = zh; // merged installation
    else {
        // Prefer the collection's full base game over its bundled ZH_Generals copy.
        if (zh != root || zh.filename() == zh.parent_path().filename())
            base = baseFolder(zh.parent_path(), true);
        if (base.empty() && regular(zh / "ZH_Generals" / "Textures.big")) base = zh / "ZH_Generals";
        if (base.empty()) base = baseFolder(zh.parent_path(), true);
    }
    return {zh.native(), base.native()};
}

WinSteam::Installs WinSteam::resolve(const SearchPaths &paths, std::vector<Installs> *choices)
{
    if (choices) choices->clear();
    const auto package = cleanFolder(paths.package);
    // Keep the first pairing for each physical installation, even when the
    // registry, a saved path and a junction name the same Zero Hour files.
    auto offer = [&](const Installs &games) {
        if (!games.complete()) return false;
        if (!choices) return true;
        std::error_code ec;
        for (const auto &seen : *choices)
            if (fs::equivalent(fs::path(seen.zeroHour), fs::path(games.zeroHour), ec)) return false;
        EngineFolders roots;
        if (prepareRoots(package, games, roots)) choices->push_back(games);
        return false;
    };
    // Local archives are mounted before external files. Never silently put a
    // second Zero Hour installation underneath a portable copy.
    if (!package.empty() && regular(package / "INIZH.big")) {
        auto local = findFolders({package.native(), {}});
        if (!local.complete() && !_wcsicmp(local.zeroHour.c_str(), paths.saved.zeroHour.c_str())) {
            auto saved = findFolders(paths.saved);
            if (saved.complete()) local = saved;
        }
        for (const auto &entry : paths.registrations) {
            if (local.complete()) break;
            if (entry.zeroHour.empty() && !entry.generals.empty()) {
                auto pair = findFolders({local.zeroHour, entry.generals});
                if (pair.complete()) local = pair;
            }
        }
        offer(local);
        return local;
    }
    if (paths.saved.complete()) {
        auto saved = findFolders(paths.saved);
        if (offer(saved)) return saved;
    }
    for (const auto &client : paths.steamClients) {
        if (client.empty()) continue;
        std::vector<Installs> extra;
        auto steam = findInstalls(client, choices ? &extra : nullptr);
        const auto primary = steam.complete() ? steam : findFolders(steam);
        if (offer(primary)) return primary;
        for (auto &copy : extra) {
            if (copy.generals.empty()) copy.generals = steam.generals;
            offer(copy.complete() ? copy : findFolders(copy));
        }
    }
    for (const auto &entry : paths.registrations) {
        auto games = findFolders({entry.zeroHour, {}});
        if (!games.complete() && !games.zeroHour.empty() && !entry.generals.empty())
            games = findFolders(entry);
        if (offer(games)) return games;
    }
    for (const auto &dir : paths.programFiles) {
        // Check only known layouts. An EA collection's outer and inner Zero
        // Hour directories can have exactly the same name.
        for (const auto *publisher : {L"EA Games", L"Origin Games", L"Electronic Arts", L""}) {
            const auto parent = fs::path(dir) / publisher;
            std::error_code ec;
            if (!fs::is_directory(parent, ec)) continue;
            auto games = findFolders({parent.native(), {}});
            if (offer(games)) return games;
            for (const auto *name : {L"Command and Conquer Generals Zero Hour", L"Command & Conquer The First Decade"}) {
                games = findFolders({(parent / name).native(), {}});
                if (offer(games)) return games;
            }
            if (choices) {
                // A publisher can have multiple sibling editions. findFolders
                // above stops at the first expansion name it recognizes.
                for (const auto *name : expansions)
                    offer(findFolders({(parent / name).native(), {}}));
            }
        }
    }
    return choices && !choices->empty() ? choices->front() : Installs{};
}

WinSteam::SearchPaths WinSteam::systemPaths(bool includeInstalledApps)
{
    SearchPaths paths;
    std::error_code ec;
    paths.package = fs::current_path(ec).native();
    std::ifstream saved(preferenceFile());
    std::string zh, base;
    if (std::getline(saved, zh) && std::getline(saved, base))
        paths.saved = {utf8Path(zh).native(), utf8Path(base).native()};

    for (HKEY hive : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        for (DWORD view : {RRF_SUBKEY_WOW6432KEY, RRF_SUBKEY_WOW6464KEY}) {
            paths.steamClients.push_back(registryPath(hive, L"Software\\Valve\\Steam",
                hive == HKEY_CURRENT_USER ? L"SteamPath" : L"InstallPath", view));
            paths.registrations.push_back({
                registryPath(hive, L"Software\\Electronic Arts\\EA Games\\Command and Conquer Generals Zero Hour", L"InstallPath", view),
                registryPath(hive, L"Software\\Electronic Arts\\EA Games\\Generals", L"InstallPath", view)});
            paths.registrations.push_back({
                registryPath(hive, L"Software\\EA Games\\Command and Conquer Generals Zero Hour", L"Install Dir", view), {}});
        }
    }
    if (includeInstalledApps) {
        for (HKEY hive : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
            for (DWORD view : {RRF_SUBKEY_WOW6432KEY, RRF_SUBKEY_WOW6464KEY})
                appendInstalledApps(hive, view, paths.registrations);
    }
    for (const auto *variable : {L"ProgramFiles", L"ProgramFiles(x86)"}) {
        if (const wchar_t *dir = _wgetenv(variable); dir && *dir) {
            paths.programFiles.emplace_back(dir);
            paths.steamClients.push_back((fs::path(dir) / "Steam").native());
        }
    }
    return paths;
}

bool WinSteam::remember(const Installs &folders)
{
    const auto path = preferenceFile();
    if (!folders.complete() || path.empty()) return false;
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) return false;
    std::ofstream out(path);
    for (const auto &folder : {folders.zeroHour, folders.generals}) {
        const auto utf8 = fs::path(folder).u8string();
        out.write(reinterpret_cast<const char *>(utf8.data()), utf8.size()) << '\n';
    }
    out.close();
    return bool(out);
}

bool WinSteam::selectInstalls(const Installs &folders)
{
    EngineFolders roots;
    if (!prepareRoots(".", folders, roots)) return false;
    selected() = std::move(roots);
    return true;
}

const std::string &WinSteam::zeroHourRoot()
{
    return selected().zeroHour;
}

const std::string &WinSteam::generalsRoot()
{
    return selected().generals;
}

bool WinSteam::assetDirectory(const std::string &directory)
{
    if (directory.empty() || directory.find(':') != directory.npos) return false;
    std::string path = directory;
    std::replace(path.begin(), path.end(), '/', '\\');
    path += '\\';
    if (path.find("\\..\\") != path.npos) return false;
    for (const char *prefix : {"Data\\", "Art\\", "Maps\\", "Window\\"})
        if (_strnicmp(path.c_str(), prefix, strlen(prefix)) == 0) return true;
    return false;
}

std::string WinSteam::readPath(const char *path)
{
    const auto &root = zeroHourRoot();
    if (root.empty() || GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) return path;
    const std::string name(path);
    auto slash = name.find_last_of("/\\");
    if (slash == name.npos) {
        const auto dot = name.find_last_of('.');
        const bool archive = dot != name.npos && _stricmp(name.c_str() + dot, ".big") == 0;
        if (name.find(':') != name.npos || (!archive && _stricmp(path, "langdata.dat") != 0 &&
            _stricmp(path, "Install_Final.bmp") != 0)) return path;
    } else if (!assetDirectory(name.substr(0, slash))) return path;
    return root + path;
}

std::string WinSteam::engineFile(const std::wstring &name)
{
    return enginePath(name, false);
}

std::wstring WinSteam::nativePath(const std::string &resolved)
{
    const int size = MultiByteToWideChar(CP_ACP, 0, resolved.c_str(), -1, nullptr, 0);
    if (size <= 1) return {};
    std::wstring wide(size, L'\0');
    MultiByteToWideChar(CP_ACP, 0, resolved.c_str(), -1, &wide[0], size);
    wide.pop_back();
    return wide;
}

std::string WinSteam::moviePath(const char *path)
{
    const auto resolved = readPath(path);
    if (GetACP() == CP_UTF8) return resolved;
    const auto utf8 = fs::path(nativePath(resolved)).u8string();
    return std::string(utf8.begin(), utf8.end());
}
