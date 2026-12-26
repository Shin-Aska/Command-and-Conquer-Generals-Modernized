#pragma once

#include <cmath>

// Known combustion plumes only. Smoke textures are also used by dust, toxins,
// exhaust and water spray; neither their texture nor a broad "Smoke" name is enough.
namespace FireSmokePolicy {

static const char SteamTemplate[] = "ReforgedFireExtinguishSteam";
static const char WallTemplate[] = "FireWallSegmentSystem";
static const char BlueJetTemplate[] = "FlameThrowerTrail02Upgraded";
static const char BlueWallTemplate[] = "FireWallSegmentUpgradedSystem";

inline bool sameName(const char *a, const char *b)
{
	if (!a || !b) return false;
	while (*a && *b)
	{
		const char ca = *a++, cb = *b++;
		if ((ca >= 'A' && ca <= 'Z' ? ca + ('a' - 'A') : ca)
				!= (cb >= 'A' && cb <= 'Z' ? cb + ('a' - 'A') : cb))
			return false;
	}
	return *a == *b;
}

inline bool wallFlame(const char *name)
{
	return sameName(name, WallTemplate) || sameName(name, BlueWallTemplate);
}

inline bool dryBeamArt(const char *name)
{
	return sameName(name, "ParticleUplinkCannon_Magma") || sameName(name, "ParticleUplinkCannon_Fire");
}

inline bool flameJet(const char *name)
{
	return sameName(name, "FlameThrowerTrail02") || sameName(name, BlueJetTemplate);
}

// The weapon selects its palette even when the fire is entirely billboarded.
// Only the blue flame systems change ramp. Smoke and white flashes keep their art.
inline bool blueFlame(const char *name)
{
	return sameName(name, BlueWallTemplate) || sameName(name, "FlameThrowerSprayUpgraded")
		|| sameName(name, "FlamethrowerTargetUpgraded") || sameName(name, BlueJetTemplate);
}

inline bool knownSource(const char *name)
{
	static const char *const names[] = {
		"SmokeFactionSmall", "SmokeFactionMedium", "SmokeFactionLarge",
		"SmokeBuildingSmall", "SmokeTreeSmall",
		"SmokeBurningBarricade01", "SmokeBurningBarricade02",
		"SmolderingSmoke", "SmolderingSmokeLarge", "SmolderingSmokeHuge", "SmolderingSmokeTower",
		"AutoSmokeSmall01", "AutoSmokeLarge01", "FirestormSmallSmoke",
		"ReforgedTankSmoke", "ReforgedStructureSmoke"
	};
	for (const char *source : names)
		if (sameName(name, source)) return true;
	return false;
}

inline bool submerged(bool hasWater, float emitterZ, float waterZ)
{
	return hasWater && std::isfinite(emitterZ) && std::isfinite(waterZ)
		&& waterZ > emitterZ + 0.1f;
}

} // namespace FireSmokePolicy
