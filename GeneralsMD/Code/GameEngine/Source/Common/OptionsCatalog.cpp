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
// Modified 2026 by İlyas Akın for the macOS/Linux port; see NOTICE.md and the git history.

// OptionsCatalog.cpp
//
// The table described in OptionsCatalog.h, and the four passes over it.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/OptionsCatalog.h"
#include "Platform/ModernWaterBuild.h"
#include "Platform/RenderScale.h"
#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
#include "Platform/HardwareRaySun.h"
#endif
#include "Common/AudioAffect.h"
#include "Common/GameAudio.h"
#include "Common/GameEngine.h"
#include "Common/GameLOD.h"
#include "Common/GlobalData.h"
#include "Common/UserPreferences.h"
#include "GameClient/Mouse.h"
#include "GameClient/PlayerColorScheme.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"

//-----------------------------------------------------------------------------
// The accessors.  Each is two lines and exists only because a member pointer cannot span Bool and
// Int fields without a cast, and a cast through a struct offset is the kind of thing that keeps
// working right up until somebody reorders GlobalData.
//-----------------------------------------------------------------------------

#define OPTION_BOOL_ACCESSORS( field )																												\
	static Int get_##field( void ) { return TheGlobalData->field ? 1 : 0; }											\
	static void set_##field( Int value ) { TheWritableGlobalData->field = (value != 0); }

#define OPTION_INT_ACCESSORS( field )																													\
	static Int get_##field( void ) { return TheGlobalData->field; }															\
	static void set_##field( Int value ) { TheWritableGlobalData->field = value; }

static Int get_m_cameraBoundaryMargin( void ) { return TheGlobalData->m_cameraBoundaryMargin; }
static void set_m_cameraBoundaryMargin( Int value )
{
	TheWritableGlobalData->m_cameraBoundaryMargin = value;
	if (TheTacticalView)
	{
		TheTacticalView->forceCameraConstraintRecalc();
		TheTacticalView->forceRedraw();
	}
}
OPTION_BOOL_ACCESSORS( m_edgeScrollInWindowedMode )
OPTION_BOOL_ACCESSORS( m_snapCameraRotateTo45 )
OPTION_BOOL_ACCESSORS( m_gridBuildPlacement )
OPTION_BOOL_ACCESSORS( m_snapBuildPlacementTo45 )
OPTION_BOOL_ACCESSORS( m_snapBuildToNeighbour )
OPTION_BOOL_ACCESSORS( m_nudgeBuildPlacement )
OPTION_BOOL_ACCESSORS( m_zoomToCursor )
OPTION_INT_ACCESSORS( m_zoomSpeed )
OPTION_BOOL_ACCESSORS( m_isometricCamera )
OPTION_BOOL_ACCESSORS( m_cameraShake )
OPTION_BOOL_ACCESSORS( m_startAtMaxZoom )

// This catalog loads before there is a mouse, so the value waits in GlobalData and Mouse::parseIni
// takes it from there.  The menu changes it with the mouse up, which is the branch below.
static Int get_m_dragTolerance( void ) { return TheGlobalData->m_dragTolerance; }
static void set_m_dragTolerance( Int value )
{
	TheWritableGlobalData->m_dragTolerance = value;
	if (TheMouse)
		TheMouse->m_dragTolerance = (UnsignedInt)value;
}
// The catalog loads before there is an audio manager, which takes the value from GlobalData in its
// init; the menu's Accept pushes it in from here.
static Int get_m_ambientVolume( void ) { return TheGlobalData->m_ambientVolume; }
static void set_m_ambientVolume( Int value )
{
	TheWritableGlobalData->m_ambientVolume = value;
	if (TheAudio)
		TheAudio->setVolume( value / 100.0f, (AudioAffect)(AudioAffect_Ambient | AudioAffect_SystemSetting) );
}
static Int get_m_masterVolume( void ) { return TheGlobalData->m_masterVolume; }
static void set_m_masterVolume( Int value )
{
	TheWritableGlobalData->m_masterVolume = value;
	if (TheAudio)
		TheAudio->setVolume( value / 100.0f, (AudioAffect)(AudioAffect_Master | AudioAffect_SystemSetting) );
}
OPTION_BOOL_ACCESSORS( m_dynamicMusic )
OPTION_BOOL_ACCESSORS( m_legacySound )
OPTION_BOOL_ACCESSORS( m_muteInBackground )
OPTION_BOOL_ACCESSORS( m_assetPreloading )
OPTION_BOOL_ACCESSORS( m_incomeSound )
OPTION_BOOL_ACCESSORS( m_useOriginalMainMenu )
OPTION_BOOL_ACCESSORS( m_skipIntro )
OPTION_BOOL_ACCESSORS( m_skipCutscenes )
// The missions' game speed, in percent of retail; Options.ini and the combo hold the index.  The
// catalog loads before there is a game.  It is the game time a tick advances, fixed when a mission
// starts, so the menu's Accept during a mission takes effect from the next one.
// a literal in the header because optionsmenu_layout.py's selfcheck reads it from there
static_assert( MISSION_GAME_SPEED_COUNT == PLAYER_GAME_SPEED_COUNT, "the missions' combo offers every player game speed" );
static Int get_missionGameSpeed( void )
{
	const Int percent = ClampPlayerGameSpeedPercent( TheGlobalData->m_missionGameSpeedPercent );
	for( Int i = 0; i < MISSION_GAME_SPEED_COUNT; ++i )
		if( PLAYER_GAME_SPEED_PERCENTS[ i ] == percent )
			return i;
	return 0;
}
static void set_missionGameSpeed( Int level )
{
	if( level < 0 || level >= MISSION_GAME_SPEED_COUNT )
		level = 0;
	TheWritableGlobalData->m_missionGameSpeedPercent = PLAYER_GAME_SPEED_PERCENTS[ level ];
}
OPTION_BOOL_ACCESSORS( m_formationDrag )
OPTION_BOOL_ACCESSORS( m_buildWithoutWorker )
OPTION_BOOL_ACCESSORS( m_chromaLighting )
OPTION_INT_ACCESSORS( m_bloomIntensity )
OPTION_INT_ACCESSORS( m_menuTransitionSpeed )
OPTION_INT_ACCESSORS( m_textureFilterMode )
OPTION_INT_ACCESSORS( m_anisotropyLevel )
OPTION_INT_ACCESSORS( m_windowMode )
OPTION_INT_ACCESSORS( m_fullscreenScaling )
OPTION_INT_ACCESSORS( m_renderScale )
OPTION_INT_ACCESSORS( m_msaaLevel )
OPTION_BOOL_ACCESSORS( m_vsync )
OPTION_INT_ACCESSORS( m_frameRateLimit )
OPTION_INT_ACCESSORS( m_backgroundFrameRateLimit )
OPTION_INT_ACCESSORS( m_waterStyle )
#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
static Int get_m_waterReflection() { return TheGlobalData->m_waterReflection==4 ? 3 : TheGlobalData->m_waterReflection; }
static void set_m_waterReflection(Int value) { TheWritableGlobalData->m_waterReflection=value==4 ? 3 : value; }
static Int get_m_useHardwareRayTracing() { return TheGlobalData->m_useHardwareRayTracing; }
static void set_m_useHardwareRayTracing(Int value) {
    TheWritableGlobalData->m_useHardwareRayTracing=value!=0;
    HardwareRayTracing::SetRequested(value!=0);
}
#else
OPTION_INT_ACCESSORS( m_waterReflection )
#endif
OPTION_BOOL_ACCESSORS( m_waterReflectionEnabled )
OPTION_BOOL_ACCESSORS( m_floodPhysics )
OPTION_BOOL_ACCESSORS( m_waterShoreWaveTurning )
OPTION_BOOL_ACCESSORS( m_waterWaveFiltering )
OPTION_INT_ACCESSORS( m_waterFftResolution )
OPTION_INT_ACCESSORS( m_waterShadingResolution )
OPTION_INT_ACCESSORS( m_waterRefractionQuality )
OPTION_INT_ACCESSORS( m_waterReflectionDetail )
OPTION_INT_ACCESSORS( m_cloudStyle )
OPTION_BOOL_ACCESSORS( m_classicGraphics )

bool ModernWater::UsesOriginalGraphics()
{
	return !TheGlobalData || TheGlobalData->m_classicGraphics;
}

OPTION_BOOL_ACCESSORS( m_hdPortraits )
OPTION_INT_ACCESSORS( m_lightingStyle )
OPTION_INT_ACCESSORS( m_healthBarMode )
OPTION_INT_ACCESSORS( m_healthBarColors )
// Retired layout indices still occur in saved preferences. All of them resolve to the
// original archive HUD; old Pro/sidebar/grid windows are no longer staged.
static Int get_m_hudLayout() { return HUD_LAYOUT_RETAIL; }
static void set_m_hudLayout( Int ) { TheWritableGlobalData->m_hudLayout = HUD_LAYOUT_RETAIL; }
OPTION_INT_ACCESSORS( m_hudPlacement )
OPTION_INT_ACCESSORS( m_hudScale )
OPTION_INT_ACCESSORS( m_hudAccent )
OPTION_BOOL_ACCESSORS( m_gridKeys )
OPTION_INT_ACCESSORS( m_hudWidth )
OPTION_INT_ACCESSORS( m_hotkeyScheme )
OPTION_INT_ACCESSORS( m_playerColorScheme )
OPTION_INT_ACCESSORS( m_textLanguage )
OPTION_BOOL_ACCESSORS( m_showOrderLines )
OPTION_INT_ACCESSORS( m_rallyPointStyle )
OPTION_BOOL_ACCESSORS( m_aircraftAltitudeLine )
OPTION_BOOL_ACCESSORS( m_selectionOutlines )
OPTION_BOOL_ACCESSORS( m_showNetBox )
OPTION_INT_ACCESSORS( m_incomeReadout )
OPTION_INT_ACCESSORS( m_minimapSize )
OPTION_BOOL_ACCESSORS( m_showEmptyBuildingPips )
OPTION_BOOL_ACCESSORS( m_showAllyViews )
OPTION_BOOL_ACCESSORS( m_hitFlash )
OPTION_BOOL_ACCESSORS( m_damageNumbers )
OPTION_BOOL_ACCESSORS( m_idleWorkerCamera )
OPTION_BOOL_ACCESSORS( m_useShadowVolumesForSkins )
OPTION_BOOL_ACCESSORS( m_shadowsForProjectiles )
OPTION_BOOL_ACCESSORS( m_shadowsForProps )
OPTION_BOOL_ACCESSORS( m_shadowsForParticles )
OPTION_BOOL_ACCESSORS( m_particleGroundBounce )
OPTION_BOOL_ACCESSORS( m_volumetricSmokeShadows )
OPTION_BOOL_ACCESSORS( m_useCloudMap )
OPTION_BOOL_ACCESSORS( m_smokeFireLighting )
OPTION_BOOL_ACCESSORS( m_explosionDebrisTrails )
OPTION_BOOL_ACCESSORS( m_mapLight )
OPTION_BOOL_ACCESSORS( m_teamGlow )
OPTION_BOOL_ACCESSORS( m_waterFoam )
OPTION_BOOL_ACCESSORS( m_underwaterClarity )
OPTION_BOOL_ACCESSORS( m_groundFoliage )
OPTION_INT_ACCESSORS( m_grassQuality )
OPTION_BOOL_ACCESSORS( m_interactiveVegetation )
OPTION_BOOL_ACCESSORS( m_enhancedTrees )
OPTION_BOOL_ACCESSORS( m_leafLightingMotion )
OPTION_BOOL_ACCESSORS( m_terrainRelief )
OPTION_BOOL_ACCESSORS( m_ragdoll )
OPTION_BOOL_ACCESSORS( m_groundMarks )
OPTION_BOOL_ACCESSORS( m_firelight )
OPTION_BOOL_ACCESSORS( m_hemiAmbient )
OPTION_BOOL_ACCESSORS( m_ambientOcclusion )
OPTION_INT_ACCESSORS( m_sunShafts )
OPTION_BOOL_ACCESSORS( m_aircraftSurfaceEffects )
OPTION_BOOL_ACCESSORS( m_weatherEffects )
OPTION_BOOL_ACCESSORS( m_waterSplashes )
OPTION_BOOL_ACCESSORS( m_atmosphere )
OPTION_BOOL_ACCESSORS( m_structureCollapse )
OPTION_BOOL_ACCESSORS( m_smoothMotion )
OPTION_BOOL_ACCESSORS( m_internalHdr )
OPTION_BOOL_ACCESSORS( m_useHeatEffects )
OPTION_INT_ACCESSORS( m_modelDetail )
OPTION_INT_ACCESSORS( m_shadowQuality )
OPTION_INT_ACCESSORS( m_graphicsQuality )

