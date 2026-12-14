#pragma once

#include "FoliagePlacement.h"

// Shared by the map renderer and the isolated vegetation preview.
namespace FoliagePlacement {
namespace GrassDetail {

// Both batches sample the same jittered 7 x 7 grid. The first sites carry
// simple pairs of blades and remain in place as the rest of the meadow thins.
constexpr int SIDE = 7;
constexpr int SITES = SIDE*SIDE;
constexpr int ROUNDS = 16;
constexpr int DETAIL_ROUNDS = SITES - ROUNDS;
constexpr int PATCH_CELLS = 20;
constexpr int FIELD_SLOTS = 144;
constexpr int DETAIL_SLOTS = 80;
constexpr int FIELD_TARGET = 94000; // two triangles per site
constexpr int DETAIL_TARGET = 54000; // four blades plus occasional flowers

inline float fade(float t)
{
	return t < 0 ? 0 : t > 1 ? 1 : t*t*(3-2*t);
}

struct Level
{
	float blades;       // fraction of the additional, more complex sites
	float rounds;       // paired blade sites per cell
	float rootSpread;   // extra width on the persistent blades, in half-widths

	// span is the vertical size of the view in world units at the ground
	// focus. Every visible patch uses the same density, even on a rotated
	// camera. Keep blade height, lean and wind independent of this choice.
	explicit Level(float span)
	{
		const float scale = span > 205.f ? 205.f/span : 1.f;
		blades = scale*scale * (1.f-fade((span-305.f)/185.f));
		rounds = ROUNDS - 4.f*fade((span-230.f)/270.f) - 8.f*fade((span-500.f)/440.f);
		rootSpread = .85f*fade((span-170.f)/460.f) + .55f*fade((span-520.f)/380.f);
	}

	// Limit submitted geometry on wide aspects and dense maps. Ease out the
	// additional layer across the whole view before its cache can run out.
	void limitField(int cells)
	{
		if (cells > 0 && rounds*cells > FIELD_TARGET)
			rounds = cells >= FIELD_TARGET ? 1.f : (float)FIELD_TARGET / cells;
	}

	void limitDetail(int cells, int chunks)
	{
		if (cells > 0 && blades*DETAIL_ROUNDS*cells > DETAIL_TARGET)
			blades = (float)DETAIL_TARGET / (cells*DETAIL_ROUNDS);
		blades *= 1.f-fade((chunks-.75f*DETAIL_SLOTS)/(.25f*DETAIL_SLOTS));
	}
};

// The stride is coprime with SITES, so successive prefixes occupy different
// jittered squares. Changing zoom never moves a surviving blade.
struct Site
{
	int x, y;
	float u, v;
	Site(int cx, int cy, int pass)
	{
		const int k = (pass * 17 + hash(cx,cy,SALT_RANK) % SITES) % SITES;
		x = SIDE*cx + k%SIDE;
		y = SIDE*cy + k/SIDE;
		u = (k%SIDE + unit(hash(x,y,31))) / SIDE;
		v = (k/SIDE + unit(hash(x,y,32))) / SIDE;
	}
};

} // namespace GrassDetail
} // namespace FoliagePlacement
