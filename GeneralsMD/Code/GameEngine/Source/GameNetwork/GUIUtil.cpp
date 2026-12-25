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

// FILE: GUIUtil.cpp //////////////////////////////////////////////////////
// Author: Matthew D. Campbell, Sept 2002

#include "PreRTS.h"	// This must go first in EVERY cpp file int the GameEngine
#include "Common/ClassicContent.h"

#include "GameNetwork/GUIUtil.h"
#include "GameNetwork/NetworkDefs.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/MapUtil.h"
#include "Common/NameKeyGenerator.h"

#include "Common/MultiplayerSettings.h"
#include "GameClient/GadgetCheckBox.h"
#include "GameClient/GadgetSlider.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GadgetComboBox.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GameText.h"
#include "GameClient/Display.h"
#include "GameClient/DisplayString.h"
#include "GameClient/DisplayStringManager.h"
#include "GameClient/Gadget.h"
#include "GameClient/Image.h"
#include "GameNetwork/Online/OnlineQueues.h"
#include "GameClient/Mouse.h"
#include "GameClient/UIStyle.h"
#include "GameClient/SkirmishLayout.h"
#include "GameClient/GameFont.h"
#include "GameLogic/GameLogic.h" // SUPERWEAPON_RESTRICT_COUNT
#include "GameLogic/AI.h" // AIPersonality, for the personality column
#include "GameNetwork/GameInfo.h"
#include "Common/PlayerTemplate.h"
#include "GameClient/MessageBox.h"
#include "GameNetwork/LANAPICallbacks.h" // for acceptTrueColor, etc
#include "GameClient/ChallengeGenerals.h"
#include "GameClient/DirectStrikeLayout.h"
#include "GameNetwork/LANGameInfo.h"
#include "GameNetwork/GameSpy/PeerDefs.h"
#include "GameClient/DirectStrikeTheme.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/FactionPicker.h"
#include "GameClient/MapPicker.h"
#include "Lib/Clock.h"
#include "Common/RandomMapGenerator.h"
#include "Common/RandomMapTemplate.h"
#include "Common/UserPreferences.h"
#include "GameClient/GadgetRadioButton.h"
#include "GameLogic/ApocalypseDirector.h"	// the Apocalypse room's nights and roster, read only
#include "GameLogic/AodDirector.h"	// the Art of Defense room's difficulty ladder
#include "Common/ThingFactory.h"
#include "Common/ThingTemplate.h"
#include <algorithm>

#ifdef _INTERNAL
// for occasional debugging...
//#pragma optimize("", off)
//#pragma MESSAGE("************************************** WARNING, optimization disabled for debugging purposes")
#endif

// -----------------------------------------------------------------------------

static Bool winInitialized = FALSE;

void EnableSlotListUpdates( Bool val )
{
	winInitialized = val;
}

Bool AreSlotListUpdatesEnabled( void )
{
	return winInitialized;
}

// -----------------------------------------------------------------------------

void EnableAcceptControls(Bool Enabled, GameInfo *myGame, GameWindow *comboPlayer[],
										GameWindow *comboColor[], GameWindow *comboPlayerTemplate[],
										GameWindow *comboTeam[], GameWindow *buttonAccept[], GameWindow *buttonStart,
										GameWindow *buttonMapStartPosition[], Int slotNum)
{
	if(slotNum == -1 || slotNum >= MAX_SLOTS )
		slotNum = myGame->getLocalSlotNum();

	Bool isObserver = myGame->getConstSlot(slotNum)->getPlayerTemplate() == PLAYERTEMPLATE_OBSERVER;

	if( !myGame->amIHost() && (buttonStart != NULL) )
		buttonStart->winEnable(Enabled);
	if(comboColor[slotNum])
	{
		if (isObserver)
		{
			GadgetComboBoxHideList(comboColor[slotNum]);
		}
		comboColor[slotNum]->winEnable(Enabled && !isObserver);
	}
	if(comboPlayerTemplate[slotNum])
		comboPlayerTemplate[slotNum]->winEnable(Enabled);
	if(comboTeam[slotNum])
	{
		if (isObserver)
		{
			GadgetComboBoxHideList(comboTeam[slotNum]);
		}
		comboTeam[slotNum]->winEnable(Enabled && !isObserver);
	}

	Bool canChooseStartSpot = FALSE;
	if (!isObserver)
		canChooseStartSpot = TRUE;
	for (Int i=0; i<MAX_SLOTS && !canChooseStartSpot && myGame->amIHost(); ++i)
	{
		if (myGame->getConstSlot(i) && myGame->getConstSlot(i)->isAI())
			canChooseStartSpot = TRUE;
	}

	if (slotNum == myGame->getLocalSlotNum())
	{
		if (myGame->getConstSlot(myGame->getLocalSlotNum())->hasMap())
		{
			for (Int i=0; i<MAX_SLOTS; ++i)
			{
				if (buttonMapStartPosition[i])
				{
					buttonMapStartPosition[i]->winEnable(Enabled && canChooseStartSpot);
				}
			}
		}
		else
		{
			for (Int i=0; i<MAX_SLOTS; ++i)
			{
				if (buttonMapStartPosition[i])
					buttonMapStartPosition[i]->winEnable(FALSE);
			}
		}
	}
}

// -----------------------------------------------------------------------------

// What the hiding took down, so showing brings back exactly that: a seat's personality box, ready
// mark or ping that was already hidden for its own reason stays hidden.  Kept by name, since the
// windows can be destroyed while the list waits.
static std::vector<NameKeyType> theUnderlyingHidden;
// a map picker lies over the seat column: the room look draws no seats under it
static Bool theSeatsUnderPicker = FALSE;

static void hideUnderlying( GameWindow *parent, NameKeyType id )
{
	GameWindow *win = TheWindowManager->winGetWindowFromId( parent, id );
	if (win == NULL || win->winIsHidden())
		return;
	win->winHide( TRUE );
	theUnderlyingHidden.push_back( id );
}

void ShowUnderlyingGUIElements( Bool show, const char *layoutFilename, const char *parentName,
															 const char **gadgetsToHide, const char **perPlayerGadgetsToHide )
{
	theSeatsUnderPicker = !show;
	AsciiString parentNameStr;
	parentNameStr.format("%s:%s", layoutFilename, parentName);
	NameKeyType parentID = NAMEKEY(parentNameStr);
	GameWindow *parent = TheWindowManager->winGetWindowFromId( NULL, parentID );
	if (!parent)
	{
		DEBUG_CRASH(("Window %s not found\n", parentNameStr.str()));
		return;
	}

	if (show)
	{
		for (size_t i = 0; i < theUnderlyingHidden.size(); ++i)
		{
			GameWindow *win = TheWindowManager->winGetWindowFromId( parent, theUnderlyingHidden[i] );
			if (win)
				win->winHide( FALSE );
		}
		theUnderlyingHidden.clear();
		return;
	}

	// hide some GUI elements of the screen underneath; a window the layout does not have is skipped
	for (const char **text = gadgetsToHide; *text; ++text)
	{
		AsciiString gadgetName;
		gadgetName.format("%s:%s", layoutFilename, *text);
		hideUnderlying( parent, NAMEKEY(gadgetName) );
	}

	for (const char **text = perPlayerGadgetsToHide; *text; ++text)
	{
		for (Int player = 0; player < MAX_SLOTS; ++player)
		{
			AsciiString gadgetName;
			gadgetName.format("%s:%s%d", layoutFilename, *text, player);
			hideUnderlying( parent, NAMEKEY(gadgetName) );
		}
	}
}

// -----------------------------------------------------------------------------

/** Fill a lobby's player slot combo box with every seat it can offer.
	*
	* All three lobbies used to keep their own list.  The LAN and online ones held five entries in
	* SlotState order and read the choice back as SlotState(position), so a seat appended to the enum
	* - the takeover seat - could not be offered there at all.  Every entry now carries the state it
	* stands for and the position it sits at means nothing. */
static void fillPlayerSlotChoices(GameWindow *comboBox, Int color, Bool allowTakeover, Bool allowComputers, Bool enhancedAI)
{
	if (!comboBox)
		return;
	allowTakeover = FALSE; // takeover remains a reserved legacy state, outside the ordinary lobby

	// the order the ladder climbs in, the levels above Hard last (SlotPickOf); what each one is called
	// is SlotStateName's business
	static const Int seats[] =
	{
		SLOT_OPEN,
		SLOT_CLOSED,
		SLOT_TAKEOVER,
		SLOT_EASY_AI,
		SLOT_MED_AI,
		SLOT_BRUTAL_AI,
		AILevelAboveHardRating[0],
		AILevelAboveHardRating[1],
		AILevelAboveHardRating[2],
		AILevelAboveHardRating[3],
	};

	// The combo box only grows its listbox when an add crosses the current length, and both
	// GadgetListBoxSetItemData and the add itself silently do nothing past it - so make room for
	// the whole list first, and tell the box how many rows to drop down before the first add.
	// Open and Closed come first, the takeover seat next, the ladder after it
	const Int firstComputer = 3;
	const Int ladder = (Int)(sizeof(seats)/sizeof(seats[0])) - firstComputer;
	Int numSeats = (Int)(sizeof(seats)/sizeof(seats[0]));
	if (!allowTakeover)
		--numSeats;
	if (!allowComputers)
		numSeats -= ladder;
	else if (!enhancedAI)
		numSeats -= AI_LEVELS_ABOVE_HARD;
	GameWindow *listBox = GadgetComboBoxGetListBox(comboBox);
	if (listBox)
	{
		ListboxData *listData = (ListboxData *)listBox->winGetUserData();
		if (listData && listData->listLength < numSeats)
			GadgetListBoxSetListLength(listBox, numSeats);
	}
	GadgetComboBoxSetMaxDisplay(comboBox, numSeats);

	Int shown = 0;
	for (Int i = 0; i < (Int)(sizeof(seats)/sizeof(seats[0])); ++i)
	{
		if (seats[i] == SLOT_TAKEOVER && !allowTakeover)
			continue;
		if (i >= firstComputer && !allowComputers)
			continue;
		if (seats[i] > SLOT_TAKEOVER && !enhancedAI)
			continue;
		const UnicodeString name = seats[i] > SLOT_TAKEOVER ? SlotStateName(SLOT_BRUTAL_AI, seats[i]) : SlotStateName((SlotState)seats[i]);
		GadgetComboBoxAddEntry(comboBox, name, color);
		GadgetComboBoxSetItemData(comboBox, shown, (void *)(intptr_t)seats[i]);
		++shown;
	}
}

void PopulatePlayerSlotComboBox(GameWindow *comboBox, Int color, Bool allowTakeover, Bool allowComputers, Bool enhancedAI)
{
	fillPlayerSlotChoices(comboBox, color, allowTakeover, allowComputers, enhancedAI);
	GadgetComboBoxSetSelectedPos(comboBox, 0);
}

void PopulateColorComboBox(Int comboBox, GameWindow *comboArray[], GameInfo *myGame, Bool isObserver)
{
	Int numColors = TheMultiplayerSettings->getNumColors();
	UnicodeString colorName;
	std::vector<bool> availableColors;

	// i is used after the loop; VC6 for-scope let it escape.
	Int i;
	for (i = 0; i < numColors; i++)
		availableColors.push_back(true);

	for (i = 0; i < MAX_SLOTS; i++)
	{
		GameSlot *slot = myGame->getSlot(i);	
		if( slot && (i != comboBox) && (slot->getColor() >= 0 )&& (slot->getColor() < numColors))
		{
			DEBUG_ASSERTCRASH(slot->getColor() >= 0,("We've tried to access array %d and that ain't good",slot->getColor()));
			availableColors[slot->getColor()] = false;
		}
	}

	Bool wasObserver = (GadgetComboBoxGetLength(comboArray[comboBox]) == 1);
	GadgetComboBoxReset(comboArray[comboBox]);

	MultiplayerColorDefinition *def = TheMultiplayerSettings->getColor(PLAYERTEMPLATE_RANDOM);
	Int newIndex = GadgetComboBoxAddEntry(comboArray[comboBox],
		(isObserver)?TheGameText->fetch("GUI:None"):TheGameText->fetch("GUI:???"), def->getColor());
	GadgetComboBoxSetItemData(comboArray[comboBox], newIndex, (void *)-1);

	if (isObserver)
	{
		GadgetComboBoxSetSelectedPos(comboArray[comboBox], 0);
		return;
	}

	for (Int c=0; c<numColors; ++c)
	{
		def = TheMultiplayerSettings->getColor(c);
		if (!def || availableColors[c] == false)
			continue;

		colorName = TheGameText->fetch(def->getTooltipName().str());
		newIndex = GadgetComboBoxAddEntry(comboArray[comboBox], colorName, def->getColor());
		GadgetComboBoxSetItemData(comboArray[comboBox], newIndex, (void *)(intptr_t)c);
	}
	if (wasObserver)
		GadgetComboBoxSetSelectedPos(comboArray[comboBox], 0);
}

// -----------------------------------------------------------------------------

/// a side Direct Strike leaves out: Turkiye is not in the mode (DIRECT-STRIKE.md, "Sides")
static Bool notInDirectStrike(const PlayerTemplate *fac)
{
	return fac->getSide().compareNoCase("Turkiye") == 0;
}

void PopulatePlayerTemplateComboBox(Int comboBox, GameWindow *comboArray[], GameInfo *myGame, Bool allowObservers, Bool directStrike)
{
	Int numPlayerTemplates = ThePlayerTemplateStore->getPlayerTemplateCount();
	UnicodeString playerTemplateName;

	GadgetComboBoxReset(comboArray[comboBox]);

	MultiplayerColorDefinition *def = TheMultiplayerSettings->getColor(PLAYERTEMPLATE_RANDOM);
	Int newIndex = GadgetComboBoxAddEntry(comboArray[comboBox], TheGameText->fetch("GUI:Random"), def->getColor());
	GadgetComboBoxSetItemData(comboArray[comboBox], newIndex, (void *)PLAYERTEMPLATE_RANDOM);

	std::set<AsciiString> seenSides;

	for (Int c=0; c<numPlayerTemplates; ++c)
	{
		const PlayerTemplate *fac = ThePlayerTemplateStore->getNthPlayerTemplate(c);
		if (!fac)
			continue;

		if (fac->getStartingBuilding().isEmpty())
			continue;

		if ( myGame->oldFactionsOnly() && !fac->isOldFaction() )
		  continue;

		if ( directStrike && notInDirectStrike( fac ) )
			continue;

		// Prevent players from selecting the disabled Generals for use.
		// This is also enforced at game loading (GameLogic.cpp and UserPreferences.cpp).
		// @todo: unlock these when something rad happens
		Bool disallowLockedGenerals = TRUE;
		const GeneralPersona *general = TheChallengeGenerals->getGeneralByTemplateName(fac->getName());
		Bool startsLocked = general ? !general->isStartingEnabled() : FALSE;
		if (disallowLockedGenerals && startsLocked)
			continue;


		AsciiString side;
		side.format("SIDE:%s", fac->getSide().str());
		if (seenSides.find(side) != seenSides.end())
			continue;

		seenSides.insert(side);

		newIndex = GadgetComboBoxAddEntry(comboArray[comboBox], TheGameText->fetch(side), def->getColor());
		GadgetComboBoxSetItemData(comboArray[comboBox], newIndex, (void *)(intptr_t)c);
	}
	seenSides.clear();

	// disabling observers for Multiplayer test
	if (allowObservers)
	{
		def = TheMultiplayerSettings->getColor(PLAYERTEMPLATE_OBSERVER);
		newIndex = GadgetComboBoxAddEntry(comboArray[comboBox], TheGameText->fetch("GUI:Observer"), def->getColor());
		GadgetComboBoxSetItemData(comboArray[comboBox], newIndex, (void *)PLAYERTEMPLATE_OBSERVER);
	}
	GadgetComboBoxSetSelectedPos(comboArray[comboBox], 0);

}

// -----------------------------------------------------------------------------

void PopulateTeamComboBox(Int comboBox, GameWindow *comboArray[], GameInfo *myGame, Bool isObserver)
{
	Int numTeams = CLASSIC_MAX_PLAYERS/2;
	UnicodeString teamName;

	GadgetComboBoxReset(comboArray[comboBox]);

	MultiplayerColorDefinition *def = TheMultiplayerSettings->getColor(PLAYERTEMPLATE_RANDOM);
	Int newIndex = GadgetComboBoxAddEntry(comboArray[comboBox], TheGameText->fetch("Team:0"), def->getColor());
	GadgetComboBoxSetItemData(comboArray[comboBox], newIndex, (void *)-1);

	if (isObserver)
	{
		GadgetComboBoxSetSelectedPos(comboArray[comboBox], 0);
		return;
	}

	for (Int c=0; c<numTeams; ++c)
	{
		AsciiString teamStr;
		teamStr.format("Team:%d", c + 1);
		teamName = TheGameText->fetch(teamStr.str());
		newIndex = GadgetComboBoxAddEntry(comboArray[comboBox], teamName, def->getColor());
		GadgetComboBoxSetItemData(comboArray[comboBox], newIndex, (void *)(intptr_t)c);
	}
	GadgetComboBoxSetSelectedPos(comboArray[comboBox], 0);
}

// -----------------------------------------------------------------------------
static UnicodeString formatMoneyForStartingCashComboBox( const Money & moneyAmount )
{
  if ( moneyAmount.countMoney() == Money::UNLIMITED )
    return TheGameText->fetch( "GUI:StartingMoneyUnlimited" );
  UnicodeString rtn;
  rtn.format( TheGameText->fetch( "GUI:StartingMoneyFormat" ), moneyAmount.countMoney() );
  return rtn;
}

