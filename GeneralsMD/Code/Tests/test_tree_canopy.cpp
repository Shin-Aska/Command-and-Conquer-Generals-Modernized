// Copyright 2026 Generals Modernized contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "treecanopy.h"
#include "test_harness.h"
#include <algorithm>
#include <cmath>
#include <limits>

using namespace TreeCanopy;

namespace {
void card(Mesh &m, float width, float z, float height, float u, float right, bool leaf, float angle=0)
{
	const unsigned i=unsigned(m.vertices.size());
	for (int k=0; k<4; ++k) {
		const float s=k==0 || k==3 ? -width:width;
		m.vertices.push_back({{s*std::cos(angle),s*std::sin(angle),z+(k>1?height:0)},
			{0,0,1},s<0?u:right,k<2?.01f:.99f,0xffaabbccu,leaf});
	}
	m.faces.push_back({i,i+1,i+2});
	m.faces.push_back({i,i+2,i+3});
}

Mesh tree(int wood=1)
{
	Mesh m;
	for (int i=0; i<wood; ++i) card(m,.1f,-5,9,.85f,.99f,false,i*.77f);
	for (int i=0; i<5; ++i) card(m,4.f-i*.45f,-1+i*1.1f,2.6f,.01f,.82f,true,i*1.9f);
	return m;
}

bool same(const Mesh &a,const Mesh &b)
{
	if (a.faces!=b.faces || a.vertices.size()!=b.vertices.size()) return false;
	for (size_t i=0; i<a.vertices.size(); ++i) {
		auto v=a.vertices[i], w=b.vertices[i];
		if (v.p.x!=w.p.x || v.p.y!=w.p.y || v.p.z!=w.p.z || v.normal.x!=w.normal.x ||
			v.normal.y!=w.normal.y || v.normal.z!=w.normal.z || v.u!=w.u || v.v!=w.v ||
			v.color!=w.color || v.cutout!=w.cutout) return false;
	}
	return true;
}

Mesh pairedCards()
{
	Mesh m;
	card(m,4,30,9,.15f,.55f,true);
	card(m,4,30,9,.15f,.55f,true);
	// A mirrored reverse side, with a tiny export error and the other diagonal.
	for (unsigned i=0; i<8; ++i) {
		m.vertices[i].normal={0,i<4 ? -1.f : 1.f,0};
		if (i>=4) {
			m.vertices[i].p.x*=-1;
			m.vertices[i].p.y=.000002f;
		}
	}
	return m;
}
}

TEST(leaf_motion_unifies_only_the_matched_diagonal_and_keeps_both_sides)
{
	auto m=pairedCards();
	card(m,2,10,18,.62f,.79f,false);
	std::swap(m.faces[1],m.faces[4]); // a trunk triangle between the two halves
	std::rotate(m.faces[2].begin(),m.faces[2].begin()+1,m.faces[2].end());
	auto expected=m;
	for (unsigned i=4; i<8; ++i) expected.vertices[i].p.y=0;
	expected.faces={{0,1,2},{0,2,3},{5,7,4},{5,6,7},
		{8,9,10},{8,10,11},{8,10,9},{8,11,10}};
	CHECK_EQ(buildMovingLeaves(m),4u);
	CHECK(same(m,expected));
	CHECK_EQ(buildMovingLeaves(m),0u);
	CHECK(same(m,expected));
}

TEST(leaf_motion_handles_separate_pairs_and_either_winding_first)
{
	auto m=pairedCards(), other=pairedCards();
	for (auto v : other.vertices) {
		v.p.z+=20.f;
		m.vertices.push_back(v);
	}
	for (auto i : {3,2,1,0}) {
		auto f=other.faces[i];
		for (auto &v : f) v+=8;
		m.faces.push_back(f);
	}
	CHECK_EQ(buildMovingLeaves(m),8u);
	CHECK_EQ(m.faces.size(),8u);
	if (m.faces.size()!=8) return;
	for (unsigned f : {0u,1u,4u,5u}) for (unsigned k=0; k<3; ++k) {
		const auto &v=m.vertices[m.faces[f][k]];
		const auto &w=m.vertices[m.faces[f+2][(3-k)%3]];
		CHECK(v.p.x==w.p.x && v.p.y==w.p.y && v.p.z==w.p.z);
		CHECK(v.normal.y==-w.normal.y);
	}
}

