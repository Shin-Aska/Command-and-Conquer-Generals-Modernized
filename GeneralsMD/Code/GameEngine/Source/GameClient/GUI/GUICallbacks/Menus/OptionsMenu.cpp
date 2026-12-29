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
// Modified 2025-2026 by Olcay Seygan for Zero Hour Reforged; see the git history.
// Modified 2026 by İlyas Akın for the macOS/Linux port; see NOTICE.md and the git history.

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: OptionsMenu.cpp //////////////////////////////////////////////////////////////////////////
// Author: Colin Day, October 2001
// Description: options menu window callbacks
///////////////////////////////////////////////////////////////////////////////////////////////////

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file int the GameEngine
#include <string>

#include "gamespy/ghttp/ghttp.h"

#include "Common/AudioAffect.h"
#include "Common/AudioSettings.h"
#include "Common/GameAudio.h"
#include "Common/GameEngine.h"
#include "Common/UserPreferences.h"
#include "Common/GameLOD.h"
#include "Common/Monitors.h"
#include "Common/EarlyOptions.h"
#include "Common/OptionsCatalog.h"
#include "Platform/GraphicsAdapters.h"
#include "Lib/WideCharFns.h"
#include "Platform/RenderEffects.h"
#include "Platform/RenderPost.h"
#include "Platform/RenderTeamGlow.h"
#include "Platform/RenderWaterFoam.h"
#include "Common/Registry.h"
#include "Common/version.h"

#include "GameClient/ControlBar.h"
#include "GameClient/GameClient.h"
#include "GameClient/InGameUI.h"
#include "GameClient/WindowLayout.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetCheckBox.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GadgetComboBox.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetRadioButton.h"
#include "GameClient/GadgetSlider.h"
#include "GameClient/HeaderTemplate.h"
#include "GameClient/Shell.h"
#include "GameClient/OriginalMainMenu.h"
#include "GameClient/OptionsRestartNotice.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/Mouse.h"
#include "GameClient/GameText.h"
#include "GameClient/Display.h"
#include "GameClient/ClassicHudLayout.h"
#include "GameClient/DisplayStringManager.h"
#include "GameClient/GameFont.h"
#include "GameClient/IMEManager.h"
#include "GameClient/ShellHooks.h"
#include "GameClient/GUICallbacks.h"
#include "GameNetwork/FirewallHelper.h"
#include "GameNetwork/IPEnumeration.h"
#include "GameNetwork/GameSpyOverlay.h"
#include "GameNetwork/GameSpy/PeerDefs.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/ScriptEngine.h"
#include "WWDownload/Registry.h"
#include "Platform/HazardCloud.h"
#include "Platform/ModernWaterBuild.h"
#include "Platform/RendererCapabilities.h"
#include "Platform/RenderScale.h"
#if defined(ZH_RENDERER_SDL_VULKAN)
#include "Platform/RenderWarmup.h"
#include "Platform/ShaderCache.h"
#include "GameClient/MapPipelineCatalog.h"
#endif
#include "Platform/WaterScreenReflection.h"
#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
#include "Platform/HardwareRaySun.h"
#endif
//added by saad
//used to access a messagebox that does "ok" and "cancel"
#include "GameClient/MessageBox.h"

#include <set>
#include <vector>

// This is for non-RC builds only!!!
#define VERBOSE_VERSION u"Release"

#ifdef _INTERNAL
// for occasional debugging...
//#pragma optimize("", off)
//#pragma MESSAGE("************************************** WARNING, optimization disabled for debugging purposes")
#endif


static NameKeyType		comboBoxOnlineIPID	= NAMEKEY_INVALID;
static GameWindow *		comboBoxOnlineIP		= NULL;

static NameKeyType		comboBoxLANIPID	= NAMEKEY_INVALID;
static GameWindow *		comboBoxLANIP		= NULL;

static NameKeyType    comboBoxAntiAliasingID   = NAMEKEY_INVALID;
static GameWindow *   comboBoxAntiAliasing     = NULL;

static NameKeyType    comboBoxResolutionID      = NAMEKEY_INVALID;
static GameWindow *   comboBoxResolution       = NULL;

static NameKeyType    comboBoxMonitorID         = NAMEKEY_INVALID;
static GameWindow *   comboBoxMonitor          = NULL;
static GameWindow *   comboBoxGraphicsAdapter  = NULL;

// What the two display lists hold, entry for entry: the monitors on the desktop, and the sizes the
// monitor picked in the first list offers.  Filled when the menu opens and, for the sizes, again
// whenever another monitor is picked.
static MonitorEntry			menuMonitors[MAX_MONITOR_ENTRIES];
static Int							menuMonitorCount = 0;
static DisplayModeEntry	menuModes[MAX_DISPLAY_MODE_ENTRIES + 1]; // plus a custom window size
static Int							menuModeCount = 0;

static NameKeyType    comboBoxDetailID      = NAMEKEY_INVALID;
static GameWindow *   comboBoxDetail        = NULL; 

static NameKeyType		checkAlternateMouseID	= NAMEKEY_INVALID;
static GameWindow *		checkAlternateMouse		= NULL;

static NameKeyType		checkRetaliationID	= NAMEKEY_INVALID;
static GameWindow *		checkRetaliation		= NULL;

static NameKeyType		checkDoubleClickAttackMoveID	= NAMEKEY_INVALID;
static GameWindow *		checkDoubleClickAttackMove		= NULL;

static NameKeyType		sliderScrollSpeedID	= NAMEKEY_INVALID;
static GameWindow *		sliderScrollSpeed		= NULL;

static NameKeyType    checkLanguageFilterID = NAMEKEY_INVALID;
static GameWindow *   checkLanguageFilter   = NULL;

static NameKeyType		checkUseCameraID		= NAMEKEY_INVALID;
static GameWindow *		checkUseCamera			= NULL;

static NameKeyType		checkSaveCameraID		= NAMEKEY_INVALID;
static GameWindow *		checkSaveCamera			= NULL;

static NameKeyType		checkSendDelayID		= NAMEKEY_INVALID;
static GameWindow *		checkSendDelay			= NULL;

static NameKeyType		checkDrawAnchorID		= NAMEKEY_INVALID;
static GameWindow *		checkDrawAnchor			= NULL;

static NameKeyType		checkMoveAnchorID		= NAMEKEY_INVALID;
static GameWindow *		checkMoveAnchor			= NULL;

static NameKeyType		buttonFirewallRefreshID	= NAMEKEY_INVALID;
static GameWindow *		buttonFirewallRefresh		= NULL;
//
//static NameKeyType    checkAudioHardwareID = NAMEKEY_INVALID;
//static GameWindow *   checkAudioHardware   = NULL;
//
//static NameKeyType    checkAudioSurroundID = NAMEKEY_INVALID;
//static GameWindow *   checkAudioSurround   = NULL;
////volume controls
//
static NameKeyType    sliderMusicVolumeID = NAMEKEY_INVALID;
static GameWindow *   sliderMusicVolume   = NULL;

static NameKeyType    sliderSFXVolumeID = NAMEKEY_INVALID;
static GameWindow *   sliderSFXVolume   = NULL;

static NameKeyType    sliderVoiceVolumeID = NAMEKEY_INVALID;
static GameWindow *   sliderVoiceVolume   = NULL;

static NameKeyType    sliderGammaID = NAMEKEY_INVALID;
static GameWindow *   sliderGamma = NULL;

// The Graphics page's detail controls, which used to be EA's advanced display popup
static NameKeyType    sliderTextureResolutionID = NAMEKEY_INVALID;
static GameWindow *   sliderTextureResolution = NULL;

static NameKeyType    sliderParticleCapID = NAMEKEY_INVALID;
static GameWindow *   sliderParticleCap = NULL;

static NameKeyType    check3DShadowsID = NAMEKEY_INVALID;
static GameWindow *   check3DShadows   = NULL;

static NameKeyType    check2DShadowsID = NAMEKEY_INVALID;
static GameWindow *   check2DShadows   = NULL;

static NameKeyType    checkCloudShadowsID = NAMEKEY_INVALID;
static GameWindow *   checkCloudShadows   = NULL;

static NameKeyType    checkGroundLightingID = NAMEKEY_INVALID;
static GameWindow *   checkGroundLighting   = NULL;

static NameKeyType    checkSmoothWaterID = NAMEKEY_INVALID;
static GameWindow *   checkSmoothWater   = NULL;

static NameKeyType    checkBuildingOcclusionID = NAMEKEY_INVALID;
static GameWindow *   checkBuildingOcclusion   = NULL;

static NameKeyType    checkPropsID = NAMEKEY_INVALID;
static GameWindow *   checkProps   = NULL;

static NameKeyType    checkExtraAnimationsID = NAMEKEY_INVALID;
static GameWindow *   checkExtraAnimations   = NULL;

static NameKeyType    checkNoDynamicLodID = NAMEKEY_INVALID;
static GameWindow *   checkNoDynamicLod   = NULL;

static NameKeyType    checkUnlockFpsID = NAMEKEY_INVALID;
static GameWindow *   checkUnlockFps   = NULL;


static NameKeyType    checkTreeSwayID = NAMEKEY_INVALID;
static GameWindow *   checkTreeSway   = NULL;

/*

static NameKeyType    radioHighID = NAMEKEY_INVALID;
static GameWindow *   radioHigh   = NULL;
static NameKeyType    radioMediumID = NAMEKEY_INVALID;
static GameWindow *   radioMedium   = NULL;
static NameKeyType    radioLowID = NAMEKEY_INVALID;
static GameWindow *   radioLow   = NULL;

*/

//Added By Saad for the resolution confirmation dialog box
DisplaySettings oldDispSettings, newDispSettings;
Bool dispChanged = FALSE;
// Only an intact Modern High or Ultra follows a resolution change.
static Int resolutionPresetStep = -1;
static void updateResolutionSampling();
extern Int timer;
extern void DoResolutionDialog();

//
// Apply layout changes only after the options controls are no longer in use.
//
static Bool pendingShellRebuild = FALSE;
static Bool defaultsPressed = FALSE;
static OptionsRestartNotice restartNotice;
//

static Bool ignoreSelected = FALSE;
WindowLayout *OptionsLayout = NULL;
static GameWindow *optionsModalRoot = NULL;
static NameKeyType optionsReturnFocusID = NAMEKEY_INVALID;

//-------------------------------------------------------------------------------------------------
// The pages, and the buttons that show them.
//
// EA's screen was one panel with every control on it, and it was already out of room when it
// shipped - the language filter, the keyboard button and the four camera check boxes are all still
// in the layout, parked off the right edge with HIDDEN set because there was nowhere to put them.
// The layout sorts the controls into nine pages on the original grid (Tools/optionsmenu_layout.py);
// this is the two arrays that name them and the one function that decides which one you are
// looking at.  Shell::optionsLayoutFile names the file, OptionsMenuClassic.wnd.
//-------------------------------------------------------------------------------------------------
enum { OPTIONS_PAGE_EFFECTS = 2, OPTIONS_PAGE_WATER = 3, OPTIONS_PAGE_COUNT = 10 };

static const char *TheOptionsPageNames[ OPTIONS_PAGE_COUNT ] =
{
	"OptionsMenu.wnd:PageDisplay",
	"OptionsMenu.wnd:PageGraphics",
	"OptionsMenu.wnd:PageEffects",
	"OptionsMenu.wnd:PageWater",
	"OptionsMenu.wnd:PageAudio",
	"OptionsMenu.wnd:PageControls",
	"OptionsMenu.wnd:PageInterface",
	"OptionsMenu.wnd:PageNetwork",
	"OptionsMenu.wnd:PageHotkeys",
	"OptionsMenu.wnd:PageMods",
};

static const char *TheOptionsTabNames[ OPTIONS_PAGE_COUNT ] =
{
	"OptionsMenu.wnd:TabDisplay",
	"OptionsMenu.wnd:TabGraphics",
	"OptionsMenu.wnd:TabEffects",
	"OptionsMenu.wnd:TabWater",
	"OptionsMenu.wnd:TabAudio",
	"OptionsMenu.wnd:TabControls",
	"OptionsMenu.wnd:TabInterface",
	"OptionsMenu.wnd:TabNetwork",
	"OptionsMenu.wnd:TabHotkeys",
	"OptionsMenu.wnd:TabMods",
};

static GameWindow *		optionsPage[ OPTIONS_PAGE_COUNT ]	= { NULL };
static GameWindow *		optionsTab[ OPTIONS_PAGE_COUNT ]	= { NULL };
static NameKeyType		optionsTabID[ OPTIONS_PAGE_COUNT ] =
{
	NAMEKEY_INVALID, NAMEKEY_INVALID, NAMEKEY_INVALID, NAMEKEY_INVALID, NAMEKEY_INVALID, NAMEKEY_INVALID,
	NAMEKEY_INVALID, NAMEKEY_INVALID, NAMEKEY_INVALID, NAMEKEY_INVALID
};

// Tabs can have a supplemental page within the same Options layout.
static GameWindow *optionsMorePage[OPTIONS_PAGE_COUNT] = { NULL };
static GameWindow *optionsMoreButton[OPTIONS_PAGE_COUNT] = { NULL };
static Bool optionsMoreShown[OPTIONS_PAGE_COUNT] = { FALSE };

// Capability and match locks are distinct from dependencies on another pending setting.
static std::set<GameWindow *> lockedOptionsControls;
static std::vector<Int> pendingModernValues;
static Bool pendingModernUltra = FALSE;
static Bool optionsLocksBuilt = FALSE;
static Bool firewallTested = FALSE;
static Bool pendingFirewallRefresh = FALSE;
static UnsignedInt firewallBehaviorBeforeRefresh = 0;
static GameWindow *classicGraphicsCheckBox( void );
static void showClassicGraphicsChoice( void );
static Bool optionsControlLocked( GameWindow *control );
static void refreshOptionsDependencies( void );
static void forgetOptionsControls( void );

// The Hotkeys page, OptionsMenuHotkeys.cpp.  Its keys are written on Accept like the rest.
void OptionsModsInit();
void OptionsModsUpdate();
void OptionsModsClose();
Bool OptionsModsHandle(UnsignedInt msg, GameWindow *control, WindowMsgData row);
Bool OptionsModsAccept();
void OptionsModsDefaults();
void OptionsHotkeysInit( void );
Bool OptionsHotkeysSystem( UnsignedInt msg, GameWindow *control, WindowMsgData row );
Bool OptionsHotkeysKey( UnsignedByte key, Int state );
void OptionsHotkeysSave( void );
void OptionsHotkeysClose( void );

#if defined(ZH_RENDERER_SDL_VULKAN)
namespace {
enum class ShaderStep { Idle, Open, Scan, Start, Shaders, Prepare, Pipelines };
struct ShaderBuild {
	ShaderStep step = ShaderStep::Idle;
	bool rebuild = false;
	GameWindow *window = nullptr;
	MapPipelineCatalog maps;
	ShaderCache::Progress shaders{};
	unsigned queued = 0, failed = 0;
} shaderBuild;

void openShaderCache()
{
	const UnicodeString title = TheGameText->fetch("GUI:ShaderCacheTitle");
	if (!ShaderCache::Available() || !TheDisplay) {
		MessageBoxOk(title, TheGameText->fetch("GUI:ShaderCacheError"), nullptr);
		return;
	}
	const auto cache = ShaderCache::Inspect();
	const auto stats = ShaderCache::Stats();
	UnicodeString body;
	body.format(TheGameText->fetch("GUI:ShaderCacheStatus"), int(cache.Files), int((cache.Bytes + 1023) / 1024),
		int(stats.Hits), int(stats.Compiled));
	// The message box closes after the callback. Open the progress box on the next UI tick.
	MessageBoxActions(title, body, TheGameText->fetch("GUI:ShaderCacheCompile"),
		[] { shaderBuild.step = ShaderStep::Open; }, TheGameText->fetch("GUI:ShaderCacheRebuild"),
		[] { shaderBuild.step = ShaderStep::Open; shaderBuild.rebuild = true; });
}

void cancelShaderBuild()
{
	if (shaderBuild.step == ShaderStep::Pipelines && TheDisplay)
		TheDisplay->preloadRenderPipelines(RenderWarmupPhase::CancelMaps, &shaderBuild.maps.batch);
	ShaderCache::Cancel();
	shaderBuild = {};
}

void finishShaderBuild(const UnicodeString &body)
{
	TheWindowManager->winDestroy(shaderBuild.window);
	shaderBuild = {};
	MessageBoxOk(TheGameText->fetch("GUI:ShaderCacheTitle"), body, nullptr);
}

void updateShaderCache()
{
	if (shaderBuild.step == ShaderStep::Idle) return;
	UnicodeString body;
	auto &maps = shaderBuild.maps;
	auto &shaders = shaderBuild.shaders;
	const auto &stats = maps.batch.Stats;
	switch (shaderBuild.step) {
	case ShaderStep::Open:
		shaderBuild.window = MessageBoxCancel(TheGameText->fetch("GUI:ShaderCacheTitle"),
			TheGameText->fetch("GUI:ShaderCachePreparing"), cancelShaderBuild);
		if (!shaderBuild.window) { cancelShaderBuild(); return; }
		if (!shaderBuild.rebuild) maps.begin();
		shaderBuild.step = shaderBuild.rebuild ? ShaderStep::Start : ShaderStep::Scan;
		return;
	case ShaderStep::Scan:
		if (maps.scan()) shaderBuild.step = ShaderStep::Start;
		body.format(TheGameText->fetch("GUI:ShaderCacheScan"), int(maps.scanned), int(maps.paths.size()));
		MessageBoxSetStatus(shaderBuild.window, body);
		return;
	case ShaderStep::Start:
		if (!TheDisplay->preloadRenderPipelines(RenderWarmupPhase::CollectShaders) || !ShaderCache::Start(shaderBuild.rebuild)) {
			finishShaderBuild(TheGameText->fetch("GUI:ShaderCacheError"));
			return;
		}
		shaderBuild.step = ShaderStep::Shaders;
		break;
	case ShaderStep::Shaders:
		break;
	case ShaderStep::Prepare:
		if (!TheDisplay->preloadRenderPipelines(RenderWarmupPhase::PrepareMaps, &maps.batch)) {
			finishShaderBuild(TheGameText->fetch("GUI:ShaderCacheError"));
			return;
		}
		shaderBuild.queued = stats.Pending;
		shaderBuild.failed = stats.Failed;
		shaderBuild.step = ShaderStep::Pipelines;
		return;
	case ShaderStep::Pipelines:
		TheDisplay->preloadRenderPipelines(RenderWarmupPhase::PollMaps, &maps.batch);
		shaderBuild.failed += stats.Failed;
		if (stats.Pending) {
			body.format(TheGameText->fetch("GUI:ShaderCachePipelines"), int(shaderBuild.queued - stats.Pending), int(shaderBuild.queued));
			MessageBoxSetStatus(shaderBuild.window, body);
			return;
		}
		DEBUG_LOG(("ShaderCache: manual pipelines queued %u, failed %u, maps %u, skipped %u\n",
			shaderBuild.queued, shaderBuild.failed, maps.scanned - maps.skipped, maps.skipped));
		break;
	case ShaderStep::Idle:
		return;
	}
	if (shaderBuild.step == ShaderStep::Shaders) {
		shaders = ShaderCache::Poll();
		if (shaders.Running) {
			body.format(TheGameText->fetch("GUI:ShaderCacheProgress"), int(shaders.Done), int(shaders.Total));
			MessageBoxSetStatus(shaderBuild.window, body);
			return;
		}
		if (!shaderBuild.rebuild) {
			shaderBuild.step = ShaderStep::Prepare;
			MessageBoxSetStatus(shaderBuild.window, TheGameText->fetch("GUI:ShaderCacheQueue"));
			return;
		}
	}
	const auto cache = ShaderCache::Inspect();
	const unsigned reused = shaders.Total - shaders.Compiled - shaders.Failed;
	DEBUG_LOG(("ShaderCache: manual build saved %u, reused %u, failed %u\n", shaders.Compiled, reused, shaders.Failed));
	body.format(TheGameText->fetch("GUI:ShaderCacheResult"), int(shaders.Compiled), int(reused),
		int(shaders.Failed), int(cache.Files), int((cache.Bytes + 1023) / 1024));
	if (!shaderBuild.rebuild) {
		UnicodeString result;
		result.format(TheGameText->fetch("GUI:ShaderCacheMaps"), int(maps.scanned - maps.skipped), int(maps.skipped));
		body.concat(result);
		if (shaderBuild.failed) {
			body.concat(TheGameText->fetch("GUI:ShaderCachePipelineError"));
		} else if (shaderBuild.queued) {
			result.format(TheGameText->fetch("GUI:ShaderCachePipelineSaved"), int(shaderBuild.queued));
			body.concat(result);
		} else {
			body.concat(TheGameText->fetch("GUI:ShaderCachePipelineCurrent"));
		}
	}
	finishShaderBuild(body);
}
}
#endif

// The wave and reflection controls require the SDL Modern water backend.
static Bool modernWaterSettingsSupported( void )
{
	return WaterScreenReflection::Supported();
}

// Only legacy builds have a fourth shadow quality level. Their fallback device
// shows High while preserving the saved preference.
static Bool rayTracedShadowsHidden( const OptionDef& def )
{
#if defined(ZH_RENDERER_SDL_GPU)
	return FALSE;
#else
	return !TheGlobalData->m_direct3D11 && strcmp(def.iniKey, "ShadowQuality") == 0;
#endif
}

// Measure translated captions in their native font. Checkbox text starts after the square.
static void fitOptionsCaption( GameWindow *window, DisplayString *measure )
{
	GameFont *font = window->winGetFont();
	if( !font ) return;
	const UnsignedInt style = window->winGetStyle();
	const UnicodeString text = BitTest(style, GWS_STATIC_TEXT) ? GadgetStaticTextGetText(window) : window->winGetText();
	if( text.isEmpty() ) return;
	Int width, height;
	window->winGetSize( &width, &height );
	const Int available = width - (BitTest(style, GWS_CHECK_BOX) ? height : 8);
	measure->setUseHotkey( BitTest(window->winGetStatus(), WIN_STATUS_HOTKEY_TEXT) );
	measure->setText( text );
	measure->setFont( font );
	Int captionWidth;
	measure->getSize( &captionWidth, NULL );
	const Int minimum = 8;
	while( captionWidth > available && font->pointSize > minimum )
	{
		GameFont *smaller = TheFontLibrary->getFont( font->nameString, font->pointSize - 1, font->bold );
		if( !smaller ) break;
		font = smaller;
		measure->setFont( font );
		measure->getSize( &captionWidth, NULL );
	}
	if( font != window->winGetFont() ) window->winSetFont( font );
}

static void fitOptionsCaptions( void )
{
	if( !TheFontLibrary || !TheDisplayStringManager ) return;
	DisplayString *measure = TheDisplayStringManager->newDisplayString();
	if( !measure ) return;
	for( Int i = 0; i < OPTIONS_PAGE_COUNT; ++i )
	{
		if( optionsTab[i] ) fitOptionsCaption( optionsTab[i], measure );
		// Effects and Water use single-line labels and checkboxes in three fixed columns.
		if( (i != OPTIONS_PAGE_EFFECTS && i != OPTIONS_PAGE_WATER) || !optionsPage[i] ) continue;
		for( GameWindow *row = optionsPage[i]->winGetChild(); row; row = row->winGetNext() )
			if( row->winGetStyle() & (GWS_STATIC_TEXT | GWS_CHECK_BOX) )
				fitOptionsCaption( row, measure );
	}
	TheDisplayStringManager->freeDisplayString( measure );
}