void PopulateStartingCashComboBox(GameWindow *comboBox, GameInfo *myGame)
{
  GadgetComboBoxReset(comboBox);

  const MultiplayerStartingMoneyList & startingCashMap = TheMultiplayerSettings->getStartingMoneyList(); 
  Int currentSelectionIndex = -1;
  
  // it is used after the loop; VC6 for-scope let it escape.
  MultiplayerStartingMoneyList::const_iterator it;
  for ( it = startingCashMap.begin(); it != startingCashMap.end(); it++ )
  {
    Int newIndex = GadgetComboBoxAddEntry(comboBox, formatMoneyForStartingCashComboBox( *it ), 
                                          comboBox->winGetEnabled() ? comboBox->winGetEnabledTextColor() : comboBox->winGetDisabledTextColor());
    GadgetComboBoxSetItemData(comboBox, newIndex, (void *)(uintptr_t)it->countMoney());

    if ( myGame->getStartingCash().amountEqual( *it ) )
    {
      currentSelectionIndex = newIndex;
    }
  }

  if ( currentSelectionIndex == -1 )
  {
    // a StartingCash from the player's own INI that Multiplayer.ini does not list: show it as an
    // entry of its own. The item data read the loop's end iterator here.
    currentSelectionIndex = GadgetComboBoxAddEntry(comboBox, formatMoneyForStartingCashComboBox( myGame->getStartingCash() ),
                                          comboBox->winGetEnabled() ? comboBox->winGetEnabledTextColor() : comboBox->winGetDisabledTextColor());
    GadgetComboBoxSetItemData(comboBox, currentSelectionIndex, (void *)(uintptr_t)myGame->getStartingCash().countMoney() );
  }

  GadgetComboBoxSetSelectedPos(comboBox, currentSelectionIndex);
}

// -----------------------------------------------------------------------------
// Peace time: minutes at the head of the match during which nobody can shoot anybody and a
// command center's yard burns.  One list for both network lobbies; the skirmish lobby has no such
// control, because a skirmish is played against computer players and those have no peace time.
static const Int thePeaceTimeChoices[] = { 0, 3, 5, 10, 15 };

void PopulatePeaceTimeComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  GadgetComboBoxReset(comboBox);

  Color color = comboBox->winGetEnabled() ? comboBox->winGetEnabledTextColor() : comboBox->winGetDisabledTextColor();
  for ( Int i = 0; i < (Int)(sizeof(thePeaceTimeChoices)/sizeof(thePeaceTimeChoices[0])); i++ )
  {
    UnicodeString text;
    if ( thePeaceTimeChoices[i] == 0 )
      text = TheGameText->fetch( "GUI:PeaceTimeOff" );
    else
      text.format( TheGameText->fetch( "GUI:PeaceTimeFormat" ), thePeaceTimeChoices[i] );

    Int newIndex = GadgetComboBoxAddEntry(comboBox, text, color);
    GadgetComboBoxSetItemData(comboBox, newIndex, (void *)(intptr_t)thePeaceTimeChoices[i]);
  }

  UpdatePeaceTimeComboBox(comboBox, myGame, hostMayEdit);
}

void UpdatePeaceTimeComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  // getPeaceTime() already answers 0 for a lobby with a computer player in it, so the box shows
  // "No Peace Time" on its own; this is what tells the host why the box has stopped responding
  comboBox->winEnable( hostMayEdit && !myGame->hasAIPlayers() );

  Int itemCount = GadgetComboBoxGetLength(comboBox);
  for ( Int index = 0; index < itemCount; index++ )
  {
    if ( (Int)(intptr_t)GadgetComboBoxGetItemData(comboBox, index) == myGame->getPeaceTime() )
    {
      Int selected = -1;
      GadgetComboBoxGetSelectedPos( comboBox, &selected );
      if ( selected != index )
        GadgetComboBoxSetSelectedPos(comboBox, index, TRUE);
      return;
    }
  }

  // a host on a build with a longer list than ours: show the nearest thing we have rather than
  // leaving the box blank
  GadgetComboBoxSetSelectedPos(comboBox, 0, TRUE);
}

Int PeaceTimeFromComboBox(GameWindow *comboBox)
{
  Int selIndex = -1;
  GadgetComboBoxGetSelectedPos(comboBox, &selIndex);
  if ( selIndex < 0 )
    return 0;
  return (Int)(intptr_t)GadgetComboBoxGetItemData(comboBox, selIndex);
}

// -----------------------------------------------------------------------------
// The superweapon rule.  EA shipped a checkbox, which can say two things about a rule that has
// three, and the number behind it was a cap for everybody alike.  The three entries here are modes;
// what each one leaves a given player is SuperweaponBuildCap's business.
static const Int theSuperweaponChoices[] =
{
  SUPERWEAPONS_ALLOW, SUPERWEAPONS_LIMIT, SUPERWEAPONS_NONE
};

static const char * theSuperweaponCaptions[] =
{
  "GUI:SuperweaponsAllow", "GUI:SuperweaponsLimit", "GUI:SuperweaponsNone"
};

void PopulateSuperweaponComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  GadgetComboBoxReset(comboBox);

  Color color = comboBox->winGetEnabled() ? comboBox->winGetEnabledTextColor() : comboBox->winGetDisabledTextColor();
  for ( Int i = 0; i < (Int)(sizeof(theSuperweaponChoices)/sizeof(theSuperweaponChoices[0])); i++ )
  {
    Int newIndex = GadgetComboBoxAddEntry(comboBox, TheGameText->fetch( theSuperweaponCaptions[i] ), color);
    GadgetComboBoxSetItemData(comboBox, newIndex, (void *)(intptr_t)theSuperweaponChoices[i]);
  }

  UpdateSuperweaponComboBox(comboBox, myGame, hostMayEdit);
}

void UpdateSuperweaponComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  comboBox->winEnable( hostMayEdit );

  Int restriction = myGame->getSuperweaponRestriction();
  GameWindow *root = comboBox;
  while (root->winGetParent()) root = root->winGetParent();
  AsciiString checkboxName = TheNameKeyGenerator->keyToName((NameKeyType)comboBox->winGetWindowId());
  // All three installed rooms use this exact spelling (Checkbox, rather than CheckBox).
  const char *colon = strchr(checkboxName.str(), ':');
  if (colon)
  {
    AsciiString prefix;
    prefix.format("%.*s:CheckboxLimitSuperweapons", (Int)(colon - checkboxName.str()), checkboxName.str());
    if (GameWindow *checkbox = TheWindowManager->winGetWindowFromId(root, NAMEKEY(prefix)))
    {
      checkbox->winEnable(hostMayEdit);
      // Projection only: SetChecked sends GBM_SELECTED and would turn NONE into LIMIT (or recurse).
      if (restriction != SUPERWEAPONS_ALLOW) BitSet(checkbox->winGetInstanceData()->m_state, WIN_STATE_SELECTED);
      else BitClear(checkbox->winGetInstanceData()->m_state, WIN_STATE_SELECTED);
    }
  }
  Int itemCount = GadgetComboBoxGetLength(comboBox);
  for ( Int index = 0; index < itemCount; index++ )
  {
    if ( (Int)(intptr_t)GadgetComboBoxGetItemData(comboBox, index) == restriction )
    {
      Int selected = -1;
      GadgetComboBoxGetSelectedPos( comboBox, &selected );
      if ( selected != index )
        GadgetComboBoxSetSelectedPos(comboBox, index, TRUE);
      return;
    }
  }

  // a mode this build does not have an entry for, which is what a preferences file or a host from
  // another build can hand us: the game plays unrestricted then, so the box says so
  GadgetComboBoxSetSelectedPos(comboBox, 0, TRUE);
}

Int SuperweaponRestrictionFromComboBox(GameWindow *comboBox)
{
  Int selIndex = -1;
  GadgetComboBoxGetSelectedPos(comboBox, &selIndex);
  if ( selIndex < 0 )
    return SUPERWEAPONS_ALLOW;
  return (Int)(intptr_t)GadgetComboBoxGetItemData(comboBox, selIndex);
}

const char *SuperweaponCaption(Int restriction)
{
  for ( Int i = 0; i < (Int)(sizeof(theSuperweaponChoices)/sizeof(theSuperweaponChoices[0])); i++ )
  {
    if ( theSuperweaponChoices[i] == restriction )
      return theSuperweaponCaptions[i];
  }
  // as the dropdown shows a mode it has no entry for
  return theSuperweaponCaptions[0];
}

void UpdateUnitLimitCheckBox(GameWindow *checkBox, GameInfo *myGame, Bool hostMayEdit)
{
  checkBox->winEnable( hostMayEdit );

  const Bool unitLimit = myGame->getUnitLimit();
  if ( GadgetCheckBoxIsChecked( checkBox ) != unitLimit )
    GadgetCheckBoxSetChecked( checkBox, unitLimit );
}

void UpdateProRulesCheckBox(GameWindow *checkBox, GameInfo *myGame, Bool hostMayEdit)
{
  checkBox->winEnable( hostMayEdit );

  const Bool proRules = myGame->getProRules();
  if ( GadgetCheckBoxIsChecked( checkBox ) != proRules )
    GadgetCheckBoxSetChecked( checkBox, proRules );
}

void UpdateDayNightCheckBox(GameWindow *checkBox, GameInfo *myGame, Bool hostMayEdit)
{
  checkBox->winEnable( hostMayEdit );

  const Bool dayNight = myGame->getDayNight();
  if ( GadgetCheckBoxIsChecked( checkBox ) != dayNight )
    GadgetCheckBoxSetChecked( checkBox, dayNight );
}

void UpdateSupplyRegrowCheckBox(GameWindow *checkBox, GameInfo *myGame, Bool hostMayEdit)
{
  checkBox->winEnable( hostMayEdit );

  const Bool regrow = myGame->getSupplyRegrow();
  if ( GadgetCheckBoxIsChecked( checkBox ) != regrow )
    GadgetCheckBoxSetChecked( checkBox, regrow );
}
void UpdateAutomaticTunnelRoutingCheckBox(GameWindow *checkBox, GameInfo *myGame, Bool hostMayEdit)
{
  checkBox->winEnable( hostMayEdit );

  const Bool regrow = myGame->getAutomaticTunnelRouting();
  if ( GadgetCheckBoxIsChecked( checkBox ) != regrow )
    GadgetCheckBoxSetChecked( checkBox, regrow );
}

namespace {
struct EnhancedRuleControl { const char *name; MatchRuleFlag flag; };
static const EnhancedRuleControl enhancedRuleControls[] = {
  { "CheckBoxEnhancedGridPath", MATCH_RULE_ENHANCED_GRID_PATH },
  { "CheckBoxEnhancedGroupSteering", MATCH_RULE_ENHANCED_GROUP_STEERING },
  { "CheckBoxEnhancedStrategicAI", MATCH_RULE_ENHANCED_STRATEGIC_AI },
  { "CheckBoxEnhancedAIEarnings", MATCH_RULE_ENHANCED_AI_EARNINGS },
  { "CheckBoxWorkerReturnToSupply", MATCH_RULE_WORKER_RETURN_TO_SUPPLY },
  { "CheckBoxCashTransfer", MATCH_RULE_CASH_TRANSFER },
  { "CheckBoxSharedExperience", MATCH_RULE_SHARED_EXPERIENCE },
  { "CheckBoxExperienceHealing", MATCH_RULE_EXPERIENCE_HEALING },
  { "CheckBoxNormalizedTunnelHealing", MATCH_RULE_NORMALIZED_TUNNEL_HEALING },
  { "CheckBoxEnhancedRallyOrders", MATCH_RULE_ENHANCED_RALLY_ORDERS },
  { "CheckBoxEnhancedProjectileFlight", MATCH_RULE_ENHANCED_PROJECTILE_FLIGHT },
  { "CheckBoxEnhancedAircraftFlight", MATCH_RULE_ENHANCED_AIRCRAFT_FLIGHT },
  { "CheckBoxRepeatProduction", MATCH_RULE_REPEAT_PRODUCTION },
  { "CheckBoxAutoBuilding", MATCH_RULE_AUTO_BUILDING }
};
}
void UpdateEnhancedRulesControls(GameWindow *parent, const char *layoutFilename, GameInfo *game, Bool hostMayEdit)
{
  if (!game) return;
  for (Int i = 0; i < (Int)ARRAY_SIZE(enhancedRuleControls); ++i)
  {
    AsciiString name;
    name.format("%s:%s", layoutFilename, enhancedRuleControls[i].name);
    GameWindow *control = TheWindowManager->winGetWindowFromId(parent, TheNameKeyGenerator->nameToKey(name));
    if (!control) continue;
    control->winEnable(hostMayEdit);
    const Bool enabled = game->isMatchRuleEnabled(enhancedRuleControls[i].flag);
    if (GadgetCheckBoxIsChecked(control) != enabled) GadgetCheckBoxSetChecked(control, enabled);
  }
}
Bool HandleEnhancedRuleSelection(GameWindow *control, GameInfo *game, Bool hostMayEdit)
{
  if (!game || !control || !hostMayEdit) return FALSE;
  const AsciiString name = TheNameKeyGenerator->keyToName((NameKeyType)control->winGetWindowId());
  for (Int i = 0; i < (Int)ARRAY_SIZE(enhancedRuleControls); ++i)
  {
    AsciiString suffix(":");
    suffix.concat(enhancedRuleControls[i].name);
    if (!name.endsWith(suffix)) continue;
    const Bool enabled = GadgetCheckBoxIsChecked(control);
    if (game->isMatchRuleEnabled(enhancedRuleControls[i].flag) == enabled) return FALSE;
    game->setMatchRuleEnabled(enhancedRuleControls[i].flag, enabled);
    game->resetAccepted();
    return TRUE;
  }
  return FALSE;
}

// -----------------------------------------------------------------------------
// Income sharing.  The entries are the IncomeSharing values in order, so an entry's position is
// its value.
static const char * theIncomeSharingCaptions[ INCOME_SHARING_COUNT ] =
{
  "GUI:IncomeSharingOff", "GUI:IncomeSharingTech", "GUI:IncomeSharingAll"
};

const char *IncomeSharingCaption(Int incomeSharing)
{
  if ( incomeSharing < 0 || incomeSharing >= INCOME_SHARING_COUNT )
    return theIncomeSharingCaptions[ INCOME_SHARING_OFF ];
  return theIncomeSharingCaptions[ incomeSharing ];
}

void PopulateIncomeSharingComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  GadgetComboBoxReset(comboBox);

  Color color = comboBox->winGetEnabled() ? comboBox->winGetEnabledTextColor() : comboBox->winGetDisabledTextColor();
  for ( Int i = 0; i < INCOME_SHARING_COUNT; i++ )
    GadgetComboBoxAddEntry(comboBox, TheGameText->fetch( theIncomeSharingCaptions[i] ), color);

  UpdateIncomeSharingComboBox(comboBox, myGame, hostMayEdit);
}

void UpdateIncomeSharingComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  comboBox->winEnable( hostMayEdit );

  Int selected = -1;
  GadgetComboBoxGetSelectedPos( comboBox, &selected );
  if ( selected != myGame->getIncomeSharing() )
    GadgetComboBoxSetSelectedPos( comboBox, myGame->getIncomeSharing(), TRUE );
}

Int IncomeSharingFromComboBox(GameWindow *comboBox)
{
  Int selIndex = -1;
  GadgetComboBoxGetSelectedPos(comboBox, &selIndex);
  return selIndex < 0 ? INCOME_SHARING_OFF : selIndex;
}

// -----------------------------------------------------------------------------
// Tech building respawn: minutes a destroyed tech building lies in ruins before a neutral one
// comes back, the rungs GitHub #23 asked for.
static const Int theTechRespawnChoices[] = { 0, 3, 5, 10 };

void PopulateTechRespawnComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  GadgetComboBoxReset(comboBox);

  Color color = comboBox->winGetEnabled() ? comboBox->winGetEnabledTextColor() : comboBox->winGetDisabledTextColor();
  for ( Int i = 0; i < (Int)(sizeof(theTechRespawnChoices)/sizeof(theTechRespawnChoices[0])); i++ )
  {
    UnicodeString text;
    if ( theTechRespawnChoices[i] == 0 )
      text = TheGameText->fetch( "GUI:TechRespawnOff" );
    else
      text.format( TheGameText->fetch( "GUI:TechRespawnFormat" ), theTechRespawnChoices[i] );

    Int newIndex = GadgetComboBoxAddEntry(comboBox, text, color);
    GadgetComboBoxSetItemData(comboBox, newIndex, (void *)(intptr_t)theTechRespawnChoices[i]);
  }

  UpdateTechRespawnComboBox(comboBox, myGame, hostMayEdit);
}

void UpdateTechRespawnComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  comboBox->winEnable( hostMayEdit );

  Int itemCount = GadgetComboBoxGetLength(comboBox);
  for ( Int index = 0; index < itemCount; index++ )
  {
    if ( (Int)(intptr_t)GadgetComboBoxGetItemData(comboBox, index) == myGame->getTechRespawn() )
    {
      Int selected = -1;
      GadgetComboBoxGetSelectedPos( comboBox, &selected );
      if ( selected != index )
        GadgetComboBoxSetSelectedPos(comboBox, index, TRUE);
      return;
    }
  }

  // a host on a build with a longer list than ours
  GadgetComboBoxSetSelectedPos(comboBox, 0, TRUE);
}

Int TechRespawnFromComboBox(GameWindow *comboBox)
{
  Int selIndex = -1;
  GadgetComboBoxGetSelectedPos(comboBox, &selIndex);
  if ( selIndex < 0 )
    return 0;
  return (Int)(intptr_t)GadgetComboBoxGetItemData(comboBox, selIndex);
}

// -----------------------------------------------------------------------------
// Supply pile limit: how many players may gather from one pile at the same time, GitHub #30.
static const Int theSupplyPileLimitChoices[] = { 0, 1, 2, 3 };

void PopulateSupplyPileLimitComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  GadgetComboBoxReset(comboBox);

  Color color = comboBox->winGetEnabled() ? comboBox->winGetEnabledTextColor() : comboBox->winGetDisabledTextColor();
  for ( Int i = 0; i < (Int)(sizeof(theSupplyPileLimitChoices)/sizeof(theSupplyPileLimitChoices[0])); i++ )
  {
    UnicodeString text;
    if ( theSupplyPileLimitChoices[i] == 0 )
      text = TheGameText->fetch( "GUI:SupplyPileLimitOff" );
    else
      text.format( TheGameText->fetch( "GUI:SupplyPileLimitFormat" ), theSupplyPileLimitChoices[i] );

    Int newIndex = GadgetComboBoxAddEntry(comboBox, text, color);
    GadgetComboBoxSetItemData(comboBox, newIndex, (void *)(intptr_t)theSupplyPileLimitChoices[i]);
  }

  UpdateSupplyPileLimitComboBox(comboBox, myGame, hostMayEdit);
}

void UpdateSupplyPileLimitComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  comboBox->winEnable( hostMayEdit );

  Int itemCount = GadgetComboBoxGetLength(comboBox);
  for ( Int index = 0; index < itemCount; index++ )
  {
    if ( (Int)(intptr_t)GadgetComboBoxGetItemData(comboBox, index) == myGame->getSupplyPileLimit() )
    {
      Int selected = -1;
      GadgetComboBoxGetSelectedPos( comboBox, &selected );
      if ( selected != index )
        GadgetComboBoxSetSelectedPos(comboBox, index, TRUE);
      return;
    }
  }

  // a host on a build with a longer list than ours
  GadgetComboBoxSetSelectedPos(comboBox, 0, TRUE);
}

Int SupplyPileLimitFromComboBox(GameWindow *comboBox)
{
  return TechRespawnFromComboBox( comboBox ); // the same read: the selected entry's item data
}

// -----------------------------------------------------------------------------
// The network rooms' game speed, PLAYER_GAME_SPEED_PERCENTS as 1.0x, 1.25x, 1.5x, 2.0x of retail: the
// skirmish room's list, which the host picks from and a joiner sees greyed, following the host.
void PopulateGameSpeedComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  GadgetComboBoxReset(comboBox);

  Color color = comboBox->winGetEnabled() ? comboBox->winGetEnabledTextColor() : comboBox->winGetDisabledTextColor();
  for ( Int i = 0; i < PLAYER_GAME_SPEED_COUNT; i++ )
  {
    const Int speed = PLAYER_GAME_SPEED_PERCENTS[i];
    Int newIndex = GadgetComboBoxAddEntry(comboBox, GameSpeedText( speed ), color);
    GadgetComboBoxSetItemData(comboBox, newIndex, (void *)(intptr_t)speed);
  }

  UpdateGameSpeedComboBox(comboBox, myGame, hostMayEdit);
}

UnicodeString GameSpeedText(Int percent)
{
  UnicodeString text;
  // one decimal unless the second one counts, as the skirmish room writes them
  if ( percent % 10 == 0 )
    text.format( u"%d.%dx", percent / 100, ( percent % 100 ) / 10 );
  else
    text.format( u"%d.%02dx", percent / 100, percent % 100 );
  return text;
}

// The speed a player prefers for a match the server sets up (Quick Match, Play vs AI): the same list,
// always his to pick, percent selected without a selection message.
void PopulatePlayerGameSpeedComboBox(GameWindow *comboBox, Int percent)
{
  GadgetComboBoxReset(comboBox);
  const Color color = comboBox->winGetEnabledTextColor();
  for ( Int i = 0; i < PLAYER_GAME_SPEED_COUNT; i++ )
  {
    const Int speed = PLAYER_GAME_SPEED_PERCENTS[i];
    const Int row = GadgetComboBoxAddEntry(comboBox, GameSpeedText( speed ), color);
    GadgetComboBoxSetItemData(comboBox, row, (void *)(intptr_t)speed);
    if ( speed == percent )
      GadgetComboBoxSetSelectedPos(comboBox, row, TRUE);
  }
}

Int PlayerGameSpeedFromComboBox(GameWindow *comboBox, Int fallback)
{
  Int selIndex = -1;
  if ( comboBox )
    GadgetComboBoxGetSelectedPos(comboBox, &selIndex);
  if ( selIndex < 0 )
    return fallback;
  return ClampPlayerGameSpeedPercent( (Int)(intptr_t)GadgetComboBoxGetItemData(comboBox, selIndex) );
}

void UpdateGameSpeedComboBox(GameWindow *comboBox, GameInfo *myGame, Bool hostMayEdit)
{
  comboBox->winEnable( hostMayEdit );

  Int itemCount = GadgetComboBoxGetLength(comboBox);
  for ( Int index = 0; index < itemCount; index++ )
  {
    if ( (Int)(intptr_t)GadgetComboBoxGetItemData(comboBox, index) == myGame->getGameSpeedPercent() )
    {
      Int selected = -1;
      GadgetComboBoxGetSelectedPos( comboBox, &selected );
      if ( selected != index )
        GadgetComboBoxSetSelectedPos(comboBox, index, TRUE);
      return;
    }
  }
}

Int GameSpeedFromComboBox(GameWindow *comboBox, GameInfo *myGame)
{
  Int selIndex = -1;
  GadgetComboBoxGetSelectedPos(comboBox, &selIndex);
  if ( selIndex < 0 )
    return myGame->getDefaultGameSpeedPercent();
  return ClampPlayerGameSpeedPercent( (Int)(intptr_t)GadgetComboBoxGetItemData(comboBox, selIndex) );
}

// -----------------------------------------------------------------------------
// The lobby tab strip.
static GameWindow *theLobbySettingsPage = NULL;
static GameWindow *theLobbyAdvancedPage = NULL;
static GameWindow *theLobbyAdvancedTab = NULL;
static NameKeyType theLobbyAdvancedTabID = NAMEKEY_INVALID;
static GameWindow *theLobbyOtherWindow = NULL;
static GameWindow *theLobbySettingsTab = NULL;
static GameWindow *theLobbyOtherTab = NULL;
static NameKeyType theLobbySettingsTabID = NAMEKEY_INVALID;
static NameKeyType theLobbyOtherTabID = NAMEKEY_INVALID;
static GameWindow *theLobbyChatEntry = NULL;
static GameWindow *theLobbyChatSend = NULL;

// The three stock rooms supply the superweapon checkbox and the rules' existing message handlers.
// Keep the extension under the room so it shares their lifetime and host permissions.
enum ClassicRuleSection { RULES_MATCH, RULES_GAMEPLAY, RULES_PLAYERS, RULES_SECTION_COUNT };
struct ClassicRulePage
{
  const char *bodyName;
  const char *tabName;
  const char *caption;
  GameWindow *body;
  GameWindow *tab;
};

static ClassicRulePage classicRulePages[] = {
  { "AdvancedPageMatch", "AdvancedTabMatch", "GUI:AdvancedMatchTab", NULL, NULL },
  { "AdvancedPageGameplay", "AdvancedTabGameplay", "GUI:AdvancedGameplayTab", NULL, NULL },
  { "AdvancedPagePlayers", "AdvancedTabPlayers", "GUI:Players", NULL, NULL }
};
static ClassicRuleSection classicRuleSection = RULES_MATCH;
static Int classicMatchRows = 5;
static GameWindow *classicSeatLabels[CLASSIC_MAX_PLAYERS];
static NameKeyType theLobbyAdvancedCloseID = NAMEKEY_INVALID;

enum {
  ADV_WIDTH = 656, ADV_HEIGHT = 408, ADV_INSET = 16,
  ADV_TAB_Y = 51, ADV_TAB_GAP = 6, ADV_BODY_Y = 87,
  ADV_BODY_WIDTH = ADV_WIDTH - 2 * ADV_INSET, ADV_BODY_HEIGHT = ADV_HEIGHT - ADV_BODY_Y - ADV_INSET,
  ADV_TAB_WIDTH = (ADV_BODY_WIDTH - 2 * ADV_TAB_GAP) / 3,
  ADV_COLUMN = (ADV_BODY_WIDTH - 12) / 2, ADV_SECOND = ADV_BODY_WIDTH - ADV_COLUMN,
  ADV_ROWS_TOP = 36, ADV_ROWS_BOTTOM = ADV_BODY_HEIGHT - 8, ADV_FIELD_H = 26,
  ADV_SEAT_Y = 77, ADV_SEAT_PITCH = 27
};

static IRegion2D classicWindowRect(GameWindow *window)
{
  IRegion2D r;
  Int w, h;
  window->winGetScreenPosition(&r.lo.x, &r.lo.y);
  window->winGetSize(&w, &h);
  r.hi.x = r.lo.x + w;
  r.hi.y = r.lo.y + h;
  return r;
}

// The room also runs at 800x600. Keep body text at least 12 pixels there and scale the headings with it.
static GameFont *classicRuleFont(Int size, Bool bold = FALSE)
{
  const Int pixels = UIStyle::menuTextPixels(size, TheDisplay->getWidth(), TheDisplay->getHeight());
  return TheFontLibrary->getFont(AsciiString("Arial"), UIStyle::menuFontPoints(max(size*2/3, pixels)), bold);
}

static void selectClassicRuleSection(ClassicRuleSection section)
{
  TheWindowManager->winSetLoneWindow(NULL);
  classicRuleSection = section;
  for (Int i = 0; i < RULES_SECTION_COUNT; ++i)
    if (classicRulePages[i].body)
      classicRulePages[i].body->winHide(i != section);
}

static void showClassicAdvanced(Bool show)
{
  TheWindowManager->winSetLoneWindow(NULL);
  theLobbyAdvancedPage->winHide(!show);
  if (show) theLobbyAdvancedPage->winBringToTop();
  TheWindowManager->winSetFocus(show ? theLobbyAdvancedPage : theLobbyAdvancedTab);
}

static WindowMsgHandledType classicAdvancedInput(GameWindow *page, UnsignedInt msg,
                                                 WindowMsgData key, WindowMsgData state)
{
  // Treat idle pointer updates like the stock room. Handling them counts as a click outside
  // the active dropdown and folds it before the user can pick a row.
  if (msg == GWM_NONE || msg == GWM_MOUSE_POS) return MSG_IGNORED;
  // The room's Back key also acts on release. Consume that release here before restoring focus.
  if (msg == GWM_CHAR && key == KEY_ESC && BitTest(state, KEY_STATE_UP))
  {
    // Use the same close path so the room can save accepted match rules.
    if (GameWindow *close = TheWindowManager->winGetWindowFromId(page, theLobbyAdvancedCloseID))
      TheWindowManager->winSendSystemMsg(page, GBM_SELECTED, (WindowMsgData)close, theLobbyAdvancedCloseID);
    else
      showClassicAdvanced(FALSE);
  }
  return MSG_HANDLED;
}

static WindowMsgHandledType classicRuleComboInput(GameWindow *window, UnsignedInt msg,
                                                  WindowMsgData data1, WindowMsgData data2)
{
  // The stock field opens on release. Claim its press so the full-screen backdrop cannot grab it.
  if (msg == GWM_LEFT_DOWN) return MSG_HANDLED;
  return GadgetComboBoxInput(window, msg, data1, data2);
}

static WindowMsgHandledType classicAdvancedSystem(GameWindow *page, UnsignedInt msg,
                                                  WindowMsgData data1, WindowMsgData data2)
{
  const WindowMsgHandledType result = PassMessagesToParentSystem(page, msg, data1, data2);
  // Picking a row hides the list that held keyboard focus. Keep Escape in the open dialog.
  if (msg == GCM_SELECTED && !page->winIsHidden() && !TheWindowManager->winGetFocus())
    TheWindowManager->winSetFocus(page);
  return result;
}

static void drawClassicBackdrop(GameWindow *window, WinInstanceData *)
{
  const IRegion2D r = classicWindowRect(window);
  TheDisplay->drawFillRect(r.lo.x, r.lo.y, r.hi.x-r.lo.x, r.hi.y-r.lo.y, GameMakeColor(0, 0, 0, 158));
}

static void drawClassicAdvanced(GameWindow *window, WinInstanceData *)
{
  const IRegion2D r = classicWindowRect(window);
  const Int x = r.lo.x, y = r.lo.y, w = r.hi.x-x, h = r.hi.y-y;
  const Real scale = h / (Real)ADV_HEIGHT;
  const Color frame = UIStyle::menuColor(UIStyle::FRAME);
  TheDisplay->drawFillRect(x + 3*scale, y + 4*scale, w, h, GameMakeColor(0, 0, 0, 130));
  TheDisplay->drawFillRect(x, y, w, h, UIStyle::originalMenu() ? GameMakeColor(18, 17, 14, 255) : UIStyle::GROUND);
  TheDisplay->drawOpenRect(x, y, w, h, 1.0f, frame);
  TheDisplay->drawFillRect(x, y, w, max(1, (Int)(2*scale)), UIStyle::menuColor(UIStyle::EDGE_LIT));
  TheDisplay->drawFillRect(x, y + 43*scale, w, 1, frame);
}

static Int classicRuleRowEdge(Int row, Int count)
{
  return ADV_ROWS_TOP + row * (ADV_ROWS_BOTTOM - ADV_ROWS_TOP) / count;
}

static void drawClassicRuleTab(GameWindow *window, WinInstanceData *data)
{
  const IRegion2D r = classicWindowRect(window);
  const Bool selected = window == classicRulePages[classicRuleSection].tab;
  UIStyle::menuTab(r, NULL, selected, BitTest(data->getState(), WIN_STATE_HILITED));
  DisplayString *caption = data->getTextDisplayString();
  caption->setFont(window->winGetFont());
  Int w, h;
  caption->getSize(&w, &h);
  caption->draw((r.lo.x+r.hi.x-w)/2, (r.lo.y+r.hi.y-h)/2,
                selected ? UIStyle::menuColor(UIStyle::ACTIVE) : UIStyle::INK, UIStyle::SHADOW);
}

static void drawClassicRuleBody(GameWindow *window, WinInstanceData *)
{
  const IRegion2D r = classicWindowRect(window);
  const Real sx = (r.hi.x - r.lo.x) / (Real)ADV_BODY_WIDTH, sy = (r.hi.y - r.lo.y) / (Real)ADV_BODY_HEIGHT;
  const Color surface = UIStyle::originalMenu() ? GameMakeColor(30, 27, 21, 255) : UIStyle::CARD;
  const Color line = GameMakeColor(255, 255, 255, 26);
  const Bool players = window == classicRulePages[RULES_PLAYERS].body;
  const Int columns = players ? 1 : 2;
  for (Int i = 0; i < columns; ++i)
  {
    const Int x = r.lo.x + i*ADV_SECOND*sx, w = (players ? ADV_BODY_WIDTH : ADV_COLUMN)*sx;
    TheDisplay->drawFillRect(x, r.lo.y, w, r.hi.y-r.lo.y, surface);
    TheDisplay->drawOpenRect(x, r.lo.y, w, r.hi.y-r.lo.y, 1.0f, line);
    TheDisplay->drawFillRect(x + 12*sx, r.lo.y + (players ? ADV_SEAT_Y-3 : ADV_ROWS_TOP)*sy, w - 24*sx, 1, line);
    if (!players)
    {
      const Int rowCount = window == classicRulePages[RULES_MATCH].body ? classicMatchRows : (i == 0 ? 5 : 6);
      for (Int row = 1; row < rowCount; ++row)
        TheDisplay->drawFillRect(x + 12*sx, r.lo.y + classicRuleRowEdge(row, rowCount)*sy, w - 24*sx, 1,
                                 GameMakeColor(255, 255, 255, 12));
    }
  }
  if (players)
    for (Int seat = 0; seat < CLASSIC_MAX_PLAYERS; seat += 2)
      TheDisplay->drawFillRect(r.lo.x+1, r.lo.y + (ADV_SEAT_Y+seat*ADV_SEAT_PITCH)*sy,
          r.hi.x-r.lo.x-2, ADV_SEAT_PITCH*sy, GameMakeColor(255, 255, 255, 9));
}

static void drawSimulationTickTrack(GameWindow *window, WinInstanceData *)
{
  const IRegion2D r = classicWindowRect(window);
  const Int y = r.lo.y + HORIZONTAL_SLIDER_THUMB_POSITION + HORIZONTAL_SLIDER_THUMB_HEIGHT/2;
  TheDisplay->drawFillRect(r.lo.x, y-1, r.width(), 2, UIStyle::menuColor(UIStyle::MUTED));
}

static WindowMsgHandledType simulationTickSliderInput(GameWindow *window, UnsignedInt msg,
                                                      WindowMsgData data1, WindowMsgData data2)
{
  if (msg == GWM_LEFT_DOWN)
  {
    TheWindowManager->winSetFocus(window);
    return MSG_HANDLED;
  }
  if (msg == GWM_CHAR && (data2 & KEY_STATE_DOWN) && (data1 == KEY_LEFT || data1 == KEY_RIGHT))
  {
    const Int position = max(0, min(90, GadgetSliderGetPosition(window) + (data1 == KEY_RIGHT ? 2 : -2)));
    GadgetSliderSetPosition(window, position);
    TheWindowManager->winSendSystemMsg(window->winGetOwner(), GSM_SLIDER_TRACK, (WindowMsgData)window, position);
    return MSG_HANDLED;
  }
  return GadgetHorizontalSliderInput(window, msg, data1, data2);
}

static void placeSkirmishSpeedControls(GameWindow *slider, GameWindow *readout, Real sx)
{
  if (readout)
    readout->winSetSize((Int)(70*sx), classicWindowRect(readout).height());
  if (!slider || !slider->winGetParent()) return;
  slider->winSetInputFunc(simulationTickSliderInput);

  // The speed caption is unnamed in some WNDs. Even a NO_INPUT label can
  // intercept a click before it reaches the slider. Hit tests include both edges.
  IRegion2D track;
  slider->winGetRegion(&track);
  for (GameWindow *label = slider->winGetParent()->winGetChild(); label; label = label->winGetNext())
  {
    if (!(label->winGetStyle() & GWS_STATIC_TEXT) || !(label->winGetStatus() & WIN_STATUS_NO_INPUT))
      continue;
    IRegion2D box;
    label->winGetRegion(&box);
    if (box.lo.x < track.lo.x && box.hi.x >= track.lo.x &&
        box.lo.y < track.hi.y && box.hi.y > track.lo.y)
    {
      if (TheGameText) GadgetStaticTextSetText(label, TheGameText->fetch("GUI:SimulationTickRate"));
      label->winSetSize(track.lo.x-box.lo.x-1, box.height());
    }
  }
}