TEST(leaf_motion_leaves_aligned_cards_and_other_geometry_alone)
{
	const auto unchanged=[](Mesh m) {
		const Mesh before=m;
		return buildMovingLeaves(m)==0 && same(m,before);
	};
	CHECK(unchanged(tree()));
	auto m=pairedCards();
	m.faces[2]={5,7,4}; m.faces[3]={5,6,7};
	CHECK(unchanged(m)); // already aligned
	m=pairedCards();
	for (unsigned i=4; i<8; ++i) m.vertices[i].p.y+=.001f;
	CHECK(unchanged(m)); // deliberately separated
	m=pairedCards();
	for (unsigned i=4; i<8; ++i) m.vertices[i].u+=.02f;
	CHECK(unchanged(m)); // same shape, different atlas patch
	m=pairedCards(); m.vertices[0].u=m.vertices[4].u=.21f;
	CHECK(unchanged(m)); // same patch, but a diagonal change would distort it
	m=pairedCards();
	for (auto &v : m.vertices) v.u=.5f;
	CHECK(unchanged(m)); // collapsed UVs
	m=pairedCards(); m.vertices[5].normal={1,1,0};
	CHECK(unchanged(m));
	m=pairedCards(); m.vertices[5].normal.y=-1;
	CHECK(unchanged(m));
	m=pairedCards(); m.vertices[6].color=0xff0000ffu;
	CHECK(unchanged(m));
	m=pairedCards(); m.vertices[0].p.y=m.vertices[5].p.y=.1f;
	CHECK(unchanged(m)); // two deliberately folded cards
	m=pairedCards(); m.faces.push_back({1,2,5});
	CHECK(unchanged(m)); // attached to another surface
	m=pairedCards(); card(m,4,30,9,.15f,.55f,true);
	CHECK(unchanged(m)); // a stack of three
	m=pairedCards(); m.faces[0][1]=99;
	CHECK(unchanged(m));
	m=pairedCards(); m.faces[0][1]=0;
	CHECK(unchanged(m));
}

TEST(compact_tree_keeps_wood_and_is_stable_across_loads)
{
	const auto source=tree();
	Mesh a,b;
	CHECK(build("PTDogwod01",source,a));
	CHECK(build("ptdogwod01",source,b));
	CHECK(same(a,b));
	CHECK(same(source,tree()));
	CHECK_EQ(a.faces.size(),198u);
	if (a.vertices.empty()) return;
	CHECK_EQ(a.vertices[0].color,0xffaabbccu);
	CHECK_EQ(a.vertices[0].p.z,-5.f);
	CHECK_EQ(a.vertices[0].u,.85f);
	for (auto f : a.faces) for (auto i : f) CHECK(i<a.vertices.size());
	for (auto v : a.vertices) CHECK(std::isfinite(v.p.z) && std::isfinite(v.normal.x));
	// Mod includes more forks than the stock dogwood. Reduce interior coverage.
	CHECK(build("PTDogwod01",tree(28),b,false));
	CHECK_EQ(b.faces.size(),198u);
	if (b.vertices.size()>111) CHECK_EQ(b.vertices[111].color,0xffaabbccu);
}

TEST(tree_submesh_names_preserve_winter_branch_profiles)
{
	Mesh a,b;
	CHECK(build("PTXBirch04.PTXbir04",tree(),a));
	CHECK(build("ptxbirch04",tree(),b));
	CHECK(same(a,b));
	CHECK_EQ(a.faces.size(),32u);
	CHECK(build("PTXBirch01",tree(),b));
	CHECK(b.faces.size()>a.faces.size());
}

TEST(tree_dogwood_keeps_perches_and_only_adds_foliage_away_from_takeoff)
{
	CHECK(hasEmbeddedTrees("cine_treebirds"));
	const auto *bird=embeddedProfile("cine_treebirds","CINE_TREEBIRDS.OBJECT17","PTDogwod03.dds");
	CHECK(bird);
	if (!bird) return;
	CHECK(!embeddedProfile("CINE_TreeBirds","CINE_TREEBIRDS.RBODY","PTDogwod03.dds"));
	CHECK(!embeddedProfile("CINE_TreeBirds","CINE_TREEBIRDS.OBJECT17","Other.dds"));
	Mesh src,result;
	card(src,.1f,0,9,.85f,.99f,false);
	for (int side : {-1,1}) {
		card(src,2,4,4,.01f,.78f,true);
		for (auto it=src.vertices.end()-4; it!=src.vertices.end(); ++it) {
			it->p.x+=1;
			it->p.y+=side*3;
		}
	}
	CHECK(build(bird,src,result,false));
	CHECK_EQ(result.faces.size(),src.faces.size()+8);
	for (size_t i=src.vertices.size(); i<result.vertices.size(); ++i)
		CHECK(result.vertices[i].p.y<0);
	result.vertices.resize(src.vertices.size());
	result.faces.resize(src.faces.size());
	CHECK(same(result,src));
}

