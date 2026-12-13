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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: MapSelectMenu.cpp ////////////////////////////////////////////////////////////////////////
// Author: Colin Day, October 2001
// Description: MapSelect menu window callbacks
///////////////////////////////////////////////////////////////////////////////////////////////////

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file int the GameEngine

#include "Common/GameEngine.h"
#include "Common/file.h"
#include "Common/FileSystem.h"
#include "Common/MessageStream.h"
#include "Common/RandomValue.h"
#include "Common/UserPreferences.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/ScriptEngine.h"
#include "GameClient/AnimateWindowManager.h"
#include "GameClient/CampaignManager.h"
#include "GameClient/WindowLayout.h"
#include "GameClient/Gadget.h"
#include "GameClient/Shell.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GadgetRadioButton.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/MapUtil.h"
#include "GameClient/MessageBox.h"
#include "GameClient/SinglePlayerParts.h"
#include "Lib/WideCharFns.h"
#ifdef _WIN32
#include "winsteam.h"
#include <shellapi.h>
#else
#include <SDL3/SDL.h>
#endif

// Menu state //////////////////////////////////////////////////////////////////////////////////////
static NameKeyType radioButtonSystemMapsID = NAMEKEY_INVALID;
static NameKeyType radioButtonUserMapsID = NAMEKEY_INVALID;
static GameWindow *mapList = NULL;

static Bool showSoloMaps = true;
static Bool isShuttingDown = false;
static Bool startGame = false;
static Bool buttonPushed = false;
static GameDifficulty s_AIDiff = DIFFICULTY_NORMAL;
// The same installed layout also serves the internal Load Map shortcut.
// Only Solo Play asks for a user-only list, independent of UseSystemMapDir.
static Bool customMissionMode = FALSE;
static GameWindow *missionParent = NULL;
static GameWindow *startButton = NULL;
static GameWindow *difficulty[3] = {};
static MenuBox::TextPool missionText;
static std::vector<UnicodeString> descriptionLines;
static Image *preview = NULL;
static Real mapWidth = 0, mapHeight = 0;
static Bool filling = FALSE;
static AsciiString chosenMap;

void OpenMapSelectMenu(Bool customMissions)
{
	// The shell runs init again after the score screen and may even rebuild
	// the layout if the player changed the menu skin during the mission.
	customMissionMode = customMissions;
	s_AIDiff = DIFFICULTY_NORMAL;
	chosenMap.clear();
	TheShell->push("Menus/MapSelectMenu.wnd");
}

static AsciiString selectedMap()
{
	Int row = -1;
	if (mapList) GadgetListBoxGetSelected(mapList, &row);
	if (row < 0 || row >= GadgetListBoxGetNumEntries(mapList)) return AsciiString::TheEmptyString;
	const char *path = static_cast<const char *>(GadgetListBoxGetItemData(mapList, row));
	return path ? AsciiString(path) : AsciiString::TheEmptyString;
}

static UnicodeString missionDescription(const AsciiString &map)
{
	std::string text = TheFileSystem->steamMaps.description(map.str());
	if (text.empty())
	{
		std::string path = map.str();
		path.resize(path.find_last_of("/\\") + 1);
		path += "readme.txt";
		if (File *file = TheFileSystem->openFile(path.c_str(), File::READ | File::BINARY))
		{
			char bytes[2048];
			const Int n = file->read(bytes, sizeof(bytes));
			file->close();
			if (n > 0) text.assign(bytes, n);
		}
	}
	// The summary is plain text from the map's author, never a format string.
	if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
	for (char &c : text)
		if (static_cast<unsigned char>(c) < 32) c = ' ';
	WideChar words[2049] = {};
	WideCharFromUtf8(text.c_str(), words, ARRAY_SIZE(words));
	return UnicodeString(words);
}

static void updateMissionSelection()
{
	const AsciiString map = selectedMap();
	const MapMetaData *md = !map.isEmpty() && TheMapCache ? TheMapCache->findMap(map) : NULL;
	const Bool valid = md && !md->m_isMultiplayer && !md->m_isOfficial;
	if (startButton) startButton->winEnable(valid);
	if (mapList) mapList->winHide(GadgetListBoxGetNumEntries(mapList) == 0);
	for (auto *radio : difficulty)
		if (radio) radio->winEnable(valid);
	preview = valid ? getMapPreviewImage(map) : NULL;
	mapWidth = valid ? md->m_extent.width() : 0;
	mapHeight = valid ? md->m_extent.height() : 0;
	// Wrap once per selection. Workshop descriptions can be much longer
	// than the five lines below the preview.
	descriptionLines.clear();
	if (valid)
	{
		UIStyle::wrapLines(missionDescription(map), UIStyle::boardX(1674) - UIStyle::boardX(1110),
			SinglePlayerParts::measureLetters, UIStyle::menuFont(19), descriptionLines);
		if (descriptionLines.size() > 5)
		{
			descriptionLines.resize(5);
			descriptionLines.back().concat(u"...");
		}
	}
}

