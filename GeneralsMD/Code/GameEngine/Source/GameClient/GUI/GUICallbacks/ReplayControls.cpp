/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: ReplayControls.cpp ///////////////////////////////////////////////////////////////////////
// Author: Bryan Cleveland - December 2001
// Desc: GUI Control box for the playback controls
///////////////////////////////////////////////////////////////////////////////////////////////////

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file int the GameEngine
#include "Lib/Clock.h"
#include "Platform/DoubleClickTime.h"

#include "Common/GameEngine.h"
#include "Common/GlobalData.h"
#include "Common/NameKeyGenerator.h"
#include "Common/Recorder.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Display.h"
#include "GameClient/DisplayString.h"
#include "GameClient/DisplayStringManager.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/Gadget.h"
#include "GameClient/GameClient.h"
#include "GameClient/GameText.h"
#include "GameClient/GlobalLanguage.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/InGameUI.h"
#include "GameClient/Mouse.h"
#include "GameClient/UIStyle.h"
#include "GameLogic/GameLogic.h"

//-------------------------------------------------------------------------------------------------
// The replay strip: the time reached and the whole length, pause, five speeds and the timeline,
// drawn by ReplayControl.wnd's parent window itself, standing over the middle of the command bar.
// EA's children stay hidden; named transparent hit windows expose the strip's controls. Every press goes
// through InGameUI::runSpectatorAction, the path the control socket takes, so a click and a script
// move the replay the same way.  The timeline jumps when the button is let go, not while it is
// dragged: a jump back loads a checkpoint, and a drag would load one for every pixel it crossed.
//-------------------------------------------------------------------------------------------------

/// percent of the rate the game was played at
static const Int REPLAY_SPEEDS[] = { 50, 100, 200, 400, 800 };
static const WideChar *const REPLAY_SPEED_LABELS[] = { u"0.5x", u"1x", u"2x", u"4x", u"8x" };
static const Int REPLAY_SPEED_COUNT = (Int)ARRAY_SIZE( REPLAY_SPEEDS );
/// Pause, exact Next Frame, then the five speeds.
static const Int REPLAY_BUTTONS = 2 + REPLAY_SPEED_COUNT;
static const char *const REPLAY_BUTTON_NAMES[] = {
	"TransportPause", "TransportNextFrame", "TransportSpeed50", "TransportSpeed100",
	"TransportSpeed200", "TransportSpeed400", "TransportSpeed800"
};

/// the strip in the command bar's own units, ControlBarHudScale() pixels each
enum
{
	STRIP_WIDTH = 300, STRIP_HEIGHT = 40, STRIP_PAD = 5, STRIP_GAP = 4, ROW_HEIGHT = 14,
	PAUSE_WIDTH = 56, STEP_WIDTH = 70, SPEED_WIDTH = 30, BUTTON_GAP = 2, TRACK_HEIGHT = 12, FONT_SIZE = 9
};

/// the window's own strings, freed with it
struct ReplayStripText
{
	DisplayString *clock;
	DisplayString *buttons[ REPLAY_BUTTONS ];
};

struct ReplayStripLayout
{
	IRegion2D strip;
	IRegion2D track;
	IRegion2D buttons[ REPLAY_BUTTONS ];
	ICoord2D clock;
	Real unit;
};

/// a press on the timeline not yet let go, and the frame under the pointer
static Bool TheReplayStripDragging = FALSE;
static UnsignedInt TheReplayStripDragFrame = 0;

/// The strip can be carried by its ground (not a button, not the timeline) anywhere on the screen,
/// and a double click there restores its screen/HUD anchor.  Where it was put is kept in
/// screen pixels and held to the screen, so a resolution change cannot lose it off an edge.
static Bool TheReplayStripMoving = FALSE;
static Bool TheReplayStripPlaced = FALSE;
static ICoord2D TheReplayStripCorner = { 0, 0 };
static ICoord2D TheReplayStripGrab = { 0, 0 };		///< the pointer less the strip's corner at the press
// WindowXlat folds native double-clicks into ordinary downs, as it does for listboxes. Recognize
// two completed ground clicks locally; dragging and transport actions never count toward reset.
static Bool TheReplayStripClickArmed = FALSE;
static Bool TheReplayStripGroundClick = FALSE;
static UnsignedInt TheReplayStripClickTime = 0;
static UnsignedInt TheReplayStripPressTime = 0;
static ICoord2D TheReplayStripClickPoint = { 0, 0 };
static ICoord2D TheReplayStripPress = { 0, 0 };