//-----------------------------------------------------------------------------
unsigned msaaSamplesForLevel( Int level )
{
	if( level <= 0 || level >= OPTION_MSAA_LEVEL_COUNT )
		return 0;
	return 1u << level;
}

//-----------------------------------------------------------------------------
static const Int TheFrameRateLimits[ FRAME_RATE_LIMIT_COUNT ] = { 0, 240, 144, 120, 60, 180, 165 };
// the combo box's order, entry to level: Off, 240, 180, 165, 144, 120, 60
static const Int TheFrameRateLimitEntries[ FRAME_RATE_LIMIT_COUNT ] = { 0, 1, 5, 6, 2, 3, 4 };

Int frameRateLimitForLevel( Int level )
{
	if( level <= 0 || level >= FRAME_RATE_LIMIT_COUNT )
		return 0;
	return TheFrameRateLimits[ level ];
}

Int backgroundFrameRateLimitForLevel( Int level )
{
	static const Int limits[ BACKGROUND_FRAME_RATE_LIMIT_COUNT ] = { 0, 60, 45, 30 };
	return level >= 0 && level < BACKGROUND_FRAME_RATE_LIMIT_COUNT ? limits[ level ] : 0;
}

static Bool isFrameRateLimit( const OptionDef& def )
{
	return strcmp( def.iniKey, "FrameRateLimit" ) == 0;
}

Int optionEntryForValue( const OptionDef& def, Int value )
{
	if( isFrameRateLimit( def ) )
	{
		for( Int entry = 0; entry < FRAME_RATE_LIMIT_COUNT; ++entry )
			if( TheFrameRateLimitEntries[ entry ] == value )
				return entry;
		return 0;
	}
	return value - def.lo;
}

Int optionValueForEntry( const OptionDef& def, Int entry )
{
	if( isFrameRateLimit( def ) )
		return entry >= 0 && entry < FRAME_RATE_LIMIT_COUNT ? TheFrameRateLimitEntries[ entry ] : 0;
	return def.lo + entry;
}

//-----------------------------------------------------------------------------
Int msaaLevelForSamples( unsigned samples )
{
	Int level = 0;
	for( Int i = 1; i < OPTION_MSAA_LEVEL_COUNT; ++i )
	{
		if( msaaSamplesForLevel( i ) <= samples )
			level = i;
	}
	return level;
}

//-----------------------------------------------------------------------------
// Glow, as levels.  GlobalData keeps the percentage the renderer reads and GameData.ini can still
// set it directly, so nothing downstream of here knows the levels exist; Options.ini and the menu
// hold the index of one of these entries.  The index kept its meaning when Ultra was added: an
// Options.ini saved with the four old levels (off, subtle, normal, strong) reads 0 to 3 as Off,
// Low, Medium and High.  The renderer scales every one of its numbers off the percentage.
static const Int TheBloomPercents[ BLOOM_LEVEL_COUNT ] = { 0, 25, 50, 75, 100 };

static Int clampLevel( Int level, Int count )
{
	if( level < 0 )
		return 0;
	if( level >= count )
		return count - 1;
	return level;
}

/** The level whose percentage is nearest the one GlobalData is holding.  It has to be nearest
	* rather than exact: GameData.ini sets these fields to any number it likes, and the combo box
	* still has to show something rather than falling back to the first entry and reading as off. */
static Int nearestLevel( const Int *percents, Int count, Int percent )
{
	Int best = 0;
	for( Int i = 1; i < count; ++i )
	{
		const Int here = percents[ i ] > percent ? percents[ i ] - percent : percent - percents[ i ];
		const Int sofar = percents[ best ] > percent ? percents[ best ] - percent : percent - percents[ best ];
		if( here < sofar )
			best = i;
	}
	return best;
}

// Bare -smoke is 2, and 4 is where the thicker smoke was measured at 0.7 ms a frame over a burning
// column.  The switch goes to 8; a level for that would be a slider position nobody could see
// through.
static const Int TheSmokeThicknesses[ SMOKE_LEVEL_COUNT ] = { 0, 2, 4 };

static Int get_smokeLevel( void )
{
	return nearestLevel( TheSmokeThicknesses, SMOKE_LEVEL_COUNT, REAL_TO_INT( TheGlobalData->m_smokeThickness ) );
}

static void set_smokeLevel( Int level )
{
	TheWritableGlobalData->m_smokeThickness = (Real)TheSmokeThicknesses[ clampLevel( level, SMOKE_LEVEL_COUNT ) ];
}

static Int get_bloomLevel( void )
{
	return nearestLevel( TheBloomPercents, BLOOM_LEVEL_COUNT, TheGlobalData->m_bloomIntensity );
}

static void set_bloomLevel( Int level )
{
	TheWritableGlobalData->m_bloomIntensity = TheBloomPercents[ clampLevel( level, BLOOM_LEVEL_COUNT ) ];
}

//-----------------------------------------------------------------------------
// The catalog.
//
// widgetName and labelKey are empty for every row that has no control in OptionsMenu.wnd yet.
// The menu passes skip those rows, so a setting can live here - loaded, saved, clamped - before it
// has anywhere to be clicked.
//
// A widget name is the layout file plus the control name, which is what nameToKey wants; OPT_WND
// spells the layout once instead of seventeen times.
//-----------------------------------------------------------------------------
#define OPT_WND( control )	"OptionsMenu.wnd:" control