// The stock forms put the checkbox at the far right in Skirmish, mid-row on LAN, and before cash
// online. Use the measured caption and the adjacent stock widgets to reserve two distinct hit areas.
static void placeClassicAdvancedButton(GameWindow *button, GameWindow *limit, GameWindow *cash,
                                       GameWindow *cashLabel, GameWindow *map, Real sx)
{
  if (!limit) return;
  const IRegion2D box = classicWindowRect(limit), parent = classicWindowRect(limit->winGetParent());
  Int left = parent.lo.x + 4*sx, right = parent.hi.x - 4*sx;
  // A mod can center a narrower Select Map button above this row. Keep the
  // space originally reserved for the checkbox in that case.
  if (map) right = min(right, max(box.hi.x, classicWindowRect(map).hi.x));
  const Int gap = max(4, (Int)(5*sx));
  if (cash && classicWindowRect(cash).hi.x <= box.lo.x)
    left = max(left, classicWindowRect(cash).hi.x + gap);
  if (cashLabel && classicWindowRect(cashLabel).lo.x > box.lo.x)
    right = min(right, classicWindowRect(cashLabel).lo.x - gap);
  const Int height = box.hi.y-box.lo.y;
  DisplayString *caption = limit->winGetInstanceData()->getTextDisplayString();
  caption->setFont(limit->winGetFont());
  DisplayString *buttonCaption = button->winGetInstanceData()->getTextDisplayString();
  buttonCaption->setFont(button->winGetFont());
  // Use rendered extents, including glyph overhang at large point sizes.
  Int labelWidth, buttonTextWidth;
  caption->getSize(&labelWidth, NULL);
  buttonCaption->getSize(&buttonTextWidth, NULL);
  const Int buttonWidth = max((Int)(58*sx), buttonTextWidth + (Int)(8*sx));
  const Int checkWidth = max(1, min(labelWidth + height + 2, right-left-gap-buttonWidth));
  Int checkHeight = height;
  if (checkWidth < labelWidth + height + 2)
  {
    // The checkbox renderer reserves its full height before the first glyph.
    // Wrapping alone can still leave a long word under the Advanced button.
    caption->setWordWrap(max(1, checkWidth-height-2));
    GameFont *font = limit->winGetFont();
    while (font)
    {
      Int w, h;
      caption->getSize(&w, &h);
      checkHeight = max(height, h);
      if (w + checkHeight + 2 <= checkWidth || font->pointSize <= 8)
        break;
      font = TheFontLibrary->getFont(font->nameString, font->pointSize-1, font->bold);
      if (font) limit->winSetFont(font);
    }
  }
  const Int x = max(left, min(box.lo.x, right-checkWidth-gap-buttonWidth));
  limit->winSetPosition(x-parent.lo.x, box.lo.y-parent.lo.y - (checkHeight-height)/2);
  limit->winSetSize(checkWidth, checkHeight);
  const IRegion2D owner = classicWindowRect(button->winGetParent());
  button->winSetPosition(x+checkWidth+gap-owner.lo.x, box.lo.y-owner.lo.y);
  button->winSetSize(buttonWidth, height);
}

void CreateClassicLobbyControls(GameWindow *parent, const char *layoutFilename)
{
  if (!parent) return;
  const auto windowID = [&](const char *name) {
    AsciiString full;
    full.format("%s:%s", layoutFilename, name);
    return full;
  };
  const auto find = [&](const char *name) {
    return TheWindowManager->winGetWindowFromId(parent, NAMEKEY(windowID(name)));
  };
  const Bool skirmish = strcmp(layoutFilename, "SkirmishGameOptionsMenu.wnd") == 0;
  classicMatchRows = 6;
  Int width, height;
  parent->winGetSize(&width, &height);
  const Real sx = skirmish ? SkirmishLayout(width, height).scaleX : width / 800.0f;
  if (skirmish)
    placeSkirmishSpeedControls(find("SliderGameSpeed"), find("StaticTextGameSpeed"), sx);
  if (find("PageAdvancedRules")) return;
  const Real sy = height / 600.0f;
  const Real scale = min(sx, sy);
  const auto container = [&](GameWindow *owner, const char *name, Int x, Int y, Int w, Int h) {
    WinInstanceData data;
    data.m_style = GWS_USER_WINDOW;
    data.m_decoratedNameString = windowID(name);
    data.m_id = NAMEKEY(data.m_decoratedNameString);
    return TheWindowManager->winCreate(owner, WIN_STATUS_ENABLED | WIN_STATUS_HIDDEN,
        x, y, w, h, PassMessagesToParentSystem, &data);
  };
  GameWindow *page = container(parent, "PageAdvancedRules", 0, 0, width, height);
  page->winSetSystemFunc(classicAdvancedSystem);
  page->winSetInputFunc(classicAdvancedInput);
  page->winSetDrawFunc(drawClassicBackdrop);
  const Int dialogWidth = ADV_WIDTH*scale, dialogHeight = ADV_HEIGHT*scale;
  GameWindow *dialog = container(page, "AdvancedDialog", (width-dialogWidth)/2, (height-dialogHeight)/2, dialogWidth, dialogHeight);
  dialog->winSetDrawFunc(drawClassicAdvanced);
  dialog->winHide(FALSE);

  const auto makeControl = [&](GameWindow *owner, const char *name, const UnicodeString &text,
                                UnsignedInt style, Int x, Int y, Int w, Int h) -> GameWindow * {
    WinInstanceData data;
    data.m_decoratedNameString = windowID(name);
    data.m_id = NAMEKEY(data.m_decoratedNameString);
    data.m_style = style | GWS_MOUSE_TRACK;
    GameFont *font = classicRuleFont(UIStyle::MENU_TEXT_BODY);
    data.m_font = font;
    data.setText(text);
    const UnsignedInt status = WIN_STATUS_ENABLED;
    GameWindow *control = NULL;
    if (style == GWS_PUSH_BUTTON)
      control = TheWindowManager->gogoGadgetPushButton(owner, status, x*scale, y*scale, w*scale, h*scale, &data, font, TRUE);
    else if (style == GWS_HORZ_SLIDER)
    {
      SliderData slider = {};
      slider.minVal = 0; slider.maxVal = 90;
      control = TheWindowManager->gogoGadgetSlider(owner, status, x*scale, y*scale, w*scale, h*scale, &data, &slider, font, TRUE);
      control->winSetInputFunc(simulationTickSliderInput);
      control->winSetDrawFunc(drawSimulationTickTrack);
      UIStyle::setMenuKey(GadgetSliderGetThumb(control), FALSE);
    }
    else if (style == GWS_CHECK_BOX)
    {
      control = TheWindowManager->gogoGadgetCheckbox(owner, status, x*scale, y*scale, w*scale, h*scale, &data, font, TRUE);
      UIStyle::setMenuCheckBox(control);
      control->winSetFont(font);
    }
    else if (style == GWS_COMBO_BOX)
    {
      ComboBoxData combo = {};
      combo.maxDisplay = 8;
      combo.maxChars = 64;
      combo.entryData = NEW EntryData;
      memset(combo.entryData, 0, sizeof(EntryData));
      combo.entryData->maxTextLen = combo.maxChars;
      combo.listboxData = NEW ListboxData;
      memset(combo.listboxData, 0, sizeof(ListboxData));
      combo.listboxData->listLength = 10;
      combo.listboxData->columns = 1;
      combo.listboxData->scrollBar = TRUE;
      combo.listboxData->forceSelect = TRUE;
      control = TheWindowManager->gogoGadgetComboBox(owner, status, x*scale, y*scale, w*scale, h*scale, &data, &combo, font, TRUE);
      control->winSetInputFunc(classicRuleComboInput);
      GadgetComboBoxSetFont(control, font);
      UIStyle::setMenuComboBoxPinned(control);
      UIStyle::setMenuComboField(control);
      UIStyle::setMenuListBox(GadgetComboBoxGetListBox(control));
      GadgetComboBoxSetDropDownPitch(control, max(1, (Int)(24*scale)), (ADV_BODY_HEIGHT-y-h)*scale, y*scale);
    }
    else
    {
      TextData label = {};
      label.centeredVertically = TRUE;
      control = TheWindowManager->gogoGadgetStaticText(owner, status | WIN_STATUS_NO_INPUT,
          x*scale, y*scale, w*scale, h*scale, &data, &label, font, TRUE);
      control->winSetEnabledColor(0, WIN_COLOR_UNDEFINED);
      control->winSetEnabledBorderColor(0, WIN_COLOR_UNDEFINED);
      control->winSetEnabledTextColors(UIStyle::INK, UIStyle::SHADOW);
      GadgetStaticTextSetText(control, text);
    }
    return control;
  };
  const auto label = [&](GameWindow *owner, const char *name, const char *key, Int x, Int y,
                         Int w, Int h, Int fontSize, Color color, Bool bold) {
    GameWindow *text = makeControl(owner, name, TheGameText->fetch(key), GWS_STATIC_TEXT, x, y, w, h);
    GadgetStaticTextSetFont(text, classicRuleFont(fontSize, bold));
    text->winSetEnabledTextColors(color, UIStyle::SHADOW);
    return text;
  };
  GameWindow *limit = find("CheckboxLimitSuperweapons");
  GameWindow *advanced = makeControl(limit ? limit->winGetParent() : parent, "TabAdvancedRules",
      TheGameText->fetch("GUI:AdvancedMatchRules"), GWS_PUSH_BUTTON, 671, 336, 76, 24);
  UIStyle::setMenuKey(advanced, TRUE);
  advanced->winSetFont(classicRuleFont(UIStyle::MENU_TEXT_KEY, TRUE));
  advanced->winSetTooltip(TheGameText->fetch("TOOLTIP:AdvancedMatchRules"));
  advanced->winSetOwner(parent);
  placeClassicAdvancedButton(advanced, limit, find("ComboBoxStartingCash"), find("StartingCashLabel"), find("ButtonSelectMap"), sx);

  const Color accent = UIStyle::menuColor(UIStyle::ACTIVE);
  label(dialog, "LabelAdvancedRules", "GUI:AdvancedLobbyTitle", ADV_INSET, 7, 507, 31,
        UIStyle::MENU_TEXT_TITLE, accent, TRUE);
  GameWindow *close = makeControl(dialog, "ButtonAdvancedClose", TheGameText->fetch("GUI:Close"),
      GWS_PUSH_BUTTON, ADV_WIDTH-ADV_INSET-74, 11, 74, 23);
  UIStyle::setMenuKey(close, FALSE);
  close->winSetFont(classicRuleFont(UIStyle::MENU_TEXT_KEY, TRUE));
  GameWindow *bodies[RULES_SECTION_COUNT];
  for (Int i = 0; i < RULES_SECTION_COUNT; ++i)
  {
    const ClassicRulePage &section = classicRulePages[i];
    bodies[i] = container(dialog, section.bodyName, ADV_INSET*scale, ADV_BODY_Y*scale,
                          ADV_BODY_WIDTH*scale, ADV_BODY_HEIGHT*scale);
    bodies[i]->winSetDrawFunc(drawClassicRuleBody);
    GameWindow *tab = makeControl(dialog, section.tabName, TheGameText->fetch(section.caption), GWS_PUSH_BUTTON,
        ADV_INSET+i*(ADV_TAB_WIDTH+ADV_TAB_GAP), ADV_TAB_Y, ADV_TAB_WIDTH, 26);
    tab->winSetDrawFunc(drawClassicRuleTab);
    tab->winSetFont(classicRuleFont(UIStyle::MENU_TEXT_BODY, TRUE));
  }

  const auto check = [&](ClassicRuleSection section, const char *rule, Int x, Int y, Int w) {
    AsciiString name("CheckBox"), caption("GUI:"), tip("TOOLTIP:");
    name.concat(rule); caption.concat(rule); tip.concat(rule);
    GameWindow *control = makeControl(bodies[section], name.str(), TheGameText->fetch(caption),
                                       GWS_CHECK_BOX, x, y, w, ADV_FIELD_H);
    control->winSetTooltip(TheGameText->fetch(tip));
  };
  const auto choice = [&](const char *rule, const char *caption, Int x, Int y) {
    GameWindow *body = bodies[RULES_MATCH];
    AsciiString name("Label");
    name.concat(rule);
    label(body, name.str(), caption, x, y, 108, ADV_FIELD_H, UIStyle::MENU_TEXT_BODY, UIStyle::INK, FALSE);
    name = "ComboBox";
    name.concat(rule);
    makeControl(body, name.str(), UnicodeString::TheEmptyString, GWS_COMBO_BOX, x+114, y, ADV_COLUMN-142, ADV_FIELD_H);
  };
  const auto heading = [&](ClassicRuleSection section, const char *name, const char *key, Int x) {
    label(bodies[section], name, key, x, 4, ADV_COLUMN-28, 28,
          UIStyle::MENU_TEXT_ROW_FIGURE, accent, TRUE);
  };

  const Int left = 14, right = ADV_SECOND+14, inner = ADV_COLUMN-28;
  const auto rowY = [](Int row, Int count) {
    return (classicRuleRowEdge(row, count) + classicRuleRowEdge(row+1, count) - ADV_FIELD_H) / 2;
  };
  const auto matchY = [&](Int row) { return rowY(row, classicMatchRows); };
  heading(RULES_MATCH, "LabelAdvancedBattlefield", "GUI:OptionsGroupBattlefield", left);
  heading(RULES_MATCH, "LabelAdvancedLogistics", "GUI:AdvancedLogistics", right);
  choice("GameSpeed", "GUI:GameSpeed", left, matchY(0));
  choice("Superweapons", "GUI:Superweapons", left, matchY(skirmish ? 2 : 1));
  if (skirmish)
  {
    label(bodies[RULES_MATCH], "StaticTextSimulationTickRate", "GUI:SimulationTickRate", left, matchY(1), 146, ADV_FIELD_H, UIStyle::MENU_TEXT_BODY, UIStyle::INK, FALSE);
    makeControl(bodies[RULES_MATCH], "SliderSimulationTickRate", UnicodeString::TheEmptyString, GWS_HORZ_SLIDER, left+150, matchY(1), 87, ADV_FIELD_H);
    GameWindow *resetTicks = makeControl(bodies[RULES_MATCH], "ButtonResetSimulationTickRate", TheGameText->fetch("GUI:Reset"), GWS_PUSH_BUTTON, left+240, matchY(1), 44, ADV_FIELD_H);
    UIStyle::setMenuKey(resetTicks, FALSE);
    resetTicks->winSetFont(classicRuleFont(UIStyle::MENU_TEXT_BODY, TRUE));
  }
  if (!skirmish) choice("PeaceTime", "GUI:PeaceTimeLabel", left, matchY(2));
  check(RULES_MATCH, "UnitLimit", left, matchY(classicMatchRows-3), inner);
  check(RULES_MATCH, "DayNight", left, matchY(classicMatchRows-2), inner);
  check(RULES_MATCH, "ProRules", left, matchY(classicMatchRows-1), inner);
  choice("IncomeSharing", "GUI:IncomeSharing", right, matchY(0));
  choice("TechRespawn", "GUI:TechRespawn", right, matchY(1));
  choice("SupplyPileLimit", "GUI:SupplyPileLimit", right, matchY(2));
  check(RULES_MATCH, "SupplyRegrow", right, matchY(3), inner);
  check(RULES_MATCH, "AutomaticTunnelRouting", right, matchY(4), inner);

  heading(RULES_GAMEPLAY, "LabelAdvancedMovement", "GUI:AdvancedMovement", left);
  heading(RULES_GAMEPLAY, "LabelAdvancedSupport", "GUI:AdvancedSupport", right);
  static const char *const movement[] = { "EnhancedGridPath", "EnhancedGroupSteering", "EnhancedRallyOrders",
                                          "EnhancedProjectileFlight", "EnhancedAircraftFlight", "NormalizedTunnelHealing" };
  static const char *const support[] = { "WorkerReturnToSupply", "AutoBuilding", "RepeatProduction",
                                         "CashTransfer", "SharedExperience", "ExperienceHealing" };
  for (Int i = 0; i < (Int)ARRAY_SIZE(movement); ++i)
    check(RULES_GAMEPLAY, movement[i], left, rowY(i, ARRAY_SIZE(movement)), inner);
  for (Int i = 0; i < (Int)ARRAY_SIZE(support); ++i)
    check(RULES_GAMEPLAY, support[i], right, rowY(i, ARRAY_SIZE(support)), inner);

  GameWindow *players = bodies[RULES_PLAYERS];
  check(RULES_PLAYERS, "EnhancedStrategicAI", left, 3, 238);
  check(RULES_PLAYERS, "EnhancedAIEarnings", 256, 3, 268);
  label(players, "LabelAdvancedPersonalityHelp", "GUI:AdvancedPersonalityHelp", left, 30, ADV_BODY_WIDTH-28, 18,
        UIStyle::MENU_TEXT_HINT, UIStyle::menuColor(UIStyle::MUTED), FALSE);
  const Int personalityX = 256, handicapX = 484;
  label(players, "LabelAdvancedPlayers", "GUI:Players", left, 51, 223, 22, UIStyle::MENU_TEXT_BODY, accent, TRUE);
  label(players, "LabelAdvancedPersonality", "GUI:AIPersona", personalityX, 51, 204, 22, UIStyle::MENU_TEXT_BODY, accent, TRUE);
  label(players, "LabelAdvancedHandicap", "GUI:Handicap", handicapX, 51, 126, 22, UIStyle::MENU_TEXT_BODY, accent, TRUE);
  for (Int seat = 0; seat < CLASSIC_MAX_PLAYERS; ++seat)
  {
    const Int y = ADV_SEAT_Y+seat*ADV_SEAT_PITCH+3;
    AsciiString name;
    name.format("LabelAIPersona%d", seat);
    makeControl(players, name.str(), UnicodeString::TheEmptyString, GWS_STATIC_TEXT, left, y, 228, 21);
    name.format("ComboBoxAIPersona%d", seat);
    makeControl(players, name.str(), UnicodeString::TheEmptyString, GWS_COMBO_BOX, personalityX, y, 204, 21);
    name.format("ComboBoxHandicap%d", seat);
    makeControl(players, name.str(), UnicodeString::TheEmptyString, GWS_COMBO_BOX, handicapX, y, 126, 21);
  }
  bodies[RULES_MATCH]->winHide(FALSE);
}