TEST(tree_avalanche_uses_matching_spruces_across_model_changes)
{
	CHECK(hasEmbeddedTrees("AvMnt_A") && hasEmbeddedTrees("AVMNT_C"));
	CHECK(!hasEmbeddedTrees("AvMnt_C_D"));
	CHECK(!embeddedProfile("AvMnt_C","AvMnt_C.ROCK_01","PTSpruce01_s.tga"));
	CHECK(!embeddedProfile("AvMnt_C","AvMnt_C.TREE_01A","PTSpruce01_s.tga"));
	CHECK(!embeddedProfile("AvMnt_C","Other.TREE_01","PTSpruce01_s.tga"));
	CHECK(!embeddedProfile("Other","Other.TREE_01","PTSpruce01_s.tga"));
	const auto *a=embeddedProfile("AvMnt_A","AVMNT_A.TREE_000","PTSpruce01_s.tga");
	const auto *b=embeddedProfile("AvMnt_B","AVMNT_B.TREE_04","PTSpruce01_s.tga");
	const auto *c=embeddedProfile("AvMnt_C","AVMNT_C.TREE_29","ptSPRUCE01_S.dds");
	CHECK(a && b && c);
	if (!a || !b || !c) return;
	Mesh standing,falling;
	CHECK(build(a,tree(),standing,false));
	CHECK(build(c,tree(),falling,false));
	CHECK(same(standing,falling));
	CHECK(std::string_view(a)=="PTSpruce01_s" && std::string_view(a)==b);
}

TEST(tree_joshua_fills_each_tuft_around_its_own_branch)
{
	const auto *name=embeddedProfile("PMJoshua","PMJOSHUA.JOSHUA TREE","PMJosh.tga");
	CHECK(name && hasEmbeddedTrees("pmjoshua"));
	if (!name) return;
	CHECK(!embeddedProfile("PMJoshua","PMJOSHUA.TRUNK","PMJosh.tga"));
	Mesh src,result;
	for (int i=0; i<27; ++i) {
		card(src,2,10+i/9,4,.04f,.47f,true,i*.4f);
		for (auto it=src.vertices.end()-4; it!=src.vertices.end(); ++it)
			it->p.x+=float(i/9)*8;
	}
	CHECK(build(name,src,result,false));
	CHECK_EQ(result.faces.size(),108u);
	CHECK_EQ(result.vertices.size(),216u);
	if (result.vertices.size()!=216) return;
	for (unsigned i=0; i<108; i+=4) {
		float x=0,z=0;
		for (unsigned j=i; j<i+4; ++j) {
			const auto &v=result.vertices[108+j];
			x+=v.p.x;
			z+=v.p.z;
			CHECK(v.u==src.vertices[j].u && v.v==src.vertices[j].v);
			CHECK(v.color==src.vertices[j].color);
		}
		CHECK(std::abs(x*.25f-(i/36)*8)<.001f);
		CHECK(std::abs(z*.25f-(12+i/36))<.001f);
	}
	Mesh saved=result;
	src.vertices.back().u=.9f;
	CHECK(!build(name,src,result,false));
	CHECK(!build(name,tree(),result,false));
	CHECK(same(result,saved));
}

TEST(tree_pines_retain_tiers_and_taper_to_a_leader)
{
	Mesh pine, fir;
	CHECK(build("PTPine01",tree(),pine));
	CHECK(build("PTFir01",tree(),fir));
	CHECK(pine.faces.size()<fir.faces.size());
	float low=0, high=0;
	for (auto v : pine.vertices) {
		float radius=std::hypot(v.p.x,v.p.y);
		if (v.p.z<1) low=std::max(low,radius);
		if (v.p.z>5.8f) high=std::max(high,radius);
	}
	CHECK(low>3.f && high>0 && high<low*.5f);
}

