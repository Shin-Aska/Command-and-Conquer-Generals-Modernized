// test_foliage_placement.cpp: where the GroundFoliage option's grass stands
// (W3DDevice/GameClient/FoliagePlacement.h).  Blends average, blocked cells grow nothing, a tuft is a
// function of its cell alone, the rank's prefix is an even subset, a turned footprint clears exactly
// the cells whose centres it covers, and every sway type is one Trees.vso has a constant for.

#include "test_harness.h"

#include "W3DDevice/GameClient/CinematicCloud.h"
#include "W3DDevice/GameClient/FoliagePlacement.h"
#include "W3DDevice/GameClient/GrassDetail.h"
#include "W3DDevice/GameClient/GrassArt.h"
#include "W3DDevice/GameClient/ShrubArt.h"

#include <math.h>
#include <algorithm>
#include <vector>

using namespace FoliagePlacement;

TEST(foliage_class_density_follows_the_name_only_for_region_sets)
{
	CHECK_EQ((int)kindDensity(KIND_FULL, false), 255);
	CHECK_EQ((int)kindDensity(KIND_REGION, true), 255);
	CHECK_EQ((int)kindDensity(KIND_REGION, false), 128);
	CHECK((int)kindDensity(KIND_SPARSE, false) > 0);
	CHECK((int)kindDensity(KIND_SPARSE, false) < 128);
	CHECK_EQ((int)kindDensity(KIND_NONE, true), 0);
	CHECK(nameHasGrass("TSwissGrassLight"));
	CHECK(nameHasGrass("GRASS"));
	CHECK(!nameHasGrass("SwissRock"));
	CHECK(!nameHasGrass("gras"));
	CHECK(!nameHasGrass(0));
	CHECK(floodCanLift("PTBush01", false, 5.f));
	CHECK(floodCanLift("SnowSHRUB", false, 3.f));
	CHECK(floodCanLift("PTPine01", true, 25.f));
	CHECK(!floodCanLift("PTPine01", false, 25.f));
	CHECK(!floodCanLift("BushStump", true, 12.f));
	CHECK(!floodCanLift("Bush", true, 1.f));
	CHECK(!floodCanLift("Sapling", true, 4.f));
}

TEST(terrain_grass_shape_tracks_the_painting_not_the_map_or_tile_number)
{
	// GrassMediumType5 and 21 are in the residential set. They still grow grass.
	CHECK_EQ(bladeStyle("GrassMediumType5", .584f, .553f, .412f), DRY_GRASS);
	CHECK_EQ(bladeStyle("GrassMediumType21", .494f, .486f, .271f), TALL_FIELD);
	CHECK_EQ(bladeStyle("GrassMediumType22", .494f, .522f, .310f), TURF);
	CHECK_EQ(bladeStyle("GrassMediumType26", .482f, .549f, .322f), FLOWERS);
	CHECK_EQ(bladeStyle("ForestFloor", .31f, .42f, .24f), NO_BLADES);
	CHECK_EQ(bladeStyle("CustomGRASS", .31f, .42f, .24f), WOODLAND);
	CHECK_EQ(bladeStyle("SnowGrass", .55f, .63f, .45f), NO_BLADES);
	CHECK_EQ(bladeStyle("CobblestoneGrass", .55f, .63f, .45f), NO_BLADES);
	CHECK_EQ(bladeStyle("Concrete", .494f, .522f, .31f), NO_BLADES);
}

TEST(planted_fields_keep_ten_separate_rows_per_texture_at_both_detail_levels)
{
	using GrassDetail::Site;
	CHECK(cropRowPaint("CropsType1") && cropRowPaint("CROPSTYPE1"));
	CHECK(!nameHasGrass("CropsType1"));
	CHECK(!cropRowPaint("CropsType10") && !cropRowPaint("OldCropsType1") && !cropRowPaint(nullptr));
	for (int x=0; x<8; ++x) {
		bool planted[10][3]={};
		for (int y=0; y<8; ++y) for (int pass=0; pass<Site::CropRounds; ++pass) {
			Site nearSite(x,y,pass,true), farSite(x,y,pass,false);
			const bool plantedHere=nearSite.crop(x,y,pass);
			CHECK_EQ(plantedHere,farSite.crop(x,y,pass));
			if (!plantedHere) continue;
			CHECK_EQ(nearSite.u,farSite.u);
			CHECK_EQ(nearSite.v,farSite.v);
			CHECK(nearSite.u>0 && nearSite.u<1 && nearSite.v>0 && nearSite.v<1);
			const int row=nearSite.y, column=int(3*nearSite.u);
			CHECK(row>=0 && row<10 && column>=0 && column<3);
			CHECK_NEAR(y+nearSite.v,.4f+.8f*row,.05f);
			CHECK(!planted[row][column]);
			planted[row][column]=true;
		}
		for (const auto &row: planted) for (bool present: row) CHECK(present);
	}
}

TEST(grass_uses_one_zoom_level_for_the_whole_view_and_retains_paired_blades)
{
	using namespace GrassDetail;
	CHECK_EQ(Level(170).blades,1.f);
	CHECK_EQ(Level(170).rounds,(float)ROUNDS);
	CHECK_EQ(Level(1200).blades,0.f);
	CHECK_EQ(Level(1200).rounds,4.f);
	Level last(0);
	for (int span=1; span<=1600; ++span) {
		Level lod((float)span);
		CHECK(lod.blades>=0 && lod.blades<=last.blades);
		CHECK(lod.rounds<=last.rounds && lod.rounds>=4);
		CHECK(lod.rootSpread>=last.rootSpread && lod.rootSpread<=1.41f);
		CHECK(last.blades-lod.blades<.011f && last.rounds-lod.rounds<.03f);
		last=lod;
	}
}

TEST(grass_budgets_preserve_coverage_before_extra_detail)
{
	using namespace GrassDetail;
	for (int cells=1; cells<=FIELD_SLOTS*PATCH_CELLS*PATCH_CELLS; cells+=137) {
		Level lod(140.f);
		lod.limitField(cells);
		CHECK(lod.rounds>=1 && lod.rounds*cells<=FIELD_TARGET+1);
	}
	Level last(140.f);
	for (int n=1; n<=DETAIL_SLOTS+1; ++n) {
		const int cells=n*BladeShade::CELLS*BladeShade::CELLS;
		Level lod(140.f);
		lod.limitDetail(cells,n);
		CHECK(lod.blades<=last.blades && lod.blades*DETAIL_ROUNDS*cells<=DETAIL_TARGET+1);
		if (n>=DETAIL_SLOTS) CHECK_EQ(lod.blades,0.f);
		CHECK_EQ(lod.rounds,(float)ROUNDS);
		last=lod;
	}
}

TEST(field_ground_blend_starts_after_normal_zoom_and_reverses_smoothly)
{
	using namespace GrassDetail;
	CHECK_EQ(groundBlend(280.f),0.f);
	CHECK_EQ(groundBlend(318.f),0.f);
	CHECK_EQ(groundBlend(525.5f),.5f);
	CHECK_EQ(groundBlend(733.f),1.f);
	CHECK_EQ(groundBlend(820.f),1.f);
	for (int i=1; i<=415; ++i) {
		const float previous=groundBlend(317.f+i);
		const float next=groundBlend(318.f+i);
		CHECK(next>=previous && next-previous<.004f);
		CHECK(fabsf(next+groundBlend(733.f-i)-1.f)<.000001f);
	}
}

TEST(grass_zooms_in_and_out_on_the_picture_clock)
{
	using namespace GrassDetail;
	for (unsigned step : {1u,5u,10u,25u,50u}) {
		ZoomBlend zoom;
		CHECK_EQ(zoom.advance(400,0),400.f);
		for (unsigned t=step;t<=100;t+=step) {
			const float view=zoom.advance(700,t);
			CHECK_NEAR(view,400.f+300.f*fade(t/100.f),.0001f);
			CHECK_EQ(zoom.advance(700,t),view);
		}
		CHECK_EQ(zoom.advance(400,150),550.f);
		CHECK_EQ(zoom.advance(400,200),400.f);
		CHECK(zoom.steps.empty());
	}
	ZoomBlend zoom;
	zoom.advance(400,0);
	zoom.advance(700,25);
	CHECK_EQ(zoom.advance(700,50),550.f);
	// Reversing while the wheel is still moving keeps the view bounded.
	for (unsigned t=51;t<150;++t) {
		const float view=zoom.advance(400,t);
		CHECK(view>=400 && view<=700);
	}
	CHECK_EQ(zoom.advance(400,150),400.f);
	CHECK_EQ(zoom.advance(680,3000),680.f);
	CHECK_EQ(zoom.advance(505,0),505.f);
}

TEST(distant_field_takes_over_as_the_last_high_detail_blades_fade)
{
	using namespace GrassDetail;
	// The middle view keeps the original blades. At far zoom the field
	// should already match maximum zoom, including on sparsely planted maps.
	CHECK_EQ(DenseLevel(440.f,DenseLevel::High).farField,0.f);
	CHECK(DenseLevel(500.f,DenseLevel::High).farField>.5f);
	CHECK_EQ(DenseLevel(609.f,DenseLevel::High).farField,1.f);
	float previous=0;
	for (int i=0; i<=900; ++i) {
		const float span=float(i);
		DenseLevel high(span,DenseLevel::High), medium(span), low(span,DenseLevel::Low);
		CHECK_EQ(low.farField,0.f);
		CHECK_EQ(high.farField>0,span>DenseLevel::fieldStart);
		CHECK_EQ(high.farField==1.f,high.blades==0.f);
		CHECK(high.farField>=previous && high.farField-previous<.014f);
		CHECK_NEAR(medium.farField,.45f*high.farField,.000001f);
		previous=high.farField;
		// Neither camera motion nor a crowded view should change the
		// transition or require more geometry to distinguish the presets.
		high.limitDetail(15000,DETAIL_SLOTS);
		high.limitField(15000);
		medium.limitField(15000);
		CHECK_EQ(high.rounds,medium.rounds);
		CHECK_EQ(high.farField,previous);
	}
}

