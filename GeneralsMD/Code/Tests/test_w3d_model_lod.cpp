#include "test_harness.h"
#include "Platform/SkinPoseCache.h"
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

#include "automeshlod.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

namespace {
AutoMeshLOD::Source grid()
{
	AutoMeshLOD::Source s;
	for (unsigned y=0; y<24; ++y) for (unsigned x=0; x<24; ++x) {
		AutoMeshLOD::Vertex p{};
		p.position={float(x),float(y),0};
		p.normal.z=1;
		p.uv[0]=x/23.f; p.uv[1]=y/23.f;
		p.bone=x<12?1:2;
		s.vertices.push_back(p);
		if (x && y) {
			const unsigned i=y*24+x;
			s.triangles.push_back({i-25,i-24,i});
			s.triangles.push_back({i-25,i,i-1});
		}
	}
	return s;
}
}

TEST(generated_lods_preserve_joints_boundaries_and_exact_morph_endpoints)
{
	using namespace AutoMeshLOD;
	auto s=grid();
	auto chain=simplify(s);
	CHECK(!chain.empty());
	if (chain.empty()) return;
	CHECK(validate(s,chain));
	for (auto &lod : chain) {
		CHECK(lod.vertices.size()<s.vertices.size());
		CHECK(lod.triangles.size()<s.triangles.size());
		for (unsigned y=0; y<24; ++y)
			for (unsigned x : {0u,11u,12u,23u})
				CHECK(std::binary_search(lod.vertices.begin(),lod.vertices.end(),y*24+x));
	}
	auto broken=chain;
	broken[0].target[0]=12;
	CHECK(!validate(s,broken));
	broken=chain;
	broken[0].triangles[0][0]=99999;
	CHECK(!validate(s,broken));
	s.vertices[10].position.x=INFINITY;
	CHECK(simplify(s).empty());
	s=grid();
	s.triangles.back()[2]=unsigned(s.vertices.size());
	CHECK(simplify(s).empty());
}

TEST(generated_lods_keep_both_sides_of_a_uv_seam_together)
{
	using namespace AutoMeshLOD;
	auto s=grid();
	for (auto &v : s.vertices) v.bone=0;
	// Split a column into two coincident edges with different UV charts.
	const unsigned start=s.vertices.size();
	for (unsigned y=0; y<24; ++y) {
		auto v=s.vertices[24*y+12];
		v.uv[0]+=2.f;
		s.vertices.push_back(v);
	}
	for (auto &tri : s.triangles) {
		if (std::any_of(tri.begin(),tri.end(),[](unsigned i){return i%24>12;}))
			for (auto &i : tri) if (i%24==12) i=start+i/24;
	}
	// A single vertex with a unique color must not bleed into the rest.
	const unsigned mark=5*24+5;
	s.vertices[mark].color[0]=0x0080ff00;
	auto levels=simplify(s);
	CHECK(!levels.empty());
	for (const auto &level : levels) {
		auto kept=[&](unsigned i){return std::binary_search(level.vertices.begin(),level.vertices.end(),i);};
		CHECK(kept(mark));
		for (unsigned y=0; y<24; ++y) CHECK(kept(24*y+12)==kept(start+y));
	}
}

TEST(generated_lods_use_pixel_error_with_a_dead_band_and_a_full_override)
{
	using namespace AutoMeshLOD;
	Chain levels(3);
	levels[0].error=0.1f; levels[1].error=0.3f; levels[2].error=1.f;
	CHECK_EQ(select(levels,2.5f,3,0),0);
	CHECK_EQ(select(levels,2.5f,3,1),1);
	CHECK_EQ(select(levels,1.f,0,0),3);
	CHECK_EQ(select(levels,0.001f,FullGeometry,3),0);
	CHECK_EQ(select(levels,0.f,0,0),0);
}

TEST(generated_lod_cache_tracks_geometry_and_recovers_from_a_truncated_file)
{
	namespace fs=std::filesystem;
	using namespace AutoMeshLOD;
	auto dir=fs::temp_directory_path()/("generals-lod-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	auto cache=dir/"ModelLODCache";
	configure(dir.string().c_str(),FullGeometry,false);
	CHECK(!enabled());
	configure(dir.string().c_str(),2,false);
	auto run=[](Source input) {
		auto job=submit(std::move(input),true,"grid");
		for (int i=0; i<5000 && !result(job); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
		CHECK(result(job) && !result(job)->empty());
		return job;
	};
	CHECK(!canSubmit(1024u*1024u,0,true));
	{
		auto first=run(grid());
		auto second=run(grid());
		CHECK(result(first)==result(second));
	}
	configure(dir.string().c_str(),FullGeometry,true);
	CHECK(!enabled() && !submit(grid(),true,"paused"));
	configure(dir.string().c_str(),2,false);
	if (fs::exists(cache)) {
		const auto path=fs::directory_iterator(cache)->path();
		const auto size=fs::file_size(path);
		run(grid());
		CHECK_EQ(std::distance(fs::directory_iterator(cache),fs::directory_iterator()),1);
		std::ofstream(path,std::ios::trunc)<<"bad";
		run(grid());
		CHECK_EQ(fs::file_size(path),size);
		auto other=grid();
		other.vertices[1].uv[0]+=0.01f;
		run(std::move(other));
		CHECK_EQ(std::distance(fs::directory_iterator(cache),fs::directory_iterator()),2);
	} else CHECK(false);
	shutdown();
	fs::remove_all(dir);
}

TEST(skin_reuse_requires_the_same_instance_lod_pose_frame_and_device)
{
	using namespace Skinning;
	PoseCache cache;
	cache.begin({10,1,1});
	bool hit;
	Bone pose[2]{};
	auto *first=cache.get(1,20,pose,2,hit);
	CHECK(first && !hit);
	first->gpu={pose,0};
	first->fromCpu=true;
	CHECK(cache.get(1,20,pose,2,hit)==first && hit);
	CHECK(cache.get(2,20,pose,2,hit)!=first && !hit);
	pose[1].rows[7]=1;
	CHECK(cache.get(1,20,pose,2,hit)!=first && !hit);
	CHECK(cache.get(1,21,pose,2,hit) && !hit);
	CHECK(cache.get(1,21,pose,1,hit) && !hit);
	cache.begin({11,1,1});
	auto *next=cache.get(1,21,pose,1,hit);
	CHECK(next && !hit && !next->fromCpu && !next->gpu.buffer);
	cache.begin({11,2,1});
	CHECK(cache.get(1,21,pose,1,hit) && !hit);
	cache.begin({11,2,2});
	CHECK(cache.get(1,21,pose,1,hit) && !hit);
	CHECK(!cache.get(1,21,pose,513,hit));
}

TEST(skin_binding_only_redirects_the_matching_dynamic_vertex_range)
{
	using namespace Skinning;
	int token;
	auto *vb=reinterpret_cast<IDirect3DVertexBuffer9 *>(&token);
	Range ranges[]={{42,56,{&token,88}},{128,32,{&token,352}}};
	Binding binding{vb,ranges,2};
	CHECK(binding.find(vb,128,0,32).offset==352);
	CHECK(binding.find(vb,42,10,46).offset==88);
	CHECK(!binding.find(nullptr,42,0,10).buffer);
	CHECK(!binding.find(vb,0,0,10).buffer);
	CHECK(!binding.find(vb,42,10,47).buffer);
	CHECK(!binding.find(vb,42,~0u,1).buffer);
}
