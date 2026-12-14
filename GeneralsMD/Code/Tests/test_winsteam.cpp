#include "test_harness.h"
#include "winsteam.h"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <windows.h>

namespace fs = std::filesystem;

namespace {
struct GameFiles {
    fs::path root = fs::temp_directory_path() / ("zh-games-" + std::to_string(GetCurrentProcessId()));

    GameFiles() { if (!fs::create_directory(root)) throw std::runtime_error("Test directory already exists"); }
    ~GameFiles() { std::error_code ec; fs::remove_all(root, ec); }

    fs::path add(const fs::path &folder, const char *name) {
        fs::create_directories(folder);
        std::ofstream(folder / name).put('x');
        return folder;
    }
};
}

TEST(steam_libraries_find_each_game_independently)
{
    // Isolated from the machine's registry, libraries and installed games.
    GameFiles files;
    const auto &root = files.root;
    const auto client = root / "Steam";
    const auto other = root / "Second library";
    const auto apps = client / "steamapps";
    const auto otherApps = other / "steamapps";
    const auto base = apps / "common" / "Command and Conquer Generals";
    const auto zh = otherApps / "common" / "Custom expansion";
    fs::create_directories(base);
    fs::create_directories(zh);
    std::ofstream(base / "Textures.big").put('B');
    std::ofstream(zh / "INIZH.big").put('Z');
    std::ofstream(otherApps / "appmanifest_2732960.acf") << "\"AppState\"\n{\n\"installdir\" \"Custom expansion\"\n}\n";
    // A stale manifest in the main library does not mask the real install on the other drive.
    std::ofstream(apps / "appmanifest_2732960.acf") << "\"installdir\" \"Missing expansion\"\n";
    const auto library = other.u8string();
    const std::string utf8(library.begin(), library.end());
    for (const char *key : {"path", "1"}) {
        std::ofstream(apps / "libraryfolders.vdf") << std::quoted(key) << " " << std::quoted(utf8) << "\n";
        const auto result = WinSteam::findInstalls(client.native());
        CHECK(fs::path(result.zeroHour) == zh);
        CHECK(fs::path(result.generals) == base);
    }
    fs::remove(zh / "INIZH.big");
    CHECK(WinSteam::findInstalls(client.native()).zeroHour.empty());
    CHECK(!WinSteam::assetDirectory("Data/../profiles"));
    CHECK(!WinSteam::assetDirectory("C:/Games/Data"));
    CHECK(WinSteam::assetDirectory("data/english/movies"));
}

TEST(ea_collection_and_program_files)
{
    GameFiles files;
    const auto programFiles = files.root / "Program Files";
    const auto x86 = files.root / "Program Files (x86)";
    const auto collection = x86 / "EA Games" / "Command and Conquer Generals Zero Hour";
    const auto zh = files.add(collection / "Command and Conquer Generals Zero Hour", "INIZH.big");
    const auto base = files.add(collection / "Command and Conquer Generals", "Textures.big");
    files.add(zh / "ZH_Generals", "Textures.big");
    // EA writes both InstallPath values pointing to the same outer folder, with a trailing slash.
    WinSteam::SearchPaths paths;
    const auto outer = (collection / "").native();
    paths.registrations = {{outer, outer}};
    auto games = WinSteam::resolve(paths);
    CHECK(fs::path(games.zeroHour) == zh);
    CHECK(fs::path(games.generals) == base);
    CHECK(fs::path(WinSteam::findFolders({zh.native(), {}}).generals) == base);
    paths.registrations.clear();
    paths.programFiles = {programFiles.native(), x86.native()};
    games = WinSteam::resolve(paths);
    CHECK(fs::path(games.zeroHour) == zh);
    CHECK(fs::path(games.generals) == base);
    const auto other = files.add(programFiles / "Origin Games" / "Zero Hour", "INIZH.big");
    const auto original = files.add(other.parent_path() / "Command & Conquer Generals", "Textures.big");
    games = WinSteam::resolve(paths);
    CHECK(fs::path(games.zeroHour) == other);
    CHECK(fs::path(games.generals) == original);
}

