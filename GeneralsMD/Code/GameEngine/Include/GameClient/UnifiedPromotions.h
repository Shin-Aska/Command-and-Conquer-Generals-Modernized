// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms under GNU GPL section 7 apply: see LICENSE.md.
#pragma once

#include "GameClient/ClassicHudLayout.h"
#include "GameClient/Color.h"

class GameWindow;
class Player;

// Rows and columns come from the mod's window, not the name of a rank button.
// Some trees put Rank1Number3 at the bottom, or Rank8Number3 at the top.
struct UnifiedPromotionLayout
{
	enum Tree { TIERS, FIVE_RANKS, BRANCHES };
	enum { WIDTH = 392, COLUMNS = 5, MAX_ROWS = 6 };
	Tree tree;
	Int scale;
	IRegion2D bounds;

	explicit UnifiedPromotionLayout( const ClassicHudLayout &hud, Tree kind )
		: tree( kind ), scale( hud.promotionHeight( ClassicHudLayout::UNIFIED_COMMANDS_TOP, height() + 6 ) )
	{
		const Int w = pixels( WIDTH ), h = pixels( height() );
		const Int room = hud.viewport.y + hud.scaleY( ClassicHudLayout::UNIFIED_COMMANDS_TOP );
		bounds.lo = { hud.viewport.x + (hud.viewport.w - w) / 2, (room - h) / 2 };
		bounds.hi = { bounds.lo.x + w, bounds.lo.y + h };
	}

	Int pixels( Int units ) const { return (units * scale + 300) / 600; }
	Int rows() const { return tree == BRANCHES ? MAX_ROWS : 5; }
	Int height() const { return tree == BRANCHES ? 408 : tree == FIVE_RANKS ? 374 : 406; }
	Int rowTop( Int row ) const
	{
		if( tree == BRANCHES )
			return 76 + row * 56;
		if( tree == FIVE_RANKS )
			return 65 + row * 61;
		static const Int y[] = { 82, 159, 213, 267, 344 };
		return y[row];
	}

	// Use the same rounded edges for the plate, its sockets and the clickable windows.
	IRegion2D rect( Int x, Int y, Int w, Int h ) const
	{
		return { { pixels( x ), pixels( y ) }, { pixels( x + w ), pixels( y + h ) } };
	}

	// Centre a complete tier as a unit, retaining intentional holes in a chain.
	IRegion2D slot( Int column, Int row, Int first = 0, Int last = COLUMNS - 1 ) const
	{
		const Int center = COLUMNS - 1 - first - last;
		if( tree == BRANCHES )
			return rect( 54 + column * 60 + center * 30, rowTop( row ), 44, 35 );
		if( tree == FIVE_RANKS )
			return rect( 77 + column * 60, rowTop( row ), 54, 45 );
		return rect( 32 + column * 68 + center * 34, rowTop( row ), 56, 45 );
	}

	IRegion2D closeButton() const { return rect( 289, 4, 53, 23 ); }
};

namespace UnifiedPromotions
{
	// Restore before applying another faction's scheme or freeing its windows.
	void restore( GameWindow *panel );
	Bool apply( GameWindow *panel, const ClassicHudLayout &hud, Color accent );
	void refresh( GameWindow *panel, Player *player );
	Bool active( GameWindow *panel );
}