TEST(grass_layer_prefixes_share_one_stable_grid_without_duplicate_roots)
{
	using namespace GrassDetail;
	for (int x=-3; x<19; ++x) {
		bool seen[SITES]={};
		for (int pass=0; pass<SITES; ++pass) {
			const Site site(x,38,pass);
			CHECK(site.u>=0 && site.u<=1 && site.v>=0 && site.v<=1);
			CHECK_EQ(site.u,Site(x,38,pass).u);
			const int i=(site.y-38*SIDE)*SIDE + site.x-x*SIDE;
			CHECK(i>=0 && i<SITES);
			CHECK(!seen[i]);
			seen[i]=true;
		}
	}
}

TEST(dense_grass_simplifies_across_the_whole_view_before_reducing_coverage)
{
	using namespace GrassDetail;
	DenseLevel last(0);
	CHECK_EQ(last.blades,1.f);
	CHECK_EQ(last.tufts(),0.f);
	for (int span=1; span<=1200; ++span) {
		DenseLevel lod((float)span);
		CHECK(lod.blades<=last.blades && lod.blades>=0);
		CHECK(lod.tufts()>=last.tufts() && lod.tufts()<=1.f);
		CHECK(lod.tufts()+lod.blades>.5f);
		CHECK_EQ(lod.rounds,(float)ROUNDS);
		last=lod;
	}
	CHECK_EQ(last.blades,0.f);
	CHECK_EQ(last.tufts(),1.f);
	float width = 0;
	for (int cells=1; cells<=FIELD_SLOTS*PATCH_CELLS*PATCH_CELLS; cells+=137) {
		DenseLevel lod(850.f);
		lod.limitField(cells);
		CHECK(lod.rounds>=1 && lod.rounds*cells<=FIELD_TARGET+1);
		if (cells*ROUNDS<=FIELD_TARGET) CHECK_EQ(lod.rounds,(float)ROUNDS);
		CHECK(lod.spread()>=width && lod.spread()<=.85f);
		width = lod.spread();
	}
	CHECK(width>0);
	for (int n=1; n<=DETAIL_SLOTS+1; ++n) {
		const int cells=n*BladeShade::CELLS*BladeShade::CELLS;
		DenseLevel lod(90.f);
		lod.limitDetail(cells,n);
		CHECK(lod.blades*DENSE_ROUNDS*cells<=DENSE_TARGET+1);
		if (n>=DETAIL_SLOTS) CHECK_EQ(lod.tufts(),1.f);
	}
}

TEST(grass_quality_levels_scale_density_and_preserve_the_mesh_cache_limit)
{
	using namespace GrassDetail;
	CHECK_EQ(DenseLevel(257.f,DenseLevel::Low).blades,0.f);
	CHECK_EQ(DenseLevel(355.f).blades,0.f);
	CHECK_EQ(DenseLevel(110.f,DenseLevel::High).blades,1.f);
	CHECK_EQ(DenseLevel(330.5f,DenseLevel::High).blades,.5f);
	CHECK_EQ(DenseLevel(551.f,DenseLevel::High).blades,0.f);

	// On a dense map all three levels are budget limited. Only the mesh path
	// should fade out when the number of patches exceeds its slot count.
	const int cells=4000;
	DenseLevel low(180.f,DenseLevel::Low), medium(180.f), high(180.f,DenseLevel::High);
	low.limitDensity(cells);
	low.limitField(10000);
	medium.limitField(10000);
	CHECK_NEAR(low.rounds*10000,47000.f,.01f);
	CHECK_NEAR(medium.rounds*10000,94000.f,.01f);
	CHECK_NEAR(low.blades*DENSE_ROUNDS*cells,18000.f,.01f);
	medium.limitDensity(cells);
	high.limitDensity(cells);
	CHECK_NEAR(medium.blades*DENSE_ROUNDS*cells,36000.f,.01f);
	CHECK_NEAR(high.blades*DENSE_ROUNDS*cells,108000.f,.01f);
	CHECK(high.tufts()<medium.tufts());
	medium.limitDetail(cells,DETAIL_SLOTS);
	CHECK_EQ(medium.blades,0.f);

	DenseLevel previous(110.f,DenseLevel::High);
	for (int span=111; span<=552; ++span) {
		DenseLevel lod(float(span),DenseLevel::High);
		lod.limitDensity(cells);
		CHECK(lod.blades<=previous.blades && lod.tufts()>=previous.tufts());
		CHECK((lod.blades>0.f)==(span<551));
		previous=lod;
	}
	CHECK_EQ(previous.tufts(),1.f);
}

TEST(dense_grass_roots_and_clump_indices_are_stable_and_bounded)
{
	using namespace GrassDetail;
	using namespace GrassArt;
	bool flower = false;
	for (int kind=WOODLAND; kind<=DRY_GRASS; ++kind) {
		bool seen[100]={};
		const Shape &shape = styles[kind];
		Mesh mesh;
		for (int pass=0; pass<DENSE_ROUNDS; ++pass) {
			const Site site(-3,kind,pass,true);
			CHECK(site.u>=0 && site.u<=1 && site.v>=0 && site.v<=1);
			CHECK_EQ(site.u,Site(-3,kind,pass,true).u);
			const int plot=(site.y-kind*10)*10+site.x+30;
			CHECK(plot>=0 && plot<100 && !seen[plot]);
			seen[plot]=true;
			mesh.vertices.clear();
			mesh.indices.clear();
			growClump(mesh,kind,site.x,site.y,{site.u,site.v,3},shape.height,shape.root,shape.tip,true,1);
			CHECK(mesh.indices.size()>=15 && mesh.indices.size()<=66 && mesh.indices.size()%3==0);
			CHECK(*std::max_element(mesh.indices.begin(),mesh.indices.end())<mesh.vertices.size());
			CHECK_EQ(mesh.vertices[0].p.z,3.f);
			for (const auto &v : mesh.vertices) {
				if (v.uv.blade()) {
					CHECK(v.facingByte()<255);
					CHECK_NEAR((v.facingByte()-127.f)/127.f-.26f,v.facing,.004f);
				} else CHECK_EQ(v.facingByte(),255u);
			}
			if (kind==FLOWERS && mesh.indices.size()==66) flower = true;
		}
	}
	CHECK(flower);
}

TEST(grass_texture_follows_the_fold_and_keeps_stalks_neutral)
{
	using namespace GrassArt;
	auto sample=[](UV uv) { return atlasPixel(int(uv.u*atlasSide),int(uv.v*atlasSide)); };
	CHECK_EQ(sample({}),0xffb0b0b0u);
	for (unsigned variant=0; variant<4; ++variant) {
		int ridge=0, sides=0;
		for (int j=0; j<32; ++j) {
			const float t=j/32.f;
			for (float side : {-1.f,0.f,1.f}) {
				const UV uv=Blade::bladeUV(variant,side,t);
				CHECK(uv.blade());
				const auto pixel=sample(uv);
				CHECK_EQ(pixel>>24,255u);
				CHECK_EQ(pixel,sample(Blade::bladeUV(variant^2,-side,t)));
				(side==0 ? ridge : sides)+=(pixel>>8)&255;
			}
		}
		CHECK(2*ridge>sides+64*8);
	}
}

TEST(grass_seeds_and_flowers_keep_cutouts_around_a_solid_centre)
{
	using namespace GrassArt;
	auto sample=[](UV uv) { return atlasPixel(int(uv.u*atlasSide),int(uv.v*atlasSide)); };
	int gaps=0;
	for (int j=0; j<32; ++j) {
		const float t=.24f+.012f*j;
		CHECK_EQ(sample(Blade::seedUV(0,t))>>24,255u);
		if (!(sample(Blade::seedUV(.43f,t))>>24)) ++gaps;
	}
	CHECK(gaps>0 && gaps<32);
	CHECK_EQ(sample(Blade::seedUV(1,.38f))>>24,0u);
	CHECK(!Blade::seedUV(0,.5f).blade());
	CHECK_EQ(sample(Blade::flowerUV(0,0))>>24,255u);
	for (int i=0; i<10; ++i) {
		const float a=Tau*i/10;
		const auto uv=Blade::flowerUV(.72f*cosf(a),.72f*sinf(a));
		CHECK(!uv.blade());
		CHECK_EQ(sample(uv)>>24,i%2 ? 0u : 255u);
	}
}

TEST(crop_leaves_keep_a_clear_outline_and_a_light_midrib)
{
	using namespace GrassArt;
	for (unsigned tile=1; tile<=3; ++tile) {
		auto sample=[&](float side,float t) {
			const UV uv=Crop::leafUV(tile,side,t);
			CHECK(!uv.blade());
			return atlasPixel(int(uv.u*atlasSide),int(uv.v*atlasSide));
		};
		CHECK_EQ(sample(0,1.16f)>>24,0u);
		CHECK_EQ(sample(1,.35f)>>24,0u);
		int midrib=0, blade=0;
		for (int i=0; i<32; ++i) {
			const float t=.32f+.012f*i;
			const unsigned centre=sample(0,t),side=sample(.36f,t);
			CHECK_EQ(centre>>24,255u);
			CHECK_EQ(side>>24,255u);
			midrib+=(centre>>8)&255;
			blade+=(side>>8)&255;
		}
		CHECK(midrib>blade+32*12);
	}
}