// The stock two-state checkbox edits the same recorded restriction as Advanced's three-state list.
Bool ClassicLobbySuperweaponClicked(GameWindow *control, GameWindow *combo)
{
  if (!control || !combo || !control->winGetEnabled()) return FALSE;
  const AsciiString name = TheNameKeyGenerator->keyToName((NameKeyType)control->winGetWindowId());
  if (!name.endsWith(":CheckboxLimitSuperweapons")) return FALSE;
  const Int restriction = GadgetCheckBoxIsChecked(control) ? SUPERWEAPONS_LIMIT : SUPERWEAPONS_ALLOW;
  for (Int i = 0; i < GadgetComboBoxGetLength(combo); ++i)
    if ((Int)(intptr_t)GadgetComboBoxGetItemData(combo, i) == restriction)
    {
      GadgetComboBoxSetSelectedPos(combo, i, TRUE);
      break;
    }
  return TRUE;
}

static void showLobbySettings( Bool settings )
{
  if ( theLobbySettingsPage == NULL )
    return;

  theLobbySettingsPage->winHide( !settings );
  if (theLobbyAdvancedPage) theLobbyAdvancedPage->winHide(TRUE);
  if (theLobbyAdvancedTab) theLobbyAdvancedTab->winEnable(TRUE);
  if (theLobbyOtherWindow) theLobbyOtherWindow->winHide( settings );
  // the chat's line to write in and its SEND go with it
  if ( theLobbyChatEntry )
    theLobbyChatEntry->winHide( settings );
  if ( theLobbyChatSend )
    theLobbyChatSend->winHide( settings );
  // the tab you are on is the disabled one, which is the only tab feedback there is without
  // artwork nobody drew
  theLobbySettingsTab->winEnable( !settings );
  if (theLobbyOtherTab) theLobbyOtherTab->winEnable( settings );
}

void InitLobbyTabs(GameWindow *parent, const char *layoutFilename,
                   const char *otherTabName, const char *otherWindowName)
{
  AsciiString name;

  name.format("%s:PageAdvancedRules", layoutFilename);
  theLobbyAdvancedPage = TheWindowManager->winGetWindowFromId(parent, TheNameKeyGenerator->nameToKey(name));
  name.format("%s:TabAdvancedRules", layoutFilename);
  theLobbyAdvancedTabID = TheNameKeyGenerator->nameToKey(name);
  theLobbyAdvancedTab = TheWindowManager->winGetWindowFromId(parent, theLobbyAdvancedTabID);

  name.format( "%s:%s", layoutFilename, "PageLobbySettings" );
  theLobbySettingsPage = TheWindowManager->winGetWindowFromId( parent, TheNameKeyGenerator->nameToKey( name ) );

  name.format( "%s:%s", layoutFilename, "TabLobbySettings" );
  theLobbySettingsTabID = TheNameKeyGenerator->nameToKey( name );
  theLobbySettingsTab = TheWindowManager->winGetWindowFromId( parent, theLobbySettingsTabID );

  name.format( "%s:%s", layoutFilename, otherTabName );
  theLobbyOtherTabID = TheNameKeyGenerator->nameToKey( name );
  theLobbyOtherTab = TheWindowManager->winGetWindowFromId( parent, theLobbyOtherTabID );

  name.format( "%s:%s", layoutFilename, otherWindowName );
  theLobbyOtherWindow = TheWindowManager->winGetWindowFromId( parent, TheNameKeyGenerator->nameToKey( name ) );
  name.format( "%s:TextEntryChat", layoutFilename );
  theLobbyChatEntry = TheWindowManager->winGetWindowFromId( parent, TheNameKeyGenerator->nameToKey( name ) );
  name.format( "%s:ButtonEmote", layoutFilename );
  theLobbyChatSend = TheWindowManager->winGetWindowFromId( parent, TheNameKeyGenerator->nameToKey( name ) );

  // A player whose Window/Menus copy is older than his exe gets a lobby without the tabs rather
  // than one he cannot click; layouts are not in the multiplayer checksum, so that copy joins games.
  if ( theLobbySettingsPage == NULL || theLobbySettingsTab == NULL )
  {
    DEBUG_LOG(("InitLobbyTabs: %s has no tab strip; the settings stay where the layout put them\n",
               layoutFilename));
    name.format("%s:ButtonAdvancedClose", layoutFilename);
    theLobbyAdvancedCloseID = NAMEKEY(name);

    // The shell keeps the room's windows through a match, but ShutdownLobbyTabs releases
    // their pointers. Bind the dialog on every init, including a return from the score screen.
    if (theLobbyAdvancedPage)
    {
      const auto find = [&](const char *control) {
        name.format("%s:%s", layoutFilename, control);
        return TheWindowManager->winGetWindowFromId(theLobbyAdvancedPage, NAMEKEY(name));
      };
      for (Int i = 0; i < RULES_SECTION_COUNT; ++i)
      {
        ClassicRulePage &section = classicRulePages[i];
        section.body = find(section.bodyName);
        section.tab = find(section.tabName);
        if (section.body && !section.body->winIsHidden())
          classicRuleSection = (ClassicRuleSection)i;
      }
      for (Int seat = 0; seat < CLASSIC_MAX_PLAYERS; ++seat)
      {
        name.format("%s:LabelAIPersona%d", layoutFilename, seat);
        classicSeatLabels[seat] = TheWindowManager->winGetWindowFromId(theLobbyAdvancedPage, NAMEKEY(name));
      }
    }
    return;
  }

  showLobbySettings( theLobbyOtherWindow == NULL );
}

Bool LobbyTabClicked(NameKeyType controlID)
{
  if (theLobbySettingsPage == NULL)
  {
    if (theLobbyAdvancedPage && (controlID == theLobbyAdvancedTabID || controlID == theLobbyAdvancedCloseID))
    {
      showClassicAdvanced(controlID == theLobbyAdvancedTabID);
      return TRUE;
    }
    for (Int i = 0; i < RULES_SECTION_COUNT; ++i)
    {
      GameWindow *tab = classicRulePages[i].tab;
      if (tab && classicRulePages[i].body && controlID == tab->winGetWindowId())
      {
        selectClassicRuleSection((ClassicRuleSection)i);
        TheWindowManager->winSetFocus(theLobbyAdvancedPage);
        return TRUE;
      }
    }
    return FALSE;
  }

  if (controlID == theLobbyAdvancedTabID && theLobbyAdvancedPage && theLobbyAdvancedTab)
  {
    showLobbySettings(TRUE);
    theLobbySettingsPage->winHide(TRUE);
    theLobbySettingsTab->winEnable(TRUE);
    theLobbyAdvancedPage->winHide(FALSE);
    theLobbyAdvancedTab->winEnable(FALSE);
    return TRUE;
  }

  if ( controlID == theLobbySettingsTabID )
  {
    showLobbySettings( TRUE );
    return TRUE;
  }

  if ( controlID == theLobbyOtherTabID )
  {
    showLobbySettings( FALSE );
    return TRUE;
  }

  return FALSE;
}

void ShutdownLobbyTabs(void)
{
  for (Int i = 0; i < RULES_SECTION_COUNT; ++i)
    classicRulePages[i].body = classicRulePages[i].tab = NULL;
  for (Int i = 0; i < CLASSIC_MAX_PLAYERS; ++i)
    classicSeatLabels[i] = NULL;
  theLobbySettingsPage = NULL;
  theLobbyAdvancedPage = NULL;
  theLobbyAdvancedTab = NULL;
  theLobbyAdvancedTabID = NAMEKEY_INVALID;
  theLobbyAdvancedCloseID = NAMEKEY_INVALID;
  theLobbyOtherWindow = NULL;
  theLobbySettingsTab = NULL;
  theLobbyOtherTab = NULL;
  theLobbySettingsTabID = NAMEKEY_INVALID;
  theLobbyOtherTabID = NAMEKEY_INVALID;
  theLobbyChatEntry = NULL;
  theLobbyChatSend = NULL;
}

// -----------------------------------------------------------------------------

// The personality box stands under a computer's level and only a computer's seat shows it (the room
// look places both); it goes with the seat's army box, which a map list over the seats hides.
// Both are kept by the layout's row, and the row is found from the personality box itself: a
// skirmish room hands its boxes over by seat, and after the room's seat visuals shut down
// theSeatRow says seat 20 is on row 20, which has no army box (report 5025).
static GameWindow *thePersonaRowBox[MAX_SLOTS];
static GameWindow *thePersonaSeatArmy[MAX_SLOTS];
// the arrays above and the seat windows below are kept by the layout's row; this says which row a
// seat is on (SetLobbySeatRows)
static Int theSeatRow[MAX_SLOTS];

static void resetSeatRows(void)
{
	for (Int i = 0; i < MAX_SLOTS; ++i)
		theSeatRow[i] = i;
}

void SetLobbySeatRows(const Int seatRow[])
{
	for (Int i = 0; i < MAX_SLOTS; ++i)
		theSeatRow[i] = seatRow[i];
}

static GameWindow *findSeatWindow(GameWindow *parent, const char *layoutFilename, const char *name, Int seat)
{
	AsciiString full;
	full.format("%s:%s%d", layoutFilename, name, seat);
	return TheWindowManager->winGetWindowFromId(parent, NAMEKEY(full));
}

static void measurePersonaSeat(GameWindow *parent, const char *layoutFilename, GameWindow *persona, Int row)
{
	thePersonaRowBox[row] = persona;
	thePersonaSeatArmy[row] = findSeatWindow(parent, layoutFilename, "ComboBoxPlayerTemplate", row);
}

/// the army box on the personality box's own row, NULL when the layout has none
static GameWindow *personaArmyBox(GameWindow *persona)
{
	for (Int row = 0; row < MAX_SLOTS; ++row)
		if (thePersonaRowBox[row] == persona)
			return thePersonaSeatArmy[row];
	return NULL;
}

static UnicodeString personaTooltip(Int persona)
{
	AsciiString label;
	label.format("GUI:AIPersonaTooltip%s", aiPersonalityName((AIPersonality)persona));
	return TheGameText->fetch(label);
}

// the box's own text, its arrow and its edit field all say what the picked personality does
static void personaComboTooltip(GameWindow *window, WinInstanceData *, UnsignedInt)
{
	GameWindow *combo = BitTest(window->winGetStyle(), GWS_COMBO_BOX) ? window : window->winGetParent();
	Int pos = 0;
	GadgetComboBoxGetSelectedPos(combo, &pos);
	TheMouse->setCursorTooltip(personaTooltip((Int)(intptr_t)GadgetComboBoxGetItemData(combo, pos)));
}

// an open list says what the line under the pointer does
static void personaListTooltip(GameWindow *listBox, WinInstanceData *, UnsignedInt mouse)
{
	Int row, col;
	GadgetListBoxGetEntryBasedOnXY(listBox, LOLONGTOSHORT(mouse), HILONGTOSHORT(mouse), row, col);
	if (row == -1 || col == -1)
		return;
	TheMouse->setCursorTooltip(personaTooltip((Int)(intptr_t)GadgetListBoxGetItemData(listBox, row, col)), 0);
}

// the line that shows a seat's personality; one the list does not offer shows as its nearest
static Int personaComboPos(GameWindow *combo, Int persona)
{
	const Int shown = aiPersonalityOffered((AIPersonality)persona);
	for (Int pos = GadgetComboBoxGetLength(combo) - 1; pos > 0; --pos)
		if ((Int)(intptr_t)GadgetComboBoxGetItemData(combo, pos) == shown)
			return pos;
	return 0;	// Normal heads the list
}

void InitAIPersonaComboBoxes(GameWindow *parent, const char *layoutFilename,
														 GameWindow *comboPersona[], NameKeyType comboPersonaID[])
{
	resetSeatRows();
	for (Int i = 0; i < MAX_SLOTS; ++i)
		thePersonaRowBox[i] = thePersonaSeatArmy[i] = NULL;	// the last screen's windows are gone
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		AsciiString name;
		name.format("%s:ComboBoxAIPersona%d", layoutFilename, i);
		comboPersonaID[i] = NAMEKEY(name);
		comboPersona[i] = TheWindowManager->winGetWindowFromId(parent, comboPersonaID[i]);
		if (!comboPersona[i])
			continue;	// a layout from before the column
		measurePersonaSeat(parent, layoutFilename, comboPersona[i], i);

		// make room for the whole list before the first add, as PopulatePlayerSlotComboBox does
		GameWindow *listBox = GadgetComboBoxGetListBox(comboPersona[i]);
		ListboxData *listData = (ListboxData *)listBox->winGetUserData();
		if (listData->listLength < AIPERSONA_COUNT)
			GadgetListBoxSetListLength(listBox, AIPERSONA_COUNT);
		// sixteen lines from a lower seat ran off the bottom of the screen; eight and a scroll bar
		GadgetComboBoxSetMaxDisplay(comboPersona[i], min((Int)AIPERSONA_COUNT, 8));
		comboPersona[i]->winSetTooltipFunc(personaComboTooltip);
		GadgetComboBoxGetEditBox(comboPersona[i])->winSetTooltipFunc(personaComboTooltip);
		GadgetComboBoxGetDropDownButton(comboPersona[i])->winSetTooltipFunc(personaComboTooltip);
		listBox->winSetTooltipFunc(personaListTooltip);

		GadgetComboBoxReset(comboPersona[i]);
		const Color color = comboPersona[i]->winGetEnabledTextColor();
		for (Int p = 0; p < AIPERSONA_COUNT; ++p)
		{
			if (aiPersonalityOffered((AIPersonality)p) != p)
				continue;
			AsciiString label;
			label.format("GUI:AIPersona%s", aiPersonalityName((AIPersonality)p));
			Int index = GadgetComboBoxAddEntry(comboPersona[i], TheGameText->fetch(label), color);
			GadgetComboBoxSetItemData(comboPersona[i], index, (void *)(intptr_t)p);
		}
		GadgetComboBoxSetSelectedPos(comboPersona[i], 0, TRUE);	// Normal
	}
}

void UpdateAIPersonaComboBoxes(GameInfo *myGame, GameWindow *comboPersona[])
{
	if (!AreSlotListUpdatesEnabled())
		return;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		if (!comboPersona[i])
			continue;
		const GameSlot *slot = myGame->getConstSlot(i);
		// a takeover seat has no AI behind it, so nothing for a personality to steer
		const Bool computer = slot->isAI() && !slot->isTakeover() && myGame->isMatchRuleEnabled(MATCH_RULE_ENHANCED_STRATEGIC_AI);
		// the personality goes with the seat's army box, which ShowUnderlyingGUIElements hides while a
		// map list lies over the seats, so a network update then cannot bring it back through the list
		GameWindow *army = personaArmyBox(comboPersona[i]);
    GameWindow *label = i < CLASSIC_MAX_PLAYERS && comboPersona[i]->winGetParent() == classicRulePages[RULES_PLAYERS].body
                        ? classicSeatLabels[i] : NULL;
    const Bool advanced = comboPersona[i]->winGetParent() == theLobbyAdvancedPage;
    if (label)
    {
      UnicodeString seat;
      seat.format(u"%d   ", i+1);
      seat.concat(slot->isHuman() ? slot->getName() : SlotStateName(slot->getState(), slot->getAIRating()));
      const UnicodeString shown = GadgetStaticTextGetText(label);
      if (seat != shown)
      {
        Int w, h;
        label->winGetSize(&w, &h);
        seat = UIStyle::fitName(seat, label->winGetFont(), w);
        if (seat != shown) GadgetStaticTextSetText(label, seat);
      }
      const Color ink = slot->isOccupied() ? UIStyle::INK : UIStyle::menuColor(UIStyle::MUTED);
      if (label->winGetEnabledTextColor() != ink) label->winSetEnabledTextColors(ink, UIStyle::SHADOW);
      comboPersona[i]->winHide(!slot->isAI() || slot->isTakeover());
    }
    else
      comboPersona[i]->winHide(!advanced && (!computer || (army && army->winIsHidden())));
    comboPersona[i]->winEnable(computer && myGame->amIHost());
		// the room lays the player box out over the personality itself (the room look); a Direct
		// Strike lobby lies over both
		if (!computer)
			continue;
		Int pos = -1;
		GadgetComboBoxGetSelectedPos(comboPersona[i], &pos);
		const Int want = personaComboPos(comboPersona[i], slot->getAIPersonality());
		if (pos != want)
			GadgetComboBoxSetSelectedPos(comboPersona[i], want, TRUE);
	}
}

Bool HandleAIPersonaSelection(GameInfo *myGame, GameWindow *comboPersona[], NameKeyType comboPersonaID[],
															NameKeyType controlID)
{
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		if (!comboPersona[i] || controlID != comboPersonaID[i])
			continue;
		Int pos = -1;
		GadgetComboBoxGetSelectedPos(comboPersona[i], &pos);
		GameSlot *slot = myGame->getSlot(i);
		// Random goes into the slot as Random; the AI draws the real one from the logic stream
		const Int persona = (Int)(intptr_t)GadgetComboBoxGetItemData(comboPersona[i], pos);
		if (!myGame->amIHost() || !slot->isAI() || !myGame->isMatchRuleEnabled(MATCH_RULE_ENHANCED_STRATEGIC_AI)
			|| persona == slot->getAIPersonality())
			return FALSE;
		const Int was = slot->getAIPersonality();
		slot->setAIPersonality(persona);
		// an options string past the LAN budget comes back empty and is never sent: the host would
		// start with a persona nobody else has, so the pick does not stand
		if (GameInfoToAsciiString(myGame).isEmpty())
		{
			slot->setAIPersonality(was);
			GadgetComboBoxSetSelectedPos(comboPersona[i], personaComboPos(comboPersona[i], was), TRUE);
			return FALSE;
		}
		return TRUE;
	}
	return FALSE;
}

// -----------------------------------------------------------------------------

// the box's lines run 100, 90 ... 10
static Int handicapComboPos(Int handicap)
{
	return (HANDICAP_FULL - handicap) / HANDICAP_STEP;
}

