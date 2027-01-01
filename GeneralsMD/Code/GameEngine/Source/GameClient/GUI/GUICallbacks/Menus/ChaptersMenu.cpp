// SPDX-License-Identifier: GPL-3.0-or-later
// Optional story browser for layouts that bind buttons in Campaign.ini.
#include "PreRTS.h"
#include "Common/FileSystem.h"
#include "Common/GlobalData.h"
#include "Common/PlayerTemplate.h"
#include "Common/UserPreferences.h"
#include "GameClient/CampaignManager.h"
#include "GameClient/ChallengeGenerals.h"
#include "GameClient/Display.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GadgetRadioButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GameFont.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/MapUtil.h"
#include "GameClient/Shell.h"
#include "GameClient/UIStyle.h"
#include "GameClient/WindowLayout.h"
#include "GameLogic/GameLogic.h"
#include <algorithm>
#include <climits>

namespace {
GameWindow *parent, *list, *start;
Campaign *current;
std::vector<Mission *> rows;
GameDifficulty difficulty;
Bool filling, starting, leaving;
const char *const difficultyButtons[] = {"RadioButtonEasyAI", "RadioButtonMediumAI", "RadioButtonHardAI"};

GameWindow *control(const char *name)
{
	AsciiString key("ChaptersMenu.wnd:");
	key.concat(name);
	return TheWindowManager->winGetWindowFromId(parent, TheNameKeyGenerator->nameToKey(key));
}

// Some layouts use the same point size at 4:3 as on a much wider display.
void fitButtons(const std::vector<GameWindow *> &buttons)
{
	if (buttons.empty()) return;
	GameFont *font = buttons.front()->winGetFont();
	if (!font) return;
	Int size = font->pointSize;
	for (GameWindow *button : buttons)
	{
		Int width, height;
		button->winGetSize(&width, &height);
		while (size > 10 && UIStyle::trackedWidth(button->winGetText(), font, 0) > width - 8)
		{
			font = TheFontLibrary->getFont(font->nameString, --size, font->bold);
			if (!font) return;
		}
	}
	for (GameWindow *button : buttons) button->winSetFont(font);
}

Bool installed(const Mission *mission)
{
	return mission && mission->m_mapName.isNotEmpty() && TheFileSystem->doesFileExist(mission->m_mapName.str());
}

Mission *selected()
{
	Int row = -1;
	if (list) GadgetListBoxGetSelected(list, &row);
	return row >= 0 && row < (Int)rows.size() ? rows[row] : NULL;
}

UnicodeString translated(const AsciiString &key)
{
	UnicodeString value;
	if (key.isNotEmpty()) TheGameText->tryFetch(key.str(), value);
	return value;
}

void showFaction(const char *name, const AsciiString &faction, Int slot)
{
	GameWindow *icon = control(name);
	if (!icon) return;
	const PlayerTemplate *player = faction.isEmpty() ? NULL :
		ThePlayerTemplateStore->findPlayerTemplate(TheNameKeyGenerator->nameToKey(faction));
	const Image *image = player ? player->getSideIconImage() : NULL;
	icon->winHide(!image);
	if (!image) return;
	icon->winSetEnabledImage(0, image);
	icon->winSetStatus(WIN_STATUS_IMAGE);
	// Leave the middle slot for "vs", with up to two icons on each side.
	Int w, h, iw, ih;
	icon->winGetParent()->winGetSize(&w, &h);
	icon->winGetSize(&iw, &ih);
	icon->winSetPosition((w * slot / 5 - iw) / 2, (h - ih) / 2);
}

void drawMarker(GameWindow *window, WinInstanceData *)
{
	Int x, y, w, h;
	window->winGetScreenPosition(&x, &y);
	window->winGetSize(&w, &h);
	TheDisplay->drawFillRect(x, y, w, h, GameMakeColor(30, 15, 0, 220));
	TheDisplay->drawFillRect(x+1, y+1, w-2, h-2, GameMakeColor(255, 205, 40, 255));
}

void updateSelection()
{
	Mission *mission = selected();
	const Bool ready = installed(mission);
	if (start) start->winEnable(ready);
	if (!mission) return;

	if (GameWindow *preview = control("MapWindow"))
	{
		AsciiString map = mission->m_mapName;
		map.toLower();
		const Image *image = ready ? getMapPreviewImage(map) : NULL;
		preview->winSetUserData(image && TheMapCache ? (void *)TheMapCache->findMap(map) : NULL);
		preview->winSetEnabledImage(0, image);
		if (image) preview->winSetStatus(WIN_STATUS_IMAGE);
		else preview->winClearStatus(WIN_STATUS_IMAGE);
	}
	if (GameWindow *text = control("BattleLocationText"))
	{
		UnicodeString location = translated(mission->m_chapterLocation);
		if (location.isEmpty()) location = translated(mission->m_locationNameLabel);
		GadgetStaticTextSetText(text, location);
	}
	GameWindow *marker = control("WorldMapMarker"), *map = control("WorldMap");
	if (marker && map)
	{
		const Real x = mission->m_chapterMarkerX, y = mission->m_chapterMarkerY;
		const Bool visible = x >= 0 && x <= 1 && y >= 0 && y <= 1;
		marker->winHide(!visible);
		if (visible)
		{
			Int w, h, left, top;
			map->winGetPosition(&left, &top);
			map->winGetSize(&w, &h);
			const Int size = max(5, h / 24);
			marker->winSetDrawFunc(drawMarker);
			marker->winSetSize(size, size);
			marker->winSetPosition(left + Int((w-size)*x), top + Int((h-size)*y));
		}
	}
	if (GameWindow *vs = control("VSWindow"))
	{
		vs->winHide(mission->m_chapterPlayer.isEmpty() || mission->m_chapterEnemy.isEmpty());
		showFaction("PlayerFactionIcon", mission->m_chapterPlayer, mission->m_chapterAlly.isEmpty() ? 2 : 1);
		showFaction("AllyFactionIcon1", mission->m_chapterAlly, 3);
		showFaction("EnemyFactionIcon1", mission->m_chapterEnemy, mission->m_chapterEnemy2.isEmpty() ? 8 : 9);
		showFaction("EnemyFactionIcon2", mission->m_chapterEnemy2, 7);
	}
}

void showCampaign(Campaign *campaign)
{
	if (!list) return;
	filling = TRUE;
	current = campaign;
	if (GameWindow *title = control("StaticTextTitle"))
	{
		UnicodeString text = translated("GUI:Chapters");
		if (text.isEmpty()) text = TheGameText->fetch("GUI:CampaignChooserTitle");
		GameWindow *button = control(campaign->m_chapterButton.str());
		if (button && !button->winGetText().isEmpty())
		{
			text.concat(u"   /   ");
			text.concat(button->winGetText());
		}
		GadgetStaticTextSetText(title, text);
	}
	rows = campaign->chapters();
	GadgetListBoxReset(list);
	// GadgetListBoxGetListLength reports how many rows can be selected at once.
	const auto *data = static_cast<const ListboxData *>(list->winGetUserData());
	if (rows.size() > SHRT_MAX) rows.resize(SHRT_MAX);
	if ((Int)rows.size() > data->listLength) GadgetListBoxSetListLength(list, (Int)rows.size());
	for (Int i = 0; i < (Int)rows.size() && i < data->listLength; ++i)
	{
		Mission *mission = rows[i];
		UnicodeString line, title = translated(mission->m_chapterName);
		if (title.isEmpty()) title = translated(mission->m_locationNameLabel);
		line.format(TheGameText->fetch("GUI:CampaignMission"), i + 1);
		if (!title.isEmpty())
		{
			line.concat(u"    ");
			line.concat(title);
		}
		GadgetListBoxAddEntryText(list, line, installed(mission) ? list->winGetEnabledTextColor() :
			list->winGetDisabledTextColor(), -1, 0);
	}
	const auto first = std::find_if(rows.begin(), rows.end(), installed);
	if (first != rows.end()) GadgetListBoxSetSelected(list, (Int)(first - rows.begin()));
	filling = FALSE;
	updateSelection();
}

void startChapter()
{
	Mission *mission = selected();
	if (!current || !start || !start->winGetEnabled() || !installed(mission)) return;
	starting = TRUE;
	TheCampaignManager->setCampaignAndMission(current->m_name, mission->m_name);
	TheWritableGlobalData->m_pendingFile = mission->m_mapName;
	TheCampaignManager->setGameDifficulty(difficulty);
	SetCampaignMenuDifficulty(difficulty);
	TheShell->reverseAnimatewindow();
}
} // namespace