TEST(distant_grass_has_blade_gaps_and_premultiplied_colours_for_mips)
{
	using namespace GrassArt::Tufts;
	for (int layer=0; layer<layers; ++layer) {
		const auto pixels=bake(layer);
		int covered=0, bad=0;
		for (int i=0; i<size*size; ++i) {
			const unsigned p=pixels[i], a=p>>24;
			if (a) ++covered;
			if ((p&255)>a || ((p>>8)&255)>a || ((p>>16)&255)>a) ++bad;
			if (a && (i<size || i>=size*(size-1) || i%size==0 || i%size==size-1)) ++bad;
		}
		CHECK(covered>size && covered<size*size*3/4);
		CHECK_EQ(bad,0);
	}
	CHECK(bake(TURF*variants)==bake(TURF*variants));
	CHECK(bake(TURF*variants)!=bake(TURF*variants+1));
	// The shader recovers the width vector from the unused colour factor.
	for (float x : {-2.4f,0.f,1.8f}) for (float y : {-2.4f,0.f,1.8f}) {
		const float value=packOffset(x,y);
		CHECK(fabsf(floorf(value)/64.f-x)<.008f);
		CHECK(fabsf((value-floorf(value)-.5f)*8.f-y)<.001f);
	}
}

TEST(leaf_cards_require_cutouts_and_exclude_trunks)
{
	const Leaves::Corner a{0,0,.4f}, b{1,0,.9f}, c{0,1,.9f};
	const auto gaps = [](float u, float v) { return u+v < .6f; };
	CHECK(Leaves::cutout(a,b,c,gaps));
	CHECK(!Leaves::cutout({0,0,0},b,c,gaps));
	CHECK(!Leaves::cutout(a,b,c,[](float,float){return false;}));
	CHECK(!Leaves::cutout(a,b,c,[](float,float){return true;}));
}

TEST(leaf_weights_preserve_colour_and_backlighting_follows_the_sun)
{
	const unsigned colour = 0xff428227u;
	CHECK_EQ(Leaves::weights(colour,0,10,0,false), colour);
	const unsigned crown = Leaves::weights(colour,1,10,0,false);
	CHECK_EQ(crown & 0xffffffu, colour & 0xffffffu);
	const unsigned packed = 255-(crown>>24);
	CHECK_EQ(packed>>4, 15u);
	CHECK((packed & 15u) > ((255-(Leaves::weights(colour,1,10,1,false)>>24)) & 15u));
	CHECK((packed>>4) > ((255-(Leaves::weights(colour,1,10,0,true)>>24))>>4));
	CHECK(Leaves::sunlight(1,0,-1,0,1) > Leaves::sunlight(1,0,1,0,1));
	CHECK_EQ(Leaves::sunlight(1,0,-1,0,0), 0.f);
}

TEST(tree_canopy_uses_height_and_sun_without_changing_alpha_or_geometry)
{
	const unsigned grey = 0x7f969696u;
	const TreeShade off(101, 203, false, false), canopy(101, 203, false, true);
	CHECK_EQ(off.colour(grey, 0, 0), grey);
	const auto green = [=](float height, float sun) { return (canopy.colour(grey, height, sun) >> 8) & 255u; };
	CHECK(green(0, 1) < green(.5f, 1));
	CHECK(green(.5f, 1) < green(1, 1));
	CHECK(green(1, 1) > 150);
	CHECK(green(1, 0) < green(1, 1));
	CHECK_EQ(canopy.colour(grey, -1, -1), canopy.colour(grey, 0, 0));
	CHECK_EQ(canopy.colour(grey, 2, 2), canopy.colour(grey, 1, 1));
	CHECK_EQ(canopy.colour(0x7fffffffu, 1, 1) >> 24, 0x7fu);
}

TEST(tree_canopy_tint_is_stable_and_reuses_ground_foliage_variation)
{
	const TreeShade tree(11, 20, false, true), neighbour(12, 20, false, true);
	CHECK(tree.warm != neighbour.warm);
	CHECK_EQ(tree.warm, TreeShade(11.2f, 20.4f, false, true).warm);
	const TreeShade props(11, 20, true, false), both(11, 20, true, true);
	CHECK_EQ(props.warm, both.warm);
	CHECK_EQ(props.bright, both.bright);
	CHECK_EQ(props.colour(0xffabcdefu, 0, 0), props.colour(0xffabcdefu, 1, 1));
	CHECK_EQ(both.colour(0x7f000000u, .55f, .8f), 0x7f000000u);
}

TEST(terrain_grass_contact_follows_the_light_and_shades_dense_roots)
{
	BladeShade field(10, 1, 0);
	// Centre an isolated tuft on a texel, then overlap neighbours.
	const float x = 64.5f/field.scale, y = 32.5f/field.scale;
	CHECK_EQ(field.rootLight(x,y), 1.f);
	field.add(x, y, 3);
	const float lone = field.rootLight(x,y);
	CHECK(lone < 1 && lone > .6f);
	CHECK(field.pixels[32*BladeShade::SIZE+65] > field.pixels[32*BladeShade::SIZE+63]);
	CHECK_EQ(field.rootLight(x+5,y), 1.f);
	for (int i = 0; i < 10; ++i) field.add(x, y, 3);
	CHECK_EQ((int)field.pixels[32*BladeShade::SIZE+64], 255);
	CHECK(field.rootLight(x,y) < lone);
	CHECK(field.rootLight(x,y) >= .6f);
}

TEST(terrain_grass_contact_stays_inside_its_chunk_and_is_order_independent)
{
	BladeShade a(10, 0, 0), b(10, 0, 0);
	a.add(.01f, 40, 4);
	a.add(.45f, 40, 2);
	b.add(.45f, 40, 2);
	b.add(.01f, 40, 4);
	CHECK(std::equal(a.pixels, a.pixels+BladeShade::SIZE*BladeShade::SIZE, b.pixels));
	CHECK(a.rootLight(0,40) < 1);
	CHECK_EQ(a.rootLight(-.1f,40), 1.f);
	CHECK_EQ(a.rootLight(10.f*BladeShade::CELLS,40), 1.f);
	for (int row = 0; row < BladeShade::SIZE; ++row)
		CHECK_EQ((int)a.pixels[(row+1)*BladeShade::SIZE-1], 0);
}

TEST(terrain_grass_obeys_both_blend_passes_and_the_drawn_diagonal)
{
	const unsigned char east[] = { 0, 255, 255, 0 }, corner[] = { 0, 0, 255, 0 };
	CHECK_EQ(bladeAlpha(east, false, .25f, .5f), .25f);
	CHECK(fabsf(bladeAlpha(east, true, .75f, .5f) - .75f) < 1e-6f);
	CHECK_EQ(bladeAlpha(corner, false, .5f, .5f), .5f);
	CHECK_EQ(bladeAlpha(corner, true, .5f, .5f), 0.f);
	CHECK_EQ(bladeAlpha(corner, true, .75f, .75f), .5f);
	const BladeBlend blend(.5f, .25f);
	CHECK_EQ(blend.cover(TURF, NO_BLADES, DRY_GRASS), .625f);
	CHECK_EQ(blend.cover(NO_BLADES, NO_BLADES, NO_BLADES), 0.f);
	CHECK_EQ(blend.cover(TURF, FLOWERS, DRY_GRASS), 1.f);
	int picks[3] = {};
	for (int i = 0; i < 80; ++i) ++picks[blend.pick(i / 80.f)];
	CHECK_EQ(picks[0], 30);
	CHECK_EQ(picks[1], 30);
	CHECK_EQ(picks[2], 20);
	CHECK_EQ(BladeBlend(0, 0).pick(0), 0);
	CHECK_EQ(BladeBlend(1, 0).pick(.999f), 1);
	CHECK_EQ(BladeBlend(1, 1).pick(.999f), 2);
}

TEST(foliage_blend_is_the_mean_of_every_layer)
{
	CHECK_EQ((int)blendMean(255, false, 0, false, 0), 255);
	CHECK_EQ((int)blendMean(255, true, 0, false, 0), 128);
	CHECK_EQ((int)blendMean(0, true, 255, false, 0), 128);
	CHECK_EQ((int)blendMean(255, true, 255, true, 0), 170);
	CHECK_EQ((int)blendMean(90, false, 255, false, 255), 90);	// absent layers do not count
}

TEST(foliage_cliff_slope_and_water_grow_nothing)
{
	CHECK_EQ((int)cellDensity(255, true), 0);
	CHECK_EQ((int)cellDensity(200, false), 200);
	CHECK(!tooSteep(10.0f, 12.0f, 11.0f, 13.0f, 10.0f));
	CHECK(tooSteep(10.0f, 17.0f, 10.0f, 10.0f, 10.0f));
	CHECK(tooSteep(0.0f, 0.0f, 0.0f, -6.5f, 10.0f));
	for (int k = 0; k < MAX_TUFTS_PER_CELL; ++k)
		CHECK(!tuftPresent(3, 4, k, 0));
}

TEST(foliage_placement_depends_on_the_cell_alone)
{
	int differ = 0;
	for (int y = 0; y < 20; ++y)
		for (int x = 0; x < 20; ++x)
			for (int k = 0; k < MAX_TUFTS_PER_CELL; ++k)
			{
				const Tuft a = placeTuft(x, y, k), b = placeTuft(x, y, k);
				CHECK(a.fx == b.fx && a.fy == b.fy && a.yaw == b.yaw && a.rank == b.rank && a.atlasCell == b.atlasCell);
				CHECK(a.fx > 0.0f && a.fx < 1.0f && a.fy > 0.0f && a.fy < 1.0f);
				CHECK(a.atlasCell >= 0 && a.atlasCell < ATLAS_SHRUB_LEAFY);	// a tuft is one of the grass cells
				CHECK(a.scale >= 0.75f && a.scale <= 1.25f);
				const Tuft n = placeTuft(x + 1, y, k);
				if (n.fx != a.fx || n.fy != a.fy)
					++differ;
				// a tuft present at one density stays at every higher one
				for (int d = 0; d < 255; d += 17)
					if (tuftPresent(x, y, k, (unsigned char)d))
						CHECK(tuftPresent(x, y, k, (unsigned char)(d + 17)));
			}
	CHECK(differ > 20 * 20 * MAX_TUFTS_PER_CELL - 4);
	// full density fills every slot, half density about half of them
	int half = 0, all = 0;
	for (int y = 0; y < 64; ++y)
		for (int x = 0; x < 64; ++x)
			for (int k = 0; k < MAX_TUFTS_PER_CELL; ++k)
			{
				all += tuftPresent(x, y, k, 255) ? 1 : 0;
				half += tuftPresent(x, y, k, 128) ? 1 : 0;
			}
	CHECK_EQ(all, 64 * 64 * MAX_TUFTS_PER_CELL);
	CHECK(half > all * 45 / 100 && half < all * 55 / 100);
}