void InitHandicapComboBoxes(GameWindow *parent, const char *layoutFilename,
														GameWindow *comboHandicap[], NameKeyType comboHandicapID[])
{
	const Int lines = HANDICAP_FULL / HANDICAP_STEP;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		AsciiString name;
		name.format("%s:ComboBoxHandicap%d", layoutFilename, i);
		comboHandicapID[i] = NAMEKEY(name);
		comboHandicap[i] = TheWindowManager->winGetWindowFromId(parent, comboHandicapID[i]);
		if (!comboHandicap[i])
			continue;	// a layout from before the column

		GameWindow *listBox = GadgetComboBoxGetListBox(comboHandicap[i]);
		ListboxData *listData = (ListboxData *)listBox->winGetUserData();
		if (listData->listLength < lines)
			GadgetListBoxSetListLength(listBox, lines);
		GadgetComboBoxSetMaxDisplay(comboHandicap[i], min(lines, 8));	// as the personality box, for the lower seats

		GadgetComboBoxReset(comboHandicap[i]);
		const Color color = comboHandicap[i]->winGetEnabledTextColor();
		for (Int handicap = HANDICAP_FULL; handicap >= HANDICAP_STEP; handicap -= HANDICAP_STEP)
		{
			UnicodeString label;
			label.format(u"%d%%", handicap);
			Int index = GadgetComboBoxAddEntry(comboHandicap[i], label, color);
			GadgetComboBoxSetItemData(comboHandicap[i], index, (void *)(intptr_t)handicap);
		}
		GadgetComboBoxSetSelectedPos(comboHandicap[i], handicapComboPos(HANDICAP_FULL), TRUE);
		comboHandicap[i]->winEnable(FALSE);	// until UpdateHandicapComboBoxes knows whose seat it is
	}
}

void UpdateHandicapComboBoxes(GameInfo *myGame, GameWindow *comboHandicap[], GameWindow *comboTeam[])
{
	if (!AreSlotListUpdatesEnabled())
		return;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		if (!comboHandicap[i])
			continue;
		if (classicRulePages[RULES_PLAYERS].body && comboHandicap[i]->winGetParent() == classicRulePages[RULES_PLAYERS].body)
			comboHandicap[i]->winHide(!myGame->getConstSlot(i)->isOccupied());
		comboHandicap[i]->winEnable(comboTeam[i] && BitTest(comboTeam[i]->winGetStatus(), WIN_STATUS_ENABLED));
		const Int wanted = handicapComboPos(myGame->getConstSlot(i)->getHandicap());
		Int pos = -1;
		GadgetComboBoxGetSelectedPos(comboHandicap[i], &pos);
		if (pos != wanted)
			GadgetComboBoxSetSelectedPos(comboHandicap[i], wanted, TRUE);
	}
}

Int HandleHandicapSelection(GameInfo *myGame, GameWindow *comboHandicap[], NameKeyType comboHandicapID[],
														NameKeyType controlID)
{
	// setting a box's selection sends this too, and filling the boxes at init is no pick
	if (!AreSlotListUpdatesEnabled())
		return 0;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		if (!comboHandicap[i] || controlID != comboHandicapID[i])
			continue;
		Int pos = -1;
		GadgetComboBoxGetSelectedPos(comboHandicap[i], &pos);
		GameSlot *slot = myGame->getSlot(i);
		const Int was = slot->getHandicap();
		const Int handicap = (Int)(intptr_t)GadgetComboBoxGetItemData(comboHandicap[i], pos);
		if (handicap == was)
			return 0;
		// A guest's slot takes it from the host's list. Written here, a start already on its way would
		// have this seat play a handicap nobody else ever saw.
		if (!myGame->amIHost())
			return handicap;
		slot->setHandicap(handicap);
		// an options string past the LAN budget comes back empty and is never sent
		if (GameInfoToAsciiString(myGame).isEmpty())
		{
			slot->setHandicap(was);
			GadgetComboBoxSetSelectedPos(comboHandicap[i], handicapComboPos(was), TRUE);
			return 0;
		}
		return handicap;
	}
	return 0;
}

// -----------------------------------------------------------------------------

static GameWindow *theSeatCard[MAX_SLOTS];
static GameWindow *theSeatBar[MAX_SLOTS];
static GameWindow *theSeatSwatch[MAX_SLOTS];
static GameWindow *theSeatTeam[MAX_SLOTS];
static Bool theSeatsShowReady;

// The eight player colours (gold, red, blue, green, orange, sky blue, purple, pink) take every bright
// hue, so the teams go by lightness as much as hue: white, black, brown and a dark teal.  Even with
// no colour vision at all white, teal, brown and black come out as four different greys, and the
// spot's number stays besides.
static const Color theTeamColors[] =
{
	GameMakeColor(245, 245, 245, 255),
	GameMakeColor(16, 16, 20, 255),
	GameMakeColor(150, 88, 30, 255),
	GameMakeColor(0, 128, 128, 255),
};
static const Color theSeatEmptyColor = GameMakeColor(48, 54, 76, 255);
static const Color theSeatUnpickedColor = GameMakeColor(128, 128, 128, 255);
// a card is UIStyle's panel in its frame, the host's framed in gold; ready is a state of its own
static const Color theCardReadyColor = GameMakeColor(22, 74, 40, 210);

Color LobbyTeamColor(Int team)
{
	return team >= 0 && team < (Int)ARRAY_SIZE(theTeamColors) ? theTeamColors[team] : theSeatEmptyColor;
}

Color LobbySeatColor(const GameSlot *slot)
{
	if (!slot->isOccupied())
		return theSeatEmptyColor;
	if (slot->getColor() >= 0 && slot->getColor() < TheMultiplayerSettings->getNumColors())
		return TheMultiplayerSettings->getColor(slot->getColor())->getColor();
	return theSeatUnpickedColor;
}

// WCAG's relative luminance of one 0-255 channel
static Real linearChannel(Int channel)
{
	const Real c = channel / 255.0f;
	return c <= 0.03928f ? c / 12.92f : (Real)pow((c + 0.055f) / 1.055f, 2.4f);
}

Color LobbyTextColorOn(Color fill)
{
	UnsignedByte r, g, b, a;
	GameGetColorComponents(fill, &r, &g, &b, &a);
	const Real luminance = 0.2126f * linearChannel(r) + 0.7152f * linearChannel(g) + 0.0722f * linearChannel(b);
	// black on it beats white on it in contrast exactly when the luminance is over about 0.179
	const Real blackContrast = (luminance + 0.05f) / 0.05f;
	const Real whiteContrast = 1.05f / (luminance + 0.05f);
	return blackContrast > whiteContrast ? GameMakeColor(0, 0, 0, 255) : GameMakeColor(255, 255, 255, 255);
}

void LobbyStartSpotFill(Int x, Int y, Int width, Int height, Color fill)
{
	// both halves are cut from EA's PlayerStart cell (Tools/lobby_spot.py), so they lie on it pixel for
	// pixel: the white middle multiplied by the colour, then the ring over it untinted, its inner edge
	// fading into the colour as it faded into the black
	TheDisplay->drawImage(TheMappedImageCollection->findImageByName("ReforgedLobbySpot"), x, y, x + width, y + height, fill);
	TheDisplay->drawImage(TheMappedImageCollection->findImageByName("ReforgedLobbySpotRing"), x, y, x + width, y + height);
}

// A colour swatch drawn as one of the rules page's check boxes: their own empty box, and the colour
// inside its hole with the same room on all four sides.
static void drawSwatch(GameWindow *window, WinInstanceData *instData)
{
	Int x, y, width, height;
	window->winGetScreenPosition(&x, &y);
	window->winGetSize(&width, &height);
	LobbySwatchFill(x, y, width, height, window->winGetEnabledColor(0));
}

void LobbySwatchFill(Int x, Int y, Int width, Int height, Color fill)
{
	TheDisplay->drawImage(TheMappedImageCollection->findImageByName("Active-Unchecked"), x, y, x + width, y + height);
	// the art is a 22 pixel cell whose black hole runs from 3 to 17 on both axes, up and left of the
	// middle because the drop shadow takes the last two; each edge is rounded on its own so the hole
	// is found again at whatever size the room was scaled to
	const Int CELL = 22, HOLE_START = 3, HOLE_END = 17;
	const Int holeLeft = x + (HOLE_START * width + CELL / 2) / CELL;
	const Int holeRight = x + (HOLE_END * width + CELL / 2) / CELL;
	const Int holeTop = y + (HOLE_START * height + CELL / 2) / CELL;
	const Int holeBottom = y + (HOLE_END * height + CELL / 2) / CELL;
	const Int gap = max(1, min(holeRight - holeLeft, holeBottom - holeTop) / 8);
	TheDisplay->drawFillRect(holeLeft + gap, holeTop + gap, holeRight - holeLeft - 2 * gap,
		holeBottom - holeTop - 2 * gap, fill);
}

void DrawMapListTab(GameWindow *window, WinInstanceData *instData)
{
	// the menu's tab, a list tab's count after its name (MapPicker.cpp)
	MapPickerDrawTab(window, instData);
}

// The Random tab ------------------------------------------------------------------------------
// Tools/mapselect_layout.py clones its windows into all three pickers under the same names.  The
// choice outlives the picker in RandomMap.ini; the windows go with it.  Nothing is generated until
// Accept: the preview shows the shipped map a template row names.

void positionStartSpots(AsciiString mapName, GameWindow *buttonMapStartPositions[], GameWindow *mapWindow);

static const char *const theRandomMapPrefsFile = "RandomMap.ini";

static const char *theRandomLayout = NULL;
static GameWindow *theRandomParent = NULL;
static GameWindow *theRandomTab = NULL;					// NULL while no picker is open
static GameWindow *theListTabs[2] = { NULL, NULL };	// Official, Unofficial
static GameWindow *theMapListWindow = NULL;
static GameWindow *theTemplateList = NULL;
static GameWindow *theSizeButtons[RANDOM_MAP_SIZE_COUNT];
static std::vector<GameWindow *> theRandomPanel;		// everything the tab shows in the list's place
static GameWindow *theRandomPreview = NULL;
static GameWindow **theRandomStartSpots = NULL;
static const GameInfo *theRandomRoom = NULL;

static Bool theRandomTabOpen = FALSE;
static AsciiString theRandomTemplate;					// a MapCache key; empty lets the generator pick
static Int theRandomSize = RANDOM_MAP_SIZE_NORMAL;
static std::vector<AsciiString> theTemplates;			// the template list's rows; item data is the index
static UnsignedInt theRolls = 0;

/// Who a generated map is for: every occupied seat that plays, human or AI, two to eight.
static Int roomRandomMapPlayers(const GameInfo *game)
{
	const Int players = game->getNumNonObserverPlayers();
	return max((Int)RandomMapGenerator::MIN_PLAYERS, min((Int)RandomMapGenerator::MAX_PLAYERS, players));
}

// the type list's row for the symmetric team map; not a path, so no shipped map answers to it
static const char *const theSymmetricRow = "*symmetric";
enum { SYMMETRIC_TEAMS_MOST = 8, SYMMETRIC_PER_TEAM_MOST = 4 };

/** The room's teams for a symmetric map: every team seated, a player on no team a team of his own, each as
	big as the biggest. A room of one team or none is everybody apart. */
static void roomTeamLayout(const GameInfo *game, Int *teams, Int *perTeam)
{
	Int count[MAX_SLOTS] = { 0 };
	Int alone = 0, players = 0;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		const GameSlot *slot = game->getConstSlot(i);
		if (slot == NULL || !slot->isOccupied() || slot->getPlayerTemplate() == PLAYERTEMPLATE_OBSERVER)
			continue;
		++players;
		const Int team = slot->getTeamNumber();
		if (team >= 0 && team < MAX_SLOTS)
			++count[team];
		else
			++alone;
	}
	*teams = alone;
	*perTeam = 1;
	for (Int t = 0; t < MAX_SLOTS; ++t)
	{
		if (count[t] > 0)
		{
			++*teams;
			*perTeam = max(*perTeam, count[t]);
		}
	}
	if (*teams < 2)
	{
		*teams = max(2, players);
		*perTeam = 1;
	}
	if (*teams > SYMMETRIC_TEAMS_MOST)
	{
		*perTeam = max(*perTeam, (players + SYMMETRIC_TEAMS_MOST - 1) / SYMMETRIC_TEAMS_MOST);
		*teams = SYMMETRIC_TEAMS_MOST;
	}
	*perTeam = min(*perTeam, (Int)SYMMETRIC_PER_TEAM_MOST);
}

static GameWindow *randomTabWindow(const char *name, Int index = -1)
{
	AsciiString fullName;
	if (index < 0)
		fullName.format("%s:%s", theRandomLayout, name);
	else
		fullName.format("%s:%s%d", theRandomLayout, name, index);
	return TheWindowManager->winGetWindowFromId(theRandomParent, NAMEKEY(fullName));
}

static void saveRandomTab(void)
{
	UserPreferences pref;
	pref.load(theRandomMapPrefsFile);
	pref.setBool("Open", theRandomTabOpen);
	pref.setInt("Size", theRandomSize);
	pref.setAsciiString("Template", theRandomTemplate);
	pref.write();
}

/// The template row's own shipped map, the Official tab's picture, tagged STYLE by the grid; its start
/// spots are not the new map's, so none shows.  Surprise me shows the unknown map.
static void showRandomTemplate(void)
{
	positionStartSpots(theRandomTemplate, theRandomStartSpots, theRandomPreview);
	for (Int i = 0; theRandomStartSpots && i < MAX_SLOTS; ++i)
		if (theRandomStartSpots[i])
			theRandomStartSpots[i]->winHide(TRUE);
}

static void showRandomTab(Bool open)
{
	theRandomTabOpen = open;
	theMapListWindow->winHide(open);
	for (size_t i = 0; i < theRandomPanel.size(); ++i)
		theRandomPanel[i]->winHide(!open);
	if (open)
		showRandomTemplate();
}

/** Every official multiplayer map in the Official list's order, fewest players first and then by
	shown name (populateMapListboxNoReset), under one row that leaves the kind of map to the seed.
	Selecting the remembered row fires GLM_SELECTED, which changes nothing. */
static void fillTemplateList(void)
{
	struct Row { UnicodeString name; AsciiString map; Int players; };
	std::vector<Row> rows;
	AsciiString token;
	for (MapCache::const_iterator it = TheMapCache->begin(); it != TheMapCache->end(); ++it)
	{
		// only a map the generated name can carry back, "maps\<name>\<name>.map"
		if (it->second.m_isOfficial && it->second.m_isMultiplayer && !isGeneratedMapPath(it->first)
			&& rmgTemplateToken(it->first, token))
		{
			Row row = { it->second.m_displayName, it->first, (Int)it->second.m_numPlayers };
			rows.push_back(row);
		}
	}
	std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b)
		{ return a.players != b.players ? a.players < b.players : a.name.compareNoCase(b.name) < 0; });

	theTemplates.clear();
	GadgetListBoxReset(theTemplateList);
	const Int column = GadgetListBoxGetNumColumns(theTemplateList) - 1;
	const Color color = GameMakeColor(255, 255, 255, 255);
	Int selected = GadgetListBoxAddEntryText(theTemplateList, TheGameText->fetch("GUI:RandomMapAnyTemplate"), color, -1, column);
	GadgetListBoxSetItemData(theTemplateList, (void *)(intptr_t)0, selected);
	theTemplates.push_back(AsciiString::TheEmptyString);
	// the symmetric team map, its teams the room's
	Bool found = FALSE;
	{
		Int at = GadgetListBoxAddEntryText(theTemplateList, TheGameText->fetch("GUI:RandomMapSymmetric"), color, -1, column);
		GadgetListBoxSetItemData(theTemplateList, (void *)(intptr_t)theTemplates.size(), at);
		theTemplates.push_back(AsciiString(theSymmetricRow));
		if (theRandomTemplate == theSymmetricRow)
		{
			selected = at;
			found = TRUE;
		}
	}
	// Art of Defense is no row here: it is a mode of its own, with its own button and room (SetAodMap)
	for (size_t i = 0; i < rows.size(); ++i)
	{
		Int at = GadgetListBoxAddEntryText(theTemplateList, rows[i].name, color, -1, column);
		GadgetListBoxSetItemData(theTemplateList, (void *)(intptr_t)theTemplates.size(), at);
		theTemplates.push_back(rows[i].map);
		if (rows[i].map == theRandomTemplate)
		{
			selected = at;
			found = TRUE;
		}
	}
	if (!found)
		theRandomTemplate.clear();	// a map the cache no longer has, or none
	GadgetListBoxSetSelected(theTemplateList, selected);
}

void RandomMapTabInit(const char *layoutFilename, GameWindow *parent, GameWindow *preview,
										GameWindow *startSpots[], const GameInfo *game, Bool allowed)
{
	theRandomLayout = layoutFilename;
	theRandomParent = parent;
	theRandomPreview = preview;
	theRandomStartSpots = startSpots;
	theRandomRoom = game;

	theRandomTab = randomTabWindow("RadioButtonRandomMaps");
	theListTabs[0] = randomTabWindow("RadioButtonSystemMaps");
	theListTabs[1] = randomTabWindow("RadioButtonUserMaps");
	theMapListWindow = randomTabWindow("ListboxMap");
	theTemplateList = randomTabWindow("ListboxRandomTemplate");

	theRandomPanel.clear();
	theRandomPanel.push_back(randomTabWindow("StaticTextRandomTemplate"));
	theRandomPanel.push_back(theTemplateList);
	theRandomPanel.push_back(randomTabWindow("StaticTextRandomSize"));
	for (Int size = 0; size < RANDOM_MAP_SIZE_COUNT; ++size)
	{
		theSizeButtons[size] = randomTabWindow("RadioButtonRandomSize", size);
		theRandomPanel.push_back(theSizeButtons[size]);
	}

	// a layout without the tab (EA's own, or a mod's loose copy beating ours): the picker works as
	// retail's did, Official and Unofficial only
	Bool complete = theRandomTab && theListTabs[0] && theListTabs[1] && theMapListWindow;
	for (size_t i = 0; i < theRandomPanel.size(); ++i)
		complete = complete && theRandomPanel[i] != NULL;
	if (!complete)
	{
		DEBUG_LOG(("RandomMapTabInit: %s has no Random tab; the picker offers shipped maps only\n", layoutFilename));
		if (theRandomTab)
			theRandomTab->winHide(TRUE);
		RandomMapTabShutdown();
		return;
	}

	theRandomTab->winSetDrawFunc(DrawMapListTab);
	theRandomTab->winEnable(allowed);
	for (Int size = 0; size < RANDOM_MAP_SIZE_COUNT; ++size)
		theSizeButtons[size]->winSetDrawFunc(DrawMapListTab);

	UserPreferences pref;
	pref.load(theRandomMapPrefsFile);
	theRandomSize = pref.getInt("Size", RANDOM_MAP_SIZE_NORMAL);
	if (theRandomSize < 0 || theRandomSize >= RANDOM_MAP_SIZE_COUNT)
		theRandomSize = RANDOM_MAP_SIZE_NORMAL;
	theRandomTemplate = pref.getAsciiString("Template", AsciiString::TheEmptyString);

	fillTemplateList();
	GadgetRadioSetSelection(theSizeButtons[theRandomSize], FALSE);
	// the type list as the map list's grid of pictures, MAP SIZE and MAP TYPE as heads
	MapPickerAttachTypes(theTemplateList, randomTabWindow("StaticTextRandomSize"), randomTabWindow("StaticTextRandomTemplate"));

	// more players than a shipped map holds: the lists keep the maps with a start spot for each of
	// them (the picker fills them so, and the grid says so under the tabs), and a room already on a
	// generated map opens on this tab
	const Bool crowded = allowed && game->getNumNonObserverPlayers() > SHIPPED_MAP_MAX_PLAYERS;

	const Bool open = allowed && ((crowded && isGeneratedMapPath(game->getMap())) || pref.getBool("Open", FALSE));
	if (open)
		GadgetRadioSetSelection(theRandomTab, FALSE);
	showRandomTab(open);
}