void ChaptersMenuInit(WindowLayout *layout, void *)
{
	parent = TheWindowManager->winGetWindowFromId(NULL, NAMEKEY("ChaptersMenu.wnd:ChaptersMenuParent"));
	list = control("ListboxMap");
	start = control("ButtonStart");
	current = NULL;
	starting = leaving = filling = FALSE;
	if (start) start->winEnable(FALSE);
	// The single-selection list API expects a single row index.
	ListboxData *data = list && (list->winGetStyle() & GWS_SCROLL_LISTBOX) ?
		static_cast<ListboxData *>(list->winGetUserData()) : NULL;
	if (!data || data->multiSelect) list = NULL;
	if (list)
	{
		data->forceSelect = TRUE;
		list->winSetFont(UIStyle::menuFont(34));
		if (GameWindow *title = control("StaticTextTitle"))
		{
			Int width, height, unused;
			title->winGetSize(&width, &height);
			list->winGetSize(&width, &unused);
			title->winSetSize(width, height);
		}
	}
	// The shared map-picker decorations and spawn controls have no role here.
	if (GameWindow *divider = control("ListboxDividerOverlay")) divider->winHide(TRUE);
	if (GameWindow *preview = control("MapWindow"))
		for (GameWindow *child = preview->winGetChild(); child; child = child->winGetNext())
			child->winHide(TRUE);
	if (GameWindow *label = control("VsText"))
	{
		Int w, h;
		label->winGetParent()->winGetSize(&w, &h);
		label->winSetPosition(2*w/5, 0);
		label->winSetSize(w/5, h);
	}
	OptionPreferences pref;
	difficulty = (GameDifficulty)pref.getCampaignDifficulty();
	for (Int i = 0; i < DIFFICULTY_COUNT; ++i)
	{
		GameWindow *radio = control(difficultyButtons[i]);
		if (!radio || !(radio->winGetStyle() & GWS_RADIO_BUTTON)) continue;
		if (i == difficulty) GadgetRadioSetSelection(radio, FALSE);
		// Decorative children must not intercept clicks on the difficulty.
		for (GameWindow *child = radio->winGetChild(); child; child = child->winGetNext())
			child->winSetStatus(WIN_STATUS_NO_INPUT);
	}
	std::vector<GameWindow *> buttons;
	if (GameWindow *challenge = control("ButtonChallenge"))
	{
		if (!ChallengeMenuHasPlayableGeneral()) challenge->winEnable(FALSE);
		buttons.push_back(challenge);
	}
	for (Campaign *campaign : TheCampaignManager->chapterCampaigns())
	{
		GameWindow *button = control(campaign->m_chapterButton.str());
		if (!button || button->winIsHidden()) continue;
		buttons.push_back(button);
		if (!button->winGetEnabled()) continue;
		const auto missions = campaign->chapters();
		if (std::none_of(missions.begin(), missions.end(), installed))
			button->winEnable(FALSE);
		else if (!current)
			showCampaign(campaign);
	}
	fitButtons(buttons);
	layout->hide(FALSE);
	TheWindowManager->winSetFocus(parent);
}