//-------------------------------------------------------------------------------------------------
/** Show one page and hide the rest.
	*
	* The page you are on is the disabled button, which is the one piece of tab feedback available
	* without drawing new artwork: a pressed-looking tab would need a second image per button, and
	* the buttons are cloned from one that already exists. */
//-------------------------------------------------------------------------------------------------
static void showOptionsPage( Int which )
{
	if( which < 0 || which >= OPTIONS_PAGE_COUNT )
		which = 0;
	for( Int i = 0; i < OPTIONS_PAGE_COUNT; ++i )
	{
		if( optionsPage[ i ] )
			optionsPage[ i ]->winHide( i != which || optionsMoreShown[i] );
		if( optionsMorePage[i] )
			optionsMorePage[i]->winHide( i != which || !optionsMoreShown[i] );
		if( optionsMoreButton[i] )
		{
			optionsMoreButton[i]->winHide( i != which || optionsMorePage[i] == NULL );
			GadgetButtonSetText( optionsMoreButton[i], TheGameText->fetch(optionsMoreShown[i] ? "GUI:OptionsLess" : "GUI:OptionsMore") );
		}
		if( optionsTab[ i ] )
			optionsTab[ i ]->winEnable( i != which );
	}
}

//-------------------------------------------------------------------------------------------------
// The main menu's button columns under the options panel.
//
// The panel is the layouts' see-through black, so over the main menu its buttons showed through as
// ghosts on every page.  While options is up over a main menu on screen, the columns are hidden, and
// shown again on the way out.  The panel's draw hides them each frame rather than once: a main menu
// transition still running when options opens (-optionsmenu opens it over the menu's first frames)
// shows its column again when it ends.  The main menu's logo and frame stay; they are the screen's
// mark and its edge.
//-------------------------------------------------------------------------------------------------
enum { MAIN_MENU_COLUMN_COUNT = 7 };

static const char *TheMainMenuColumnNames[ MAIN_MENU_COLUMN_COUNT ] =
{
	"MainMenu.wnd:MapBorder",
	"MainMenu.wnd:MapBorder1",
	"MainMenu.wnd:MapBorder2",
	"MainMenu.wnd:MapBorder3",
	"MainMenu.wnd:MapBorder4",
	"MainMenu.wnd:MapBorder5",
	"MainMenu.wnd:MapBorder6",
};

static Bool mainMenuColumnHidden[ MAIN_MENU_COLUMN_COUNT ] = { FALSE };
static GameWinDrawFunc optionsPanelDraw = NULL;

/** The main menu's parent window when the main menu is what options opened over, else NULL. */
static GameWindow *mainMenuOnScreen( void )
{
	GameWindow *mainMenu = TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "MainMenu.wnd:MainMenuParent" ) );
	if( mainMenu == NULL || mainMenu->winIsHidden() )
		return NULL;
	return mainMenu;
}

static void hideMainMenuColumns( void )
{
	GameWindow *mainMenu = mainMenuOnScreen();
	if( mainMenu == NULL )
		return;
	for( Int i = 0; i < MAIN_MENU_COLUMN_COUNT; ++i )
	{
		GameWindow *column = TheWindowManager->winGetWindowFromId( mainMenu, TheNameKeyGenerator->nameToKey( TheMainMenuColumnNames[ i ] ) );
		// a mod's MainMenu.wnd is retail's: no MapBorder5 or MapBorder6
		if( !column || column->winIsHidden() )
			continue;
		column->winHide( TRUE );
		mainMenuColumnHidden[ i ] = TRUE;
	}
}

static void showMainMenuColumns( void )
{
	GameWindow *mainMenu = mainMenuOnScreen();
	for( Int i = 0; i < MAIN_MENU_COLUMN_COUNT; ++i )
	{
		if( mainMenu != NULL && mainMenuColumnHidden[ i ] )
		{
			GameWindow *column = TheWindowManager->winGetWindowFromId( mainMenu, TheNameKeyGenerator->nameToKey( TheMainMenuColumnNames[ i ] ) );
			if( column )
				column->winHide( FALSE );
		}
		mainMenuColumnHidden[ i ] = FALSE;
	}
}

static void drawOptionsPanel( GameWindow *window, WinInstanceData *instData )
{
	hideMainMenuColumns();
	if( optionsPanelDraw ) optionsPanelDraw( window, instData );
}

enum Detail
{
	ULTRADETAIL = 0,
	HIGHDETAIL,
	MEDIUMDETAIL,
	LOWDETAIL,
	CUSTOMDETAIL,

	DETAIL,
};


/** The GameLOD level behind a preset entry of the detail box, which lists them Ultra first. */
static StaticGameLODLevel detailLevel( Int index )
{
	return (StaticGameLODLevel)( STATIC_GAME_LOD_ULTRA - index );
}

OptionPreferences::OptionPreferences( void )
{
	// note, the superclass will put this in the right dir automatically, this is just a leaf name
	load("Options.ini");
}

OptionPreferences::~OptionPreferences()
{
}


Int OptionPreferences::getCampaignDifficulty(void)
{
	OptionPreferences::const_iterator it = find("CampaignDifficulty");
	if (it == end())
		return TheScriptEngine->getGlobalDifficulty();

	Int factor = atoi(it->second.str());
	if (factor < DIFFICULTY_EASY)
		factor = DIFFICULTY_EASY;
	if (factor > DIFFICULTY_HARD)
		factor = DIFFICULTY_HARD;
	
	return factor;
}

void OptionPreferences::setCampaignDifficulty( Int diff )
{
	AsciiString prefString;
	prefString.format("%d", diff );
	(*this)["CampaignDifficulty"] = prefString;
}

UnsignedInt OptionPreferences::getLANIPAddress(void)
{
	AsciiString selectedIP = (*this)["IPAddress"];
	IPEnumeration IPs;
	EnumeratedIP *IPlist = IPs.getAddresses();
	while (IPlist)
	{
		if (selectedIP.compareNoCase(IPlist->getIPstring()) == 0)
		{
			return IPlist->getIP();
		}
		IPlist = IPlist->getNext();
	}
	return TheGlobalData->m_defaultIP;
}

void OptionPreferences::setLANIPAddress( AsciiString IP )
{
	(*this)["IPAddress"] = IP;
}

void OptionPreferences::setLANIPAddress( UnsignedInt IP )
{
	AsciiString tmp;
	tmp.format("%d.%d.%d.%d", ((IP & 0xff000000) >> 24), ((IP & 0xff0000) >> 16), ((IP & 0xff00) >> 8), (IP & 0xff));
	(*this)["IPAddress"] = tmp;
}

UnsignedInt OptionPreferences::getOnlineIPAddress(void)
{
	AsciiString selectedIP = (*this)["GameSpyIPAddress"];
	IPEnumeration IPs;
	EnumeratedIP *IPlist = IPs.getAddresses();
	while (IPlist)
	{
		if (selectedIP.compareNoCase(IPlist->getIPstring()) == 0)
		{
			return IPlist->getIP();
		}
		IPlist = IPlist->getNext();
	}
	return TheGlobalData->m_defaultIP;
}

void OptionPreferences::setOnlineIPAddress( AsciiString IP )
{
	(*this)["GameSpyIPAddress"] = IP;
}

void OptionPreferences::setOnlineIPAddress( UnsignedInt IP )
{
	AsciiString tmp;
	tmp.format("%d.%d.%d.%d", ((IP & 0xff000000) >> 24), ((IP & 0xff0000) >> 16), ((IP & 0xff00) >> 8), (IP & 0xff));
	(*this)["GameSpyIPAddress"] = tmp;
}

/// Each mouse keeps its own Alternate Mouse Setup line: every file already holds Classic's
/// UseAlternateMouse = no, which must not take the Reforged mouse's right-button orders away
static const char *alternateMouseKey( Bool reforged )
{
	return reforged ? "UseAlternateMouseReforged" : "UseAlternateMouse";
}

Bool OptionPreferences::getAlternateMouseModeEnabled(Bool reforged)
{
	OptionPreferences::const_iterator it = find( alternateMouseKey( reforged ) );
	if (it == end())
		return reforged ? TheGlobalData->m_useAlternateMouseReforged : TheGlobalData->m_useAlternateMouse;

	return strcasecmp(it->second.str(), "yes") == 0;
}