Bool RandomMapTabHandle(UnsignedInt msg, UnsignedIntPtr mData1, UnsignedIntPtr mData2)
{
	if (theRandomTab == NULL)
		return FALSE;
	GameWindow *control = (GameWindow *)mData1;

	if ((msg == GLM_SELECTED || msg == GLM_DOUBLE_CLICKED) && control == theTemplateList)
	{
		const Int row = (Int)mData2;
		if (row < 0)
			return TRUE;
		// a row picked again (row 0, Surprise me, is the pick on a first visit) still answers.  Only the
		// open tab shows its type: the list's own fill at the picker's init selects a row too, and with
		// the map list open that put Surprise me's unknown map over the picked map's preview
		const AsciiString chosen = RandomMapTabTemplateAt(row);
		if (chosen != theRandomTemplate)
		{
			theRandomTemplate = chosen;
			saveRandomTab();
		}
		if (theRandomTabOpen)
			showRandomTemplate();
		if (msg == GLM_DOUBLE_CLICKED)
		{
			GameWindow *ok = randomTabWindow("ButtonOK");
			TheWindowManager->winSendSystemMsg(theRandomParent, GBM_SELECTED, (WindowMsgData)ok, ok->winGetWindowId());
		}
		return TRUE;
	}
	if (msg != GBM_SELECTED)
		return FALSE;

	if (control == theRandomTab)
	{
		showRandomTab(TRUE);
		saveRandomTab();
		return TRUE;
	}
	if (control == theListTabs[0] || control == theListTabs[1])
	{
		showRandomTab(FALSE);
		saveRandomTab();
		return FALSE;	// the picker fills its list
	}
	for (Int size = 0; size < RANDOM_MAP_SIZE_COUNT; ++size)
	{
		if (control == theSizeButtons[size])
		{
			theRandomSize = size;
			saveRandomTab();
			return TRUE;
		}
	}
	return FALSE;
}

/** A new map from the choice, for everybody seated now.  The seed comes off the clock: this is the
	client choosing a map, not the simulation, and the joining machines rebuild it from the name the
	host sends. */
static AsciiString stageRoomRandomMap(const GameInfo *game, Int size, const AsciiString &templatePath)
{
	const Int players = roomRandomMapPlayers(game);
	RandomMapSettings settings;
	settings.m_seed = (Int)((Clock_Milliseconds() + 7919u * ++theRolls) & 0x7fffffff);
	settings.m_numPlayers = players;
	if (templatePath == theSymmetricRow)
	{
		Int teams, perTeam;
		roomTeamLayout(game, &teams, &perTeam);
		AsciiString style;
		style.format("sym%d", teams);
		settings.m_style = RandomMapGenerator::styleNamed(style.str());
		settings.m_numPlayers = teams * perTeam;
		settings.m_playableCells = RandomMapGenerator::cellsForTeams((RandomMapSize)size, teams, perTeam);
	}
	else
	{
		settings.m_playableCells = RandomMapGenerator::cellsFor((RandomMapSize)size, players, templatePath);
		settings.m_template = templatePath;
	}
	AsciiString map;
	stageRandomMap(settings, map);
	map.toLower();
	TheMapCache->updateCache();
	return map;
}

AsciiString RandomMapTabMap(void)
{
	if (!theRandomTabOpen)
		return AsciiString::TheEmptyString;
	return stageRoomRandomMap(theRandomRoom, theRandomSize, theRandomTemplate);
}

// what the grid (MapPicker.cpp) reads of the tab
Bool RandomMapTabIsOpen(void)
{
	return theRandomTab != NULL && theRandomTabOpen;
}

AsciiString RandomMapTabTemplateAt(Int row)
{
	if (theRandomTab == NULL || theTemplateList == NULL || row < 0 || row >= GadgetListBoxGetNumEntries(theTemplateList))
		return AsciiString::TheEmptyString;
	const Int index = (Int)(intptr_t)GadgetListBoxGetItemData(theTemplateList, row);
	return index >= 0 && index < (Int)theTemplates.size() ? theTemplates[index] : AsciiString::TheEmptyString;
}

AsciiString RandomMapTabTemplate(void)
{
	return theRandomTemplate;
}

Int RandomMapTabSize(void)
{
	return theRandomSize;
}

Int RandomMapTabPlayers(void)
{
	return theRandomRoom ? roomRandomMapPlayers(theRandomRoom) : (Int)RandomMapGenerator::MIN_PLAYERS;
}

Bool RandomMapTabSymmetric(Int *teams, Int *perTeam)
{
	if (theRandomRoom == NULL || theRandomTemplate != theSymmetricRow)
		return FALSE;
	roomTeamLayout(theRandomRoom, teams, perTeam);
	return TRUE;
}

GameWindow *RandomMapTabButton(Int which)
{
	if (theRandomTab == NULL || which < 0 || which > 2)
		return NULL;
	return which == 2 ? theRandomTab : theListTabs[which];
}

Bool GenerateMapForCrowdedRoom(GameInfo *game, Bool whenTooSmall)
{
	if (isGeneratedMapPath(game->getMap()))
		return FALSE;
	const Int players = game->getNumNonObserverPlayers();
	if (players <= SHIPPED_MAP_MAX_PLAYERS && !whenTooSmall)
		return FALSE;
	// a map with a start spot for every seat stays, a custom one past eight included
	const MapMetaData *current = TheMapCache->findMap(game->getMap());
	if (current != NULL && (Int)current->m_numPlayers >= players)
		return FALSE;
	if (current == NULL && players <= SHIPPED_MAP_MAX_PLAYERS)
		return FALSE;
	// a room whose map could not be made is not asked again every frame until its map changes
	static AsciiString theFailedMap;
	if (game->getMap().compareNoCase(theFailedMap) == 0)
		return FALSE;

	UserPreferences pref;
	pref.load(theRandomMapPrefsFile);
	Int size = pref.getInt("Size", RANDOM_MAP_SIZE_NORMAL);
	if (size < 0 || size >= RANDOM_MAP_SIZE_COUNT)
		size = RANDOM_MAP_SIZE_NORMAL;
	AsciiString map = stageRoomRandomMap(game, size, pref.getAsciiString("Template", AsciiString::TheEmptyString));
	const MapMetaData *md = TheMapCache->findMap(map);
	// a template that builds nothing for this many leaves the plain generator, which always builds
	if (md == NULL)
	{
		map = stageRoomRandomMap(game, size, AsciiString::TheEmptyString);
		md = TheMapCache->findMap(map);
	}
	if (md == NULL)
	{
		theFailedMap = game->getMap();
		return FALSE;
	}
	DEBUG_LOG(("random map: the room seats %d, more than its map holds; map now '%s'\n",
		game->getNumNonObserverPlayers(), map.str()));
	game->setMap(map);
	game->setMapCRC(md->m_CRC);
	game->setMapSize(md->m_filesize);
	game->getSlot(0)->setMapAvailability(TRUE);
	game->resetStartSpots();
	return TRUE;
}

void RandomMapTabShutdown(void)
{
	theRandomTab = NULL;
	theRandomParent = NULL;
	theRandomRoom = NULL;
	theRandomPanel.clear();
	theRandomTabOpen = FALSE;
}

Bool FitRandomMapToRoom(GameInfo *game)
{
	// Art of Defense is for people alone: a computer seat in the room opens again, and the map is the humans'
	Bool opened = FALSE;
	const Bool aod = IsAodMap(game->getMap());
	if (aod)
	{
		for (Int i = 0; i < MAX_SLOTS; ++i)
		{
			GameSlot *slot = game->getSlot(i);
			if (slot != NULL && slot->isAI())
			{
				slot->setState(SLOT_OPEN);
				opened = TRUE;
			}
		}
	}

	// the rooms ask every frame; a map and a count already answered cost a compare
	static AsciiString theFittedMap;
	static Int theFittedPlayers = 0;
	static Int theFittedTeams = 0;
	Int players = aod ? max(1, game->getNumNonObserverPlayers()) : roomRandomMapPlayers(game);
	// a symmetric team map follows the room's teams as well as its seats: a slice a team, a start a teammate
	Int teams = 0;
	if (!aod && generatedMapTeams(game->getMap()) > 0)
	{
		Int perTeam;
		roomTeamLayout(game, &teams, &perTeam);
		players = teams * perTeam;
	}
	if (players == theFittedPlayers && teams == theFittedTeams && game->getMap().compareNoCase(theFittedMap) == 0)
		return opened;
	theFittedMap = game->getMap();
	theFittedPlayers = players;
	theFittedTeams = teams;

	AsciiString map;
	if (!restageRandomMap(game->getMap(), players, map, teams) || map.compareNoCase(game->getMap()) == 0)
		return opened;
	map.toLower();
	TheMapCache->updateCache();
	const MapMetaData *md = TheMapCache->findMap(map);
	// a template that built nothing leaves no map under the new name; the room keeps the one it has
	if (md == NULL)
		return opened;
	game->setMap(map);
	game->setMapCRC(md->m_CRC);
	game->setMapSize(md->m_filesize);
	game->getSlot(0)->setMapAvailability(TRUE);
	game->resetStartSpots();
	theFittedMap = map;
	DEBUG_LOG(("random map: the room seats %d, map now '%s'\n", players, map.str()));
	return TRUE;
}

// Direct Strike ------------------------------------------------------------------------------

enum { DIRECT_STRIKE_SEATS = DSLOBBY_SEATS, DIRECT_STRIKE_TEAM_SEATS = DSLOBBY_ROWS };

static Int directStrikeTeamOfSeat(Int seat) { return DirectStrikeLobby_team(seat); }

void DirectStrikeSeats(const GameInfo *game, Int seatOf[], Int slotAt[])
{
	for (Int i = 0; i < DSLOBBY_SEATS; ++i) seatOf[i] = slotAt[i] = -1;
}

Bool DirectStrikeCanTakeSeat(const GameInfo *game, Int slot, Int seat)
{ return FALSE; }

Bool DirectStrikeTakeSeat(GameInfo *game, Int slot, Int seat)
{ return FALSE; }

Bool IsDirectStrikeMap(const AsciiString &map)
{
	UnsignedInt line, edge;
	return LaneGridColours(map, &line, &edge);	// TRUE for a generated lane map and nothing else
}

Bool SetDirectStrikeMap(GameInfo *game)
{ return FALSE; }

/// a seat's army as the mode allows it: Turkiye and the observer become Random, a pool loses Turkiye
Bool FitDirectStrikeRoom(GameInfo *game)
{ return FALSE; }

// Apocalypse ---------------------------------------------------------------------------------

/// a fresh map of a mode's generator style for `players`, staged and set as the room's map
Bool SetApocalypseMap(GameInfo *game, Bool allSeats)
{ return FALSE; }

/// the humans seated to play, observers not counted
Bool SetAodMap(GameInfo *game, Bool allSeats)
{ return FALSE; }

Bool FitAodRoom(GameInfo *game, Int seats)
{ return FALSE; }

Int ApocalypseSeatState(Int seat, Int seats, Int state)
{
	/* No computer in Apocalypse (the owner, 2026-11-27: solo alone, co-op for up to four players).  A
		 computer seat, a saved slot list's or the room's default one, opens for a player within the room's
		 seats; past them every seat but a human's closes (the map has four starts; a human is never thrown
		 out). */
	if (state == SLOT_PLAYER)
		return state;
	if (seat >= seats)
		return SLOT_CLOSED;
	return IsAISlotState((SlotState)state) ? (Int)SLOT_OPEN : state;
}

Bool FitApocalypseRoom(GameInfo *game, Int seats)
{ return FALSE; }

Int ApocalypseNightFallsAt(Int night)
{ return 0; }

Int ApocalypseWallSeconds(Int gameSeconds, Int speedPercent)
{
	return speedPercent > 0 ? (gameSeconds * 100 + speedPercent / 2) / speedPercent : gameSeconds;
}

Int ApocalypseNewKindsOfNight(Int night, Int kinds[], Int most)
{ return 0; }

void ApocalypsePlanRoom(Int count, Int mostShown, LobbyRoomPlan &plan, Int seats)
{
	plan = LobbyRoomPlan();
}

UnicodeString ModeNameWithVersion(const char *nameKey, const char *versionKey)
{
	UnicodeString name = TheGameText->fetch(nameKey);
	Bool exists = FALSE;
	const UnicodeString version = TheGameText->fetch(versionKey, &exists);
	if (exists && !version.isEmpty())
	{
		name.concat(u" ");
		name.concat(version);
	}
	return name;
}

Int TheHostGameMode = HOST_MODE_CLASSIC;

void HideLobbySeatRowsFrom(GameWindow *parent, const char *layoutFilename, Int firstHiddenRow)
{
	// every window lobbyroom_layout.py gives a seat row, by the row's number
	static const char *const names[] = { "ComboBoxPlayer", "StaticTextPlayer", "ComboBoxAIPersona", "ComboBoxPlayerTemplate",
		"ComboBoxColor", "ComboBoxTeam", "ComboBoxHandicap", "SeatCard", "SeatBar", "SeatSwatch", "SeatTeam",
		"GenericPing", "ButtonAccept" };
	for (Int row = max(0, firstHiddenRow); row < MAX_SLOTS; ++row)
	{
		if (findSeatWindow(parent, layoutFilename, "ComboBoxColor", row) == NULL)
			break;	// past the layout's rows
		for (Int n = 0; n < (Int)ARRAY_SIZE(names); ++n)
			if (GameWindow *window = findSeatWindow(parent, layoutFilename, names[n], row))
				if (!window->winIsHidden())
					window->winHide(TRUE);
	}
	// the chat is a tab in the right column now (lobbyroom_layout.py), so nothing under the seats grows
}

Bool IsApocalypseMap(const AsciiString &map)
{
	const char *path = map.str();
	const char *leaf = path;
	for (const char *c = path; *c; ++c)
		if (*c == '\\' || *c == '/')
			leaf = c + 1;
	// the generator's own name only: a template map's tail is its shipped map's folder, which could say anything
	if (!AsciiString(leaf).startsWithNoCase("rmg_v"))
		return FALSE;
	Int version = 0, seed = 0, players = 0, cells = 0, rest = -1;
	if (sscanf(leaf + 5, "%d_%d_%dp_%dc_%n", &version, &seed, &players, &cells, &rest) != 4 || rest < 0)
		return FALSE;
	const AsciiString tail(leaf + 5 + rest);
	return tail.compareNoCase("apocalypse") == 0 || tail.compareNoCase("apocalypse.map") == 0;
}

const char *AodLevelNameKey(Int level)
{
	static const char *const names[AOD_LEVEL_COUNT] = { "GUI:AodLevelEasy", "GUI:AodLevelMedium", "GUI:AodLevelHard",
		"GUI:AodLevelBrutal", "GUI:AodLevelVicious", "GUI:AodLevelSavage", "GUI:AodLevelInsane" };
	return names[Aod_clampLevel(level)];
}

Bool IsAodMap(const AsciiString &map)
{
	const char *path = map.str();
	const char *leaf = path;
	for (const char *c = path; *c; ++c)
		if (*c == '\\' || *c == '/')
			leaf = c + 1;
	if (!AsciiString(leaf).startsWithNoCase("rmg_v"))
		return FALSE;
	Int version = 0, seed = 0, players = 0, cells = 0, rest = -1;
	if (sscanf(leaf + 5, "%d_%d_%dp_%dc_%n", &version, &seed, &players, &cells, &rest) != 4 || rest < 0)
		return FALSE;
	const AsciiString tail(leaf + 5 + rest);
	return tail.compareNoCase("aod") == 0 || tail.compareNoCase("aod.map") == 0;
}

// Reserved layout callbacks cannot open or operate removed mode selectors.
WindowMsgHandledType GameModeBoxSystem(GameWindow *, UnsignedInt, WindowMsgData, WindowMsgData)
{
  return MSG_IGNORED;
}

void AskGameMode(void (*answer)(Int mode), Bool modsOnly, Bool solo)
{
	// Retain the callback API for room callers without exposing removed mode selectors.
	TheHostGameMode = HOST_MODE_CLASSIC;
	if (answer)
		answer(HOST_MODE_CLASSIC);
}

/* The online room's seats name each human with his ladder rating after the nick, MUTED, read from the
	 card the server sent the lobby for that nick (ONLINE-UI-REDESIGN.md, "Game setup room").  The player
	 box keeps EA's art and its text; the rating is drawn after it, so the room's combo code is untouched. */