static void finishReplayStripMove(GameWindow *window, Int x, Int y)
{
	TheReplayStripClickArmed = TheReplayStripGroundClick && abs(x - TheReplayStripPress.x) <= 4
		&& abs(y - TheReplayStripPress.y) <= 4
		&& Clock_Milliseconds() - TheReplayStripPressTime <= systemDoubleClickTimeMS();
	if (TheReplayStripClickArmed)
	{
		TheReplayStripClickTime = TheReplayStripPressTime;
		TheReplayStripClickPoint.x = x;
		TheReplayStripClickPoint.y = y;
	}
	TheReplayStripMoving = TheReplayStripGroundClick = FALSE;
	TheWindowManager->winRelease(window);
}


/** The replay speed buttons scale the recorded wall rate. */
static Int replayNormalFramesPerSecond( void )
{
	const Int recorded = TheRecorder->getPlaybackFramesPerSecond();
	return recorded > 0 ? recorded : SIMULATION_TICK_RATE;
}

/** The speed button lit now, -1 for a speed that is none of them. */
static Int replaySpeedIndex( void )
{
	const Int currentFPS = TheGameEngine->getFramesPerSecondLimit();
	const Int recordedFPS = replayNormalFramesPerSecond();
	for( Int each = 0; each < REPLAY_SPEED_COUNT; each++ )
		// Match the integer frame limit set by replay:speed (e.g. half of 45 is 22).
		if( (Int64)recordedFPS * REPLAY_SPEEDS[ each ] / 100 == currentFPS )
			return each;
	return -1;
}

/** The replay's length, or the frame reached if the header never had it written. */
static UnsignedInt replayLength( void )
{
	return max( TheRecorder->getPlaybackFrameDuration(), ReplayControlWatchedFrame() );
}

static UnicodeString replayClock( UnsignedInt frame )
{
	const Int seconds = (Int)( frame / SIMULATION_TICK_RATE );
	UnicodeString text;
	if( seconds >= 60 * 60 )
		text.format( u"%d:%02d:%02d", seconds / ( 60 * 60 ), seconds / 60 % 60, seconds % 60 );
	else
		text.format( u"%d:%02d", seconds / 60, seconds % 60 );
	return text;
}

static GameFont *replayStripFont( Real unit )
{
	return TheWindowManager->winFindFont( TheGlobalLanguageData->m_defaultWindowFont.name, max(6, REAL_TO_INT_FLOOR( FONT_SIZE * unit + 0.5f )), TRUE );
}

/** The labels' widths in the strip's font, measured once a scale and language: the pause button's
	* wider word of Pause and Resume, every speed, and the clock at its widest. */
struct ReplayLabelWidths
{
	Real unit;
	Int language;
	Int pause;
	Int step;
	Int speed[ REPLAY_SPEED_COUNT ];
	Int clock;
};

static Int replayMeasure( DisplayString *string, const UnicodeString &text )
{
	string->setText( text );
	Int width = 0, height = 0;
	string->getSize( &width, &height );
	return width;
}