Bool OptionPreferences::getRetaliationModeEnabled(void)
{
	OptionPreferences::const_iterator it = find("Retaliation");
	if (it == end())
		return TheGlobalData->m_clientRetaliationModeEnabled;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getDoubleClickAttackMoveEnabled(void)
{
	OptionPreferences::const_iterator it = find("UseDoubleClickAttackMove");
	if( it == end() )
		return TheGlobalData->m_doubleClickAttackMove;

	if( strcasecmp( it->second.str(), "yes" ) == 0 )
		return TRUE;

	return FALSE;
}

Real OptionPreferences::getScrollFactor(void)
{
	OptionPreferences::const_iterator it = find("ScrollFactor");
	if (it == end())
		return TheGlobalData->m_keyboardDefaultScrollFactor;

	Int factor = atoi(it->second.str());
	if (factor < 0)
		factor = 0;
	if (factor > 100)
		factor = 100;
	
	return factor/100.0f;
}

Bool OptionPreferences::usesSystemMapDir(void)
{
	OptionPreferences::const_iterator it = find("UseSystemMapDir");
	if (it == end())
		return TRUE;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::saveCameraInReplays(void)
{
	OptionPreferences::const_iterator it = find("SaveCameraInReplays");
	if (it == end())
		return TRUE;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::useCameraInReplays(void)
{
	OptionPreferences::const_iterator it = find("UseCameraInReplays");
	if (it == end())
		return TRUE;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Int OptionPreferences::getIdealStaticGameDetail(void)
{
	OptionPreferences::const_iterator it = find("IdealStaticGameLOD");
	if (it == end())
		return STATIC_GAME_LOD_UNKNOWN;

	return TheGameLODManager->getStaticGameLODIndex(it->second);
}

Int OptionPreferences::getStaticGameDetail(void)
{
	OptionPreferences::const_iterator it = find("StaticGameLOD");
	if (it == end())
		return TheGameLODManager->getStaticLODLevel();

	return TheGameLODManager->getStaticGameLODIndex(it->second);
}

Bool OptionPreferences::getSendDelay(void)
{
	OptionPreferences::const_iterator it = find("SendDelay");
	if (it == end())
		return TheGlobalData->m_firewallSendDelay;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Int OptionPreferences::getFirewallBehavior()
{
	OptionPreferences::const_iterator it = find("FirewallBehavior");
	if (it == end())
		return TheGlobalData->m_firewallBehavior;

	Int behavior = atoi(it->second.str());
	if (behavior < 0)
	{
		behavior = 0;
	}
	return behavior;
}

Short OptionPreferences::getFirewallPortAllocationDelta()
{
	OptionPreferences::const_iterator it = find("FirewallPortAllocationDelta");
	if (it == end()) {
		return TheGlobalData->m_firewallPortAllocationDelta;
	}

	Short delta = atoi(it->second.str());
	return delta;
}

UnsignedShort OptionPreferences::getFirewallPortOverride()
{
	OptionPreferences::const_iterator it = find("FirewallPortOverride");
	if (it == end()) {
		return TheGlobalData->m_firewallPortOverride;
	}

	Int override = atoi(it->second.str());
	if (override < 0 || override > 65535)
		override = 0;
	return override;
}

Bool OptionPreferences::getFirewallNeedToRefresh()
{
	OptionPreferences::const_iterator it = find("FirewallNeedToRefresh");
	if (it == end()) {
		return FALSE;
	}

	Bool retval = FALSE;
	AsciiString str = it->second;
	if (str.compareNoCase("TRUE") == 0) {
		retval = TRUE;
	}
	return retval;
}

AsciiString OptionPreferences::getPreferred3DProvider(void)
{
	OptionPreferences::const_iterator it = find("3DAudioProvider");
	if (it == end())
		return TheAudio->getAudioSettings()->m_preferred3DProvider[MAX_HW_PROVIDERS];
	return it->second;
}

AsciiString OptionPreferences::getSpeakerType(void)
{
	OptionPreferences::const_iterator it = find("SpeakerType");
	if (it == end())
		return TheAudio->translateUnsignedIntToSpeakerType(TheAudio->getAudioSettings()->m_defaultSpeakerType2D);
	return it->second;
}

Real OptionPreferences::getSoundVolume(void)
{
	OptionPreferences::const_iterator it = find("SFXVolume");
	if (it == end())
	{
		Real relative = TheAudio->getAudioSettings()->m_relative2DVolume;
		if( relative < 0 )
		{
			Real scale = 1.0f + relative;
			return TheAudio->getAudioSettings()->m_defaultSoundVolume * 100.0f * scale;
		}
		return TheAudio->getAudioSettings()->m_defaultSoundVolume * 100.0f;
	}

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

Real OptionPreferences::get3DSoundVolume(void)
{
	OptionPreferences::const_iterator it = find("SFX3DVolume");
	if (it == end())
	{
		Real relative = TheAudio->getAudioSettings()->m_relative2DVolume;
		if( relative > 0 )
		{
			Real scale = 1.0f - relative;
			return TheAudio->getAudioSettings()->m_default3DSoundVolume * 100.0f * scale;
		}
		return TheAudio->getAudioSettings()->m_default3DSoundVolume * 100.0f;
	}

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

Real OptionPreferences::getSpeechVolume(void)
{
	OptionPreferences::const_iterator it = find("VoiceVolume");
	if (it == end())
		return TheAudio->getAudioSettings()->m_defaultSpeechVolume * 100.0f;

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

Bool OptionPreferences::getCloudShadowsEnabled(void)
{
	OptionPreferences::const_iterator it = find("UseCloudMap");
	if (it == end())
		return TheGlobalData->m_useCloudMap;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getLightmapEnabled(void)
{
	OptionPreferences::const_iterator it = find("UseLightMap");
	if (it == end())
		return TheGlobalData->m_useLightMap;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getSmoothWaterEnabled(void)
{
	OptionPreferences::const_iterator it = find("ShowSoftWaterEdge");
	if (it == end())
		return TheGlobalData->m_showSoftWaterEdge;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getTreesEnabled(void)
{
	OptionPreferences::const_iterator it = find("ShowTrees");
	if (it == end())
		return TheGlobalData->m_useTrees;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getExtraAnimationsDisabled(void)
{
	OptionPreferences::const_iterator it = find("ExtraAnimations");
	if (it == end())
		return TheGlobalData->m_useDrawModuleLOD;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return FALSE;	//we are enabling extra animations, so disabled LOD
	}
	return TRUE;
}

/** Swaying trees used to ride on ExtraAnimations, so an Options.ini written before they had a box of
	* their own keeps doing what that setting did. */
Bool OptionPreferences::getTreeSwayEnabled(void)
{
	OptionPreferences::const_iterator it = find("TreeSway");
	if (it == end())
		return !getExtraAnimationsDisabled();

	return strcasecmp(it->second.str(), "yes") == 0;
}

Bool OptionPreferences::getDynamicLODEnabled(void)
{
	OptionPreferences::const_iterator it = find("DynamicLOD");
	if (it == end())
		return TheGlobalData->m_enableDynamicLOD;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getFPSLimitEnabled(void)
{
	OptionPreferences::const_iterator it = find("FPSLimit");
	if (it == end())
		return TheGlobalData->m_useFpsLimit;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::get3DShadowsEnabled(void)
{
	OptionPreferences::const_iterator it = find("UseShadowVolumes");
	if (it == end())
		return TheGlobalData->m_useShadowVolumes;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::get2DShadowsEnabled(void)
{
	OptionPreferences::const_iterator it = find("UseShadowDecals");
	if (it == end())
		return TheGlobalData->m_useShadowDecals;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getBuildingOcclusionEnabled(void)
{
	OptionPreferences::const_iterator it = find("BuildingOcclusion");
	if (it == end())
		return TheGlobalData->m_enableBehindBuildingMarkers;

	if (strcasecmp(it->second.str(), "yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Int OptionPreferences::getParticleCap(void)
{
	OptionPreferences::const_iterator it = find("MaxParticleCount");
	if (it == end())
		return TheGlobalData->m_maxParticleCount;

	Int factor = (Int) atoi(it->second.str());
	if (factor < 100)	//clamp to at least 100 particles.
		factor = 100;

	return factor;
}

/* There is deliberately no MaxCameraHeight here.  The zoom ceiling is how much of the battlefield
	 you can see at once, so a local Options.ini key would hand one player a permanent advantage over
	 everyone else in the game - and unlike GameData.ini, Options.ini is not covered by the file
	 mismatch check that refuses to start a LAN game between machines whose data differs.  The
	 ceiling is fixed for everyone at ZOOM_OUT_LIMIT_FACTOR times the GameData.ini value. */

/* The fourteen getters that used to sit here - EdgeScrollInWindowedMode through BloomThreshold -
	 were fourteen copies of the same six lines, and the copy is what made adding a setting cost ten
	 edits.  They are rows in TheOptionCatalog now (Common/OptionsCatalog.cpp), which also gives them
	 the half they never had: the menu can write them back. */

Int OptionPreferences::getTextureReduction(void)
{
	OptionPreferences::const_iterator it = find("TextureReduction");
	if (it == end())
		return -1;	//unknown texture reduction

	Int factor = (Int) atoi(it->second.str());
	if (factor > 2)	//clamp it.
		factor=2;
	return factor;
}

Real OptionPreferences::getGammaValue(void)
{
	OptionPreferences::const_iterator it = find("Gamma");
 	if (it == end())
 		return 50.0f;
 
 	Real gamma = (Real) atoi(it->second.str());
 	return gamma;
}

void OptionPreferences::getResolution(Int *xres, Int *yres)
{
	*xres = TheGlobalData->m_xResolution;
	*yres = TheGlobalData->m_yResolution;

	OptionPreferences::const_iterator it = find("Resolution");
	if (it == end())
		return;

	Int selectedXRes,selectedYRes;
	if (sscanf(it->second.str(),"%d%d", &selectedXRes, &selectedYRes) != 2)
		return;

	*xres=selectedXRes;
	*yres=selectedYRes;
}

Real OptionPreferences::getMusicVolume(void)
{
	OptionPreferences::const_iterator it = find("MusicVolume");
	if (it == end())
		return TheAudio->getAudioSettings()->m_defaultMusicVolume * 100.0f;

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

static OptionPreferences *pref = NULL;

static void setDefaults( void )
{
	//-------------------------------------------------------------------------------------------------
	// provider type
//	GadgetCheckBoxSetChecked(checkAudioHardware, FALSE);

	//-------------------------------------------------------------------------------------------------
	// speaker type
//	GadgetCheckBoxSetChecked(checkAudioSurround, FALSE);

	//-------------------------------------------------------------------------------------------------
	// language filter
	if( checkLanguageFilter ) GadgetCheckBoxSetChecked( checkLanguageFilter, TRUE );

	//-------------------------------------------------------------------------------------------------
	// send Delay (the network controls stay locked during a match)
	if( checkSendDelay->winGetEnabled() ) GadgetCheckBoxSetChecked(checkSendDelay, FALSE);
	
	// Default puts the *game* options back to their defaults.  It used to reach into the display
	// settings too - re-running the machine benchmark and dropping the resolution to 800x600 - so
	// one click on a menu full of audio and control settings threw away a monitor's worth of
	// picture and there was no undo.
	const Bool modifyDisplaySettings = FALSE;

	//-------------------------------------------------------------------------------------------------
	// LOD
	if (modifyDisplaySettings && ((TheGameLogic->isInGame() == FALSE) || (TheGameLogic->isInShellGame() == TRUE))) {
		StaticGameLODLevel level=TheGameLODManager->findStaticLODLevel();
		switch (level)
		{
		case STATIC_GAME_LOD_LOW:
			GadgetComboBoxSetSelectedPos(comboBoxDetail, LOWDETAIL);
			break;
		case STATIC_GAME_LOD_MEDIUM:
			GadgetComboBoxSetSelectedPos(comboBoxDetail, MEDIUMDETAIL);
			break;
		case STATIC_GAME_LOD_HIGH:
			GadgetComboBoxSetSelectedPos(comboBoxDetail, HIGHDETAIL);
			break;
		case STATIC_GAME_LOD_ULTRA:
			GadgetComboBoxSetSelectedPos(comboBoxDetail, ULTRADETAIL);
			break;
		case STATIC_GAME_LOD_CUSTOM:
			GadgetComboBoxSetSelectedPos(comboBoxDetail, CUSTOMDETAIL);
			break;
		default:
			DEBUG_ASSERTCRASH(FALSE,("Tried to set comboBoxDetail to a value of %d ", TheGameLODManager->getStaticLODLevel()) );
		};
	}
	
	//-------------------------------------------------------------------------------------------------
	// Mouse Mode
	// the box's default is the mouse's: off for Classic, on for Reforged
	GadgetCheckBoxSetChecked(checkAlternateMouse, !TheGlobalData->isClassicMouse());
	GadgetCheckBoxSetChecked(checkRetaliation, TRUE );
	GadgetCheckBoxSetChecked( checkDoubleClickAttackMove, FALSE );

	//-------------------------------------------------------------------------------------------------
//	// scroll speed val
	Int valMin, valMax;
//	GadgetSliderGetMinMax(sliderScrollSpeed,&valMin, &valMax);
//	GadgetSliderSetPosition(sliderScrollSpeed, ((valMax - valMin) / 2 + valMin));
	Int scrollPos = (Int)(TheGlobalData->m_keyboardDefaultScrollFactor*100.0f);
	GadgetSliderSetPosition( sliderScrollSpeed, scrollPos );


	//-------------------------------------------------------------------------------------------------
	// slider music volume
	GadgetSliderGetMinMax(sliderMusicVolume,&valMin, &valMax);
	GadgetSliderSetPosition(sliderMusicVolume,REAL_TO_INT(TheAudio->getAudioSettings()->m_defaultMusicVolume * 100.0f));

	//-------------------------------------------------------------------------------------------------
	// slider SFX volume
	GadgetSliderGetMinMax(sliderSFXVolume,&valMin, &valMax);
	Real maxVolume = MAX( TheAudio->getAudioSettings()->m_defaultSoundVolume, TheAudio->getAudioSettings()->m_default3DSoundVolume );
	GadgetSliderSetPosition( sliderSFXVolume, REAL_TO_INT( maxVolume * 100.0f ) );

	//-------------------------------------------------------------------------------------------------
	// slider Voice volume
	GadgetSliderGetMinMax(sliderVoiceVolume,&valMin, &valMax);
	GadgetSliderSetPosition(sliderVoiceVolume, REAL_TO_INT(TheAudio->getAudioSettings()->m_defaultSpeechVolume * 100.0f));

	//-------------------------------------------------------------------------------------------------
 	// slider Gamma
 	GadgetSliderGetMinMax(sliderGamma,&valMin, &valMax);
 	GadgetSliderSetPosition(sliderGamma, ((valMax - valMin) / 2 + valMin));

	//-------------------------------------------------------------------------------------------------
 	// Texture resolution slider
	//

	if( comboBoxDetail->winGetEnabled() )
	{	
		Int	txtFact=TheGameLODManager->getRecommendedTextureReduction();

		GadgetSliderSetPosition( sliderTextureResolution, 2-txtFact);

		//-------------------------------------------------------------------------------------------------
 		// 3D Shadows checkbox
		//
		GadgetCheckBoxSetChecked( check3DShadows, TheGlobalData->m_useShadowVolumes);

		//-------------------------------------------------------------------------------------------------
 		// 2D Shadows checkbox
		//
		GadgetCheckBoxSetChecked( check2DShadows, TheGlobalData->m_useShadowDecals);

		//-------------------------------------------------------------------------------------------------
 		// Cloud Shadows checkbox
		//
		GadgetCheckBoxSetChecked( checkCloudShadows, TheGlobalData->m_useCloudMap);

		//-------------------------------------------------------------------------------------------------
 		// Ground Lighting (lightmap) checkbox
		//
		GadgetCheckBoxSetChecked( checkGroundLighting, TheGlobalData->m_useLightMap);

		//-------------------------------------------------------------------------------------------------
 		// Smooth Water Border checkbox
		//
		GadgetCheckBoxSetChecked( checkSmoothWater, TheGlobalData->m_showSoftWaterEdge);

		//-------------------------------------------------------------------------------------------------
 		// Extra Animations (buildups) and Swaying Trees checkboxes
		//
		GadgetCheckBoxSetChecked( checkExtraAnimations, !TheGlobalData->m_useDrawModuleLOD);
		// the fork's box: a stock OptionsMenu.wnd that wins over Run/Window has none
		if( checkTreeSway )
			GadgetCheckBoxSetChecked( checkTreeSway, TheGlobalData->m_useTreeSway);

		//-------------------------------------------------------------------------------------------------
 		// DisableDynamicLOD
		//
		GadgetCheckBoxSetChecked( checkNoDynamicLod, !TheGlobalData->m_enableDynamicLOD);

		//-------------------------------------------------------------------------------------------------
 		// Disable FPS Limit
		//
		GadgetCheckBoxSetChecked( checkUnlockFps, !TheGlobalData->m_useFpsLimit);

		//-------------------------------------------------------------------------------------------------
 		// Building Occlusion checkbox
		//
		GadgetCheckBoxSetChecked( checkBuildingOcclusion, TheGlobalData->m_enableBehindBuildingMarkers);

		//-------------------------------------------------------------------------------------------------
 		// Particle Cap slider
		//
		GadgetSliderSetPosition( sliderParticleCap, TheGlobalData->m_maxParticleCount);

		//-------------------------------------------------------------------------------------------------
 		// Trees and Shrubs
		//
		GadgetCheckBoxSetChecked( checkProps, TheGlobalData->m_useTrees);
	}
}

//-------------------------------------------------------------------------------------------------
/** The control this catalog row is shown by, or NULL while the row has no control yet. */
//-------------------------------------------------------------------------------------------------
static GameWindow *findOptionWidget( const OptionDef& def )
{
	if( def.widgetName == NULL || def.widgetName[ 0 ] == 0 )
		return NULL;

	return TheWindowManager->winGetWindowFromId(
		NULL, TheNameKeyGenerator->nameToKey( AsciiString( def.widgetName ) ) );
}

// A two-way choice such as Classic/Modern can keep its yes/no Options.ini key.
static OptionKind catalogWidgetKind( const OptionDef& def, GameWindow *widget )
{
	if( def.kind == OPTION_BOOL && BitTest( widget->winGetStyle(), GWS_COMBO_BOX ) )
		return OPTION_ENUM;
	return def.kind;
}

#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
// Probe only a pending enable. Success remains cached on the actual device; Cancel
// leaves the saved/live opt-in unchanged. Unsupported adapters remain clickable.
static Bool validateHardwareRayTracingChoice(GameWindow *widget, Bool immediate)
{
    if (!widget || !GadgetCheckBoxIsChecked(widget)) return TRUE;
    std::string error;
    if (HardwareRayTracing::Probe(error)) return TRUE;
    GadgetCheckBoxSetChecked(widget,FALSE);
    DEBUG_LOG(("Hardware ray tracing enable refused: %s\n",error.c_str()));
    if (immediate)
        MessageBoxOk(TheGameText->fetch("GUI:UseHardwareRayTracing"),
            TheGameText->fetch("GUI:HardwareRayTracingUnavailable"),NULL);
    else HardwareRayTracing::QueueUnavailableNotice();
    return FALSE;
}
#endif

#if defined(ZH_RENDERER_SDL_GPU)
// Query the active device for each effect before enabling or saving it.
static Bool nativeRendererOptionAvailable(const OptionDef &def, Bool &supported)
{
    struct Requirement { const char *Key; RendererFeature Feature; };
    static const Requirement requirements[] = {
        {"MapLight", RendererFeature::AtmosphereHaze},
        {"TeamGlow", RendererFeature::TeamGlow},
        {"WaterFoam", RendererFeature::WaterFoam},
        {"Firelight", RendererFeature::PerPixelLights},
        {"HemiAmbient", RendererFeature::HemisphericAmbient},
        {"AmbientOcclusion", RendererFeature::AmbientOcclusion},
        {"InternalHdr", RendererFeature::InternalHDR},
        {"Weather", RendererFeature::Weather},
        {"WaterSplashes", RendererFeature::ClassicWaterSplashes},
        {"Atmosphere", RendererFeature::AtmosphereHaze},
        {"StructureCollapse", RendererFeature::BuildingCollapse},
        {"GroundFoliage", RendererFeature::GroundFoliage},
        {"EnhancedGrass", RendererFeature::GroundFoliage},
        {"InteractiveVegetation", RendererFeature::InteractiveVegetation},
        {"EnhancedTrees", RendererFeature::GroundFoliage},
        {"LeafLightingMotion", RendererFeature::GroundFoliage},
        {"TerrainRelief", RendererFeature::TerrainRelief},
        {"SunShafts", RendererFeature::SunShafts}
    };
    for (unsigned i = 0; i < ARRAY_SIZE(requirements); ++i) {
        if (strcmp(def.iniKey, requirements[i].Key) == 0) {
            supported = TheDisplay && TheDisplay->supportsRendererFeature(requirements[i].Feature);
            return TRUE;
        }
    }
    return FALSE;
}
#endif

//-------------------------------------------------------------------------------------------------
/** GlobalData -> the controls, for every catalog row that has one.
	*
	* This is the pass EA wrote by hand once per setting, in three places each.  A combo box builds
	* its entries here too: an OPTION_ENUM's labelKey with the value appended is the CSF key, so
	* HealthBars with hi = 3 reads GUI:HealthBars0 through GUI:HealthBars3 and a fifth mode is a
	* bigger hi and one more string. */
//-------------------------------------------------------------------------------------------------
static Bool isHDPortraitChoice( const OptionDef& def )
{
    return strcmp(def.iniKey, "HDPortraits") == 0;
}

static void fillCatalogWidgets( void )
{
	const Color entryColor = GameMakeColor( 255, 255, 255, 255 );

	pendingModernValues.clear();
	pendingModernUltra = FALSE;
	const Bool waterSettingsSupported = modernWaterSettingsSupported();

	for( Int i = 0; i < TheOptionCatalogCount; ++i )
	{
		const OptionDef& def = TheOptionCatalog[ i ];
		GameWindow *widget = findOptionWidget( def );
		if( widget == NULL )
			continue;

		// A reused layout may still carry a dependency's grey state from the last open.
		// Establish the native baseline before current device and match locks are applied.
		widget->winEnable(TRUE);
		if (strcmp(def.iniKey, "UseOriginalMainMenu") == 0)
			widget->winEnable(OriginalMainMenuAvailable());

#if defined(ZH_RENDERER_SDL_GPU)
        Bool nativeSupported = FALSE;
        if (nativeRendererOptionAvailable(def, nativeSupported))
            widget->winEnable(nativeSupported); // match/preset locks are applied after this fill
#endif

		if (strcmp(def.iniKey, "RenderScale") == 0)
		{
			GadgetSliderSetStep(widget, RenderScale::Step);
#if !defined(ZH_RENDERER_SDL_GPU)
			widget->winEnable(FALSE);
#endif
		}
		else if (strcmp(def.iniKey, "HudScale") == 0)
			GadgetSliderSetStep(widget, 1); // One stop per 5%, including the step from Auto to 20%.

		if (isModernWaterOption(def))
		{
			// Hidden as well as unfilled, so the quality slider leaves them with their page.
			widget->winHide(!waterSettingsSupported);
			if (strcmp(def.iniKey, "WaterShadingResolution") == 0)
			{
				GameWindow *label = TheWindowManager->winGetWindowFromId(
					NULL, NAMEKEY("OptionsMenu.wnd:LabelWaterShadingResolution"));
				if (label) label->winHide(!waterSettingsSupported);
			}
			if (!waterSettingsSupported) continue;
		}

		if (strcmp(def.iniKey, "WaterStyle") == 0)
		{
			const Bool supported = ModernWater::Supported();
			widget->winHide(!supported);
			GameWindow *label = TheWindowManager->winGetWindowFromId(
				NULL, NAMEKEY("OptionsMenu.wnd:LabelWaterStyle"));
			if (label) label->winHide(!supported);
			if (!supported) continue;
		}
		if (strcmp(def.iniKey, "CloudStyle") == 0)
		{
			// The display is initialized before the shell. Query when the menu
			// opens so a reused layout also reflects the current device.
			const Bool supported = HazardCloud::Supported();
			widget->winHide(!supported);
			GameWindow *label = TheWindowManager->winGetWindowFromId(
				NULL, NAMEKEY("OptionsMenu.wnd:LabelCloudStyle"));
			if (label) label->winHide(!supported);
			if (!supported) continue;
		}

		const Int classicValue = TheGlobalData->m_classicGraphics ? classicGraphicsValue( def ) : -1;
		const Int value = classicValue >= 0 ? classicValue :
			strcmp(def.iniKey, "UseOriginalMainMenu") == 0 && !OriginalMainMenuAvailable() ? 0 :
			clampOptionValue( def, isHDPortraitChoice(def) ? getEarlyHDPortraitsEnabled() : def.get() );

		switch( catalogWidgetKind( def, widget ) )
		{
			case OPTION_BOOL:
				GadgetCheckBoxSetChecked( widget, value != 0 );
				break;

			case OPTION_ENUM:
			{
				GadgetComboBoxReset( widget );
				const Int shownHi = rayTracedShadowsHidden( def ) ? (Int)SHADOW_QUALITY_HIGH : def.hi;
				for( Int entry = 0; entry <= shownHi - def.lo; ++entry )
				{
					AsciiString key;
					key.format( "%s%d", def.labelKey, optionValueForEntry( def, entry ) );
					GadgetComboBoxAddEntry( widget, TheGameText->fetch( key ), entryColor );
				}
				GadgetComboBoxSetSelectedPos( widget, optionEntryForValue( def, min( value, shownHi ) ) );
				break;
			}

			case OPTION_INT:
				GadgetSliderSetPosition( widget, value );
				break;
		}
	}
}

// Called after Options closes, or after the player answers the resolution dialog.
void ShowOptionsRestartNotice()
{
	const auto changes = restartNotice.take();
	if( changes.empty() || TheGameEngine->getQuitting() )
		return;

	UnicodeString list, message;
	for( const char *label : changes )
	{
		if( !list.isEmpty() ) list.concat( u"\n" );
		list.concat( u"\u2022 " );
		list.concat( TheGameText->fetch(label) );
	}
	message.format( TheGameText->fetch( "GUI:OptionsRestartMessage" ), list.str() );
	MessageBoxOk( TheGameText->fetch( "GUI:OptionsRestartTitle" ), message, NULL );
}

//-------------------------------------------------------------------------------------------------
/** The controls -> GlobalData and Options.ini, for every catalog row whose control the player moved.
	*
	* A control shows the value GlobalData held as the menu opened, and that can be something
	* Options.ini does not say: the launcher's -language, a -lighting switch, or ClassicGraphics
	* forcing the light to Classic.  So only a row whose control now says something else is written;
	* every other key stays as the launcher or the last Accept left it on disk. Water controls
	* also replace their legacy saved representation when accepted unchanged.
	* Returns whether the display needs to refresh its graphics settings. */
//-------------------------------------------------------------------------------------------------
static Bool readCatalogWidgets( OptionPreferences &out )
{
	const Bool wasClassic = TheGlobalData->m_classicGraphics;
	const Bool detailLocked = !comboBoxDetail->winGetEnabled();
	const Bool classic = detailLocked ? wasClassic : GadgetCheckBoxIsChecked( classicGraphicsCheckBox() );
	Bool rendererChanged = FALSE;
	const auto saveValue = [&]( const OptionDef &def, Int value )
	{
		// The portrait widget follows the last save. The mounted archive stays
		// unchanged even when the player opens Options again before restarting.
		const Bool portraits = isHDPortraitChoice( def );
		const Int previous = portraits ? getEarlyHDPortraitsEnabled() : def.get();
		restartNotice.record( def, previous, value );
		if( value == previous )
		{
			if( !wasClassic || classicGraphicsValue(def) < 0 || savedModernOptionValue(out, def, wasClassic) == value )
				return;
		}
		if( def.apply == APPLY_RENDERER ) rendererChanged = TRUE;
		if( !portraits ) def.set( value );
		out[ AsciiString( def.iniKey ) ] = formatOptionValue( def, value );
	};

	// Map-aware movement is standard; retire the old selector on the next Accept.
	out.erase( AsciiString( "WaterMovementBehavior" ) );
	for( Int i = 0; i < TheOptionCatalogCount; ++i )
	{
		const OptionDef& def = TheOptionCatalog[ i ];
		// Cloud shadows are read by hand. A missing widget must not give
		// Defaults a second way to change a locked setting.
		if( strcmp(def.iniKey, "UseCloudMap") == 0 ) continue;
		if( detailLocked && graphicsOptionLockedInMatch(def) ) continue;
		// Pin the first accepted choice, including a pending Modern choice.
		// Otherwise selecting High then unchecking can re-enable it on restart.
		const Bool firstChoice = inheritedQualityRow(def) && out.find(def.iniKey) == out.end();
		// Disabled controls show Classic values. Save any edits made before the switch
		// without activating them or replacing an untouched Modern preference.
		if( classic && classicGraphicsValue(def) >= 0 )
		{
			if( optionsControlLocked(findOptionWidget(def)) ) continue;
			const Int pending = pendingModernValues.empty() ? -1 : pendingModernValues[i];
			if( pending >= 0 && (firstChoice || pending != savedModernOptionValue(out, def, wasClassic)) )
				out[ AsciiString(def.iniKey) ] = formatOptionValue(def, pending);
			else if( defaultsPressed && !detailLocked && pending < 0 )
				out[ AsciiString(def.iniKey) ] = formatOptionValue(def, optionDefaultValue(def));
			continue;
		}
		// An unavailable feature retains its saved choice through Accept and Defaults,
		// including custom layouts that omit its widget. Reinstallation restores it.
		if (strcmp(def.iniKey, "UseOriginalMainMenu") == 0 && !OriginalMainMenuAvailable())
			continue;
		GameWindow *widget = findOptionWidget( def );
		if( widget == NULL )
		{
			// no control for Defaults to have moved, and the file is all that remembers the row
			if( defaultsPressed ) saveValue( def, optionDefaultValue( def ) );
			continue;
		}

		// A hidden, unfilled combo must not overwrite the player's opt-in.
		if (strcmp(def.iniKey, "CloudStyle") == 0 && !HazardCloud::Supported())
			continue;
		if (strcmp(def.iniKey, "WaterStyle") == 0 && !ModernWater::Supported())
			continue;
		if (isModernWaterOption(def) && !modernWaterSettingsSupported())
			continue;
#if defined(ZH_RENDERER_SDL_GPU)
        Bool nativeSupported = FALSE;
        if (nativeRendererOptionAvailable(def, nativeSupported) && !nativeSupported)
            continue; // disabled native rows must not overwrite saved preferences
#endif

		Int value;
		switch( catalogWidgetKind( def, widget ) )
		{
			case OPTION_BOOL:
				value = GadgetCheckBoxIsChecked( widget ) ? 1 : 0;
				break;

			case OPTION_ENUM:
			{
				Int selected = -1;
				GadgetComboBoxGetSelectedPos( widget, &selected );
				// -1 is a combo box with nothing picked, which is not a value to write anywhere
				if( selected < 0 )
					continue;
				value = clampOptionValue( def, optionValueForEntry( def, selected ) );
				// a stored Ray Traced shown as High where nothing traces stays the player's choice
				if( rayTracedShadowsHidden( def ) && value == SHADOW_QUALITY_HIGH && def.get() > value )
					continue;
				break;
			}

			default:
				value = clampOptionValue( def, GadgetSliderGetPosition( widget ) );
				break;
		}

#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
        if (strcmp(def.iniKey,"UseHardwareRayTracing")==0 && value &&
            !validateHardwareRayTracingChoice(widget,FALSE)) value=0;
#endif

		// These valid, supported controls may still have legacy keys on disk even when
		// their selected values have not changed.
		saveAcceptedWaterPreference( out, def, value );
		if( firstChoice )
			out[def.iniKey] = formatOptionValue( def, value );
		if( strcmp( def.iniKey, "HeatHaze" ) == 0 && out.erase( AsciiString( "HeatEffects" ) ) )
			out[ AsciiString( def.iniKey ) ] = formatOptionValue( def, value );

		// a layout read as the menus were built shows only once they are built again
		if( def.apply == APPLY_SHELL_REBUILD && value != def.get() )
		{
			// Menu appearance waits for the next main-menu show during a match; rebuilding
			// its HUD or online shell would be unnecessary for a presentation preference.
			const Bool menuOnlyInMatch = strcmp( def.iniKey, "UseOriginalMainMenu" ) == 0
				&& TheGameLogic->isInGame() && !TheGameLogic->isInShellGame();
			if( menuOnlyInMatch )
				TheShell->deferMenuAppearanceRebuild();
			else
				pendingShellRebuild = TRUE;
		}
		saveValue( def, value );
	}

	// Lighting and smoke appear after ClassicGraphics in the catalog. Apply the mode
	// only after all their values have been read, before a possible display reset.
	if( wasClassic != TheGlobalData->m_classicGraphics )
		TheWritableGlobalData->applyGraphicsMode();
	return rendererChanged;
}

static const Color MENU_ENTRY_COLOR = GameMakeColor( 255, 255, 255, 255 );

// Unlike the monitor, the adapter is chosen before the first window is drawn.
// The list shows the next launch's choice. The note always describes this run.
static UnicodeString adapterName( const std::string &name )
{
	std::vector<WideChar> text(name.size() + 1);
	WideCharFromUtf8(name.c_str(), text.data(), text.size());
	return UnicodeString(text.data());
}

static void fillGraphicsAdapterList()
{
	const auto &adapters = GraphicsAdapters::current();
	GameWindow *combo = comboBoxGraphicsAdapter;
	GameWindow *note = TheWindowManager->winGetWindowFromId(NULL, NAMEKEY("OptionsMenu.wnd:GraphicsAdapterNote"));
	if( !combo ) return;
	GadgetComboBoxReset(combo);
	GadgetComboBoxAddEntry(combo, TheGameText->fetch("GUI:GraphicsAdapterAuto"), MENU_ENTRY_COLOR);
	for( const auto &device : adapters.devices )
		GadgetComboBoxAddEntry(combo, adapterName(adapters.label(device)), MENU_ENTRY_COLOR);
	Int selected = adapters.indexOf(pref->getAsciiString("GraphicsAdapter", "").str());
	if( selected < 0 )
	{
		// Keep the preference for a disconnected card until the user picks a replacement.
		selected = GadgetComboBoxAddEntry(combo, TheGameText->fetch("GUI:GraphicsAdapterUnavailable"), MENU_ENTRY_COLOR);
	}
	GadgetComboBoxSetSelectedPos(combo, selected);
	combo->winEnable(!adapters.devices.empty() || selected > 0);
	if( note && !adapters.activeName.empty() )
	{
		UnicodeString text;
		const UnicodeString name = adapterName(adapters.activeLabel());
		text.format(TheGameText->fetch("GUI:GraphicsAdapterNote0"), name.str());
		GadgetStaticTextSetText(note, text);
	}
}

static void saveGraphicsAdapter( OptionPreferences &out )
{
	if( !comboBoxGraphicsAdapter || !comboBoxGraphicsAdapter->winGetEnabled() ) return;
	Int index = -1;
	GadgetComboBoxGetSelectedPos(comboBoxGraphicsAdapter, &index);
	const auto &adapters = GraphicsAdapters::current();
	if( index < 0 || index > (Int)adapters.devices.size() ) return;
	const std::string selected = index == 0 ? "" : adapters.devices[index - 1].id;
	const std::string previous = out.getAsciiString("GraphicsAdapter", "").str();
	if( selected == previous ) return;
	restartNotice.recordAdapter(adapters.preferred, previous, selected);
	if( selected.empty() )
		out.erase(AsciiString("GraphicsAdapter"));
	else
		out["GraphicsAdapter"] = selected.c_str();
}

//-------------------------------------------------------------------------------------------------
/** The monitor picked in the monitor list. */
//-------------------------------------------------------------------------------------------------
static MonitorEntry selectedMonitor( void )
{
	Int index = -1;
	GadgetComboBoxGetSelectedPos( comboBoxMonitor, &index );
	if( index >= 0 && index < menuMonitorCount )
		return menuMonitors[ index ];
	return findMonitor( TheGlobalData->m_monitor.str() );
}

//-------------------------------------------------------------------------------------------------
/** Fill the resolution list with the sizes this monitor offers, and pick the one asked for.  A
	* monitor that does not have it gets its own desktop size instead, which is the one size every
	* monitor is sure to show well. */
//-------------------------------------------------------------------------------------------------
static void fillResolutionList( const MonitorEntry &monitor, Int wantedWidth, Int wantedHeight,
	Bool keepCurrentWindow = FALSE )
{
	const Int desktopWidth = monitor.rect.right - monitor.rect.left;
	const Int desktopHeight = monitor.rect.bottom - monitor.rect.top;

	menuModeCount = listDisplayModes( monitor.device, menuModes, MAX_DISPLAY_MODE_ENTRIES );
	GadgetComboBoxReset( comboBoxResolution );

	Int wanted = -1;
	Int desktop = 0;
	for( Int index = 0; index < menuModeCount; ++index )
	{
		const DisplayModeEntry &mode = menuModes[ index ];
		UnicodeString text;
		text.format( u"%d x %d", mode.width, mode.height );
		GadgetComboBoxAddEntry( comboBoxResolution, text, MENU_ENTRY_COLOR );

		if( mode.width == wantedWidth && mode.height == wantedHeight )
			wanted = index;
		if( mode.width == desktopWidth && mode.height == desktopHeight )
			desktop = index;
	}
	// A manually resized window need not match a monitor mode. Keep that
	// size for the HUD preview and for Accept when only the UI is changed.
	if( wanted < 0 && keepCurrentWindow && wantedWidth > 0 && wantedHeight > 0 )
	{
		wanted = menuModeCount++;
		menuModes[wanted] = { wantedWidth, wantedHeight };
		UnicodeString text;
		text.format( u"%d x %d", wantedWidth, wantedHeight );
		GadgetComboBoxAddEntry( comboBoxResolution, text, MENU_ENTRY_COLOR );
	}
	GadgetComboBoxSetSelectedPos( comboBoxResolution, wanted >= 0 ? wanted : desktop );
}

//-------------------------------------------------------------------------------------------------
/** Every monitor on the desktop, by its number and the name it gives itself, with the one the game
	* is on picked. */
//-------------------------------------------------------------------------------------------------
static void fillMonitorList( void )
{
	const MonitorEntry current = findMonitor( TheGlobalData->m_monitor.str() );

	menuMonitorCount = listMonitors( menuMonitors, MAX_MONITOR_ENTRIES );
	GadgetComboBoxReset( comboBoxMonitor );

	Int selected = 0;
	for( Int index = 0; index < menuMonitorCount; ++index )
	{
		const MonitorEntry &monitor = menuMonitors[ index ];
		UnicodeString text;
		if( monitor.name[ 0 ] )
			text.format( u"%d: %hs", monitor.number, monitor.name );
		else
			text.format( u"%d", monitor.number );
		GadgetComboBoxAddEntry( comboBoxMonitor, text, MENU_ENTRY_COLOR );

		if( ::strcasecmp( monitor.device, current.device ) == 0 )
			selected = index;
	}
	GadgetComboBoxSetSelectedPos( comboBoxMonitor, selected );
}

//-------------------------------------------------------------------------------------------------
/** Borderless fullscreen takes the desktop's resolution and nothing else, so while it is the
	* selected mode the resolution list has no say and says so by going grey.  Fullscreen and
	* windowed both hand it back.  Read off the control rather than off GlobalData, so it follows the
	* dropdown while the screen is open instead of waiting for Accept. */
//-------------------------------------------------------------------------------------------------
static Int selectedWindowMode( void )
{
	const OptionDef *mode = findOptionDef( "WindowMode" );
	GameWindow *modeWidget = mode ? findOptionWidget( *mode ) : NULL;

	Int selected = -1;
	if( modeWidget )
		GadgetComboBoxGetSelectedPos( modeWidget, &selected );

	return ( selected >= 0 && mode ) ? mode->lo + selected : TheGlobalData->m_windowMode;
}

static void updateResolutionEnabled( void )
{
	if( comboBoxResolution )
		comboBoxResolution->winEnable( selectedWindowMode() != WINDOW_MODE_BORDERLESS );
}

// Use the pending monitor and resolution for both scale previews.
static void pendingDisplaySize( Int &width, Int &height )
{
	width = TheDisplay->getWidth();
	height = TheDisplay->getHeight();
	if( !comboBoxResolution || !comboBoxMonitor ) return;
	if( selectedWindowMode() == WINDOW_MODE_BORDERLESS )
	{
		const MonitorEntry monitor = selectedMonitor();
		width = monitor.rect.right - monitor.rect.left;
		height = monitor.rect.bottom - monitor.rect.top;
	}
	else
	{
		Int index = -1;
		GadgetComboBoxGetSelectedPos( comboBoxResolution, &index );
		if( index >= 0 && index < menuModeCount )
		{
			width = menuModes[index].width;
			height = menuModes[index].height;
		}
	}
}

// Preview the pending settings without reallocating render targets during a drag.
static void updateRenderScaleNote( void )
{
	GameWindow *note = TheWindowManager->winGetWindowFromId( NULL, NAMEKEY("OptionsMenu.wnd:RenderScaleNote") );
	GameWindow *slider = findOptionWidget( *findOptionDef("RenderScale") );
	if( !note || !slider || !comboBoxResolution || !comboBoxMonitor ) return;
	Int width, height;
	pendingDisplaySize( width, height );
	const Int percent = GadgetSliderGetPosition(slider);
	UnicodeString text;
	text.format( TheGameText->fetch("GUI:RenderScaleNote0"),
		(Int)RenderScale::Dimension(width, percent), (Int)RenderScale::Dimension(height, percent) );
	GadgetStaticTextSetText( note, text );
}

static void updateHudScaleLabel( void )
{
	GameWindow *label = TheWindowManager->winGetWindowFromId( NULL, NAMEKEY("OptionsMenu.wnd:LabelHudScale") );
	GameWindow *slider = findOptionWidget( *findOptionDef("HudScale") );
	if( !label || !slider ) return;
	const Int position = GadgetSliderGetPosition( slider );
	UnicodeString text = TheGameText->fetch( "GUI:HudScale" );
	if( hudScalePercent( position ) > 100 )
	{
		Int width, height;
		pendingDisplaySize( width, height );
		Int placement = TheGlobalData->m_hudPlacement, hudWidth = TheGlobalData->m_hudWidth;
		if( GameWindow *control = findOptionWidget( *findOptionDef("HudPlacement") ) )
			GadgetComboBoxGetSelectedPos( control, &placement );
		if( GameWindow *control = findOptionWidget( *findOptionDef("HudWidth") ) )
			GadgetComboBoxGetSelectedPos( control, &hudWidth );
		const ClassicHudLayout hud = ClassicHudLayoutForSettings( width, height, placement, hudWidth, position );
		if( hud.fittedPercent < hudScalePercent( position ) )
			text.format( TheGameText->fetch( "GUI:HudScaleFitted" ), hud.fittedPercent );
	}
	GadgetStaticTextSetText( label, text );
}

//-------------------------------------------------------------------------------------------------
/** The line under the resolution list: "the monitor supports this mode" when the picked size is one
	* of the modes Windows lists for the picked monitor, nothing when it is not.  Asked of the monitor
	* again rather than of the list, so the line stays honest whatever the list comes to hold. */
//-------------------------------------------------------------------------------------------------
static void updateResolutionNote( void )
{
	GameWindow *note = TheWindowManager->winGetWindowFromId( NULL, NAMEKEY( "OptionsMenu.wnd:ResolutionNote" ) );
	if( note == NULL || comboBoxResolution == NULL )
		return;

	Int index = -1;
	GadgetComboBoxGetSelectedPos( comboBoxResolution, &index );
	Bool supported = FALSE;
	if( index >= 0 && index < menuModeCount )
	{
		DisplayModeEntry modes[ MAX_DISPLAY_MODE_ENTRIES ];
		const Int count = listDisplayModes( selectedMonitor().device, modes, MAX_DISPLAY_MODE_ENTRIES );
		for( Int i = 0; i < count && !supported; ++i )
			supported = ( modes[ i ].width == menuModes[ index ].width && modes[ i ].height == menuModes[ index ].height );
	}
	GadgetStaticTextSetText( note, supported ? TheGameText->fetch( "GUI:ResolutionNote0" ) : UnicodeString::TheEmptyString );
}

//-------------------------------------------------------------------------------------------------
/** Music, effects and voice: from their sliders into GlobalData, the audio manager and out. */
//-------------------------------------------------------------------------------------------------
static void saveVolumeOptions( OptionPreferences &out )
{
	Int val;

	//-------------------------------------------------------------------------------------------------
	// slider music volume
	val = GadgetSliderGetPosition(sliderMusicVolume);
	if(val != -1)
	{
	  TheWritableGlobalData->m_musicVolumeFactor = val;
    AsciiString prefString;
    prefString.format("%d", val);
    out["MusicVolume"] = prefString;
    TheAudio->setVolume(val / 100.0f, (AudioAffect) (AudioAffect_Music | AudioAffect_SystemSetting));
	}

	//-------------------------------------------------------------------------------------------------
	// slider SFX volume
	val = GadgetSliderGetPosition(sliderSFXVolume);
	if(val != -1)
	{
		//Both 2D and 3D sound effects are sharing the same slider. However, there is a
		//relative slider that gets applied to one of these values to lower that sound volume.
		Real sound2DVolume = val / 100.0f;
		Real sound3DVolume = val / 100.0f;
		Real relative2DVolume = TheAudio->getAudioSettings()->m_relative2DVolume;
		relative2DVolume = MIN( 1.0f, MAX( -1.0, relative2DVolume ) );
		if( relative2DVolume < 0.0f )
		{
			//Lower the 2D volume
			sound2DVolume *= 1.0f + relative2DVolume;
		}
		else
		{
			//Lower the 3D volume
			sound3DVolume *= 1.0f - relative2DVolume;
		}

		//Apply the sound volumes in the audio system now.
    TheAudio->setVolume( sound2DVolume, (AudioAffect) (AudioAffect_Sound | AudioAffect_SystemSetting) );
		TheAudio->setVolume( sound3DVolume, (AudioAffect) (AudioAffect_Sound3D | AudioAffect_SystemSetting) );

		//Save the settings in the options.ini.
    TheWritableGlobalData->m_SFXVolumeFactor = val;
    AsciiString prefString;
    prefString.format("%d", REAL_TO_INT( sound2DVolume * 100.0f ) );
    out["SFXVolume"] = prefString;
    prefString.format("%d", REAL_TO_INT( sound3DVolume * 100.0f ) );
		out["SFX3DVolume"] = prefString;
	}

	//-------------------------------------------------------------------------------------------------
	// slider Voice volume
	val = GadgetSliderGetPosition(sliderVoiceVolume);
	if(val != -1)
	{
    TheWritableGlobalData->m_voiceVolumeFactor = val;
    AsciiString prefString;
    prefString.format("%d", val);
    out["VoiceVolume"] = prefString;
    TheAudio->setVolume(val / 100.0f, (AudioAffect) (AudioAffect_Speech | AudioAffect_SystemSetting));
	}
}

//-------------------------------------------------------------------------------------------------
/** The audio output: the endpoint and the speaker setup.  Neither is a catalog row.  The speaker
	* setup is EA's SpeakerType string, which MilesAudioManager reads out of Options.ini itself and
	* hands the backend; the menu offers four of EA's six (GameAudio.cpp's TheSpeakerTypes, numbered as
	* MSS.h's AIL_3D_*), and a file holding Surround Sound or 4 Speaker shows the stereo entry until the
	* player picks one.  The endpoint is the backend's own id, "" for the default, and one that has gone
	* shows Default while the saved id stays for when it comes back. */
//-------------------------------------------------------------------------------------------------
static const UnsignedInt TheMenuSpeakerTypes[] = { 0 /* 2 Speakers */, 1 /* Headphones */, 4 /* 5.1 Surround */, 5 /* 7.1 Surround */ };
enum { MENU_SPEAKER_TYPE_COUNT = sizeof( TheMenuSpeakerTypes ) / sizeof( TheMenuSpeakerTypes[ 0 ] ) };
enum { MAX_AUDIO_DEVICE_ENTRIES = 32 };
static AsciiString menuAudioDevices[ MAX_AUDIO_DEVICE_ENTRIES ];	///< entry 0 is "", the default
static Int menuAudioDeviceCount = 0;
static Int speakerTypeShown = 0;	///< the entries the menu opened on, so Accept writes only a change
static Int audioDeviceShown = 0;

static GameWindow *audioOutputWidget( const char *name )
{
	return TheWindowManager->winGetWindowFromId( NULL, NAMEKEY( name ) );
}

static void fillAudioOutputLists( void )
{
	GameWindow *speakers = audioOutputWidget( "OptionsMenu.wnd:ComboBoxSpeakerType" );
	const UnsignedInt speakerType = TheAudio->translateSpeakerTypeToUnsignedInt( pref->getSpeakerType() );
	GadgetComboBoxReset( speakers );
	speakerTypeShown = 0;
	for( Int entry = 0; entry < MENU_SPEAKER_TYPE_COUNT; ++entry )
	{
		AsciiString label;
		label.format( "GUI:SpeakerType%d", entry );
		GadgetComboBoxAddEntry( speakers, TheGameText->fetch( label ), MENU_ENTRY_COLOR );
		if( TheMenuSpeakerTypes[ entry ] == speakerType )
			speakerTypeShown = entry;
	}
	GadgetComboBoxSetSelectedPos( speakers, speakerTypeShown );

	GameWindow *devices = audioOutputWidget( "OptionsMenu.wnd:ComboBoxAudioDevice" );
	OptionPreferences::const_iterator saved = pref->find( "AudioDevice" );
	const AsciiString savedDevice = saved != pref->end() ? saved->second : AsciiString();
	GadgetComboBoxReset( devices );
	GadgetComboBoxAddEntry( devices, TheGameText->fetch( "GUI:AudioDeviceDefault" ), MENU_ENTRY_COLOR );
	menuAudioDevices[ 0 ].clear();
	menuAudioDeviceCount = 1;
	audioDeviceShown = 0;
	UnicodeString name;
	while( menuAudioDeviceCount < MAX_AUDIO_DEVICE_ENTRIES
		&& TheGameEngine->getAudioOutputDevice( menuAudioDeviceCount - 1, menuAudioDevices[ menuAudioDeviceCount ], name ) )
	{
		GadgetComboBoxAddEntry( devices, name, MENU_ENTRY_COLOR );
		if( menuAudioDevices[ menuAudioDeviceCount ] == savedDevice )
			audioDeviceShown = menuAudioDeviceCount;
		++menuAudioDeviceCount;
	}
	GadgetComboBoxSetSelectedPos( devices, audioDeviceShown );
}

static void saveAudioOutputOptions( OptionPreferences &out )
{
	Int index = -1;
	GadgetComboBoxGetSelectedPos( audioOutputWidget( "OptionsMenu.wnd:ComboBoxSpeakerType" ), &index );
	if( index >= 0 && index < MENU_SPEAKER_TYPE_COUNT && index != speakerTypeShown )
	{
		const AsciiString speakerType = TheAudio->translateUnsignedIntToSpeakerType( TheMenuSpeakerTypes[ index ] );
		out[ "SpeakerType" ] = speakerType;
		TheAudio->setPreferredSpeaker( speakerType );
		TheAudio->setSpeakerType( TheMenuSpeakerTypes[ index ] );
		speakerTypeShown = index;
	}

	index = -1;
	GadgetComboBoxGetSelectedPos( audioOutputWidget( "OptionsMenu.wnd:ComboBoxAudioDevice" ), &index );
	if( index >= 0 && index < menuAudioDeviceCount && index != audioDeviceShown )
	{
		out[ "AudioDevice" ] = menuAudioDevices[ index ];
		TheGameEngine->setAudioOutputDevice( menuAudioDevices[ index ] );
		audioDeviceShown = index;
	}
}

// The confirmation dialog outlives the menu widgets. Keep only the values the
// accepted preset would have applied at the old size, skipping locked controls.
static GraphicsPresetSampling oldResolutionSampling = { -1, -1 };

Bool RestoreResolutionSampling( UserPreferences &out )
{
	Bool rendererChanged = FALSE;
	const auto restore = [&]( const char *key, Int value )
	{
		if( value < 0 ) return;
		const OptionDef &def = *findOptionDef(key);
		if( def.get() == value ) return;
		def.set(value);
		out[def.iniKey] = formatOptionValue(def, value);
		if( def.apply == APPLY_RENDERER ) rendererChanged = TRUE;
	};
	restore("WaterShadingResolution", oldResolutionSampling.waterShading);
	restore("MSAA", oldResolutionSampling.msaaLevel);
	return rendererChanged;
}

static void saveOptions( void )
{
	Int index;
	Int val;

	// which of the three the window is wearing right now, before the controls overwrite it
	const Int oldWindowMode = TheGlobalData->m_windowMode;
	const Bool oldVSync = TheGlobalData->m_vsync;
	const Int oldScaling = TheGlobalData->m_fullscreenScaling;
	const MonitorEntry oldMonitor = findMonitor( TheGlobalData->m_monitor.str() );

	//-------------------------------------------------------------------------------------------------
	// The catalog's controls, read back into GlobalData and onto Options.ini where the player changed
	// them.  The monitor goes in with them, because a borderless window takes its size from it.
	Bool rendererChanged = readCatalogWidgets( *pref );
	saveGraphicsAdapter( *pref );
	const MonitorEntry monitor = selectedMonitor();
	TheWritableGlobalData->m_monitor = monitor.device;

	//
	// A catalog row writes its own GlobalData field and nothing else, so the window mode is a raw
	// number until this runs: applyWindowMode is what turns it into the windowed flag the device
	// layer reads, and into the desktop resolution and edge scrolling that borderless means.  The
	// resolution block further down then hands all of it to the display in one change.
	//
	applyWindowMode();

	//-------------------------------------------------------------------------------------------------
//	// provider type
//	Bool isChecked = GadgetCheckBoxIsChecked(checkAudioHardware);
//	TheAudio->setHardwareAccelerated(isChecked);
//	(*pref)["3DAudioProvider"] = TheAudio->getProviderName(TheAudio->getSelectedProvider());
//
	//-------------------------------------------------------------------------------------------------
	// speaker setup and endpoint, in place of EA's surround check box
	saveAudioOutputOptions( *pref );

	//-------------------------------------------------------------------------------------------------
	// The native layout does not expose the legacy language-filter selector. Preserve its
	// running and saved value when no widget exists (archive/mod layouts may still provide it).
	if( checkLanguageFilter )
	{
		TheWritableGlobalData->m_languageFilterPref = GadgetCheckBoxIsChecked(checkLanguageFilter);
		(*pref)["LanguageFilter"] = TheGlobalData->m_languageFilterPref ? AsciiString("true") : AsciiString("false");
	}

	//-------------------------------------------------------------------------------------------------
	// send Delay
	if( checkSendDelay->winGetEnabled() )
	{
		TheWritableGlobalData->m_firewallSendDelay = GadgetCheckBoxIsChecked(checkSendDelay);
		(*pref)["SendDelay"] = TheGlobalData->m_firewallSendDelay ? AsciiString("yes") : AsciiString("no");
	}
	if( pendingFirewallRefresh )
	{
		TheWritableGlobalData->m_firewallBehavior = FirewallHelperClass::FIREWALL_TYPE_UNKNOWN;
		AsciiString behavior;
		behavior.format("%d", (Int)TheGlobalData->m_firewallBehavior);
		(*pref)["FirewallBehavior"] = behavior;
		firewallTested = TRUE;
		pendingFirewallRefresh = FALSE;
	}

	//-------------------------------------------------------------------------------------------------
	// GameLOD leaves cloud shadows to this checkbox at every detail level.
	if( checkCloudShadows->winGetEnabled() )
	{
		TheWritableGlobalData->m_useCloudMap = GadgetCheckBoxIsChecked( checkCloudShadows );
		(*pref)["UseCloudMap"] = TheGlobalData->m_useCloudMap ? AsciiString("yes") : AsciiString("no");
	}

	// no preset has an opinion on the behind-buildings marker, so neither does the detail box
	TheWritableGlobalData->m_enableBehindBuildingMarkers = GadgetCheckBoxIsChecked( checkBuildingOcclusion );
	(*pref)["BuildingOcclusion"] = TheWritableGlobalData->m_enableBehindBuildingMarkers ? AsciiString("yes") : AsciiString("no");

	//-------------------------------------------------------------------------------------------------
	// The match locks the detail controls and the active LOD, but an edit to
	// a live graphics option still changes the player's saved selection.
	GadgetComboBoxGetSelectedPos( comboBoxDetail, &index );
	const Bool detailLocked = !comboBoxDetail->winGetEnabled();
	if( index == CUSTOMDETAIL )
	{
		if( !detailLocked )
		{
			const Int reduction = 2 - GadgetSliderGetPosition( sliderTextureResolution );
			if( TheGlobalData->m_textureReductionFactor != reduction )
				TheGameClient->adjustLOD( reduction - TheGlobalData->m_textureReductionFactor );

			TheWritableGlobalData->m_useShadowVolumes = GadgetCheckBoxIsChecked( check3DShadows );
			TheWritableGlobalData->m_useShadowDecals = GadgetCheckBoxIsChecked( check2DShadows );
			TheWritableGlobalData->m_useLightMap = GadgetCheckBoxIsChecked( checkGroundLighting );
			TheWritableGlobalData->m_showSoftWaterEdge = GadgetCheckBoxIsChecked( checkSmoothWater );
			TheWritableGlobalData->m_useDrawModuleLOD = !GadgetCheckBoxIsChecked( checkExtraAnimations );
			TheWritableGlobalData->m_useTreeSway = checkTreeSway ? GadgetCheckBoxIsChecked( checkTreeSway ) : !TheGlobalData->m_useDrawModuleLOD;
			TheWritableGlobalData->m_enableDynamicLOD = !GadgetCheckBoxIsChecked( checkNoDynamicLod );
			TheWritableGlobalData->m_useTrees = GadgetCheckBoxIsChecked( checkProps );
			TheWritableGlobalData->m_maxParticleCount = GadgetSliderGetPosition( sliderParticleCap );
		}

		// Copy the preset's locked values on the first edit. A later in-match
		// Accept must leave an existing Custom profile's locked choices intact.
		if( !detailLocked || pref->getStaticGameDetail() != STATIC_GAME_LOD_CUSTOM )
			saveCustomDetailPreferences( *pref );
		if( !detailLocked )
			TheGameLODManager->setStaticLODLevel( STATIC_GAME_LOD_CUSTOM );
	}
	else if( index >= ULTRADETAIL && index < CUSTOMDETAIL )
	{
		if( !detailLocked )
		{
			// Reselecting the original preset after an in-match edit can leave
			// the active LOD unchanged while replacing a saved Custom profile.
			const Bool changed = TheGameLODManager->setStaticLODLevel( detailLevel(index) );
			const StaticGameLODLevel active = TheGameLODManager->getStaticLODLevel();
			if( changed || pref->getStaticGameDetail() != active )
				(*pref)["StaticGameLOD"] = TheGameLODManager->getStaticGameLODLevelName(active);
		}
		if( !TheGlobalData->m_classicGraphics && (index == HIGHDETAIL || index == ULTRADETAIL) )
			markGraphicsPresetCurrent(*pref);
	}
	else
	{
		DEBUG_ASSERTCRASH(FALSE,("LOD passed in was %d, %d is not a supported LOD",index,index));
	}

	//-------------------------------------------------------------------------------------------------
	// Resolution and window mode.
	//
	// One device change rather than two: the mode decides whether the device is windowed, and
	// borderless decides the resolution as well - applyWindowMode above has already put the desktop
	// size in GlobalData, and the dropdown has no say over a window that covers the display.
	//
	GadgetComboBoxGetSelectedPos( comboBoxResolution, &index );
	Int xres, yres, bitDepth;

	oldDispSettings.xRes = TheDisplay->getWidth();
	oldDispSettings.yRes = TheDisplay->getHeight();
	oldDispSettings.bitDepth = TheDisplay->getBitDepth();
	oldDispSettings.windowed = TheDisplay->getWindowed();

	xres = TheGlobalData->m_xResolution;
	yres = TheGlobalData->m_yResolution;
	bitDepth = TheDisplay->getBitDepth();
	if( TheGlobalData->m_windowMode != WINDOW_MODE_BORDERLESS && index >= 0 && index < menuModeCount )
	{
		xres = menuModes[ index ].width;
		yres = menuModes[ index ].height;
	}

	//
	// Not the windowed flag: borderless and windowed are both windowed devices, and a switch between
	// those two is a change of frame with the same flag on both sides of it.
	//
	const Bool sizeChanged = ( oldDispSettings.xRes != xres || oldDispSettings.yRes != yres );
	const Bool modeChanged = ( oldWindowMode != TheGlobalData->m_windowMode );
	const Bool vsyncChanged = ( oldVSync != TheGlobalData->m_vsync );
	const Bool monitorChanged = ( ::strcasecmp( oldMonitor.device, monitor.device ) != 0 );
	const Bool scalingChanged = ( oldScaling != TheGlobalData->m_fullscreenScaling );

	oldResolutionSampling = { -1, -1 };
	if( sizeChanged && resolutionPresetStep >= 0 )
	{
		oldResolutionSampling = graphicsPresetSampling( resolutionPresetStep, oldDispSettings.xRes, oldDispSettings.yRes, FALSE );
		if( optionsControlLocked(findOptionWidget(*findOptionDef("MSAA"))) )
			oldResolutionSampling.msaaLevel = -1;
		if( optionsControlLocked(findOptionWidget(*findOptionDef("WaterShadingResolution"))) )
			oldResolutionSampling.waterShading = -1;
	}

	if( sizeChanged || modeChanged || vsyncChanged || monitorChanged || scalingChanged )
	{
		if( !TheDisplay->setDisplayMode( xres, yres, bitDepth, TheGlobalData->m_windowed ) )
		{
			// the game is still where it was, so the window's next move must not go anywhere else
			TheWritableGlobalData->m_monitor = oldMonitor.device;
			applyWindowMode();
			if( RestoreResolutionSampling(*pref) ) rendererChanged = TRUE;
		}
		else
		{
			TheWritableGlobalData->m_xResolution = xres;
			TheWritableGlobalData->m_yResolution = yres;
			(*pref)["Monitor"] = monitor.device;

			TheHeaderTemplateManager->headerNotifyResolutionChange();
			TheMouse->mouseNotifyResolutionChange();

			AsciiString prefString;
			prefString.format("%d %d", xres, yres );
			(*pref)["Resolution"] = prefString;

			//
			// Every window on screen was laid out against the old size, so the shell is rebuilt from
			// the layouts.  A mode change that keeps the resolution - fullscreen to borderless on a
			// screen the game was already filling - changes no rectangle, so it does not pay for a
			// trip back to the main menu.
			//
			if( sizeChanged )
			{
				// only a resolution change gets the "keep these settings?" dialog; the frame round a
				// window is not something a player needs talking out of
				dispChanged = TRUE;

				//Save new settings for a dialog box confirmation after options are accepted
				newDispSettings.xRes = xres;
				newDispSettings.yRes = yres;
				newDispSettings.bitDepth = bitDepth;
				newDispSettings.windowed = TheDisplay->getWindowed();

				//
				// The shell and the command bar are rebuilt after this function returns, not here.
				// Every static GameWindow * in this file points into the options layout, the options
				// layout belongs to the shell, and the rest of saveOptions goes on reading those
				// pointers - the volume sliders and the gamma slider are all below this block.
				// Deleting the shell in the middle of it read four windows back out of freed pool
				// blocks.
				//
				pendingShellRebuild = TRUE;
			}
		}
	}

	// Update the final device once, even if the player kept the current resolution.
	if( rendererChanged )
		TheDisplay->applyGraphicsOptions();

	//-------------------------------------------------------------------------------------------------
	// IP address
	UnsignedInt ip;
	GadgetComboBoxGetSelectedPos(comboBoxLANIP, &index);
	if (index>=0 && TheGlobalData)
	{
		ip = (UnsignedInt)(uintptr_t)GadgetComboBoxGetItemData(comboBoxLANIP, index);
		TheWritableGlobalData->m_defaultIP = ip;
		pref->setLANIPAddress(ip);
	}
	GadgetComboBoxGetSelectedPos(comboBoxOnlineIP, &index);
	if (index>=0)
	{
		ip = (UnsignedInt)(uintptr_t)GadgetComboBoxGetItemData(comboBoxOnlineIP, index);
		pref->setOnlineIPAddress(ip);
	}

	//-------------------------------------------------------------------------------------------------
	// HTTP Proxy
	GameWindow *textEntryHTTPProxy = TheWindowManager->winGetWindowFromId(NULL, NAMEKEY("OptionsMenu.wnd:TextEntryHTTPProxy"));
	if (textEntryHTTPProxy)
	{
		UnicodeString uStr = GadgetTextEntryGetText(textEntryHTTPProxy);
		AsciiString aStr;
		aStr.translate(uStr);
		SetStringInRegistry("", "Proxy", aStr.str());
		ghttpSetProxy(aStr.str());
	}

	//-------------------------------------------------------------------------------------------------
	// Firewall Port Override
	GameWindow *textEntryFirewallPortOverride = TheWindowManager->winGetWindowFromId(NULL, NAMEKEY("OptionsMenu.wnd:TextEntryFirewallPortOverride"));
	if (textEntryFirewallPortOverride)
	{
		UnicodeString uStr = GadgetTextEntryGetText(textEntryFirewallPortOverride);
		AsciiString aStr;
		aStr.translate(uStr);
		Int override = atoi(aStr.str());
		if (override < 0 || override > 65535)
			override = 0;
		if (TheGlobalData->m_firewallPortOverride != override)
		{	TheWritableGlobalData->m_firewallPortOverride = override;
		    aStr.format("%d", override);
			(*pref)["FirewallPortOverride"] = aStr;
		}
	}

	//-------------------------------------------------------------------------------------------------
	// antialiasing
  GadgetComboBoxGetSelectedPos(comboBoxAntiAliasing, &index);
  if( index >= 0 && TheGlobalData->m_antiAliasBoxValue != index )
  {
    TheWritableGlobalData->m_antiAliasBoxValue = index;
    AsciiString prefString;
		prefString.format("%d", index);
		(*pref)["AntiAliasing"] = prefString;
  }


	//-------------------------------------------------------------------------------------------------
	// mouse mode
	// the box is the running mouse's, and only that mouse's line is written
	{
		const Bool reforged = !TheGlobalData->isClassicMouse();
		const Bool alternate = GadgetCheckBoxIsChecked(checkAlternateMouse);
		if( reforged )
			TheWritableGlobalData->m_useAlternateMouseReforged = alternate;
		else
			TheWritableGlobalData->m_useAlternateMouse = alternate;
		(*pref)[ alternateMouseKey( reforged ) ] = alternate ? AsciiString("yes") : AsciiString("no");
	}

	TheWritableGlobalData->m_clientRetaliationModeEnabled = GadgetCheckBoxIsChecked(checkRetaliation);
	(*pref)["Retaliation"] = TheWritableGlobalData->m_clientRetaliationModeEnabled? AsciiString("yes") : AsciiString("no");

	TheWritableGlobalData->m_doubleClickAttackMove = GadgetCheckBoxIsChecked( checkDoubleClickAttackMove );
	(*pref)["UseDoubleClickAttackMove"] = TheWritableGlobalData->m_doubleClickAttackMove ? AsciiString("yes") : AsciiString("no");

	// Scroll anchors and replay camera choices commit with the rest of the menu. Cancel
	// discards their pending checkbox states just like catalog settings and hotkeys.
	const Bool drawAnchor = GadgetCheckBoxIsChecked(checkDrawAnchor);
	const Bool moveAnchor = GadgetCheckBoxIsChecked(checkMoveAnchor);
	TheInGameUI->setDrawRMBScrollAnchor(drawAnchor);
	TheInGameUI->setMoveRMBScrollAnchor(moveAnchor);
	(*pref)["DrawScrollAnchor"] = drawAnchor ? AsciiString("Yes") : AsciiString("No");
	(*pref)["MoveScrollAnchor"] = moveAnchor ? AsciiString("Yes") : AsciiString("No");
	TheWritableGlobalData->m_saveCameraInReplay = GadgetCheckBoxIsChecked(checkSaveCamera);
	TheWritableGlobalData->m_useCameraInReplay = GadgetCheckBoxIsChecked(checkUseCamera);
	(*pref)["SaveCameraInReplays"] = TheGlobalData->m_saveCameraInReplay ? AsciiString("yes") : AsciiString("no");
	(*pref)["UseCameraInReplays"] = TheGlobalData->m_useCameraInReplay ? AsciiString("yes") : AsciiString("no");

	//-------------------------------------------------------------------------------------------------
	// scroll speed val
	val = GadgetSliderGetPosition(sliderScrollSpeed);
	if(val != -1)
	{
		TheWritableGlobalData->m_keyboardScrollFactor = val/100.0f;
		DEBUG_LOG(("Scroll Spped val %d, keyboard scroll factor %f\n", val, TheGlobalData->m_keyboardScrollFactor));
		AsciiString prefString;
		prefString.format("%d", val);
		(*pref)["ScrollFactor"] = prefString;
	}
	
	saveVolumeOptions( *pref );

 	//-------------------------------------------------------------------------------------------------
 	// slider Gamma
 	val = GadgetSliderGetPosition(sliderGamma);
 	if(val != -1)
 	{
		Real gammaval=1.0f;
		//generate a value between 0.6 and 2.0.
		if (val < 50)
		{	//darker gamma
			if (val <= 0)
				gammaval = 0.6f;
			else
				gammaval=1.0f-(0.4f) * (Real)(50-val)/50.0f;
		}
		else
		if (val > 50)
			gammaval=1.0f+(1.0f) * (Real)(val-50)/50.0f;

 		AsciiString prefString;
 		prefString.format("%d", val);
 		(*pref)["Gamma"] = prefString;

		if (TheGlobalData->m_displayGamma != gammaval)
		{	TheWritableGlobalData->m_displayGamma = gammaval;
			TheDisplay->setGamma(TheGlobalData->m_displayGamma,0.0f, 1.0f, FALSE);
		}
 	}

}

static void releaseOptionsInput( void )
{
    const Bool ownedModal = optionsModalRoot && TheWindowManager->winGetModalWindow() == optionsModalRoot;
    if (ownedModal) TheWindowManager->winUnsetModal(optionsModalRoot);
    optionsModalRoot = NULL;
    GameWindow *restore = optionsReturnFocusID != NAMEKEY_INVALID ?
        TheWindowManager->winGetWindowFromId(NULL, optionsReturnFocusID) : NULL;
    optionsReturnFocusID = NAMEKEY_INVALID;
    if (ownedModal)
        TheWindowManager->winSetFocus(restore && !restore->winIsHidden() ? restore : TheWindowManager->winGetModalWindow());
}

static void DestroyOptionsLayout() {

	SignalUIInteraction(SHELL_SCRIPT_HOOK_OPTIONS_CLOSED);

	showMainMenuColumns();
    releaseOptionsInput();
	forgetOptionsControls();
	TheShell->destroyOptionsLayout();
	OptionsLayout = NULL;
}

// Shared by Accept and the resolution dialog's rollback.
void RebuildOptionsLayouts( Bool resolutionChanged )
{
	if( TheGameLogic->isInGame() && !TheGameLogic->isInShellGame() )
	{
		// The hidden stack is where Exit on the score screen returns. A HUD
		// change only affects the match, so leave those menus as they are.
		if( resolutionChanged )
			TheShell->notifyResolutionChange();
		TheInGameUI->notifyResolutionChange();
		ShowControlBar( TRUE );
		return;
	}

	delete TheShell;
	TheShell = NULL;
	TheShell = MSGNEW("GameClientSubsystem") Shell;
	TheShell->init();
	TheInGameUI->notifyResolutionChange();
	TheShell->push( AsciiString("Menus/MainMenu.wnd") );
}

static void applyPendingShellRebuild( void )
{
	if( !pendingShellRebuild )
		return;
	pendingShellRebuild = FALSE;
	RebuildOptionsLayouts( dispChanged );
}

//
// What the money box on the command bar actually says.  The bar is thrown away and built again by
// every one of these mode changes, and the new gadget carries the "GUI:$$$" its .wnd ships with
// until something writes a number over it - so this line reading dollar signs a full second after a
// rebuild is the readout that never got written.
//
static void resDrillLogMoney( const char *tag )
{
	GameWindow *moneyWindow = TheWindowManager->winGetWindowFromId(
		NULL, TheNameKeyGenerator->nameToKey( AsciiString( "ControlBar.wnd:MoneyDisplay" ) ) );

	if( moneyWindow == NULL )
	{
		DEBUG_LOG(("RESDRILL: %s, no money readout on the bar\n", tag));
		return;
	}

	AsciiString text;
	text.translate( GadgetStaticTextGetText( moneyWindow ) );
	DEBUG_LOG(("RESDRILL: %s, money readout reads \"%s\"\n", tag, text.str()));
}

//
// Every top-level window the manager is holding.  A rebuild that leaves the old copy on the list
// shows up here as the same name twice, which on screen is one panel painted over another.
//
static void resDrillLogWindowRoots( const char *tag )
{
	Int count = 0;

	for( GameWindow *window = TheWindowManager->winGetWindowList(); window;
			 window = window->winGetNext() )
	{
		ICoord2D position, size;
		window->winGetScreenPosition( &position.x, &position.y );
		window->winGetSize( &size.x, &size.y );

		DEBUG_LOG(("RESDRILL: %s, root \"%s\" (%d,%d %dx%d)%s\n",
			tag, window->winGetInstanceData()->m_decoratedNameString.str(),
			position.x, position.y, size.x, size.y,
			window->winIsHidden() ? " hidden" : ""));
		count++;
	}

	DEBUG_LOG(("RESDRILL: %s, %d top level windows\n", tag, count));
}

//
// -resdrill: the resolution change a player makes in the middle of a match, made from a script.
//
// Exercise the real Accept handler so the device reset, popup invalidation and
// command bar rebuild happen in the same order as a player's resolution change.
//
void ResolutionDrillApply( Int xres, Int yres )
{
	if( TheDisplay == NULL )
		return;

	const Int wasX = TheDisplay->getWidth();
	const Int wasY = TheDisplay->getHeight();
	const Int bitDepth = TheDisplay->getBitDepth();

	// The list the options menu is about to show, which is the monitor the game is on.
	DisplayModeEntry modes[ MAX_DISPLAY_MODE_ENTRIES ];
	const Int modeCount = listDisplayModes( findMonitor( TheGlobalData->m_monitor.str() ).device,
																					modes, MAX_DISPLAY_MODE_ENTRIES );

	// With no size asked for, take the first mode the monitor offers that is not the one on screen.
	// A drill that had to be told the monitor's modes would be a drill nobody runs on a new machine.
	if( xres <= 0 || yres <= 0 )
	{
		xres = yres = 0;
		for( Int i = 0; i < modeCount; i++ )
		{
			if( modes[ i ].width != wasX || modes[ i ].height != wasY )
			{
				xres = modes[ i ].width;
				yres = modes[ i ].height;
				break;
			}
		}
	}

	if( xres <= 0 || yres <= 0 || ( xres == wasX && yres == wasY ) )
	{
		DEBUG_LOG(("RESDRILL: no second mode to switch to, still %dx%d\n", wasX, wasY));
		return;
	}

	// which entry of the dropdown that is: the combo is filled straight off the same list, so the
	// entry index and the mode index are the same number
	Int modeIndex = -1;
	for( Int m = 0; m < modeCount; m++ )
	{
		if( modes[ m ].width == xres && modes[ m ].height == yres )
		{
			modeIndex = m;
			break;
		}
	}
	if( modeIndex < 0 )
	{
		DEBUG_LOG(("RESDRILL: %dx%d is not a mode this monitor offers\n", xres, yres));
		return;
	}

	DEBUG_LOG(("RESDRILL: %dx%d -> %dx%d (mode %d, bit depth %d)\n",
		wasX, wasY, xres, yres, modeIndex, bitDepth));

	//
	// From here it is the player's own route and nothing else: open the quit menu, open the options
	// menu the way that menu's Options button does, put the dropdown on the mode we want, and press
	// Accept.  Doing the device change directly instead - which this used to - skips the part that
	// broke, which is the shell being torn down and rebuilt from inside a shell window's own message
	// handler while the options layout is still on the stack.  QuitMenu.cpp's buttonOptions branch
	// is the three lines below.
	//
	// The quit menu is not decoration here.  It pauses the game and takes input off the player until
	// Return is pressed, and it is stretched to the screen it was built on, so a resolution change
	// under it puts Return somewhere other than where the button now is - off the edge entirely on a
	// smaller screen, which is a paused match with no way out.
	//
	if( !TheInGameUI->isQuitMenuVisible() )
		ToggleQuitMenu();

	WindowLayout *optLayout = TheShell->getOptionsLayout( TRUE );
	if( optLayout == NULL )
	{
		DEBUG_LOG(("RESDRILL: no options layout to open\n"));
		return;
	}
	optLayout->runInit();
	optLayout->hide( FALSE );
	optLayout->bringForward();

	if( comboBoxResolution == NULL )
	{
		DEBUG_LOG(("RESDRILL: the options menu came up without its resolution dropdown\n"));
		return;
	}
	//
	// Drop the list open first, by pressing the dropdown's own button.  Setting the selection
	// straight skips the one thing a player cannot skip: opening a combo box makes it the window
	// manager's lone window, and the lone window is the one pointer processDestroyList does not
	// clear when the window it names is destroyed.
	//
	GameWindow *dropDownButton = GadgetComboBoxGetDropDownButton( comboBoxResolution );
	if( dropDownButton != NULL )
		TheWindowManager->winSendSystemMsg( comboBoxResolution, GBM_SELECTED,
																				(WindowMsgData)dropDownButton,
																				dropDownButton->winGetWindowId() );

	GadgetComboBoxSetSelectedPos( comboBoxResolution, modeIndex );
	updateResolutionSampling();

	GameWindow *parent = TheWindowManager->winGetWindowFromId(
		NULL, TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:OptionsMenuParent" ) ) );
	NameKeyType acceptID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:ButtonAccept" ) );
	GameWindow *accept = TheWindowManager->winGetWindowFromId( parent, acceptID );
	if( parent == NULL || accept == NULL )
	{
		DEBUG_LOG(("RESDRILL: no Accept button on the options menu (parent %p, button %p)\n",
			parent, accept));
		return;
	}

	QuitMenuLogPlacement( "before the mode change" );
	resDrillLogMoney( "before the mode change" );
	resDrillLogWindowRoots( "before the mode change" );
	TheWindowManager->logInputOwners( "before the mode change" );

	DEBUG_LOG(("RESDRILL: pressing Accept\n"));
	TheWindowManager->winSendSystemMsg( parent, GBM_SELECTED, (WindowMsgData)accept, acceptID );

	DEBUG_LOG(("RESDRILL: command bar rebuilt at %dx%d, %d screens on the shell stack\n",
		TheDisplay->getWidth(), TheDisplay->getHeight(), TheShell->getScreenCount()));

	QuitMenuLogPlacement( "after the mode change" );
}

//
// Accept leaves the "keep this resolution?" box on screen, and a player answers it - so the drill
// has to as well.  Cancel is the longer of the two answers: DeclineResolution changes the mode back
// and rebuilds the command bar a second time, from inside the message box's own
// GBM_SELECTED handler, over windows the first rebuild already replaced.  Answering it on a later
// frame rather than in the same breath as Accept is the point; the box a player sees has been on
// screen for a second or two by the time it is clicked.
//
void ResolutionDrillDismiss( Bool accept )
{
	extern GameWindow *resAcceptMenu;		// MainMenu.cpp owns it, DoResolutionDialog fills it in

	if( resAcceptMenu == NULL )
	{
		DEBUG_LOG(("RESDRILL: no resolution dialog to answer\n"));
		return;
	}

	resDrillLogMoney( "after the mode change" );
	resDrillLogWindowRoots( "after the mode change" );
	TheWindowManager->logInputOwners( "after the mode change" );

	NameKeyType buttonID = TheNameKeyGenerator->nameToKey(
		AsciiString( accept ? "MessageBox.wnd:ButtonOk" : "MessageBox.wnd:ButtonCancel" ) );
	GameWindow *button = TheWindowManager->winGetWindowFromId( resAcceptMenu, buttonID );
	if( button == NULL )
	{
		DEBUG_LOG(("RESDRILL: the resolution dialog has no %s button\n", accept ? "Ok" : "Cancel"));
		return;
	}

	DEBUG_LOG(("RESDRILL: answering the resolution dialog with %s\n", accept ? "Ok" : "Cancel"));
	TheWindowManager->winSendSystemMsg( resAcceptMenu, GBM_SELECTED, (WindowMsgData)button, buttonID );

	DEBUG_LOG(("RESDRILL: after the dialog the display is %dx%d\n",
		TheDisplay->getWidth(), TheDisplay->getHeight()));

	QuitMenuLogPlacement( "after the dialog" );
	TheWindowManager->logInputOwners( "after the dialog" );

	//
	// Press Return the way a player does, then say whether the game came back.  Input enabled 0 or
	// paused 1 on this line is the resolution change having stranded the menu that holds the pause.
	//
	if( TheInGameUI->isQuitMenuVisible() )
		ToggleQuitMenu();

	DEBUG_LOG(("RESDRILL: quit menu closed, input enabled %d, game paused %d\n",
		TheInGameUI->getInputEnabled() ? 1 : 0, TheGameLogic->isGamePaused() ? 1 : 0));

	resDrillLogWindowRoots( "after the quit menu closed" );
	TheWindowManager->logInputOwners( "after the quit menu closed" );
}

//-------------------------------------------------------------------------------------------------
// The Graphics page.
//
// These controls were EA's advanced display popup, which opened only when Custom was picked in the
// detail box, so choosing High never showed what High turns on.  They stand on the page now.
// Picking a preset shows its values in them without applying anything - Accept does that through
// setStaticLODLevel, as it always has - and touching any of them makes the detail box read Custom,
// which is the level saveOptions reads them back under.
//-------------------------------------------------------------------------------------------------
static GameWindow **const TheGraphicsDetailControls[] =
{
	&sliderTextureResolution, &sliderParticleCap,
	&check3DShadows, &check2DShadows, &checkCloudShadows, &checkGroundLighting, &checkSmoothWater,
	&checkProps, &checkExtraAnimations, &checkTreeSway, &checkNoDynamicLod,
};
enum { GRAPHICS_DETAIL_CONTROL_COUNT = sizeof( TheGraphicsDetailControls ) / sizeof( TheGraphicsDetailControls[ 0 ] ) };

static Bool isGraphicsDetailControl( const GameWindow *control )
{
	for( Int i = 0; i < GRAPHICS_DETAIL_CONTROL_COUNT; ++i )
		if( control != NULL && *TheGraphicsDetailControls[ i ] == control )
			return TRUE;

	return FALSE;
}

//-------------------------------------------------------------------------------------------------
// The Performance / Quality slider.  TheGraphicsQualityTable (OptionsCatalog.cpp) says what every
// graphics control across Graphics, More, Effects and Water shows at each step. The four
// presets in the detail box are four of those steps.  Moving the slider fills in the controls and
// puts the detail box on the preset the step is, or on Custom between them; Accept then applies
// whatever the controls show, as it does for a preset or for boxes ticked by hand.
//-------------------------------------------------------------------------------------------------
static const char *const TheDetailCaptions[ DETAIL ] = { "GUI:Ultra", "GUI:High", "GUI:Medium", "GUI:Low", "GUI:Custom" };

/** The detail box's entry for a step of the slider: the preset on that step, otherwise Custom. */
static Int detailIndexAtStep( Int step )
{
	for( Int index = ULTRADETAIL; index < CUSTOMDETAIL; ++index )
		if( TheGraphicsQualityAnchors[ detailLevel( index ) ] == step )
			return index;

	return CUSTOMDETAIL;
}

static GameWindow *graphicsQualitySlider( void )
{
	return findOptionWidget( *findOptionDef( "GraphicsQuality" ) );
}

static GameWindow *graphicsQualityWidget( const GraphicsQualityRow &row )
{
	AsciiString name;
	name.format( "OptionsMenu.wnd:%s", row.control );
	return TheWindowManager->winGetWindowFromId( NULL, NAMEKEY( name ) );
}

static Bool isGraphicsQualityControl( const GameWindow *control )
{
	for( Int row = 0; row < TheGraphicsQualityTableCount; ++row )
		if( graphicsQualityWidget( TheGraphicsQualityTable[ row ] ) == control )
			return TheGraphicsQualityTable[row].values[GadgetSliderGetPosition(graphicsQualitySlider())] >= 0;

	return FALSE;
}

static GameWindow *classicGraphicsCheckBox( void )
{
	return findOptionWidget( *findOptionDef( "ClassicGraphics" ) );
}

// Changing graphics mode only limits the choices. Preserve the shared settings
// of an existing Ultra setup as Custom until the player picks another preset.
static void updateGraphicsQualityLimits( void )
{
	const Bool classic = GadgetCheckBoxIsChecked( classicGraphicsCheckBox() );
	const Int lastStep = maxGraphicsQualityStep( classic );
	GameWindow *slider = graphicsQualitySlider();
	if( GadgetSliderGetPosition( slider ) > lastStep )
		GadgetSliderSetPosition( slider, lastStep );

	Int index = CUSTOMDETAIL;
	GadgetComboBoxGetSelectedPos( comboBoxDetail, &index );
	if( classic && index == ULTRADETAIL )
		GadgetComboBoxSetSelectedPos( comboBoxDetail, CUSTOMDETAIL );
	const char *caption = classic ? "GUI:UltraRequiresModern" : TheDetailCaptions[ULTRADETAIL];
	GadgetComboBoxSetEntry( comboBoxDetail, ULTRADETAIL, TheGameText->fetch( caption ), MENU_ENTRY_COLOR, !classic );
}

/** Presets skip unavailable controls and Modern effects while Classic graphics is selected. */
static GameWindow *graphicsQualityDrivenWidget( const GraphicsQualityRow &row )
{
	GameWindow *control = graphicsQualityWidget( row );
	if( control == NULL || optionsControlLocked( control ) )
		return NULL;

	if( GadgetCheckBoxIsChecked( classicGraphicsCheckBox() ) && graphicsQualityRowIsReforged( row ) )
		return NULL;

	return control;
}

/** What a row's control shows, in the table's terms: a check box 0 or 1, a combo box its entry, a slider its position. */
static Int graphicsQualityShownValue( GameWindow *control )
{
	if( BitTest( control->winGetStyle(), GWS_CHECK_BOX ) )
		return GadgetCheckBoxIsChecked( control ) ? 1 : 0;

	if( BitTest( control->winGetStyle(), GWS_COMBO_BOX ) )
	{
		Int entry = -1;
		GadgetComboBoxGetSelectedPos( control, &entry );
		return entry;
	}

	return GadgetSliderGetPosition( control );
}

static GraphicsPresetSampling pendingSampling( Int step )
{
	Int width, height;
	pendingDisplaySize( width, height );
	return graphicsPresetSampling( step, width, height, GadgetCheckBoxIsChecked(classicGraphicsCheckBox()) );
}

// Use the same resolution and device limits when applying and recognizing a preset.
static Int graphicsQualityValue( const GraphicsQualityRow &row, Int step, const GraphicsPresetSampling &sampling )
{
	const Int value = sampling.valueFor(row, step);
	if (value == SHADOW_QUALITY_RAY_TRACED && strcmp(row.control, "ComboBoxShadowQuality") == 0
		&& rayTracedShadowsHidden(*findOptionDef("ShadowQuality")))
		return SHADOW_QUALITY_HIGH;
#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
	if (value == 1 && strcmp(row.control, "CheckUseHardwareRayTracing") == 0) {
		std::string error;
		if (!HardwareRayTracing::Probe(error)) {
			DEBUG_LOG(("Ultra: hardware ray tracing unavailable: %s\n", error.c_str()));
			return 0;
		}
	}
#endif
	return value;
}

/** Whether every control the slider sets shows this step's value. */
static Bool graphicsQualityStepShown( Int step )
{
	if( step > maxGraphicsQualityStep(GadgetCheckBoxIsChecked(classicGraphicsCheckBox())) ) return FALSE;
	const auto sampling = pendingSampling(step);
	for( Int row = 0; row < TheGraphicsQualityTableCount; ++row )
	{
		const GraphicsQualityRow &quality = TheGraphicsQualityTable[row];
		GameWindow *control = graphicsQualityDrivenWidget(quality);
		if (!control) continue;
		const Int value = graphicsQualityValue(quality, step, sampling);
		if (value >= 0 && graphicsQualityShownValue(control) != value) return FALSE;
	}

	return TRUE;
}

//-------------------------------------------------------------------------------------------------
// Every slider has a readout beside it.  The shipped screen had none, so a gamma slider, a scroll
// speed slider and three volume sliders gave no way to tell 40 from 60.
//-------------------------------------------------------------------------------------------------
enum SliderReadoutKind
{
	READOUT_NUMBER,			///< the slider's own position
	READOUT_HUD_SCALE,
	READOUT_PERCENT,		///< a 0..100 position with a percent sign
	READOUT_TEXTURE,		///< 0..2, low to high texture resolution
	READOUT_ANISOTROPY,	///< samples, where 0 is whatever the card offers
	READOUT_QUALITY,		///< the quality slider: the preset on its step, or how far along it is in percent
};

struct SliderReadout
{
	const char				*sliderName;
	const char				*readoutName;
	SliderReadoutKind	kind;
};

static const SliderReadout TheSliderReadouts[] =
{
	{ "OptionsMenu.wnd:SliderRenderScale",		"OptionsMenu.wnd:ValueRenderScale",			READOUT_PERCENT },
	{ "OptionsMenu.wnd:SliderGamma",				"OptionsMenu.wnd:ValueGamma",							READOUT_NUMBER },
	{ "OptionsMenu.wnd:SliderGraphicsQuality",	"OptionsMenu.wnd:ValueGraphicsQuality",	READOUT_QUALITY },
	{ "OptionsMenu.wnd:LowResSlider",				"OptionsMenu.wnd:ValueTextureResolution",	READOUT_TEXTURE },
	{ "OptionsMenu.wnd:ParticleCapSlider",	"OptionsMenu.wnd:ValueParticleCap",				READOUT_NUMBER },
	{ "OptionsMenu.wnd:SliderAnisotropy",		"OptionsMenu.wnd:ValueAnisotropy",				READOUT_ANISOTROPY },
	{ "OptionsMenu.wnd:SliderMusicVolume",	"OptionsMenu.wnd:ValueMusicVolume",				READOUT_PERCENT },
	{ "OptionsMenu.wnd:SliderSFXVolume",		"OptionsMenu.wnd:ValueSFXVolume",					READOUT_PERCENT },
	{ "OptionsMenu.wnd:SliderVoiceVolume",	"OptionsMenu.wnd:ValueVoiceVolume",				READOUT_PERCENT },
	{ "OptionsMenu.wnd:SliderAmbientVolume",	"OptionsMenu.wnd:ValueAmbientVolume",		READOUT_PERCENT },
	{ "OptionsMenu.wnd:SliderMasterVolume",	"OptionsMenu.wnd:ValueMasterVolume",			READOUT_PERCENT },
	{ "OptionsMenu.wnd:SliderScrollSpeed",	"OptionsMenu.wnd:ValueScrollSpeed",				READOUT_NUMBER },
	{ "OptionsMenu.wnd:SliderZoomSpeed",		"OptionsMenu.wnd:ValueZoomSpeed",					READOUT_PERCENT },
	{ "OptionsMenu.wnd:SliderDragTolerance",	"OptionsMenu.wnd:ValueDragTolerance",			READOUT_NUMBER },
	{ "OptionsMenu.wnd:SliderMenuTransitionSpeed",	"OptionsMenu.wnd:ValueMenuTransitionSpeed",	READOUT_PERCENT },
	{ "OptionsMenu.wnd:SliderHudScale", "OptionsMenu.wnd:ValueHudScale", READOUT_HUD_SCALE },
	{ "OptionsMenu.wnd:SliderMinimapSize",	"OptionsMenu.wnd:ValueMinimapSize",				READOUT_PERCENT },
};

static const char *const TheTextureResolutionCaptions[] = { "GUI:Low", "GUI:Medium", "GUI:High" };
enum { TEXTURE_RESOLUTION_STEPS = sizeof( TheTextureResolutionCaptions ) / sizeof( TheTextureResolutionCaptions[ 0 ] ) };

static void updateSliderReadouts( void )
{
	for( Int i = 0; i < (Int)( sizeof( TheSliderReadouts ) / sizeof( TheSliderReadouts[ 0 ] ) ); ++i )
	{
		const SliderReadout &readout = TheSliderReadouts[ i ];
		GameWindow *slider = TheWindowManager->winGetWindowFromId( NULL, NAMEKEY( readout.sliderName ) );
		GameWindow *value = TheWindowManager->winGetWindowFromId( NULL, NAMEKEY( readout.readoutName ) );
		// a stale Run/Window layout without the readouts still opens; it just says nothing
		if( slider == NULL || value == NULL )
			continue;

		const Int position = GadgetSliderGetPosition( slider );
		UnicodeString text;
		switch( readout.kind )
		{
			case READOUT_HUD_SCALE:
				if( position == 0 )
					text = TheGameText->fetch( "GUI:HudScaleAuto" );
				else
					text.format( u"%d%%", hudScalePercent( position ) );
				break;

			case READOUT_PERCENT:
				text.format( u"%d%%", position );
				break;

			case READOUT_TEXTURE:
				text = TheGameText->fetch( TheTextureResolutionCaptions[ max( 0, min( TEXTURE_RESOLUTION_STEPS - 1, position ) ) ] );
				break;

			case READOUT_ANISOTROPY:
				if( position == 0 )
					text = TheGameText->fetch( "GUI:AnisotropyCardMaximum" );
				else
					text.format( u"%dx", position );
				break;

			case READOUT_QUALITY:
			{
				// the box's word, not the step's: a box changed by hand leaves the slider on a preset's step
				Int detailIndex = CUSTOMDETAIL;
				GadgetComboBoxGetSelectedPos( comboBoxDetail, &detailIndex );
				if( detailIndex == CUSTOMDETAIL )
					text.format( u"%d%%", position * 100 / ( GRAPHICS_QUALITY_STEPS - 1 ) );
				else
					text = TheGameText->fetch( TheDetailCaptions[ detailIndex ] );
				break;
			}

			default:
				text.format( u"%d", position );
				break;
		}
		GadgetStaticTextSetText( value, text );
	}
	updateRenderScaleNote();
	updateHudScaleLabel();
}

static void updateDetailNote( void );

/** One quality table value in its control. */
static void setGraphicsQualityControl( GameWindow *control, Int value )
{
	if( BitTest( control->winGetStyle(), GWS_CHECK_BOX ) )
		GadgetCheckBoxSetChecked( control, value != 0 );
	else if( BitTest( control->winGetStyle(), GWS_COMBO_BOX ) )
		GadgetComboBoxSetSelectedPos( control, value );
	else
		GadgetSliderSetPosition( control, value );
}

static void trackResolutionPreset( Int index )
{
	resolutionPresetStep = (index == HIGHDETAIL || index == ULTRADETAIL) && !GadgetCheckBoxIsChecked(classicGraphicsCheckBox())
		? TheGraphicsQualityAnchors[detailLevel(index)] : -1;
}

static void updateResolutionSampling()
{
	if( resolutionPresetStep < 0 ) return;
	const auto sampling = pendingSampling(resolutionPresetStep);
	ignoreSelected = TRUE;
	for( const char *name : { "ComboBoxMSAA", "ComboBoxWaterShadingResolution" } )
	{
		const auto &row = *findGraphicsQualityRow(name);
		if( GameWindow *control = graphicsQualityDrivenWidget(row) )
			setGraphicsQualityControl(control, graphicsQualityValue(row, resolutionPresetStep, sampling));
	}
	ignoreSelected = FALSE;
	updateDetailNote();
}

/** Put one step of the quality slider in every control TheGraphicsQualityTable names, and the detail
	* box on the preset that step is, or on Custom between two of them.  A control the slider leaves
	* (graphicsQualityDrivenWidget) keeps what it shows, and so Accept leaves its setting alone. */
static void showGraphicsQualityStep( Int step )
{
	pendingModernUltra = FALSE;
	ignoreSelected = TRUE;
	// The slider and the preset list must agree, including a drag to the far right.
	step = min( step, maxGraphicsQualityStep(GadgetCheckBoxIsChecked(classicGraphicsCheckBox())) );
	GadgetSliderSetPosition( graphicsQualitySlider(), step );
	const auto sampling = pendingSampling(step);
	for( Int row = 0; row < TheGraphicsQualityTableCount; ++row )
	{
		const GraphicsQualityRow &quality = TheGraphicsQualityTable[row];
		GameWindow *control = graphicsQualityDrivenWidget(quality);
		if (!control) continue;
		const Int value = graphicsQualityValue(quality, step, sampling);
		if (value >= 0) setGraphicsQualityControl(control, value);
	}
	// trees are no step's: a preset gives them whenever the memory test passed, as applyStaticLODLevel does
	const Int index = detailIndexAtStep( step );
	if( index != CUSTOMDETAIL && checkProps->winGetEnabled() )
		GadgetCheckBoxSetChecked( checkProps, TheGameLODManager->didMemPass() );
	GadgetComboBoxSetSelectedPos( comboBoxDetail, index );
	trackResolutionPreset( index );
	ignoreSelected = FALSE;

	updateSliderReadouts();
	updateDetailNote();
	refreshOptionsDependencies();
}

/** A preset picked in the detail box: the quality slider moves to its step and the controls show
	* that step.  Custom leaves both where they are. */
static void showDetailPreset( Int index )
{
	if( index < ULTRADETAIL || index >= CUSTOMDETAIL )
	{
		resolutionPresetStep = -1;
		return;
	}

	showGraphicsQualityStep( TheGraphicsQualityAnchors[detailLevel(index)] );
}

// Changing modes must not replace a custom Modern setup with a preset. Keep pending edits
// during this menu visit and restore saved choices when returning from a previous Classic run.
static void showClassicGraphicsChoice( void )
{
	const Bool classic = GadgetCheckBoxIsChecked( classicGraphicsCheckBox() );
	if( classic )
	{
		// Classic temporarily caps the slider and labels Ultra as Custom.
		Int selected = CUSTOMDETAIL;
		GadgetComboBoxGetSelectedPos( comboBoxDetail, &selected );
		pendingModernUltra = selected == ULTRADETAIL;
		pendingModernValues.assign( TheOptionCatalogCount, -1 );
	}
	Bool restored = FALSE;
	ignoreSelected = TRUE;
	updateGraphicsQualityLimits();
	for( Int i = 0; i < TheOptionCatalogCount; ++i )
	{
		const OptionDef &def = TheOptionCatalog[i];
		const Int off = classicGraphicsValue( def );
		if( off < 0 ) continue;
		GameWindow *control = findOptionWidget( def );
		if( optionsControlLocked( control ) ) continue;
		if( classic )
		{
			pendingModernValues[i] = graphicsQualityShownValue( control );
			setGraphicsQualityControl( control, off );
		}
		else
		{
			Int value = pendingModernValues.empty() ? -1 : pendingModernValues[i];
			if( value < 0 && !defaultsPressed ) value = savedOptionValue( *pref, def, -1 );
			if( value >= 0 ) restored = TRUE;
			else if( const auto *row = inheritedQualityRow(def) )
				value = row->values[GadgetSliderGetPosition(graphicsQualitySlider())];
			else value = isModernWaterOption(def) && !defaultsPressed ? def.get() : optionDefaultValue(def);
			if( rayTracedShadowsHidden(def) ) value = min( value, (Int)SHADOW_QUALITY_HIGH );
			setGraphicsQualityControl( control, value );
		}
	}
	Int index = CUSTOMDETAIL;
	GadgetComboBoxGetSelectedPos( comboBoxDetail, &index );
	if( !classic && !restored && comboBoxDetail->winGetEnabled() )
	{
		// On the first switch, honor the selected quality even when the player chose
		// Low before leaving Classic. Keep shared controls such as render scale intact.
		const Int step = GadgetSliderGetPosition( graphicsQualitySlider() );
		const auto sampling = pendingSampling(step);
		for( Int row = 0; row < TheGraphicsQualityTableCount; ++row )
		{
			const GraphicsQualityRow &quality = TheGraphicsQualityTable[row];
			if( !graphicsQualityRowIsReforged(quality) &&
				!(index == HIGHDETAIL && strcmp(quality.control, "ComboBoxMSAA") == 0) ) continue;
			GameWindow *control = graphicsQualityDrivenWidget(quality);
			if( control ) setGraphicsQualityControl( control, graphicsQualityValue(quality, step, sampling) );
		}
	}
	// Restore the label and slider only. Reapplying the preset would discard
	// edits to shared controls made while Classic was selected.
	if( !classic && pendingModernUltra && index == CUSTOMDETAIL &&
		graphicsQualityStepShown(TheGraphicsQualityAnchors[STATIC_GAME_LOD_ULTRA]) )
	{
		index = ULTRADETAIL;
		GadgetComboBoxSetSelectedPos( comboBoxDetail, index );
		GadgetSliderSetPosition( graphicsQualitySlider(), TheGraphicsQualityAnchors[STATIC_GAME_LOD_ULTRA] );
	}
	else if( index >= ULTRADETAIL && index < CUSTOMDETAIL &&
		!graphicsQualityStepShown(TheGraphicsQualityAnchors[detailLevel(index)]) )
	{
		index = CUSTOMDETAIL;
		GadgetComboBoxSetSelectedPos( comboBoxDetail, index );
	}
	ignoreSelected = FALSE;
	trackResolutionPreset(index);
	updateDetailNote();
	updateSliderReadouts();
	refreshOptionsDependencies();
}

/** The row Defaults leaves: the words and how the window sits on this monitor are the player's, for
	* the reason setDefaults leaves the resolution.  The slider's row follows the preset. */
static Bool defaultsKeepsRow( const OptionDef& def )
{
	static const char *const kept[] = { "TextLanguage", "WindowMode", "FullscreenScaling", "VSync", "GraphicsQuality" };
	for( Int i = 0; i < ARRAY_SIZE( kept ); ++i )
		if( strcmp( def.iniKey, kept[ i ] ) == 0 )
			return TRUE;

	return FALSE;
}

/** Defaults restores Classic and the machine's detail preset, respecting permanent locks. */
static void showClassicDefaults( void )
{
	const Bool detailLocked = !comboBoxDetail->winGetEnabled();
	Bool editedPreset = FALSE;
	pendingModernValues.clear();
	pendingModernUltra = FALSE;
	if( !detailLocked )
	{
		resolutionPresetStep = -1;
		ignoreSelected = TRUE;
		GadgetCheckBoxSetChecked( classicGraphicsCheckBox(), TRUE );
		updateGraphicsQualityLimits();
		const Int index = STATIC_GAME_LOD_ULTRA - TheGameLODManager->findStaticLODLevel();
		showDetailPreset( index == ULTRADETAIL ? HIGHDETAIL : index );
	}

	ignoreSelected = TRUE;
	for( Int i = 0; i < TheOptionCatalogCount; ++i )
	{
		const OptionDef& def = TheOptionCatalog[ i ];
		GameWindow *control = findOptionWidget( def );
		if( control != NULL && !defaultsKeepsRow( def ) && !optionsControlLocked( control ) )
		{
			const Int off = classicGraphicsValue( def );
			if( detailLocked && TheGlobalData->m_classicGraphics && off >= 0 ) continue;
			const Int value = off >= 0 ? off : optionDefaultValue( def );
			if( detailLocked && graphicsQualityShownValue(control) != value && isGraphicsQualityControl(control) )
				editedPreset = TRUE;
			setGraphicsQualityControl( control, value );
		}
	}
	if( !optionsControlLocked(checkCloudShadows) )
		GadgetCheckBoxSetChecked( checkCloudShadows, optionDefaultValue( *findOptionDef( "UseCloudMap" ) ) != 0 );
	if( editedPreset )
	{
		resolutionPresetStep = -1;
		GadgetComboBoxSetSelectedPos( comboBoxDetail, CUSTOMDETAIL );
	}
	ignoreSelected = FALSE;

	defaultsPressed = TRUE;
	updateSliderReadouts();
	updateDetailNote();
	refreshOptionsDependencies();
}

/** The grey line under the detail box: what the picked preset turns on, and that picking one only
	* fills in the boxes until Accept.  GUI:DetailNote0..4 follow the box's own order, Ultra to Custom. */
static void updateDetailNote( void )
{
	GameWindow *note = TheWindowManager->winGetWindowFromId( NULL, NAMEKEY( "OptionsMenu.wnd:DetailNote" ) );
	// a stale Run/Window layout without the line still opens; it just says nothing
	if( note == NULL )
		return;

	Int index = CUSTOMDETAIL;
	GadgetComboBoxGetSelectedPos( comboBoxDetail, &index );
	if( index < ULTRADETAIL || index > CUSTOMDETAIL )
		index = CUSTOMDETAIL;

	AsciiString key;
	key.format( "GUI:DetailNote%d", index );
	UnicodeString text = TheGameText->fetch( key );
	if( (index == HIGHDETAIL || index == ULTRADETAIL) && !GadgetCheckBoxIsChecked(classicGraphicsCheckBox()) )
	{
		GameWindow *aa = findOptionWidget(*findOptionDef("MSAA"));
		GameWindow *water = findOptionWidget(*findOptionDef("WaterShadingResolution"));
		if( !optionsControlLocked(aa) && !optionsControlLocked(water) )
		{
			text.concat(u"\nMSAA ");
			text.concat(GadgetComboBoxGetText(aa));
			text.concat(u"  \u00b7  ");
			text.concat(TheGameText->fetch("GUI:WaterShadingResolution"));
			text.concat(u" ");
			text.concat(GadgetComboBoxGetText(water));
		}
	}
	GadgetStaticTextSetText( note, text );
}

/** The lock prevents selecting a different preset. It still lets the menu
	* report that the player changed a setting belonging to the current preset. */
static void markDetailCustom( void )
{
	pendingModernUltra = FALSE;
	resolutionPresetStep = -1;
	Int index = CUSTOMDETAIL;
	GadgetComboBoxGetSelectedPos( comboBoxDetail, &index );
	if( index == CUSTOMDETAIL )
		return;

	ignoreSelected = TRUE;
	GadgetComboBoxSetSelectedPos( comboBoxDetail, CUSTOMDETAIL );
	ignoreSelected = FALSE;
	updateSliderReadouts();
	updateDetailNote();
}
//-------------------------------------------------------------------------------------------------
// Native controls retain the renderer and in-match locks established when the menu opens.
// Dependencies may temporarily grey a control, but presets and Defaults can still update it.
static Bool optionsControlLocked( GameWindow *control )
{
	if( control == NULL ) return TRUE;
	if( optionsLocksBuilt ) return lockedOptionsControls.count( control ) != 0;
	return control->winIsHidden() || !control->winGetEnabled();
}

static void buildOptionsLocks( void )
{
	lockedOptionsControls.clear();
	optionsLocksBuilt = FALSE;
	const Bool detailLocked = !comboBoxDetail->winGetEnabled();
	for( Int i = 0; i < TheOptionCatalogCount; ++i )
	{
		const OptionDef &def = TheOptionCatalog[i];
		GameWindow *control = findOptionWidget(def);
		if( control == NULL ) continue;
		// Apply match locks last so renderer capability checks cannot re-enable them.
		if( detailLocked && graphicsOptionLockedInMatch(def) ) control->winEnable(FALSE);
		if( optionsControlLocked(control) ) lockedOptionsControls.insert( control );
	}
	for( Int row = 0; row < TheGraphicsQualityTableCount; ++row )
	{
		GameWindow *control = graphicsQualityWidget( TheGraphicsQualityTable[row] );
		if( control && optionsControlLocked(control) )
			lockedOptionsControls.insert( control );
	}
	optionsLocksBuilt = TRUE;
}

static Int optionsControlValue( GameWindow *control )
{
	if( control == NULL ) return -1;
	if( BitTest(control->winGetStyle(), GWS_CHECK_BOX) ) return GadgetCheckBoxIsChecked(control) ? 1 : 0;
	Int entry = -1;
	GadgetComboBoxGetSelectedPos(control, &entry);
	return entry;
}

// Read pending values from the controls, so changing a prerequisite updates its dependent
// control immediately without applying settings before Accept.
static void refreshOptionsDependencies( void )
{
	if( !optionsLocksBuilt ) return;
	const Bool classic = GadgetCheckBoxIsChecked( classicGraphicsCheckBox() );
	const Bool originalWater = optionsControlValue(findOptionWidget(*findOptionDef("WaterStyle"))) == 0;
	const Bool clarity = optionsControlValue(findOptionWidget(*findOptionDef("UnderwaterClarity"))) != 0;
	const Bool reflections = optionsControlValue(findOptionWidget(*findOptionDef("WaterReflectionEnabled"))) != 0;
	for( Int i = 0; i < TheOptionCatalogCount; ++i )
	{
		const OptionDef &def = TheOptionCatalog[i];
		if( classicGraphicsValue(def) < 0 ) continue;
		GameWindow *control = findOptionWidget(def);
		if( optionsControlLocked(control) ) continue;
		Bool enabled = !classic;
		if( isModernWaterOption(def) )
		{
			enabled = enabled && !originalWater && modernWaterSettingsSupported();
			if( strcmp(def.iniKey, "WaterRefractionQuality") == 0 ) enabled = enabled && clarity;
			if( strcmp(def.iniKey, "WaterReflection") == 0 || strcmp(def.iniKey, "WaterReflectionDetail") == 0 )
				enabled = enabled && reflections;
		}
		else if( strcmp(def.iniKey, "EnhancedGrass") == 0 )
		{
			// Only a usable interactive renderer supersedes the saved 3D Grass choice.
			GameWindow *interactive = findOptionWidget(*findOptionDef("InteractiveVegetation"));
			enabled = enabled && (optionsControlLocked(interactive) || optionsControlValue(interactive) == 0);
		}
		else if( strcmp(def.iniKey, "UseShadowVolumesForSkins") == 0 )
			enabled = enabled && check3DShadows && GadgetCheckBoxIsChecked(check3DShadows);
		else if( strcmp(def.iniKey, "WaterFoam") == 0 )
			enabled = enabled && originalWater;
		else if( strcmp(def.iniKey, "WaterSplashes") == 0 )
			enabled = enabled && (originalWater || modernWaterSettingsSupported());
		control->winEnable(enabled);
	}
	struct Dependency { const char *setting; const char *prerequisite; Int value; };
	static const Dependency dependencies[] = {
		{ "DynamicMusic", "LegacySound", 0 },
		{ "FullscreenScaling", "WindowMode", WINDOW_MODE_FULLSCREEN },
	};
	for( Int i = 0; i < ARRAY_SIZE(dependencies); ++i )
	{
		const OptionDef *def = findOptionDef(dependencies[i].setting);
		const OptionDef *need = findOptionDef(dependencies[i].prerequisite);
		GameWindow *control = def ? findOptionWidget(*def) : NULL;
		GameWindow *prerequisite = need ? findOptionWidget(*need) : NULL;
		if( !optionsControlLocked(control) && prerequisite )
			control->winEnable(optionsControlValue(prerequisite) == dependencies[i].value);
	}
	GameWindow *edgeScroll = findOptionWidget(*findOptionDef("EdgeScrollInWindowedMode"));
	GameWindow *windowMode = findOptionWidget(*findOptionDef("WindowMode"));
	if( !optionsControlLocked(edgeScroll) )
		edgeScroll->winEnable(optionsControlValue(windowMode) != WINDOW_MODE_BORDERLESS);
}

static void cancelFirewallRefresh( void )
{
	if( pendingFirewallRefresh )
	{
		TheWritableGlobalData->m_firewallBehavior = firewallBehaviorBeforeRefresh;
		pendingFirewallRefresh = FALSE;
	}
}

static void forgetOptionsControls( void )
{
	comboBoxGraphicsAdapter = NULL;
	cancelFirewallRefresh();
	lockedOptionsControls.clear();
	optionsLocksBuilt = FALSE;
	pendingFirewallRefresh = FALSE;
	for( Int page = 0; page < OPTIONS_PAGE_COUNT; ++page )
	{
		optionsPage[page] = optionsTab[page] = NULL;
		optionsMorePage[page] = optionsMoreButton[page] = NULL;
		optionsMoreShown[page] = FALSE;
	}
}

#if !defined(ZH_RENDERER_SDL_GPU)
static const char *const TheDirect3D11OnlyRows[] = { "MapLight", "TeamGlow", "WaterFoam", "GroundMarks", "Firelight", "HemiAmbient",
	"AmbientOcclusion", "InternalHdr", "Weather", "WaterSplashes", "Atmosphere", "StructureCollapse", "GroundFoliage", "EnhancedGrass", "InteractiveVegetation", "EnhancedTrees", "LeafLightingMotion", "SunShafts", "TerrainRelief" };
#endif

//-------------------------------------------------------------------------------------------------
/** Initialize the options menu */
//-------------------------------------------------------------------------------------------------
void OptionsMenuInit( WindowLayout *layout, void *userData )
{
	ignoreSelected = TRUE;
	defaultsPressed = FALSE;
	if (TheGameEngine->getQuitting())
		return;
    if (optionsModalRoot != layout->getFirstWindow()) {
        GameWindow *previousFocus = TheWindowManager->winGetFocus();
        optionsReturnFocusID = previousFocus ? static_cast<NameKeyType>(previousFocus->winGetWindowId()) : NAMEKEY_INVALID;
    }
	OptionsLayout = layout;
	forgetOptionsControls();
	if (!pref)
	{
		pref = NEW OptionPreferences;
	}

	SignalUIInteraction(SHELL_SCRIPT_HOOK_OPTIONS_OPENED);

	comboBoxLANIPID				 = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:ComboBoxIP" ) );
	comboBoxLANIP					 = TheWindowManager->winGetWindowFromId( NULL,  comboBoxLANIPID);
	comboBoxOnlineIPID		 = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:ComboBoxOnlineIP" ) );
	comboBoxOnlineIP			 = TheWindowManager->winGetWindowFromId( NULL,  comboBoxOnlineIPID);
	checkAlternateMouseID  = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckAlternateMouse" ) );
	checkAlternateMouse	   = TheWindowManager->winGetWindowFromId( NULL, checkAlternateMouseID);
	checkRetaliationID		 = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:Retaliation" ) );
	checkRetaliation	     = TheWindowManager->winGetWindowFromId( NULL, checkRetaliationID);
	checkDoubleClickAttackMoveID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckDoubleClickAttackMove" ) );
	checkDoubleClickAttackMove   = TheWindowManager->winGetWindowFromId( NULL, checkDoubleClickAttackMoveID );
	sliderScrollSpeedID	   = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:SliderScrollSpeed" ) );
	sliderScrollSpeed		   = TheWindowManager->winGetWindowFromId( NULL,  sliderScrollSpeedID);
	comboBoxAntiAliasingID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:ComboBoxAntiAliasing" ) );
	comboBoxAntiAliasing   = TheWindowManager->winGetWindowFromId( NULL, comboBoxAntiAliasingID );
	comboBoxResolutionID   = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:ComboBoxResolution" ) );
	comboBoxResolution     = TheWindowManager->winGetWindowFromId( NULL, comboBoxResolutionID );
	comboBoxMonitorID      = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:ComboBoxMonitor" ) );
	comboBoxMonitor        = TheWindowManager->winGetWindowFromId( NULL, comboBoxMonitorID );
	comboBoxGraphicsAdapter = TheWindowManager->winGetWindowFromId(NULL, NAMEKEY("OptionsMenu.wnd:ComboBoxGraphicsAdapter"));
	comboBoxDetailID			 = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:ComboBoxDetail" ) );
	comboBoxDetail		   = TheWindowManager->winGetWindowFromId( NULL, comboBoxDetailID );

	checkLanguageFilterID  = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckLanguageFilter" ) );
	checkLanguageFilter    = TheWindowManager->winGetWindowFromId( NULL, checkLanguageFilterID );
	checkSendDelayID       = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckSendDelay" ) );
	checkSendDelay				 = TheWindowManager->winGetWindowFromId( NULL, checkSendDelayID);
	buttonFirewallRefreshID	= TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:ButtonFirewallRefresh" ) );
	buttonFirewallRefresh		= TheWindowManager->winGetWindowFromId( NULL, buttonFirewallRefreshID);
	if( buttonFirewallRefresh )
		buttonFirewallRefresh->winEnable( !firewallTested );
	checkDrawAnchorID       = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckBoxDrawAnchor" ) );
	checkDrawAnchor				 = TheWindowManager->winGetWindowFromId( NULL, checkDrawAnchorID);
	checkMoveAnchorID       = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckBoxMoveAnchor" ) );
	checkMoveAnchor				 = TheWindowManager->winGetWindowFromId( NULL, checkMoveAnchorID);

	// Replay camera
	checkSaveCameraID      = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckBoxSaveCamera" ) );
	checkSaveCamera        = TheWindowManager->winGetWindowFromId( NULL, checkSaveCameraID );
	checkUseCameraID       = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckBoxUseCamera" ) );
	checkUseCamera         = TheWindowManager->winGetWindowFromId( NULL, checkUseCameraID );

//	// Speakers and 3-D Audio
//	checkAudioSurroundID   = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckAudioSurround" ) );
//	checkAudioSurround     = TheWindowManager->winGetWindowFromId( NULL, checkAudioSurroundID );
//	checkAudioHardwareID   = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckAudioHardware" ) );
//	checkAudioHardware     = TheWindowManager->winGetWindowFromId( NULL, checkAudioHardwareID );
//
	// Volume Controls
	sliderMusicVolumeID    = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:SliderMusicVolume" ) );
	sliderMusicVolume      = TheWindowManager->winGetWindowFromId( NULL, sliderMusicVolumeID );
	sliderSFXVolumeID      = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:SliderSFXVolume" ) );
	sliderSFXVolume        = TheWindowManager->winGetWindowFromId( NULL, sliderSFXVolumeID );
	sliderVoiceVolumeID    = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:SliderVoiceVolume" ) );
	sliderVoiceVolume      = TheWindowManager->winGetWindowFromId( NULL, sliderVoiceVolumeID );
	sliderGammaID    = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:SliderGamma" ) );
	sliderGamma      = TheWindowManager->winGetWindowFromId( NULL, sliderGammaID );

//	checkBoxLowTextureDetailID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckLowTextureDetail" ) );
//	checkBoxLowTextureDetail      = TheWindowManager->winGetWindowFromId( NULL, checkBoxLowTextureDetailID );

	sliderTextureResolutionID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:LowResSlider" ) );
	sliderTextureResolution = TheWindowManager->winGetWindowFromId( NULL, sliderTextureResolutionID );

	check3DShadowsID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:Check3DShadows" ) );
	check3DShadows   = TheWindowManager->winGetWindowFromId( NULL, check3DShadowsID);

	check2DShadowsID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:Check2DShadows" ) );
	check2DShadows   = TheWindowManager->winGetWindowFromId( NULL, check2DShadowsID);

	checkCloudShadowsID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckCloudShadows" ) );
	checkCloudShadows   = TheWindowManager->winGetWindowFromId( NULL, checkCloudShadowsID);

	checkGroundLightingID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckGroundLighting" ) );
	checkGroundLighting   = TheWindowManager->winGetWindowFromId( NULL, checkGroundLightingID);

	checkSmoothWaterID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckSmoothWater" ) );
	checkSmoothWater   = TheWindowManager->winGetWindowFromId( NULL, checkSmoothWaterID);

	checkExtraAnimationsID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckExtraAnimations" ) );
	checkExtraAnimations   = TheWindowManager->winGetWindowFromId( NULL, checkExtraAnimationsID);

	checkNoDynamicLodID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckNoDynamicLOD" ) );
	checkNoDynamicLod   = TheWindowManager->winGetWindowFromId( NULL, checkNoDynamicLodID);

	checkTreeSwayID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckTreeSway" ) );
	checkTreeSway   = TheWindowManager->winGetWindowFromId( NULL, checkTreeSwayID);

	checkUnlockFpsID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckUnlockFPS" ) );
	checkUnlockFps   = TheWindowManager->winGetWindowFromId( NULL, checkUnlockFpsID);

	checkBuildingOcclusionID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckBehindBuilding" ) );
	checkBuildingOcclusion   = TheWindowManager->winGetWindowFromId( NULL, checkBuildingOcclusionID);

	checkPropsID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:CheckShowProps" ) );
	checkProps   = TheWindowManager->winGetWindowFromId( NULL, checkPropsID);

	sliderParticleCapID = TheNameKeyGenerator->nameToKey( AsciiString( "OptionsMenu.wnd:ParticleCapSlider" ) );
  sliderParticleCap = TheWindowManager->winGetWindowFromId( NULL, sliderParticleCapID );

	Color color =  GameMakeColor(255,255,255,255);

  enum AliasingMode
  {
    OFF = 0,
    LOW,
    HIGH,
    NUM_ALIASING_MODES
  };

	NameKeyType versionID = TheNameKeyGenerator->nameToKey( AsciiString("OptionsMenu.wnd:LabelVersion") );
	GameWindow *labelVersion = TheWindowManager->winGetWindowFromId( NULL, versionID );
	if (!TheVersion)
	{
		labelVersion->winHide( TRUE );
	}
	else if (TheVersion->showFullVersion())
	{
		UnicodeString version = TheVersion->getFullUnicodeVersion();
		version.concat(u" -- ");
		version.concat(TheVersion->getUnicodeBuildTime());
		GadgetStaticTextSetText( labelVersion, version );
	}
	else
	{
		GadgetStaticTextSetText( labelVersion, TheVersion->getUnicodeVersion() );
	}


	// Choose an IP address, then initialize the IP combo box
	UnsignedInt selectedIP = pref->getLANIPAddress();

	UnicodeString str;
	IPEnumeration IPs;
	EnumeratedIP *IPlist = IPs.getAddresses();
	Int index;
	Int selectedIndex = -1;
	Int count = 0;
	GadgetComboBoxReset(comboBoxLANIP);
	while (IPlist)
	{
		count++;
		str.translate(IPlist->getIPstring());
		index = GadgetComboBoxAddEntry(comboBoxLANIP, str, color);
		GadgetComboBoxSetItemData(comboBoxLANIP, index, (void *)(uintptr_t)(IPlist->getIP()));
		if (selectedIP == IPlist->getIP())
		{
			selectedIndex = index;
		}
		IPlist = IPlist->getNext();
	}
	if (selectedIndex >= 0)
	{
		GadgetComboBoxSetSelectedPos(comboBoxLANIP, selectedIndex);
	}
	else
	{
		GadgetComboBoxSetSelectedPos(comboBoxLANIP, 0);
		if (IPs.getAddresses())
		{
			pref->setLANIPAddress(IPs.getAddresses()->getIPstring());
		}
	}

	// And now the GameSpy one
	if (comboBoxOnlineIP)
	{
		UnsignedInt selectedIP = pref->getOnlineIPAddress();
		UnicodeString str;
		IPEnumeration IPs;
		EnumeratedIP *IPlist = IPs.getAddresses();
		Int index;
		Int selectedIndex = -1;
		Int count = 0;
		GadgetComboBoxReset(comboBoxOnlineIP);
		while (IPlist)
		{
			count++;
			str.translate(IPlist->getIPstring());
			index = GadgetComboBoxAddEntry(comboBoxOnlineIP, str, color);
			GadgetComboBoxSetItemData(comboBoxOnlineIP, index, (void *)(uintptr_t)(IPlist->getIP()));
			if (selectedIP == IPlist->getIP())
			{
				selectedIndex = index;
			}
			IPlist = IPlist->getNext();
		}
		if (selectedIndex >= 0)
		{
			GadgetComboBoxSetSelectedPos(comboBoxOnlineIP, selectedIndex);
		}
		else
		{
			GadgetComboBoxSetSelectedPos(comboBoxOnlineIP, 0);
			if (IPs.getAddresses())
			{
				pref->setOnlineIPAddress(IPs.getAddresses()->getIPstring());
			}
		}
	}

	// HTTP Proxy
	GameWindow *textEntryHTTPProxy = TheWindowManager->winGetWindowFromId(NULL, NAMEKEY("OptionsMenu.wnd:TextEntryHTTPProxy"));
	if (textEntryHTTPProxy)
	{
		UnicodeString uStr;
		std::string proxy;
		GetStringFromRegistry("", "Proxy", proxy);
		uStr.translate(proxy.c_str());
		GadgetTextEntrySetText(textEntryHTTPProxy, uStr);
	}

	// Firewall Port Override
	GameWindow *textEntryFirewallPortOverride = TheWindowManager->winGetWindowFromId(NULL, NAMEKEY("OptionsMenu.wnd:TextEntryFirewallPortOverride"));
	if (textEntryFirewallPortOverride)
	{
			UnicodeString uStr;
			if (TheGlobalData->m_firewallPortOverride != 0)
			{	AsciiString aStr;
				aStr.format("%d",TheGlobalData->m_firewallPortOverride);
				uStr.translate(aStr);
			}
			GadgetTextEntrySetText(textEntryFirewallPortOverride,uStr);
	}

	// populate anti aliasing modes
	AsciiString selectedAliasingMode = (*pref)["AntiAliasing"];
	GadgetComboBoxReset(comboBoxAntiAliasing);
	AsciiString temp;
	for (Int i=0; i < NUM_ALIASING_MODES; ++i)
	{
		temp.format("GUI:AntiAliasing%d", i);
		str = TheGameText->fetch( temp );
		index = GadgetComboBoxAddEntry(comboBoxAntiAliasing, str, color);
	}
	Int val = atoi(selectedAliasingMode.str());
	if( val < 0 || val > NUM_ALIASING_MODES )
	{
		TheWritableGlobalData->m_antiAliasBoxValue = val = 0;
	}
	GadgetComboBoxSetSelectedPos(comboBoxAntiAliasing, val);

	// the monitor the game is on, and the size it is showing there
	fillMonitorList();
	fillGraphicsAdapterList();
	fillResolutionList( selectedMonitor(), TheDisplay->getWidth(), TheDisplay->getHeight(),
		TheGlobalData->m_windowMode == WINDOW_MODE_WINDOWED );
	fillAudioOutputLists();

	// set the display detail
	GadgetComboBoxReset(comboBoxDetail);
	for (Int entry = ULTRADETAIL; entry < DETAIL; ++entry)
		GadgetComboBoxAddEntry(comboBoxDetail, TheGameText->fetch(TheDetailCaptions[entry]), color);

	//Check if level was never set and default to setting most suitable for system.
	if (TheGameLODManager->getStaticLODLevel() == STATIC_GAME_LOD_UNKNOWN)
		TheGameLODManager->setStaticLODLevel(TheGameLODManager->findStaticLODLevel());

	// An accepted in-match edit saves Custom without rebuilding the active LOD.
	const StaticGameLODLevel selection = pref->getStaticGameDetail() == STATIC_GAME_LOD_CUSTOM
		? STATIC_GAME_LOD_CUSTOM : TheGameLODManager->getStaticLODLevel();
	switch (selection)
	{
	case STATIC_GAME_LOD_LOW:
		GadgetComboBoxSetSelectedPos(comboBoxDetail, LOWDETAIL);
		break;
	case STATIC_GAME_LOD_MEDIUM:
		GadgetComboBoxSetSelectedPos(comboBoxDetail, MEDIUMDETAIL);
		break;
	case STATIC_GAME_LOD_HIGH:
		GadgetComboBoxSetSelectedPos(comboBoxDetail, HIGHDETAIL);
		break;
	case STATIC_GAME_LOD_ULTRA:
		GadgetComboBoxSetSelectedPos(comboBoxDetail, ULTRADETAIL);
		break;
	case STATIC_GAME_LOD_CUSTOM:
		GadgetComboBoxSetSelectedPos(comboBoxDetail, CUSTOMDETAIL);
		break;
	default:
		DEBUG_ASSERTCRASH(FALSE,("Tried to set comboBoxDetail to a value of %d ", TheGameLODManager->getStaticLODLevel()) );
	};

	Int txtFact=TheGameLODManager->getCurrentTextureReduction();

	GadgetSliderSetPosition( sliderTextureResolution, 2-txtFact);

	GadgetCheckBoxSetChecked( check3DShadows, TheGlobalData->m_useShadowVolumes);

	GadgetCheckBoxSetChecked( check2DShadows, TheGlobalData->m_useShadowDecals);

	GadgetCheckBoxSetChecked( checkCloudShadows, TheGlobalData->m_useCloudMap);

	GadgetCheckBoxSetChecked( checkGroundLighting, TheGlobalData->m_useLightMap);

	GadgetCheckBoxSetChecked( checkSmoothWater, TheGlobalData->m_showSoftWaterEdge);

	GadgetCheckBoxSetChecked( checkExtraAnimations, !TheGlobalData->m_useDrawModuleLOD);

	if( checkTreeSway )
		GadgetCheckBoxSetChecked( checkTreeSway, TheGlobalData->m_useTreeSway);

	GadgetCheckBoxSetChecked( checkNoDynamicLod, !TheGlobalData->m_enableDynamicLOD);

	GadgetCheckBoxSetChecked( checkUnlockFps, !TheGlobalData->m_useFpsLimit);

	GadgetCheckBoxSetChecked( checkBuildingOcclusion, TheGlobalData->m_enableBehindBuildingMarkers);

	GadgetCheckBoxSetChecked( checkProps, TheGlobalData->m_useTrees);
	//checkProps->winEnable(false);	//gray out the option for now.

	GadgetSliderSetPosition( sliderParticleCap, TheGlobalData->m_maxParticleCount );

	// Some native/archive layouts omit this legacy selector. Opening Options must not
	// dereference a missing control or change a preference the player cannot edit here.
	if( checkLanguageFilter )
	{
		const AsciiString languageFilter = (*pref)["LanguageFilter"];
		GadgetCheckBoxSetChecked(checkLanguageFilter, languageFilter == "true");
	}

	//set replay camera
	if (pref->saveCameraInReplays())
	{
		GadgetCheckBoxSetChecked( checkSaveCamera, true);
		TheWritableGlobalData->m_saveCameraInReplay = true;
	}
	else
	{
		GadgetCheckBoxSetChecked( checkSaveCamera, false);
		TheWritableGlobalData->m_saveCameraInReplay = false;
	}
	if (pref->useCameraInReplays())
	{
		GadgetCheckBoxSetChecked( checkUseCamera, true);
		TheWritableGlobalData->m_useCameraInReplay = true;
	}
	else
	{
		GadgetCheckBoxSetChecked( checkUseCamera, false);
		TheWritableGlobalData->m_useCameraInReplay = false;
	}

	//set scroll options
	AsciiString test = (*pref)["DrawScrollAnchor"];
	DEBUG_LOG(("DrawScrollAnchor == [%s]\n", test.str()));
	if (test == "Yes" || (test.isEmpty() && TheInGameUI->getDrawRMBScrollAnchor()))
	{
		GadgetCheckBoxSetChecked( checkDrawAnchor, true);
		TheInGameUI->setDrawRMBScrollAnchor(true);
	}
	else
	{
		GadgetCheckBoxSetChecked( checkDrawAnchor, false);
		TheInGameUI->setDrawRMBScrollAnchor(false);
	}
	test = (*pref)["MoveScrollAnchor"];
	DEBUG_LOG(("MoveScrollAnchor == [%s]\n", test.str()));
	if (test == "Yes" || (test.isEmpty() && TheInGameUI->getMoveRMBScrollAnchor()))
	{
		GadgetCheckBoxSetChecked( checkMoveAnchor, true);
		TheInGameUI->setMoveRMBScrollAnchor(true);
	}
	else
	{
		GadgetCheckBoxSetChecked( checkMoveAnchor, false);
		TheInGameUI->setMoveRMBScrollAnchor(false);
	}

//	// Audio Init shiznat
//	GadgetCheckBoxSetChecked(checkAudioHardware, TheAudio->getHardwareAccelerated());
//	GadgetCheckBoxSetChecked(checkAudioSurround, TheAudio->getSpeakerSurround());

	// set the mouse mode
	GadgetCheckBoxSetChecked(checkAlternateMouse, TheGlobalData->alternateMouse());
	GadgetCheckBoxSetChecked(checkRetaliation, TheGlobalData->m_clientRetaliationModeEnabled);
	GadgetCheckBoxSetChecked( checkDoubleClickAttackMove, TheGlobalData->m_doubleClickAttackMove );

	// set scroll speed slider
	Int scrollPos = (Int)(TheGlobalData->m_keyboardScrollFactor*100.0f);
	GadgetSliderSetPosition( sliderScrollSpeed, scrollPos );
	DEBUG_LOG(("Scroll SPeed %d\n", scrollPos));

	// set the send delay check box
	GadgetCheckBoxSetChecked(checkSendDelay, TheGlobalData->m_firewallSendDelay);

 	// set volume sliders

	// set music volume slider
	GadgetSliderSetPosition( sliderMusicVolume, REAL_TO_INT(pref->getMusicVolume()) );

	//set SFX volume slider
	Real maxVolume = MAX( pref->getSoundVolume(), pref->get3DSoundVolume() );
	GadgetSliderSetPosition( sliderSFXVolume, REAL_TO_INT( maxVolume ) );

	//set voice volume slider
	GadgetSliderSetPosition( sliderVoiceVolume, REAL_TO_INT(pref->getSpeechVolume()) );
	
	// set the gamma slider
 	GadgetSliderSetPosition( sliderGamma, REAL_TO_INT(pref->getGammaValue()) );

	//-------------------------------------------------------------------------------------------------
	// the pages, their buttons, and everything the catalog puts on them
	for( Int page = 0; page < OPTIONS_PAGE_COUNT; ++page )
	{
		optionsPage[ page ] = TheWindowManager->winGetWindowFromId(
			NULL, TheNameKeyGenerator->nameToKey( AsciiString( TheOptionsPageNames[ page ] ) ) );
		optionsTabID[ page ] = TheNameKeyGenerator->nameToKey( AsciiString( TheOptionsTabNames[ page ] ) );
		optionsTab[ page ] = TheWindowManager->winGetWindowFromId( NULL, optionsTabID[ page ] );
		AsciiString moreName;
		moreName.format("%sMore", TheOptionsPageNames[page]);
		optionsMorePage[page] = TheWindowManager->winGetWindowFromId(NULL, NAMEKEY(moreName));
		moreName.format("OptionsMenu.wnd:ButtonMore%s", TheOptionsPageNames[page] + strlen("OptionsMenu.wnd:Page"));
		optionsMoreButton[page] = TheWindowManager->winGetWindowFromId(NULL, NAMEKEY(moreName));
		optionsMoreShown[page] = FALSE;
	}

	fillCatalogWidgets();
	OptionsHotkeysInit();
	OptionsModsInit();
	if (GameWindow *cache = TheWindowManager->winGetWindowFromId(NULL, NAMEKEY("OptionsMenu.wnd:ButtonShaderCache"))) {
#if defined(ZH_RENDERER_SDL_VULKAN)
		cache->winEnable((!TheGameLogic->isInGame() || TheGameLogic->isInShellGame()) && !TheGameSpyInfo);
#else
		cache->winHide(TRUE);
#endif
	}
	// Reset last opening's match locks before applying the current context below.
	comboBoxLANIP->winEnable(TRUE);
	if( comboBoxOnlineIP ) comboBoxOnlineIP->winEnable(TRUE);
	checkSendDelay->winEnable(TRUE);
	comboBoxDetail->winEnable(TRUE);
	graphicsQualitySlider()->winEnable(TRUE);
	for( Int control = 0; control < GRAPHICS_DETAIL_CONTROL_COUNT; ++control )
		if( *TheGraphicsDetailControls[control] ) (*TheGraphicsDetailControls[control])->winEnable(TRUE);
	fitOptionsCaptions();
	showOptionsPage( 0 );

	// show menu
	layout->hide( FALSE );

	// the main menu's buttons go while this is up; the backdrop's draw keeps them gone
	// (a layout kept from an earlier open already draws through it)
	GameWindow *backdrop = layout->getFirstWindow();
	if( backdrop->winGetDrawFunc() != drawOptionsPanel )
	{
		optionsPanelDraw = backdrop->winGetDrawFunc();
		backdrop->winSetDrawFunc( drawOptionsPanel );
	}
	hideMainMenuColumns();

	// set keyboard focus to main parent
	AsciiString parentName( "OptionsMenu.wnd:OptionsMenuParent" );
	NameKeyType parentID = TheNameKeyGenerator->nameToKey( parentName );
	GameWindow *parent = TheWindowManager->winGetWindowFromId( NULL, parentID );
	TheWindowManager->winSetFocus( parent );
	
	if( (TheGameLogic->isInGame() && TheGameLogic->getGameMode() != GAME_SHELL) || TheGameSpyInfo )
	{
		// disable controls that you can't change the options for in game
		comboBoxLANIP->winEnable(FALSE);
		if (comboBoxOnlineIP)
			comboBoxOnlineIP->winEnable(FALSE);
		checkSendDelay->winEnable(FALSE);
		buttonFirewallRefresh->winEnable(FALSE);

		if( comboBoxGraphicsAdapter )
			comboBoxGraphicsAdapter->winEnable(FALSE);
		if (comboBoxDetail)
			comboBoxDetail->winEnable(FALSE);
		graphicsQualitySlider()->winEnable(FALSE);

		// and what the detail box decides with it: a preset is picked outside a match, where the
		// shadows and textures it changes can be rebuilt
		for( Int control = 0; control < GRAPHICS_DETAIL_CONTROL_COUNT; ++control )
			if( *TheGraphicsDetailControls[ control ] )
				(*TheGraphicsDetailControls[ control ])->winEnable( FALSE );

		//
		// The resolution list used to be greyed out here too.  It is not any more: changing it in a
		// match rebuilds the menus and the command bar and leaves you looking at the battlefield -
		// see the resolution block in saveOptions.
		//

//		if (checkAudioSurround)
//			checkAudioSurround->winEnable(FALSE);
//
//		if (checkAudioHardware)
//			checkAudioHardware->winEnable(FALSE);
	}

#if !defined(ZH_RENDERER_SDL_GPU)
	// Preserve the existing Windows request-based option policy.
	if( !TheGlobalData->m_direct3D11 )
	{
		// Heat Haze stays: its box sets EA's heat shimmer too, which -d3d9 draws (TheDirect3D11OnlyRows)
		for( Int i = 0; i < ARRAY_SIZE( TheDirect3D11OnlyRows ); ++i )
			findOptionWidget( *findOptionDef( TheDirect3D11OnlyRows[ i ] ) )->winEnable( FALSE );
	}
#endif

#if defined(ZH_RENDERER_SDL_GPU)
	// This existing next-map option has an actual native HDR provider as well.
	// Enabling its widget never changes the saved value or retags already loaded meshes.
	findOptionWidget(*findOptionDef("TeamGlow"))->winEnable(RenderTeamGlow::Available());
	findOptionWidget(*findOptionDef("WaterFoam"))->winEnable(RenderWaterFoam::Available());
	static const char *const worldEffects[] = { "GroundMarks", "WaterSplashes", "StructureCollapse" };
	for( Int i = 0; i < (Int)( sizeof( worldEffects ) / sizeof( worldEffects[ 0 ] ) ); ++i )
		findOptionWidget( *findOptionDef( worldEffects[ i ] ) )->winEnable( RenderEffects::WorldEffectsAvailable() );
	findOptionWidget(*findOptionDef("Firelight"))->winEnable(TheDisplay && TheDisplay->supportsPerPixelLighting());
	findOptionWidget(*findOptionDef("HemiAmbient"))->winEnable(TheDisplay && TheDisplay->supportsHemisphericAmbient());
#endif
#if defined(ZH_RENDERER_SDL_VULKAN)
	// These game-side producers accompany the Vulkan environment provider.
	findOptionWidget(*findOptionDef("TerrainRelief"))->winEnable(
		TheDisplay && TheDisplay->supportsRendererFeature(RendererFeature::TerrainRelief));
	findOptionWidget(*findOptionDef("Atmosphere"))->winEnable(RenderPost::EnvironmentAvailable());
	findOptionWidget(*findOptionDef("Weather"))->winEnable(RenderPost::EnvironmentAvailable());
	findOptionWidget(*findOptionDef("MapLight"))->winEnable(RenderPost::EnvironmentAvailable());
#endif
	// The display owns Battle Marks capability on every renderer, including the Windows paths.
	if( GameWindow *marks = findOptionWidget( *findOptionDef( "GroundMarks" ) ) )
		marks->winEnable( TheDisplay && TheDisplay->supportsBattleMarks() );

	// Capture permanent locks after every renderer capability and in-match check.
	buildOptionsLocks();
	refreshOptionsDependencies();

	// A preset is its own step on the quality slider, whatever step Options.ini kept from a Custom mix,
	// as long as the boxes show that step.  An Options.ini from before the slider can hold a preset
	// with boxes ticked by hand beside it, and then the page is the Custom mix it really is.  Run after
	// the greying above, which decides what the slider sets. Locked controls can omit preset rows.
	updateGraphicsQualityLimits();
	Int detailIndex = CUSTOMDETAIL;
	GadgetComboBoxGetSelectedPos( comboBoxDetail, &detailIndex );
	resolutionPresetStep = -1;
	if( detailIndex != CUSTOMDETAIL )
	{
		const Int step = TheGraphicsQualityAnchors[ detailLevel( detailIndex ) ];
		const Bool matches = graphicsQualityStepShown( step );
		if( matches ) trackResolutionPreset(detailIndex);
		if( !comboBoxDetail->winGetEnabled() || matches )
			GadgetSliderSetPosition( graphicsQualitySlider(), step );
		else
			GadgetComboBoxSetSelectedPos( comboBoxDetail, CUSTOMDETAIL );
	}
	updateSliderReadouts();
	updateDetailNote();


	// borderless owns the resolution; the list is grey while it is picked
	updateResolutionEnabled();
	updateResolutionNote();

    optionsModalRoot = layout->getFirstWindow();
    TheWindowManager->winSetModal(optionsModalRoot);
	ignoreSelected = FALSE;
}  // end OptionsMenuInit

//-------------------------------------------------------------------------------------------------
/** options menu shutdown method */
//-------------------------------------------------------------------------------------------------
void OptionsMenuShutdown( WindowLayout *layout, void *userData )
{
#if defined(ZH_RENDERER_SDL_VULKAN)
	if (shaderBuild.window) TheWindowManager->winDestroy(shaderBuild.window);
	cancelShaderBuild();
#endif
	OptionsModsClose();
    releaseOptionsInput();
/* moved into the back button stuff
	if (pref)
	{
		pref->write();
		delete pref;
		pref = NULL;
	}

	comboBoxIP = NULL;

	// hide menu
	layout->hide( TRUE );

	// our shutdown is complete
	TheShell->shutdownComplete( layout );
*/

}  // end OptionsMenuShutdown

//-------------------------------------------------------------------------------------------------
/** options menu update method */
//-------------------------------------------------------------------------------------------------
void OptionsMenuUpdate( WindowLayout *layout, void *userData )
{
	OptionsModsUpdate();
#if defined(ZH_RENDERER_SDL_VULKAN)
	updateShaderCache();
#endif

}  // end OptionsMenuUpdate

//-------------------------------------------------------------------------------------------------
/** Options menu input callback */
//-------------------------------------------------------------------------------------------------
WindowMsgHandledType OptionsMenuInput( GameWindow *window, UnsignedInt msg,
																			 WindowMsgData mData1, WindowMsgData mData2 )
{

	switch( msg ) 
	{

		// --------------------------------------------------------------------------------------------
		case GWM_CHAR:
		{
			UnsignedByte key = mData1;
			UnsignedByte state = mData2;

			// the Hotkeys page waiting for a key takes every key, Esc included
			if( OptionsHotkeysKey( key, (Int)mData2 ) )
				return MSG_HANDLED;

			switch( key )
			{

				// ----------------------------------------------------------------------------------------
				case KEY_ESC:
				{
					
					//
					// send a simulated selected event to the parent window of the
					// back/exit button
					//
					if( BitTest( state, KEY_STATE_UP ) )
					{
						AsciiString buttonName( "OptionsMenu.wnd:ButtonBack" );
						NameKeyType buttonID = TheNameKeyGenerator->nameToKey( buttonName );
						GameWindow *button = TheWindowManager->winGetWindowFromId( window, buttonID );

						TheWindowManager->winSendSystemMsg( window, GBM_SELECTED, 
																								(WindowMsgData)button, buttonID );

					}  // end if

					// don't let key fall through anywhere else
					return MSG_HANDLED;

				}  // end escape

			}  // end switch( key )

		}  // end char

	}  // end switch( msg )

	return MSG_IGNORED;

}  // end OptionsMenuInput

//-------------------------------------------------------------------------------------------------
/** options menu window system callback */
//-------------------------------------------------------------------------------------------------
WindowMsgHandledType OptionsMenuSystem( GameWindow *window, UnsignedInt msg, 
																				WindowMsgData mData1, WindowMsgData mData2 )
{
	static NameKeyType buttonBack = NAMEKEY_INVALID;
	static NameKeyType buttonDefaults = NAMEKEY_INVALID;
	static NameKeyType buttonAccept = NAMEKEY_INVALID;
	static NameKeyType buttonReplayMenu = NAMEKEY_INVALID;

	switch( msg ) 
	{

		// --------------------------------------------------------------------------------------------
		case GWM_CREATE:
		{

			// get ids for our children controls
			buttonBack = TheNameKeyGenerator->nameToKey( AsciiString("OptionsMenu.wnd:ButtonBack") );
			buttonDefaults = TheNameKeyGenerator->nameToKey( AsciiString("OptionsMenu.wnd:ButtonDefaults") );
			buttonAccept = TheNameKeyGenerator->nameToKey( AsciiString("OptionsMenu.wnd:ButtonAccept") );

			break;

		}  // end create

		//---------------------------------------------------------------------------------------------
		case GWM_DESTROY:
		{

			break;

		}  // end case

		// --------------------------------------------------------------------------------------------
		case GWM_INPUT_FOCUS:
		{

			// if we're givin the opportunity to take the keyboard focus we must say we want it
			if( mData1 == TRUE )
				*(Bool *)mData2 = TRUE;

			return MSG_HANDLED;

		}  // end input

		//---------------------------------------------------------------------------------------------
		case GCM_SELECTED:
			{
				if(ignoreSelected)
					break;
				GameWindow *control = (GameWindow *)mData1;
				Int controlID = control->winGetWindowId();
				if( OptionsModsHandle( msg, control, mData2 ) || OptionsHotkeysSystem( msg, control, mData2 ) )
					break;

				if (controlID == comboBoxDetailID)
				{
					pendingModernUltra = FALSE;
					Int index = CUSTOMDETAIL;
					GadgetComboBoxGetSelectedPos( comboBoxDetail, &index );
					showDetailPreset( index );
					updateDetailNote();
				}
				else if( controlID == comboBoxMonitorID )
				{
					// another monitor offers other sizes; keep the picked one where it has it
					Int index = -1;
					GadgetComboBoxGetSelectedPos( comboBoxResolution, &index );
					const Bool picked = ( index >= 0 && index < menuModeCount );
					fillResolutionList( selectedMonitor(),
															picked ? menuModes[ index ].width : TheDisplay->getWidth(),
															picked ? menuModes[ index ].height : TheDisplay->getHeight() );
				}
				else if( isGraphicsQualityControl( control ) )
				{
					markDetailCustom();
				}

				if( controlID == comboBoxMonitorID || controlID == comboBoxResolutionID ||
					control == findOptionWidget(*findOptionDef("WindowMode")) )
					updateResolutionSampling();

				// picking borderless greys the resolution list out, the other two hand it back
				updateResolutionEnabled();
				updateResolutionNote();
				updateRenderScaleNote();
				updateHudScaleLabel();
				// a choice another row waits on: window mode, water style
				refreshOptionsDependencies();
			break;
		}

		//---------------------------------------------------------------------------------------------
		case GLM_SELECTED:
		case GLM_DOUBLE_CLICKED:
		{
			if (!ignoreSelected && OptionsModsHandle(msg, (GameWindow *)mData1, mData2)) return MSG_HANDLED;
			if( ignoreSelected || !OptionsHotkeysSystem( msg, (GameWindow *)mData1, mData2 ) )
				return MSG_IGNORED;
			break;
		}

		//---------------------------------------------------------------------------------------------
		case GSM_SLIDER_TRACK:
		case GSM_SLIDER_DONE:
		{
			if( ignoreSelected )
				break;

			updateSliderReadouts();
			// the quality slider sets the controls rather than being one of them, so it never makes Custom itself
			if( (GameWindow *)mData1 == graphicsQualitySlider() )
				showGraphicsQualityStep( GadgetSliderGetPosition( (GameWindow *)mData1 ) );
			else if( isGraphicsDetailControl( (GameWindow *)mData1 ) || isGraphicsQualityControl( (GameWindow *)mData1 ) )
				markDetailCustom();
			break;
		}

		//---------------------------------------------------------------------------------------------
		case GBM_SELECTED:
		{
			if(ignoreSelected)
				break;
			GameWindow *control = (GameWindow *)mData1;
			Int controlID = control->winGetWindowId();

#if defined(ZH_RENDERER_SDL_VULKAN)
			if (controlID == NAMEKEY("OptionsMenu.wnd:ButtonShaderCache") && control->winGetEnabled()) {
				openShaderCache();
				return MSG_HANDLED;
			}
#endif
			for( Int page = 0; page < OPTIONS_PAGE_COUNT; ++page )
				if( controlID == optionsTabID[ page ] )
				{
					showOptionsPage( page );
					return MSG_HANDLED;
				}
			for( Int page = 0; page < OPTIONS_PAGE_COUNT; ++page )
				if( control == optionsMoreButton[page] && optionsMorePage[page] )
				{
					optionsMoreShown[page] = !optionsMoreShown[page];
					showOptionsPage(page);
					return MSG_HANDLED;
				}
			if( OptionsModsHandle(msg, control, mData2) || OptionsHotkeysSystem( msg, control, mData2 ) )
				return MSG_HANDLED;
			// a box another row waits on: Cast Shadows, Legacy Sound
			if( BitTest( control->winGetStyle(), GWS_CHECK_BOX ) )
				refreshOptionsDependencies();

			if( controlID == buttonBack )
			{
				OptionsHotkeysClose();
				cancelFirewallRefresh();
				// go back one screen
				//TheShell->pop();
				if (pref)
				{
					delete pref;
					pref = NULL;
				}

				comboBoxLANIP = NULL;
				comboBoxOnlineIP = NULL;

				if(GameSpyIsOverlayOpen(GSOVERLAY_OPTIONS))
					GameSpyCloseOverlay(GSOVERLAY_OPTIONS);
				else
				{
					DestroyOptionsLayout();
				}

			}  // end if
			else if (controlID == buttonAccept )
			{
				if (!OptionsModsAccept()) return MSG_HANDLED;
				saveOptions();
				// Hotkeys.ini, and every key read again from it
				OptionsHotkeysSave();

				// the command bar rebuilds its grid letters on its next update
				if( TheControlBar )
					TheControlBar->markUIDirty();

				if (pref)
				{
					if( !pref->write() )
						restartNotice.take(); // don't report an unsuccessful save
					delete pref;
					pref = NULL;
				}

				comboBoxLANIP = NULL;
				comboBoxOnlineIP = NULL;
				
				if(!TheGameLogic->isInGame() || TheGameLogic->isInShellGame())
					destroyQuitMenu(); // if we're in a game, the change res then enter the same kind of game, we nee the quit menu to be gone.


				if(GameSpyIsOverlayOpen(GSOVERLAY_OPTIONS))
				{
					GameSpyCloseOverlay(GSOVERLAY_OPTIONS);
					applyPendingShellRebuild();
					ShowOptionsRestartNotice();
				}
				else
				{
					DestroyOptionsLayout();
					applyPendingShellRebuild();
					if (dispChanged)
					{
						DoResolutionDialog();
					}
					else
						ShowOptionsRestartNotice();
				}

			}
			else if (controlID == buttonDefaults )
			{
				OptionsModsDefaults();
				setDefaults();
				showClassicDefaults();
			}
#if defined(__linux__) || defined(ZH_RENDERER_SDL_VULKAN)
            else if (controlID == NAMEKEY("OptionsMenu.wnd:CheckUseHardwareRayTracing"))
            {
                if (validateHardwareRayTracingChoice(control,TRUE)) markDetailCustom();
            }
#endif
			else if( control == classicGraphicsCheckBox() )
			{
				showClassicGraphicsChoice();
			}
			else if( isGraphicsDetailControl( control ) || isGraphicsQualityControl( control ) )
			{
				markDetailCustom();
			}
			else if (controlID == buttonFirewallRefreshID)
			{
				// Keep the native refresh action immediate: the next online sign-in will detect
				// NAT again. Accept persists it; Cancel restores the previous detection state.
				if( !pendingFirewallRefresh )
					firewallBehaviorBeforeRefresh = TheGlobalData->m_firewallBehavior;
				TheWritableGlobalData->m_firewallBehavior = FirewallHelperClass::FIREWALL_TYPE_UNKNOWN;
				pendingFirewallRefresh = TRUE;
				buttonFirewallRefresh->winEnable( FALSE );
			}
			break;

		}  // end selected

		default:
			return MSG_IGNORED;

	}  // end switch

	return MSG_HANDLED;

}  // end OptionsMenuSystem