const OptionDef TheOptionCatalog[] =
{
	// iniKey, widgetName, labelKey, kind, apply, lo, hi, get, set

	// No control: the margin's size is read nowhere, only whether it is above 0, which lets a manual
	// pan pull the camera back inside limits a scripted path widened.  An empty widgetName makes the
	// menu passes skip the row, so Options.ini still loads and clamps it.  UseCameraConstraints left
	// the catalog: the camera keeps the map's own limits as the game shipped, and only -noViewLimit
	// lifts them.

	{ "CameraBoundaryMargin", "", "",
		OPTION_INT, APPLY_LIVE, 0, 1000,
		get_m_cameraBoundaryMargin, set_m_cameraBoundaryMargin },

	// Retail refuses to edge-scroll in a window because the cursor can legitimately sit on the
	// border while you reach for something else; on a second monitor, or borderless, that is
	// exactly the behaviour you want back.  Borderless turns it on whatever this says
	// (applyWindowMode).  On Options > Controls.
	{ "EdgeScrollInWindowedMode",	OPT_WND( "CheckEdgeScrollWindowed" ), "GUI:EdgeScrollWindowed",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_edgeScrollInWindowedMode, set_m_edgeScrollInWindowedMode },

	// On Options > Controls in both interfaces, with the three building placement rows below it, and
	// all four off until ticked.  Their keys are new: the old ones (SnapCameraRotateTo45,
	// GridBuildPlacement, SnapBuildPlacementTo45) sit in every Options.ini saved while they defaulted
	// on, as a "yes" nobody chose, and would have kept the snaps on.  GameData.ini keeps the old names.
	{ "CameraSnapTo45",						OPT_WND( "CheckSnapCamera45" ), "GUI:SnapCamera45",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_snapCameraRotateTo45, set_m_snapCameraRotateTo45 },

	// Off, a structure goes wherever the cursor is and the white grid lines under the ghost go
	// with it; the red wash over cells nothing can stand on stays (W3DInGameUI::drawBuildGrid).
	{ "BuildGrid",								OPT_WND( "CheckGridBuild" ), "GUI:GridBuild",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_gridBuildPlacement, set_m_gridBuildPlacement },

	{ "BuildSnapTo45",						OPT_WND( "CheckSnapBuild45" ), "GUI:SnapBuild45",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_snapBuildPlacementTo45, set_m_snapBuildPlacementTo45 },

	// InGameUI::snapPlacementToNeighbour: a structure dropped within a few cells of another lands
	// flush against its edge.
	{ "BuildSnapToNeighbour",			OPT_WND( "CheckSnapBuildNeighbour" ), "GUI:SnapBuildNeighbour",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_snapBuildToNeighbour, set_m_snapBuildToNeighbour },

	// InGameUI::nudgePlacementToLegal: a structure whose spot is blocked slides to the nearest one it
	// fits.  A key of its own: NudgeBuildPlacement, the one it had before it was forced on, can still
	// be a "yes" in an Options.ini saved back then.
	{ "BuildNudge",								OPT_WND( "CheckNudgeBuild" ), "GUI:NudgeBuild",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_nudgeBuildPlacement, set_m_nudgeBuildPlacement },

	// MiddleMousePans used to sit here.  There is nothing left to choose: a right drag pans and a
	// middle drag turns the camera.

	// On Options > Controls in both interfaces, off until ticked: players split on whether the wheel
	// should chase the cursor.  A new key for the snaps' reason above: ZoomToCursor is a "yes" in
	// every Options.ini saved while it defaulted on.
	{ "WheelZoomToCursor",				OPT_WND( "CheckZoomToCursor" ), "GUI:ZoomToCursor",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_zoomToCursor, set_m_zoomToCursor },

	// How far one wheel notch moves the camera, in percent of the 60 units it always moved.  The
	// scroll speed above never touched the wheel; this is the wheel's own.  On Options > Controls.
	{ "ZoomSpeed",								OPT_WND( "SliderZoomSpeed" ), "GUI:ZoomSpeed",
		OPTION_INT, APPLY_LIVE, 25, 300,
		get_m_zoomSpeed, set_m_zoomSpeed },

	// The battlefield from far off down a narrow cone, so a unit is the same size wherever it
	// stands on the screen.  The heading stays the player's.  On Options > Controls.
	{ "IsometricCamera",					OPT_WND( "CheckIsometricCamera" ), "GUI:IsometricCamera",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_isometricCamera, set_m_isometricCamera },

	// Whether blasts and scripts may shake the view; W3DView asks at each shake, and one under way
	// settles by itself.  On Options > Controls.  It costs no frame time, so no quality row.
	{ "CameraShake",							OPT_WND( "CheckCameraShake" ), "GUI:CameraShake",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_cameraShake, set_m_cameraShake },

	// A match opens as far out as the wheel goes, or 300 over the ground (View::setZoomToStart).
	// Read when the map loads, so it counts from the next match.  On Options > Controls in both
	// interfaces.  A new key for the snaps' reason above: StartAtMaxZoom is a "yes" in old files.
	{ "OpenAtMaxZoom",						OPT_WND( "CheckStartAtMaxZoom" ), "GUI:StartAtMaxZoom",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_startAtMaxZoom, set_m_startAtMaxZoom },

	// Game speed for the campaign and the generals' challenge: 1.0x, 1.25x, 1.5x or 2.0x, the game
	// time each of the same 30 ticks a second advances, set when a mission starts.  The skirmish lobby
	// has its own combo and a network match plays its mode's fixed speed (1.5x in a room or on LAN, 1.0x
	// ranked and against the AI online), so this one never touches either.
	// On Options > Interface.
	{ "MissionGameSpeed",					OPT_WND( "ComboGameSpeedMissions" ), "GUI:GameSpeedMissions",
		OPTION_ENUM, APPLY_LIVE, 0, MISSION_GAME_SPEED_COUNT - 1,
		get_missionGameSpeed, set_missionGameSpeed },

	// Main-menu appearance is independent of graphics, HD packs and match rules.
	{ "UseOriginalMainMenu", OPT_WND( "CheckUseOriginalMainMenu" ), "GUI:UseOriginalMainMenu",
		OPTION_BOOL, APPLY_SHELL_REBUILD, 0, 1,
		get_m_useOriginalMainMenu, set_m_useOriginalMainMenu },

	// Start at the main menu: no EA logo, no sizzle reel (a player's suggestion of 2026-11-29).  Read
	// once at the end of GameEngine::init, so a change counts from the next launch.  Off by default.
	// On Options > Interface.
	{ "SkipIntro",								OPT_WND( "CheckSkipIntro" ), "GUI:SkipIntro",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_skipIntro, set_m_skipIntro },

	// No movie files in the campaign and the challenge: the mission's briefing movie on the load screen
	// (its voice still plays), the campaign's final victory movie and a script's full-screen movie.
	// Scripted camera scenes in the world still play.  Client only: no movie ever told the logic it
	// ended (Display::stopMovie).  Off by default.  On Options > Interface.
	{ "SkipCutscenes",						OPT_WND( "CheckSkipCutscenes" ), "GUI:SkipCutscenes",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_skipCutscenes, set_m_skipCutscenes },

	// Pixels the pointer may travel with a button held before the press stops being a click and
	// starts a selection box, a camera drag or a formation line.  Mouse.ini says 25, which is the
	// default here; a high-DPI mouse wants more and a small screen less.
	{ "DragTolerance",						OPT_WND( "SliderDragTolerance" ), "GUI:DragTolerance",
		OPTION_INT, APPLY_LIVE, 2, 50,
		get_m_dragTolerance, set_m_dragTolerance },

	// Looping world ambience - birds, wind, water, a town - on a slider of its own beside Sound FX,
	// which no longer reaches it.  AudioManager::isAmbientSound says what counts.  On Options > Audio.
	{ "AmbientVolume",						OPT_WND( "SliderAmbientVolume" ), "GUI:AmbientVolume",
		OPTION_INT, APPLY_LIVE, 0, 100,
		get_m_ambientVolume, set_m_ambientVolume },

	// One slider over the other four: music, effects, voices and ambience are each multiplied by it,
	// a unit's reply with its boost included.  Movies follow it through the voice volume.
	{ "MasterVolume",							OPT_WND( "SliderMasterVolume" ), "GUI:MasterVolume",
		OPTION_INT, APPLY_LIVE, 0, 100,
		get_m_masterVolume, set_m_masterVolume },

	// A skirmish or multiplayer match's music answers the fight: a calmer track of the side's own
	// playlist while nothing happens, a harder one when guns fire near the camera or at your forces
	// (MusicManager::update).  Off leaves the music to the map's scripts, as retail had it.
	{ "DynamicMusic",							OPT_WND( "CheckDynamicMusic" ), "GUI:DynamicMusic",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_dynamicMusic, set_m_dynamicMusic },

	// Retail's mix: no sound travel delay, air, doppler, room, occlusion, duck, limiter, battle voice
	// budget, shot folding, reply limits, zoom mix, ambience bed or music following the fight.  On by
	// default, since off is what the fork added.  The audio manager takes it up on its next pass
	// (MilesAudioManager::applyLegacySound), the room and the bed included.  Master volume, the device
	// and the speakers stay as they are.  On Options > Audio.
	{ "LegacySound",							OPT_WND( "CheckLegacySound" ), "GUI:LegacySound",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_legacySound, set_m_legacySound },

	// Silent while another window has the focus, as retail always was; off keeps the game heard
	// behind a browser or a second monitor's window.  Read at the next focus change.  On Options > Audio.
	{ "MuteInBackground",					OPT_WND( "CheckMuteInBackground" ), "GUI:MuteInBackground",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_muteInBackground, set_m_muteInBackground },

	// The cash ding each time money comes in: a supply truck's drop, an oil derrick's tick, a hacker's
	// pay (Money::deposit).  Off skips only the sound; the deposit, and the shared random stream the
	// sound would have read without advancing, are untouched.  On by default, since off is what the
	// fork added (a player's suggestion of 2026-11-28).  Read at each deposit.  On Options > Audio.
	{ "IncomeSound",							OPT_WND( "CheckIncomeSound" ), "GUI:IncomeSound",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_incomeSound, set_m_incomeSound },

	// With the move, attack move or guard key armed, a left drag over the ground spreads the
	// selection along the line drawn instead of sending everyone to one point.  On Options > Controls.
	{ "FormationDrag",						OPT_WND( "CheckFormationDrag" ), "GUI:FormationDrag",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_formationDrag, set_m_formationDrag },

	// With nothing selected the command bar shows one of your builders' buildings, and a structure put
	// down from it goes to the idle builder nearest the site.  Client only: the logic already hands a
	// placement with no qualifying selected builder to one (MSG_DOZER_CONSTRUCT), so off only takes
	// the bar away, as 1.04 had it.  The bar picks it up on its next evaluation.  On Options > Controls.
	{ "BuildWithoutWorker",				OPT_WND( "CheckBuildWithoutWorker" ), "GUI:BuildWithoutWorker",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_buildWithoutWorker, set_m_buildWithoutWorker },

	// The match on Razer hardware: the command bar on the letter keys, power on the digits,
	// superweapons on the numpad, money on the mousepad.  Only during a match; off, and in every
	// menu, the keyboard goes back to whatever Synapse wants to do with it.  On Options > Controls.
	{ "ChromaLighting",						OPT_WND( "CheckChromaLighting" ), "GUI:ChromaLighting",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_chromaLighting, set_m_chromaLighting },

	// Percent of the speed the menu slides and fades were authored at. 100 is what the artists
	// drew; higher gets you through the shell faster, and nothing about a menu animation is worth
	// waiting for on the four hundredth launch.  On Options > Interface.
	{ "MenuTransitionSpeed",			OPT_WND( "SliderMenuTransitionSpeed" ), "GUI:MenuTransitionSpeed",
		OPTION_INT, APPLY_LIVE, 25, 400,
		get_m_menuTransitionSpeed, set_m_menuTransitionSpeed },

	// Loading-screen audio cache and optional backend shader/pipeline warmup; next map.
	{ "AssetPreloading", OPT_WND( "CheckAssetPreloading" ), "GUI:AssetPreloading",
		OPTION_BOOL, APPLY_NEXT_MAP, 0, 1,
		get_m_assetPreloading, set_m_assetPreloading },

	// 0 bilinear, 1 trilinear, 2 anisotropic. Retail shipped bilinear with point mip selection,
	// which is a 2003 fill-rate budget and is why distant ground shimmers; 0 is the default, and 2 is
	// what the presets from Medium up fill in. Accept rebuilds the filter table with both choices.
	{ "TextureFilter",						OPT_WND( "ComboBoxTextureFilter" ), "GUI:TextureFilter",
		OPTION_ENUM, APPLY_RENDERER, 0, TEXTURE_FILTER_MODE_COUNT - 1,
		get_m_textureFilterMode, set_m_textureFilterMode },

	// Samples anisotropic filtering may take. 0 means whatever the card offers, capped at 16, and
	// asking for more than the card has still gets you the card's answer. Only read when the filter
	// above is anisotropic.
	{ "Anisotropy",								OPT_WND( "SliderAnisotropy" ), "GUI:Anisotropy",
		OPTION_INT, APPLY_RENDERER, 0, 16,
		get_m_anisotropyLevel, set_m_anisotropyLevel },

	// Five rows used to sit here: the placement range ring, workers returning to supply, detailed
	// build tooltips, the HUD overlay and replay archiving.  Every one of them is now on for
	// everybody, decided in GlobalData's constructor, so there is nothing left to load or save.
	// Grid placement, snap-to-45 building rotation and the nudge left with them and came back to
	// Options > Controls, above, off until ticked.

	// Glow: off, low, medium, high, ultra.  Off is the default, set in GlobalData's
	// constructor.  The key is "Bloom", not "Glow" or "BloomLevel" - it predates the levels and an
	// Options.ini in the wild already spells it this way.  The "What Glows" threshold row that sat
	// under it is gone: a lower threshold only ever bloomed the buildings and the sand, so the
	// level decides it, and a BloomThreshold line an older Options.ini kept is ignored.
	{ "Bloom",										OPT_WND( "ComboBoxBloom" ), "GUI:Bloom",
		OPTION_ENUM, APPLY_LIVE, 0, BLOOM_LEVEL_COUNT - 1,
		get_bloomLevel, set_bloomLevel },

	// Fullscreen, borderless or windowed.  The old Windowed flag in GameData.ini seeds this and is
	// then derived back from it, so the device layer keeps reading the boolean it always read.
	// The window's style at startup is still settled by CreateWindow in WinMain, which runs before
	// the engine exists and reads this key itself through EarlyOptions.h; changing it while the game
	// is up restyles that window and rebuilds the device (W3DDisplay::setDisplayMode).
	{ "WindowMode",								OPT_WND( "ComboBoxWindowMode" ), "GUI:WindowMode",
		OPTION_ENUM, APPLY_DEVICE_RESET, 0, WINDOW_MODE_COUNT - 1,
		get_m_windowMode, set_m_windowMode },

	// How fullscreen fills a monitor whose shape the picture does not have: stretched, or the
	// picture's own shape with black bars.  The monitor keeps its mode and DX8Wrapper places the
	// window (Apply_Fullscreen_Display); W3DDisplay::setDisplayMode pushes the choice in.
	{ "FullscreenScaling",				OPT_WND( "ComboBoxFullscreenScaling" ), "GUI:FullscreenScaling",
		OPTION_ENUM, APPLY_DEVICE_RESET, 0, FULLSCREEN_SCALING_COUNT - 1,
		get_m_fullscreenScaling, set_m_fullscreenScaling },

	// Per-axis 3D scale. Presets can lower it without resizing the window or HUD.
	{ "RenderScale", OPT_WND( "SliderRenderScale" ), "GUI:RenderScale",
		OPTION_INT, APPLY_LIVE, 50, 100,
		get_m_renderScale, set_m_renderScale },

	// The menu and saved preferences share the same limit. Older 16x selections
	// load as 8x on SDL GPU through the normal option clamp.
	{ "MSAA",											OPT_WND( "ComboBoxMSAA" ), "GUI:MSAA",
#if defined(ZH_RENDERER_SDL_GPU)
		OPTION_ENUM, APPLY_RENDERER, 0, OPTION_MSAA_LEVEL_COUNT - 1,
#else
		OPTION_ENUM, APPLY_RESTART, 0, OPTION_MSAA_LEVEL_COUNT - 1,
#endif
		get_m_msaaLevel, set_m_msaaLevel },

	// Synchronize presentation with the monitor. Accept resets the display.
	{ "VSync",										OPT_WND( "CheckVSync" ), "GUI:VSync",
		OPTION_BOOL, APPLY_DEVICE_RESET, 0, 1,
		get_m_vsync, set_m_vsync },

	// A ceiling on the pictures a second, for a card that runs hot drawing hundreds of them (GitHub
	// #149).  GameEngine::execute waits out the rest of each picture's time after the present; the
	// logic is paced by its own clock and the cap never goes under the logic's rate.  Off is the
	// uncapped picture in a match; the shell and its menus hold 60 under Off (#153) and the picked
	// limit otherwise.
	{ "FrameRateLimit",						OPT_WND( "ComboBoxFrameRateLimit" ), "GUI:FrameRateLimit",
		OPTION_ENUM, APPLY_LIVE, 0, FRAME_RATE_LIMIT_COUNT - 1,
		get_m_frameRateLimit, set_m_frameRateLimit },

	{ "BackgroundFrameRateLimit",	OPT_WND( "ComboBoxBackgroundFrameRateLimit" ), "GUI:BackgroundFrameRateLimit",
		OPTION_ENUM, APPLY_LIVE, 0, BACKGROUND_FRAME_RATE_LIMIT_COUNT - 1,
		get_m_backgroundFrameRateLimit, set_m_backgroundFrameRateLimit },

#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
    // The options menu validates a pending enable on the active graphics device.
    { "UseHardwareRayTracing", OPT_WND( "CheckUseHardwareRayTracing" ), "GUI:UseHardwareRayTracing",
        OPTION_BOOL, APPLY_LIVE, 0, 1,
        get_m_useHardwareRayTracing, set_m_useHardwareRayTracing },
#endif

	// Water selects a complete surface path, including geometry and reflections. The water
	// object applies it at the next frame boundary, including while the options menu is paused.
	{ "WaterStyle", OPT_WND( "ComboBoxWaterStyle" ), "GUI:WaterStyle",
		OPTION_ENUM, APPLY_LIVE, 0, WATER_STYLE_COUNT - 1,
		get_m_waterStyle, set_m_waterStyle },

	// Modern water reads the mode each frame and refreshes its reflection target on a change.
	// Keep this independent of WaterStyle so Classic can retain a choice for a later Modern switch.
	// One experimental path-tracing selection uses the global hardware opt-in when available.
	{ "WaterReflection", OPT_WND( "ComboBoxWaterReflection" ), "GUI:WaterReflection",
		OPTION_ENUM, APPLY_LIVE, 0, WATER_REFLECTION_COUNT - 1,
		get_m_waterReflection, set_m_waterReflection },

	{ "WaterReflectionEnabled", OPT_WND( "CheckWaterReflectionEnabled" ), "GUI:WaterReflectionEnabled",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_waterReflectionEnabled, set_m_waterReflectionEnabled },

	{ "FloodPhysics", OPT_WND( "CheckFloodPhysics" ), "GUI:FloodPhysics",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_floodPhysics, set_m_floodPhysics },

	// Modern water publishes the profile at a frame boundary and rebuilds profile-dependent caches.
	{ "WaterShoreWaveTurning", OPT_WND( "CheckWaterShoreWaveTurning" ), "GUI:WaterShoreWaveTurning",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_waterShoreWaveTurning, set_m_waterShoreWaveTurning },

	{ "WaterWaveFiltering", OPT_WND( "CheckWaterWaveFiltering" ), "GUI:WaterWaveFiltering",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_waterWaveFiltering, set_m_waterWaveFiltering },

	{ "WaterFftResolution", OPT_WND( "ComboBoxWaterFftResolution" ), "GUI:WaterFftResolution",
		OPTION_ENUM, APPLY_LIVE, 0, WATER_FFT_RESOLUTION_COUNT - 1,
		get_m_waterFftResolution, set_m_waterFftResolution },

	{ "WaterShadingResolution", OPT_WND( "ComboBoxWaterShadingResolution" ), "GUI:WaterShadingResolution",
		OPTION_ENUM, APPLY_LIVE, 0, WATER_SHADING_RESOLUTION_COUNT - 1,
		get_m_waterShadingResolution, set_m_waterShadingResolution },

	{ "WaterRefractionQuality", OPT_WND( "ComboBoxWaterRefractionQuality" ), "GUI:WaterRefractionQuality",
		OPTION_ENUM, APPLY_LIVE, 0, WATER_REFRACTION_QUALITY_COUNT - 1,
		get_m_waterRefractionQuality, set_m_waterRefractionQuality },

	{ "WaterReflectionDetail", OPT_WND( "ComboBoxWaterReflectionDetail" ), "GUI:WaterReflectionDetail",
		OPTION_ENUM, APPLY_LIVE, 0, WATER_REFLECTION_DETAIL_COUNT - 1,
		get_m_waterReflectionDetail, set_m_waterReflectionDetail },

	// Shallow shelves and ruins show through the sea where the map's authored opacity hid them;
	// broad flat basins and deep water keep it (the SDL Modern water only, off under Classic graphics,
	// never on rivers).  An opt-in independent of the wave controls.
	{ "UnderwaterClarity", OPT_WND( "CheckUnderwaterClarity" ), "GUI:UnderwaterClarity",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_underwaterClarity, set_m_underwaterClarity },

	// Client appearance only; hazard area, lifetime and damage remain unchanged.
	{ "CloudStyle", OPT_WND( "ComboBoxCloudStyle" ), "GUI:CloudStyle",
		OPTION_ENUM, APPLY_LIVE, 0, CLOUD_STYLE_COUNT - 1,
		get_m_cloudStyle, set_m_cloudStyle },

	// The renderer can switch modes without remounting the artwork archives.
	{ "ClassicGraphics",					OPT_WND( "CheckClassicGraphics" ), "GUI:ClassicGraphics",
		OPTION_BOOL, APPLY_RENDERER, 0, 1,
		get_m_classicGraphics, set_m_classicGraphics },

	// Bundled portraits can also be selected independently of graphics quality.
	{ "HDPortraits", OPT_WND("CheckHDPortraits"), "GUI:HDPortraits",
		OPTION_BOOL, APPLY_RESTART, 0, 1, get_m_hdPortraits, set_m_hdPortraits },

	// Who wears a health bar: everyone, everyone hurt, only the selection, or nobody.  Read every
	// frame by the drawable that is about to draw one, so changing it shows immediately.
	{ "HealthBars",								OPT_WND( "ComboBoxHealthBars" ), "GUI:HealthBars",
		OPTION_ENUM, APPLY_LIVE, 0, HEALTH_BAR_MODE_COUNT - 1,
		get_m_healthBarMode, set_m_healthBarMode },

	// What a health bar is coloured by: 0 the health, green through yellow to red as retail drew it,
	// 1 the owner's player colour.  On Options > Interface under Health Bars.  Read every frame by
	// Drawable::drawHealthBar, and a disabled unit keeps its blue either way.
	{ "HealthBarColors",					OPT_WND( "ComboBoxHealthBarColors" ), "GUI:HealthBarColors",
		OPTION_ENUM, APPLY_LIVE, 0, HEALTH_BAR_COLORS_COUNT - 1,
		get_m_healthBarColors, set_m_healthBarColors },

	// Hidden migration key, kept so writing Options.ini replaces retired layout values with 2.
	// Graphics, keyboard mapping and display scaling remain independent preferences.
	{ "HudLayout", "", "",
		OPTION_ENUM, APPLY_SHELL_REBUILD, HUD_LAYOUT_RETAIL, HUD_LAYOUT_RETAIL,
		get_m_hudLayout, set_m_hudLayout },

	{ "HudScale", OPT_WND( "SliderHudScale" ), "GUI:HudScale",
		OPTION_INT, APPLY_SHELL_REBUILD, 0, HUD_SCALE_COUNT - 1,
		get_m_hudScale, set_m_hudScale },
	{ "HudAccent", OPT_WND( "ComboBoxHudAccent" ), "GUI:HudAccent",
		OPTION_ENUM, APPLY_LIVE, 0, HUD_ACCENT_COUNT - 1,
		get_m_hudAccent, set_m_hudAccent },

	{ "HudPlacement", OPT_WND( "ComboBoxHudPlacement" ), "GUI:HudPlacement",
		OPTION_ENUM, APPLY_SHELL_REBUILD, 0, HUD_PLACEMENT_COUNT - 1,
		get_m_hudPlacement, set_m_hudPlacement },

	// Grid Keys, Age of Empires IV's grid hotkeys (the owner's, 2026-11-27): every command button
	// pressed by where it stands.  Under Key Grid that is its place's letter (HOTKEY_SCHEME_GRID); on the
	// other layouts the bar's window slots, Q W E R T Y U over A S D F G H J (HotKeyManager's
	// commandBarGridKey, what Hotkeys.ini's CommandBarGrid block turns on too).  Off by default; the menu
	// ticks it when Key Grid is picked and clears it when another layout is (OptionsMenuHotkeys.cpp).
	// After HudLayout, so both lines are read before the scheme is used.  Client only.
	{ "GridKeys",									OPT_WND( "CheckGridKeys" ), "GUI:GridKeys",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_gridKeys, set_m_gridKeys },

	// How wide the interface may spread, for either layout: the whole screen, or a centred 21:9 or
	// 16:9 area on a screen wider than that, the world still drawn edge to edge (HudAreaForScreen).
	{ "HudWidth",									OPT_WND( "ComboBoxHudWidth" ), "GUI:HudWidth",
		OPTION_ENUM, APPLY_SHELL_REBUILD, 0, HUD_WIDTH_COUNT - 1,
		get_m_hudWidth, set_m_hudWidth },

	// Which keyboard: 0 Classic, today's keys, 1 Red Alert, Red Alert 2's defaults fitted to this game
	// in its own HotkeysRedAlert.ini (docs/plans/HOTKEY-SCHEME-RA.md).  Live: Accept reloads the keys.
	{ "HotkeyScheme",							OPT_WND( "ComboBoxHotkeyScheme" ), "GUI:HotkeyScheme",
		OPTION_ENUM, APPLY_LIVE, 0, HOTKEY_SCHEME_COUNT - 1,
		get_m_hotkeyScheme, set_m_hotkeyScheme },

	// Whose colour a player is drawn in.  Purely local: the match still agrees on the lobby's
	// colours and this only changes what this screen puts on top of them, so two people in the same
	// game can run different schemes.
	{ "PlayerColors",							OPT_WND( "ComboBoxPlayerColors" ), "GUI:PlayerColors",
		OPTION_ENUM, APPLY_LIVE, 0, PLAYER_COLOR_SCHEME_COUNT - 1,
		get_m_playerColorScheme, set_m_playerColorScheme },

	// The line from each selected unit to where it is going, with every point of a shift queue after
	// it.  The list is rebuilt from the units every frame, so turning it off takes the lines away at
	// once and turning it back on shows the orders already given.
	{ "OrderLines",								OPT_WND( "CheckOrderLines" ), "GUI:OrderLines",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_showOrderLines, set_m_showOrderLines },

	{ "RallyPointStyle", OPT_WND( "ComboBoxRallyPointStyle" ), "GUI:RallyPointStyle",
		OPTION_ENUM, APPLY_LIVE, 0, RALLY_POINT_STYLE_COUNT - 1,
		get_m_rallyPointStyle, set_m_rallyPointStyle },

	// The line from each aircraft in the air down to the ground under it.  Drawn fresh every frame, so
	// the box takes it away at once.  On by default, unlike the rows around it: the owner wants it seen
	// and left for the player who finds it noise to turn off.  No row in the quality table, it is not
	// a picture setting.
	{ "AircraftAltitudeLine",			OPT_WND( "CheckAircraftAltitudeLine" ), "GUI:AircraftAltitudeLine",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_aircraftAltitudeLine, set_m_aircraftAltitudeLine },

	// Keep the saved yes/no preference. Classic (no) uses the selection flash and health bar.
	// Modern (yes) adds W3DWaypointBuffer's unit rings and building outlines.
	{ "SelectionOutlines",				OPT_WND( "ComboBoxSelectionOutlines" ), "GUI:SelectionOutlines",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_selectionOutlines, set_m_selectionOutlines },

	// The box in the top right corner: the match clock, the frame rates and, in a network game, the
	// connection.  Off, the superweapon timers move up into the corner it leaves.  A key of its own
	// and not ShowHudOverlay, which left this catalog on purpose: an Options.ini from before that
	// still says "no" under the old name.
	{ "ShowNetBox",								OPT_WND( "CheckNetBox" ), "GUI:NetBox",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_showNetBox, set_m_showNetBox },
	// The income beside the money on the command bar, over the last half minute: off, the default,
	// per second or per minute, the second for a supply line that reads "+2/s" either way at $135 a
	// minute (GitHub #15).  A new key: the launcher's old IncomeRate row counted 0 as per second,
	// and a line left from it stays a key nothing reads.  Client only, no quality row.
	{ "IncomeReadout",						OPT_WND( "ComboBoxIncomeReadout" ), "GUI:IncomeReadout",
		OPTION_ENUM, APPLY_LIVE, 0, INCOME_READOUT_COUNT - 1,
		get_m_incomeReadout, set_m_incomeReadout },

	// The radar's size, in percent of what the bar gives it.  It grows up and to the right from the
	// bar's bottom left corner, the rest of the bar staying as it is, so a map wider than the room
	// beside it is letterboxed as before.  ControlBar::update refits it when the value moves, so
	// Accept in a match shows it at once.  100 is the bar as it always was.  On Options > Interface.
	{ "MinimapSize",							OPT_WND( "SliderMinimapSize" ), "GUI:MinimapSize",
		OPTION_INT, APPLY_LIVE, 100, 200,
		get_m_minimapSize, set_m_minimapSize },

	// The row of slots over a building that holds troops is drawn empty too: ten grey boxes over a
	// Barracks nobody is healing in.  Off, a building wears its slots only while somebody is inside.
	// Vehicles keep theirs either way, where an empty row is how much the transport carries.
	{ "EmptyBuildingPips",				OPT_WND( "CheckEmptyBuildingPips" ), "GUI:EmptyBuildingPips",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_showEmptyBuildingPips, set_m_showEmptyBuildingPips },

	// In a network game each ally's camera is a thin box of their colour on the minimap and their mouse
	// a dot.  Off, neither end happens: nothing is sent and nothing is drawn, so a player who does not
	// want to be watched turns it off on their own machine.  On by default at the owner's word.
	{ "AllyViews",								OPT_WND( "CheckAllyViews" ), "GUI:AllyViews",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_showAllyViews, set_m_showAllyViews },

	// A unit or building that takes damage lights up red for a blink, through the selection flash's
	// envelope (Drawable::updateDrawable watches the body's last damage frame).  Off by default, as
	// every row the fork adds.  Client only: logic never reads it, so two players in one match can
	// differ.  Not a graphics look, so Classic Graphics leaves it alone and it has no quality row.
	{ "HitFlash",									OPT_WND( "CheckHitFlash" ), "GUI:HitFlash",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_hitFlash, set_m_hitFlash },

	// The damage a hit did rises over the struck unit or building as a red figure, on the money text's
	// floating line (Drawable::updateDrawable gathers the body's health drop).  Off by default.  Client
	// only, like Hit Flash, and drawn only on ground the screen's player sees clear.
	{ "DamageNumbers",						OPT_WND( "CheckDamageNumbers" ), "GUI:DamageNumbers",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_damageNumbers, set_m_damageNumbers },

	// The idle worker key and buttons centre the camera on the worker they pick, every press, on every
	// layout (InGameUI::selectNextIdleWorker reads it).  On by default: that is the original game, and
	// off is the fork's camera-stays-put, which Classic's bar still overrides.  Client only, no quality row.
	{ "IdleWorkerCamera",					OPT_WND( "CheckIdleWorkerCamera" ), "GUI:IdleWorkerCamera",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_idleWorkerCamera, set_m_idleWorkerCamera },

	// Which language the words are in.  English is the string table the game shipped with, and every
	// other entry is a translation laid over it, so a line the translation lacks stays English.  The
	// table is built once while the game starts: a new language is on screen from the next launch.
	// Purely local, like the colours above - two players in one match can read it in two languages.
	{ "TextLanguage",							OPT_WND( "ComboBoxLanguage" ), "GUI:Language",
		OPTION_ENUM, APPLY_RESTART, 0, TEXT_LANGUAGE_COUNT - 1,
		get_m_textLanguage, set_m_textLanguage },

	// The Effects page.  These four sat in GameData.ini with no control, all off.  Each is read when the
	// thing that casts the shadow is made (fillShadowInfoFromTemplate, promoteSkinShadowToVolume), so a
	// change shows on the next map rather than on the units already standing there - except smoke
	// clouds, which ask every frame.
	{ "UseShadowVolumesForSkins",	OPT_WND( "CheckInfantryShadows" ), "GUI:InfantryShadows",
		OPTION_BOOL, APPLY_NEXT_MAP, 0, 1,
		get_m_useShadowVolumesForSkins, set_m_useShadowVolumesForSkins },

	{ "ShadowsForProjectiles",		OPT_WND( "CheckProjectileShadows" ), "GUI:ProjectileShadows",
		OPTION_BOOL, APPLY_NEXT_MAP, 0, 1,
		get_m_shadowsForProjectiles, set_m_shadowsForProjectiles },

	{ "ShadowsForProps",					OPT_WND( "CheckPropShadows" ), "GUI:PropShadows",
		OPTION_BOOL, APPLY_NEXT_MAP, 0, 1,
		get_m_shadowsForProps, set_m_shadowsForProps },

	{ "ShadowsForParticles",			OPT_WND( "CheckParticleShadows" ), "GUI:ParticleShadows",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_shadowsForParticles, set_m_shadowsForParticles },

	// Smoke and dust in the sun's map: a cloud shades the ground, the units and the smoke behind it
	// by how thick it is, and darkens on its own far side.  Read by the shadow pass every frame.  On
	// Options > Effects; -novolumetricsmoke turns it off for a run.
	{ "VolumetricSmokeShadows",		OPT_WND( "CheckVolumetricSmoke" ), "GUI:VolumetricSmoke",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_volumetricSmokeShadows, set_m_volumetricSmokeShadows },

	// The shadows of passing clouds scrolled over the terrain.  It used to belong to the detail
	// preset, which turned it off at Low and gave no other way to; now applying a preset leaves it
	// alone and GameData.ini's Yes holds until Options.ini says otherwise.  The terrain asks every
	// frame.  Its control is EA's CheckCloudShadows: the quality slider sets it like any other box, and
	// the menu reads it by hand and saves it at every detail level.
	{ "UseCloudMap",							"", "",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_useCloudMap, set_m_useCloudMap },

	// Classic or Reforged light.  Reforged rebalances each map's lights as the map loads (so a change
	// shows on the next map), deepens the sun's shadow to match and grades the picture,
	// which follows the setting every frame.  ClassicGraphics forces Classic.  On Options > Graphics;
	// -lighting picks it for one run.
	{ "LightingStyle",						OPT_WND( "ComboBoxLightingStyle" ), "GUI:LightingStyle",
		OPTION_ENUM, APPLY_NEXT_MAP, 0, LIGHTING_STYLE_COUNT - 1,
		get_m_lightingStyle, set_m_lightingStyle },

	// Smoke lit by the fire beside it.  On Options > Effects; -nosmokefirelight turns it off for a run.
	{ "SmokeFireLighting",				OPT_WND( "CheckSmokeFireLighting" ), "GUI:SmokeFireLighting",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_smokeFireLighting, set_m_smokeFireLighting },

	// The fork's smoke-trailing blast fragments.  Off, every system marked ExplosionDebrisTrail in
	// ParticleSystemReforged.ini is destroyed as it is made, which leaves the retail explosions.  On
	// Options > Effects.
	{ "DebrisTrails",							OPT_WND( "CheckDebrisTrails" ), "GUI:DebrisTrails",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_explosionDebrisTrails, set_m_explosionDebrisTrails },

	// Warm light adds a low late afternoon sun to each map's lights as the map loads (WorldHeightMap), so it waits
	// for the next map, and a light still haze over low ground, pushed every frame
	// (W3DShaderManager).  Team glow marks a house colour mesh as it is recoloured for its side,
	// which happens as a map's models are made.  On Options > Graphics.
	{ "MapLight",									OPT_WND( "CheckMapLight" ), "GUI:MapLight",
		OPTION_BOOL, APPLY_NEXT_MAP, 0, 1,
		get_m_mapLight, set_m_mapLight },

	{ "TeamGlow",									OPT_WND( "CheckTeamGlow" ), "GUI:TeamGlow",
		OPTION_BOOL, APPLY_NEXT_MAP, 0, 1,
		get_m_teamGlow, set_m_teamGlow },

	// Foam, a shore band and the sun's shadow on rivers and lakes; the water asks every frame.  Off
	// under Classic graphics too. On Options > Water beside Soft Shorelines.
	{ "WaterFoam",								OPT_WND( "CheckWaterFoam" ), "GUI:WaterFoam",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_waterFoam, set_m_waterFoam },

	// The tree pass draws swaying grass on full-detail terrain in Modern graphics.
	{ "GroundFoliage",						OPT_WND( "CheckGroundFoliage" ), "GUI:GroundFoliage",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_groundFoliage, set_m_groundFoliage },

	{ "EnhancedGrass",						OPT_WND( "ComboBoxEnhancedGrass" ), "GUI:EnhancedGrass",
		OPTION_ENUM, APPLY_LIVE, GRASS_OFF, GRASS_QUALITY_COUNT - 1,
		get_m_grassQuality, set_m_grassQuality },

	{ "InteractiveVegetation",		OPT_WND( "CheckInteractiveVegetation" ), "GUI:InteractiveVegetation",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_interactiveVegetation, set_m_interactiveVegetation },

	{ "EnhancedTrees",						OPT_WND( "CheckEnhancedTrees" ), "GUI:EnhancedTrees",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_enhancedTrees, set_m_enhancedTrees },

	{ "LeafLightingMotion",					OPT_WND( "CheckLeafLightingMotion" ), "GUI:LeafLightingMotion",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_leafLightingMotion, set_m_leafLightingMotion },

	// The ground's tiles lit by the map's sun as relief made from their own pixels as the map loads,
	// and the higher texel winning where two textures blend (TERRAIN_RELIEF_SAMPLING).  Read by the
	// terrain draw every frame. Requires per-pixel sunlight and Modern graphics.
	{ "TerrainRelief",						OPT_WND( "CheckTerrainRelief" ), "GUI:TerrainRelief",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_terrainRelief, set_m_terrainRelief },

	// A dying soldier goes limp and falls by the last hit instead of playing his death animation.
	// W3DRagdoll asks at each death, so a switch mid-match reaches the next one and a body already
	// falling finishes.  Client only: the logic never reads it, and the dead object is the same with
	// it on or off. Off under Classic graphics unless overridden with -ragdoll.
	{ "Ragdoll",									OPT_WND( "CheckRagdoll" ), "GUI:Ragdoll",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_ragdoll, set_m_ragdoll },

	// Craters and a building's stain on the terrain, fading over minutes, and darker treads.  The
	// shared scorch buffer draws them in Modern graphics.
	// On Options > Effects; accepting a change applies it to the current match.
	{ "GroundMarks",							OPT_WND( "CheckGroundMarks" ), "GUI:GroundMarks",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_groundMarks, set_m_groundMarks },

	// Burning buildings, wrecks and blasts as flickering point lights on the ground, walls and units.
	// The particle draw asks every frame. Requires per-pixel lighting and Modern graphics.
	{ "Firelight",								OPT_WND( "CheckFirelight" ), "GUI:Firelight",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_firelight, set_m_firelight },

	// Models take the map's ambient from the sky above and the ground below instead of evenly.  The
	// scene hands it to the backend every frame. Off under Classic graphics.
	{ "HemiAmbient",							OPT_WND( "CheckHemiAmbient" ), "GUI:HemiAmbient",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_hemiAmbient, set_m_hemiAmbient },

	// Corners and the ground under what stands on it darken.  The scene reads it every frame.  Off under
	// Classic graphics.
	{ "AmbientOcclusion",					OPT_WND( "CheckAmbientOcclusion" ), "GUI:AmbientOcclusion",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_ambientOcclusion, set_m_ambientOcclusion },

	// Sunlight caught in a low dust layer between buildings and trees, and a glare toward the sun's
	// bearing, marched against the sun's shadow map.  W3DShaderManager pushes it every frame, and no sim
	// reads it. Requires the Modern sun shadow map.
	{ "SunShafts",								OPT_WND( "ComboBoxSunShafts" ), "GUI:SunShafts",
		OPTION_ENUM, APPLY_LIVE, 0, SUN_SHAFTS_LEVEL_COUNT - 1,
		get_m_sunShafts, set_m_sunShafts },

	// All aircraft wash over land and water, and crash visuals.  A live client preference available in
	// both graphics modes; quality presets leave the player's choice alone.  On Options > Effects.
	{ "AircraftSurfaceEffects", OPT_WND( "CheckAircraftSurfaceEffects" ), "GUI:AircraftSurfaceEffects",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_aircraftSurfaceEffects, set_m_aircraftSurfaceEffects },

	// Rain, blowing sand or snow by the map's ground, and a wind on trees and smoke.  Read every frame, and
	// no sim reads it, so two players may differ. Off under Classic graphics. On Options > Effects.
	{ "Weather",							OPT_WND( "CheckWeather" ), "GUI:Weather",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_weatherEffects, set_m_weatherEffects },

	// Original water shows splashes from general impacts. AircraftEffects also reads this switch for
	// aircraft impact particles on either water style and for low jet spray on SDL Modern water.
	{ "WaterSplashes",						OPT_WND( "CheckWaterSplashes" ), "GUI:WaterSplashes",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_waterSplashes, set_m_waterSplashes },

	// The far ground fades toward the horizon and what the frame left empty takes a sky.  Read every frame,
	// and no sim reads it. Off under Classic graphics. On Options > Graphics, under Warm Light:
	// Effects is full.
	{ "Atmosphere",								OPT_WND( "CheckAtmosphere" ), "GUI:Atmosphere",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_atmosphere, set_m_atmosphere },

	// A building's last model goes into the ground: StructureCollapse.cpp moves a copy no drawable owns,
	// and no sim reads it. Off under Classic graphics.
	{ "StructureCollapse",				OPT_WND( "CheckStructureCollapse" ), "GUI:StructureCollapse",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_structureCollapse, set_m_structureCollapse },

	// Models drawn between their last two logic ticks on a display faster than the logic; a display no
	// faster than the logic shows no change.  On by default while the logic ticks slower than 60 a second
	// (GlobalData.cpp).  Read every picture by W3DDisplay's smoothMotionBegin, and no sim reads it.  The
	// key is the one the launcher offered once; a line it left behind is the player's choice.
	// -nosmoothmotion and -smoothmotion beat it for a run.  On Options > Display, under Picture.
	{ "SmoothMotion",							OPT_WND( "CheckSmoothMotion" ), "GUI:SmoothMotion",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_smoothMotion, set_m_smoothMotion },

	// What passes white keeps its colour on the way to the eight bit screen; no HDR monitor output.  The
	// post chain is told every frame. Classic graphics has no half float scene.
	{ "InternalHdr",							OPT_WND( "CheckInternalHdr" ), "GUI:InternalHdr",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_internalHdr, set_m_internalHdr },

	// One shared switch. Classic keeps the original heat smudges and Modern adds particle distortion.
	{ "HeatHaze",									OPT_WND( "CheckHeatHaze" ), "GUI:HeatHaze",
		OPTION_BOOL, APPLY_LIVE, 0, 1,
		get_m_useHeatEffects, set_m_useHeatEffects },

	{ "ModelDetail", OPT_WND( "ComboBoxModelDetail" ), "GUI:ModelDetail",
		OPTION_ENUM, APPLY_LIVE, 0, 4,
		get_m_modelDetail, set_m_modelDetail },

	// The size of the sun's depth map.  The shadow pass asks for it every frame and the backend makes
	// the map again when the size changes, so a new level shows on the next frame.  On Options >
	// Effects. Classic graphics draws no sun shadow map.
	{ "ShadowQuality",						OPT_WND( "ComboBoxShadowQuality" ), "GUI:ShadowQuality",
		OPTION_ENUM, APPLY_LIVE, 0, SHADOW_QUALITY_COUNT - 1,
		get_m_shadowQuality, set_m_shadowQuality },

	// -smoke and -particlebounce as settings.  Both are spent on the particle system templates while
	// the particle manager starts, so they wait for the next launch.  The command line is parsed after
	// this catalog loads, so either switch still wins for the one run it is given.
	{ "Smoke",										OPT_WND( "ComboBoxSmoke" ), "GUI:Smoke",
		OPTION_ENUM, APPLY_RESTART, 0, SMOKE_LEVEL_COUNT - 1,
		get_smokeLevel, set_smokeLevel },

	{ "ParticleBounce",						OPT_WND( "CheckParticleBounce" ), "GUI:ParticleBounce",
		OPTION_BOOL, APPLY_RESTART, 0, 1,
		get_m_particleGroundBounce, set_m_particleGroundBounce },

	// Where the Performance / Quality slider stands.  The slider fills in the other controls and each
	// of them saves itself; a detail preset puts it on the preset's step whatever this says.  Under
	// Custom, GameLODManager takes the particle ring size, which has no control, from the
	// preset at or below this step.
	{ "GraphicsQuality",					OPT_WND( "SliderGraphicsQuality" ), "GUI:GraphicsQuality",
		OPTION_INT, APPLY_LIVE, 0, GRAPHICS_QUALITY_STEPS - 1,
		get_m_graphicsQuality, set_m_graphicsQuality },

	{ NULL, NULL, NULL, OPTION_BOOL, APPLY_LIVE, 0, 0, NULL, NULL }
};