static const ReplayLabelWidths &replayLabelWidths( Real unit )
{
	static ReplayLabelWidths widths = { -1.0f, -1, 0, 0, { 0 }, 0 };
	if( widths.unit == unit && widths.language == TheGlobalData->m_textLanguage )
		return widths;
	widths.unit = unit;
	widths.language = TheGlobalData->m_textLanguage;
	DisplayString *string = TheDisplayStringManager->newDisplayString();
	string->setFont( replayStripFont( unit ) );
	widths.pause = max( replayMeasure( string, TheGameText->fetch( "GUI:Pause" ) ), replayMeasure( string, TheGameText->fetch( "GUI:ReplayResume" ) ) );
	widths.step = replayMeasure( string, TheGameText->fetch( "GUI:NextFrame" ) );
	for( Int each = 0; each < REPLAY_SPEED_COUNT; each++ )
		widths.speed[ each ] = replayMeasure( string, UnicodeString( REPLAY_SPEED_LABELS[ each ] ) );
	widths.clock = replayMeasure( string, UnicodeString( u"00:00:00 / 00:00:00" ) );
	TheDisplayStringManager->freeDisplayString( string );
	return widths;
}

/** Reforged's two-row dark transport, above the current HUD. The stock HUD has no Pro money
	* window, and observers may have no followed player. A screen-bottom fallback always exists.
	* Labels determine width; at very narrow sizes the clock gets its own row before controls. */
static ReplayStripLayout layOutReplayStrip( void )
{
	ReplayStripLayout layout;
	const Int screenWidth = max(1, (Int)TheDisplay->getWidth());
	const Int screenHeight = max(1, (Int)TheDisplay->getHeight());
	// Preserve upstream's height-driven scale, with readable nine-point labels at low resolutions.
	layout.unit = min(max(1.0f, ControlBarHudScale()), (Real)screenWidth / 520.0f);
	const Real u = layout.unit;
	const ReplayLabelWidths &labels = replayLabelWidths(u);
	const Int pad = max(2, REAL_TO_INT_FLOOR(STRIP_PAD * u));
	const Int textPad = max(2, REAL_TO_INT_FLOOR(4 * u));
	const Int gap = max(1, REAL_TO_INT_FLOOR(BUTTON_GAP * u));
	const Int rowHeight = max(12, REAL_TO_INT_FLOOR(ROW_HEIGHT * u));
	const Int rowGap = max(2, REAL_TO_INT_FLOOR(STRIP_GAP * u));
	const Int trackHeight = max(8, REAL_TO_INT_FLOOR(TRACK_HEIGHT * u));
	Int buttonWidth[REPLAY_BUTTONS];
	Int buttonsWidth = 0;
	for (Int each = 0; each < REPLAY_BUTTONS; ++each)
	{
		const Int design = each == 0 ? PAUSE_WIDTH : each == 1 ? STEP_WIDTH : SPEED_WIDTH;
		const Int measured = each == 0 ? labels.pause : each == 1 ? labels.step : labels.speed[each - 2];
		buttonWidth[each] = max(REAL_TO_INT_FLOOR(design * u), measured + 2 * textPad);
		buttonsWidth += buttonWidth[each] + (each ? gap : 0);
	}
	const Int available = max(1, screenWidth - 2 * pad);
	const Bool clockOwnRow = 2 * pad + labels.clock + textPad + buttonsWidth > available;
	Int width = min(available, max(REAL_TO_INT_FLOOR(STRIP_WIDTH * u),
		2 * pad + (clockOwnRow ? max(labels.clock, buttonsWidth) : labels.clock + textPad + buttonsWidth)));
	// Extremely narrow windows share the available control row; fitText handles long translations.
	if (buttonsWidth > width - 2 * pad)
	{
		const Int room = max(REPLAY_BUTTONS, width - 2 * pad - gap * (REPLAY_BUTTONS - 1));
		const Int widthsBefore = buttonsWidth - gap * (REPLAY_BUTTONS - 1);
		buttonsWidth = gap * (REPLAY_BUTTONS - 1);
		for (Int each = 0; each < REPLAY_BUTTONS; ++each)
		{
			buttonWidth[each] = max(1, buttonWidth[each] * room / widthsBefore);
			buttonsWidth += buttonWidth[each];
		}
	}
	const Int height = 2 * pad + rowHeight + rowGap + trackHeight + (clockOwnRow ? rowHeight + rowGap : 0);
	Int aboveY = screenHeight;
	GameWindow *hud = TheWindowManager->winGetWindowFromId(NULL, NAMEKEY("ControlBar.wnd:ControlBarParent"));
	if (hud && !hud->winIsHidden())
	{
		Int x, y;
		hud->winGetScreenPosition(&x, &y);
		if (y > 0 && y < screenHeight) aboveY = y;
	}
	layout.strip.lo.x = (screenWidth - width) / 2;
	layout.strip.lo.y = max(0, aboveY - rowGap - height);
	if (TheReplayStripPlaced)
	{
		layout.strip.lo.x = TheReplayStripCorner.x;
		layout.strip.lo.y = TheReplayStripCorner.y;
	}
	layout.strip.lo.x = clamp(0, layout.strip.lo.x, max(0, screenWidth - width));
	layout.strip.lo.y = clamp(0, layout.strip.lo.y, max(0, screenHeight - height));
	layout.strip.hi.x = layout.strip.lo.x + width;
	layout.strip.hi.y = layout.strip.lo.y + height;
	layout.clock.x = layout.strip.lo.x + pad;
	layout.clock.y = layout.strip.lo.y + pad;
	const Int rowTop = layout.clock.y + (clockOwnRow ? rowHeight + rowGap : 0);
	Int right = layout.strip.hi.x - pad;
	for (Int each = REPLAY_BUTTONS - 1; each >= 0; --each)
	{
		IRegion2D &button = layout.buttons[each];
		button.hi.x = right;
		button.lo.x = right - buttonWidth[each];
		button.lo.y = rowTop;
		button.hi.y = rowTop + rowHeight;
		right = button.lo.x - gap;
	}
	layout.track.lo.x = layout.strip.lo.x + pad;
	layout.track.hi.x = layout.strip.hi.x - pad;
	layout.track.lo.y = rowTop + rowHeight + rowGap;
	layout.track.hi.y = layout.track.lo.y + trackHeight;
	return layout;
}