TEST(foliage_rank_prefix_is_an_even_subset)
{
	struct Ranked { unsigned int rank; int x, y; };
	for (int chunk = 0; chunk < 4; ++chunk)
	{
		const int ox = chunk * 16, oy = chunk * 32;
		std::vector<Ranked> all;
		for (int y = oy; y < oy + 16; ++y)
			for (int x = ox; x < ox + 16; ++x)
				for (int k = 0; k < MAX_TUFTS_PER_CELL; ++k)
				{
					Ranked r = { placeTuft(x, y, k).rank, x - ox, y - oy };
					all.push_back(r);
				}
		std::sort(all.begin(), all.end(), [](const Ranked &a, const Ranked &b) { return a.rank < b.rank; });
		// the first quarter, split into four quadrants of 8x8 cells: 48 each on average
		int quadrant[4] = { 0, 0, 0, 0 };
		for (size_t i = 0; i < all.size() / 4; ++i)
			++quadrant[(all[i].x >= 8 ? 1 : 0) + (all[i].y >= 8 ? 2 : 0)];
		for (int q = 0; q < 4; ++q)
			CHECK(quadrant[q] > 28 && quadrant[q] < 68);
	}
}

namespace {

// Inside the turned box, by its four edges as half planes: the corners, then a cross product per edge.
bool insideTurnedBox(float px, float py, float cx, float cy, float hx, float hy, float angle)
{
	const float c = (float)cos(angle), s = (float)sin(angle);
	float corner[4][2];
	const float lx[4] = { -hx, hx, hx, -hx }, ly[4] = { -hy, -hy, hy, hy };
	for (int i = 0; i < 4; ++i)
	{
		corner[i][0] = cx + lx[i] * c - ly[i] * s;
		corner[i][1] = cy + lx[i] * s + ly[i] * c;
	}
	for (int i = 0; i < 4; ++i)
	{
		const float *a = corner[i], *b = corner[(i + 1) % 4];
		if ((b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0]) < -1e-3f)
			return false;
	}
	return true;
}

}

TEST(foliage_recognises_the_six_cinematic_cloud_mesh_and_texture_pairs)
{
	using CinematicCloud::matches;
	CHECK(matches("CINE_BIAK01.PLANE01", "CINE_BiakClouds.tga"));
	CHECK(matches("CINE_BIAK02.PLANE01", "Art\\Textures\\CINE_BiakClouds.DDS"));
	CHECK(matches("cine_b301.plane01", "CINE_B3CloudsBottom.tga"));
	CHECK(matches("CINE_B301.PLANE02", "CINE_B3CloudsTop.tga"));
	CHECK(matches("CINE_B301.PLANE03", "CINE_B3CloudsMid.tga"));
	CHECK(matches("CINE_B302.PLANE02", "textures/cine_b3cloudstop.tga"));

	CHECK(!matches("CINE_BIAK01.PLANE02", "CINE_BiakTrail.tga"));
	CHECK(!matches("CINE_BIAK03.PLANE01", "CINE_BiakClouds.tga"));
	CHECK(!matches("CINE_B301.PLANE01", "CINE_B3CloudsTop.tga"));
	CHECK(!matches(nullptr, "CINE_BiakClouds.tga"));
	CHECK(!matches("CINE_BIAK01.PLANE01", nullptr));
	CHECK(!matches("CINE_BIAK02.PLANE01", "TSCloudMed.dds"));
	CHECK(!matches("CINE_BIAK02.PLANE01", "CINE_BiakClouds.tga.bak"));
	CHECK(!matches("House.PLANE01", "CINE_BiakClouds.tga"));
	CHECK(!matches("PLANE01", "CINE_BiakClouds.tga"));
}

TEST(foliage_recognises_the_bomber_floors_and_satellite_backdrops)
{
	using CinematicCloud::matches;
	CHECK(matches("CINE_B301.PLANE04", "CINE_B3Terrain.tga"));
	CHECK(matches("CINE_B302.PLANE03", ""));
	CHECK(matches("CINE_SATTELITE1.PLANE01", "CINE_Earth.tga"));
	CHECK(matches("CINE_SATTELITE2.PLANE01", "ART\\Textures\\cine_earth.dds"));
	CHECK(matches("CINE_SAT02.PLANE01", "Cine_EarthHigh01.tga"));
	CHECK(matches("CINE_SATP01.PLANE01", "CINE_SatPhoto01.tga"));
	CHECK(matches("CINE_SATP02.PLANE01", "CINE_SatPhoto02.tga"));
	CHECK(matches("CINE_SATP03.PLANE01", "CINE_SatPhoto03.tga"));
	CHECK(!matches("CINE_B302.PLANE03", "Custom.tga"));
	CHECK(!matches("CINE_B301.PLANE03", ""));
	CHECK(!matches("CINE_SATP01.PLANE01", "CINE_SatPhoto03.tga"));
	CHECK(!matches("CINE_SAT02.OBJECT01", "CINE_EarthHigh01.tga"));
	CHECK(!matches("Building.PLANE01", "CINE_Earth.tga"));
}

TEST(foliage_uses_the_surface_below_the_clouds_and_respects_elevated_satellite_photos)
{
	// USA03 frame 153. The snow shrub reaches through the painted ground under the clouds.
	const CinematicCloud::Panel clouds = {{848,4177,153}, {-15.5f,-562.7f,0}, {220.6f,-6,0}};
	const CinematicCloud::Panel terrain = {{845,4079,70.2f}, {-15.5f,-562.7f,0}, {220.6f,-6,0}};
	CHECK(!clouds.intersects(805.6f, 4495.6f, 70, 78.5f));
	CHECK(terrain.intersects(805.6f, 4495.6f, 70, 78.5f));
	CHECK(terrain.intersects(846.9f, 4498.9f, 69.68f, 70.57f)); // stone
	CHECK(terrain.intersects(891.6f, 4538, 70, 70.5f));        // pebble card
	CHECK(!terrain.intersects(891.6f, 4538, 70, 70.1f));
	CHECK(!terrain.intersects(805.6f, 4495.6f, 72, 120));

	// USA05 frame 41. A dead tree pierces Earth. A later photo floats high above real terrain.
	const CinematicCloud::Panel earth = {{4532,523,145.265f}, {316,0,0}, {0,316,0}};
	const CinematicCloud::Panel photo = {{4767,4534,646.5f}, {-316,0,0}, {0,-316,0}};
	CHECK(earth.intersects(4517, 552, 140.625f, 165.2f));
	CHECK(earth.intersects(4517, 552, 140.625f, 140.625f - PLANT_SINK + DRY_GRASS_HEIGHT * .75f));
	CHECK(!photo.intersects(4767, 4534, 141.875f, 165.2f));
}

TEST(foliage_only_uses_the_two_cinematic_mountain_surfaces)
{
	using CinematicCloud::mountainMesh;
	CHECK(mountainMesh("AVMNT_A.AVMNT00"));
	CHECK(mountainMesh("avmnt_c.Avmnt00"));
	CHECK(!mountainMesh("AVMNT_B.AVMNT00"));
	CHECK(!mountainMesh("AVMNT_C.TREE_01"));
	CHECK(!mountainMesh("AVMNT_A.TREE_30"));
	CHECK(!mountainMesh("AVMNT_C.BOX01"));
	CHECK(!mountainMesh("AVMNT00"));
	CHECK(!mountainMesh(nullptr));
}

TEST(foliage_checks_the_visible_slope_at_each_root)
{
	using CinematicCloud::Triangle;
	using CinematicCloud::crossesMountain;
	const Triangle slope = {{0,0,4}, {10,0,14}, {0,10,24}};
	const Triangle folded = {{0,0,17}, {0,10,17}, {10,0,17}};
	const Triangle vertical = {{0,0,4}, {0,0,8}, {0,10,4}};
	// At (2,3) the surface is 12 units high. A short plant under it stays put.
	CHECK(crossesMountain({slope}, 2, 3, 8, 12));
	CHECK(crossesMountain({{slope.c, slope.b, slope.a}}, 2, 3, 12, 15));
	CHECK(!crossesMountain({slope}, 2, 3, 8, 11));
	CHECK(!crossesMountain({slope}, 2, 3, 13, 15));
	CHECK(!crossesMountain({slope}, 8, 8, 0, 50));  // inside bounds, outside triangle
	CHECK(crossesMountain({slope}, 5, 5, 18, 20));  // shared edge
	CHECK(!crossesMountain({vertical}, 0, 3, 0, 50));
	CHECK(!crossesMountain({}, 2, 3, 0, 50));
	CHECK(!crossesMountain({slope, folded}, 2, 3, 8, 16));
	CHECK(!crossesMountain({folded, slope}, 2, 3, 8, 16));
	CHECK(crossesMountain({folded, slope}, 2, 3, 8, 18));

	// USA03 avalanche. The surface here is 91.09, just above the underlying terrain.
	const Triangle face = {{1492.917f,3504.322f,52.411f}, {1469.049f,3524.589f,113.282f}, {1455.155f,3507.468f,51.539f}};
	CHECK(crossesMountain({face}, 1464.709f, 3518.377f, 83.445f, 91.2f));
	CHECK(!crossesMountain({face}, 1464.709f, 3518.377f, 83.445f, 91.f));
}