const Int TheOptionCatalogCount = (sizeof( TheOptionCatalog ) / sizeof( TheOptionCatalog[ 0 ] )) - 1;

//-----------------------------------------------------------------------------
// The Performance / Quality slider, described in OptionsCatalog.h.
//
// Low, Medium, High and Ultra are steps 0, 4, 7 and 10. Some water controls list their
// best option first, so the entry numbers for those rows decrease as quality rises.
// The menu fills in a column and saves the player's choices on Accept. Older Modern
// High and Ultra profiles pick up the current column once when the presets change.
//
// costMs records the savings from lowering one setting with the rest at maximum
// in a 900-unit, four-army fight at 1920x1080 on a GeForce RTX 2060 (Direct3D 11,
// 2026-10-25). Zero includes unmeasured settings and differences below 0.15 ms.
// The slider leaves controls locked by the current device or graphics mode alone.
//
// The effects added on 2026-10-31 start above High.
// Their costs are GPU means past frame 600, on against off in two pairs on
// trailer chaos (water splashes on constant shelling), rows under 0.15 ms again written 0.  Weather
// and Atmosphere change a map's mood, and Atmosphere, Firelight and StructureCollapse still carry
// faults listed in docs/plans/TODO.md, so those three wait for Ultra.
//
// Trees retain EA's memory check. Ultra also sets the independent portrait and marker
// preferences. A negative entry leaves that choice alone at other steps.
//-----------------------------------------------------------------------------
const Int TheGraphicsQualityAnchors[] = { 0, 4, 7, 10 };