TEST(steam_and_retail_are_selected_as_pairs)
{
    GameFiles files;
    const auto client = files.root / "Steam";
    const auto common = client / "steamapps/common";
    const auto steamZH = files.add(common / "Command & Conquer Generals - Zero Hour", "INIZH.big");
    const auto retail = files.root / "Retail";
    const auto base = files.add(retail / "Command and Conquer Generals", "Textures.big");
    WinSteam::SearchPaths paths;
    paths.steamClients.push_back(client.native());
    paths.registrations.push_back({{}, base.native()});
    CHECK(!WinSteam::resolve(paths).complete());
    const auto zh = files.add(retail / "Command and Conquer Generals Zero Hour", "INIZH.big");
    paths.registrations.push_back({zh.native(), base.native()});
    auto games = WinSteam::resolve(paths);
    CHECK(fs::path(games.zeroHour) == zh);
    CHECK(fs::path(games.generals) == base);
    const auto steamBase = files.add(common / "Command and Conquer Generals", "Textures.big");
    games = WinSteam::resolve(paths);
    CHECK(fs::path(games.zeroHour) == steamZH);
    CHECK(fs::path(games.generals) == steamBase);

    paths.saved = {zh.native(), base.native()};
    games = WinSteam::resolve(paths);
    CHECK(fs::path(games.zeroHour) == zh);
    CHECK(fs::path(games.generals) == base);
    fs::remove(base / "Textures.big");
    games = WinSteam::resolve(paths);
    CHECK(fs::path(games.zeroHour) == steamZH);
    CHECK(fs::path(games.generals) == steamBase);

    const auto portable = files.add(files.root / "Portable", "INIZH.big");
    paths.package = portable.native();
    CHECK(!WinSteam::resolve(paths).complete());
    const auto localBase = files.add(portable / "ZH_Generals", "Textures.big");
    games = WinSteam::resolve(paths);
    CHECK(fs::path(games.zeroHour) == portable);
    CHECK(fs::path(games.generals) == localBase);
    files.add(portable, "Textures.big");
    CHECK(fs::path(WinSteam::resolve(paths).generals) == portable);
}

TEST(custom_folders_and_stale_registrations)
{
    GameFiles files;
    const auto zh = files.add(files.root / "Drive A/Expansion", "inizh.big");
    const auto base = files.add(files.root / "Drive B/Base game", "textures.big");
    const auto gone = files.root / "Uninstalled";
    WinSteam::SearchPaths paths;
    paths.registrations = {{zh.native(), gone.native()}, {gone.native(), base.native()}};
    CHECK(!WinSteam::resolve(paths).complete());
    CHECK(!WinSteam::findFolders({zh.native(), {}}).complete());
    CHECK(!WinSteam::findFolders({gone.native(), base.native()}).complete());
    CHECK(!WinSteam::findFolders({{}, base.native()}).complete());
    paths.registrations.push_back({zh.native(), base.native()});
    const auto games = WinSteam::resolve(paths);
    CHECK(fs::path(games.zeroHour) == zh);
    CHECK(fs::path(games.generals) == base);
    const auto decade = files.root / "The First Decade";
    const auto oldZH = files.add(decade / "Command & Conquer(tm) Generals Zero Hour", "INIZH.big");
    const auto oldBase = files.add(decade / "Command & Conquer(tm) Generals", "Textures.big");
    const auto pair = WinSteam::findFolders({decade.native(), {}});
    CHECK(fs::path(pair.zeroHour) == oldZH);
    CHECK(fs::path(pair.generals) == oldBase);
}

TEST(installation_choices_are_distinct_complete_and_in_precedence_order)
{
    GameFiles files;
    WinSteam::SearchPaths paths;
    std::vector<WinSteam::Installs> choices;
    const auto pf = files.root / "Program Files (x86)";
    const auto ea = pf / "EA Games" / "Command and Conquer Generals Zero Hour";
    const auto zh = files.add(ea / "Command and Conquer Generals Zero Hour", "INIZH.big");
    const auto steam = files.root / "Steam";
    const auto common = steam / "steamapps" / "common";
    paths.programFiles = {pf.native()};
    paths.registrations = {{ea.native(), ea.native()}, {zh.native(), {}}, {(files.root / "Deleted").native(), {}}};
    paths.steamClients = {steam.native(), steam.native()};
    CHECK(!WinSteam::resolve(paths, &choices).complete());
    CHECK(choices.empty());

    // The same EA installation is discoverable via the outer folder, direct
    // registry entry, saved folders, and Program Files. Count it only once.
    const auto base = files.add(ea / "Command and Conquer Generals", "Textures.big");
    files.add(zh / "ZH_Generals", "Textures.big");
    paths.saved = {zh.native(), base.native()};
    CHECK(fs::path(WinSteam::resolve(paths, &choices).generals) == base);
    CHECK(choices.size() == 1);
    const auto steamZH = files.add(common / "Command & Conquer Generals - Zero Hour", "INIZH.big");
    const auto steamBase = files.add(common / "Command and Conquer Generals", "Textures.big");
    files.add(steamZH / "ZH_Generals", "Textures.big");
    paths.registrations.push_back({steamZH.native(), {}}); // Installed Apps
    const auto standalone = files.add(files.root / "Standalone", "INIZH.big");
    files.add(standalone, "Textures.big");
    paths.registrations.push_back({standalone.native(), {}});
    const auto preferred = WinSteam::resolve(paths, &choices);
    CHECK(preferred.zeroHour == WinSteam::resolve(paths).zeroHour);
    CHECK(choices.size() == 3);
    if (choices.size() != 3) return;
    CHECK(fs::path(choices[0].zeroHour) == zh);
    CHECK(fs::path(choices[1].zeroHour) == steamZH);
    CHECK(fs::path(choices[1].generals) == steamBase);
    CHECK(fs::path(choices[2].zeroHour) == standalone);

    paths.saved = {};
    CHECK(fs::path(WinSteam::resolve(paths, &choices).zeroHour) == steamZH);
    CHECK(choices.size() == 3);
    paths.package = standalone.native();
    CHECK(fs::path(WinSteam::resolve(paths, &choices).zeroHour) == standalone);
    CHECK(choices.size() == 1);
    fs::remove(standalone / "Textures.big");
    CHECK(!WinSteam::resolve(paths, &choices).complete());
    CHECK(choices.empty());
}