static Bool regionHolds( const IRegion2D &region, Int x, Int y )
{
	return x >= region.lo.x && x < region.hi.x && y >= region.lo.y && y < region.hi.y;
}

/** The frame under a pointer at this x on the timeline. */
static UnsignedInt replayFrameAt( const ReplayStripLayout &layout, Int x )
{
	const Int width = max(1, layout.track.hi.x - layout.track.lo.x - 1);
	const Int pixel = clamp(0, x - layout.track.lo.x, width);
	return (UnsignedInt)((UnsignedInt64)pixel * replayLength() / width);
}

static void endReplayStripDrag( GameWindow *window )
{
	TheReplayStripDragging = FALSE;
	TheWindowManager->winRelease(window);
	TheInGameUI->runSpectatorAction( "replay:seek:" + std::to_string( TheReplayStripDragFrame ) );
}

static void setReplaySpeed( Int index )
{
	TheInGameUI->runSpectatorAction( "replay:speed:" + std::to_string( REPLAY_SPEEDS[ index ] ) );
}

//-------------------------------------------------------------------------------------------------
/** One speed up or down from the one lit, for the keys.  A speed that is none of the buttons' steps
	* from 1x. */
//-------------------------------------------------------------------------------------------------
void ReplayControlStepSpeed( Int step )
{
	if (!TheGameLogic || !TheGameLogic->isInReplayGame()) return;
	const Int lit = replaySpeedIndex();
	const Int from = lit >= 0 ? lit : 1;
	setReplaySpeed( clamp( 0, from + step, REPLAY_SPEED_COUNT - 1 ) );
}

static GameWindow *replayHitWindow(GameWindow *window, const char *suffix)
{
	AsciiString name("ReplayControl.wnd:");
	name.concat(suffix);
	return TheWindowManager->winGetWindowFromId(window, NAMEKEY(name));
}

static void replayStripTooltip(GameWindow *, WinInstanceData *, UnsignedInt mouse)
{
	const ReplayStripLayout layout = layOutReplayStrip();
	const Int x = (Int)(mouse & 0xffff), y = (Int)(mouse >> 16);
	if (regionHolds(layout.track, x, y))
	{
		UnicodeString tip;
		tip.format(TheGameText->fetch("TOOLTIP:ReplaySeek").str(), replayClock(replayFrameAt(layout, x)).str());
		TheMouse->setCursorTooltip(tip);
	}
}