TEST(foliage_tracks_props_in_chunks_reached_by_rotated_panels)
{
	const CinematicCloud::Panel panel = {{100,200,10}, {-30,40,0}, {8,6,0}};
	CHECK(panel.overlapsChunk(100, 200, 80));
	CHECK(panel.overlapsChunk(100-38-80, 200+34+80, 80));
	CHECK(!panel.overlapsChunk(100-38-81, 200, 80));
	CHECK(!panel.overlapsChunk(100, 200+46+81, 80));
}

TEST(foliage_only_hides_trees_reaching_the_posed_cloud_panel)
{
	// USA01's second rocket shot. Snow is below the panel, the adjacent hill above it.
	const CinematicCloud::Panel panel = {{5100,1130,25.86f}, {-624,-5,0}, {9,-1106,0}};
	CHECK(panel.intersects(4717.2f, 1418.55f, 15.625f, 65.37f));
	CHECK(!panel.intersects(4717.2f, 1418.55f, 15.625f, 21));
	CHECK(!panel.intersects(5000, 1210, 27, 76));
	CHECK(!panel.intersects(4400, 1210, 15.625f, 64));

	// A turned, sloping panel. Its bounding rectangle would hide the last tree too.
	const CinematicCloud::Panel turned = {{0,0,30}, {10,10,5}, {-2,2,0}};
	CHECK(turned.intersects(-8, -8, 24, 27));
	CHECK(!turned.intersects(8, 8, 24, 27));
	CHECK(!turned.intersects(8, -8, 0, 60));
}

TEST(foliage_returns_as_the_last_overlapping_cloud_moves_or_disappears)
{
	const CinematicCloud::Panel panel = {{0,0,20}, {20,0,0}, {0,10,0}};
	std::vector<CinematicCloud::Panel> panels;
	auto hidden = [&] { return CinematicCloud::intersects(panels, 3, 2, 10, 47); };
	CHECK(!hidden());
	panels.push_back(panel);
	panels.push_back(panel);
	panels[0].centre[0] += 100;
	CHECK(hidden());
	panels[1].centre[2] += 100;
	CHECK(!hidden());
	panels.push_back(panel);
	CHECK(hidden());
	panels.pop_back();
	CHECK(!hidden());
}

TEST(foliage_turned_footprint_clears_the_cells_whose_centres_it_covers)
{
	const float angles[] = { 0.0f, 0.3f, 0.785398f, 1.2f, 2.9f, -0.7f };
	for (size_t a = 0; a < sizeof(angles) / sizeof(angles[0]); ++a)
	{
		std::vector<unsigned char> cells(40 * 40, 255);
		Grid g = { &cells[0], 40, 40, 10.0f, -30.0f, -30.0f, 1 };
		const float cx = 101.0f, cy = 88.0f, hx = 47.0f, hy = 22.0f;	// no centre on an edge unturned
		Range range;
		const int cleared = clearBox(g, cx, cy, hx, hy, angles[a], &range);
		int expect = 0, wrong = 0;
		for (int j = 0; j < 40; ++j)
			for (int i = 0; i < 40; ++i)
			{
				const float px = -30.0f + (i + 0.5f) * 10.0f, py = -30.0f + (j + 0.5f) * 10.0f;
				const bool in = insideTurnedBox(px, py, cx, cy, hx, hy, angles[a]);
				expect += in ? 1 : 0;
				if (in != (cells[j * 40 + i] == 0))
					++wrong;
				if (in)
					CHECK(i >= range.loX && i <= range.hiX && j >= range.loY && j <= range.hiY);
			}
		CHECK_EQ(wrong, 0);
		CHECK_EQ(cleared, expect);
		CHECK(expect > 30);
		CHECK_EQ(clearBox(g, cx, cy, hx, hy, angles[a]), 0);	// cleared once
	}
}

TEST(foliage_losing_detection_restores_only_the_hidden_footprint)
{
	const Footprint seen = { 35, 35, 11, 11, 0, true };
	const Footprint detected = { 55, 35, 15, 0, 0, false };
	std::vector<unsigned char> before(9 * 7, 1), after(9 * 7, 1);
	Grid both = { before.data(), 9, 7, 10, 0, 0, 1 };
	Grid one = { after.data(), 9, 7, 10, 0, 0, 1 };
	seen.clear(both);
	detected.clear(both);
	seen.clear(one);

	CHECK_EQ((int)after[3 * 9 + 4], 0); // covered by both
	CHECK_EQ((int)before[3 * 9 + 5], 0);
	CHECK_EQ((int)after[3 * 9 + 5], 1);
	for (int key = 0; key < 6; ++key) {
		const bool changed = key == 1 || key == 4;
		CHECK_EQ(footprintChanged(one, before.data(), key, 4), changed);
		CHECK_EQ(footprintChanged(both, after.data(), key, 4), changed);
	}
}

TEST(foliage_footprint_changes_reach_all_layers_at_the_map_edge)
{
	const int w = 43, h = 39;
	std::vector<unsigned char> before(w * h, 1), after = before;
	Grid mask = { after.data(), w, h, 10, -20, -20, 1 };
	const Footprint edge = { 405, 365, 4, 4, .3f, true };
	edge.clear(mask);
	CHECK_EQ((int)after.back(), 0);
	const int sides[] = { 16, BladeShade::CELLS, GrassDetail::PATCH_CELLS };
	for (int side : sides) {
		const int chunks = ((w + side - 1) / side) * ((h + side - 1) / side);
		for (int key = 0; key < chunks; ++key)
			CHECK_EQ(footprintChanged(mask, before.data(), key, side), key == chunks - 1);
		CHECK(!footprintChanged(mask, after.data(), chunks - 1, side));
	}
}

TEST(foliage_road_clears_a_capsule)
{
	std::vector<unsigned char> cells(30 * 30, 200);
	Grid g = { &cells[0], 30, 30, 10.0f, 0.0f, 0.0f, 1 };
	clearCapsule(g, 50.0f, 50.0f, 250.0f, 50.0f, 15.0f);
	CHECK_EQ((int)cells[5 * 30 + 15], 0);		// on the line
	CHECK_EQ((int)cells[6 * 30 + 15], 0);		// 15 off it, on the radius
	CHECK_EQ((int)cells[7 * 30 + 15], 200);	// 25 off it
	CHECK_EQ((int)cells[5 * 30 + 27], 200);	// past the far end
	clearCapsule(g, 150.0f, 200.0f, 150.0f, 200.0f, 12.0f);	// a circle
	CHECK_EQ((int)cells[19 * 30 + 14], 0);
	CHECK_EQ((int)cells[19 * 30 + 16], 200);
}

TEST(foliage_sway_type_is_one_of_the_ten_and_walks_with_the_wind)
{
	const float dirs[][2] = { { 1.0f, 0.0f }, { 0.0f, -1.0f }, { 0.6f, 0.8f }, { -0.707f, 0.707f } };
	for (int d = 0; d < 4; ++d)
	{
		int seen[SWAY_TYPES + 2] = { 0 };
		for (int i = -500; i < 500; ++i)
		{
			const float px = i * 7.3f, py = i * -3.1f + 40.0f;
			const int t = swayType(px, py, dirs[d][0], dirs[d][1], 200.0f);
			CHECK(t >= 1 && t <= SWAY_TYPES);
			if (t >= 1 && t <= SWAY_TYPES)
				++seen[t];
		}
		for (int t = 1; t <= SWAY_TYPES; ++t)
			CHECK(seen[t] > 0);
	}
	// one band, a twentieth of a wave downwind, is the next type
	CHECK_EQ(swayType(25.0f, 0.0f, 1.0f, 0.0f, 200.0f), 2);
	CHECK_EQ(swayType(45.0f, 0.0f, 1.0f, 0.0f, 200.0f), 3);
	CHECK_EQ(swayType(-5.0f, 0.0f, 1.0f, 0.0f, 200.0f), 10);
}

namespace {

int countPiece(Piece piece, const unsigned char cell[CELL_BYTES])
{
	int n = 0;
	for (int y = 0; y < 100; ++y)
		for (int x = 0; x < 100; ++x)
			n += piecePresent(x, y, piece, cell) ? 1 : 0;
	return n;
}

}

TEST(foliage_boulders_rest_at_cliff_feet_and_never_on_the_face)
{
	const unsigned char open[CELL_BYTES] = { 255, 255, 255, 0 };
	const unsigned char cliff[CELL_BYTES] = { 0, 0, 0, CF_CLIFF };
	const unsigned char ledge[CELL_BYTES] = { 0, 0, 0, CF_CLIFF | CF_LEDGE };
	const unsigned char foot[CELL_BYTES] = { 0, 0, 0, CF_CLIFF_FOOT };
	const unsigned char grassyFoot[CELL_BYTES] = { 255, 0, 90, CF_CLIFF_FOOT };
	const unsigned char bare[CELL_BYTES] = { 0, 0, 0, 0 };
	CHECK_EQ(countPiece(PIECE_BOULDER, open), 0);
	CHECK_EQ(countPiece(PIECE_BOULDER, cliff), 0);
	CHECK_EQ(countPiece(PIECE_BOULDER, ledge), 0);
	const int boulders = countPiece(PIECE_BOULDER, foot);
	CHECK(boulders > 550 && boulders < 1300);	// 9% of 10000, in clusters
	// clustered: the boulders of a 3 by 3 block all fall in the blocks that hold some
	int inQuietBlocks = 0;
	for (int y = 0; y < 100; ++y)
		for (int x = 0; x < 100; ++x)
			if (!boulderBlock(x, y) && piecePresent(x, y, PIECE_BOULDER, foot))
				++inQuietBlocks;
	CHECK_EQ(inQuietBlocks, 0);
	CHECK_EQ(countPiece(PIECE_STONE, cliff), 0);		// a steep face holds nothing
	CHECK(countPiece(PIECE_STONE, ledge) > 150);		// a gentle one the odd small stone
	CHECK_EQ(countPiece(PIECE_PEBBLES, cliff), 0);
	CHECK_EQ(countPiece(PIECE_SHRUB, cliff), 0);
	CHECK_EQ(countPiece(PIECE_SHRUB, foot), 0);			// nothing grows on bare rock
	CHECK(countPiece(PIECE_SHRUB, grassyFoot) > countPiece(PIECE_SHRUB, open));
	CHECK_EQ(countPiece(PIECE_STONE, bare), 0);
	CHECK(countPiece(PIECE_STONE, foot) > 2500);
	CHECK(countPiece(PIECE_STONE, foot) > countPiece(PIECE_STONE, open) * 5);	// few on open ground
	for (int p = 0; p < PIECE_KINDS; ++p)
		if (p != PIECE_TUFT)
			CHECK_EQ(countPiece((Piece)p, bare), 0);
}