TEST(installation_choices_include_multiple_steam_libraries)
{
    GameFiles files;
    const auto steam = files.root / "Steam";
    const auto other = files.root / "Second library";
    const auto first = steam / "steamapps/common";
    const auto second = other / "steamapps/common";
    const auto firstZH = files.add(first / "Command & Conquer Generals - Zero Hour", "INIZH.big");
    const auto secondZH = files.add(second / "Command & Conquer Generals - Zero Hour", "INIZH.big");
    const auto shared = files.add(second / "Command and Conquer Generals", "Textures.big");
    const auto library = other.u8string();
    std::ofstream(steam / "steamapps/libraryfolders.vdf") << "\"path\" "
        << std::quoted(std::string(library.begin(), library.end())) << "\n";
    WinSteam::SearchPaths paths;
    paths.steamClients = {steam.native()};
    std::vector<WinSteam::Installs> choices;
    WinSteam::resolve(paths, &choices);
    CHECK(choices.size() == 2);
    if (choices.size() != 2) return;
    CHECK(fs::path(choices[0].zeroHour) == firstZH);
    CHECK(fs::path(choices[0].generals) == shared);
    CHECK(fs::path(choices[1].zeroHour) == secondZH);
    CHECK(fs::path(choices[1].generals) == shared);
    const auto separate = files.add(first / "Command and Conquer Generals", "Textures.big");
    WinSteam::resolve(paths, &choices);
    CHECK(choices.size() == 2);
    if (choices.size() != 2) return;
    CHECK(fs::path(choices[0].generals) == separate);
    CHECK(fs::path(choices[1].generals) == shared);
}

TEST(remembered_pair_and_external_asset_paths)
{
    GameFiles files;
    const auto zh = files.add(files.root / "A/Zero Hour", "INIZH.big");
    const auto base = files.add(files.root / L"B/G\u00e9n\u00e9rals", "Textures.big");
    const WinSteam::Installs pair{zh.native(), base.native()};
    const auto *previous = _wgetenv(L"ZH_USER_DATA_DIR");
    const std::wstring saved = previous ? previous : L"";
    if (_wputenv_s(L"ZH_USER_DATA_DIR", files.root.c_str())) { CHECK(false); return; }
    CHECK(WinSteam::remember(pair));
    const auto input = WinSteam::systemPaths();
    _wputenv_s(L"ZH_USER_DATA_DIR", saved.c_str());
    CHECK(input.saved.zeroHour == pair.zeroHour);
    CHECK(input.saved.generals == pair.generals);

    // Use representable names even on machines without Windows short paths.
    const auto ascii = files.add(files.root / "B/Base", "Textures.big");
    const auto cwd = fs::current_path();
    fs::current_path(files.root);
    CHECK(WinSteam::selectInstalls({zh.native(), ascii.native()}));
    CHECK(fs::equivalent(WinSteam::readPath("INIZH.big"), zh / "INIZH.big"));
    CHECK(fs::equivalent(WinSteam::generalsRoot(), ascii));
    CHECK(WinSteam::readPath("Options.ini") == "Options.ini");
    files.add(files.root / "Data", "Patch.str");
    CHECK(WinSteam::readPath("Data\\Patch.str") == "Data\\Patch.str");
    files.add(files.root, "INIZH.big");
    CHECK(!WinSteam::selectInstalls({zh.native(), ascii.native()}));
    CHECK(WinSteam::selectInstalls({files.root.native(), ascii.native()}));
    CHECK(WinSteam::zeroHourRoot().empty());
    fs::current_path(cwd);
}