void ReplayControlInit(GameWindow *window)
{
	if (!window) return;
	// The strip owns all drawing and movement; archived gadgets never paint over it.
	for (GameWindow *child = window->winGetChild(); child; child = child->winGetNext()) child->winHide(TRUE);
	window->winClearStatus(WIN_STATUS_SEE_THRU | WIN_STATUS_BORDER | WIN_STATUS_DRAGABLE | WIN_STATUS_IMAGE);
	window->winSetDrawFunc(ReplayControlDraw);
	window->winSetInputFunc(ReplayControlInput);
	window->winSetTooltipFunc(replayStripTooltip);
	TheReplayStripDragging = TheReplayStripMoving = FALSE;
	TheReplayStripClickArmed = TheReplayStripGroundClick = FALSE;
	for (Int each = 0; each < REPLAY_BUTTONS + 2; ++each)
	{
		const char *suffix = each < REPLAY_BUTTONS ? REPLAY_BUTTON_NAMES[each] :
			each == REPLAY_BUTTONS ? "TransportTimeline" : "TransportClock";
		AsciiString name("ReplayControl.wnd:");
		name.concat(suffix);
		WinInstanceData data;
		data.m_style = GWS_USER_WINDOW | GWS_MOUSE_TRACK;
		data.m_id = NAMEKEY(name);
		data.m_decoratedNameString = name;
		if (GameWindow *hit = TheWindowManager->winCreate(window, WIN_STATUS_ENABLED | WIN_STATUS_NO_FOCUS,
			0, 0, 1, 1, NULL, &data))
		{
			hit->winSetDrawFunc(GameWinDefaultDraw);
			hit->winSetInputFunc(ReplayControlInput);
			hit->winSetTooltipFunc(replayStripTooltip);
		}
	}
}

static void placeReplayHit(GameWindow *window, const char *suffix, const IRegion2D &rect,
	const IRegion2D &strip, const UnicodeString &label, Bool enabled = TRUE)
{
	if (GameWindow *hit = replayHitWindow(window, suffix))
	{
		hit->winSetPosition(rect.lo.x - strip.lo.x, rect.lo.y - strip.lo.y);
		hit->winSetSize(max(1, rect.hi.x - rect.lo.x), max(1, rect.hi.y - rect.lo.y));
		hit->winSetText(label);
		hit->winEnable(enabled);
	}
}

//-------------------------------------------------------------------------------------------------
/** The strip draws itself and moves itself onto the command bar every frame: the bar is laid out
	* again on a resolution change, and the strip has to follow it. */
