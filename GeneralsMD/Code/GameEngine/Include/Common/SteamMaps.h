// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <map>
#include <mutex>
#include <string>
#include <vector>

// The original profiles and Workshop downloads supply portable user map names
// so the same map can be selected, saved and transferred on different PCs.
class SteamMaps
{
public:
	struct Entry
	{
		std::string path;
		std::string title; // Empty to resolve the shared map's own localized title.
	};

	// Local folders take precedence over shared Vanilla maps, then Steam content.
	std::vector<Entry> refresh(const std::string &userMaps, const std::vector<std::string> &gameRoots,
		const std::string &sharedMaps = {});
	// Empty for any name outside the current set of map files and their companions.
	std::string readPath(const char *name) const;
	// Plain text for the mission browser. steam.ini itself is not a game file.
	std::string description(const char *map) const;

private:
	mutable std::mutex m_lock;
	std::map<std::string, std::string> m_files;
	std::map<std::string, std::string> m_descriptions;
};
