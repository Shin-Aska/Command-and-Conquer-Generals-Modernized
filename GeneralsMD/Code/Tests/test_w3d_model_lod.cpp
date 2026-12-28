#include "test_harness.h"
#include "W3DDevice/GameClient/W3DModelLOD.h"

namespace {
float unbounded(int) { return FLT_MAX; }
}

TEST(w3d_model_lod_uses_pixels_only_for_dense_models_without_authored_limits)
{
	W3DModelLOD::Profile profile;
	const float hd = 1920.0f * 1080.0f;
	const float uhd = 3840.0f * 2160.0f;
	// Legacy assets keep the default "unlimited" level even when zoomed in.
	CHECK_EQ(profile.select(3, 2, 0.8f, hd, unbounded), 0);
	profile.triangles = { 2000, 12000, 60000 };
	CHECK_EQ(profile.select(3, 2, 0.001f, hd, unbounded), 0);
	CHECK_EQ(profile.select(3, 0, 0.01f, hd, unbounded), 1);
	CHECK_EQ(profile.select(3, 0, 0.01f, uhd, unbounded), 2);
	CHECK_EQ(profile.select(3, 0, 0.25f, hd, unbounded), 2);
	CHECK_EQ(profile.select(3, 0, 0.25f, hd, [](int i) { return i ? FLT_MAX : 0.02f; }), 1);
	CHECK_EQ(profile.select(3, 0, 0.001f, hd, [](int) { return 0.0f; }), 2);
	CHECK_EQ(profile.select(3, 2, 0.8f, 0, unbounded), 0);
	profile.triangles = { 12000, 2000, 60000 };
	CHECK_EQ(profile.select(3, 2, 0.8f, hd, unbounded), 0);
}

TEST(w3d_model_lod_holds_current_level_near_cutovers_and_respects_floor)
{
	W3DModelLOD::Profile profile;
	profile.triangles = { 5000, 30000, 250000 };
	const float pixels = 2000000.0f;
	CHECK_EQ(profile.select(3, 0, 0.011f, pixels, unbounded), 0);
	CHECK_EQ(profile.select(3, 1, 0.009f, pixels, unbounded), 1);
	CHECK_EQ(profile.select(3, 0, 0.013f, pixels, unbounded), 1);
	CHECK_EQ(profile.select(3, 1, 0.007f, pixels, unbounded), 0);
	profile.lowest = 1;
	CHECK_EQ(profile.select(3, 0, 0.001f, pixels, unbounded), 1);
	CHECK_EQ(profile.select(3, 2, 0.001f, pixels, [](int) { return 0.1f; }), 1);
	// Preserve the original per-level search followed by the floor, even for a
	// mod's non-monotonic limits on a level that fails the body test.
	CHECK_EQ(profile.select(3, 1, 0.1f, pixels, [](int i) { return i ? 0.0f : 0.2f; }), 1);
	CHECK_EQ(profile.select(3, 0, 0.1f, pixels, unbounded), 2);
}

TEST(w3d_model_lod_distinguishes_simplified_shells_from_missing_bodies)
{
	W3DModelLOD::Level full;
	full.triangles = 21845;
	full.vertices = 16384;
	CHECK(!full.dense());
	++full.vertices;
	CHECK(full.dense());
	full.vertices = 15000;
	++full.triangles;
	CHECK(full.dense());
	full.bodyBone = 5;
	full.surface = 1000;
	for (int axis = 0; axis < 3; ++axis)
		full.extent[axis] = 10;
	W3DModelLOD::Level shell = full;
	shell.triangles = 1000;
	shell.surface = 300;
	shell.extent[2] = 9;
	CHECK(shell.keepsBody(full));
	shell.bodyBone = 6;
	CHECK(!shell.keepsBody(full));
	shell.bodyBone = full.bodyBone;
	shell.center[2] = 8;
	shell.extent[2] = 2;
	CHECK(!shell.keepsBody(full));
}
