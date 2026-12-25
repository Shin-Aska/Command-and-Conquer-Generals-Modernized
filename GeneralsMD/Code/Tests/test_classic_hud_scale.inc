// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameClient/UnifiedCommandLayout.h"
#include "GameClient/UnifiedPromotions.h"

TEST(classic_hud_scale_round_trips_auto_and_percentages_and_reads_legacy_steps)
{
	const OptionDef *scale = findOptionDef( "HudScale" );
	CHECK( scale != NULL );
	if( !scale )
		return;
	GlobalData *saved = TheWritableGlobalData;
	TheWritableGlobalData = NEW GlobalData;
	UserPreferences prefs;
	loadOptionsFromPreferences( prefs );
	CHECK_EQ( scale->get(), 0 );
	CHECK_EQ( optionDefaultValue( *scale ), 0 );
	CHECK_EQ( scale->lo, 0 );
	CHECK_EQ( scale->hi, 37 );
	Int automatic = -1;
	CHECK( parseOptionText( *scale, "Auto", &automatic ) );
	CHECK_EQ( automatic, 0 );
	for( Int position = 0; position < HUD_SCALE_COUNT; ++position )
	{
		const Int percent = position == 0 ? 0 : 15 + 5 * position;
		CHECK_EQ( hudScalePercent( position ), position ? percent : 100 );
		CHECK_EQ( hudScalePosition( percent ), position );
		AsciiString expected;
		expected.format( "%d", percent );
		Int parsed = -1;
		CHECK( parseOptionText( *scale, expected.str(), &parsed ) );
		CHECK_EQ( parsed, position );
		scale->set( position );
		saveOptionsToPreferences( prefs );
		CHECK_STR( prefs["HudScale"].str(), expected.str() );
		scale->set( position ? 0 : 1 );
		loadOptionsFromPreferences( prefs );
		CHECK_EQ( scale->get(), position );
	}
	for( Int step = 1; step <= 6; ++step )
	{
		prefs["HudScale"].format( "%d", step );
		loadOptionsFromPreferences( prefs );
		CHECK_EQ( hudScalePercent( scale->get() ), 70 + step * 5 );
		saveOptionsToPreferences( prefs );
		AsciiString expected;
		expected.format( "%d", 70 + step * 5 );
		CHECK_STR( prefs["HudScale"].str(), expected.str() );
	}
	for( const char *invalid : { "-5", "1", "15", "22", "205", "200x" } )
	{
		Int parsed = -1;
		CHECK( !parseOptionText( *scale, invalid, &parsed ) );
	}
	delete TheWritableGlobalData;
	TheWritableGlobalData = saved;
}

