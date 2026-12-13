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

fs::path registryPath(HKEY hive, const wchar_t *name, DWORD flags)
{
    wchar_t path[32768];
    DWORD bytes = sizeof(path);
    if (RegGetValueW(hive, L"Software\\Valve\\Steam", name, RRF_RT_REG_SZ | flags, nullptr, path, &bytes) == ERROR_SUCCESS)
        return path;
    return {};
}

WinSteam::Installs discover()
{
    std::vector<fs::path> clients = {registryPath(HKEY_CURRENT_USER, L"SteamPath", 0),
        registryPath(HKEY_LOCAL_MACHINE, L"InstallPath", RRF_SUBKEY_WOW6432KEY),
        registryPath(HKEY_LOCAL_MACHINE, L"InstallPath", RRF_SUBKEY_WOW6464KEY)};
    for (const wchar_t *variable : {L"ProgramFiles(x86)", L"ProgramFiles"}) {
        if (const wchar_t *dir = _wgetenv(variable)) clients.push_back(fs::path(dir) / "Steam");
    }
    WinSteam::Installs result;
    for (const auto &client : clients) {
        if (client.empty()) continue;
        const auto found = WinSteam::findInstalls(client.native());
        if (result.zeroHour.empty()) result.zeroHour = found.zeroHour;
        if (result.generals.empty()) result.generals = found.generals;
        if (!result.zeroHour.empty() && !result.generals.empty()) break;
    }
    return result;
}
const WinSteam::Installs &installed()
{
    static const auto roots = discover();
    return roots;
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
}

WinSteam::Installs WinSteam::findInstalls(const std::wstring &clientPath)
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
        if (result.zeroHour.empty()) result.zeroHour = gameFolder(apps, "appmanifest_2732960.acf",
            "Command & Conquer Generals - Zero Hour", "INIZH.big").native();
        if (result.generals.empty()) result.generals = gameFolder(apps, "appmanifest_2229870.acf",
            "Command and Conquer Generals", "Textures.big").native();
        if (!result.zeroHour.empty() && !result.generals.empty()) break;
    }
    return result;
}

bool WinSteam::hasBothGames()
{
    const auto &games = installed();
    return !games.zeroHour.empty() && !games.generals.empty();
}

const std::string &WinSteam::zeroHourRoot()
{
    static const std::string root = regular("INIZH.big") ? std::string() : enginePath(installed().zeroHour);
    return root;
}

const std::string &WinSteam::generalsRoot()
{
    static const std::string root = enginePath(installed().generals);
    return root;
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
