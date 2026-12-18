// Additional terms under GNU GPL section 7 apply: see LICENSE.md.
#pragma once

#include "Common/OptionsCatalog.h"
#include "GameClient/Display.h"

// Skirmish keeps its full-screen backdrop. The stock controls and the
// additions to the 800x600 settings row share a centered area up to 16:9.
struct SkirmishLayout
{
	IRegion2D controls;
	Real scaleX;

	SkirmishLayout( Int width, Int height )
		: controls( HudAreaForScreen( width, height, HUD_WIDTH_16_9 ) ),
		  scaleX( controls.width() / 800.0f )
	{}
};