TEST(classic_hud_scale_keeps_input_art_and_gaps_in_one_viewport)
{
	using Layout = ClassicHudLayout;
	for( ICoord2D size : { ICoord2D{800,600}, ICoord2D{1280,720}, ICoord2D{1366,768},
		ICoord2D{1920,1080}, ICoord2D{2560,1440}, ICoord2D{3440,1440},
		ICoord2D{3840,2160}, ICoord2D{1280,1024}, ICoord2D{5120,1440} } )
	for( Int area : { HUD_WIDTH_FULL, HUD_WIDTH_16_9, HUD_WIDTH_21_9 } )
	for( Int placement : { HUD_PLACEMENT_CENTERED, HUD_PLACEMENT_SPLIT } )
	{
		const Layout automatic( size.x, size.y, placement, area );
		const IRegion2D limit = HudAreaForScreen( size.x, size.y, area );
		Int last = 0;
		for( Int step = 0; step < HUD_SCALE_COUNT; ++step )
		{
			const Layout scaled( size.x, size.y, placement, area, {800,600}, step );
			const Int requested = (automatic.viewport.h * hudScalePercent( step ) + 50) / 100;
			CHECK( scaled.viewport.h <= requested );
			CHECK( scaled.viewport.h >= last );
			if( step > 0 )
				last = scaled.viewport.h;
			if( hudScalePercent( step ) <= 100 )
				CHECK_EQ( scaled.viewport.h, requested );
			CHECK_EQ( scaled.fittedPercent, (scaled.viewport.h * 100 + automatic.viewport.h / 2) / automatic.viewport.h );
			CHECK_EQ( scaled.viewport.y + scaled.viewport.h, size.y );
			CHECK( abs( scaled.viewport.w * 600 - scaled.viewport.h * 800 ) <= 600 );
			CHECK( scaled.frameAtRest( Layout::RADAR ).lo.x >= limit.lo.x );
			CHECK( scaled.frameAtRest( Layout::SELECTION ).hi.x <= limit.hi.x );
			CHECK( !automatic.isSplit() || scaled.isSplit() );
			const UIRect promotions = scaled.overlayViewport( TRUE );
			CHECK_EQ( promotions.y, 0 );
			CHECK( promotions.h * 434 / 600 <= scaled.viewport.y + scaled.scaleY( 434 ) );
			const UIRect shortcuts = scaled.overlayViewport( FALSE );
			CHECK( shortcuts.y >= 0 );
			CHECK_EQ( shortcuts.y + shortcuts.h * 429 / 600, scaled.viewport.y + scaled.scaleY( 429 ) );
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
}

TEST(classic_hud_scale_fits_the_requested_width_preserving_split_gaps)
{
	using Layout = ClassicHudLayout;
	const Int maximum = hudScalePosition( 200 );
	const Layout small( 800, 600, HUD_PLACEMENT_CENTERED, HUD_WIDTH_FULL, {800,600}, hudScalePosition( 20 ) );
	CHECK_EQ( small.viewport.w, 160 );
	CHECK_EQ( small.viewport.h, 120 );
	CHECK_EQ( small.overlayViewport( TRUE ).h, 540 );
	const Layout centered( 1920, 1080, HUD_PLACEMENT_CENTERED, HUD_WIDTH_FULL, {800,600}, maximum );
	CHECK_EQ( centered.fittedPercent, 133 );
	CHECK_EQ( centered.viewport.w, 1920 );
	const Layout split( 1920, 1080, HUD_PLACEMENT_SPLIT, HUD_WIDTH_FULL, {800,600}, maximum );
	CHECK_EQ( split.fittedPercent, 120 );
	CHECK( split.isSplit() );
	const Layout wide( 5120, 1440, HUD_PLACEMENT_SPLIT, HUD_WIDTH_FULL, {800,600}, maximum );
	CHECK_EQ( wide.fittedPercent, 200 );
	CHECK_EQ( wide.viewport.h, 2880 );
	const Layout restricted( 5120, 1440, HUD_PLACEMENT_SPLIT, HUD_WIDTH_16_9, {800,600}, maximum );
	CHECK_EQ( restricted.fittedPercent, 120 );
	const Layout sidebar( 1920, 1080, HUD_PLACEMENT_SPLIT, HUD_WIDTH_FULL, {800,600}, maximum, TRUE );
	CHECK_EQ( sidebar.fittedPercent, 100 );
	CHECK_EQ( sidebar.viewport.y, 0 );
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

TEST(unified_context_panels_cover_the_command_slots_and_leave_the_tools_clear)
{
	for( ICoord2D size : { ICoord2D{800,600}, ICoord2D{1280,720}, ICoord2D{1366,768},
		ICoord2D{1920,1080}, ICoord2D{3440,1440}, ICoord2D{3840,2160}, ICoord2D{5120,1440} } )
	for( Int width : { HUD_WIDTH_FULL, HUD_WIDTH_16_9, HUD_WIDTH_21_9 } )
	for( Int step = 0; step < HUD_SCALE_COUNT; ++step )
	{
		const ClassicHudLayout hud( size.x, size.y, HUD_PLACEMENT_UNIFIED, width, {800,600}, step );
		if( !hud.isUnified() )
			continue;
		const UnifiedCommandLayout pane( hud );
		const auto &r = pane.bounds;
		const auto origin = hud.frameAtRest( ClassicHudLayout::COMMANDS ).lo;
		// The seven-column painting and the nine-column overlay have these same edges.
		CHECK_EQ( r.lo.x, origin.x + hud.scaleX( 45 ) );
		CHECK_EQ( r.hi.x, origin.x + hud.scaleX( 431 ) );
		CHECK_EQ( r.lo.y, origin.y + hud.scaleY( 491 ) );
		CHECK_EQ( r.hi.y, origin.y + hud.scaleY( 593 ) );
		CHECK( r.lo.x >= origin.x + hud.scaleX( 10 ) + hud.scaleX( 32 ) );
		CHECK( r.lo.y > origin.y + hud.scaleY( 476 ) );

		for( const auto &box : { pane.cancel(), pane.building(), pane.remaining(), pane.progress(),
				pane.timer(), pane.timerProgress(), pane.sell(), pane.beaconDelete(), pane.beaconLabel(),
				pane.beaconEdit(), pane.beaconClear() } )
		{
			CHECK( box.width() > 0 && box.height() > 0 );
			CHECK( r.lo.x < box.lo.x && box.hi.x < r.hi.x && r.lo.y < box.lo.y && box.hi.y < r.hi.y );
		}
		CHECK( pane.cancel().hi.x < pane.building().lo.x );
		CHECK( pane.building().hi.x <= pane.remaining().lo.x );
		CHECK( pane.remaining().hi.y < pane.progress().lo.y );
		CHECK_EQ( pane.building().lo.x, pane.progress().lo.x );
		CHECK_EQ( pane.remaining().hi.x, pane.progress().hi.x );
		CHECK( pane.timer().hi.y < pane.timerProgress().lo.y );
		CHECK( pane.timerProgress().hi.x < pane.sell().lo.x );
		CHECK( pane.beaconDelete().hi.x < pane.beaconEdit().lo.x );
		CHECK( pane.beaconDelete().width() >= 20 && pane.beaconDelete().height() >= 14 );
		CHECK( pane.beaconClear().width() >= 18 && pane.beaconClear().height() >= 8 );
		CHECK( pane.beaconLabel().hi.y <= pane.beaconEdit().lo.y );
		CHECK( pane.beaconEdit().hi.x <= pane.beaconClear().lo.x );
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