Int maxGraphicsQualityStep( Bool classic )
{
	return TheGraphicsQualityAnchors[STATIC_GAME_LOD_ULTRA] - (classic ? 1 : 0);
}

const GraphicsQualityRow TheGraphicsQualityTable[] =
{
	// control, cost, step:			 0     1     2     3     4     5     6     7     8     9    10
	{ "SliderRenderScale",			0.0f,  {   65,   65,   70,   70,   75,   85,   90,  100,  100,  100,  100 } },
	{ "ComboBoxLightingStyle",	0.0f,  {    1,    1,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckGroundLighting",		0.0f,  {    0,    1,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckSmoothWater",				0.0f,  {    0,    1,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckCloudShadows",			0.0f,  {    0,    1,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckExtraAnimations",		0.0f,  {    0,    1,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckTreeSway",					0.0f,  {    0,    1,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "Check2DShadows",					0.0f,  {    0,    0,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckProjectileShadows",	0.0f,  {    0,    0,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckDebrisTrails",			0.0f,  {    0,    0,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckSmokeFireLighting",	0.0f,  {    0,    0,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckTeamGlow",					0.0f,  {    0,    0,    0,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckWaterFoam",					0.0f,  {    0,    0,    0,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "ComboBoxCloudStyle",			0.0f,  {    0,    0,    0,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckParticleBounce",		0.0f,  {    0,    0,    0,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckInfantryShadows",		0.0f,  {    0,    0,    0,    0,    0,    1,    1,    1,    1,    1,    1 } },
	{ "CheckVolumetricSmoke",		0.0f,  {    0,    0,    0,    0,    0,    1,    1,    1,    1,    1,    1 } },
	{ "ComboBoxMSAA",						0.0f,  {    0,    0,    0,    0,    0,    1,    1,    2,    2,    3,    OPTION_MSAA_LEVEL_COUNT - 1 } },
	{ "CheckNoDynamicLOD",			0.0f,  {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    1 } },
	{ "CheckInternalHdr",				0.0f,  {    0,    0,    0,    0,    0,    0,    0,    0,    1,    1,    1 } },
	{ "CheckHemiAmbient",				0.0f,  {    0,    0,    0,    0,    0,    0,    0,    0,    1,    1,    1 } },
	{ "CheckStructureCollapse",	0.0f,  {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    1 } },
	{ "CheckInteractiveVegetation",	0.0f,  {    0,    0,    0,    0,    0,    0,    0,    1,    1,    1,    1 } },
	{ "CheckGroundFoliage",			0.0f,  {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    1 } },
	{ "ComboBoxEnhancedGrass",		0.0f,  {    0,    0,    0,    0,    1,    1,    1,    2,    2,    2,    3 } },
	{ "CheckEnhancedTrees",			0.0f,  {    0,    0,    0,    0,    0,    0,    0,    1,    1,    1,    1 } },
	{ "CheckLeafLightingMotion",		0.0f,  {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    1 } },
	// a prototype of 2026-11-27, so above High until the owner has played it.  Scene GPU means, two
	// pairs at 1920x1080 windowed -noFPSLimit, RTX 2060: Golden Oasis 1.445 off, 1.372 on; Alpine
	// Assault 0.696 off, 0.722 on, inside the baselines' wander
	{ "CheckTerrainRelief",			0.0f,  {    0,    0,    0,    0,    0,    0,    0,    0,    1,    1,    1 } },
	{ "ComboBoxTextureFilter",	0.1f,  {    1,    1,    2,    2,    2,    2,    2,    2,    2,    2,    2 } },
	{ "ComboBoxBloom",					0.1f,  {    0,    1,    2,    2,    2,    2,    2,    2,    2,    2,    BLOOM_LEVEL_COUNT - 1 } },
	{ "SliderAnisotropy",				0.1f,  {    2,    4,    4,    8,    8,    8,   16,   16,   16,   16,   16 } },
	{ "CheckParticleShadows",		0.15f, {    0,    0,    0,    0,    0,    0,    0,    1,    1,    1,    1 } },
	// Full Geometry (4) is an explicit override, even the highest preset uses adaptive detail.
	{ "ComboBoxModelDetail", 0.15f, { 0, 0, 0, 1, 1, 1, 2, 2, 2, 2, 3 } },
	{ "LowResSlider",						0.2f,  {    1,    2,    2,    2,    2,    2,    2,    2,    2,    2,    2 } },
	{ "CheckPropShadows",				0.2f,  {    0,    0,    0,    0,    0,    0,    1,    1,    1,    1,    1 } },
	{ "CheckWaterSplashes",			0.2f,  {    0,    0,    0,    0,    0,    0,    0,    0,    1,    1,    1 } },
	{ "CheckAtmosphere",				0.2f,  {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    1 } },
	{ "ComboBoxShadowQuality",	0.25f, {    0,    0,    0,    0,    0,    0,    1,    1,    1,    2,    SHADOW_QUALITY_COUNT - 1 } },
	// from the DX11 GPU frame lines at 1920x1080 with -noFPSLimit, on against off: about 0.1 ms in a
	// normal match (0.08 to 0.13), 0.2 to 0.4 in a fire-heavy one (0.07 to 0.55 at the ends)
	{ "CheckHeatHaze",				0.25f, {    0,    1,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "CheckAmbientOcclusion",	0.3f,  {    0,    0,    0,    0,    0,    0,    0,    0,    1,    1,    1 } },
	{ "CheckMapLight",					0.35f, {    0,    0,    0,    0,    0,    0,    0,    0,    1,    1,    1 } },
	// about 0.4 ms GPU at 1920x1080 in the filmed rounds of 2026-11-22, from the DX11 GPU frame
	// lines on against off; Low above High, High at Ultra, and nothing without the sun's map from step 5
	{ "ComboBoxSunShafts",			0.4f,  {    0,    0,    0,    0,    0,    0,    0,    0,    1,    1,    2 } },
	{ "CheckFirelight",					0.4f,  {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    1 } },
	// 0.10 ms: four pairs on trailer chaos 2026-11-29, +0.05 to +0.19 (the 0.79 and 0.33 of 2026-11-01 were load)
	{ "CheckGroundMarks",				0.10f, {    0,    0,    0,    0,    0,    0,    0,    0,    0,    1,    1 } },
	{ "CheckWeather",						0.65f, {    0,    0,    0,    0,    0,    0,    0,    0,    0,    1,    1 } },
	{ "ComboBoxSmoke",					0.75f, {    0,    0,    0,    0,    0,    0,    0,    0,    0,    1,    SMOKE_LEVEL_COUNT - 1 } },
	// measured 5000 against the slider's floor of 100 (1.6 ms) and against 1000 (0.5 ms)
	{ "ParticleCapSlider",			1.6f,  {  500, 1000, 1500, 1500, 1500, 2000, 2500, 3000, 3500, 4000, 5000 } },
	// the shadow map's whole cost: the scene 4.06 to 2.14 ms and the shadow pass 0.6 to 0
	{ "Check3DShadows",					2.5f,  {    0,    0,    0,    0,    0,    1,    1,    1,    1,    1,    1 } },
	// Additional effects and the Graphics > More page. Hardware RT is conditional
	// on a successful probe of the active device in OptionsMenu.
	{ "CheckAircraftSurfaceEffects",  0.0f, {  0,  0,  0,  0,  0,  0,  0,  1,  1,  1,  1 } },
	{ "CheckRagdoll",                 0.0f, {  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  1 } },
	{ "CheckBehindBuilding",          0.0f, { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,  1 } },
	{ "CheckHDPortraits",             0.0f, { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,  1 } },
#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
	{ "CheckUseHardwareRayTracing",   0.0f, {  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  1 } },
#endif
	// Modern water at every step in Modern graphics. Shading divides the scaled scene
	// dimensions by four, two or one. Wave simulation resolution is a separate choice.
	{ "ComboBoxWaterStyle",				0.0f, {    1,    1,    1,    1,    1,    1,    1,    1,    1,    1,    1 } },
	{ "ComboBoxWaterShadingResolution",	0.0f, {    2,    2,    2,    2,    2,    1,    1,    1,    1,    0,    0 } },
	// High and Ultra use Hybrid (2). Path Tracing remains a manual choice.
	{ "ComboBoxWaterReflection",			0.0f, {    0,    0,    0,    0,    0,    1,    1,    2,    2,    2,    2 } },
	{ "CheckUnderwaterClarity",       0.0f, {  0,  0,  0,  0,  0,  0,  0,  1,  1,  1,  1 } },
	{ "CheckWaterReflectionEnabled",		0.0f, {    0,    0,    0,    0,    0,    0,    1,    1,    1,    1,    1 } },
	{ "ComboBoxWaterRefractionQuality",	0.0f, {    1,    1,    1,    1,    1,    1,    0,    0,    0,    0,    0 } },
	{ "CheckFloodPhysics",				0.0f, {    0,    0,    0,    0,    0,    0,    0,    1,    1,    1,    1 } },
	// RTX 4060, 1920x1080, USA2/SWANGLE: baseline 11.85/6.09 ms; nomips alone
	// 11.10/5.63 ms (-6/-8%); noshore alone 9.34/5.12 ms (-21/-16%).
	{ "CheckWaterShoreWaveTurning",		0.0f, {    0,    0,    0,    0,    0,    1,    1,    1,    1,    1,    1 } },
	{ "CheckWaterWaveFiltering",			0.0f, {    0,    0,    0,    0,    0,    0,    0,    1,    1,    1,    1 } },
	{ "ComboBoxWaterFftResolution",			0.0f, {    0,    0,    0,    0,    1,    1,    1,    2,    2,    2,    2 } },
	{ "ComboBoxWaterReflectionDetail",	0.0f, {    0,    0,    0,    0,    0,    0,    0,    1,    1,    1,    1 } },
};

const Int TheGraphicsQualityTableCount = sizeof( TheGraphicsQualityTable ) / sizeof( TheGraphicsQualityTable[ 0 ] );

//-----------------------------------------------------------------------------
const GraphicsQualityRow *findGraphicsQualityRow( const char *control )
{
	for( Int i = 0; i < TheGraphicsQualityTableCount; ++i )
		if( strcmp( TheGraphicsQualityTable[ i ].control, control ) == 0 )
			return &TheGraphicsQualityTable[ i ];

	return NULL;
}

GraphicsPresetSampling graphicsPresetSampling( Int step, Int width, Int height, Bool classic )
{
	GraphicsPresetSampling sampling = {
		findGraphicsQualityRow("ComboBoxMSAA")->values[step],
		findGraphicsQualityRow("ComboBoxWaterShadingResolution")->values[step]
	};
	if( classic || step <= TheGraphicsQualityAnchors[STATIC_GAME_LOD_MEDIUM] )
		return sampling;

	// High and Ultra render at native resolution. Use the same bands between
	// anchors so moving the slider right never reduces either sampling setting.
	const Int64 pixels = Int64(width) * height;
	const Int band = pixels <= 2500000 ? 0 : pixels <= 4200000 ? 1 : pixels <= 6000000 ? 2 : 3;
	// Each band steps down from 8x / 4x / 2x to Off. At 4K the water
	// targets match the dimensions used by the same presets at 1080p.
	sampling.msaaLevel = max(0, min(3, sampling.msaaLevel) - band);
	if( band == 3 )
		sampling.waterShading = min(2, sampling.waterShading + 1);
	else if( band == 2 )
		sampling.waterShading = max(1, sampling.waterShading);
	return sampling;
}

Int GraphicsPresetSampling::valueFor( const GraphicsQualityRow &row, Int step ) const
{
	if( strcmp(row.control, "ComboBoxMSAA") == 0 ) return msaaLevel;
	if( strcmp(row.control, "ComboBoxWaterShadingResolution") == 0 ) return waterShading;
	return row.values[step];
}

//-----------------------------------------------------------------------------
const OptionDef *findOptionDef( const char *iniKey )
{
	for( Int i = 0; i < TheOptionCatalogCount; ++i )
		if( strcasecmp( TheOptionCatalog[ i ].iniKey, iniKey ) == 0 )
			return &TheOptionCatalog[ i ];

	return NULL;
}

//-----------------------------------------------------------------------------
Bool isModernWaterOption( const OptionDef& def )
{
	return strcmp( def.iniKey, "WaterReflection" ) == 0
		|| strcmp( def.iniKey, "WaterReflectionEnabled" ) == 0
		|| strcmp( def.iniKey, "FloodPhysics" ) == 0
		|| strcmp( def.iniKey, "WaterShoreWaveTurning" ) == 0
		|| strcmp( def.iniKey, "WaterWaveFiltering" ) == 0
		|| strcmp( def.iniKey, "WaterFftResolution" ) == 0
		|| strcmp( def.iniKey, "WaterShadingResolution" ) == 0
		|| strcmp( def.iniKey, "WaterRefractionQuality" ) == 0
		|| strcmp( def.iniKey, "WaterReflectionDetail" ) == 0
		|| strcmp( def.iniKey, "UnderwaterClarity" ) == 0;
}

//-----------------------------------------------------------------------------
Int clampOptionValue( const OptionDef& def, Int value )
{
	if( value < def.lo )
		return def.lo;
	if( value > def.hi )
		return def.hi;
	if( strcmp( def.iniKey, "RenderScale" ) == 0 ) return RenderScale::Normalize(value);
	return value;
}

static Int savedGraphicsQualityStep( const UserPreferences &pref )
{
	const auto lod = pref.find("StaticGameLOD");
	const Int level = lod == pref.end() ? STATIC_GAME_LOD_CUSTOM : GameLODManager::getStaticGameLODIndex(lod->second);
	if( level >= STATIC_GAME_LOD_LOW && level < STATIC_GAME_LOD_CUSTOM )
		return TheGraphicsQualityAnchors[level];
	if( level == STATIC_GAME_LOD_CUSTOM && pref.find("GraphicsQuality") != pref.end() )
		return clampOptionValue(*findOptionDef("GraphicsQuality"), pref.getInt("GraphicsQuality", 0));
	return -1;
}

//-----------------------------------------------------------------------------
/** Read one stored string.
	*
	* The option getters this replaces tested `strcasecmp(s, "yes") == 0` and called everything else
	* false, so a hand-edited `ZoomToCursor = true` silently did nothing.  UserPreferences::getBool
	* has always been the lenient one; the catalog follows it.  Writing still produces "yes"/"no". */
static Int parseOptionValue( const OptionDef& def, const AsciiString& stored, const UserPreferences& pref )
{
	if( def.kind == OPTION_BOOL )
	{
		Int value = 0;
		parseOptionText(def, stored.str(), &value);
		return value;
	}

	if( strcmp(def.iniKey, "EnhancedGrass") == 0 )
	{
		// Only the old checkbox wrote words. Numeric 0 and 1 now mean Off and Low.
		const char *s = stored.str();
		if( !strcasecmp(s, "yes") || !strcasecmp(s, "true") || !strcasecmp(s, "on")
			|| !strcasecmp(s, "y") || !strcasecmp(s, "t") ) return GRASS_HIGH;
		if( !strcasecmp(s, "no") )
		{
			// High used to save "no" and supply grass through Interactive Vegetation.
			const Int step = savedGraphicsQualityStep(pref);
			const OptionDef &interactive = *findOptionDef("InteractiveVegetation");
			const Int inherited = step < 0 ? 0 : inheritedQualityRow(interactive)->values[step];
			return savedOptionValue(pref, interactive, inherited) ? GRASS_MEDIUM : GRASS_OFF;
		}
	}

	if( strcmp( def.iniKey, "RenderScale" ) == 0 )
	{
		char *end;
		const long percent = strtol( stored.str(), &end, 10 );
		if( end == stored.str() || *end != '\0' ) return RenderScale::Native;
		if( percent < def.lo || percent > def.hi ) return percent < def.lo ? def.lo : def.hi;
		return RenderScale::Normalize((Int)percent);
	}
	if( strcmp( def.iniKey, "HudScale" ) == 0 )
	{
		char *end;
		const long percent = strtol( stored.str(), &end, 10 );
		if( end == stored.str() || *end != '\0' || percent <= 0 ) return 0;
		// Early 1.3.0 builds stored positions 1..6 for 75% through 100%.
		if( percent <= 6 ) return hudScalePosition( 70 + 5 * (Int)percent );
		return hudScalePosition( percent > HUD_SCALE_MAX ? HUD_SCALE_MAX : (Int)percent );
	}
	if( strcmp( def.iniKey, "WaterFftResolution" ) == 0 )
	{
		// Old files stored 0=128 and 1=256. New files use explicit dimensions so
		// a saved High choice can never become Medium when the list grows.
		char *end;
		const long resolution = strtol( stored.str(), &end, 10 );
		if( end == stored.str() || *end != '\0' ) return 0;
		if( resolution == 0 || resolution == 128 ) return 1;
		if( resolution == 1 || resolution == 256 ) return 2;
		if( resolution == 64 ) return 0;
		return resolution < 0 ? 0 : resolution > def.hi ? def.hi : (Int)resolution;
	}
	// An unknown stored layout returns to the original archive HUD.
	const Int number = atoi( stored.str() );
	if( strcmp( def.iniKey, "HudLayout" ) == 0 )
		return HUD_LAYOUT_RETAIL;
	return clampOptionValue( def, number );
}

//-----------------------------------------------------------------------------
Bool parseOptionText( const OptionDef& def, const char *text, Int *value )
{
	if( def.kind == OPTION_BOOL )
	{
		// off and on in pairs, so a word's index modulo two is its value
		static const char *const TheBoolWords[] = { "no", "yes", "false", "true", "off", "on", "n", "y", "f", "t", "0", "1" };
		for( Int i = 0; i < (Int)( sizeof( TheBoolWords ) / sizeof( TheBoolWords[ 0 ] ) ); ++i )
		{
			if( strcasecmp( text, TheBoolWords[ i ] ) == 0 )
			{
				*value = i % 2;
				return TRUE;
			}
		}
		return FALSE;
	}

	char *end;
	const long number = strtol( text, &end, 10 );
	if( strcmp( def.iniKey, "HudScale" ) == 0 )
	{
		if( strcasecmp( text, "auto" ) == 0 )
		{
			*value = 0;
			return TRUE;
		}
		if( end == text || *end != '\0' || (number != 0 &&
			(number < HUD_SCALE_MIN || number > HUD_SCALE_MAX || number % HUD_SCALE_STEP != 0)) )
			return FALSE;
		*value = hudScalePosition( (Int)number );
		return TRUE;
	}
	if( end == text || *end != '\0' || number < def.lo || number > def.hi )
		return FALSE;

	if( clampOptionValue( def, (Int)number ) != number ) return FALSE;
	*value = (Int)number;
	return TRUE;
}

//-----------------------------------------------------------------------------
AsciiString formatOptionValue( const OptionDef& def, Int value )
{
	if( def.kind == OPTION_BOOL )
		return AsciiString( value ? "yes" : "no" );

	AsciiString out;
	const Int bounded = clampOptionValue( def, value );
	if( strcmp( def.iniKey, "HudScale" ) == 0 )
		out.format( "%d", bounded == 0 ? 0 : hudScalePercent( bounded ) );
	else
		out.format( "%d", strcmp( def.iniKey, "WaterFftResolution" ) == 0 ? (64 << bounded) : bounded );
	return out;
}

//-----------------------------------------------------------------------------
void saveAcceptedWaterPreference( UserPreferences& pref, const OptionDef& def, Int value )
{
#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
    if (strcmp(def.iniKey,"WaterReflection")==0) {
        pref[AsciiString(def.iniKey)]=formatOptionValue(def,value);
        return;
    }
#endif
	if( strcmp( def.iniKey, "WaterShoreWaveTurning" ) != 0
		&& strcmp( def.iniKey, "WaterWaveFiltering" ) != 0
		&& strcmp( def.iniKey, "WaterFftResolution" ) != 0
		&& strcmp( def.iniKey, "WaterRefractionQuality" ) != 0 )
		return;

	pref[ AsciiString( def.iniKey ) ] = formatOptionValue( def, value );
	// Keep the old migration source until both independent switches have a saved value.
	if( pref.find( AsciiString( "WaterShoreWaveTurning" ) ) != pref.end()
		&& pref.find( AsciiString( "WaterWaveFiltering" ) ) != pref.end() )
		pref.erase( AsciiString( "WaterQuality" ) );
}

//-----------------------------------------------------------------------------
/** The catalog row a quality table row sets, or -1 for a GameLOD field, which the preset sets itself. */
static Int graphicsQualityOptionIndex( const GraphicsQualityRow &row )
{
	AsciiString widget;
	widget.format( OPT_WND( "%s" ), row.control );
	for( Int i = 0; i < TheOptionCatalogCount; ++i )
	{
		if( strcmp( TheOptionCatalog[ i ].widgetName, widget.str() ) == 0 )
			return i;

		// EA's cloud shadow box is read by the menu by hand, so its catalog row names no control
		if( strcmp( row.control, "CheckCloudShadows" ) == 0 && strcmp( TheOptionCatalog[ i ].iniKey, "UseCloudMap" ) == 0 )
			return i;
	}

	return -1;
}

// Version the preset definitions independently of game releases.
static const Int GRAPHICS_PRESET_VERSION = 2;

void markGraphicsPresetCurrent( UserPreferences &pref )
{
	if( pref.getInt("GraphicsPresetVersion", 0) < GRAPHICS_PRESET_VERSION )
		pref.setInt("GraphicsPresetVersion", GRAPHICS_PRESET_VERSION);
}

Bool upgradeGraphicsPreset( UserPreferences &pref )
{
	const Int version = pref.getInt("GraphicsPresetVersion", 0);
	if( TheGlobalData->m_classicGraphics || version >= GRAPHICS_PRESET_VERSION )
		return FALSE;

	// Only the saved selection opts in. A Custom profile can have the same slider
	// position and even the same individual values as an old named preset.
	const auto selected = pref.find("StaticGameLOD");
	if( selected == pref.end() ) return FALSE;
	const Int level = GameLODManager::getStaticGameLODIndex(selected->second);
	if( level != STATIC_GAME_LOD_HIGH && level != STATIC_GAME_LOD_ULTRA ) return FALSE;

	const Int step = TheGraphicsQualityAnchors[level];
	// Version 2 only changes High's trees. Preserve every other saved choice.
	if( version == 1 )
	{
		if( level != STATIC_GAME_LOD_HIGH ) return FALSE;
		const OptionDef &trees = *findOptionDef("EnhancedTrees");
		const Int value = findGraphicsQualityRow("CheckEnhancedTrees")->values[step];
		trees.set(value);
		pref[trees.iniKey] = formatOptionValue(trees, value);
		markGraphicsPresetCurrent(pref);
		return TRUE;
	}

	const auto sampling = graphicsPresetSampling(step, TheGlobalData->m_xResolution, TheGlobalData->m_yResolution, FALSE);
	for( Int i = 0; i < TheGraphicsQualityTableCount; ++i )
	{
		const GraphicsQualityRow &row = TheGraphicsQualityTable[i];
		const Int entry = sampling.valueFor(row, step);
		if( entry < 0 ) continue;
		// The building marker is saved directly by Options, outside the catalog.
		if( strcmp(row.control, "CheckBehindBuilding") == 0 )
		{
			TheWritableGlobalData->m_enableBehindBuildingMarkers = entry != 0;
			pref["BuildingOcclusion"] = entry ? "yes" : "no";
			continue;
		}
		const Int index = graphicsQualityOptionIndex(row);
		if( index < 0 ) continue; // GameLODManager applies the named level's own fields.
		const OptionDef &def = TheOptionCatalog[index];
		if( (strcmp(def.iniKey,"FloodPhysics") == 0 || strcmp(def.iniKey,"EnhancedGrass") == 0
				|| strcmp(def.iniKey,"ModelDetail") == 0)
			&& pref.find(def.iniKey) != pref.end() ) continue;
		const Int value = def.kind == OPTION_ENUM ? optionValueForEntry(def, entry) : entry;
		def.set(value);
		pref[def.iniKey] = formatOptionValue(def, value);
	}
	TheWritableGlobalData->m_graphicsQuality = step;
	pref.setInt("GraphicsQuality", step);
	markGraphicsPresetCurrent(pref);
	return TRUE;
}

void saveCustomDetailPreferences( UserPreferences &pref )
{
	// GameLOD supplies these values for named presets. Its legacy preference
	// readers expect yes/no, and ExtraAnimations is the inverse of draw module LOD.
	const GlobalData &data = *TheGlobalData;
	pref["StaticGameLOD"] = "Custom";
	pref.setInt("TextureReduction", max(0, data.m_textureReductionFactor));
	pref.setInt("MaxParticleCount", data.m_maxParticleCount);
	pref["UseShadowVolumes"] = data.m_useShadowVolumes ? "yes" : "no";
	pref["UseShadowDecals"] = data.m_useShadowDecals ? "yes" : "no";
	pref["UseLightMap"] = data.m_useLightMap ? "yes" : "no";
	pref["ShowSoftWaterEdge"] = data.m_showSoftWaterEdge ? "yes" : "no";
	pref["ExtraAnimations"] = data.m_useDrawModuleLOD ? "no" : "yes";
	pref["TreeSway"] = data.m_useTreeSway ? "yes" : "no";
	pref["DynamicLOD"] = data.m_enableDynamicLOD ? "yes" : "no";
	pref["ShowTrees"] = data.m_useTrees ? "yes" : "no";
}

static const GraphicsQualityRow *graphicsQualityRowForOption( const OptionDef &def )
{
	const char *name = def.widgetName ? strrchr( def.widgetName, ':' ) : NULL;
	return name ? findGraphicsQualityRow( name + 1 ) : NULL;
}

const GraphicsQualityRow *inheritedQualityRow( const OptionDef &def )
{
	if( strcmp(def.iniKey, "InteractiveVegetation") && strcmp(def.iniKey, "EnhancedGrass") && strcmp(def.iniKey, "FloodPhysics")
		&& strcmp(def.iniKey, "ModelDetail") )
		return NULL;
	return graphicsQualityRowForOption(def);
}

Bool graphicsOptionLockedInMatch( const OptionDef &def )
{
	// Newly created drawables would pick up different lighting or shadows from
	// those already on the map. Switching graphics mode changes these too.
	if( def.apply == APPLY_NEXT_MAP ) return graphicsQualityRowForOption(def) != NULL;
	// Smoke also affects the live particle cap, but the particle templates
	// for both effects are fixed when the particle manager starts.
	return strcmp(def.iniKey, "ClassicGraphics") == 0
		|| strcmp(def.iniKey, "Smoke") == 0 || strcmp(def.iniKey, "ParticleBounce") == 0;
}

//-----------------------------------------------------------------------------
Int classicGraphicsValue( const OptionDef &def )
{
	// The Modern water controls are dormant in Classic.
	if( isModernWaterOption( def ) ) return 0;
	const GraphicsQualityRow *row = graphicsQualityRowForOption(def);
	if( !row || row->values[0] < 0 ) return -1;

	// These also affect the original renderer or the original particle systems.
	if( strcmp( def.iniKey, "HeatHaze" ) == 0 || strcmp( def.iniKey, "AircraftSurfaceEffects" ) == 0
		|| strcmp( def.iniKey, "MSAA" ) == 0 || strcmp( def.iniKey, "TextureFilter" ) == 0
		|| strcmp( def.iniKey, "Anisotropy" ) == 0 || strcmp( def.iniKey, "RenderScale" ) == 0 ) return -1;
	// Classic uses original lighting and water even when Low enables the Modern versions.
	return 0;
}

Bool graphicsQualityRowIsReforged( const GraphicsQualityRow &row )
{
	const Int index = graphicsQualityOptionIndex( row );
	return index >= 0 && classicGraphicsValue( TheOptionCatalog[index] ) >= 0;
}

Int savedOptionValue( const UserPreferences &pref, const OptionDef &def, Int fallback )
{
	const auto value = pref.find( AsciiString( def.iniKey ) );
	return value == pref.end() ? fallback : parseOptionValue( def, value->second, pref );
}

Int savedModernOptionValue( const UserPreferences &pref, const OptionDef &def, Bool wasClassic )
{
	// applyGraphicsMode leaves the water settings intact. For effects it forced off,
	// a missing key reloads the original default (e.g. Medium shadows), even if the
	// player's new choice happens to match the live Classic value.
	const Bool forced = wasClassic && !isModernWaterOption(def) && strcmp(def.iniKey, "WaterStyle") != 0;
	return savedOptionValue( pref, def, forced ? optionDefaultValue(def) : def.get() );
}

//-----------------------------------------------------------------------------
// What each row held before Options.ini reached it: GlobalData's constructor and GameData.ini, the
// values a first run plays with.  Taken once per GlobalData, because GameData blocks parse again later
// and by then a row holds the player's value.
static Int TheOptionDefaults[ sizeof( TheOptionCatalog ) / sizeof( TheOptionCatalog[ 0 ] ) ];
static const GlobalData *TheOptionDefaultsOwner = NULL;

Int optionDefaultValue( const OptionDef& def )
{
	return TheOptionDefaults[ &def - TheOptionCatalog ];
}

void loadOptionsFromPreferences( UserPreferences& pref )
{
	if( TheOptionDefaultsOwner != TheGlobalData )
	{
		TheOptionDefaultsOwner = TheGlobalData;
		for( Int i = 0; i < TheOptionCatalogCount; ++i )
			TheOptionDefaults[ i ] = TheOptionCatalog[ i ].get();
	}

	// Keep a saved full-detail override. A new choice always wins over the retired checkbox.
	if( pref.find("ModelDetail") == pref.end() && pref.find("FullDetailAtDistance") != pref.end() )
	{
		const Int step = savedGraphicsQualityStep(pref);
		const auto *row = findGraphicsQualityRow("ComboBoxModelDetail");
		pref.setInt("ModelDetail", pref.getBool("FullDetailAtDistance", FALSE) ? 4 :
			(step < 0 ? 2 : row->values[step]));
	}

	// Migrate each missing control separately. Explicit new keys win regardless
	// of their order in the file, including a file that still has WaterQuality.
	UserPreferences::const_iterator legacy = pref.find( AsciiString( "WaterQuality" ) );
	if( legacy != pref.end() )
	{
		const Int quality = atoi( legacy->second.str() );
		if( pref.find( AsciiString( "WaterShoreWaveTurning" ) ) == pref.end() )
			set_m_waterShoreWaveTurning( quality > 0 );
		if( pref.find( AsciiString( "WaterWaveFiltering" ) ) == pref.end() )
			set_m_waterWaveFiltering( quality >= 2 );
	}

#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
    // Legacy mode4 selected hardware water only. Keep its experimental mode without
    // silently opting the player into the new global ray-tracing effects.
    const auto oldReflection=pref.find(AsciiString("WaterReflection"));
    if (oldReflection!=pref.end() && atoi(oldReflection->second.str())==4)
        pref["WaterReflection"]="3";
#endif
	for( Int i = 0; i < TheOptionCatalogCount; ++i )
	{
		const OptionDef& def = TheOptionCatalog[ i ];

		UserPreferences::const_iterator it = pref.find( AsciiString( def.iniKey ) );
		if( it == pref.end() )
			continue;	// no key, so keep whatever GameData.ini's default put in GlobalData

		def.set( parseOptionValue( def, it->second, pref ) );
	}
	// Older profiles may lack individual effects. Use the same column as the
	// menu, including Custom. Keep explicit choices independent of one another.
	if( !TheGlobalData->m_classicGraphics )
	{
		const Int step = savedGraphicsQualityStep(pref);
		if( step >= 0 )
		{
			for( Int i = 0; i < TheOptionCatalogCount; ++i )
			{
				const auto &def = TheOptionCatalog[i];
				if( const auto *row = inheritedQualityRow(def); row && pref.find(def.iniKey) == pref.end() )
					def.set(row->values[step]);
			}
		}
	}

	// Older profiles could enable either effect independently. Preserve either opt-in,
	// and treat HeatEffects alone as the original player's preference.
	const auto heat = pref.find( AsciiString( "HeatEffects" ) );
	if( heat != pref.end() )
	{
		const OptionDef &def = *findOptionDef( "HeatHaze" );
		const Int legacyHeat = parseOptionValue( def, heat->second, pref );
		if( legacyHeat || pref.find( AsciiString( "HeatHaze" ) ) == pref.end() )
			def.set( legacyHeat );
	}

    // Retired layout values normalise to the stock HUD before choosing implicit keys.
    // Keep archive keys unless an independent HotkeyScheme is explicitly saved; GridKeys
    // remains a separate opt-in command-button aid on that stock HUD.
    if (pref.find(AsciiString("HotkeyScheme")) == pref.end()
        && (pref.find(AsciiString("HudLayout")) != pref.end()
            || pref.find(AsciiString("GridKeys")) != pref.end()))
        set_m_hotkeyScheme(hotkeySchemeFor(TheGlobalData->m_hudLayout, TheGlobalData->m_gridKeys));
#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
    HardwareRayTracing::SetRequested(TheWritableGlobalData->m_useHardwareRayTracing!=FALSE);
#endif
}

//-----------------------------------------------------------------------------
void logOptionCatalog( void )
{
	AsciiString line;
	for( Int i = 0; i < TheOptionCatalogCount; ++i )
	{
		AsciiString entry;
		entry.format( " %s=%d", TheOptionCatalog[ i ].iniKey, TheOptionCatalog[ i ].get() );
		line.concat( entry );
	}
	DEBUG_LOG(( "OPTIONS%s\n", line.str() ));
}

//-----------------------------------------------------------------------------
void saveOptionsToPreferences( UserPreferences& pref )
{
	pref.erase( AsciiString( "HeatEffects" ) );
	pref.erase( AsciiString( "WaterMovementBehavior" ) );
	pref.erase( AsciiString( "WaterQuality" ) );
	for( Int i = 0; i < TheOptionCatalogCount; ++i )
	{
		const OptionDef& def = TheOptionCatalog[ i ];
		pref[ AsciiString( def.iniKey ) ] = formatOptionValue( def, def.get() );
	}
}