//-------------------------------------------------------------------------------------------------
void ReplayControlDraw( GameWindow *window, WinInstanceData *instData )
{
	if (!TheGameLogic || !TheGameLogic->isInReplayGame()) return;
	const MouseIO *pointer = TheMouse->getMouseStatus();
	// Hiding a window releases native capture. Never replay a stale drag when it reappears.
	if ((TheReplayStripDragging || TheReplayStripMoving) && TheWindowManager->winGetCapture() != window)
	{
		TheReplayStripDragging = TheReplayStripMoving = FALSE;
		TheReplayStripClickArmed = TheReplayStripGroundClick = FALSE;
	}
	if (TheReplayStripDragging)
	{
		TheReplayStripDragFrame = replayFrameAt(layOutReplayStrip(), pointer->pos.x);
		if (pointer->leftState == MBS_Up) endReplayStripDrag(window);
	}
	if (TheReplayStripMoving)
	{
		if (pointer->leftState == MBS_Up)
		{
			finishReplayStripMove(window, pointer->pos.x, pointer->pos.y);
		}
		else
		{
			if (abs(pointer->pos.x - TheReplayStripPress.x) > 4 || abs(pointer->pos.y - TheReplayStripPress.y) > 4)
				TheReplayStripGroundClick = FALSE;
			TheReplayStripPlaced = TRUE;
			TheReplayStripCorner.x = pointer->pos.x - TheReplayStripGrab.x;
			TheReplayStripCorner.y = pointer->pos.y - TheReplayStripGrab.y;
		}
	}

	const ReplayStripLayout layout = layOutReplayStrip();
	const IRegion2D &strip = layout.strip;
	window->winSetPosition( strip.lo.x, strip.lo.y );
	window->winSetSize( strip.hi.x - strip.lo.x, strip.hi.y - strip.lo.y );

	ReplayStripText *text = (ReplayStripText *)window->winGetUserData();
	if( text == NULL )
	{
		text = NEW ReplayStripText;
		text->clock = TheDisplayStringManager->newDisplayString();
		for( Int each = 0; each < REPLAY_BUTTONS; each++ )
			text->buttons[ each ] = TheDisplayStringManager->newDisplayString();
		window->winSetUserData( text );
	}
	GameFont *font = replayStripFont( layout.unit );

	const Color white = GameMakeColor( 255, 255, 255, 255 );
	const Color shadow = GameMakeColor( 0, 0, 0, 255 );
	const Color edge = GameMakeColor( 150, 150, 150, 200 );
	const Color lit = GameMakeColor( 170, 125, 30, 235 );
	const Color unlit = GameMakeColor( 55, 55, 55, 220 );

	TheDisplay->drawFillRect( strip.lo.x, strip.lo.y, strip.hi.x - strip.lo.x, strip.hi.y - strip.lo.y, GameMakeColor( 0, 0, 0, 170 ) );
	TheDisplay->drawOpenRect( strip.lo.x, strip.lo.y, strip.hi.x - strip.lo.x, strip.hi.y - strip.lo.y, 1.0f, edge );

	const UnsignedInt frame = TheGameLogic->getFrame();
	const UnsignedInt length = replayLength();
	UnicodeString clock;
	const Bool preview = TheReplayStripDragging || regionHolds(layout.track, pointer->pos.x, pointer->pos.y);
	const UnsignedInt shown = TheReplayStripDragging ? TheReplayStripDragFrame : preview ? replayFrameAt(layout, pointer->pos.x) : frame;
	const UnicodeString total = TheRecorder->getPlaybackFrameDuration() ? replayClock(length) : UnicodeString(u"--:--");
	clock.format(u"%s / %s", replayClock(shown).str(), total.str());
	text->clock->setFont( font );
	text->clock->setText( clock );
	text->clock->draw( layout.clock.x, layout.clock.y, white, shadow );

	const Bool paused = ReplayControlPaused();
	const Int speed = replaySpeedIndex();
	for( Int each = 0; each < REPLAY_BUTTONS; each++ )
	{
		const IRegion2D &button = layout.buttons[ each ];
		const Bool on = each == 0 ? paused : each >= 2 && speed == each - 2;
		const Bool enabled = each != 1 || (paused && !ReplayControlSeekPending());
		const Int w = button.hi.x - button.lo.x;
		const Int h = button.hi.y - button.lo.y;
		TheDisplay->drawFillRect( button.lo.x, button.lo.y, w, h, on ? lit : unlit );
		TheDisplay->drawOpenRect( button.lo.x, button.lo.y, w, h, 1.0f, edge );

		DisplayString *label = text->buttons[ each ];
		label->setFont( font );
		const UnicodeString words = each == 0 ? TheGameText->fetch(paused ? "GUI:ReplayResume" : "GUI:Pause") :
			each == 1 ? TheGameText->fetch("GUI:NextFrame") : UnicodeString(REPLAY_SPEED_LABELS[each - 2]);
		placeReplayHit(window, REPLAY_BUTTON_NAMES[each], button, strip, words, enabled);
		if (GameWindow *hit = replayHitWindow(window, REPLAY_BUTTON_NAMES[each]))
		{
			if (on) hit->winGetInstanceData()->m_state |= WIN_STATE_SELECTED;
			else hit->winGetInstanceData()->m_state &= ~WIN_STATE_SELECTED;
		}
		label->setText( words );
		Int labelWidth, labelHeight;
		label->getSize( &labelWidth, &labelHeight );
		// Full labels at ordinary sizes; fit exceptional narrow windows and long translations.
		// Cache by words and available width so normal drawing does not refit each frame.
		const Int room = max(1, w - 4);
		if( labelWidth > room )
		{
			static UnicodeString fittedFrom[ REPLAY_BUTTONS ];
			static UnicodeString fitted[ REPLAY_BUTTONS ];
			static Int fittedRoom[ REPLAY_BUTTONS ];
			if( fittedRoom[ each ] != room || fittedFrom[ each ].compare( words ) != 0 )
			{
				fitted[ each ] = UIStyle::fitText( words, font, room );
				fittedFrom[ each ] = words;
				fittedRoom[ each ] = room;
			}
			label->setText( fitted[ each ] );
			label->getSize( &labelWidth, &labelHeight );
		}
		label->draw( button.lo.x + ( w - labelWidth ) / 2, button.lo.y + ( h - labelHeight ) / 2, enabled ? white : GameMakeColor(125,125,125,255), shadow );
	}

	const IRegion2D &track = layout.track;
	const Int trackWidth = track.hi.x - track.lo.x;
	const Int trackHeight = track.hi.y - track.lo.y;
	TheDisplay->drawFillRect( track.lo.x, track.lo.y, trackWidth, trackHeight, GameMakeColor( 30, 30, 30, 230 ) );
	if( length > 0 )
		TheDisplay->drawFillRect( track.lo.x, track.lo.y, (Int)( (Int64)trackWidth * frame / length ), trackHeight, GameMakeColor( 220, 175, 60, 255 ) );
	TheDisplay->drawOpenRect( track.lo.x, track.lo.y, trackWidth, trackHeight, 1.0f, edge );
	placeReplayHit(window, "TransportTimeline", track, strip, UnicodeString::TheEmptyString);
	IRegion2D clockRect;
	clockRect.lo = layout.clock;
	clockRect.hi.x = layout.buttons[0].lo.y > layout.clock.y ? strip.hi.x - 5 : layout.buttons[0].lo.x - 2;
	clockRect.hi.y = layout.clock.y + max(12, REAL_TO_INT_FLOOR(ROW_HEIGHT * layout.unit));
	placeReplayHit(window, "TransportClock", clockRect, strip, clock);
	// Hover and drag both preview the chosen point; playback progress stays visible underneath.
	if( preview && length > 0 )
	{
		const Int marker = max(1, REAL_TO_INT_FLOOR( 2.0f * layout.unit ));
		const Int at = track.lo.x + (Int)( (UnsignedInt64)(trackWidth - 1) * shown / length ) - marker / 2;
		TheDisplay->drawFillRect( at, track.lo.y - marker, marker, trackHeight + 2 * marker, white );
	}
}

