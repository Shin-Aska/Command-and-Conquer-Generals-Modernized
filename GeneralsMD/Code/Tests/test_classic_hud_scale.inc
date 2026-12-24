// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameClient/UnifiedPromotions.h"

TEST(classic_hud_scale_keeps_input_art_and_gaps_in_one_viewport)
{
	using Layout = ClassicHudLayout;
	for( ICoord2D size : { ICoord2D{1280,720}, ICoord2D{1920,1080}, ICoord2D{2560,1440},
		ICoord2D{3840,2160}, ICoord2D{1280,1024}, ICoord2D{5120,1440} } )
	for( Int area : { HUD_WIDTH_FULL, HUD_WIDTH_16_9, HUD_WIDTH_21_9 } )
	{
		const Layout automatic( size.x, size.y, HUD_PLACEMENT_CENTERED, area );
		for( Int step = 0; step < HUD_SCALE_COUNT; ++step )
		{
			const Layout scaled( size.x, size.y, HUD_PLACEMENT_SPLIT, area, {800,600}, step );
			CHECK( scaled.viewport.h <= automatic.viewport.h );
			CHECK( scaled.viewport.h >= MIN( automatic.viewport.h, 540 ) );
			CHECK_EQ( scaled.viewport.y + scaled.viewport.h, size.y );
			CHECK( abs( scaled.viewport.w * 600 - scaled.viewport.h * 800 ) <= 600 );
			const IRegion2D commands = scaled.panelAtRest( Layout::COMMANDS );
			CHECK_EQ( commands.width(), scaled.scaleX( 614 ) - scaled.scaleX( 182 ) );
			CHECK_EQ( scaled.panelForX( commands.hi.x - 1 ), Layout::COMMANDS );
			if( scaled.isSplit() )
			{
				CHECK( scaled.frameAtRest( Layout::RADAR ).hi.x < commands.lo.x );
				CHECK( scaled.frameAtRest( Layout::SELECTION ).lo.x > commands.hi.x );
			}
		}
	}
	CHECK_EQ( hudScalePercent( 0 ), 100 );
	CHECK_EQ( hudScalePercent( 1 ), 75 );
	CHECK_EQ( hudScalePercent( 6 ), 100 );
}

TEST(unified_hud_low_stage_shows_complete_headers_at_each_scale)
{
	using Layout = ClassicHudLayout;
	for( Int height : { 720, 1080, 1440, 2160 } )
	for( Int step = 0; step < HUD_SCALE_COUNT; ++step )
	{
		const Layout hud( height * 16 / 9, height, HUD_PLACEMENT_UNIFIED, HUD_WIDTH_FULL, {800,600}, step );
		const Int radar = hud.viewport.y + hud.unifiedDrop( Layout::RADAR );
		const Int bar = hud.viewport.y + hud.unifiedDrop( Layout::COMMANDS );
		CHECK( radar + hud.scaleY( 435 ) < height );
		CHECK( radar + hud.scaleY( 443 ) > height );
		CHECK( bar + hud.scaleY( 476 ) < height );
		CHECK( bar + hud.scaleY( 487 ) > height );
	}
}

TEST(unified_hud_clears_the_shortcut_frame_without_clipping_the_first_icon)
{
	using Layout = ClassicHudLayout;
	for( Int height : { 720, 1080, 1440, 2160 } )
	for( Int step = 0; step < HUD_SCALE_COUNT; ++step )
	{
		const Layout hud( height * 16 / 9, height, HUD_PLACEMENT_UNIFIED, HUD_WIDTH_FULL, {800,600}, step );
		const Int edge = hud.viewport.y + hud.scaleY( Layout::UNIFIED_SELECTION_TOP );
		const Int bottom = edge + hud.scaleY( 20 );
		const Int top = hud.scaleY( 48 );
		const Int lift = hud.unifiedTrayLift( top, bottom );
		CHECK( bottom - lift < edge );
		CHECK_EQ( hud.unifiedTrayLift( top - lift, bottom - lift ), 0 );
		CHECK_EQ( hud.unifiedTrayLift( 4, bottom ), 4 );
		CHECK_EQ( hud.unifiedTrayLift( top, edge - 12 ), 0 );
	}
}

