// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms under GNU GPL section 7 apply: see LICENSE.md.
#pragma once

#include "GameClient/ClassicHudLayout.h"

class GameWindow;
class Object;

// Construction, timed production and beacon editing each replace the whole
// command grid. All three share its inner edges, even on nine-column bars.
struct UnifiedCommandLayout
{
	enum { LEFT = 45, TOP = 491, WIDTH = 386, HEIGHT = 102 };
	IRegion2D bounds;

	explicit UnifiedCommandLayout( const ClassicHudLayout &hud )
	{
		const auto origin = hud.frameAtRest( ClassicHudLayout::COMMANDS ).lo;
		bounds = { { origin.x + hud.scaleX( LEFT ), origin.y + hud.scaleY( TOP ) },
			{ origin.x + hud.scaleX( LEFT + WIDTH ), origin.y + hud.scaleY( TOP + HEIGHT ) } };
	}

	// A sliding panel supplies its current screen coordinates at draw time.
	explicit UnifiedCommandLayout( IRegion2D screen ) : bounds( screen ) {}

	Int x( Int u ) const { return bounds.lo.x + (u * bounds.width() + WIDTH / 2) / WIDTH; }
	Int y( Int v ) const { return bounds.lo.y + (v * bounds.height() + HEIGHT / 2) / HEIGHT; }
	IRegion2D rect( Int left, Int top, Int right, Int bottom ) const
	{
		return { { x( left ), y( top ) }, { x( right ), y( bottom ) } };
	}

	IRegion2D cancel() const { return rect( 20, 27, 76, 75 ); }
	IRegion2D building() const { return rect( 98, 13, 292, 55 ); }
	IRegion2D remaining() const { return rect( 296, 13, 368, 55 ); }
	IRegion2D progress() const { return rect( 98, 61, 368, 75 ); }

	IRegion2D timer() const { return rect( 18, 13, 288, 55 ); }
	IRegion2D timerProgress() const { return rect( 18, 61, 288, 75 ); }
	IRegion2D sell() const { return rect( 310, 27, 366, 75 ); }

	// Delete Beacon is a two-line label. Leave room for both lines and
	// the entry field's fixed margins at the smallest HUD scales.
	Bool compactBeacon() const { return bounds.height() < 48; }
	IRegion2D beaconDelete() const { return compactBeacon() ? rect( 7, 8, 113, 94 ) : rect( 12, 27, 84, 75 ); }
	IRegion2D beaconLabel() const { return compactBeacon() ? rect( 120, 5, 379, 45 ) : rect( 98, 15, 368, 46 ); }
	IRegion2D beaconEdit() const { return compactBeacon() ? rect( 120, 50, 273, 94 ) : rect( 98, 51, 288, 81 ); }
	IRegion2D beaconClear() const { return compactBeacon() ? rect( 279, 50, 379, 94 ) : rect( 293, 51, 368, 81 ); }
};

namespace UnifiedCommands
{
	void updateConstruction( GameWindow *pane, const Object *site, Bool newSelection );
	void fitTimer( GameWindow *caption, Int minutes, Int seconds );
}