//-------------------------------------------------------------------------------------------------
/** Every press on the strip is the strip's, so none becomes a click on the world under it. */
//-------------------------------------------------------------------------------------------------
WindowMsgHandledType ReplayControlInput(GameWindow *window, UnsignedInt msg, WindowMsgData data, WindowMsgData)
{
	GameWindow *root = window->winGetParent() ? window->winGetParent() : window;
	if (!TheGameLogic || !TheGameLogic->isInReplayGame()) return MSG_IGNORED;
	const Int x = (Int)(data & 0xffff), y = (Int)(data >> 16);
	const ReplayStripLayout layout = layOutReplayStrip();
	switch (msg)
	{
		case GWM_LEFT_DOWN:
		case GWM_LEFT_DOUBLE_CLICK:
			if (regionHolds(layout.track, x, y))
			{
				TheReplayStripClickArmed = FALSE;
				if (TheWindowManager->winCapture(root) == WIN_ERR_OK)
				{
					TheReplayStripDragging = TRUE;
					TheReplayStripDragFrame = replayFrameAt(layout, x);
				}
				break;
			}
			for (Int each = 0; each < REPLAY_BUTTONS; ++each)
				if (regionHolds(layout.buttons[each], x, y))
				{
					TheReplayStripClickArmed = FALSE;
					if (each == 0) TheInGameUI->runSpectatorAction("replay:pause");
					else if (each == 1)
					{
						if (ReplayControlPaused() && !ReplayControlSeekPending()) TheInGameUI->runSpectatorAction("replay:step");
					}
					else setReplaySpeed(each - 2);
					return MSG_HANDLED;
				}
			if (msg == GWM_LEFT_DOUBLE_CLICK || (TheReplayStripClickArmed
				&& Clock_Milliseconds() - TheReplayStripClickTime <= systemDoubleClickTimeMS()
				&& abs(x - TheReplayStripClickPoint.x) <= 4 && abs(y - TheReplayStripClickPoint.y) <= 4))
			{
				TheReplayStripClickArmed = TheReplayStripGroundClick = FALSE;
				TheReplayStripMoving = TheReplayStripDragging = TheReplayStripPlaced = FALSE;
				TheWindowManager->winRelease(root);
				break;
			}
			TheReplayStripClickArmed = FALSE;
			if (TheWindowManager->winCapture(root) == WIN_ERR_OK)
			{
				TheReplayStripMoving = TheReplayStripGroundClick = TRUE;
				TheReplayStripPressTime = Clock_Milliseconds();
				TheReplayStripPress.x = x;
				TheReplayStripPress.y = y;
				TheReplayStripGrab.x = x - layout.strip.lo.x;
				TheReplayStripGrab.y = y - layout.strip.lo.y;
			}
			break;
		case GWM_LEFT_DRAG:
			if (TheReplayStripDragging) TheReplayStripDragFrame = replayFrameAt(layout, x);
			if (TheReplayStripMoving && (abs(x - TheReplayStripPress.x) > 4 || abs(y - TheReplayStripPress.y) > 4))
				TheReplayStripGroundClick = FALSE;
			break;
		case GWM_LEFT_UP:
			if (TheReplayStripDragging)
			{
				TheReplayStripDragFrame = replayFrameAt(layout, x);
				endReplayStripDrag(root);
			}
			if (TheReplayStripMoving) finishReplayStripMove(root, x, y);
			else TheWindowManager->winRelease(root);
			break;
		case GWM_RIGHT_DOWN:
			TheReplayStripClickArmed = TheReplayStripGroundClick = FALSE;
			TheReplayStripDragging = TheReplayStripMoving = FALSE;
			TheWindowManager->winRelease(root);
			break;
		case GWM_RIGHT_UP:
		case GWM_MIDDLE_DOWN:
		case GWM_MIDDLE_UP:
			break;
		default:
			return MSG_IGNORED;
	}
	return MSG_HANDLED;
}