TEST(tree_tiled_atlas_excludes_bark_and_neighbouring_tiles)
{
	Mesh m=tree(), result;
	for (unsigned i=0; i<m.vertices.size(); ++i) {
		auto &v=m.vertices[i];
		if (i<4) v.u=(i==0 || i==3)?.01f:.105f;
		else {
			v.u=(i%4==0 || i%4==3?34:142)/256.f;
			v.v=(i%4<2?2:126)/256.f;
		}
	}
	CHECK(build("PTMaple01",m,result));
	CHECK_EQ(result.faces.size(),190u); // two wood faces and one tip per lobe
	for (size_t i=4; i<result.vertices.size(); ++i) {
		const auto &v=result.vertices[i];
		CHECK((v.u>.14f && v.u<.55f) || (v.u>.57f && v.u<.99f));
		CHECK((v.v>.01f && v.v<.49f) || (v.v>.51f && v.v<.99f));
	}
}

TEST(tree_custom_cards_only_reuse_observed_leaf_uvs)
{
	Mesh m=tree(), result;
	for (auto &v : m.vertices) if (v.cutout) v.u=v.u*.5f+.32f;
	CHECK(build("ModAcacia",m,result));
	CHECK_EQ(result.faces.size(),22u);
	for (size_t i=m.vertices.size(); i<result.vertices.size(); ++i) {
		auto &v=result.vertices[i];
		CHECK(v.cutout);
		CHECK(v.u==m.vertices[4].u || v.u==m.vertices[5].u);
	}
	Mesh replacement;
	CHECK(build("ptdogwod01",m,replacement));
	CHECK(same(result,replacement));
	CHECK(!build("ModAcacia",m,result,false));
	for (auto &v : m.vertices) v.cutout=false;
	CHECK(!build("ModAcacia",m,result));
	CHECK(!build("PTDogwod01",m,result));
}

TEST(tree_unsupported_geometry_is_left_alone)
{
	Mesh m=tree(), saved=m;
	CHECK(!build("PTStumpOak",m,saved));
	CHECK(!build("PTPine01_t",m,saved));
	CHECK(!build("Bush",m,saved));
	CHECK(!buildPalm(m,nullptr,saved));
	CHECK(!buildPalm(m,&m,saved));
	CHECK(!build("PTFir01",tree(45),saved));
	m.faces[0][2]=unsigned(m.vertices.size());
	CHECK(!build("PTFir01",m,saved));
	m=tree();
	m.vertices[4].u=std::numeric_limits<float>::quiet_NaN();
	CHECK(!build("PTFir01",m,saved));
	CHECK(same(saved,tree()));
}

TEST(tree_palm_preserves_each_frond_base_and_tip)
{
	// Synthetic components have the same row/column topology as curved
	// W3D fronds. Reversing the row order exercises the UV sort.
	auto grid=[](Mesh &m,int columns,int rows,float u,float z) {
		const unsigned first=unsigned(m.vertices.size());
		for (int y=0; y<rows; ++y) for (int x=0; x<columns; ++x) {
			const float v=1.f-float(y)/(rows-1);
			m.vertices.push_back({{float(x),float(y),z},{0,0,1},u+.01f*x,v});
			if (x && y) {
				const unsigned i=first+(y-1)*columns+x-1,j=i+columns;
				m.faces.push_back({i,i+1,j+1});
				m.faces.push_back({i,j+1,j});
			}
		}
	};
	Mesh src,low,result;
	grid(src,9,8,0,0);
	grid(low,4,6,0,0);
	for (int i=0; i<22; ++i) grid(src,3,6,.25f,10.f+i);
	for (int i=0; i<13; ++i) grid(low,3,3,.25f,10.f+i);
	CHECK(buildPalm(src,&low,result));
	CHECK_EQ(result.faces.size(),162u);
	CHECK_EQ(result.vertices.size(),200u);
	if (result.vertices.size()!=200) return;
	for (int i=0; i<22; ++i) {
		const Vertex *frond=&result.vertices[24+8*i];
		CHECK_EQ(frond[0].v,0.f);
		CHECK_EQ(frond[7].v,1.f);
		CHECK_EQ(frond[0].p.z,10.f+i);
		CHECK_EQ(frond[7].p.z,10.f+i);
	}
	src.vertices.back().v=.1f;
	CHECK(!buildPalm(src,&low,result));
}