static GameWindow *theSeatPlayer[MAX_SLOTS];			///< each seat's player box's text entry
static AsciiString theSeatNick[MAX_SLOTS];				///< the human in it, empty for anyone else
static DisplayString *theSeatRating[MAX_SLOTS];
static GameWinDrawFunc theSeatPlayerDraw = NULL;

static void drawSeatPlayer(GameWindow *window, WinInstanceData *instData)
{
	if (theSeatPlayerDraw)
		theSeatPlayerDraw(window, instData);
	Int seat = -1;
	for (Int i = 0; i < MAX_SLOTS && seat < 0; ++i)
		if (theSeatPlayer[i] == window)
			seat = i;
	OnlinePlayerInfo card;
	if (seat < 0 || theSeatNick[seat].isEmpty() || !OnlineGetPlayerInfo(theSeatNick[seat], card) || !card.hasRating)
		return;
	const EntryData *entry = (const EntryData *)window->winGetUserData();
	if (!entry || !entry->text)
		return;
	if (!theSeatRating[seat])
		theSeatRating[seat] = TheDisplayStringManager->newDisplayString();
	DisplayString *rating = theSeatRating[seat];
	if (rating->getFont() != window->winGetFont())
		rating->setFont(window->winGetFont());
	rating->setText(UIStyle::ladderText(card.shown(), card.hasElo));

	// where W3DTextEntry ends the nick: its text starts seven pixels in (ten from the start), centred on
	// the box by the font's height
	Int x, y, width, height, w, h;
	window->winGetScreenPosition(&x, &y);
	window->winGetSize(&width, &height);
	rating->getSize(&w, &h);
	const Int at = x + (entry->drawTextFromStart ? 10 : 7) + entry->text->getWidth() + UIStyle::px(10.0f);
	if (at + w > x + width - 5)
		return;		// a nick that fills the box keeps it to itself
	const Int top = y + max(1, (height - TheWindowManager->winFontHeight(instData->getFont())) / 2);
	rating->draw(at, top, UIStyle::MUTED, UIStyle::SHADOW);
}

static void attachSeatRatings(GameWindow *parent, const char *layoutFilename)
{
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		theSeatPlayer[i] = NULL;
		theSeatNick[i].clear();
		if (!OnlineIsEnabled() || strcmp(layoutFilename, "GameSpyGameOptionsMenu.wnd") != 0)
			continue;
		AsciiString name;
		name.format("%s:ComboBoxPlayer%d", layoutFilename, i);
		GameWindow *combo = TheWindowManager->winGetWindowFromId(parent, NAMEKEY(name));
		GameWindow *box = combo ? GadgetComboBoxGetEditBox(combo) : NULL;
		if (!box)
			continue;
		theSeatPlayer[i] = box;
		if (box->winGetDrawFunc() == drawSeatPlayer)
			continue;		// a second init on the same layout: the box is hooked already, and capturing again would recurse
		theSeatPlayerDraw = box->winGetDrawFunc();
		box->winSetDrawFunc(drawSeatPlayer);
	}
}

static void detachSeatRatings(void)
{
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		if (theSeatRating[i])
			TheDisplayStringManager->freeDisplayString(theSeatRating[i]);
		theSeatRating[i] = NULL;
		theSeatPlayer[i] = NULL;
		theSeatNick[i].clear();
	}
}

// =============================================================================================
// The Classic room in the menu language (MENU-REDESIGN.md package 3a, README-classic-room.md).
// The order and the window are pure and tested (test_room_layout.inc); the look below them draws
// on the room's container and moves its rows.
// =============================================================================================

/// alone first, then the teams by size and number, the unseated last
static Bool lobbyGroupBefore(Int group, Int size, Int other, Int otherSize)
{
	const Int rank = group == LOBBY_GROUP_ALONE ? 0 : group == LOBBY_GROUP_UNSEATED ? 2 : 1;
	const Int otherRank = other == LOBBY_GROUP_ALONE ? 0 : other == LOBBY_GROUP_UNSEATED ? 2 : 1;
	if (rank != otherRank)
		return rank < otherRank;
	if (size != otherSize)
		return size < otherSize;
	return group < other;
}

void LobbyOrderSeats(const LobbySeatState seats[], Int count, Int order[], Int group[])
{
	count = max(0, min(count, (Int)MAX_SLOTS));
	Int groupOf[MAX_SLOTS];
	Int groups[MAX_SLOTS], sizes[MAX_SLOTS];
	Int groupCount = 0;
	for (Int i = 0; i < count; ++i)
	{
		groupOf[i] = seats[i].team >= 0 ? seats[i].team : seats[i].seated ? LOBBY_GROUP_ALONE : LOBBY_GROUP_UNSEATED;
		Int g = 0;
		while (g < groupCount && groups[g] != groupOf[i])
			++g;
		if (g == groupCount)
		{
			groups[g] = groupOf[i];
			sizes[g] = 0;
			++groupCount;
		}
		++sizes[g];
	}
	// an insertion sort: a room holds 32 groups at most
	for (Int a = 1; a < groupCount; ++a)
		for (Int b = a; b > 0 && lobbyGroupBefore(groups[b], sizes[b], groups[b - 1], sizes[b - 1]); --b)
		{
			std::swap(groups[b], groups[b - 1]);
			std::swap(sizes[b], sizes[b - 1]);
		}
	Int n = 0;
	for (Int g = 0; g < groupCount; ++g)
		for (Int i = 0; i < count; ++i)
			if (groupOf[i] == groups[g])
			{
				order[n] = i;
				group[n] = groups[g];
				++n;
			}
}

/// the window from the ordered seat `first`: what it shows, into plan when given; the seats shown
static Int lobbyLayRoom(const LobbySeatState seats[], const Int order[], const Int group[], Int count, Int first,
	Int height, Int mostShown, LobbyRoomPlan *plan)
{
	Int y = first > 0 ? LOBBY_ROW_STRIP : 0;
	Int shown = 0, items = 0;
	for (Int k = first; k < count && shown < mostShown; ++k)
	{
		const Bool newGroup = k == first || group[k] != group[k - 1];
		const Int rowHeight = LOBBY_ROW_SEAT;
		// a seat after this one needs the foot's strip should it not fit
		const Int reserve = k < count - 1 ? LOBBY_ROW_STRIP : 0;
		if (y + (newGroup ? LOBBY_ROW_HEAD : 0) + rowHeight + reserve > height)
			break;
		if (newGroup)
		{
			if (plan)
			{
				Int size = 0;
				for (Int j = 0; j < count; ++j)
					size += group[j] == group[k] ? 1 : 0;
				const LobbyRoomItem head = { TRUE, group[k], -1, size, y, LOBBY_ROW_HEAD };
				plan->items[items++] = head;
			}
			y += LOBBY_ROW_HEAD;
		}
		if (plan)
		{
			const LobbyRoomItem row = { FALSE, group[k], order[k], 1, y, rowHeight };
			plan->items[items++] = row;
		}
		y += rowHeight;
		++shown;
	}
	if (plan)
	{
		plan->itemCount = items;
		plan->above = first;
		plan->below = count - first - shown;
	}
	return shown;
}

void LobbyPlanRoom(const LobbySeatState seats[], Int count, Int scroll, Int height, Int mostShown, LobbyRoomPlan &plan)
{
	count = max(0, min(count, (Int)MAX_SLOTS));
	Int group[MAX_SLOTS];
	LobbyOrderSeats(seats, count, plan.order, group);
	plan.orderCount = count;
	// the furthest the list scrolls: the first seat from which the rest all fit
	plan.maxScroll = 0;
	while (plan.maxScroll < count - 1
		&& lobbyLayRoom(seats, plan.order, group, count, plan.maxScroll, height, mostShown, NULL) < count - plan.maxScroll)
		++plan.maxScroll;
	plan.scroll = max(0, min(scroll, plan.maxScroll));
	lobbyLayRoom(seats, plan.order, group, count, plan.scroll, height, mostShown, &plan);
}

// Archive room layouts own their rows and map geometry. Legacy reflow APIs stay inert.
void SetLobbyRowBinder(LobbyRowBinder) {}
void LobbyRoomUpdate(void) {}
Bool LobbyRoomInput(UnsignedInt, UnsignedIntPtr) { return FALSE; }
void FitLobbyRoomMap(GameWindow *mapWindow, const MapMetaData *map)
{
  MapPickerFitPreview(mapWindow, map);
}
void InitLobbySeatVisuals(GameWindow *, const char *) { resetSeatRows(); }

// A rules row is 38 pixels at 1080 and a list row 23, so four entries used to end halfway down the
// third box under the open one.  Each box's list now grows to whole rows, down to the page's foot;
// a list with no room left below (the page's last boxes) opens upwards over the rows above, so none
// spills onto the Play button.  The pitch is the smallest gap
// between two boxes' tops, so a layout that moves the rows takes it along.
void SnapLobbyRulesLists(GameWindow *parent, const char *layoutFilename)
{
	AsciiString name;
	name.format("%s:PageLobbySettings", layoutFilename);
	GameWindow *page = TheWindowManager->winGetWindowFromId(parent, NAMEKEY(name));
	if (!page)
		return;	// a layout from before the rules page

	Int x, pageTop, width, pageHeight;
	page->winGetScreenPosition(&x, &pageTop);
	page->winGetSize(&width, &pageHeight);

	Int pitch = 0;
	for (GameWindow *box = page->winGetChild(); box; box = box->winGetNext())
	{
		if (!BitTest(box->winGetStyle(), GWS_COMBO_BOX))
			continue;
		Int top, otherTop;
		box->winGetScreenPosition(&x, &top);
		for (GameWindow *other = page->winGetChild(); other; other = other->winGetNext())
		{
			if (!BitTest(other->winGetStyle(), GWS_COMBO_BOX))
				continue;
			other->winGetScreenPosition(&x, &otherTop);
			if (otherTop > top && (pitch == 0 || otherTop - top < pitch))
				pitch = otherTop - top;
		}
	}
	if (pitch == 0)
		return;	// one box, no rows to end on

	for (GameWindow *box = page->winGetChild(); box; box = box->winGetNext())
	{
		if (!BitTest(box->winGetStyle(), GWS_COMBO_BOX))
			continue;
		Int top, height;
		box->winGetScreenPosition(&x, &top);
		box->winGetSize(&width, &height);
		GadgetComboBoxSetDropDownPitch(box, pitch, pageTop + pageHeight - (top + height), top - pageTop);
	}
}

void ShutdownLobbySeatVisuals(void)
{
	detachSeatRatings();
	FactionPickerDetach();
	resetSeatRows();
}

static void showColor(GameWindow *window, Color color)
{
	if (window)
		window->winSetEnabledColor(0, color);
}

void UpdateLobbySeatVisuals(GameInfo *)
{
  // Original color and ready widgets are updated by UpdateSlotList; no seat sorting/reflow.
}

// -----------------------------------------------------------------------------

//  -----------------------------------------------------------------------------------------
// The slot list displaying function
//-------------------------------------------------------------------------------------------------
void UpdateSlotList( GameInfo *myGame, GameWindow *comboPlayer[],
										GameWindow *comboColor[], GameWindow *comboPlayerTemplate[],
										GameWindow *comboTeam[], GameWindow *buttonAccept[], 
										GameWindow *buttonStart, GameWindow *buttonMapStartPosition[] )
{
	if(!AreSlotListUpdatesEnabled())
		return;
	//LANGameInfo *myGame = TheLAN->GetMyGame();

	const MapMetaData *mapData = TheMapCache->findMap( myGame->getMap() );
	Bool willTransfer = TRUE;
	if (mapData)
	{
		willTransfer = !mapData->m_isOfficial;
	}
	else
	{
		willTransfer = WouldMapTransfer(myGame->getMap());
	}

	if (myGame)
	{
		for( int i =0; i < MAX_SLOTS; i++ )
		{
			GameSlot * slot = myGame->getSlot(i);
			if (comboPlayer[i])
			{
				Bool hasExtra = FALSE, hasComputers = FALSE, hasTakeover = FALSE;
				for (Int n = 0; n < GadgetComboBoxGetLength(comboPlayer[i]); ++n)
				{
					const Int pick = (Int)(intptr_t)GadgetComboBoxGetItemData(comboPlayer[i], n);
					hasExtra = hasExtra || pick > SLOT_TAKEOVER;
					hasComputers = hasComputers || pick == SLOT_BRUTAL_AI;
					hasTakeover = hasTakeover || pick == SLOT_TAKEOVER;
				}
				const Bool enhanced = myGame->isMatchRuleEnabled(MATCH_RULE_ENHANCED_STRATEGIC_AI);
				if (hasComputers && hasExtra != enhanced)
				{
					GadgetComboBoxReset(comboPlayer[i]);
					// The current seat is selected below. Selecting Open here would dispatch a real seat change.
					fillPlayerSlotChoices(comboPlayer[i], GameMakeColor(255,255,255,255), hasTakeover, TRUE, enhanced);
				}
			}
			// if i'm host, enable the controls for AI
			if(myGame->amIHost() && slot && slot->isAI())
			{
				EnableAcceptControls(TRUE, myGame, comboPlayer, comboColor, comboPlayerTemplate,
					comboTeam, buttonAccept, buttonStart, buttonMapStartPosition, i);
			}
			else if (slot && myGame->getLocalSlotNum() == i)
			{
				if(slot->isAccepted() && !myGame->amIHost())
				{
					EnableAcceptControls(FALSE, myGame, comboPlayer, comboColor, comboPlayerTemplate,
						comboTeam, buttonAccept, buttonStart, buttonMapStartPosition);
				}
				else
				{
					if (slot->hasMap()) {
						EnableAcceptControls(TRUE, myGame, comboPlayer, comboColor, comboPlayerTemplate,
							comboTeam, buttonAccept, buttonStart, buttonMapStartPosition);
					}
					else
					{
						EnableAcceptControls(willTransfer, myGame, comboPlayer, comboColor, comboPlayerTemplate,
							comboTeam, buttonAccept, buttonStart, buttonMapStartPosition);
					}
				}
				
			}
			else if(myGame->amIHost())
			{
				EnableAcceptControls(FALSE, myGame, comboPlayer, comboColor, comboPlayerTemplate,
					comboTeam, buttonAccept, buttonStart, buttonMapStartPosition, i);
			}
			if(slot && slot->isHuman())
			{
				UnicodeString newName = slot->getName();
				UnicodeString oldName = GadgetComboBoxGetText(comboPlayer[i]);
				if (comboPlayer[i] && newName.compare(oldName))
				{
					GadgetComboBoxSetText(comboPlayer[i], newName);
				}
				if(i!= 0 && buttonAccept && buttonAccept[i])
				{
					buttonAccept[i]->winHide(FALSE);
				//Color In the little accepted boxes
					if(slot->isAccepted())
					{
						if(BitTest(buttonAccept[i]->winGetStatus(), WIN_STATUS_IMAGE	))
							buttonAccept[i]->winEnable(TRUE);
						else
							GadgetButtonSetEnabledColor(buttonAccept[i], acceptTrueColor );
					}
					else
					{
						if(BitTest(buttonAccept[i]->winGetStatus(), WIN_STATUS_IMAGE	))
							buttonAccept[i]->winEnable(FALSE);
						else
							GadgetButtonSetEnabledColor(buttonAccept[i], acceptFalseColor );
					}
				}
			}
			else
			{				
				/* The LAN and online menus fill this box in SlotState order and count on position ==
					 state; the skirmish one has an extra entry and tags every line with its state, so
					 ask the box first and fall back to the plain state when no line claims it. */
				Int pos = slot->getState();
				for (Int item = 0; comboPlayer[i] && item < GadgetComboBoxGetLength(comboPlayer[i]); ++item)
				{
					if ((Int)(intptr_t)GadgetComboBoxGetItemData(comboPlayer[i], item) == SlotPickOf(slot))
					{
						pos = item;
						break;
					}
				}
				GadgetComboBoxSetSelectedPos(comboPlayer[i], pos, TRUE);
        if( buttonAccept &&  buttonAccept[i] )
				  buttonAccept[i]->winHide(TRUE);
			}
/*
			if (myGame->getLocalSlotNum() == i && i!=0)
			{
				if (comboPlayer[i])
					comboPlayer[i]->winEnable( TRUE );
			}
			else*/ if (!myGame->amIHost())
			{
				if (comboPlayer[i])
					comboPlayer[i]->winEnable( FALSE );
			}
			//if( i == myGame->getLocalSlotNum())
      if((comboColor[i] != NULL) && BitTest(comboColor[i]->winGetStatus(), WIN_STATUS_ENABLED))
				PopulateColorComboBox(i, comboColor, myGame, myGame->getConstSlot(i)->getPlayerTemplate() == PLAYERTEMPLATE_OBSERVER);
			Int max, idx;
			if (comboColor[i] != NULL) {
				max = GadgetComboBoxGetLength(comboColor[i]);
				for (idx=0; idx<max; ++idx)
				{
					Int color = (Int)(intptr_t)GadgetComboBoxGetItemData(comboColor[i], idx);
					if (color == slot->getColor())
					{
						GadgetComboBoxSetSelectedPos(comboColor[i], idx, TRUE);
						break;
					}
				}
			}

			if (comboTeam[i] != NULL) {
				max = GadgetComboBoxGetLength(comboTeam[i]);
				for (idx=0; idx<max; ++idx)
				{
					Int team = (Int)(intptr_t)GadgetComboBoxGetItemData(comboTeam[i], idx);
					if (team == slot->getTeamNumber())
					{
						GadgetComboBoxSetSelectedPos(comboTeam[i], idx, TRUE);
						break;
					}
				}
			}

			if (comboPlayerTemplate[i] != NULL) {
				// The stock Random entry keeps its original item data; no custom-pool picker.

				max = GadgetComboBoxGetLength(comboPlayerTemplate[i]);
				for (idx=0; idx<max; ++idx)
				{
					Int playerTemplate = (Int)(intptr_t)GadgetComboBoxGetItemData(comboPlayerTemplate[i], idx);
					if (playerTemplate == slot->getPlayerTemplate())
					{
						GadgetComboBoxSetSelectedPos(comboPlayerTemplate[i], idx, TRUE);
						break;
					}
				}
			}
		}
	}
}

// -----------------------------------------------------------------------------