void ChaptersMenuShutdown(WindowLayout *layout, void *)
{
	leaving = TRUE;
	rows.clear();
	parent = start = list = NULL;
	current = NULL;
	layout->hide(TRUE);
	TheShell->shutdownComplete(layout);
}

void ChaptersMenuUpdate(WindowLayout *layout, void *)
{
	if (!starting || leaving || !TheShell->isAnimFinished()) return;
	starting = FALSE;
	leaving = TRUE;
	if (TheGameLogic->isInGame()) TheGameLogic->clearGameData();
	SendCampaignGameStart();
}

WindowMsgHandledType ChaptersMenuInput(GameWindow *, UnsignedInt msg, WindowMsgData key, WindowMsgData state)
{
	if (msg != GWM_CHAR || (key != KEY_ESC && key != KEY_ENTER)) return MSG_IGNORED;
	if (!starting && !leaving && BitTest((UnsignedInt)state, KEY_STATE_UP))
	{
		if (key == KEY_ESC) TheShell->pop();
		else startChapter();
	}
	return MSG_HANDLED;
}

WindowMsgHandledType ChaptersMenuSystem(GameWindow *, UnsignedInt msg, WindowMsgData data, WindowMsgData row)
{
	if (msg == GWM_INPUT_FOCUS)
	{
		if (data) *(Bool *)row = TRUE;
		return MSG_HANDLED;
	}
	if (!parent || starting || leaving || filling || !data) return MSG_IGNORED;
	GameWindow *button = (GameWindow *)data;
	if (msg == GLM_SELECTED && button == list)
		updateSelection();
	else if (msg == GLM_DOUBLE_CLICKED && button == list && (Int)row >= 0 && (Int)row < (Int)rows.size())
	{
		GadgetListBoxSetSelected(list, (Int)row);
		startChapter();
	}
	else if (msg == GBM_SELECTED && button->winGetEnabled() && !button->winIsHidden())
	{
		if (button == control("ButtonBack")) TheShell->pop();
		else if (button == start) startChapter();
		else if (button == control("ButtonChallenge") && TheChallengeGenerals)
		{
			SetCampaignMenuDifficulty(difficulty);
			TheCampaignManager->setGameDifficulty(difficulty);
			OpenChallengeMenu();
		}
		else
		{
			for (Int i = 0; i < DIFFICULTY_COUNT; ++i)
				if (button == control(difficultyButtons[i])) difficulty = (GameDifficulty)i;
			for (Campaign *campaign : TheCampaignManager->chapterCampaigns())
				if (button == control(campaign->m_chapterButton.str())) showCampaign(campaign);
		}
	}
	else return MSG_IGNORED;
	return MSG_HANDLED;
}
