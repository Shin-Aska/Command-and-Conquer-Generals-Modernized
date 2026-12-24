// Additional terms under GNU GPL section 7 apply: see LICENSE.md.
#pragma once

#include "Common/OptionsCatalog.h"
#include "GameClient/Display.h"

// ControlBar.wnd and its scheme share one bottom-aligned viewport. Widescreen
// versions of the stock bar extend the middle, keeping both end panels intact.
struct ClassicHudLayout
{
	enum Panel { RADAR, COMMANDS, SELECTION, PANEL_COUNT };
	enum { DESIGN_WIDTH = 800, DESIGN_HEIGHT = 600, RADAR_WIDTH = 182, SELECTION_WIDTH = 186 };
	enum { JOIN_OUTSET = 7, RIM_OUTSET = 4, MIN_PANEL_GAP = 26 };
	enum { GAP_SPACE = RIM_OUTSET + 2 * JOIN_OUTSET + MIN_PANEL_GAP };
	enum { UNIFIED_COMMANDS_TOP = 429, UNIFIED_SELECTION_TOP = 430 };

	UIRect viewport;
	IRegion2D area;
	Real designWidth; // in units of a 600-high layout
	Bool split;
	Bool unified;
	Real relativeScale;

	ClassicHudLayout( Int width, Int height, Int placement, Int hudWidth,
		ICoord2D creationRes = { DESIGN_WIDTH, DESIGN_HEIGHT }, Int hudScale = 0 )
		: viewport( UIRectForScreen( width, height ) ),
		  area( HudAreaForScreen( width, height, hudWidth ) )
	{
		// Keep the stock minimum screen width for Split. On a wide bar, reserve
		// space for both gaps before fitting so a 16:9 bar can split at 16:9.
		const Int roomPerGap = GAP_SPACE * viewport.w / DESIGN_WIDTH;
		split = placement != HUD_PLACEMENT_CENTERED && area.width() - viewport.w >= MAX( 2, 2 * roomPerGap );
		designWidth = creationRes.y > 0
			? MAX( (Real)DESIGN_WIDTH, (Real)creationRes.x * DESIGN_HEIGHT / creationRes.y ) : (Real)DESIGN_WIDTH;
		if( isWide() && width > 0 && height > 0 )
		{
			const Real byWidth = split ? area.width() / ( designWidth + 2 * GAP_SPACE ) : width / designWidth;
			const Real scale = MIN( byWidth, (Real)height / DESIGN_HEIGHT );
			viewport.w = (Int)( designWidth * scale + 0.5f );
			viewport.h = (Int)( DESIGN_HEIGHT * scale + 0.5f );
			viewport.x = ( width - viewport.w ) / 2;
			viewport.y = height - viewport.h;
		}
		relativeScale = 1.0f;
		if( hudScale > 0 && viewport.h > 0 )
		{
			// Never enlarge Auto. At small resolutions keep lettering and mouse
			// targets at least as large as a 540-high authored viewport.
			const Int targetHeight = MAX( MIN( viewport.h, 540 ),
				(viewport.h * hudScalePercent( hudScale ) + 50) / 100 );
			relativeScale = (Real)targetHeight / viewport.h;
			viewport.w = (Int)( viewport.w * relativeScale + 0.5f );
			viewport.h = targetHeight;
			viewport.x = ( width - viewport.w ) / 2;
			viewport.y = height - viewport.h;
			const Int scaledRoom = GAP_SPACE * viewport.w / designWidth;
			split = placement != HUD_PLACEMENT_CENTERED
				&& area.width() - viewport.w >= MAX( 2, 2 * scaledRoom );
		}
		// Unified frames are authored on the standard canvas. Keep the mod's
		// own viewport for promotion screens, shortcuts and native fallbacks.
		unified = placement == HUD_PLACEMENT_UNIFIED && split && !isWide();
		if( !split )
			area = { { viewport.x, viewport.y }, { viewport.x + viewport.w, viewport.y + viewport.h } };
	}

	Bool isWide() const { return designWidth > DESIGN_WIDTH; }
	Bool isSplit() const { return split; }
	Bool isUnified() const { return unified; }

	// A vertical sidebar is a single painting. In Split, move the whole
	// viewport to the right edge of the player's HUD area.
	void dockSidebar()
	{
		if( !split )
			return;
		viewport.x = area.hi.x - viewport.w;
		area = { { viewport.x, viewport.y }, { viewport.x + viewport.w, viewport.y + viewport.h } };
		split = FALSE;
		unified = FALSE;
	}
	Int scaleX( Real x ) const { return (Int)( x * viewport.w / designWidth ); }
	Int scaleY( Int y ) const { return y * viewport.h / DESIGN_HEIGHT; }

	// Stop below the alert lamp on the radar and below the power meter on the
	// other two plates. The live map and command buttons then sit off screen.
	Int unifiedDrop( Panel panel ) const
	{
		return viewport.h - scaleY( panel == RADAR ? 438 : 481 );
	}

	// The shortcut's decorative frame can extend below its clickable icon.
	// Leave the topmost icon usable even when a mod fills the whole column.
	Int unifiedTrayLift( Int firstIconTop, Int lastFrameBottom ) const
	{
		const Int limit = viewport.y + scaleY( UNIFIED_SELECTION_TOP - 2 );
		return MAX( 0, MIN( firstIconTop, lastFrameBottom - limit ) );
	}

	// Leave room above the cash display. Move tall promotion screens up
	// first, shrinking them only if the full frame cannot fit at the top.
	IRegion2D unifiedPromotionRect( ICoord2D pos, Int w, Int h ) const
	{
		const Int padding = scaleY( 3 );
		const Int bottom = viewport.y + scaleY( UNIFIED_COMMANDS_TOP ) - padding;
		if( h > bottom - padding )
		{
			const Int width = (Int)( (Real)w * (bottom - padding) / h );
			pos.x += (w - width) / 2;
			w = width;
			h = bottom - padding;
		}
		pos.y = MIN( pos.y, bottom - h );
		return { pos, { pos.x + w, pos.y + h } };
	}

	Panel panelForX( Real x ) const
	{
		const Real center = ( x - viewport.x ) * designWidth / viewport.w;
		if( center < RADAR_WIDTH )
			return RADAR;
		return center >= designWidth - SELECTION_WIDTH ? SELECTION : COMMANDS;
	}

	Int shift( Int panel ) const
	{
		if( !isSplit() )
			return 0;
		const Int rim = scaleX( RIM_OUTSET );
		if( panel == RADAR )
			return area.lo.x + rim - viewport.x;
		return panel == SELECTION ? area.hi.x - rim - viewport.x - viewport.w : 0;
	}

	IRegion2D panelAtRest( Int panel ) const
	{
		const Int edges[] = { 0, scaleX( RADAR_WIDTH ), scaleX( designWidth - SELECTION_WIDTH ), viewport.w };
		const Int x = viewport.x + shift( panel );
		const Int y = viewport.y;
		return { { x + edges[panel], y }, { x + edges[panel + 1], y + viewport.h } };
	}

	IRegion2D frameAtRest( Int panel ) const
	{
		IRegion2D rect = panelAtRest( panel );
		if( isSplit() )
		{
			rect.lo.x -= scaleX( panel == RADAR ? RIM_OUTSET : JOIN_OUTSET );
			rect.hi.x += scaleX( panel == SELECTION ? RIM_OUTSET : JOIN_OUTSET );
		}
		return rect;
	}
};

ClassicHudLayout ClassicHudLayoutForDisplay( Bool unifiedPanels = FALSE );
Int ClassicHudFontSize( Int pointSize );
