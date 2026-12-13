#pragma once

#ifdef _WIN32

#include <string>

namespace WinSteam {
struct Installs {
    std::wstring zeroHour;
    std::wstring generals;
};

// Read the client's own library, libraryfolders.vdf and the two app manifests.
Installs findInstalls(const std::wstring &client);
bool hasBothGames();
const std::string &zeroHourRoot();
const std::string &generalsRoot();

// Bridge the engine's ANSI paths and native directory entries from Steam.
std::wstring nativePath(const std::string &name);
std::string engineFile(const std::wstring &name);

// Returns the package path when present or outside the game's asset directories.
std::string readPath(const char *path);
// FFmpeg opens UTF-8 paths on Windows. The engine supplies ANSI filenames.
std::string moviePath(const char *path);
bool assetDirectory(const std::string &directory);
}
#endif // _WIN32