//-------------------------------------------------------------------------------------------------
/** System callback for the control bar parent */
//-------------------------------------------------------------------------------------------------
WindowMsgHandledType ReplayControlSystem( GameWindow *window, UnsignedInt msg,
																			 WindowMsgData mData1, WindowMsgData mData2 )
{
	switch( msg )
	{

		//---------------------------------------------------------------------------------------------
		case GBM_SELECTED:
		{

			break;

		}  // end button selected

		//---------------------------------------------------------------------------------------------
		case GWM_DESTROY:
		{
			TheReplayStripDragging = TheReplayStripMoving = FALSE;
			TheReplayStripClickArmed = TheReplayStripGroundClick = FALSE;
			TheWindowManager->winRelease(window);
			ReplayStripText *text = (ReplayStripText *)window->winGetUserData();
			if( text == NULL )
				break;
			TheDisplayStringManager->freeDisplayString( text->clock );
			for( Int each = 0; each < REPLAY_BUTTONS; each++ )
				TheDisplayStringManager->freeDisplayString( text->buttons[ each ] );
			delete text;
			window->winSetUserData( NULL );
			break;
		}

		//---------------------------------------------------------------------------------------------
		default:
			return MSG_IGNORED;

	}  // end switch( msg )

	return MSG_HANDLED;

}  // end ControlBarSystem