TEST(foliage_shrubs_gather_where_grass_meets_bare_ground)
{
	const unsigned char field[CELL_BYTES] = { 255, 0, 90, 0 };
	const unsigned char edge[CELL_BYTES] = { 255, 0, 90, CF_EDGE };
	const int inField = countPiece(PIECE_SHRUB, field), atEdge = countPiece(PIECE_SHRUB, edge);
	CHECK(inField > 15 && inField < 140); // below 1.4%, with breaks between patches
	CHECK(atEdge > 900 && atEdge < 3200);
	const unsigned char ridge[CELL_BYTES] = { 255, 0, 90, 0, 0, KIND_HUG };
	CHECK(countPiece(PIECE_SHRUB, ridge) > atEdge);
	const unsigned char steep[CELL_BYTES] = { 255, 0, 90, CF_STEEP, 4 };
	CHECK_EQ(countPiece(PIECE_SHRUB, steep), 0);
	CHECK(atEdge > inField * 3);
	CHECK(countPiece(PIECE_TWIGS, edge) > countPiece(PIECE_TWIGS, field));
	CHECK(countPiece(PIECE_TWIGS, edge) < 250);	// 1.8%: a few, not a carpet
	CHECK_EQ(countPiece(PIECE_PEBBLES, field), 0);	// no gravel on the lawn
	// a green field's bushes are green, even at its edge; dirt and sand get the dry scrub
	const unsigned char dirtyGrass[CELL_BYTES] = { 180, 110, 90, CF_EDGE };
	const unsigned char desertEdge[CELL_BYTES] = { 0, 90, 0, CF_EDGE };
	const unsigned char desert[CELL_BYTES] = { 0, 90, 0, 0 };
	const unsigned char rock[CELL_BYTES] = { 0, 255, 0, CF_EDGE };
	int scrubGreen = 0, scrubDry = 0;
	for (int y = 0; y < 40; ++y)
		for (int x = 0; x < 40; ++x)
		{
			scrubGreen += ShrubSite(x,y,edge).dry(false) ? 1 : 0;
			scrubDry += ShrubSite(x,y,dirtyGrass).dry(true) ? 1 : 0;
		}
	CHECK(scrubGreen < 1600 / 4);
	CHECK(scrubDry > 1600 / 2);
	CHECK(countPiece(PIECE_SHRUB, desertEdge) > countPiece(PIECE_SHRUB, desert));
	CHECK(countPiece(PIECE_SHRUB, desert) > 0);
	CHECK_EQ(countPiece(PIECE_SHRUB, rock), 0);	// bare rock grows nothing
	for (int y = 0; y < 30; ++y)
		for (int x = 0; x < 30; ++x)
		{
			const ShrubSite site(x,y,edge);
			CHECK(piecePresent(x,y,PIECE_SHRUB,edge) == (site.pick(0) < site.chance()));
			CHECK(site.wx > x*10.f && site.wx < (x+1)*10.f);
			CHECK(site.wy > y*10.f && site.wy < (y+1)*10.f);
			CHECK(site.radius() > 2.5f && site.radius() < 8.f);
		}
	CHECK(pieceThins(PIECE_TUFT) && pieceThins(PIECE_TWIGS) && pieceThins(PIECE_PEBBLES));
	CHECK(!pieceThins(PIECE_SHRUB) && !pieceThins(PIECE_STONE) && !pieceThins(PIECE_BOULDER));
}

TEST(foliage_bare_ground_and_rock_follow_the_class)
{
	CHECK_EQ((int)bareByName("SwissRockyPath", BARE_NONE), (int)BARE_ROCKY);
	CHECK_EQ((int)bareByName("TEEuropeMud", BARE_NONE), (int)BARE_DIRT);
	CHECK_EQ((int)bareByName("AlpineSnow01", BARE_NONE), (int)BARE_SNOW);
	CHECK_EQ((int)bareByName("Whatever", BARE_DIRT), (int)BARE_DIRT);
	CHECK((int)stoneDensity(BARE_ROCKY) > (int)stoneDensity(BARE_DIRT));
	CHECK((int)stoneDensity(BARE_DIRT) > (int)stoneDensity(BARE_SNOW));
	CHECK_EQ((int)stoneDensity(BARE_PAVED), 0);
	CHECK_EQ((int)stoneDensity(BARE_NONE), 0);
	CHECK((int)twigDensity(255, BARE_NONE) > 0);
	CHECK((int)twigDensity(0, BARE_DIRT) > 0);
	CHECK_EQ((int)twigDensity(0, BARE_DESERT), 0);
	CHECK_EQ((int)rockOf(BARE_DESERT, "TDesert1"), (int)ROCK_SANDSTONE);
	CHECK_EQ((int)rockOf(BARE_ROCKY, "SwissCliff"), (int)ROCK_GRANITE);
	CHECK_EQ((int)rockOf(BARE_ROCKY, "LavaRock"), (int)ROCK_BASALT);
	CHECK_EQ(rockCell(ROCK_GRANITE), (int)ATLAS_GRANITE);
	CHECK_EQ(rockCell(ROCK_SANDSTONE), (int)ATLAS_SANDSTONE);
	CHECK_EQ(rockCell(ROCK_BASALT), (int)ATLAS_BASALT);
}

TEST(foliage_rock_mesh_is_closed_and_low)
{
	const int (*faces)[3] = rockFaces();
	// every edge of a closed mesh is shared by exactly two faces: 30 of them
	int edges[ROCK_CORNERS][ROCK_CORNERS] = { { 0 } };
	for (int f = 0; f < ROCK_FACES; ++f)
		for (int e = 0; e < 3; ++e)
		{
			const int a = faces[f][e], b = faces[f][(e + 1) % 3];
			CHECK(a >= 0 && a < ROCK_CORNERS && b >= 0 && b < ROCK_CORNERS && a != b);
			++edges[a < b ? a : b][a < b ? b : a];
		}
	int distinct = 0;
	for (int a = 0; a < ROCK_CORNERS; ++a)
		for (int b = a + 1; b < ROCK_CORNERS; ++b)
			if (edges[a][b])
			{
				CHECK_EQ(edges[a][b], 2);
				++distinct;
			}
	CHECK_EQ(distinct, 30);
	for (int v = 0; v < ROCK_VARIANTS; ++v)
	{
		float c[ROCK_CORNERS][3], d[ROCK_CORNERS][3];
		rockCorners(v, c);
		rockCorners(v, d);
		bool differs = false;
		float other[ROCK_CORNERS][3];
		rockCorners(v + 1, other);
		for (int i = 0; i < ROCK_CORNERS; ++i)
		{
			const float r = sqrtf(c[i][0] * c[i][0] + c[i][1] * c[i][1]);
			CHECK(r <= ROCK_MAX_RADIUS + 0.001f);
			CHECK(c[i][2] <= (ROCK_MAX_RADIUS + 0.001f) * ROCK_FLATTEN
				&& c[i][2] >= -(ROCK_MAX_RADIUS + 0.001f) * ROCK_FLATTEN * ROCK_BELOW);
			CHECK(c[i][0] == d[i][0] && c[i][1] == d[i][1] && c[i][2] == d[i][2]);	// a fixed hash
			differs = differs || other[i][0] != c[i][0];
		}
		CHECK(differs);
		// a detailed rock's edge splits at one point whichever face asks: no crack
		for (int f = 0; f < ROCK_FACES; ++f)
			for (int e = 0; e < 3; ++e)
			{
				const int a = faces[f][e], b = faces[f][(e + 1) % 3];
				float ab[3], ba[3];
				rockMidpoint(v, a, b, c, ab);
				rockMidpoint(v, b, a, c, ba);
				CHECK(ab[0] == ba[0] && ab[1] == ba[1] && ab[2] == ba[2]);
				const float m = sqrtf(ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2]);
				CHECK(m < ROCK_MAX_RADIUS * 1.3f);
			}
	}
}

