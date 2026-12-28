#pragma once

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <vector>

class HLodClass;

namespace W3DModelLOD {

// Shared by the scene and the stencil caster. No camera or animation state is changed.
int lowestWhole(HLodClass *model);

struct Level {
	std::uint64_t triangles = 0, vertices = 0;
	float surface = 0;
	int bodyBone = -1;
	float center[3] = {}, extent[3] = {};

	// Apply the extra checks only above the old single-pass index or shadow vertex budget.
	bool dense() const { return triangles > 65535 / 3 || vertices > 16384; }

	float volume() const { return extent[0] * extent[1] * extent[2]; }

	// Stripping modeled grilles, interiors and treads can remove most of the triangle
	// surface. Accept the cheaper shell if the largest solid mesh still spans the body
	// in the same bone's space. A detached roof fails the vertical coverage check.
	bool keepsBody(const Level &full) const
	{
		if (bodyBone < 0 || bodyBone != full.bodyBone || !(surface > 0 && full.volume() > 0))
			return false;
		for (int axis = 0; axis < 3; ++axis) {
			if (!(extent[axis] - std::abs(center[axis] - full.center[axis]) >= 0.8f * full.extent[axis]))
				return false;
		}
		return true;
	}
};

struct Profile {
	int levelCount = 0;
	int lowest = 0;
	std::vector<std::uint64_t> triangles;

	// MaxScreenSize defaults to FLT_MAX in the exporter. Only infer cutovers for
	// unconfigured, progressively simplified levels. Preserve even a partial set of
	// authored limits, including intentional zeroes. Normalized area already accounts
	// for the viewport. Four projected pixels per triangle is the starting heuristic.
	template<class MaxScreenSize>
	int select(int count, int drawn, float area, float displayPixels, MaxScreenSize limit) const
	{
		bool automatic = displayPixels > 0 && int(triangles.size()) == count;
		for (int i = 0; automatic && i < count - 1; ++i)
			automatic = limit(i) == FLT_MAX && (i < lowest || (triangles[i] > 0 && triangles[i] < triangles[i + 1]));

		const auto holding = [&](float required) {
			int i = automatic ? lowest : 0;
			while (i < count - 1) {
				const float size = automatic ? 4.0f * float(triangles[i]) / displayPixels : limit(i);
				if (!(size < required))
					break;
				++i;
			}
			return (std::max)(lowest, i);
		};
		const float margin = 0.2f;
		const int stretched = holding(area / (1.0f + margin));
		const int withRoom = holding(area / (1.0f - margin));
		return (std::min)((std::max)(drawn, stretched), withRoom);
	}
};

} // namespace W3DModelLOD
