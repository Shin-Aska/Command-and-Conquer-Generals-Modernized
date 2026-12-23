// SPDX-License-Identifier: GPL-3.0-or-later
#include "Common/SteamMaps.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <string_view>
#include <utility>
#ifdef _WIN32
#include "winsteam.h"
#endif

namespace
{
namespace fs = std::filesystem;
using Files = std::map<std::string, fs::path>;

fs::path nativePath(std::string path)
{
#ifdef _WIN32
	return WinSteam::nativePath(path);
#else
	std::replace(path.begin(), path.end(), '\\', '/');
	return path;
#endif
}

std::string engineFile(const fs::path &path)
{
#ifdef _WIN32
	return WinSteam::engineFile(path.native());
#else
	return path.native();
#endif
}

char pathChar(char c)
{
	if (c == '/') return '\\';
	return c >= 'A' && c <= 'Z' ? char(c + 'a' - 'A') : c;
}

std::string key(std::string name)
{
	for (char &c : name) c = pathChar(c);
	return name;
}

std::string trim(const std::string &s)
{
	const auto first = s.find_first_not_of(" \t\r\n");
	return first == s.npos ? "" : s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

bool itemId(const std::string &name)
{
	return !name.empty() && name.size() <= 20 && name.find_first_not_of("0123456789") == name.npos;
}

// Steam can leave an old directory behind after removing an item. Only the
// installed section counts, not subscriptions still queued for download.
bool installedItems(const fs::path &manifest, std::set<std::string> &ids)
{
	std::ifstream file(manifest);
	if (!file) return false;
	bool installed = false;
	int depth = 0;
	std::string line;
	while (std::getline(file, line))
	{
		line = trim(line);
		if (!installed)
		{
			installed = line == "\"WorkshopItemsInstalled\"";
			continue;
		}
		if (line == "{") ++depth;
		else if (line == "}" && --depth <= 0) break;
		else if (depth == 1 && line.size() >= 3 && line.front() == '"' && line.back() == '"')
		{
			const auto id = line.substr(1, line.size() - 2);
			if (itemId(id)) ids.insert(id);
		}
	}
	return true;
}

struct SteamInfo
{
	std::string title, description;
};

SteamInfo steamInfo(const Files &files)
{
	const auto ini = files.find("steam.ini");
	if (ini == files.end()) return {};
	std::ifstream input(ini->second);
	SteamInfo info;
	bool description = false;
	char line[2049];
	for (int lines = 0; lines < 128 && input.getline(line, sizeof(line)); ++lines)
	{
		std::string field = trim(line);
		if (!lines && field.compare(0, 3, "\xEF\xBB\xBF") == 0) field.erase(0, 3);
		if (field.empty()) continue;
		if (field.front() == '[' && field.back() == ']')
		{
			description = key(field) == "[description]";
			if (!description && key(field) != "[steam]") break;
			continue;
		}
		const auto equals = field.find('=');
		if (!description)
		{
			if (equals != field.npos && key(trim(field.substr(0, equals))) == "title")
				info.title = trim(field.substr(equals + 1));
			continue;
		}
		// World Builder splits paragraphs into numbered fields. A field
		// can continue over more than one physical line.
		if (equals != field.npos)
		{
			if (!itemId(trim(field.substr(0, equals)))) continue;
			field = trim(field.substr(equals + 1));
		}
		if (field.empty()) continue;
		if (!info.description.empty()) info.description += ' ';
		info.description.append(field, 0, 2048 - info.description.size());
		if (info.description.size() == 2048) break;
	}
	return info;
}

// Most items have one map directly inside the item ID. Packs can also have
// <name>/<name>.map or Maps/<name>/<name>.map. Never follow links in an item.
void collectFiles(const fs::path &folder, int remaining, std::map<fs::path, Files> &folders)
{
	std::error_code ec;
	for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
	{
		std::error_code error;
		const auto status = it->symlink_status(error);
		const auto leaf = it->path().filename().u8string();
		if (error || leaf.find('\\') != leaf.npos) continue;
		if (fs::is_directory(status) && remaining > 0)
			collectFiles(it->path(), remaining - 1, folders);
		else if (fs::is_regular_file(status))
			folders[folder].emplace(key(leaf), it->path());
	}
}

// A pack needs a stable per-map suffix independent of enumeration order,
// the library's location and the machine's directory separators.
std::string packSuffix(const fs::path &item, const fs::path &map)
{
	std::uint32_t hash = 2166136261u;
	for (unsigned char c : key(map.lexically_relative(item).generic_u8string()))
		hash = (hash ^ c) * 16777619u;
	return "_" + std::to_string(hash);
}

struct Catalog
{
	struct WorkshopItem
	{
		size_t index;
		std::string id;
	};
	const std::string &userMaps;
	std::set<std::string> occupied;
	std::vector<SteamMaps::Entry> maps;
	std::map<std::string, std::vector<WorkshopItem>> itemsByTitle;
	std::map<std::string, std::string> files;
	std::map<std::string, std::string> descriptions;
	std::set<fs::path> profiles;

	explicit Catalog(const std::string &userMaps) : userMaps(userMaps)
	{
		// Treat each local folder as a unit. Never borrow rules or previews
		// from Steam for a map the player already has, even on a case-sensitive disk.
		std::error_code ec;
		const auto local = nativePath(userMaps);
		profiles.insert(fs::canonical(local, ec));
		for (fs::directory_iterator it(local, ec), end; !ec && it != end; it.increment(ec))
			occupied.insert(key(it->path().filename().u8string()));
	}

	bool add(const fs::path &map, const Files &siblings, const std::string &alias, const std::string &title)
	{
		const auto source = engineFile(map);
		if (alias.empty() || source.empty() || !occupied.insert(key(alias)).second) return false;
		const std::string dir = userMaps + "\\" + alias;
		const std::string base = dir + "\\" + alias;
		files.emplace(key(base + ".map"), source);
		auto companion = [&](const std::string &leaf, const std::string &target) {
			const auto found = siblings.find(key(leaf));
			if (found == siblings.end()) return;
			const auto physical = engineFile(found->second);
			if (!physical.empty()) files.emplace(key(target), physical);
		};
		const auto stem = map.stem().u8string();
		for (const char *ext : {".tga", ".wak"})
			companion(stem + ext, base + ext);
		for (const char *leaf : {"map.ini", "solo.ini", "map.str", "assetusage.txt", "readme.txt"})
			companion(leaf, dir + "\\" + leaf);
		maps.push_back({base + ".map", title});
		return true;
	}

	void addProfile(const fs::path &path, bool shared = false)
	{
		std::error_code ec;
		const auto profile = fs::canonical(path, ec);
		if (ec || !profiles.insert(profile).second) return;
		std::map<fs::path, Files> folders;
		collectFiles(profile, 1, folders);
		for (const auto &folder : folders)
		{
			if (folder.first == profile) continue;
			const auto name = folder.first.filename().u8string();
			const auto map = folder.second.find(key(name + ".map"));
			if (map == folder.second.end()) continue;
			// Retain the original portable name for replays and peers who
			// already have the very same user map in their own Maps folder.
			// A shared map can have a localized name different from the folder.
			// With no map.str, keep the original capitalization of its folder.
			const bool localize = shared && folder.second.count("map.str");
			add(map->second, folder.second, engineFile(folder.first.filename()), localize ? "" : name);
		}
	}

	void addItem(const fs::path &item, const std::string &id)
	{
		std::map<fs::path, Files> folders;
		collectFiles(item, 2, folders);
		std::vector<fs::path> levels;
		for (const auto &folder : folders)
			for (const auto &file : folder.second)
				if (key(file.second.extension().u8string()) == ".map")
					levels.push_back(file.second);

		for (const auto &map : levels)
		{
			const auto &siblings = folders.at(map.parent_path());
			const std::string mapId = id + (levels.size() == 1 ? "" : packSuffix(item, map));
			SteamInfo info = steamInfo(siblings);
			if (levels.size() == 1 && map.parent_path() != item && (info.title.empty() || info.description.empty()))
			{
				SteamInfo parent = steamInfo(folders[item]);
				if (info.title.empty()) info.title = std::move(parent.title);
				if (info.description.empty()) info.description = std::move(parent.description);
			}
			if (info.title.empty()) info.title = map.stem().u8string();
			if (add(map, siblings, "workshop_" + mapId, info.title))
			{
				itemsByTitle[key(info.title)].push_back({maps.size() - 1, mapId});
				if (!info.description.empty())
					descriptions.emplace(key(maps.back().path), std::move(info.description));
			}
		}
	}

	void labelItems()
	{
		for (const auto &group : itemsByTitle)
			for (const auto &item : group.second)
				maps[item.index].title += group.second.size() == 1 ? " [Steam]" : " [Steam #" + item.id + "]";
	}
};

struct SteamGame
{
	const char *app;
	const char *profile;
};
constexpr SteamGame games[] = {
	{"2732960", "Command and Conquer Generals Zero Hour Data"},
	{"2229870", "Command and Conquer Generals Data"}
};
} // namespace

std::vector<SteamMaps::Entry> SteamMaps::refresh(const std::string &userMaps,
	const std::vector<std::string> &gameRoots, const std::string &sharedMaps)
{
	Catalog catalog(userMaps);
	if (!sharedMaps.empty())
		catalog.addProfile(nativePath(sharedMaps), true);
	std::set<fs::path> libraries;
	auto addGame = [&](const fs::path &game) {
		const auto common = game.parent_path();
		if (key(common.filename().u8string()) != "common" ||
			key(common.parent_path().filename().u8string()) != "steamapps") return false;
		libraries.insert(common.parent_path());
		for (const auto &g : games)
			catalog.addProfile(game / g.profile / "Maps");
		return true;
	};
	for (const auto &root : gameRoots)
	{
		if (root.empty()) continue;
		std::error_code ec;
		// ZH_Generals may link to a base game in a different library.
		auto game = fs::canonical(nativePath(root), ec);
		if (ec) continue;
		if (!game.has_filename()) game = game.parent_path();
		if (addGame(game)) continue;
		// A staged Linux install can link the individual retail archives
		// instead of the directory. Follow only the game's map archives.
		for (const char *name : {"MapsZH.big", "Maps.big"})
		{
			const auto archive = fs::canonical(game / name, ec);
			if (!ec && archive.parent_path() != game) addGame(archive.parent_path());
		}
	}

	for (const auto &apps : libraries)
	{
		const auto workshop = apps / "workshop";
		for (const auto &g : games)
		{
			const std::string app = g.app;
#ifndef _WIN32
			// Proton's Documents folder may also be linked from the install.
			catalog.addProfile(apps / "compatdata" / app / "pfx/drive_c/users/steamuser/Documents" / g.profile / "Maps");
#endif
			const auto content = workshop / "content" / app;
			std::error_code ec;
			fs::directory_iterator it(content, ec), end;
			if (ec || it == end) continue;
			std::set<std::string> installed;
			const bool haveManifest = installedItems(workshop / ("appworkshop_" + app + ".acf"), installed);
			for (; !ec && it != end; it.increment(ec))
			{
				const auto id = it->path().filename().u8string();
				if (!itemId(id) || (haveManifest && !installed.count(id))) continue;
				std::error_code error;
				if (fs::is_directory(it->symlink_status(error)))
					catalog.addItem(it->path(), id);
			}
		}
	}
	catalog.labelItems();
	// Publish the new index in one step. No I/O under the reader lock.
	std::lock_guard<std::mutex> lock(m_lock);
	m_files.swap(catalog.files);
	m_descriptions.swap(catalog.descriptions);
	return std::move(catalog.maps);
}

std::string SteamMaps::description(const char *map) const
{
	if (!map) return {};
	const auto lookup = key(map);
	std::lock_guard<std::mutex> lock(m_lock);
	const auto found = m_descriptions.find(lookup);
	return found == m_descriptions.end() ? std::string() : found->second;
}

std::string SteamMaps::readPath(const char *name) const
{
	// Leave ordinary asset reads allocation- and lock-free.
	if (!name) return {};
	const std::string_view path(name);
	const auto leaf = path.find_last_of("/\\");
	if (leaf == path.npos || !leaf) return {};
	const auto parent = path.find_last_of("/\\", leaf - 1);
	if (parent == path.npos || parent < 4) return {};
	for (size_t i = 0; i < 4; ++i)
		if (pathChar(path[parent - 4 + i]) != "maps"[i]) return {};
	const auto lookup = key(name);
	std::lock_guard<std::mutex> lock(m_lock);
	const auto found = m_files.find(lookup);
	return found == m_files.end() ? std::string() : found->second;
}