TEST(foliage_a_grove_has_a_thicket_and_a_lone_tree_a_fern)
{
	const unsigned char field[CELL_BYTES] = { 255, 0, 90, 0, 0 };
	const unsigned char lone[CELL_BYTES] = { 255, 0, 90, 0, 1 };
	const unsigned char edgeOfGrove[CELL_BYTES] = { 255, 0, 90, 0, 2 };
	const unsigned char grove[CELL_BYTES] = { 255, 0, 90, 0, 5 };
	const unsigned char cliffUnderTrees[CELL_BYTES] = { 0, 0, 0, CF_CLIFF, 5 };
	const Piece floor[] = { PIECE_LITTER, PIECE_FERN, PIECE_WINTERGREEN, PIECE_LOG, PIECE_STUMP };
	for (size_t i = 0; i < sizeof(floor) / sizeof(floor[0]); ++i)
	{
		CHECK_EQ(countPiece(floor[i], field), 0);					// no trees, no floor
		CHECK_EQ(countPiece(floor[i], cliffUnderTrees), 0);	// and nothing on a cliff
	}
	CHECK_EQ(countPiece(PIECE_LITTER, lone), 0);				// no rust spot round a lone trunk
	CHECK_EQ(countPiece(PIECE_LITTER, edgeOfGrove), 0);	// litter only under a real canopy
	CHECK(countPiece(PIECE_FERN, lone) > 0);
	CHECK_EQ(countPiece(PIECE_LOG, lone), 0);
	CHECK(countPiece(PIECE_LITTER, grove) > 3000);
	CHECK(countPiece(PIECE_FERN, grove) > countPiece(PIECE_FERN, lone));
	CHECK(countPiece(PIECE_WINTERGREEN, edgeOfGrove) > countPiece(PIECE_WINTERGREEN, grove));	// wintergreen at the edge
	CHECK(countPiece(PIECE_LOG, grove) > 0);
	CHECK(countPiece(PIECE_SHRUB, grove) > countPiece(PIECE_SHRUB, field));
	CHECK((int)groveGrass(grove) < (int)groveGrass(edgeOfGrove));	// the tall grass thins under the canopy
	CHECK_EQ((int)groveGrass(field), 255);
	CHECK(pieceThins(PIECE_LITTER) && pieceThins(PIECE_FERN));
	CHECK(!pieceThins(PIECE_WINTERGREEN) && !pieceThins(PIECE_LOG) && !pieceThins(PIECE_STUMP));
	// a grove's bushes are green even on dry ground
	const unsigned char dryGrove[CELL_BYTES] = { 60, 110, 60, 0, 4 };
	int dry = 0;
	for (int y = 0; y < 30; ++y)
		for (int x = 0; x < 30; ++x)
			dry += ShrubSite(x,y,dryGrove).dry(true) ? 1 : 0;
	CHECK(dry < 900 / 3);
	CHECK(coniferName("PTPine01") && coniferName("SnowFirTree") && !coniferName("PTOak01"));
	// open white snow keeps its floor bare: nothing of a grove's floor, and no bush, even at a cliff's
	// foot (Winter Wolf); patchy snow among grass under trees, as on Alpine, keeps its undergrowth
	const unsigned char whiteSnow[CELL_BYTES] = { 120, 25, 40, CF_CLIFF_FOOT | CF_EDGE, 5, BARE_SNOW, 225 };
	const unsigned char patchySnow[CELL_BYTES] = { 120, 25, 40, CF_CLIFF_FOOT | CF_EDGE, 5, BARE_SNOW, 150 };
	const Piece undergrowth[] = { PIECE_SHRUB, PIECE_LITTER, PIECE_FERN, PIECE_WINTERGREEN, PIECE_LOG, PIECE_STUMP };
	for (size_t i = 0; i < sizeof(undergrowth) / sizeof(undergrowth[0]); ++i)
	{
		CHECK_EQ(countPiece(undergrowth[i], whiteSnow), 0);
		CHECK(countPiece(undergrowth[i], patchySnow) > 0);
	}
	CHECK(countPiece(PIECE_STONE, whiteSnow) > 0);
	CHECK(whiteGround(whiteSnow) && !whiteGround(patchySnow));
}

TEST(foliage_shrub_detail_preserves_the_body_and_sits_on_sloped_ground)
{
	using GrassArt::Vec;
	struct Mesh {
		std::vector<Vec> vertices;
		std::vector<unsigned> indices;
		void point(Vec p, int, float u, float v, Vec, float bend, float)
		{
			CHECK(u >= 0 && u <= 1 && v >= 0 && v <= 1);
			CHECK(bend >= 0);
			vertices.push_back(p);
		}
		void quad(unsigned a,unsigned b,unsigned c,unsigned d)
		{
			indices.insert(indices.end(),{a,b,c,a,c,d});
		}
	};
	const unsigned char grove[CELL_BYTES] = { 255, 0, 90, CF_EDGE, 3 };
	for (int i=0; i<32; ++i) {
		const ShrubSite site(i-10,7,grove);
		auto ground=[](float x,float y) { return x*.16f+y*.1f; };
		Mesh body,leaves;
		std::vector<unsigned> starts;
		ShrubArt::grow(body,leaves,starts,site,Vec{site.wx,site.wy,0},i%2,ground);
		const int shoots = int(body.vertices.size())/ShrubArt::bodyVertices;
		CHECK(shoots >= 5 && shoots <= ShrubArt::maxShoots);
		CHECK_EQ(int(body.indices.size()),shoots*ShrubArt::bodyIndices);
		for (unsigned n : body.indices) CHECK(n < body.vertices.size());
		for (int n=0; n<shoots; ++n) {
			const Vec &root = body.vertices[n*ShrubArt::bodyVertices+1];
			CHECK(fabsf(root.z-ground(root.x,root.y)+.22f)<.001f);
		}
		CHECK_EQ(int(starts.size()),shoots*8);
		CHECK_EQ(leaves.vertices.size(),starts.size()*ShrubArt::leafVertices);
		std::sort(starts.begin(),starts.end());
		for (unsigned n=0; n<starts.size(); ++n) CHECK_EQ(starts[n],n*ShrubArt::leafVertices);
	}
	std::vector<unsigned> leaf(256*256);
	ShrubArt::bakeLeaf(leaf.data(),256);
	CHECK_EQ(leaf.front() >> 24,0u);
	CHECK_EQ(leaf[128*256+128] >> 24,255u);
	CHECK_EQ(leaf[128*256+255] >> 24,0u);
}

TEST(foliage_leaf_patterns_keep_their_edges_and_pigment_in_a_strided_atlas)
{
	using namespace ShrubArt;
	constexpr int guard=16, stride=leafSide+3;
	std::vector<unsigned> pixels(stride*leafSide,0x12345678u);
	std::vector<unsigned> previous;
	for (Pattern p : {Pattern::Broad,Pattern::Needle,Pattern::Pinna,Pattern::Veined,Pattern::Fibre}) {
		bakeLeaf(pixels.data(),stride,p,guard);
		CHECK(pixels!=previous);
		previous=pixels;
		bakeLeaf(pixels.data(),stride,p,guard);
		CHECK(pixels==previous);
		int solid=0,low=255,high=0;
		for (int y=0;y<leafSide;++y) {
			for (int x=0;x<leafSide;++x) {
				const unsigned pixel=pixels[y*stride+x];
				if (!(pixel>>24)) continue;
				if (cutout(p)) CHECK(x>=guard && x<leafSide-guard && y>=guard && y<leafSide-guard);
				++solid;
				low=(std::min)(low,int(pixel>>8&255));
				high=(std::max)(high,int(pixel>>8&255));
			}
			for (int x=leafSide;x<stride;++x) CHECK_EQ(pixels[y*stride+x],0x12345678u);
		}
		CHECK(cutout(p) ? solid>15000 && solid<40000 : solid==leafSide*leafSide);
		CHECK(high-low>40);
	}
}

TEST(foliage_legacy_preview_bush_dome_is_open_only_underneath)
{
	const int (*faces)[3] = bushFaces();
	int edges[BUSH_CORNERS][BUSH_CORNERS] = { { 0 } };
	for (int f = 0; f < BUSH_FACES; ++f)
		for (int e = 0; e < 3; ++e)
		{
			const int a = faces[f][e], b = faces[f][(e + 1) % 3];
			CHECK(a >= 0 && a < BUSH_CORNERS && b >= 0 && b < BUSH_CORNERS && a != b);
			++edges[a < b ? a : b][a < b ? b : a];
		}
	int rim = 0;
	for (int a = 0; a < BUSH_CORNERS; ++a)
		for (int b = a + 1; b < BUSH_CORNERS; ++b)
			if (edges[a][b] == 1)
			{
				CHECK(a < BUSH_RING && b < BUSH_RING);	// only the ring on the ground is open
				++rim;
			}
			else if (edges[a][b] != 0)
				CHECK_EQ(edges[a][b], 2);
	CHECK_EQ(rim, BUSH_RING);
	for (int v = 0; v < BUSH_VARIANTS; ++v)
	{
		float c[BUSH_CORNERS][3];
		bushCorners(v, c);
		for (int i = 0; i < BUSH_RING; ++i)
		{
			CHECK(c[i][2] == 0.0f);
			CHECK(c[BUSH_RING * 2 + i][2] > c[BUSH_RING + i][2]);	// rings climb toward the crown
			CHECK(c[BUSH_TOP][2] > c[BUSH_RING * 2 + i][2]);
		}
		for (int i = 0; i < BUSH_CORNERS; ++i)
			CHECK(sqrtf(c[i][0] * c[i][0] + c[i][1] * c[i][1]) <= 1.16f);
	}
}