TEST(unified_promotions_move_before_shrinking_and_clear_the_cash_display)
{
	using Layout = ClassicHudLayout;
	const Layout hud( 2560, 1080, HUD_PLACEMENT_UNIFIED, HUD_WIDTH_FULL );
	const auto small = hud.unifiedPromotionRect( { 1009, 180 }, 542, 598 );
	CHECK_EQ( small.lo.x, 1009 );
	CHECK_EQ( small.hi.y, hud.scaleY( Layout::UNIFIED_COMMANDS_TOP ) - hud.scaleY( 3 ) );
	CHECK_EQ( small.height(), 598 );
	const auto tall = hud.unifiedPromotionRect( { 1009, 58 }, 542, 804 );
	CHECK( tall.lo.y >= 0 && tall.hi.y < hud.scaleY( Layout::UNIFIED_COMMANDS_TOP ) );
	CHECK( tall.height() < 804 );
	CHECK( abs( tall.width() * 804 - tall.height() * 542 ) < 804 );
	CHECK( abs( tall.lo.x + tall.hi.x - 2560 ) <= 1 );
	const auto again = hud.unifiedPromotionRect( tall.lo, tall.width(), tall.height() );
	CHECK_EQ( tall.lo.x, again.lo.x );
	CHECK_EQ( tall.lo.y, again.lo.y );
	CHECK_EQ( tall.height(), again.height() );
}

TEST(unified_hud_preserves_native_wide_and_sidebar_layouts)
{
	ClassicHudLayout unified( 1920, 1080, HUD_PLACEMENT_UNIFIED, HUD_WIDTH_FULL );
	CHECK( unified.isSplit() && unified.isUnified() );
	ClassicHudLayout wide( 3440, 1440, HUD_PLACEMENT_UNIFIED, HUD_WIDTH_FULL, {1066,600} );
	CHECK( wide.isSplit() && !wide.isUnified() );
	unified.dockSidebar();
	CHECK( !unified.isSplit() && !unified.isUnified() );
	ClassicHudLayout small( 1024, 768, HUD_PLACEMENT_UNIFIED, HUD_WIDTH_FULL );
	CHECK( !small.isSplit() && !small.isUnified() );
}

TEST(unified_promotion_trees_share_button_bounds_at_every_hud_scale)
{
	using Layout = UnifiedPromotionLayout;
	for( ICoord2D size : { ICoord2D{1024, 576}, ICoord2D{1280, 720}, ICoord2D{1366, 768},
		ICoord2D{1920, 1080}, ICoord2D{3440, 1440}, ICoord2D{3840, 2160} } )
	for( Int step = 0; step < HUD_SCALE_COUNT; ++step )
	for( auto tree : { Layout::TIERS, Layout::BRANCHES, Layout::FIVE_RANKS } )
	{
		const ClassicHudLayout hud( size.x, size.y, HUD_PLACEMENT_UNIFIED, HUD_WIDTH_FULL, {800,600}, step );
		const Layout layout( hud, tree );
		const auto &bounds = layout.bounds;
		CHECK( bounds.lo.y > 0 && bounds.hi.y < hud.viewport.y + hud.scaleY( ClassicHudLayout::UNIFIED_COMMANDS_TOP ) );
		CHECK( bounds.lo.x > 0 && bounds.hi.x < size.x );
		CHECK( abs( bounds.lo.x + bounds.hi.x - size.x ) <= 2 );
		const IRegion2D close = layout.closeButton();
		CHECK( close.lo.x > 0 && close.lo.y > 0 && close.hi.x < bounds.width() );
		if( tree != Layout::FIVE_RANKS )
		{
			for( Int first = 0; first < Layout::COLUMNS; ++first )
			for( Int last = first; last < Layout::COLUMNS; ++last )
			{
				const auto left = layout.slot( first, 0, first, last );
				const auto right = layout.slot( last, 0, first, last );
				CHECK( abs( left.lo.x + right.hi.x - bounds.width() ) <= 1 );
				CHECK( layout.slot( last, 1, first, last ).lo.x == right.lo.x );
			}
		}
		for( Int row = 0; row < layout.rows(); ++row )
		for( Int column = 0; column < Layout::COLUMNS; ++column )
		{
			const IRegion2D slot = layout.slot( column, row );
			CHECK( slot.width() >= 39 && slot.height() >= 31 );
			CHECK( slot.lo.x > 0 && slot.hi.x < bounds.width() );
			CHECK( slot.lo.y > close.hi.y && slot.hi.y < bounds.height() );
			if( column > 0 )
				CHECK( layout.slot( column - 1, row ).hi.x < slot.lo.x );
			if( row > 0 )
				CHECK( layout.slot( column, row - 1 ).hi.y < slot.lo.y );
		}
	}
}
