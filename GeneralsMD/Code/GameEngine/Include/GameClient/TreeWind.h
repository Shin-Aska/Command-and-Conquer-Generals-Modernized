// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstring>
#include <vector>

// Render-only, rebuilt from the resolved templates at each map load. No
// instance counts, camera visibility or player sway setting enter the vote.
class TreeWind
{
public:
	// IMMOBILE SHRUBBERY also covers ground plants and some placement
	// previews. Small trees may share a bush's collision dimensions.
	static bool isTree(const char *lowerName, float height, bool woody)
	{
		auto has = [lowerName](const char *word) { return std::strstr(lowerName, word) != nullptr; };
		if (has("stump") || has("trunk") ||
			has("bush") || has("shrub") || has("grass") || has("vine") || has("treelog"))
			return false;
		if ((has("tree") && !has("street")) || has("palm")) return true;
		return woody && height >= 9.f && !has("reed") && !has("flower") && !has("corn");
	}

	// A bare tree can use alpha-tested branches. Give it the same still
	// pose without letting naturally motionless wood bias the count.
	static bool isBare(const char *lowerName)
	{
		return std::strstr(lowerName, "dead") || std::strstr(lowerName, "burn");
	}

	// Test the exact 95% threshold once, then keep only a template-ID mask.
	using IDs = std::vector<unsigned short>;
	void resolve(unsigned total, const IDs &stationary, const IDs &bare = {})
	{
		m_still.clear();
		if (!total || stationary.size() * 100 < total * 95) return;
		auto mark = [this](unsigned id) {
			if (id >= m_still.size()) m_still.resize(id + 1);
			m_still[id] = 1;
		};
		for (unsigned id : stationary) mark(id);
		for (unsigned id : bare) mark(id);
	}

	bool lightBreeze() const { return !m_still.empty(); }
	bool stillTree(unsigned id) const { return id < m_still.size() && m_still[id]; }

private:
	std::vector<unsigned char> m_still;
};