TEST(foliage_dry_grass_and_snow_shrubs_stay_off_playable_ground)
{
	// grass, stones, twigs, flags, canopy, kind
	const unsigned char desertOpen[CELL_BYTES] = { 0, 90, 0, ROCK_SANDSTONE, 0, BARE_DESERT };
	const unsigned char desertBorder[CELL_BYTES] = { 0, 90, 0, ROCK_SANDSTONE, 0, BARE_DESERT | KIND_BORDER };
	const unsigned char desertCliff[CELL_BYTES] = { 0, 0, 0, ROCK_SANDSTONE | CF_CLIFF, 0, BARE_ROCKY };
	const unsigned char snowHug[CELL_BYTES] = { 0, 25, 0, ROCK_GRANITE, 0, BARE_SNOW | KIND_HUG };
	const unsigned char snowBorder[CELL_BYTES] = { 0, 25, 0, ROCK_GRANITE, 0, BARE_SNOW | KIND_BORDER };
	const unsigned char snowCliff[CELL_BYTES] = { 0, 25, 0, ROCK_GRANITE | CF_CLIFF, 0, BARE_SNOW };
	const unsigned char snowOpen[CELL_BYTES] = { 0, 25, 0, ROCK_GRANITE, 0, BARE_SNOW };
	const unsigned char grassBorder[CELL_BYTES] = { 255, 0, 90, 0, 0, BARE_NONE | KIND_BORDER };
	CHECK_EQ(countPiece(PIECE_DRY_GRASS, desertOpen), 0);
	CHECK_EQ(countPiece(PIECE_SNOW_SHRUB, snowOpen), 0);
	CHECK_EQ(countPiece(PIECE_SNOW_SHRUB, grassBorder), 0);
	CHECK_EQ(countPiece(PIECE_SNOW_SHRUB, snowCliff), countPiece(PIECE_SNOW_SHRUB, snowBorder));
	CHECK_EQ(pieceSlot(PIECE_SNOW_SHRUB), MAX_TUFTS_PER_CELL + 12); // preserve the former snow sites
	CHECK(countPiece(PIECE_DRY_GRASS, desertBorder) > 0);
	CHECK(countPiece(PIECE_DRY_GRASS, desertCliff) > 0);	// sandstone rock counts as dry
	CHECK_EQ(countPiece(PIECE_SNOW_SHRUB, snowHug), 0);	// the lane beside a cliff is open ground
	CHECK(countPiece(PIECE_SNOW_SHRUB, snowBorder) > countPiece(PIECE_DRY_GRASS, desertBorder));	// clumps, not loose groups
	CHECK(pieceFar(PIECE_SNOW_SHRUB) && pieceFar(PIECE_DRY_GRASS) && !pieceFar(PIECE_BOULDER));
	// every upright piece casts into the sun's map, no flat card does
	CHECK_EQ((int)pieceGroup(PIECE_SNOW_SHRUB), (int)GROUP_FAR);
	CHECK_EQ((int)pieceGroup(PIECE_SHRUB), (int)GROUP_FIXED);
	CHECK_EQ((int)pieceGroup(PIECE_BOULDER), (int)GROUP_FIXED);
	CHECK_EQ((int)pieceGroup(PIECE_LOG), (int)GROUP_FIXED_FLAT);
	CHECK_EQ((int)pieceGroup(PIECE_TUFT), (int)GROUP_THIN);
	CHECK_EQ((int)pieceGroup(PIECE_FERN), (int)GROUP_THIN);
	CHECK_EQ((int)pieceGroup(PIECE_LITTER), (int)GROUP_THIN_FLAT);
	CHECK_EQ((int)pieceGroup(PIECE_PEBBLES), (int)GROUP_THIN_FLAT);
	CHECK_EQ((int)pieceGroup(PIECE_TWIGS), (int)GROUP_THIN_FLAT);
	CHECK_EQ(countPiece(PIECE_SNOW_SHRUB, desertBorder), 0);
	CHECK_EQ(countPiece(PIECE_DRY_GRASS, snowHug), 0);
	CHECK_EQ(countPiece(PIECE_DRY_GRASS, grassBorder), 0);
	CHECK(!pieceThins(PIECE_DRY_GRASS) && !pieceThins(PIECE_SNOW_SHRUB));
}

TEST(foliage_clumps_are_low_broad_and_rooted)
{
	for (Piece piece : { PIECE_DRY_GRASS, PIECE_WINTERGREEN, PIECE_SNOW_SHRUB })
	for (int v = 0; v < (piece == PIECE_SNOW_SHRUB ? SNOW_SHRUB_VARIANTS : CLUMP_VARIANTS); ++v)
	{
		TreeMesh m;
		const float height = piece == PIECE_SNOW_SHRUB ? SNOW_SHRUB_HEIGHT :
			(piece == PIECE_DRY_GRASS ? DRY_GRASS_HEIGHT : WINTERGREEN_HEIGHT);
		if (piece == PIECE_SNOW_SHRUB)
			snowShrubMesh(v, m);
		else
			clumpMesh(piece, v, m);
		const int faces = (int)m.indices.size() / 3;
		CHECK_EQ((int)m.indices.size() % 3, 0);
		CHECK(faces > 0 && faces <= 32);
		for (size_t i = 0; i < m.indices.size(); ++i)
			CHECK(m.indices[i] < m.vertices.size());
		float top = -1.0f, low = 1.0f;
		for (size_t i = 0; i < m.vertices.size(); ++i)
		{
			const TreeVertex &t = m.vertices[i];
			if (t.z > top) top = t.z;
			if (t.z < low) low = t.z;
			CHECK(t.u >= 0.0f && t.u <= 1.0f && t.v >= 0.0f && t.v <= 1.0f);
			if (piece == PIECE_SNOW_SHRUB)
				CHECK(t.cell == ATLAS_NEEDLE_TIP || t.cell == ATLAS_NEEDLE_SPRAY);
			else if (piece == PIECE_DRY_GRASS)
				CHECK(t.cell == ATLAS_DRY_SHORT || t.cell == ATLAS_DRY_TALL);
			else
				CHECK_EQ(t.cell, ATLAS_SHRUB_BERRY);
			CHECK(fabsf(t.nx * t.nx + t.ny * t.ny + t.nz * t.nz - 1.0f) < 0.01f);
		}
		CHECK_NEAR(low, 0.f, 1e-5f);
		CHECK_NEAR(top, 1.f, 1e-5f); // the height used for cinematic occlusion
		CHECK(height * 1.25f < 13.f);
		float left = 0, right = 0, back = 0, front = 0;
		for (const auto &t : m.vertices)
		{
			left = std::min(left, t.x);
			right = std::max(right, t.x);
			back = std::min(back, t.y);
			front = std::max(front, t.y);
			CHECK(sqrtf(t.x*t.x + t.y*t.y) * height * 1.25f < 16.f);
		}
		CHECK(right - left > 1.5f * top && front - back > 1.5f * top);
	}
}

TEST(foliage_screen_draws_every_piece_written_and_the_sun_every_upright_one)
{
	// group sizes with empty groups in every position, as chunks have them
	const int layouts[][PIECE_GROUPS] = {
		{ 0, 5, 2, 40, 30 }, { 3, 0, 0, 12, 0 }, { 0, 0, 0, 0, 7 }, { 2, 9, 0, 0, 4 }, { 0, 6, 1, 0, 0 },
		{ 4, 0, 3, 8, 0 }, { 0, 0, 0, 0, 0 }, { 1, 1, 1, 1, 1 }
	};
	for (size_t l = 0; l < sizeof(layouts) / sizeof(layouts[0]); ++l)
	{
		const int *groups = layouts[l];
		const int total = groupStart(groups, PIECE_GROUPS);
		// the screen at full share: every piece once
		std::vector<int> drawn(total, 0);
		PieceRange screen[2];
		screenRanges(groups, groups[GROUP_THIN], groups[GROUP_THIN_FLAT], screen);
		CHECK_EQ(screen[0].count, total);
		CHECK_EQ(screen[1].count, 0);
		for (int r = 0; r < 2; ++r)
			for (int i = screen[r].first; i < screen[r].first + screen[r].count; ++i)
			{
				CHECK(i >= 0 && i < total);
				if (i >= 0 && i < total)
					++drawn[i];
			}
		for (int i = 0; i < total; ++i)
			CHECK_EQ(drawn[i], 1);
		// the bushes and rocks (GROUP_FIXED) are drawn whatever the thinning
		screenRanges(groups, 0, 0, screen);
		CHECK(screen[0].count >= groupStart(groups, GROUP_THIN));
		// the sun: every upright piece the screen drew, no flat one
		PieceRange sun[2];
		casterRanges(groups, groups[GROUP_THIN], sun);
		if (!groups[GROUP_FIXED_FLAT])
			CHECK_EQ(sun[1].count, 0);
		std::vector<int> cast(total, 0);
		for (int r = 0; r < 2; ++r)
			for (int i = sun[r].first; i < sun[r].first + sun[r].count; ++i)
				if (i >= 0 && i < total)
					++cast[i];
		for (int g = 0; g < PIECE_GROUPS; ++g)
		{
			const bool flat = g == GROUP_FIXED_FLAT || g == GROUP_THIN_FLAT;
			for (int i = groupStart(groups, g); i < groupStart(groups, g + 1); ++i)
				CHECK_EQ(cast[i], flat ? 0 : 1);
		}
		// Even with every optional card dropped, both passes retain all shrubs.
		casterRanges(groups, 0, sun);
		CHECK_EQ(sun[0].count,groups[GROUP_FAR]+groups[GROUP_FIXED]);
		CHECK_EQ(sun[1].count,0);
	}
}

TEST(foliage_batching_skips_thinned_and_noncasting_pieces)
{
	const int groups[PIECE_GROUPS] = { 1, 6, 2, 8, 4 };
	PieceRange ranges[2];
	screenRanges(groups, 3, 2, ranges);
	CHECK_EQ(ranges[0].count, 12);
	CHECK_EQ(ranges[1].first, 17);
	CHECK_EQ(ranges[1].count, 2);
	casterRanges(groups, 3, ranges);
	CHECK_EQ(ranges[0].count, 7);
	CHECK_EQ(ranges[1].first, 9);
	CHECK_EQ(ranges[1].count, 3);
}

TEST(foliage_clear_zeroes_every_byte_of_a_cell)
{
	std::vector<unsigned char> cells(10 * 10 * CELL_BYTES, 0);
	cells[(5 * 10 + 5) * CELL_BYTES + BYTE_FLAGS] = CF_CLIFF;		// a boulder cell with no grass
	cells[(5 * 10 + 6) * CELL_BYTES + BYTE_STONES] = 90;
	Grid g = { &cells[0], 10, 10, 10.0f, 0.0f, 0.0f, CELL_BYTES };
	CHECK_EQ(clearCapsule(g, 60.0f, 55.0f, 60.0f, 55.0f, 6.0f), 2);
	for (size_t i = 0; i < cells.size(); ++i)
		CHECK_EQ((int)cells[i], 0);
}