// The list owns no paths. Release its borrowed cache keys before a refresh
// can remove a local map or an unsubscribed Workshop item.
static void refreshMissions(const AsciiString &keep)
{
	filling = TRUE;
	if (mapList) GadgetListBoxReset(mapList);
	if (TheMapCache && mapList)
	{
		TheMapCache->updateCache();
		populateMapListboxNoReset(mapList, FALSE, FALSE, keep);
	}
	filling = FALSE;
	updateMissionSelection();
}

static Bool openMissionsFolder()
{
	if (!TheMapCache || TheGlobalData->getPath_UserData().isEmpty()) return FALSE;
	const AsciiString maps = TheMapCache->getUserMapDir();
	TheFileSystem->createDirectory(maps);
#ifdef _WIN32
	const std::wstring path = WinSteam::nativePath(maps.str());
	const DWORD attributes = GetFileAttributesW(path.c_str());
	if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) return FALSE;
	return (INT_PTR)ShellExecuteW(NULL, L"open", path.c_str(), NULL, NULL, SW_SHOWNORMAL) > 32;
#else
	std::string path = maps.str();
	for (char &c : path)
		if (c == '\\') c = '/';
	SDL_PathInfo info;
	if (!SDL_GetPathInfo(path.c_str(), &info) || info.type != SDL_PATHTYPE_DIRECTORY) return FALSE;
	// Open only the active profile's directory. Escape URI delimiters and
	// non-ASCII bytes, including spaces in the default user data path.
	std::string uri = "file://";
	static const char hex[] = "0123456789ABCDEF";
	for (const unsigned char c : path)
	{
		if (c == '/' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
			(c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') uri += c;
		else { uri += '%'; uri += hex[c >> 4]; uri += hex[c & 15]; }
	}
	return SDL_OpenURL(uri.c_str());
#endif
}

static void drawCustomMissions(GameWindow *, WinInstanceData *)
{
	using namespace UIStyle;
	namespace SP = SinglePlayerParts;
	missionText.begin();
	const IRegion2D frame = boardRect(192, 76, 1728, 1004);
	glass(frame, 204);
	litEdge(frame, menuColor(FRAME));
	const Int left = boardX(246), right = boardX(1674);
	MenuBox::words(missionText.get(TheGameText->fetch("GUI:CustomMission")), titleFont(18),
		left, boardY(148), menuColor(ACTIVE));
	rule(left, boardY(196), right - left);
	if (mapList->winIsHidden())
	{
		SP::wordsKey(missionText, "GUI:NoCustomMissions", 28, TRUE, left, boardY(380), INK, right - left);
		SP::wrapped(missionText, TheGameText->fetch("GUI:CustomMissionHelp"), 22, left, boardY(426),
			right - left, 4, INK, SP::px(34));
	}
	else if (startButton->winGetEnabled())
	{
		const auto shape = SinglePlayerLayout::fitShape(MenuBox::region(1110, 226, 1674, 622), mapWidth, mapHeight);
		const auto picture = MenuBox::onBoard(shape);
		MenuBox::fill(picture, GROUND);
		SP::framed(preview, picture, FALSE);
		if (!preview)
			SP::capitalsKey("GUI:SPNoPreview", boardX(1392), boardY(424), menuColor(MUTED), MenuBox::CENTRE);
		Int middle = boardY(655);
		for (const auto &line : descriptionLines)
		{
			SP::words(missionText, line, 19, FALSE, boardX(1110), middle, INK, right - boardX(1110),
				MenuBox::LEFT, TRUE);
			middle += SP::px(26);
		}
	}
	const Int y = boardY(820);
	SP::wordsKey(missionText, "GUI:SelectDifficulty", 22, TRUE, left, y, INK, boardX(645) - left);
	rule(left, boardY(872), right - left);
}

static void drawDifficulty(GameWindow *window, WinInstanceData *data)
{
	const auto box = MenuBox::windowRect(window);
	if (!window->winGetEnabled())
		UIStyle::menuKey(box, data->getTextDisplayString(), UIStyle::KEY_DISABLED, FALSE);
	else
		UIStyle::menuTab(box, data->getTextDisplayString(), BitTest(data->getState(), WIN_STATE_SELECTED),
			BitTest(data->getState(), WIN_STATE_HILITED));
}

static void setupMissionBrowser(GameWindow *parent, GameWindow *back)
{
	missionParent = parent;
	GameWindow *panel = mapList->winGetParent();
	// The patched layout groups the controls on SubParent. The earlier
	// debug picker puts them on the root and also has system/network filters.
	if (panel != parent)
	{
		panel->winSetPosition(0, 0);
		panel->winSetSize(TheDisplay->getWidth(), TheDisplay->getHeight());
		panel->winSetDrawFunc([](GameWindow *, WinInstanceData *) {});
	}
	parent->winClearStatus(WIN_STATUS_SEE_THRU | WIN_STATUS_BORDER);
	parent->winSetDrawFunc(drawCustomMissions);
	const char *names[] = {"MapSelectMenu.wnd:RadioButtonEasyAI", "MapSelectMenu.wnd:RadioButtonMediumAI",
		"MapSelectMenu.wnd:RadioButtonHardAI"};
	const char *labels[] = {"GUI:Easy", "GUI:Medium", "GUI:Hard"};
	for (Int i = 0; i < 3; ++i)
	{
		difficulty[i] = TheWindowManager->winGetWindowFromId(parent, NAMEKEY(names[i]));
		if (!difficulty[i]) continue;
		MenuBox::place(difficulty[i], MenuBox::region(700 + 336*i, 794, 1002 + 336*i, 846));
		difficulty[i]->winSetDrawFunc(drawDifficulty);
		GadgetRadioSetText(difficulty[i], UIStyle::capitals(TheGameText->fetch(labels[i])));
	}
	for (GameWindow *w = panel->winGetChild(); w; w = w->winGetNext())
		if (w != mapList && w != startButton && w != back &&
			w != difficulty[0] && w != difficulty[1] && w != difficulty[2]) w->winHide(TRUE);

	GameWindow *folder = UIStyle::makeButton(panel, back, 0, 0, 1, 1,
		"GUI:OpenMissionsFolder", "MapSelectMenu.wnd:ButtonOpenFolder");
	GameWindow *refresh = UIStyle::makeButton(panel, back, 0, 0, 1, 1,
		"GUI:RefreshMissions", "MapSelectMenu.wnd:ButtonRefresh");
	MenuBox::place(mapList, MenuBox::region(246, 226, 1062, 772));
	MenuBox::place(folder, MenuBox::region(246, 906, 650, 968));
	MenuBox::place(refresh, MenuBox::region(674, 906, 908, 968));
	MenuBox::place(back, MenuBox::region(1124, 906, 1358, 968));
	MenuBox::place(startButton, MenuBox::region(1382, 906, 1674, 968));
	SinglePlayerParts::key(folder, "GUI:OpenMissionsFolder", FALSE);
	SinglePlayerParts::key(refresh, "GUI:RefreshMissions", FALSE);
	SinglePlayerParts::key(back, "GUI:Back", FALSE);
	SinglePlayerParts::key(startButton, "GUI:StartCustomMission", TRUE);
	UIStyle::setMenuListBox(mapList);
	mapList->winSetFont(UIStyle::menuFont(22));
	// Older pickers let a second click deselect the current row.
	if (auto *list = static_cast<ListboxData *>(mapList->winGetUserData()))
		list->forceSelect = TRUE;
}

static void setupGameStart(AsciiString mapName)
{
	if (mapName.isEmpty() || buttonPushed) return;
	if (missionParent)
	{
		// A subscription or local file may have gone away since selection.
		// Never silently start the next row if the chosen map disappeared.
		refreshMissions(mapName);
		if (!startButton || !startButton->winGetEnabled() || selectedMap() != mapName) return;
	}
	buttonPushed = true;
	startGame = true;
	chosenMap = mapName;
	TheShell->reverseAnimatewindow();
}

static void doGameStart( void )
{
	startGame = false;

	if (TheGameLogic->isInGame())
		TheGameLogic->clearGameData();
	if (customMissionMode && TheCampaignManager)
	{
		TheCampaignManager->setCampaign(AsciiString::TheEmptyString);
		TheCampaignManager->setGameDifficulty(s_AIDiff);
	}
	TheWritableGlobalData->m_pendingFile = chosenMap;
	// send a message to the logic for a new game
	GameMessage *msg = TheMessageStream->appendMessage( GameMessage::MSG_NEW_GAME );
	msg->appendIntegerArgument(GAME_SINGLE_PLAYER);
	msg->appendIntegerArgument(s_AIDiff);
	msg->appendIntegerArgument(0);
	GameEngine_appendNewGameRates( msg, TheGlobalData->m_missionGameSpeedPercent );

	InitRandom(0);

	isShuttingDown = true;
}


//-------------------------------------------------------------------------------------------------
/** This is called when a shutdown is complete for this menu */
//-------------------------------------------------------------------------------------------------
static void shutdownComplete( WindowLayout *layout )
{

	isShuttingDown = false;

	// hide the layout
	layout->hide( TRUE );

	// our shutdown is complete
	TheShell->shutdownComplete( layout );

}  // end if

void MapSelectMenuInit(WindowLayout *layout, void *userData)
{
	showSoloMaps = true;
	buttonPushed = isShuttingDown = startGame = false;
	TheShell->showShellMap(TRUE);
	layout->hide(FALSE);

	GameWindow *parent = layout->getFirstWindow();
	auto find = [parent](const char *name) {
		return TheWindowManager->winGetWindowFromId(parent, NAMEKEY(name));
	};
	mapList = find("MapSelectMenu.wnd:ListboxMap");
	startButton = find("MapSelectMenu.wnd:ButtonOK");
	GameWindow *back = find("MapSelectMenu.wnd:ButtonBack");
	if (customMissionMode)
	{
		if (!mapList || !mapList->winGetParent() || !startButton || !back)
		{
			// A mod may replace the picker with an incomplete layout.
			if (startButton) startButton->winEnable(FALSE);
			TheWindowManager->winSetFocus(parent);
			return;
		}
		if (missionParent != parent) setupMissionBrowser(parent, back);
		refreshMissions(chosenMap);
	}
	else
	{
		// Keep the internal Load Map screen's directory and map-type switches.
		OptionPreferences pref;
		const Bool system = pref.usesSystemMapDir();
		radioButtonSystemMapsID = NAMEKEY("MapSelectMenu.wnd:RadioButtonSystemMaps");
		radioButtonUserMapsID = NAMEKEY("MapSelectMenu.wnd:RadioButtonUserMaps");
		if (mapList && TheMapCache)
		{
			TheMapCache->updateCache();
			populateMapListbox(mapList, system, FALSE);
		}
		GadgetRadioSetSelection(find(system ? "MapSelectMenu.wnd:RadioButtonSystemMaps" :
			"MapSelectMenu.wnd:RadioButtonUserMaps"), FALSE);
		if (back) TheShell->registerWithAnimateManager(back, WIN_ANIMATION_SLIDE_RIGHT, TRUE, 0);
		if (startButton) TheShell->registerWithAnimateManager(startButton, WIN_ANIMATION_SLIDE_LEFT, TRUE, 0);
		if (TheScriptEngine) s_AIDiff = TheScriptEngine->getGlobalDifficulty();
	}
	GadgetRadioSetSelection(find(s_AIDiff == DIFFICULTY_EASY ? "MapSelectMenu.wnd:RadioButtonEasyAI" :
		s_AIDiff == DIFFICULTY_HARD ? "MapSelectMenu.wnd:RadioButtonHardAI" : "MapSelectMenu.wnd:RadioButtonMediumAI"), FALSE);
	TheWindowManager->winSetFocus(missionParent && !mapList->winIsHidden() ? mapList : parent);
}

//-------------------------------------------------------------------------------------------------
/** MapSelect menu shutdown method */
//-------------------------------------------------------------------------------------------------
void MapSelectMenuShutdown( WindowLayout *layout, void *userData )
{
	if (!startGame)
		isShuttingDown = true;

	// if we are shutting down for an immediate pop, skip the animations
	Bool popImmediate = *(Bool *)userData;
	if( popImmediate )
	{

		shutdownComplete( layout );
		return;

	}  //end if

	if (!startGame)
		TheShell->reverseAnimatewindow();

}  // end MapSelectMenuShutdown

//-------------------------------------------------------------------------------------------------
/** MapSelect menu update method */
//-------------------------------------------------------------------------------------------------
void MapSelectMenuUpdate( WindowLayout *layout, void *userData )
{

	if (startGame && TheShell->isAnimFinished())
		doGameStart();

	// We'll only be successful if we've requested to 
	if(isShuttingDown && TheShell->isAnimFinished())
		shutdownComplete(layout);


}  // end MapSelectMenuUpdate

//-------------------------------------------------------------------------------------------------
/** Map select menu input callback */
//-------------------------------------------------------------------------------------------------
WindowMsgHandledType MapSelectMenuInput(GameWindow *window, UnsignedInt msg,
	WindowMsgData mData1, WindowMsgData mData2)
{
	if (msg != GWM_CHAR || buttonPushed || (mData1 != KEY_ESC && mData1 != KEY_ENTER))
		return MSG_IGNORED;
	if (BitTest((UnsignedInt)mData2, KEY_STATE_UP))
	{
		if (mData1 == KEY_ESC)
		{
			buttonPushed = true;
			TheShell->pop();
		}
		else if (startButton && startButton->winGetEnabled())
			setupGameStart(selectedMap());
	}
	return MSG_HANDLED;
}

WindowMsgHandledType MapSelectMenuSystem(GameWindow *window, UnsignedInt msg,
	WindowMsgData mData1, WindowMsgData mData2)
{
	switch (msg)
	{
	case GWM_DESTROY:
		chosenMap.clear();
		if (window == missionParent)
		{
			missionParent = NULL;
			mapList = startButton = NULL;
			preview = NULL;
			descriptionLines.clear();
			missionText.clear();
		}
		break;
	case GWM_INPUT_FOCUS:
		if (mData1) *(Bool *)mData2 = TRUE;
		break;
	case GLM_SELECTED:
		if (missionParent && !filling && (GameWindow *)mData1 == mapList)
			updateMissionSelection();
		break;
	case GLM_DOUBLE_CLICKED:
		if (!buttonPushed && !filling && mapList && (GameWindow *)mData1 == mapList &&
			(Int)mData2 >= 0 && (Int)mData2 < GadgetListBoxGetNumEntries(mapList))
		{
			GadgetListBoxSetSelected(mapList, (Int)mData2);
			setupGameStart(selectedMap());
		}
		break;
	case GBM_SELECTED:
	{
		if (buttonPushed || filling || !mData1) break;
		const Int id = ((GameWindow *)mData1)->winGetWindowId();
		if (id == NAMEKEY("MapSelectMenu.wnd:ButtonBack"))
		{
			buttonPushed = true;
			TheShell->pop();
		}
		else if (id == NAMEKEY("MapSelectMenu.wnd:ButtonOK"))
			setupGameStart(selectedMap());
		else if (id == NAMEKEY("MapSelectMenu.wnd:RadioButtonEasyAI"))
			s_AIDiff = DIFFICULTY_EASY;
		else if (id == NAMEKEY("MapSelectMenu.wnd:RadioButtonMediumAI"))
			s_AIDiff = DIFFICULTY_NORMAL;
		else if (id == NAMEKEY("MapSelectMenu.wnd:RadioButtonHardAI"))
			s_AIDiff = DIFFICULTY_HARD;
		else if (missionParent)
		{
			if (id == NAMEKEY("MapSelectMenu.wnd:ButtonRefresh"))
			{
				refreshMissions(selectedMap());
				TheWindowManager->winSetFocus(mapList->winIsHidden() ? missionParent : mapList);
			}
			else if (id == NAMEKEY("MapSelectMenu.wnd:ButtonOpenFolder") && !openMissionsFolder())
				MessageBoxOk(TheGameText->fetch("GUI:CustomMission"), TheGameText->fetch("GUI:MissionsFolderError"), NULL);
		}
		else if (id == NAMEKEY("MapSelectMenu.wnd:ButtonSinglePlayer") ||
			id == NAMEKEY("MapSelectMenu.wnd:ButtonMultiplayer"))
		{
			showSoloMaps = id == NAMEKEY("MapSelectMenu.wnd:ButtonSinglePlayer");
			OptionPreferences pref;
			populateMapListbox(mapList, pref.usesSystemMapDir(), !showSoloMaps);
		}
		else if (id == radioButtonSystemMapsID || id == radioButtonUserMapsID)
		{
			const Bool system = id == radioButtonSystemMapsID;
			if (TheMapCache) TheMapCache->updateCache();
			populateMapListbox(mapList, system, !showSoloMaps);
			OptionPreferences pref;
			pref["UseSystemMapDir"] = system ? "yes" : "no";
			pref.write();
		}
		break;
	}
	default:
		return MSG_IGNORED;
	}
	return MSG_HANDLED;
}
