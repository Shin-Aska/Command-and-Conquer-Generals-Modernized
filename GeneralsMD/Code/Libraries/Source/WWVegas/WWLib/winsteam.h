#pragma once

#ifdef _WIN32

#include <string>
#include <vector>

namespace WinSteam {
struct Installs {
    std::wstring zeroHour;
    std::wstring generals;

    bool complete() const { return !zeroHour.empty() && !generals.empty(); }
};

// Read the client's own library, libraryfolders.vdf and the two app manifests.
Installs findInstalls(const std::wstring &client, std::vector<Installs> *otherLibraries = nullptr);

// Each registration belongs to one registry hive and view. Keep candidates
// together so a partial install cannot borrow data from a different edition.
struct SearchPaths {
    std::wstring package;
    Installs saved;
    std::vector<std::wstring> steamClients;
    std::vector<Installs> registrations;
    std::vector<std::wstring> programFiles;
};
Installs findFolders(const Installs &folders);
SearchPaths systemPaths(bool includeInstalledApps = false);
// By default stop at the first match. The picker also needs all usable
// installations, in the same order, with one entry per Zero Hour folder.
Installs resolve(const SearchPaths &paths = systemPaths(), std::vector<Installs> *choices = nullptr);
bool remember(const Installs &folders);

// Called once after WinMain sets the package working directory, before any reads.
bool selectInstalls(const Installs &folders);
const std::string &zeroHourRoot();
const std::string &generalsRoot();

// Bridge the engine's ANSI paths and native directory entries.
std::wstring nativePath(const std::string &name);
std::string engineFile(const std::wstring &name);

// Returns the package path when present or outside the game's asset directories.
std::string readPath(const char *path);
// FFmpeg opens UTF-8 paths on Windows. The engine supplies ANSI filenames.
std::string moviePath(const char *path);
bool assetDirectory(const std::string &directory);
}
#endif // _WIN32
