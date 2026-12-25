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

// FILE: ControlBarScheme.cpp /////////////////////////////////////////////////
//-----------------------------------------------------------------------------
//                                                                          
//                       Electronic Arts Pacific.                          
//                                                                          
//                       Confidential Information                           
//                Copyright (C) 2002 - All Rights Reserved                  
//                                                                          
//-----------------------------------------------------------------------------
//
//	created:	Apr 2002
//
//	Filename: 	ControlBarScheme.cpp
//
//	author:		Chris Huybregts
//	
//	purpose:	Contains all the Command bar goodness in terms of how it looks
//						For instrucitons on how to use, please see it's .h file
//
//-----------------------------------------------------------------------------
///////////////////////////////////////////////////////////////////////////////

//-----------------------------------------------------------------------------
// SYSTEM INCLUDES ////////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
// USER INCLUDES //////////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------
#include "PreRTS.h"	// This must go first in EVERY cpp file int the GameEngine
#include "Lib/Clock.h"
#include "Common/GlobalData.h"
#include "Common/ModProfile.h"
#include "Common/NameKeyGenerator.h"
#include "Common/OptionsCatalog.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/Recorder.h"
#include "Common/ThingTemplate.h"
#include "GameLogic/Object.h"
#include "GameClient/ControlBarScheme.h"
#include "GameClient/Drawable.h"
#include "GameClient/PlayerColorScheme.h"
#include "GameClient/Display.h"
#include "GameClient/Gadget.h"
#include "GameClient/GameFont.h"
#include "GameClient/GlobalLanguage.h"
#include "GameClient/ClassicHudLayout.h"
#include "GameClient/UnifiedCommandLayout.h"
#include "GameClient/UnifiedPromotions.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Image.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/UiAnimClock.h"
#include <climits>
#ifdef _INTERNAL
// for occasional debugging...
//#pragma optimize("", off)
//#pragma MESSAGE("************************************** WARNING, optimization disabled for debugging purposes")
#endif

//-----------------------------------------------------------------------------
// DEFINES ////////////////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------
enum{
	COMMAND_BAR_SIZE_OFFSET = 0
};

const FieldParse ControlBarSchemeManager::m_controlBarSchemeFieldParseTable[] = 
{

	{ "ImagePart",						ControlBarSchemeManager::parseImagePart,			NULL, NULL },
	{ "AnimatingPart",				ControlBarSchemeManager::parseAnimatingPart,	NULL, NULL },
	{ "ScreenCreationRes",		INI::parseICoord2D,						NULL, offsetof( ControlBarScheme, m_ScreenCreationRes ) },
	{ "Side",									INI::parseAsciiString,				NULL, offsetof( ControlBarScheme, m_side ) },
	{ "QueueButtonImage",			INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_buttonQueueImage ) },
	{ "RightHUDImage",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_rightHUDImage ) },
	{ "BuildUpClockColor",		INI::parseColorInt,						NULL, offsetof( ControlBarScheme, m_buildUpClockColor ) },
	{ "ButtonBorderBuildColor",			INI::parseColorInt,						NULL, offsetof( ControlBarScheme, m_borderBuildColor ) },
	{ "CommandBarBorderColor",			INI::parseColorInt,						NULL, offsetof( ControlBarScheme, m_commandBarBorderColor ) },
	{ "ButtonBorderActionColor",		INI::parseColorInt,						NULL, offsetof( ControlBarScheme, m_borderActionColor ) },
	{ "ButtonBorderUpgradeColor",		INI::parseColorInt,						NULL, offsetof( ControlBarScheme, m_borderUpgradeColor ) },
	{ "ButtonBorderSystemColor",		INI::parseColorInt,						NULL, offsetof( ControlBarScheme, m_borderSystemColor ) },
	{ "OptionsButtonEnable",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_optionsButtonEnable ) },
	{ "OptionsButtonHightlited",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_optionsButtonHightlited ) },
	{ "OptionsButtonPushed",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_optionsButtonPushed ) },
	{ "OptionsButtonDisabled",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_optionsButtonDisabled ) },
	{ "IdleWorkerButtonEnable",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_idleWorkerButtonEnable ) },
	{ "IdleWorkerButtonHightlited",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_idleWorkerButtonHightlited ) },
	{ "IdleWorkerButtonPushed",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_idleWorkerButtonPushed ) },
	{ "IdleWorkerButtonDisabled",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_idleWorkerButtonDisabled ) },
	{ "BuddyButtonEnable",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_buddyButtonEnable ) },
	{ "BuddyButtonHightlited",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_buddyButtonHightlited ) },
	{ "BuddyButtonPushed",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_buddyButtonPushed ) },
	{ "BuddyButtonDisabled",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_buddyButtonDisabled) },
	{ "BeaconButtonEnable",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_beaconButtonEnable ) },
	{ "BeaconButtonHightlited",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_beaconButtonHightlited ) },
	{ "BeaconButtonPushed",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_beaconButtonPushed ) },
	{ "BeaconButtonDisabled",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_beaconButtonDisabled ) },
	{ "GenBarButtonIn",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_genBarButtonIn ) },
	{ "GenBarButtonOn",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_genBarButtonOn ) },
	{ "ToggleButtonUpIn",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_toggleButtonUpIn ) },
	{ "ToggleButtonUpOn",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_toggleButtonUpOn ) },
	{ "ToggleButtonUpPushed",		INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_toggleButtonUpPushed ) },
	{ "ToggleButtonDownIn",			INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_toggleButtonDownIn ) },
	{ "ToggleButtonDownOn", 		INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_toggleButtonDownOn ) },
	{ "ToggleButtonDownPushed",	INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_toggleButtonDownPushed ) },

	{ "GeneralButtonEnable",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_generalButtonEnable ) },
	{ "GeneralButtonHightlited",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_generalButtonHightlited ) },
	{ "GeneralButtonPushed",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_generalButtonPushed ) },
	{ "GeneralButtonDisabled",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_generalButtonDisabled ) },

	{ "UAttackButtonEnable",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_uAttackButtonEnable ) },
	{ "UAttackButtonHightlited",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_uAttackButtonHightlited ) },
	{ "UAttackButtonPushed",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_uAttackButtonPushed ) },

	{ "GenArrow",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_genArrow) },

	{ "MinMaxButtonEnable",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_minMaxButtonEnable ) },
	{ "MinMaxButtonHightlited",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_minMaxButtonHightlited ) },
	{ "MinMaxButtonPushed",				INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_minMaxButtonPushed ) },

	{ "MinMaxUL", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_minMaxUL ) },
	{ "MinMaxLR", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_minMaxLR ) },

	{ "GeneralUL", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_generalUL ) },
	{ "GeneralLR", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_generalLR ) },

	{ "UAttackUL", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_uAttackUL ) },
	{ "UAttackLR", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_uAttackLR ) },

	{ "OptionsUL", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_optionsUL ) },
	{ "OptionsLR", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_optionsLR ) },

	{ "WorkerUL", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_workerUL ) },
	{ "WorkerLR", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_workerLR ) },

	{ "ChatUL", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_chatUL ) },
	{ "ChatLR", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_chatLR ) },

	{ "BeaconUL", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_beaconUL ) },
	{ "BeaconLR", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_beaconLR ) },

	{ "PowerBarUL", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_powerBarUL ) },
	{ "PowerBarLR", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_powerBarLR ) },

	{ "MoneyUL", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_moneyUL ) },
	{ "MoneyLR", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_moneyLR ) },
	{ "MoneyFontSize",	INI::parseInt,					NULL, offsetof( ControlBarScheme, m_moneyFontSize ) },
	{ "MoneyThousands",	INI::parseBool,					NULL, offsetof( ControlBarScheme, m_moneyThousands ) },
	{ "MoneySignPainted",	INI::parseBool,				NULL, offsetof( ControlBarScheme, m_moneySignPainted ) },
	{ "RadarUL", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_radarUL ) },
	{ "RadarLR", 		INI::parseICoord2D,				NULL, offsetof( ControlBarScheme, m_radarLR ) },

	{ "BlockRadarUL",			INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockUL[ ControlBarScheme::BLOCK_RADAR ] ) },
	{ "BlockRadarLR",			INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockLR[ ControlBarScheme::BLOCK_RADAR ] ) },
	{ "BlockProductionUL",	INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockUL[ ControlBarScheme::BLOCK_PRODUCTION ] ) },
	{ "BlockProductionLR",	INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockLR[ ControlBarScheme::BLOCK_PRODUCTION ] ) },
	{ "BlockProductionNoTabsUL",	INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockProductionNoTabsUL ) },
	{ "BlockProductionNoTabsLR",	INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockProductionNoTabsLR ) },
	{ "BlockMoneyUL",			INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockUL[ ControlBarScheme::BLOCK_MONEY ] ) },
	{ "BlockMoneyLR",			INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockLR[ ControlBarScheme::BLOCK_MONEY ] ) },
	{ "BlockUpgradesUL",		INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockUL[ ControlBarScheme::BLOCK_UPGRADES ] ) },
	{ "BlockUpgradesLR",		INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockLR[ ControlBarScheme::BLOCK_UPGRADES ] ) },
	{ "BlockGenPowerUL",		INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockUL[ ControlBarScheme::BLOCK_GEN_POWER ] ) },
	{ "BlockGenPowerLR",		INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockLR[ ControlBarScheme::BLOCK_GEN_POWER ] ) },
	{ "BlockObserverInfoUL",	INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockUL[ ControlBarScheme::BLOCK_OBSERVER_INFO ] ) },
	{ "BlockObserverInfoLR",	INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_blockLR[ ControlBarScheme::BLOCK_OBSERVER_INFO ] ) },

	{ "IdleInfantryButtonImage",	INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_idleButtonImage[ ControlBarScheme::IDLE_INFANTRY ] ) },
	{ "IdleInfantryUL",				INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_idleUL[ ControlBarScheme::IDLE_INFANTRY ] ) },
	{ "IdleInfantryLR",				INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_idleLR[ ControlBarScheme::IDLE_INFANTRY ] ) },
	{ "IdleVehicleButtonImage",		INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_idleButtonImage[ ControlBarScheme::IDLE_VEHICLE ] ) },
	{ "IdleVehicleUL",				INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_idleUL[ ControlBarScheme::IDLE_VEHICLE ] ) },
	{ "IdleVehicleLR",				INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_idleLR[ ControlBarScheme::IDLE_VEHICLE ] ) },
	{ "IdleAircraftButtonImage",	INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_idleButtonImage[ ControlBarScheme::IDLE_AIRCRAFT ] ) },
	{ "IdleAircraftUL",				INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_idleUL[ ControlBarScheme::IDLE_AIRCRAFT ] ) },
	{ "IdleAircraftLR",				INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_idleLR[ ControlBarScheme::IDLE_AIRCRAFT ] ) },
	{ "SelectArmyButtonImage",		INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_idleButtonImage[ ControlBarScheme::IDLE_ARMY ] ) },
	{ "SelectArmyUL",				INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_idleUL[ ControlBarScheme::IDLE_ARMY ] ) },
	{ "SelectArmyLR",				INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_idleLR[ ControlBarScheme::IDLE_ARMY ] ) },
	{ "RadarFrameImage",			INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_radarFrameName ) },
	{ "PowerTrayImage",				INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_powerTrayName ) },
	{ "CommandTabBuildingsButtonImage",	INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_commandTabImage[ 0 ] ) },
	{ "CommandTabGroundButtonImage",		INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_commandTabImage[ 1 ] ) },
	{ "CommandTabAircraftButtonImage",	INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_commandTabImage[ 2 ] ) },
	{ "CommandTabBuildingsUL",	INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_commandTabUL[ 0 ] ) },
	{ "CommandTabBuildingsLR",	INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_commandTabLR[ 0 ] ) },
	{ "CommandTabGroundUL",			INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_commandTabUL[ 1 ] ) },
	{ "CommandTabGroundLR",			INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_commandTabLR[ 1 ] ) },
	{ "CommandTabAircraftUL",		INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_commandTabUL[ 2 ] ) },
	{ "CommandTabAircraftLR",		INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_commandTabLR[ 2 ] ) },
	{ "CommandTabPlateUL",			INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_commandTabPlateUL ) },
	{ "CommandTabPlateLR",			INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_commandTabPlateLR ) },
	{ "CommandTabPageNextImage",	INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_commandTabPageImage[ 0 ] ) },
	{ "CommandTabPagePrevImage",	INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_commandTabPageImage[ 1 ] ) },
	{ "SignalAttackButtonImage",		INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_signalImage[ 0 ] ) },
	{ "SignalDefendButtonImage",		INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_signalImage[ 1 ] ) },
	{ "SignalAttentionButtonImage",	INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_signalImage[ 2 ] ) },
	{ "SignalAttackUL",							INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_signalUL[ 0 ] ) },
	{ "SignalAttackLR",							INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_signalLR[ 0 ] ) },
	{ "SignalDefendUL",							INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_signalUL[ 1 ] ) },
	{ "SignalDefendLR",							INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_signalLR[ 1 ] ) },
	{ "SignalAttentionUL",					INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_signalUL[ 2 ] ) },
	{ "SignalAttentionLR",					INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_signalLR[ 2 ] ) },
	{ "SignalPlateUL",							INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_signalPlateUL ) },
	{ "SignalPlateLR",							INI::parseICoord2D,	NULL, offsetof( ControlBarScheme, m_signalPlateLR ) },
	{ "SignalPlateImage",						INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_signalPlateImageName ) },
	{ "GrownRadarImage",						INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_grownRadarName ) },
	{ "GrownRadarRight",						INI::parseInt,					NULL, offsetof( ControlBarScheme, m_grownRadarRight ) },
	{ "GrownRadarPeriod",						INI::parseInt,					NULL, offsetof( ControlBarScheme, m_grownRadarPeriod ) },
	{ "GrownRadarLedge",						INI::parseInt,					NULL, offsetof( ControlBarScheme, m_grownRadarLedge ) },
	{ "TooltipImage",					INI::parseAsciiString,	NULL, offsetof( ControlBarScheme, m_tooltipName ) },

	{ "CommandMarkerImage",		INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_commandMarkerImage) },
	{ "ExpBarForegroundImage",		INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_expBarForeground) },
	{ "PowerPurchaseImage",			INI::parseMappedImage,				NULL, offsetof( ControlBarScheme, m_powerPurchaseImage) },
	{ "PowerPurchaseCloseButtonEnable",			INI::parseMappedImage,	NULL, offsetof( ControlBarScheme, m_powerPurchaseCloseButtonEnable ) },
	{ "PowerPurchaseCloseButtonHightlited",	INI::parseMappedImage,	NULL, offsetof( ControlBarScheme, m_powerPurchaseCloseButtonHightlited ) },
	{ "PowerPurchaseCloseButtonPushed",			INI::parseMappedImage,	NULL, offsetof( ControlBarScheme, m_powerPurchaseCloseButtonPushed ) },
	{ "PowerPurchaseCloseButtonDisabled",		INI::parseMappedImage,	NULL, offsetof( ControlBarScheme, m_powerPurchaseCloseButtonDisabled ) },

	{ NULL,										NULL,													NULL, 0 }  // keep this last

};

// used to parse the anim types that each animation part of a scheme can have
static const LookupListRec AnimTypeNames[] = 
{
	{ "SLIDE_RIGHT", ControlBarSchemeAnimation::CB_ANIM_SLIDE_RIGHT },
	{ NULL, 0	}
};

static void animSlideRight( ControlBarSchemeAnimation *anim );

//-----------------------------------------------------------------------------
// PUBLIC FUNCTIONS ///////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------
ControlBarSchemeImage::ControlBarSchemeImage( void )
{
	m_name.clear();
	m_position.x = m_position.y = 0;
	m_size.x = m_size.y = 0;
	m_image = NULL;
	m_imageNoTabs = NULL;
	m_layer = 0;
}

ControlBarSchemeImage::~ControlBarSchemeImage( void )
{
	m_image = NULL;
	m_imageNoTabs = NULL;
}

ControlBarSchemeAnimation::ControlBarSchemeAnimation( void )
{
	// Added by Sadullah Nader
	// Initializations missing and needed
	
	m_animDuration.setRaw( 0 );
	m_finalPos.x = m_finalPos.y = 0;

	// End Add
	m_name.clear();
	m_animType = 0;
	m_animImage = NULL;
	m_startPos.x = m_startPos.y = 0;
	m_currentFrame = 0;
}

ControlBarSchemeAnimation::~ControlBarSchemeAnimation( void )
{
	m_animImage = NULL;
}


void ControlBarScheme::reset(void)
{
	for (Int i = 0; i < MAX_CONTROL_BAR_SCHEME_IMAGE_LAYERS; i++)
	{
		ControlBarSchemeImageList::iterator it = m_layer[i].begin();

		while (it != m_layer[i].end())
		{
			ControlBarSchemeImage *im = *it;
			if( im )
				delete im;
			im = NULL;
			it ++;
		}
		m_layer[i].clear();

	}
	if( m_grownRadarGlass )
		m_grownRadarGlass->deleteInstance();
	m_grownRadarGlass = NULL;


	ControlBarSchemeAnimationList::iterator it = m_animations.begin();

	while (it != m_animations.end())
	{
		ControlBarSchemeAnimation *anim = *it;
		if( anim )
		{
			anim->m_animImage = NULL;
			delete(anim);
		}
		anim = NULL;
		it ++;	
	}
	m_animations.clear();

	m_name.clear();
	m_ScreenCreationRes.x = m_ScreenCreationRes.y = 0;
	m_side.clear();
	m_buttonQueueImage = NULL;
	m_rightHUDImage = NULL;
		m_optionsButtonEnable = NULL;
	m_optionsButtonHightlited = NULL;
	m_optionsButtonPushed = NULL;
	m_optionsButtonDisabled = NULL;

	m_idleWorkerButtonEnable = NULL;
	m_idleWorkerButtonHightlited = NULL;
	m_idleWorkerButtonPushed = NULL;
	m_idleWorkerButtonDisabled = NULL;

	m_buddyButtonEnable = NULL;
	m_buddyButtonHightlited = NULL;
	m_buddyButtonPushed = NULL;
	m_buddyButtonDisabled = NULL;

	m_beaconButtonEnable = NULL;
	m_beaconButtonHightlited = NULL;
	m_beaconButtonPushed = NULL;
	m_beaconButtonDisabled = NULL;

	m_genBarButtonIn = NULL;
	m_genBarButtonOn = NULL;

	m_toggleButtonUpIn = NULL;
	m_toggleButtonUpOn = NULL;
	m_toggleButtonUpPushed = NULL;
	m_toggleButtonDownIn = NULL;
	m_toggleButtonDownOn = NULL;
	m_toggleButtonDownPushed = NULL;

	m_commandMarkerImage = NULL;
	m_expBarForeground = NULL;
	m_powerPurchaseImage = NULL;
	m_powerPurchaseCloseButtonEnable = NULL;
	m_powerPurchaseCloseButtonHightlited = NULL;
	m_powerPurchaseCloseButtonPushed = NULL;
	m_powerPurchaseCloseButtonDisabled = NULL;

}

ControlBarScheme::~ControlBarScheme(void)
{
	reset();
}

ControlBarScheme::ControlBarScheme(void)
{

	m_animations.clear();
	for (Int i = 0; i < MAX_CONTROL_BAR_SCHEME_IMAGE_LAYERS; i++)
		m_layer[i].clear();
	m_name.clear();
	m_ScreenCreationRes.x = m_ScreenCreationRes.y = 0;
	m_side.clear();
	m_controlBarPro = FALSE;
	m_buttonQueueImage = NULL;
	m_rightHUDImage = NULL;
	m_buildUpClockColor = GameMakeColor(0,0,0,100);
	m_borderBuildColor = GAME_COLOR_UNDEFINED;
	m_borderActionColor = GAME_COLOR_UNDEFINED;
	m_borderUpgradeColor = GAME_COLOR_UNDEFINED;
	m_borderSystemColor = GAME_COLOR_UNDEFINED;
	//m_buttonQueueImage = TheMappedImageCollection("")
	m_optionsButtonEnable = NULL;
	m_optionsButtonHightlited = NULL;
	m_optionsButtonPushed = NULL;
	m_optionsButtonDisabled = NULL;
	
	// Added By Sadullah Nader
	// Initializations needed 
	
	m_commandBarBorderColor = 0;
	
	//
	m_idleWorkerButtonEnable = NULL;
	m_idleWorkerButtonHightlited = NULL;
	m_idleWorkerButtonPushed = NULL;
	m_idleWorkerButtonDisabled = NULL;

	m_buddyButtonEnable = NULL;
	m_buddyButtonHightlited = NULL;
	m_buddyButtonPushed = NULL;
	m_buddyButtonDisabled= NULL;

	m_beaconButtonEnable = NULL;
	m_beaconButtonHightlited = NULL;
	m_beaconButtonPushed = NULL;
	m_beaconButtonDisabled= NULL;

	m_genBarButtonIn = NULL;
	m_genBarButtonOn = NULL;

	m_toggleButtonUpIn = NULL;
	m_toggleButtonUpOn = NULL;
	m_toggleButtonUpPushed = NULL;
	m_toggleButtonDownIn = NULL;
	m_toggleButtonDownOn = NULL;
	m_toggleButtonDownPushed = NULL;

	m_commandMarkerImage = NULL;
	m_expBarForeground = NULL;

	m_powerPurchaseImage = NULL;
	m_powerPurchaseCloseButtonEnable = NULL;
	m_powerPurchaseCloseButtonHightlited = NULL;
	m_powerPurchaseCloseButtonPushed = NULL;
	m_powerPurchaseCloseButtonDisabled = NULL;

	m_generalButtonEnable = NULL;
	m_generalButtonHightlited = NULL;
	m_generalButtonPushed = NULL;
	m_generalButtonDisabled = NULL;

	m_uAttackButtonEnable = NULL;
	m_uAttackButtonHightlited = NULL;
	m_uAttackButtonPushed = NULL;
	
	m_genArrow = NULL;

	m_minMaxButtonEnable = NULL;
	m_minMaxButtonHightlited = NULL;
	m_minMaxButtonPushed = NULL;
	
	m_minMaxUL.x = 0;
	m_minMaxLR.x = 0;

	m_generalUL.x = 0;
	m_generalLR.x = 0;

	m_uAttackUL.x = 0;
	m_uAttackLR.x = 0;

	m_optionsUL.x = 0;
	m_optionsLR.x = 0;

	m_workerUL.x = 0;
	m_workerLR.x = 0;

	m_chatUL.x = 0;
	m_chatLR.x = 0;

	m_beaconUL.x = 0;
	m_beaconLR.x = 0;

	m_powerBarUL.x = 0;
	m_powerBarLR.x = 0;

	m_minMaxUL.y = 0;
	m_minMaxLR.y = 0;

	m_generalUL.y = 0;
	m_generalLR.y = 0;

	m_uAttackUL.y = 0;
	m_uAttackLR.y = 0;

	m_optionsUL.y = 0;
	m_optionsLR.y = 0;

	m_workerUL.y = 0;
	m_workerLR.y = 0;

	m_chatUL.y = 0;
	m_chatLR.y = 0;

	m_beaconUL.y = 0;
	m_beaconLR.y = 0;

	m_powerBarUL.y = 0;
	m_powerBarLR.y = 0;
	
	m_moneyUL.x = 0;
	m_moneyUL.y = 0;
	
	m_moneyLR.x = 0;
	m_moneyLR.y = 0;
	m_moneyFontSize = 0;
	m_moneyThousands = FALSE;
	m_moneySignPainted = FALSE;
	m_radarUL.x = m_radarUL.y = 0;
	m_radarLR.x = m_radarLR.y = 0;

	for( Int i = 0; i < BLOCK_COUNT; i++ )
	{
		m_blockUL[ i ].x = m_blockUL[ i ].y = 0;
		m_blockLR[ i ].x = m_blockLR[ i ].y = 0;
	}
	m_blockProductionNoTabsUL.x = m_blockProductionNoTabsUL.y = 0;
	m_blockProductionNoTabsLR.x = m_blockProductionNoTabsLR.y = 0;
	for( Int i = 0; i < IDLE_COUNT; i++ )
	{
		m_idleUL[ i ].x = m_idleUL[ i ].y = 0;
		m_idleLR[ i ].x = m_idleLR[ i ].y = 0;
	}
	for( Int i = 0; i < FRAME_PIECE_COUNT; i++ )
		m_radarFrame[ i ] = NULL;
	for( Int i = 0; i < TRAY_PIECE_COUNT; i++ )
		m_powerTray[ i ] = NULL;
	for( Int tab = 0; tab < COMMAND_TAB_IMAGE_COUNT; tab++ )
	{
		for( Int state = 0; state < COMMAND_TAB_STATE_COUNT; state++ )
			m_commandTab[ tab ][ state ] = NULL;
		m_commandTabUL[ tab ].x = m_commandTabUL[ tab ].y = 0;
		m_commandTabLR[ tab ].x = m_commandTabLR[ tab ].y = 0;
	}
	m_commandTabPlateUL.x = m_commandTabPlateUL.y = 0;
	m_commandTabPlateLR.x = m_commandTabPlateLR.y = 0;
	for( Int arrow = 0; arrow < 2; arrow++ )
		for( Int state = 0; state < 4; state++ )
			m_commandTabPage[ arrow ][ state ] = NULL;
	for( Int key = 0; key < SIGNAL_KEY_COUNT; key++ )
	{
		for( Int state = 0; state < 4; state++ )
			m_signal[ key ][ state ] = NULL;
		m_signalUL[ key ].x = m_signalUL[ key ].y = 0;
		m_signalLR[ key ].x = m_signalLR[ key ].y = 0;
	}
	m_signalPlateUL.x = m_signalPlateUL.y = 0;
	m_signalPlateLR.x = m_signalPlateLR.y = 0;
	m_signalPlateImage = NULL;
	for( Int piece = 0; piece < GROWN_PIECE_COUNT; piece++ )
		m_grownRadar[ piece ] = NULL;
	m_grownRadarRight = 0;
	m_grownRadarPeriod = 0;
	m_grownRadarLedge = 0;
	m_grownRadarGlass = NULL;
	for( Int piece = 0; piece < KEY_GRID_PIECE_COUNT; piece++ )
		m_keyGrid[ piece ] = NULL;
	m_tooltip = ControlBarTooltipImages();
}


// The scheme's layout is scaled by the display over this resolution, so a zero here divides by zero.
void ControlBarScheme::validate(void) const
{
	if (m_ScreenCreationRes.x <= 0 || m_ScreenCreationRes.y <= 0)
	{
		DEBUG_CRASH(("ControlBarScheme '%s' has an invalid screen creation resolution (%d, %d)",
			m_name.str(), m_ScreenCreationRes.x, m_ScreenCreationRes.y));
		throw INI_INVALID_DATA;
	}
}

// The retail scheme uses the same scale and anchors as ControlBar.wnd.
struct ControlBarSchemePlacement
{
	Coord2D scale;
	ICoord2D origin;
	ClassicHudLayout hud;
};

static ControlBarSchemePlacement schemePlacement( const ICoord2D &creationRes )
{
	const Int width = TheDisplay->getWidth(), height = TheDisplay->getHeight();
	const Bool retail = TheGlobalData->m_hudLayout == HUD_LAYOUT_RETAIL;
	const ClassicHudLayout hud = ClassicHudLayoutForDisplay();
	const UIRect viewport = retail ? hud.viewport : UIRect{ 0, 0, width, height };
	return { { (Real)viewport.w / creationRes.x, (Real)viewport.h / creationRes.y },
		{ viewport.x, viewport.y }, hud };
}

static void placeSchemeWindow( GameWindow *win, const ICoord2D& ul, const ICoord2D& lr,
	const ControlBarSchemePlacement& placement, Bool radarLamp = FALSE )
{
	Int parX = 0, parY = 0;
	GameWindow *parent = win->winGetParent();
	if( parent )
		parent->winGetScreenPosition( &parX, &parY );
	Int shift = 0;
	if( placement.hud.isSplit() )
	{
		const Real center = placement.origin.x + ( ul.x + lr.x ) * 0.5f * placement.scale.x;
		shift = placement.hud.shift( radarLamp ? ClassicHudLayout::RADAR : placement.hud.panelForX( center ) );
	}
	Int x = ul.x * placement.scale.x + placement.origin.x + shift - parX;
	Int y = ul.y * placement.scale.y + placement.origin.y - parY;
	const Int width = ( lr.x - ul.x ) * placement.scale.x + COMMAND_BAR_SIZE_OFFSET;
	if( radarLamp && placement.hud.isSplit() )
	{
		// GLA's lamp was fitted to a post across the join. Seat it in the split radar's top rail.
		const Int edge = placement.hud.panelAtRest( ClassicHudLayout::RADAR ).hi.x;
		const Int mountX = edge - parX - width - placement.hud.scaleX( 5 );
		if( x > mountX )
		{
			x = mountX;
			y -= placement.hud.scaleY( 5 );
		}
	}
	win->winSetPosition( x, y );
	win->winSetSize( width, ( lr.y - ul.y ) * placement.scale.y + COMMAND_BAR_SIZE_OFFSET );
}

/// <prefix><middle><suffix> for each suffix from the mapped images; every one NULL when the scheme names no prefix
static void findPieces( const AsciiString& prefix, const char *middle, const char *const *suffixes, Int count, const Image **out )
{
	for( Int i = 0; i < count; i++ )
	{
		out[ i ] = NULL;
		if( prefix.isEmpty() )
			continue;
		AsciiString name = prefix;
		name.concat( middle );
		name.concat( suffixes[ i ] );
		out[ i ] = TheMappedImageCollection->findImageByName( name );
	}
}

struct ClassicHudJoin;
static const ClassicHudJoin *classicHudJoin( const Image *image );
static const Int UNIFIED_STANDARD_SLOTS = 14;
static const Int UNIFIED_GRID_SLOTS = 18;

static Bool unifiedBarImage( const Image *image )
{
	if( classicHudJoin( image ) )
		return TRUE;

	// Recognise the bottom plate, independently of the faction and profile
	// names. These images have no retail split seams in classicHudJoin.
	static const char *const plates[] = {
		"InGameUIAmericaBase2", "InGameUIChinaBase2", // Talon and Black Hand
		"CWCusCommandBar", "CWCruCommandBar",
		"AmericaProCommandBar", "ChinaProCommandBar", "GlaProCommandBar",
		"RussiaProCommandBar", "ECAProCommandBar", "JapanProCommandBar"
	};
	for( const char *plate : plates )
		if( image->getName().compareNoCase( plate ) == 0 )
			return TRUE;
	return FALSE;
}

static void loadUnifiedHud( ControlBarScheme &scheme, const ClassicHudLayout &hud )
{
	scheme.m_unifiedPanels[0].frame = NULL;
	scheme.m_unifiedGrid18 = NULL;
	scheme.m_unifiedRadarOffset = 0;
	if( !hud.isUnified() || TheGlobalData->m_hudLayout != HUD_LAYOUT_RETAIL || !TheControlBar )
		return;

	Bool supported = FALSE;
	for( const auto &layer : scheme.m_layer )
		for( const auto *part : layer )
			if( part && part->m_image && unifiedBarImage( part->m_image ) )
				supported = TRUE;
	if( !supported )
		return;

	// Count windows, including hidden commands. Cold War Crisis uses 17
	// windows, the last three of which overlap other buttons in its own bar.
	Int slots = 0;
	for( Int i = 0; i < MAX_COMMANDS_PER_SET; ++i )
	{
		if( !TheControlBar->hasCommandWindow( i ) )
			continue;
		if( i != slots )
			return;
		++slots;
	}
	if( slots != UNIFIED_STANDARD_SLOTS && slots != 17 && slots != UNIFIED_GRID_SLOTS )
		return;
	if( slots > UNIFIED_STANDARD_SLOTS )
	{
		scheme.m_unifiedGrid18 = TheMappedImageCollection->findImageByName( "UnifiedGrid18" );
		if( !scheme.m_unifiedGrid18 )
			return;
	}

	static const char *const names[] = { "UnifiedRadar", "UnifiedCommands", "UnifiedSelection" };
	static_assert( ARRAY_SIZE( names ) == ClassicHudLayout::PANEL_COUNT &&
		ARRAY_SIZE( names ) == ARRAY_SIZE( scheme.m_unifiedPanels ), "Unified panel count" );
	for( Int i = 0; i < ClassicHudLayout::PANEL_COUNT; ++i )
	{
		AsciiString name = names[i];
		auto &panel = scheme.m_unifiedPanels[i];
		panel.frame = TheMappedImageCollection->findImageByName( name );
		name.concat( "Accent" );
		panel.accent = TheMappedImageCollection->findImageByName( name );
		if( !panel.frame || !panel.accent )
		{
			scheme.m_unifiedPanels[0].frame = NULL;
			return;
		}
	}
}

// Match the live hit targets to the sockets on the three faceplates. All
// positions are local to a panel in the same 800x600 space as ControlBar.wnd.
// Keep the actual buttons (including their hotkeys, tooltips and callbacks).
struct UnifiedHudWindows
{
	const ClassicHudLayout &hud;
	static constexpr Int radar = ClassicHudLayout::RADAR;
	static constexpr Int commands = ClassicHudLayout::COMMANDS;
	static constexpr Int selection = ClassicHudLayout::SELECTION;

	GameWindow *place( const char *name, const IRegion2D &r ) const
	{
		GameWindow *win = TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( name ) );
		if( win )
		{
			ICoord2D parent = {};
			if( win->winGetParent() )
				win->winGetParent()->winGetScreenPosition( &parent.x, &parent.y );
			win->winSetPosition( r.lo.x - parent.x, r.lo.y - parent.y );
			win->winSetSize( r.width(), r.height() );
		}
		return win;
	}

	GameWindow *place( const char *name, Int panel, Real x, Int y, Int w, Int h ) const
	{
		const auto origin = hud.frameAtRest( panel ).lo;
		const Int left = origin.x + hud.scaleX( x ), top = origin.y + hud.scaleY( y );
		return place( name, { { left, top }, { left + hud.scaleX( w ), top + hud.scaleY( h ) } } );
	}

	void fitWideWindows() const;
	void fitContextWindows() const;
	void apply( Bool grid18, Bool wide ) const;
};

void UnifiedHudWindows::fitWideWindows() const
{
	// Fit clipping parents before their children. Pro bars put commands
	// directly under the root, while the 1066-wide bars use CenterBackground.
	GameWindow *root = TheWindowManager->winGetWindowFromId( NULL, NAMEKEY( "ControlBar.wnd:ControlBarParent" ) );
	if( !root )
		return;
	const Int top = hud.viewport.y + hud.scaleY( 410 );
	root->winSetPosition( hud.area.lo.x, top );
	root->winSetSize( hud.area.width(), hud.viewport.y + hud.viewport.h - top );
	place( "ControlBar.wnd:CenterBackground", commands, 7, 479, 432, 121 );

	place( "ControlBar.wnd:CommandWindow", UnifiedCommandLayout( hud ).bounds );

	// The portrait covers four of the nine queue sockets. Upgrades run
	// clockwise down the right edge and back along the bottom.
	place( "ControlBar.wnd:RightHUD", selection, 14, 483, 141, 109 );
	place( "ControlBar.wnd:ProductionQueueWindow", selection, 14, 483, 141, 109 );
	place( "ControlBar.wnd:WinUnitSelected", selection, 14, 483, 141, 109 );
	place( "ControlBar.wnd:CameoWindow", selection, 15, 484, 91, 69 );
	for( Int i = 0; i < 9; ++i )
	{
		const Int col = i % 3, row = i / 3;
		static const Int left[] = { 15, 61, 108 }, topY[] = { 484, 519, 555 };
		AsciiString name;
		name.format( "ControlBar.wnd:ButtonQueue%02d", i + 1 );
		place( name.str(), selection, left[col], topY[row], 45, 34 );
		if( col == 2 || row == 2 )
		{
			name.format( "ControlBar.wnd:UnitUpgrade%d", col == 2 ? row + 1 : 5 - col );
			place( name.str(), selection, left[col], topY[row], 45, 34 );
		}
	}
	place( "ControlBar.wnd:ExpBarForeground", selection, 159, 484, 21, 107 );
	place( "ControlBar.wnd:GeneralsExp", selection, 162, 503, 13, 87 );

	// Pro bars use separate input blockers for the visible metalwork.
	place( "ControlBar.wnd:ControlBarProBlockInputRadar", radar, 0, 438, 189, 162 );
	place( "ControlBar.wnd:ControlBarProBlockInputProduction", commands, 0, 464, 446, 136 );
	place( "ControlBar.wnd:ControlBarProBlockInputMoney", commands, 152, 429, 142, 35 );
	place( "ControlBar.wnd:ControlBarProBlockInputUpgrades", selection, 0, 470, 197, 130 );
	place( "ControlBar.wnd:ControlBarProBlockInputGenPowerButton", selection, 43, 430, 143, 40 );
}

// The regular seven-column sockets are part of the command plate itself.
// Paint one opaque inset over them only while a replacement window is shown.
// Using the window's screen rect also follows the bar's slide and collapse.
static IRegion2D unifiedWindowRect( GameWindow *window )
{
	ICoord2D origin, size;
	window->winGetScreenPosition( &origin.x, &origin.y );
	window->winGetSize( &size.x, &size.y );
	return { origin, { origin.x + size.x, origin.y + size.y } };
}

static void drawUnifiedProgress( const IRegion2D &track, Int percent )
{
	const Int w = track.width(), h = track.height();
	if( w < 1 || h < 1 )
		return;
	const Int x = track.lo.x, y = track.lo.y;
	const Int rim = MIN( (h - 1) / 2, MAX( 1, h / 7 ) );
	const Int filled = ((w - 2 * rim) * MIN( 100, MAX( 0, percent ) ) + 50) / 100;
	TheDisplay->beginBatch2D();
	TheDisplay->drawFillRect( x, y, w, h, GameMakeColor( 4, 9, 14, 255 ) );
	TheDisplay->drawFillRect( x + rim, y + rim, w - 2 * rim, h - 2 * rim, GameMakeColor( 47, 64, 76, 255 ) );
	if( filled > 0 )
	{
		TheDisplay->drawFillRect( x + rim, y + rim, filled, h - 2 * rim, GameMakeColor( 232, 164, 60, 255 ) );
		TheDisplay->drawFillRect( x + rim, y + rim, filled, MAX( 1, (h - 2 * rim) / 3 ), GameMakeColor( 255, 220, 135, 255 ) );
	}
	if( h >= 7 )
		for( Int i = 1; i < 20; ++i )
			TheDisplay->drawFillRect( x + w * i / 20, y + rim, MAX( 1, rim / 2 ), h - 2 * rim, GameMakeColor( 6, 12, 18, 170 ) );
	TheDisplay->endBatch2D();
}

static void drawUnifiedTimerProgress( GameWindow *window, WinInstanceData * )
{
	// The progress gadget stores its current percentage in the user data.
	drawUnifiedProgress( unifiedWindowRect( window ), (Int)(intptr_t)window->winGetUserData() );
}

static void drawUnifiedPane( GameWindow *window, WinInstanceData * )
{
	const IRegion2D r = unifiedWindowRect( window );
	const Int x = r.lo.x, y = r.lo.y, w = r.width(), h = r.height();
	const Int edge = MAX( 1, h / UnifiedCommandLayout::HEIGHT );
	// Keep the bevel sharp at any HUD scale without stretching a small button socket.
	TheDisplay->beginBatch2D();
	TheDisplay->drawFillRect( x, y, w, h, GameMakeColor( 6, 11, 16, 255 ) );
	TheDisplay->drawFillRect( x + edge, y + edge, w - 2 * edge, h - 2 * edge, GameMakeColor( 50, 66, 78, 255 ) );
	TheDisplay->drawLine( x + w / 2, y + 2 * edge, x + w / 2, y + h - 2 * edge, w - 4 * edge,
		GameMakeColor( 13, 22, 30, 255 ), GameMakeColor( 30, 43, 55, 255 ) );
	TheDisplay->endBatch2D();

	// Frame only the action the panel offers, using the same socket as
	// the production queue. Some timed buildings have no action.
	if( const Image *socket = window->winGetEnabledImage( 0 ) )
		for( GameWindow *button = window->winGetChild(); button; button = button->winGetNext() )
			if( !button->winIsHidden() && BitTest( button->winGetStyle(), GWS_PUSH_BUTTON ) )
			{
				const IRegion2D b = unifiedWindowRect( button );
				const Int pad = MAX( 1, h / 21 );
				TheDisplay->drawImage( socket, b.lo.x - pad, b.lo.y - pad, b.hi.x + pad, b.hi.y + pad );
			}
}

static void drawUnifiedConstruction( GameWindow *window, WinInstanceData *data )
{
	drawUnifiedPane( window, data );
	const UnifiedCommandLayout layout( unifiedWindowRect( window ) );
	drawUnifiedProgress( layout.progress(), (Int)(intptr_t)window->winGetUserData() );
	const IRegion2D title = layout.building();
	DisplayString *label = data->getTextDisplayString();
	if( !label )
		return;
	Int w, h;
	label->getSize( &w, &h );
	if( w <= title.width() && h <= title.height() )
		label->draw( title.lo.x, title.lo.y + (title.height() - h) / 2,
			GameMakeColor( 226, 236, 244, 255 ), GameMakeColor( 0, 0, 0, 255 ) );
}

// Both the title and countdown use the same height. Preserve the number
// even when a translation cannot fit at the smallest readable font size.
static void fitUnifiedCaption( DisplayString *label, const IRegion2D &space, const UnicodeString &compact )
{
	label->setWordWrap( 0 );
	for( Int pt = MAX( 6, (space.height() * 13 + 21) / 42 ); pt >= 6; --pt )
	{
		label->setFont( TheFontLibrary->getFont( "Arial", pt, TRUE ) );
		Int w, h;
		label->getSize( &w, &h );
		if( w > 0 && w <= space.width() && h <= space.height() )
			return;
	}
	label->setText( compact );
}

void UnifiedCommands::fitTimer( GameWindow *caption, Int minutes, Int seconds )
{
	GameWindow *pane = caption ? caption->winGetParent() : NULL;
	if( !pane || pane->winGetDrawFunc() != drawUnifiedPane || !BitTest( caption->winGetStyle(), GWS_STATIC_TEXT ) )
		return;
	TextData *td = static_cast<TextData *>( caption->winGetUserData() );
	if( td && td->text )
	{
		UnicodeString clock;
		clock.format( u"%d:%02d", minutes, seconds );
		fitUnifiedCaption( td->text, unifiedWindowRect( caption ), clock );
	}
}

void UnifiedCommands::updateConstruction( GameWindow *pane, const Object *site, Bool newSelection )
{
	if( !pane || pane->winGetDrawFunc() != drawUnifiedConstruction )
		return;
	// Snapshot the percentage like the OCL gadget. A stalled builder can
	// change the time estimate without making any progress on the structure.
	const Int percent = MIN( 100, MAX( 0, REAL_TO_INT( site->getConstructionPercent() + 0.5f ) ) );
	if( !newSelection && (Int)(intptr_t)pane->winGetUserData() == percent )
		return;
	pane->winSetUserData( (void *)(intptr_t)percent );
	const Drawable *draw = site->getDrawable();
	const UnicodeString &name = (draw ? draw->getTemplate() : site->getTemplate())->getDisplayName();
	if( !newSelection && pane->winGetText().compare( name ) == 0 )
		return;

	// The window owns the title, independently of the countdown.
	UnicodeString progress;
	progress.format( u"%d%%", percent );
	pane->winSetText( name );
	const UnifiedCommandLayout layout( unifiedWindowRect( pane ) );
	fitUnifiedCaption( pane->winGetInstanceData()->getTextDisplayString(), layout.building(), progress );
}

void UnifiedHudWindows::fitContextWindows() const
{
	const UnifiedCommandLayout layout( hud );
	const Image *socket = TheMappedImageCollection->findImageByName( "UnifiedQueue" );
	auto panel = [&]( const char *name, GameWinDrawFunc draw, const Image *well )
	{
		if( GameWindow *pane = place( name, layout.bounds ) )
		{
			// Stock parent windows suppress their own draw callback.
			pane->winClearStatus( WIN_STATUS_SEE_THRU );
			pane->winSetEnabledImage( 0, well );
			pane->winSetDrawFunc( draw );
		}
	};
	panel( "ControlBar.wnd:UnderConstructionWindow", drawUnifiedConstruction, socket );
	panel( "ControlBar.wnd:OCLTimerWindow", drawUnifiedPane, socket );
	panel( "ControlBar.wnd:BeaconWindow", drawUnifiedPane, NULL );

	// Pro layouts have their own painted backplates. Retain the input
	// blocker and the native controls, including their callbacks and keys.
	place( "ControlBar.wnd:ControlBarProBlockInputBeacon", layout.bounds );
	for( const char *name : { "ControlBar.wnd:ControlBarProOverlayConstruction",
			"ControlBar.wnd:ControlBarProOverlayOCLTimer", "ControlBar.wnd:ControlBarProOverlayBeacon" } )
		if( GameWindow *overlay = TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( name ) ) )
			overlay->winHide( TRUE );

	auto caption = [&]( const char *name, const IRegion2D &area, Bool center )
	{
		GameWindow *text = place( name, area );
		if( !text || !BitTest( text->winGetStyle(), GWS_STATIC_TEXT ) )
			return;
		GadgetStaticTextSetEnabledColor( text, WIN_COLOR_UNDEFINED );
		GadgetStaticTextSetEnabledBorderColor( text, WIN_COLOR_UNDEFINED );
		text->winSetEnabledTextColors( GameMakeColor( 255, 221, 145, 255 ), GameMakeColor( 0, 0, 0, 255 ) );
		text->winSetStatus( WIN_STATUS_ONE_LINE );
		GadgetStaticTextSetFont( text, TheFontLibrary->getFont( "Arial", MAX( 6, hud.scaleY( 13 ) ), TRUE ) );
		if( TextData *td = static_cast<TextData *>( text->winGetUserData() ) )
		{
			td->centered = center;
			td->centeredVertically = TRUE;
			td->leftMargin = 0;
		}
	};
	place( "ControlBar.wnd:ButtonCancelConstruction", layout.cancel() );
	caption( "ControlBar.wnd:UnderConstructionDesc", layout.remaining(), TRUE );
	// The original three-part button images have fixed end caps. At small
	// sizes they overlap the neighbouring controls. Keep the native text
	// and input handling, using the gadgets' scalable solid borders instead.
	auto beaconControl = [&]( const char *name, const IRegion2D &area )
	{
		GameWindow *win = place( name, area );
		if( !win )
			return;
		const Bool entry = BitTest( win->winGetStyle(), GWS_ENTRY_FIELD ) != 0;
		if( !entry && !BitTest( win->winGetStyle(), GWS_PUSH_BUTTON ) )
			return;
		const Color ink = GameMakeColor( 6, 12, 18, 255 );
		const Color text = GameMakeColor( 226, 236, 244, 255 );
		const Color gold = GameMakeColor( 255, 221, 145, 255 );
		win->winSetDrawFunc( entry ? TheWindowManager->getTextEntryDrawFunc() : TheWindowManager->getPushButtonDrawFunc() );
		win->winSetEnabledColor( 0, entry ? ink : GameMakeColor( 39, 56, 69, 255 ) );
		win->winSetEnabledBorderColor( 0, GameMakeColor( 101, 126, 143, 255 ) );
		win->winSetEnabledTextColors( text, ink );
		win->winSetHiliteColor( 0, entry ? ink : GameMakeColor( 64, 76, 80, 255 ) );
		win->winSetHiliteBorderColor( 0, gold );
		win->winSetHiliteTextColors( entry ? text : gold, ink );
		if( !entry )
		{
			win->winSetHiliteColor( 1, ink );
			win->winSetHiliteBorderColor( 1, gold );
		}
	};
	beaconControl( "ControlBar.wnd:ButtonDeleteBeacon", layout.beaconDelete() );
	caption( "ControlBar.wnd:StaticTextBeaconLabel", layout.beaconLabel(), FALSE );
	beaconControl( "ControlBar.wnd:EditBeaconText", layout.beaconEdit() );
	beaconControl( "ControlBar.wnd:ButtonClearBeaconText", layout.beaconClear() );
	caption( "ControlBar.wnd:OCLTimerStaticText", layout.timer(), FALSE );
	if( GameWindow *bar = place( "ControlBar.wnd:OCLTimerProgressBar", layout.timerProgress() ) )
		bar->winSetDrawFunc( drawUnifiedTimerProgress );
	place( "ControlBar.wnd:OCLTimerSellButton", layout.sell() );
}

void UnifiedHudWindows::apply( Bool grid18, Bool wide ) const
{
	if( wide )
		fitWideWindows();
	fitContextWindows();
	static const char *const states[] = { "", "H", "P", "D" };
	const auto key = [&]( const char *name, const char *art, Int x, Int y, Int w, Int h, Int panel,
			const Image **images )
	{
		findPieces( "Unified", art, states, ARRAY_SIZE( states ), images );
		GameWindow *win = place( name, panel, x, y, w, h );
		if( win )
		{
			GadgetButtonSetEnabledImage( win, images[0] );
			GadgetButtonSetHiliteImage( win, images[1] );
			GadgetButtonSetHiliteSelectedImage( win, images[2] );
			GadgetButtonSetDisabledImage( win, images[3] );
		}
	};

	const Image *images[4];
	key( "ControlBar.wnd:ButtonOptions", "Options", 10, 493, 32, 22, commands, images );
	key( "ControlBar.wnd:ButtonIdleWorker", "Worker", 10, 518, 32, 22, commands, images );
	key( "ControlBar.wnd:ButtonPlaceBeacon", "Beacon", 10, 543, 32, 22, commands, images );
	key( "ControlBar.wnd:PopupCommunicator", "Chat", 10, 568, 32, 22, commands, images );
	place( "ControlBar.wnd:MoneyDisplay", commands, 164, 439, 118, 21 );
	place( "ControlBar.wnd:PowerWindow", commands, 83, 469, 280, 7 );
	if( grid18 || wide )
	{
		// Slots run down each column. Keep the original command windows so
		// orders, key bindings and tooltips all follow the visible icons.
		const Int count = grid18 ? UNIFIED_GRID_SLOTS : UNIFIED_STANDARD_SLOTS;
		for( Int i = 0; i < count; ++i )
		{
			AsciiString name;
			name.format( "ControlBar.wnd:ButtonCommand%02d", i + 1 );
			if( grid18 )
				place( name.str(), commands, 48 + (i / 2) * 42.5f, 495 + (i % 2) * 51, 39, 42 );
			else
				place( name.str(), commands, 48 + (i / 2) * 55, 494 + (i % 2) * 51, 50, 44 );
		}
		GameWindow *clock = place( "ControlBar.wnd:Clock", commands, 24, 434, 112, 30 );
		const Image *image = TheMappedImageCollection->findImageByName( "UnifiedClock" );
		if( clock && image )
		{
			clock->winSetStatus( WIN_STATUS_IMAGE );
			clock->winSetEnabledImage( 0, image );
			clock->winSetHiliteImage( 0, image );
		}
	}
	const Image *down[4], *up[4], *rank[4];
	key( "ControlBar.wnd:ButtonLarge", "Down", 50, 439, 51, 24, selection, down );
	key( "ControlBar.wnd:ButtonGeneral", "General", 106, 439, 72, 24, selection, rank );
	findPieces( "Unified", "Up", states, ARRAY_SIZE( states ), up );
	// setUpDownImages expects the highlighted image before the normal one.
	TheControlBar->updateUpDownImages( up[1], up[0], up[2], down[1], down[0], down[2], rank[0], rank[1] );

	GameWindow *map = place( "ControlBar.wnd:LeftHUD", radar, 11, 443, 167, 152 );
	// EPA puts LeftHUDInput on an invisible child over the map.
	if( wide && map )
	{
		for( GameWindow *input = map->winGetChild(); input; input = input->winGetNext() )
			if( input->winGetInputFunc() == LeftHUDInput )
			{
				input->winSetPosition( 0, 0 );
				input->winSetSize( hud.scaleX( 167 ), hud.scaleY( 152 ) );
			}
	}
	GameWindow *alert = place( "ControlBar.wnd:WinUAttack", ClassicHudLayout::RADAR, 137, 421, 37, 14 );
	if( alert )
	{
		alert->winSetEnabledImage( 0, TheMappedImageCollection->findImageByName( "UnifiedAlert" ) );
		alert->winSetDisabledImage( 0, TheMappedImageCollection->findImageByName( "UnifiedAlertOn" ) );
	}
	GameWindow *experience = TheWindowManager->winGetWindowFromId( NULL, NAMEKEY( "ControlBar.wnd:ExpBarForeground" ) );
	if( experience )
		experience->winSetEnabledImage( 0, TheMappedImageCollection->findImageByName( "UnifiedExperience" ) );
	TheControlBar->updateBuildQueueDisabledImages( TheMappedImageCollection->findImageByName( "UnifiedQueue" ) );
	TheControlBar->updateRightHUDImage( TheMappedImageCollection->findImageByName( "UnifiedPortrait" ) );
	TheControlBar->updateBorderColor( GameMakeColor( 55, 69, 80, 255 ) );
}

static const char *const theFrameSuffixes[ ControlBarScheme::FRAME_PIECE_COUNT ] = { "TL", "T", "TR", "L", "C", "R", "BL", "B", "BR" };

void ControlBarTooltipImages::find( const AsciiString& prefix )
{
	// the generator's TIP_ICONS, in ICON_* order
	static const char *const iconSuffixes[ ICON_COUNT ] =
		{ "Money", "Time", "Health", "Armor", "Damage", "Rate", "Range", "Speed", "Power" };
	findPieces( prefix, "Tip", theFrameSuffixes, ControlBarScheme::FRAME_PIECE_COUNT, card );
	findPieces( prefix, "TipHead", theFrameSuffixes, 3, head );
	findPieces( prefix, "CursorTip", theFrameSuffixes, ControlBarScheme::FRAME_PIECE_COUNT, cursor );
	findPieces( prefix, "TipIcon", iconSuffixes, ICON_COUNT, icon );
	static const char *const tabSuffix[ 1 ] = { "TabPanel" };
	findPieces( prefix, "", tabSuffix, 1, &tabPanel );
}

static Color unifiedHudAccent( Color factionColor );

void ControlBarScheme::init(void)
{
	// before anything below lays the bar out: layoutPanels fits the radar's frame from these
	static const char *const traySuffixes[ TRAY_PIECE_COUNT ] =
		{ "Cell", "EdgeTop", "EdgeLeft", "EdgeBottom", "CornerTopLeft", "CornerBottomLeft", "Step" };
	findPieces( m_radarFrameName, "", theFrameSuffixes, FRAME_PIECE_COUNT, m_radarFrame );
	findPieces( m_powerTrayName, "", traySuffixes, TRAY_PIECE_COUNT, m_powerTray );
	static const char *const tabStates[ COMMAND_TAB_STATE_COUNT ] = { "", "H", "P", "I", "O" };
	for( Int tab = 0; tab < COMMAND_TAB_IMAGE_COUNT; tab++ )
		findPieces( m_commandTabImage[ tab ], "", tabStates, COMMAND_TAB_STATE_COUNT, m_commandTab[ tab ] );
	for( Int arrow = 0; arrow < 2; arrow++ )
		findPieces( m_commandTabPageImage[ arrow ], "", tabStates, 4, m_commandTabPage[ arrow ] );
	for( Int key = 0; key < SIGNAL_KEY_COUNT; key++ )
		findPieces( m_signalImage[ key ], "", tabStates, 4, m_signal[ key ] );
	findPieces( m_signalPlateImageName, "", tabStates, 1, &m_signalPlateImage );
	static const char *const grownSuffixes[ GROWN_PIECE_COUNT ] = { "TL", "T", "TR", "L", "R", "BL", "B", "BR", "C" };
	findPieces( m_grownRadarName, "", grownSuffixes, GROWN_PIECE_COUNT, m_grownRadar );
	// Key Grid's console, hud_key_grid.py's pieces under the tooltip art's prefix (AmericaPro, ChinaPro...)
	static const char *const keyGridSuffixes[ KEY_GRID_PIECE_COUNT ] =
	{
		"Deck", "Right", "BoxTL", "BoxT", "BoxTR", "BoxL", "BoxC", "BoxR", "BoxBL", "BoxB", "BoxBR",
		"Spine", "Shoulder", "ShelfLeft", "ShelfMid", "ShelfRight", "QueueCap", "QueueCell", "QueueLast", "KeyEmpty",
		"ToolOptions", "ToolOptionsH", "ToolOptionsP", "ToolOptionsI", "ToolBeacon", "ToolBeaconH", "ToolBeaconP", "ToolBeaconI",
		"ToolWorker", "ToolWorkerH", "ToolWorkerP", "ToolWorkerI", "ToolChat", "ToolChatH", "ToolChatP", "ToolChatI",
		"SwitchGroup", "SwitchGroupH", "SwitchGroupP", "SwitchGroupI", "SwitchBack", "SwitchBackH", "SwitchBackP", "SwitchBackI"
	};
	findPieces( m_tooltipName, "KeyGrid", keyGridSuffixes, KEY_GRID_PIECE_COUNT, m_keyGrid );

	// C taken at the point in its middle, which bilinear filtering answers with the average of the
	// four texels round it wherever the quad is drawn: one flat colour however far it stretches
	if( m_grownRadarGlass )
		m_grownRadarGlass->deleteInstance();
	m_grownRadarGlass = NULL;
	if( const Image *c = m_grownRadar[ GROWN_C ] )
	{
		m_grownRadarGlass = newInstance( Image );
		m_grownRadarGlass->setName( c->getName() );
		m_grownRadarGlass->setFilename( c->getFilename() );
		m_grownRadarGlass->setTextureWidth( c->getTextureSize()->x );
		m_grownRadarGlass->setTextureHeight( c->getTextureSize()->y );
		ICoord2D size = *c->getImageSize();
		m_grownRadarGlass->setImageSize( &size );
		m_grownRadarGlass->setStatus( c->getStatus() );
		const Region2D *uv = c->getUV();
		Region2D middle;
		middle.lo.x = middle.hi.x = ( uv->lo.x + uv->hi.x ) * 0.5f;
		middle.lo.y = middle.hi.y = ( uv->lo.y + uv->hi.y ) * 0.5f;
		m_grownRadarGlass->setUV( &middle );
	}
	m_tooltip.find( m_tooltipName );

	if(TheControlBar)
	{
		TheControlBar->switchControlBarStage(CONTROL_BAR_STAGE_DEFAULT);
		TheControlBar->updateBuildQueueDisabledImages( m_buttonQueueImage );
		TheControlBar->updateRightHUDImage(m_rightHUDImage);
		TheControlBar->updateBuildUpClockColor( m_buildUpClockColor );
		TheControlBar->updateCommanBarBorderColors(m_borderBuildColor, m_borderActionColor, m_borderUpgradeColor,m_borderSystemColor);
		TheControlBar->updateBorderColor(m_commandBarBorderColor);
		//TheControlBar->updateCommandMarkerImage(m_commandMarkerImage);
		TheControlBar->updateSlotExitImage(m_commandMarkerImage);
		TheControlBar->updateUpDownImages(m_toggleButtonUpIn, m_toggleButtonUpOn, m_toggleButtonUpPushed, m_toggleButtonDownIn, m_toggleButtonDownOn, m_toggleButtonDownPushed, m_generalButtonEnable, m_generalButtonHightlited);
		TheControlBar->setArrowImage( m_genArrow);
	}
	GameWindow *win = NULL;

	const ControlBarSchemePlacement placement = schemePlacement( m_ScreenCreationRes );
	const ClassicHudLayout panels = ClassicHudLayoutForDisplay( TRUE );
	loadUnifiedHud( *this, panels );

	// The bar is at its default position now. Its painting and its windows
	// move together when minimised, so apply the animation offset only at draw time.
	m_clockBounds = {};
	if( placement.hud.isSplit() )
	{
		win = TheWindowManager->winGetWindowFromId( NULL, NAMEKEY( "ControlBar.wnd:Clock" ) );
		if( win )
		{
			ICoord2D size;
			win->winGetScreenPosition( &m_clockBounds.lo.x, &m_clockBounds.lo.y );
			win->winGetSize( &size.x, &size.y );
			m_clockBounds.hi = { m_clockBounds.lo.x + size.x, m_clockBounds.lo.y + size.y };
		}
	}

	win= TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "ControlBar.wnd:PopupCommunicator" ) );
	if(win)	
	{
//		DEBUG_ASSERTCRASH(m_buddyButtonEnable,     ("No enable button image for communicator in scheme %s!\n", m_name.str()));
//		DEBUG_ASSERTCRASH(m_buddyButtonHightlited, ("No hilite button image for communicator in scheme %s!\n", m_name.str()));
//		DEBUG_ASSERTCRASH(m_buddyButtonPushed,     ("No pushed button image for communicator in scheme %s!\n", m_name.str()));
		GadgetButtonSetEnabledImage(win, m_buddyButtonEnable);
		GadgetButtonSetHiliteImage(win, m_buddyButtonHightlited);
		GadgetButtonSetHiliteSelectedImage(win, m_buddyButtonPushed);
		GadgetButtonSetDisabledImage(win, m_buddyButtonDisabled);
		placeSchemeWindow( win, m_chatUL, m_chatLR, placement );
	}
	// The fork's left column reads options, last alert, idle worker, chat.  The Classic layout puts the
	// idle worker under options where the original game had it, and the alert key below it (issue
	// #232); EA's own schemes already stand them that way round and are left alone.
	const Bool swapWorkerAndBeacon = TheGlobalData->m_hudLayout == HUD_LAYOUT_RETAIL
		&& m_workerLR.x > m_workerUL.x && m_beaconLR.x > m_beaconUL.x && m_workerUL.y > m_beaconUL.y;
	const ICoord2D &workerUL = swapWorkerAndBeacon ? m_beaconUL : m_workerUL;
	const ICoord2D &workerLR = swapWorkerAndBeacon ? m_beaconLR : m_workerLR;
	const ICoord2D &beaconUL = swapWorkerAndBeacon ? m_workerUL : m_beaconUL;
	const ICoord2D &beaconLR = swapWorkerAndBeacon ? m_workerLR : m_beaconLR;

	win= TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "ControlBar.wnd:ButtonIdleWorker" ) );
	if(win)
	{
		GadgetButtonSetEnabledImage(win, m_idleWorkerButtonEnable);
		GadgetButtonSetHiliteImage(win, m_idleWorkerButtonHightlited);
		GadgetButtonSetHiliteSelectedImage(win, m_idleWorkerButtonPushed);
		GadgetButtonSetDisabledImage(win, m_idleWorkerButtonDisabled);
		placeSchemeWindow( win, workerUL, workerLR, placement );
	}

	//
	// The idle infantry, vehicle and aircraft buttons stand in a column at the grid's right end, the
	// select army button in the left one.  A scheme that does not place one shrinks it to nothing
	// rather than leave it at the .wnd's 0,0.
	//
	static const char *const idleNames[ IDLE_COUNT ] =
	{
		"ControlBar.wnd:ButtonIdleInfantry",
		"ControlBar.wnd:ButtonIdleVehicle",
		"ControlBar.wnd:ButtonIdleAircraft",
		"ControlBar.wnd:ButtonSelectArmy",
	};
	for( Int i = 0; i < IDLE_COUNT; i++ )
	{
		win = TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( idleNames[ i ] ) );
		if( win == NULL )
			continue;
		if( m_idleLR[ i ].x <= m_idleUL[ i ].x )
		{
			win->winSetSize( 0, 0 );
			continue;
		}
		static const char *const states[ 4 ] = { "", "H", "P", "I" };
		const Image *image[ 4 ];
		findPieces( m_idleButtonImage[ i ], "", states, 4, image );
		GadgetButtonSetEnabledImage( win, image[ 0 ] );
		GadgetButtonSetHiliteImage( win, image[ 1 ] );
		GadgetButtonSetHiliteSelectedImage( win, image[ 2 ] );
		GadgetButtonSetDisabledImage( win, image[ 3 ] );
		placeSchemeWindow( win, m_idleUL[ i ], m_idleLR[ i ], placement );
	}

	win= TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "ControlBar.wnd:ExpBarForeground" ) );
	if(win)	
	{
		win->winSetEnabledImage(0, m_expBarForeground);
	}
	win= TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "ControlBar.wnd:ButtonOptions" ) );
	if(win)	
	{
		GadgetButtonSetEnabledImage(win, m_optionsButtonEnable);
		GadgetButtonSetHiliteImage(win, m_optionsButtonHightlited);
		GadgetButtonSetHiliteSelectedImage(win, m_optionsButtonPushed);
		GadgetButtonSetDisabledImage(win, m_optionsButtonDisabled);
		placeSchemeWindow( win, m_optionsUL, m_optionsLR, placement );
	}
	win= TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "ControlBar.wnd:ButtonPlaceBeacon" ) );
	if(win)	
	{
		GadgetButtonSetEnabledImage(win, m_beaconButtonEnable);
		GadgetButtonSetHiliteImage(win, m_beaconButtonHightlited);
		GadgetButtonSetHiliteSelectedImage(win, m_beaconButtonPushed);
		GadgetButtonSetDisabledImage(win, m_beaconButtonDisabled);
		placeSchemeWindow( win, beaconUL, beaconLR, placement );
	}

	win= TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "ControlBar.wnd:MoneyDisplay" ) );
	if(win)
	{
		placeSchemeWindow( win, m_moneyUL, m_moneyLR, placement );
		// set every time, so a scheme without the keys (the observer's, when a player is out) gets
		// ControlBar.wnd's Arial 8 and centring back
		enum { WND_MONEY_FONT_SIZE = 8 };
		const Bool own = usesUnifiedHud() || m_moneyFontSize > 0;
		const Int size = usesUnifiedHud() ? 11 : own ? m_moneyFontSize : WND_MONEY_FONT_SIZE;
		Int points = ClassicHudFontSize( size );
		// A 20% stock cash slot can be only 15 by 3 pixels. Centre a
		// single readable line over the bezel, clear of the power meter.
		const Bool small = !usesUnifiedHud() && !Mods::active() && placement.hud.relativeScale < 1.0f && points < 7;
		if( small )
		{
			ICoord2D pos, slot;
			win->winGetPosition( &pos.x, &pos.y );
			win->winGetSize( &slot.x, &slot.y );
			const Int width = MAX( slot.x, 54 ), height = MAX( slot.y, 10 );
			win->winSetPosition( pos.x - (width - slot.x) / 2, pos.y - (height - slot.y + 1) / 2 );
			win->winSetSize( width, height );
			points = 6;
		}
		win->winSetFont( TheFontLibrary->getFont( win->winGetFont()->nameString,
			points, own ) );
		win->winSetEnabledTextColors( usesUnifiedHud() ? GameMakeColor( 255, 238, 190, 255 ) :
			GameMakeColor( 255, 255, 255, 255 ), GameMakeColor( 0, 0, 0, small ? 255 : 0 ) );
		TextData *text = (TextData *)win->winGetUserData();
		text->centered = usesUnifiedHud() || !m_moneySignPainted;
		if( m_moneySignPainted )
			text->leftMargin = 0;
	}

	// a scheme whose painting has its own radar box stands the radar in it; Radar::findDrawPositions
	// letterboxes the map inside
	win = TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "ControlBar.wnd:LeftHUD" ) );
	if( win && m_radarLR.x > m_radarUL.x )
		placeSchemeWindow( win, m_radarUL, m_radarLR, placement );

	win= TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "ControlBar.wnd:PowerWindow" ) );
	if(win)
		placeSchemeWindow( win, m_powerBarUL, m_powerBarLR, placement );

	win= TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "ControlBar.wnd:ButtonGeneral" ) );
	if(win)	
	{

		GadgetButtonSetEnabledImage(win, m_generalButtonEnable);
		GadgetButtonSetHiliteImage(win, m_generalButtonHightlited);
		GadgetButtonSetHiliteSelectedImage(win, m_generalButtonPushed);
		GadgetButtonSetDisabledImage(win, m_generalButtonDisabled);
		placeSchemeWindow( win, m_generalUL, m_generalLR, placement );
	}
	
	win= TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "ControlBar.wnd:ButtonLarge" ) );
	if(win)	
	{
		// The images are set above
//		GadgetButtonSetEnabledImage(win, m_minMaxButtonEnable);
//		GadgetButtonSetHiliteImage(win, m_minMaxButtonHightlited);
//		GadgetButtonSetHiliteSelectedImage(win, m_minMaxButtonPushed);
		placeSchemeWindow( win, m_minMaxUL, m_minMaxLR, placement );
	}
	
	win= TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "ControlBar.wnd:WinUAttack" ) );
	if(win)	
	{
		win->winSetEnabledImage(0,m_uAttackButtonEnable);
		win->winSetDisabledImage(0,m_uAttackButtonHightlited);
		placeSchemeWindow( win, m_uAttackUL, m_uAttackLR, placement, TRUE );
	}

	GameWindow *promotions = TheWindowManager->winGetWindowFromId( NULL, NAMEKEY( "GeneralsExpPoints.wnd:GenExpParent" ) );
	if( promotions )
	{
		UnifiedPromotions::restore( promotions );
		promotions->winSetEnabledImage( 0, m_powerPurchaseImage );
		// Widescreen bars can keep the promotion buttons in 800x600 coordinates.
		// As in Zero Hour, the frame itself is sized in the scheme's image pixels.
		if( TheGlobalData->m_hudLayout == HUD_LAYOUT_RETAIL && placement.hud.isWide() && m_powerPurchaseImage )
			promotions->winSetSize( m_powerPurchaseImage->getImageWidth() * placement.scale.x,
				m_powerPurchaseImage->getImageHeight() * placement.scale.y );
	}
	// its close button stands in the window's close boss, the same rect for every side
	win = TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( "GeneralsExpPoints.wnd:ButtonExit" ) );
	if( win && m_powerPurchaseCloseButtonEnable )
	{
		GadgetButtonSetEnabledImage( win, m_powerPurchaseCloseButtonEnable );
		GadgetButtonSetHiliteImage( win, m_powerPurchaseCloseButtonHightlited );
		GadgetButtonSetHiliteSelectedImage( win, m_powerPurchaseCloseButtonPushed );
		GadgetButtonSetDisabledImage( win, m_powerPurchaseCloseButtonDisabled );
	}

	//
	// A painting whose plates outgrow ControlBar.wnd's input blockers names its own, so a click on
	// the new steel does not fall through to the world.
	//
	static const char *const blockNames[ BLOCK_COUNT ] =
	{
		"ControlBar.wnd:ControlBarProBlockInputRadar",
		"ControlBar.wnd:ControlBarProBlockInputProduction",
		"ControlBar.wnd:ControlBarProBlockInputMoney",
		"ControlBar.wnd:ControlBarProBlockInputUpgrades",
		"ControlBar.wnd:ControlBarProBlockInputGenPowerButton",
		"ControlBar.wnd:ControlBarProBlockInputObserverPlayerInfoH",
	};
	// the Classic layout draws the NoTabs painting, whose centre box stops at the grid (no idle column)
	const Bool narrowProduction = !hudLayoutHasCommandTabs( TheGlobalData->m_hudLayout )
		&& m_blockProductionNoTabsLR.x > m_blockProductionNoTabsUL.x;
	for( Int i = 0; i < BLOCK_COUNT; i++ )
	{
		const Bool narrow = narrowProduction && i == BLOCK_PRODUCTION;
		const ICoord2D &ul = narrow ? m_blockProductionNoTabsUL : m_blockUL[ i ];
		const ICoord2D &lr = narrow ? m_blockProductionNoTabsLR : m_blockLR[ i ];
		if( lr.x <= ul.x )
			continue;
		win = TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( blockNames[ i ] ) );
		if( win == NULL )
			continue;
		placeSchemeWindow( win, ul, lr, placement );
	}

	if( TheControlBar && usesUnifiedHud() )
	{
		UnifiedHudWindows{ panels }.apply( m_unifiedGrid18 != NULL, placement.hud.isWide() );
		if( UnifiedPromotions::apply( promotions, panels, unifiedHudAccent( m_commandBarBorderColor ) ) &&
				TheControlBar->isPurchaseScienceVisible() )
			UnifiedPromotions::refresh( promotions, TheControlBar->getWatchedPlayer() );
	}

	//
	// The fork's layouts re-anchor the windows from the scheme's viewport. The retail bar
	// already has its final coordinates; layoutPanels records its rest position for slides.
	//
	if( TheControlBar )
		TheControlBar->layoutPanels();
}

//
// Add an animation to the animation list
//-----------------------------------------------------------------------------
void ControlBarScheme::addAnimation( ControlBarSchemeAnimation *schemeAnim )
{
	if( !schemeAnim )
	{
		DEBUG_ASSERTCRASH(FALSE,("Trying to add a null animation to the controlbarscheme\n"));
		return;
	}
	m_animations.push_back( schemeAnim );
}// addAnimation

//
// Add an image to the proper layer list
//-----------------------------------------------------------------------------
void ControlBarScheme::addImage( ControlBarSchemeImage *schemeImage )
{
	if( !schemeImage )
	{
		DEBUG_ASSERTCRASH(FALSE,("Trying to add a null image to the controlbarscheme\n"));
		return;
	}

	if(schemeImage->m_layer < 0 || schemeImage->m_layer >= MAX_CONTROL_BAR_SCHEME_IMAGE_LAYERS)
	{
		DEBUG_ASSERTCRASH(FALSE,("SchemeImage %s attempted to be added to layer %d which is not Between to %d, %d\n",
								 schemeImage->m_name.str(), schemeImage->m_layer, 0, MAX_CONTROL_BAR_SCHEME_IMAGE_LAYERS));
		// bring the foobar to the front so we make it obvious that something's wrong
		schemeImage->m_layer = 0;
	}

	m_layer[schemeImage->m_layer].push_back(schemeImage);
}// addImage

//
// Update the position of the image that's animating
//-----------------------------------------------------------------------------
void ControlBarScheme::updateAnim (ControlBarSchemeAnimation * anim)
{
	switch(anim->m_animType)
	{
		case ControlBarSchemeAnimation::CB_ANIM_SLIDE_RIGHT:
		{
			animSlideRight( anim );
			break;
		}
		default:
		{
			DEBUG_ASSERTCRASH(FALSE,("We tried to animate but not animate function was found %d", anim->m_animType));
		}
	}
}

//
// Add an image to the proper layer list
//-----------------------------------------------------------------------------
void ControlBarScheme::update( void )
{
	ControlBarSchemeAnimationList::iterator it = m_animations.begin();
	
	while (it != m_animations.end())
	{
		ControlBarSchemeAnimation *anim = *it;
		if( !anim )
		{
			DEBUG_ASSERTCRASH(FALSE,("THere's no Animation in the ControlBarSchemeAnimationList:m_animations"));
			return;
		}
		updateAnim( anim );
		it ++;	
	}
	
}

struct ClassicHudJoin
{
	const char *image;
	const char *leftEdge, *rightEdge;
	Int radarOuterTop, radarInnerTop, commandRailTop, portraitRailTop, portraitOuterTop;
	Color shadow, highlight;
};

static const ClassicHudJoin *classicHudJoin( const Image *image )
{
	// The generals inherit these base images. The two outer sides need a narrower rim
	// to follow the stock faceplate. The four inner sides conceal the split seams.
	static const ClassicHudJoin joins[] = {
		{ "InGameUIAmericaBase", "ClassicSplitAmericaLeft", "ClassicSplitAmericaRight", 418, 444, 464, 449, 436,
		  GameMakeColor( 15, 27, 42, 255 ), GameMakeColor( 144, 176, 200, 220 ) },
		{ "InGameUIChinaBase", "ClassicSplitChinaLeft", "ClassicSplitChinaRight", 417, 425, 463, 427, 423,
		  GameMakeColor( 45, 29, 24, 255 ), GameMakeColor( 193, 169, 132, 228 ) },
		{ "InGameUIGLABase", "ClassicSplitGLALeft", "ClassicSplitGLARight", 417, 425, 457, 429, 423,
		  GameMakeColor( 42, 32, 21, 255 ), GameMakeColor( 180, 150, 96, 224 ) },
		{ "InGameUIRussiaBase", "", "", 436, 456, 457, 449, 451,
		  GameMakeColor( 23, 21, 22, 255 ), GameMakeColor( 161, 48, 51, 255 ) },
		{ "InGameUIEuropeBase", "", "", 435, 460, 460, 434, 434,
		  GameMakeColor( 29, 38, 43, 255 ), GameMakeColor( 175, 191, 195, 255 ) }
	};
	const AsciiString name = image->getName();
	for( const ClassicHudJoin &join : joins )
	{
		// Operation Firestorm extends the stock rail and keeps the same end pieces.
		if( !name.startsWithNoCase( join.image ) )
			continue;
		const char *suffix = name.str() + strlen( join.image );
		if( !*suffix || strcasecmp( suffix, "_wide" ) == 0 )
			return &join;
	}
	return NULL;
}

static void drawClassicHudSlice( const Image *image, const IRegion2D &rect, Int left, Int right, Int top, Int bottom = INT_MAX )
{
	IRegion2D clip = { { MAX( rect.lo.x, left ), MAX( rect.lo.y, top ) }, { MIN( rect.hi.x, right ), MIN( rect.hi.y, bottom ) } };
	if( clip.width() > 0 && clip.height() > 0 )
	{
		TheDisplay->setClipRegion( &clip );
		TheDisplay->drawImage( image, rect.lo.x, rect.lo.y, rect.hi.x, rect.hi.y );
	}
}

static void drawClassicHudCorner( const Image *image, const IRegion2D &rect, Int x, Int direction,
	Int width, Int top, Int railTop, Real scale, const ClassicHudJoin &join )
{
	// Follow the slope of the old rail into the new seam. Narrow bands keep the
	// underlying step small enough for the bevel to cover at high resolutions.
	const Int rise = top - railTop;
	const Int bands = MIN( width, 32 );
	for( Int band = 0; band < bands; ++band )
	{
		const Int start = x + direction * band * width / bands;
		const Int end = x + direction * ( band + 1 ) * width / bands;
		drawClassicHudSlice( image, rect, MIN( start, end ), MAX( start, end ), top - rise * band / bands );
	}
	TheDisplay->enableClipping( FALSE );
	const Int inset = MAX( 1, (Int)scale );
	const Int lo = x + direction * inset, hi = x + direction * width;
	TheDisplay->drawLine( lo, top, hi, railTop, 2.4f * scale, join.shadow );
	TheDisplay->drawLine( lo, top + inset, hi, railTop + inset, scale, join.shadow, join.highlight );
}

static void drawRotrSplitRails( const ClassicHudLayout &, ICoord2D, Int, const ClassicHudJoin & );

static void drawSplitClassicHudPanel( const Image *image, const IRegion2D &source, const ClassicHudLayout &hud,
	ICoord2D offset, Int panel, const ClassicHudJoin *join, const IRegion2D &clock )
{
	const Int shift = hud.shift( panel );
	const IRegion2D bounds = hud.panelAtRest( panel );
	// The stock faceplates end a design pixel or two shy of the viewport.
	const Int bottom = join ? bounds.hi.y + offset.y : source.hi.y;
	const IRegion2D rect = { { source.lo.x + shift, source.lo.y }, { source.hi.x + shift, bottom } };
	const Int left = bounds.lo.x + offset.x, right = bounds.hi.x + offset.x;
	if( !join )
	{
		drawClassicHudSlice( image, rect, left, right, rect.lo.y );
		return;
	}
	const Int y = bounds.lo.y + offset.y;
	const Real scale = (Real)hud.viewport.h / ClassicHudLayout::DESIGN_HEIGHT;
	Int leftTop = y + hud.scaleY( join->radarOuterTop );
	Int rightTop = y + hud.scaleY( join->radarInnerTop );
	if( panel == ClassicHudLayout::COMMANDS )
	{
		const Int width = hud.scaleX( 66 );
		const Int rail = y + hud.scaleY( join->commandRailTop );
		leftTop = rightTop = y + hud.scaleY( 482 );
		drawClassicHudSlice( image, rect, left + width, right - width, rect.lo.y );
		drawClassicHudCorner( image, rect, left, 1, width, leftTop, rail, scale, *join );
		drawClassicHudCorner( image, rect, right, -1, width, rightTop, rail, scale, *join );

		// Contra X paints the clock surround into the base above the left
		// bevel. Restore only the piece that the stock bevel clipped off.
		if( clock.width() > 0 )
			drawClassicHudSlice( image, rect, MAX( left, clock.lo.x + offset.x ),
				MIN( left + width, clock.hi.x + offset.x ), clock.lo.y + offset.y, MIN( rail, clock.hi.y + offset.y ) );
	}
	else if( panel == ClassicHudLayout::SELECTION )
	{
		const Int width = hud.scaleX( 24 );
		leftTop = y + hud.scaleY( 475 );
		rightTop = y + hud.scaleY( join->portraitOuterTop );
		drawClassicHudSlice( image, rect, left + width, right, rect.lo.y );
		drawClassicHudCorner( image, rect, left, 1, width, leftTop,
			y + hud.scaleY( join->portraitRailTop ), scale, *join );
	}
	else
		drawClassicHudSlice( image, rect, left, right, rect.lo.y );

	TheDisplay->enableClipping( FALSE );
	const IRegion2D frame = hud.frameAtRest( panel );
	const Int leftOverlap = bounds.lo.x - frame.lo.x;
	const Int rightOverlap = frame.hi.x - bounds.hi.x;
	if( !*join->leftEdge )
	{
		drawRotrSplitRails( hud, offset, panel, *join );
		return;
	}
	if( const Image *edge = TheMappedImageCollection->findImageByName( join->leftEdge ) )
		TheDisplay->drawImage( edge, left - leftOverlap, leftTop, left + leftOverlap, rect.hi.y );
	if( const Image *edge = TheMappedImageCollection->findImageByName( join->rightEdge ) )
		TheDisplay->drawImage( edge, right - rightOverlap, rightTop, right + rightOverlap, rect.hi.y );
}

// Close the native RotR cuts with metal end rails. Paint beneath the command
// windows, leaving the complete command grid available even at minimum scale.
static void drawRotrSplitRails( const ClassicHudLayout &hud, ICoord2D offset, Int panel,
	const ClassicHudJoin &join )
{
	const Bool europe = strcasecmp( join.image, "InGameUIEuropeBase" ) == 0;
	const IRegion2D bounds = hud.panelAtRest( panel );
	const Int y = hud.viewport.y + offset.y;
	const Int topLeft = y + hud.scaleY( panel == ClassicHudLayout::RADAR ? join.radarOuterTop :
		panel == ClassicHudLayout::COMMANDS ? 482 : 475 );
	const Int topRight = y + hud.scaleY( panel == ClassicHudLayout::RADAR ? join.radarInnerTop :
		panel == ClassicHudLayout::COMMANDS ? 482 : join.portraitOuterTop );
	const Int bottom = bounds.hi.y + offset.y;
	for( Int side = 0; side < 2; ++side )
	{
		const Int edge = ( side ? bounds.hi.x : bounds.lo.x ) + offset.x;
		const Int top = side ? topRight : topLeft;
		const Bool inner = side ? panel != ClassicHudLayout::SELECTION : panel != ClassicHudLayout::RADAR;
		const Int inside = hud.scaleX( europe && inner ? 14 : 5 );
		const Int outside = hud.scaleX( inner ? ClassicHudLayout::JOIN_OUTSET : ClassicHudLayout::RIM_OUTSET );
		const Int left = side ? edge - inside : edge - outside;
		const Int right = side ? edge + outside : edge + inside;
		TheDisplay->drawFillRect( left, top, right - left, bottom - top, join.shadow );
		const Int rail = MAX( 1, hud.scaleX( 2 ) );
		TheDisplay->drawLine( side ? right - rail : left + rail, top,
			side ? right - rail : left + rail, bottom, rail, join.highlight );
		if( !europe && inner )
		{
			// The cable is terminated against the rail rather than left severed
			// in the gap. Its paired ridges follow the Russian bar's red casing.
			for( Int k = 0; k < 2; ++k )
				TheDisplay->drawLine( edge + hud.scaleX( k * 2 - 1 ), top + hud.scaleY( 5 ),
					edge + hud.scaleX( k * 2 - 1 ), bottom - hud.scaleY( 4 ), rail,
					k ? GameMakeColor( 105, 112, 113, 255 ) : GameMakeColor( 14, 17, 18, 255 ) );
		}
		if( europe && inner )
		{
			// Seat a complete ECA insignia on each new join, clear of icons.
			const Int cx = ( left + right ) / 2, cy = top + hud.scaleY( 11 );
			const Int r = MAX( 2, hud.scaleX( 4 ) );
			const Color gold = GameMakeColor( 218, 204, 66, 255 );
			const Int star[][2] = { {0,-100}, {59,81}, {-95,-31}, {95,-31}, {-59,81}, {0,-100} };
			for( Int vertex = 0; vertex < 5; ++vertex )
				TheDisplay->drawLine( cx + star[vertex][0] * r / 100, cy + star[vertex][1] * r / 100,
					cx + star[vertex + 1][0] * r / 100, cy + star[vertex + 1][1] * r / 100, rail, gold );
		}
	}
}

// Original steel plates use the same panel bounds as the native artwork and
// controls. Draw the material at the final pixel size, retaining faction icons,
// portraits, power indicators and every command window above it.
static Color unifiedHudAccent( Color factionColor )
{
	const Color neutral = GameMakeColor( 145, 160, 170, 255 );
	if( TheGlobalData->m_hudAccent == HUD_ACCENT_NEUTRAL )
		return neutral;
	Player *player = TheControlBar && ThePlayerList && ThePlayerList->getLocalPlayer()
		? TheControlBar->getWatchedPlayer() : NULL;
	if( !player )
		return neutral;
	// The native scheme declares the faction's trim; its preferred lobby
	// colour can be a different shade. A scheme without trim falls back to Player.
	const Color color = TheGlobalData->m_hudAccent == HUD_ACCENT_FACTION && (factionColor & 0x00ffffff) != 0
		? factionColor : clientPlayerColor( player );
	// The trim is a narrow light on dark metal. Mix in a little white so
	// dark player colours still have a visible edge against the plate.
	UnsignedByte r, g, b, a;
	GameGetColorComponents( color, &r, &g, &b, &a );
	return GameMakeColor( (4 * r + 255) / 5, (4 * g + 255) / 5, (4 * b + 255) / 5, 255 );
}

void ControlBarSchemeManager::setUnifiedRadarOffset( Int offset )
{
	if( !usesUnifiedHud() || offset == m_currentScheme->m_unifiedRadarOffset )
		return;
	// The radar and lamp are children of the moving bar. Apply only the
	// difference so restoring a stage twice never walks either window.
	for( const char *name : { "ControlBar.wnd:LeftHUD", "ControlBar.wnd:WinUAttack" } )
	{
		GameWindow *win = TheWindowManager->winGetWindowFromId( NULL, TheNameKeyGenerator->nameToKey( name ) );
		if( win )
		{
			ICoord2D pos;
			win->winGetPosition( &pos.x, &pos.y );
			win->winSetPosition( pos.x, pos.y + offset - m_currentScheme->m_unifiedRadarOffset );
		}
	}
	m_currentScheme->m_unifiedRadarOffset = offset;
}

static void drawUnifiedHud( const ControlBarScheme &scheme, const ClassicHudLayout &hud, ICoord2D offset )
{
	static const Int top[] = { 410, ClassicHudLayout::UNIFIED_COMMANDS_TOP, ClassicHudLayout::UNIFIED_SELECTION_TOP };
	const Color accent = unifiedHudAccent( scheme.m_commandBarBorderColor );
	TheDisplay->enableClipping( FALSE );
	for( Int panel = 0; panel < ClassicHudLayout::PANEL_COUNT; ++panel )
	{
		const IRegion2D frame = hud.frameAtRest( panel );
		const Int left = frame.lo.x + offset.x, right = frame.hi.x + offset.x;
		const Int shift = offset.y + (panel == ClassicHudLayout::RADAR ? scheme.m_unifiedRadarOffset : 0);
		const Int y = frame.lo.y + hud.scaleY( top[panel] ) + shift;
		const Int bottom = frame.hi.y + shift;
		const auto &art = scheme.m_unifiedPanels[panel];
		TheDisplay->drawImage( art.frame, left, y, right, bottom );
		if( panel == ClassicHudLayout::COMMANDS && scheme.m_unifiedGrid18 )
		{
			const IRegion2D grid = UnifiedCommandLayout( hud ).bounds;
			TheDisplay->drawImage( scheme.m_unifiedGrid18, grid.lo.x + offset.x, grid.lo.y + shift,
				grid.hi.x + offset.x, grid.hi.y + shift );
		}
		TheDisplay->drawImage( art.accent, left, y, right, bottom, accent );
	}
}

void ControlBarScheme::drawRetail( ICoord2D offset, Bool foreground )
{
	// A wide mod can paint separate glow, map and signal layers over its
	// plate. Replace the complete plate exactly once, behind the controls.
	if( usesUnifiedHud() )
	{
		if( !foreground )
		{
			TheDisplay->beginBatch2D();
			drawUnifiedHud( *this, ClassicHudLayoutForDisplay( TRUE ), offset );
			TheDisplay->endBatch2D();
		}
		return;
	}
	const ControlBarSchemePlacement placement = schemePlacement( m_ScreenCreationRes );
	const Coord2D scale = placement.scale;
	const ICoord2D origin = { offset.x + placement.origin.x, offset.y + placement.origin.y };
	const Int first = foreground ? 0 : CONTROL_BAR_SCHEME_FOREGROUND_IMAGE_LAYERS;
	const Int last = foreground ? CONTROL_BAR_SCHEME_FOREGROUND_IMAGE_LAYERS : MAX_CONTROL_BAR_SCHEME_IMAGE_LAYERS;
	const Bool split = placement.hud.isSplit();
	if( split )
		TheDisplay->beginBatch2D();

	for( Int layer = last - 1; layer >= first; --layer )
	{
		for( const ControlBarSchemeImage *part : m_layer[layer] )
		{
			if( !part || !part->m_image )
				continue;
			const IRegion2D rect = {
				{ origin.x + REAL_TO_INT_FLOOR( part->m_position.x * scale.x ),
				  origin.y + REAL_TO_INT_FLOOR( part->m_position.y * scale.y ) },
				{ origin.x + REAL_TO_INT_CEIL( ( part->m_position.x + part->m_size.x ) * scale.x - 0.01f ),
				  origin.y + REAL_TO_INT_CEIL( ( part->m_position.y + part->m_size.y ) * scale.y - 0.01f ) }
			};
			if( !split )
			{
				TheDisplay->drawImage( part->m_image, rect.lo.x, rect.lo.y, rect.hi.x, rect.hi.y );
				continue;
			}

			const ClassicHudJoin *join = classicHudJoin( part->m_image );
			for( Int panel = 0; panel < ClassicHudLayout::PANEL_COUNT; ++panel )
				drawSplitClassicHudPanel( part->m_image, rect, placement.hud, offset, panel, join, m_clockBounds );
		}
	}
	if( split )
	{
		TheDisplay->enableClipping( FALSE );
		TheDisplay->endBatch2D();
	}
}


//
// Constructor for the manager
//-----------------------------------------------------------------------------
ControlBarSchemeManager::ControlBarSchemeManager( void )
{
	m_currentScheme = NULL;
	m_loadingControlBarPro = FALSE;
	m_consoleTooltip = ControlBarTooltipImages();
	m_schemeList.clear();
}

//
// Destructor for the Manager
//-----------------------------------------------------------------------------
ControlBarSchemeManager::~ControlBarSchemeManager( void )
{
	ControlBarSchemeList::iterator it = m_schemeList.begin();

	// iterate through the list and return the scheme that we're looking for
	while (it != m_schemeList.end())
	{
		ControlBarScheme *CBScheme = *it;
		if( CBScheme )
			delete CBScheme;
		CBScheme = NULL;
		it ++;	
	}
	m_schemeList.clear();
	m_currentScheme = NULL;

}

//
// Parse the Image Part of the command bar
//-----------------------------------------------------------------------------
void ControlBarSchemeManager::parseImagePart(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
{
	static const FieldParse myFieldParse[] = 
		{
			{ "Position",				INI::parseICoord2D,				NULL, offsetof( ControlBarSchemeImage, m_position ) },
			{ "Size",						INI::parseICoord2D,				NULL, offsetof( ControlBarSchemeImage, m_size ) },
      { "ImageName",			INI::parseMappedImage,		NULL, offsetof( ControlBarSchemeImage, m_image ) },
			{ "Layer",					INI::parseInt,						NULL, offsetof( ControlBarSchemeImage, m_layer ) },
			{ NULL,							NULL,											NULL, 0 }  // keep this last
		};

	ControlBarSchemeImage *schemeImage = NEW ControlBarSchemeImage;
	ini->initFromINI(schemeImage, myFieldParse);
	// the same painting without the command tabs' socket, for the layouts that have no tabs
	if( schemeImage->m_image != NULL && TheMappedImageCollection != NULL )
	{
		AsciiString noTabs = schemeImage->m_image->getName();
		noTabs.concat( "NoTabs" );
		schemeImage->m_imageNoTabs = (Image *)TheMappedImageCollection->findImageByName( noTabs );
	}
	((ControlBarScheme*)instance)->addImage(schemeImage);

}

//
// each animation part contains and image, parse it
//-----------------------------------------------------------------------------
void ControlBarSchemeManager::parseAnimatingPartImage(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
{
	static const FieldParse myFieldParse[] = 
		{
			{ "Position",				INI::parseICoord2D,				NULL, offsetof( ControlBarSchemeImage, m_position ) },
			{ "Size",						INI::parseICoord2D,				NULL, offsetof( ControlBarSchemeImage, m_size ) },
      { "ImageName",			INI::parseMappedImage,		NULL, offsetof( ControlBarSchemeImage, m_image ) },
			{ "Layer",					INI::parseInt,						NULL, offsetof( ControlBarSchemeImage, m_layer ) },
			{ NULL,							NULL,											NULL, 0 }  // keep this last
		};

	ControlBarSchemeImage *schemeImage = NEW ControlBarSchemeImage;
	ini->initFromINI(schemeImage, myFieldParse);
	((ControlBarSchemeAnimation*)instance)->m_animImage = schemeImage;

}

//
// parse the animating part of the control bar scheme
//-----------------------------------------------------------------------------
void ControlBarSchemeManager::parseAnimatingPart(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
{
	static const FieldParse myFieldParse[] = 
		{
			{ "Name",						INI::parseAsciiString,		NULL, offsetof( ControlBarSchemeAnimation, m_name ) },
      { "Animation",			INI::parseLookupList,			AnimTypeNames, offsetof( ControlBarSchemeAnimation, m_animType ) },
			{ "Duration",				SPEED_FIELD( ControlBarSchemeAnimation, m_animDuration ) },
			{ "FinalPos",				INI::parseICoord2D,			NULL, offsetof( ControlBarSchemeAnimation, m_finalPos ) },
			{ "ImagePart",			ControlBarSchemeManager::parseAnimatingPartImage,	NULL, NULL },
			{ NULL,							NULL,											NULL, 0 }  // keep this last
		};
	
	ControlBarSchemeAnimation *schemeAnim = NEW ControlBarSchemeAnimation;
	ini->initFromINI(schemeAnim, myFieldParse);
	((ControlBarScheme*)instance)->addAnimation(schemeAnim);
	((ControlBarScheme*)instance)->addImage(schemeAnim->m_animImage);
}


//
// Create a new control bar and return it.  Link it into our control bar list
//-----------------------------------------------------------------------------
ControlBarScheme *ControlBarSchemeManager::newControlBarScheme( AsciiString name )
{
	ControlBarScheme *cbScheme = 	findControlBarScheme(name);
	if(cbScheme)
	{
		DEBUG_ASSERTCRASH(false,("We're overwriting a previous control bar scheme %s",name.str()));
		cbScheme->reset();
		cbScheme->m_name.set( name );
		cbScheme->m_name.toLower();
		cbScheme->m_controlBarPro = m_loadingControlBarPro;
		return cbScheme;
	}

	cbScheme = NEW ControlBarScheme;

	if( !cbScheme  || name.isEmpty() )
	{
		DEBUG_ASSERTCRASH(FALSE,("Could not create controlbar %s", name.str()));
		return NULL;
	}

	cbScheme->m_name.set( name );
	cbScheme->m_name.toLower();
	cbScheme->m_controlBarPro = m_loadingControlBarPro;

	m_schemeList.push_back(cbScheme);
		
	return cbScheme;
}

//
// Find a scheme based on name
//-----------------------------------------------------------------------------
ControlBarScheme *ControlBarSchemeManager::findControlBarScheme( AsciiString name )
{
	name.toLower();
	
	ControlBarSchemeList::iterator it = m_schemeList.begin();

	// iterate through the list and return the scheme that we're looking for
	while (it != m_schemeList.end())
	{
		ControlBarScheme *CBScheme = *it;
		if( !CBScheme )
		{
			DEBUG_ASSERTCRASH(FALSE,("There's no ControlBarScheme in the ControlBarSchemeList:m_schemeList"));
			return NULL;
		}
		if(CBScheme->m_name.compareNoCase( name ) == 0)
			return CBScheme;
		it ++;	
	}
	return NULL;
}

//
// Preload assets
//-----------------------------------------------------------------------------
void ControlBarSchemeManager::preloadAssets( TimeOfDay timeOfDay )
{
	for (ControlBarSchemeList::iterator it = m_schemeList.begin(); it != m_schemeList.end(); ++it)
	{
		ControlBarScheme *CBScheme = *it;
		if( !CBScheme )
		{
			DEBUG_ASSERTCRASH(FALSE,("There's no ControlBarScheme in the ControlBarSchemeList:m_schemeList"));
			continue;
		}
		if (CBScheme->m_buttonQueueImage)
		{
			TheDisplay->preloadTextureAssets(CBScheme->m_buttonQueueImage->getFilename());
		}

		if (CBScheme->m_rightHUDImage)
		{
			// was preloading m_buttonQueueImage here (copy-paste), which also meant a NULL deref
			// for a scheme that sets RightHUD but no button queue image.
			TheDisplay->preloadTextureAssets(CBScheme->m_rightHUDImage->getFilename());
		}

		for (Int layer = 0; layer < MAX_CONTROL_BAR_SCHEME_IMAGE_LAYERS; ++layer)
		{
			for (ControlBarScheme::ControlBarSchemeImageList::iterator listIt = CBScheme->m_layer[layer].begin(); listIt != CBScheme->m_layer[layer].end(); ++listIt)
			{
				ControlBarSchemeImage *cbImage = *listIt;
				if (cbImage)
				{
					const Image *image = TheMappedImageCollection->findImageByName( cbImage->m_name );
					if (image)
					{
						TheDisplay->preloadImageTexture(image->withClassicHudArtwork()->getFilename());
					}
				}
			}
		}
	}
}

//
// Find a scheme based on name
//-----------------------------------------------------------------------------
void ControlBarSchemeManager::init( void )
{

	INI ini;
	// Read from INI all the ControlBarSchemes
	ini.load( AsciiString( "Data\\INI\\Default\\ControlBarScheme.ini" ), INI_LOAD_OVERWRITE, NULL );
	ini.load( AsciiString( "Data\\INI\\ControlBarScheme.ini" ), INI_LOAD_OVERWRITE, NULL );
	// Stock schemes are presentation data under both graphics presets. Do not replace their
	// original layouts or artwork with ControlBar Pro.

	m_consoleTooltip.find( AsciiString( "Helpbox" ) );

//	//Load the user modified control bar schemes
//	WIN32_FIND_DATA findData;
//	AsciiString userDataPath;
//	if(TheGlobalData)
//	{
//		userDataPath.format("%sINI\\ControlBarScheme.ini",TheGlobalData->getPath_UserData().str());
//		if	(FindFirstFile(userDataPath.str(), &findData) !=INVALID_HANDLE_VALUE)
//			ini.load(userDataPath,  INI_LOAD_OVERWRITE, NULL );
//	}
	if( m_schemeList.size() <= 0 )
	{
		DEBUG_ASSERTCRASH(FALSE,("There's no ControlBarScheme in the ControlBarSchemeList:m_schemeList that was just read from the INI file"));
		return;
	}

}

//
// only recommended to use if you know what you're doing, cause you could actually load in
// a control bar built for 16x12 into an 8x6 screen which would use a lot more memory then it should
//-----------------------------------------------------------------------------
void ControlBarSchemeManager::setControlBarScheme(AsciiString schemeName)
{
	m_currentScheme = findControlBarScheme( schemeName );
	if( m_currentScheme )
		m_currentScheme->init();
	else
		DEBUG_ASSERTCRASH(FALSE,("There's no ControlBarScheme in the ControlBarSchemeList:m_schemeList"));
}

//
// Update calls all the animation update calls for the
//-----------------------------------------------------------------------------
void ControlBarSchemeManager::update( void )
{
	//
	// The scheme animations count .ini-authored frames, one per call, and this is called once per
	// rendered frame. With the frame rate uncapped that runs them several times too fast, so pace
	// them off the wall clock at the rate they were authored against. State is a static rather than
	// a member because there is exactly one scheme manager and nothing restarts this animation.
	//
	static UnsignedInt lastStepMs = 0;
	static Real stepAccumMs = 0.0f;

	// Duration is parsed from ms into logic frames, so the steps are logic frames too
	if (!GameClient_isUiAnimStepDue(lastStepMs, stepAccumMs, Clock_Milliseconds(), LOGICFRAMES_PER_SECONDS_REAL))
		return;

	if(m_currentScheme)
		m_currentScheme->update();
}

//-----------------------------------------------------------------------------
/** Which side's artwork the bar on screen is wearing, when the scheme's own name is not a side
	* anything else knows - "Observer".  ControlBar.ini builds that bar entirely out of one faction's
	* plates (the American ones, down to the logo in the right hand corner), so the scheme that shares
	* its right hand plate is the side a watcher is really looking at, and anything dressing itself to
	* match the bar - the HUD strips do - has a side to ask for. */
//-----------------------------------------------------------------------------
AsciiString ControlBarSchemeManager::getCurrentArtTwinSide( void ) const
{
	if( m_currentScheme == NULL || m_currentScheme->m_rightHUDImage == NULL )
		return AsciiString::TheEmptyString;

	for( ControlBarSchemeList::const_iterator it = m_schemeList.begin(); it != m_schemeList.end(); ++it )
	{
		const ControlBarScheme *scheme = *it;
		if( scheme == NULL || scheme->m_rightHUDImage != m_currentScheme->m_rightHUDImage )
			continue;
		if( scheme->m_side.isEmpty() || scheme->m_side.compareNoCase( m_currentScheme->m_side ) == 0 )
			continue;

		return scheme->m_side;
	}

	return AsciiString::TheEmptyString;

}

//-----------------------------------------------------------------------------
/** The side's widest scheme, as EA picked.  Neither interface draws a scheme's painting; the plates
	* stand in for it (ControlBarPlateForSide), and the scheme only places the bar's own windows. */
//-----------------------------------------------------------------------------
ControlBarScheme *ControlBarSchemeManager::findSchemeForSide( const AsciiString& side, Bool controlBarProOnly ) const
{
	ControlBarScheme *best = NULL;
	for( ControlBarSchemeList::const_iterator it = m_schemeList.begin(); it != m_schemeList.end(); ++it )
	{
		ControlBarScheme *scheme = *it;
		if( scheme->m_side.compareNoCase( side ) != 0 || ( controlBarProOnly && !scheme->m_controlBarPro ) )
			continue;
		if( best == NULL || scheme->m_ScreenCreationRes.x > best->m_ScreenCreationRes.x )
			best = scheme;
	}
	return best;
}

//-----------------------------------------------------------------------------
/** Prefer the exact stock side, including the nine generals, Boss and Observer. A custom side
	* without its own artwork inherits its country, then America. The squished bar is separate. */
//-----------------------------------------------------------------------------
ControlBarScheme *ControlBarSchemeManager::findSchemeForFaction( const AsciiString& side ) const
{
	ControlBarScheme *scheme = findSchemeForSide( side );
	if( scheme != NULL )
		return scheme;

	if( side.startsWithNoCase( "China" ) )
		return findSchemeForSide( AsciiString( "China" ) );
	if( side.startsWithNoCase( "GLA" ) )
		return findSchemeForSide( AsciiString( "GLA" ) );
	return findSchemeForSide( AsciiString( "America" ) );
}

Bool ControlBarSchemeManager::isCurrentSchemePainted( void ) const
{
	// Only the fork painting owns the custom observer console. A stock scheme's existence
	// must not let that console hide the original WND's buttons, labels and information pane.
	return m_currentScheme != NULL && m_currentScheme->m_controlBarPro
		&& TheGlobalData->m_hudLayout != HUD_LAYOUT_RETAIL;
}

const Image *const *ControlBarSchemeManager::getRadarFrame( void ) const
{
	if( m_currentScheme == NULL || m_currentScheme->m_radarFrame[ ControlBarScheme::FRAME_TL ] == NULL
			|| m_currentScheme->m_radarFrame[ ControlBarScheme::FRAME_BR ] == NULL )
		return NULL;
	return m_currentScheme->m_radarFrame;
}

void ControlBarSchemeManager::radarFrameRect( const Image *const *frame, const IRegion2D& radar, IRegion2D *outer )
{
	const Real k = TheDisplay->getHeight() / 1080.0f;
	const Image *tl = frame[ ControlBarScheme::FRAME_TL ];
	const Image *br = frame[ ControlBarScheme::FRAME_BR ];
	outer->lo.x = radar.lo.x - REAL_TO_INT_CEIL( tl->getImageWidth() * k );
	outer->lo.y = radar.lo.y - REAL_TO_INT_CEIL( tl->getImageHeight() * k );
	outer->hi.x = radar.hi.x + REAL_TO_INT_CEIL( br->getImageWidth() * k );
	outer->hi.y = radar.hi.y + REAL_TO_INT_CEIL( br->getImageHeight() * k );
}

Bool ControlBarSchemeManager::isMoneyGrouped( void ) const
{
	return m_currentScheme && (m_currentScheme->usesUnifiedHud() || m_currentScheme->m_moneyThousands);
}

Bool ControlBarSchemeManager::isMoneySignPainted( void ) const
{
	return m_currentScheme && !m_currentScheme->usesUnifiedHud() && m_currentScheme->m_moneySignPainted;
}

Int ControlBarSchemeManager::radarArtTop( Int fallback ) const
{
	const Int radar = ControlBarScheme::BLOCK_RADAR;
	if( m_currentScheme == NULL || m_currentScheme->m_blockLR[ radar ].x <= m_currentScheme->m_blockUL[ radar ].x )
		return fallback;
	static NameKeyType blockID = TheNameKeyGenerator->nameToKey( "ControlBar.wnd:ControlBarProBlockInputRadar" );
	GameWindow *block = TheWindowManager->winGetWindowFromId( NULL, blockID );
	if( block == NULL )
		return fallback;
	Int x, y;
	block->winGetScreenPosition( &x, &y );
	// the signal keys' plate stands on the radar's top and rides a grown radar up: what stands on the
	// radar's top stands on the plate's, wherever it is placed now
	IRegion2D plate;
	if( TheControlBar && TheControlBar->getSignalPlateRect( &plate ) )
		y = min( y, plate.lo.y );
	return y;
}

const Image *const *ControlBarSchemeManager::getCommandTabImages( Int tab ) const
{
	if( m_currentScheme == NULL || tab < 0 || tab >= ControlBarScheme::COMMAND_TAB_IMAGE_COUNT
			|| m_currentScheme->m_commandTab[ tab ][ 0 ] == NULL )
		return NULL;
	return m_currentScheme->m_commandTab[ tab ];
}

const Image *const *ControlBarSchemeManager::getCommandTabPageImages( Int arrow ) const
{
	if( m_currentScheme == NULL || arrow < 0 || arrow > 1 || m_currentScheme->m_commandTabPage[ arrow ][ 0 ] == NULL )
		return NULL;
	return m_currentScheme->m_commandTabPage[ arrow ];
}

/** Seats named in a scheme's creation resolution, to 800x600 design units by drawPainting's own
	* conversion; the plate is the seats' extent where the scheme names none.  FALSE when any seat is
	* empty or the scheme has no creation resolution. */
static Bool seatsToDesign( const ControlBarScheme *scheme, const ICoord2D *ul, const ICoord2D *lr, Int count,
													 const ICoord2D &plateUL, const ICoord2D &plateLR, IRegion2D *seats, IRegion2D *plate )
{
	if( scheme == NULL || scheme->m_ScreenCreationRes.x <= 0 || scheme->m_ScreenCreationRes.y <= 0 )
		return FALSE;
	const Real toDesignX = 800.0f / scheme->m_ScreenCreationRes.x;
	const Real toDesignY = 600.0f / scheme->m_ScreenCreationRes.y;
	struct Convert
	{
		static Bool rect( const ICoord2D &ul, const ICoord2D &lr, Real dx, Real dy, IRegion2D *out )
		{
			if( lr.x <= ul.x || lr.y <= ul.y )
				return FALSE;
			out->lo.x = REAL_TO_INT_FLOOR( ul.x * dx );
			out->lo.y = REAL_TO_INT_FLOOR( ul.y * dy );
			out->hi.x = REAL_TO_INT_CEIL( lr.x * dx );
			out->hi.y = REAL_TO_INT_CEIL( lr.y * dy );
			return TRUE;
		}
	};
	for( Int i = 0; i < count; i++ )
		if( !Convert::rect( ul[ i ], lr[ i ], toDesignX, toDesignY, &seats[ i ] ) )
			return FALSE;
	if( !Convert::rect( plateUL, plateLR, toDesignX, toDesignY, plate ) )
	{
		*plate = seats[ 0 ];
		for( Int i = 1; i < count; i++ )
		{
			plate->lo.x = min( plate->lo.x, seats[ i ].lo.x );
			plate->lo.y = min( plate->lo.y, seats[ i ].lo.y );
			plate->hi.x = max( plate->hi.x, seats[ i ].hi.x );
			plate->hi.y = max( plate->hi.y, seats[ i ].hi.y );
		}
	}
	return TRUE;
}

Bool ControlBarSchemeManager::getCommandTabSeats( IRegion2D *tabs, IRegion2D *plate ) const
{
	return m_currentScheme != NULL && seatsToDesign( m_currentScheme, m_currentScheme->m_commandTabUL, m_currentScheme->m_commandTabLR,
		ControlBarScheme::COMMAND_TAB_IMAGE_COUNT, m_currentScheme->m_commandTabPlateUL, m_currentScheme->m_commandTabPlateLR, tabs, plate );
}

Bool ControlBarSchemeManager::getSignalSeats( IRegion2D *keys, IRegion2D *plate ) const
{
	return m_currentScheme != NULL && seatsToDesign( m_currentScheme, m_currentScheme->m_signalUL, m_currentScheme->m_signalLR,
		ControlBarScheme::SIGNAL_KEY_COUNT, m_currentScheme->m_signalPlateUL, m_currentScheme->m_signalPlateLR, keys, plate );
}

const Image *const *ControlBarSchemeManager::getKeyGridPieces( void ) const
{
	return m_currentScheme ? m_currentScheme->m_keyGrid : NULL;
}

const Image *const *ControlBarSchemeManager::getGrownRadarPieces( void ) const
{
	if( m_currentScheme == NULL )
		return NULL;
	for( Int piece = 0; piece < ControlBarScheme::GROWN_PIECE_COUNT; piece++ )
		if( m_currentScheme->m_grownRadar[ piece ] == NULL )
			return NULL;
	return m_currentScheme->m_grownRadar;
}

Real ControlBarSchemeManager::getArtScale( void ) const
{
	if( m_currentScheme == NULL || m_currentScheme->m_ScreenCreationRes.y <= 0 || TheDisplay == NULL )
		return 1.0f;
	return (Real)TheDisplay->getHeight() / (Real)m_currentScheme->m_ScreenCreationRes.y;
}

Int ControlBarSchemeManager::getGrownRadarRight( void ) const
{
	return m_currentScheme ? REAL_TO_INT_FLOOR( m_currentScheme->m_grownRadarRight * getArtScale() + 0.5f ) : 0;
}

Int ControlBarSchemeManager::getGrownRadarLedge( void ) const
{
	return m_currentScheme ? REAL_TO_INT_FLOOR( m_currentScheme->m_grownRadarLedge * getArtScale() + 0.5f ) : 0;
}

const Image *ControlBarSchemeManager::getGrownRadarGlass( void ) const
{
	return m_currentScheme ? m_currentScheme->m_grownRadarGlass : NULL;
}

const Image *const *ControlBarSchemeManager::getSignalImages( Int kind ) const
{
	if( m_currentScheme == NULL || kind < 0 || kind >= ControlBarScheme::SIGNAL_KEY_COUNT || m_currentScheme->m_signal[ kind ][ 0 ] == NULL )
		return NULL;
	return m_currentScheme->m_signal[ kind ];
}

const Image *const *ControlBarSchemeManager::getPowerTray( void ) const
{
	if( m_currentScheme == NULL || m_currentScheme->m_powerTray[ ControlBarScheme::TRAY_CELL ] == NULL )
		return NULL;
	return m_currentScheme->m_powerTray;
}

const ControlBarTooltipImages& ControlBarSchemeManager::getTooltipImages( void ) const
{
	if( m_currentScheme == NULL || m_currentScheme->m_tooltip.card[ ControlBarScheme::FRAME_TL ] == NULL )
		return m_consoleTooltip;
	return m_currentScheme->m_tooltip;
}

const Image *ControlBarSchemeManager::getTabImage( const char *piece ) const
{
	if( getTabPanelImage() == NULL )
		return NULL;
	AsciiString name = m_currentScheme->m_tooltipName;
	name.concat( "Tab" );
	name.concat( piece );
	return TheMappedImageCollection->findImageByName( name );
}

//-----------------------------------------------------------------------------
/** Nine pieces between outer and inner: the corners, the edges stretched along inner and the centre
	* under it.  A piece the art leaves out (drawImage takes NULL) leaves what is under it showing. */
//-----------------------------------------------------------------------------
static void drawNinePiece( const Image *const *pieces, const IRegion2D& outer, const IRegion2D& inner )
{
	const Int xs[ 4 ] = { outer.lo.x, inner.lo.x, inner.hi.x, outer.hi.x };
	const Int ys[ 4 ] = { outer.lo.y, inner.lo.y, inner.hi.y, outer.hi.y };
	for( Int piece = 0; piece < ControlBarScheme::FRAME_PIECE_COUNT; piece++ )
	{
		const Int col = piece % 3, row = piece / 3;
		TheDisplay->drawImage( pieces[ piece ], xs[ col ], ys[ row ], xs[ col + 1 ], ys[ row + 1 ] );
	}
}

Bool ControlBarDrawNinePieceBox( const Image *const *pieces, const IRegion2D& box, Real k )
{
	const Image *tl = pieces[ ControlBarScheme::FRAME_TL ];
	const Image *br = pieces[ ControlBarScheme::FRAME_BR ];
	if( tl == NULL || br == NULL )
		return FALSE;
	IRegion2D inner;
	inner.lo.x = box.lo.x + REAL_TO_INT_CEIL( tl->getImageWidth() * k );
	inner.lo.y = box.lo.y + REAL_TO_INT_CEIL( tl->getImageHeight() * k );
	// a box narrower than its two corners (the pointer's tooltip opening) lets the right ones overhang
	inner.hi.x = max( inner.lo.x, box.hi.x - REAL_TO_INT_CEIL( br->getImageWidth() * k ) );
	inner.hi.y = max( inner.lo.y, box.hi.y - REAL_TO_INT_CEIL( br->getImageHeight() * k ) );
	IRegion2D outer = box;
	outer.hi.x = max( outer.hi.x, inner.hi.x + REAL_TO_INT_CEIL( br->getImageWidth() * k ) );
	outer.hi.y = max( outer.hi.y, inner.hi.y + REAL_TO_INT_CEIL( br->getImageHeight() * k ) );
	drawNinePiece( pieces, outer, inner );
	return TRUE;
}

//-----------------------------------------------------------------------------
/** The radar's frame, nine pieces round wherever ControlBar::fitRadarToMap stood the radar: the
	* corners at their size, the edges stretched along the radar and the centre under it, which is
	* what shows while the player has no radar.  Drawn after the painting and before the windows. */
//-----------------------------------------------------------------------------
static void drawRadarFrame( const Image *const *frame )
{
	static NameKeyType radarID = NAMEKEY( "ControlBar.wnd:LeftHUD" );
	GameWindow *radar = TheWindowManager->winGetWindowFromId( NULL, radarID );
	if( radar == NULL || radar->winIsHidden() )
		return;
	IRegion2D inner, outer;
	radar->winGetScreenPosition( &inner.lo.x, &inner.lo.y );
	radar->winGetSize( &inner.hi.x, &inner.hi.y );
	inner.hi.x += inner.lo.x;
	inner.hi.y += inner.lo.y;
	ControlBarSchemeManager::radarFrameRect( frame, inner, &outer );
	drawNinePiece( frame, outer, inner );
}

Bool ControlBarDrawRadarFrame( void )
{
	const ControlBarSchemeManager *schemes = TheControlBar ? TheControlBar->getControlBarSchemeManager() : NULL;
	const Image *const *frame = schemes ? schemes->getRadarFrame() : NULL;
	if( frame == NULL )
		return FALSE;
	drawRadarFrame( frame );
	return TRUE;
}

Bool ControlBarDrawPowerTrayBox( const IRegion2D *cells, Int count, const IRegion2D &box )
{
	const ControlBarSchemeManager *schemes = TheControlBar ? TheControlBar->getControlBarSchemeManager() : NULL;
	const Image *const *tray = schemes ? schemes->getPowerTray() : NULL;
	if( tray == NULL )
		return FALSE;

	// the edges as thick as the powers tray wears them (ControlBar::powerTrayMetrics); a piece the art
	// leaves out leaves what is under it showing
	const Real k = TheDisplay->getHeight() / 1080.0f;
	const Image *edgeLeft = tray[ ControlBarScheme::TRAY_EDGE_LEFT ];
	const Image *edgeTop = tray[ ControlBarScheme::TRAY_EDGE_TOP ];
	const Image *edgeFoot = tray[ ControlBarScheme::TRAY_EDGE_BOTTOM ];
	const Int l = edgeLeft ? REAL_TO_INT_CEIL( edgeLeft->getImageWidth() * k ) : 0;
	const Int t = edgeTop ? REAL_TO_INT_CEIL( edgeTop->getImageHeight() * k ) : 0;
	const Int b = edgeFoot ? REAL_TO_INT_CEIL( edgeFoot->getImageHeight() * k ) : 0;

	for( Int each = 0; each < count; each++ )
		TheDisplay->drawImage( tray[ ControlBarScheme::TRAY_CELL ], cells[ each ].lo.x, cells[ each ].lo.y,
													 cells[ each ].hi.x, cells[ each ].hi.y );
	TheDisplay->drawImage( edgeTop, box.lo.x, box.lo.y - t, box.hi.x, box.lo.y );
	TheDisplay->drawImage( edgeFoot, box.lo.x, box.hi.y, box.hi.x, box.hi.y + b );
	TheDisplay->drawImage( edgeLeft, box.lo.x - l, box.lo.y, box.lo.x, box.hi.y );
	TheDisplay->drawImage( tray[ ControlBarScheme::TRAY_CORNER_TL ], box.lo.x - l, box.lo.y - t, box.lo.x, box.lo.y );
	TheDisplay->drawImage( tray[ ControlBarScheme::TRAY_CORNER_BL ], box.lo.x - l, box.hi.y, box.lo.x, box.hi.y + b );
	return TRUE;
}

//-----------------------------------------------------------------------------
/** A filled band, skipped when empty */
//-----------------------------------------------------------------------------
static void fillBand( Int x0, Int y0, Int x1, Int y1, Color color )
{
	if( x1 > x0 && y1 > y0 )
		TheDisplay->drawFillRect( x0, y0, x1 - x0, y1 - y0, color );
}

/// a piece's size on screen: its texels times the art's scale, rounded to whole pixels
static Int grownSize( Int texels, Real scale )
{
	return MAX( 1, REAL_TO_INT_FLOOR( texels * scale + 0.5f ) );
}

/// where the tile after the one at 'at' starts: a step on, never past 'last', the whole tile that ends
/// on the run's 'end'
static Int grownNextTile( Int at, Int step, Int last, Int end )
{
	return at == last ? end : MIN( at + step, last );
}

/// the run x0..x1, y0..y1 tiled by the piece at its scaled size, never stretched.  Tiles step from the
/// run's start, and a run longer than one tile ends on a whole tile against its far end, so the corner
/// at either end meets the same texels at every Minimap Size; the one cut tile, keeping its top left,
/// falls just before that last one.  Cut from the far end instead, the corner there met whatever
/// texel row the run's length left, a bolt halved or the ragged edge a step off.
static void grownTile( const Image *piece, Real scale, Int x0, Int y0, Int x1, Int y1, Color tint )
{
	if( x1 <= x0 || y1 <= y0 )
		return;
	const Int w = grownSize( piece->getImageWidth(), scale ), h = grownSize( piece->getImageHeight(), scale );
	const Int lastX = x1 - x0 > w ? x1 - w : x0;
	const Int lastY = y1 - y0 > h ? y1 - h : y0;
	TheDisplay->enableClipping( TRUE );
	for( Int y = y0, nextY; y < y1; y = nextY )
	{
		nextY = grownNextTile( y, h, lastY, y1 );
		for( Int x = x0, nextX; x < x1; x = nextX )
		{
			nextX = grownNextTile( x, w, lastX, x1 );
			IRegion2D cell;
			cell.lo.x = x;
			cell.lo.y = y;
			cell.hi.x = nextX;
			cell.hi.y = nextY;
			TheDisplay->setClipRegion( &cell );
			TheDisplay->drawImage( piece, x, y, x + w, y + h, tint );
		}
	}
	TheDisplay->enableClipping( FALSE );
}

static void grownCorner( const Image *piece, Real scale, Int x, Int y, Color tint )
{
	TheDisplay->drawImage( piece, x, y, x + grownSize( piece->getImageWidth(), scale ),
		y + grownSize( piece->getImageHeight(), scale ), tint );
}

//-----------------------------------------------------------------------------
/** The side's own frame round the glass well 'well' (the grown picture joined with the painted
	* glass), as hud_command_bar.py's grown_compose lays it: every number below is read off a piece's
	* size, scaled with the art and rounded to whole pixels.
	*
	*   head = T's height, R = R's width, cut = TR's width less R, l0 = TL's height less head,
	*   r0 = TR's height less head, foot = BR's height less B's height
	*
	* The four edges tiled, then the four corners over them, then the glass C over the well; the
	* picture is the radar window's, drawn after.  While the under-attack lamp is lit the frame's pieces
	* take its red, the glass and the picture none. */
//-----------------------------------------------------------------------------
void ControlBarSchemeManager::drawGrownRadarPieces( const Image *const *P, Real s, const IRegion2D &outer, const IRegion2D &well, Bool lit, const Image *glass )
{
	const Int x0 = outer.lo.x, x5 = well.lo.x, yT = well.lo.y, xR = well.hi.x, yB = well.hi.y;
	const Int head = grownSize( P[ ControlBarScheme::GROWN_T ]->getImageHeight(), s );
	const Int R = grownSize( P[ ControlBarScheme::GROWN_R ]->getImageWidth(), s );
	const Int cut = grownSize( P[ ControlBarScheme::GROWN_TR ]->getImageWidth(), s ) - R;
	const Int l0 = grownSize( P[ ControlBarScheme::GROWN_TL ]->getImageHeight(), s ) - head;
	const Int r0 = grownSize( P[ ControlBarScheme::GROWN_TR ]->getImageHeight(), s ) - head;
	const Int bH = grownSize( P[ ControlBarScheme::GROWN_B ]->getImageHeight(), s );
	const Int foot = grownSize( P[ ControlBarScheme::GROWN_BR ]->getImageHeight(), s ) - bH;
	const Int top = yT - head;
	const Color tint = lit ? GameMakeColor( 255, 110, 100, 255 ) : 0xFFFFFFFF;

	grownTile( P[ ControlBarScheme::GROWN_T ], s, x0 + grownSize( P[ ControlBarScheme::GROWN_TL ]->getImageWidth(), s ), top, xR - cut, yT, tint );
	grownTile( P[ ControlBarScheme::GROWN_L ], s, x0, yT + l0, x5, yB - foot, tint );
	grownTile( P[ ControlBarScheme::GROWN_R ], s, xR, yT + r0, xR + R, yB - foot, tint );
	grownTile( P[ ControlBarScheme::GROWN_B ], s, x5, yB, xR - cut, yB + bH, tint );
	grownCorner( P[ ControlBarScheme::GROWN_TL ], s, x0, top, tint );
	grownCorner( P[ ControlBarScheme::GROWN_TR ], s, xR - cut, top, tint );
	grownCorner( P[ ControlBarScheme::GROWN_BL ], s, x0, yB - foot, tint );
	grownCorner( P[ ControlBarScheme::GROWN_BR ], s, xR - cut, yB - foot, tint );

	// The glass is one quad, not tiled: C is a 4x2 patch, and tiled over a well Minimap Size had grown
	// to 200% it was some 24000 drawImage calls a frame, each its own draw outside a 2D batch.  It is
	// C sampled at its middle alone (ControlBarScheme's m_grownRadarGlass), one flat colour, since C's
	// texels straddle a DXT block seam and stretched whole they made a gradient in the letterbox bands,
	// the only glass the picture leaves showing.
	TheDisplay->drawImage( glass ? glass : P[ ControlBarScheme::GROWN_C ], x5, yT, xR, yB );
}

//-----------------------------------------------------------------------------
/** The steel round a side's radar that Minimap Size has grown out of the painting's box, drawn in
	* code rather than art so every side gets it: a dark outer edge, a steel face lit from the top
	* left and shaded to the bottom right, and a dark lip against the picture.  It flashes red with
	* EA's under-attack lamp, whose own window is small beside a frame this size.  Drawn after the
	* painting and before the windows, as the observer's nine-piece frame is. */
//-----------------------------------------------------------------------------
void ControlBarSchemeManager::drawGrownRadarFrame( void )
{
	IRegion2D o, i;
	Bool lit = FALSE;
	if( TheControlBar == NULL || !TheControlBar->getGrownRadarFrame( &o, &i, &lit ) )
		return;

	// the side's own frame where its scheme names one
	const ControlBarSchemeManager *schemes = TheControlBar->getControlBarSchemeManager();
	const Image *const *pieces = schemes ? schemes->getGrownRadarPieces() : NULL;
	if( pieces != NULL )
	{
		drawGrownRadarPieces( pieces, schemes->getArtScale(), o, i, lit, schemes->getGrownRadarGlass() );
		return;
	}

	const Color dark = GameMakeColor( 10, 12, 14, 255 );
	const Color face = lit ? GameMakeColor( 150, 34, 26, 255 ) : GameMakeColor( 62, 68, 74, 255 );
	const Color light = lit ? GameMakeColor( 230, 80, 60, 255 ) : GameMakeColor( 132, 140, 148, 255 );
	const Color shade = lit ? GameMakeColor( 90, 18, 14, 255 ) : GameMakeColor( 34, 38, 42, 255 );

	// dark glass under the picture, which is all that shows while the player has no radar
	fillBand( i.lo.x, i.lo.y, i.hi.x, i.hi.y, GameMakeColor( 6, 8, 10, 255 ) );

	// the face, four bands round the picture
	fillBand( o.lo.x, o.lo.y, o.hi.x, i.lo.y, face );
	fillBand( o.lo.x, i.hi.y, o.hi.x, o.hi.y, face );
	fillBand( o.lo.x, i.lo.y, i.lo.x, i.hi.y, face );
	fillBand( i.hi.x, i.lo.y, o.hi.x, i.hi.y, face );

	// lit along the top and left of the outside, shaded along the bottom and right
	fillBand( o.lo.x + 1, o.lo.y + 1, o.hi.x - 1, o.lo.y + 2, light );
	fillBand( o.lo.x + 1, o.lo.y + 1, o.lo.x + 2, o.hi.y - 1, light );
	fillBand( o.lo.x + 1, o.hi.y - 2, o.hi.x - 1, o.hi.y - 1, shade );
	fillBand( o.hi.x - 2, o.lo.y + 1, o.hi.x - 1, o.hi.y - 1, shade );

	// the inside of the bevel is turned the other way, shaded top and left where it meets the glass
	fillBand( i.lo.x - 1, i.lo.y - 1, i.hi.x + 1, i.lo.y, shade );
	fillBand( i.lo.x - 1, i.lo.y - 1, i.lo.x, i.hi.y + 1, shade );
	fillBand( i.lo.x - 1, i.hi.y, i.hi.x + 1, i.hi.y + 1, light );
	fillBand( i.hi.x, i.lo.y - 1, i.hi.x + 1, i.hi.y + 1, light );

	// a dark line outside, and a dark lip in the window's own edge, the pixel W3DLeftHUDDraw leaves
	fillBand( o.lo.x, o.lo.y, o.hi.x, o.lo.y + 1, dark );
	fillBand( o.lo.x, o.hi.y - 1, o.hi.x, o.hi.y, dark );
	fillBand( o.lo.x, o.lo.y, o.lo.x + 1, o.hi.y, dark );
	fillBand( o.hi.x - 1, o.lo.y, o.hi.x, o.hi.y, dark );
	fillBand( i.lo.x, i.lo.y, i.hi.x, i.lo.y + 1, dark );
	fillBand( i.lo.x, i.hi.y - 1, i.hi.x, i.hi.y, dark );
	fillBand( i.lo.x, i.lo.y, i.lo.x + 1, i.hi.y, dark );
	fillBand( i.hi.x - 1, i.lo.y, i.hi.x, i.hi.y, dark );
}

//-----------------------------------------------------------------------------
/** The retail painting follows the centered viewport. ControlBar Pro's painting is cut at the seams
	* below and each piece is drawn where its panel stands (ControlBarPanelDesignToScreen). */
//-----------------------------------------------------------------------------
void ControlBarSchemeManager::drawPainting( ICoord2D offset, Bool foreground )
{
	if( m_currentScheme == NULL )
		return;
	if( TheGlobalData->m_hudLayout == HUD_LAYOUT_RETAIL )
	{
		m_currentScheme->drawRetail( offset, foreground );
		return;
	}

	// where the left and centre, and the centre and right panels meet, in 800x600 design units
	static const Int seams[ ControlBar::CB_PANEL_COUNT + 1 ] = { 0, 182, 616, 800 };

	const Real toDesignX = 800.0f / m_currentScheme->m_ScreenCreationRes.x;
	const Real toDesignY = 600.0f / m_currentScheme->m_ScreenCreationRes.y;
	const Int first = foreground ? 0 : CONTROL_BAR_SCHEME_FOREGROUND_IMAGE_LAYERS;
	const Int last = foreground ? CONTROL_BAR_SCHEME_FOREGROUND_IMAGE_LAYERS : MAX_CONTROL_BAR_SCHEME_IMAGE_LAYERS;
	const Int width = TheDisplay->getWidth();
	const Int height = TheDisplay->getHeight();
	const ICoord2D barOffset = offset;

	// The Classic layout (HUD_LAYOUT_RETAIL) has no command tabs, and their painted socket would stand
	// empty over the bar's top.  A scheme whose painting has a NoTabs
	// copy (<ImageName>NoTabs, the hud-artist's, rim closed where the socket was) draws that copy.  One
	// without it has the piece holding the socket drawn round the socket's plate, which leaves the
	// battlefield showing there; the plate goes to the screen as updateCommandTabButtons seats it
	// Key Grid (ControlBarKeyGrid.cpp): its console in the left and centre pieces' place, and its own
	// right console (KeyGridRight) in the right piece's where the side has one
	const Bool keyGrid = TheControlBar != NULL && TheControlBar->isKeyGridLayout();
	const Bool keyGridRight = keyGrid && m_currentScheme->m_keyGrid[ ControlBarScheme::KEY_GRID_RIGHT ] != NULL;
	if( keyGrid && !foreground )
		TheControlBar->drawKeyGridConsole();
	const Bool noTabs = !keyGrid && !hudLayoutHasCommandTabs( TheGlobalData->m_hudLayout );
	Bool plainPainting = FALSE;
	for( Int layer = first; layer < last && noTabs && !plainPainting; layer++ )
		for( ControlBarScheme::ControlBarSchemeImageList::const_iterator it = m_currentScheme->m_layer[ layer ].begin();
				 it != m_currentScheme->m_layer[ layer ].end(); ++it )
			if( (*it)->m_imageNoTabs != NULL )
			{
				plainPainting = TRUE;
				break;
			}
	Int platePiece = -1;
	IRegion2D plate;
	IRegion2D seats[ ControlBarScheme::COMMAND_TAB_IMAGE_COUNT ];
	if( noTabs && !plainPainting && getCommandTabSeats( seats, &plate ) )
	{
		const IRegion2D design = plate;
		platePiece = ControlBarHudPieceForDesignX( 0.5f * ( design.lo.x + design.hi.x ) );
		ControlBarPanelDesignToScreen( platePiece, &design, width, height, &plate );
	}

	for( Int p = 0; p < ControlBar::CB_PANEL_COUNT; p++ )
	{
		if( keyGrid && ( p != ControlBar::CB_PANEL_RIGHT || keyGridRight ) )
			continue;
		// the left piece holds only the observer's column, which stands against the radar's frame
		// (ControlBar::fitRadarToMap); a side's left piece is empty and its shift is 0
		offset.x = barOffset.x + ( p == ControlBar::CB_PANEL_LEFT ? TheControlBar->getRadarColumnShift() : 0 );
		IRegion2D band, clip;
		band.lo.x = seams[ p ];
		band.hi.x = seams[ p + 1 ];
		band.lo.y = 0;
		band.hi.y = 600;
		ControlBarPanelDesignToScreen( p, &band, width, height, &clip );
		clip.lo.x += offset.x;
		clip.hi.x += offset.x;
		clip.lo.y += offset.y;
		clip.hi.y += offset.y;

		// the piece's clip, or the four bands of it round the socket's plate: above, left, right, below
		IRegion2D clips[ 4 ];
		Int clipCount = 0;
		if( p == platePiece )
		{
			const Int px0 = plate.lo.x + offset.x, px1 = plate.hi.x + offset.x;
			const Int py0 = plate.lo.y + offset.y, py1 = plate.hi.y + offset.y;
			const Int bands[ 4 ][ 4 ] =
			{
				{ clip.lo.x, clip.lo.y, clip.hi.x, min( py0, clip.hi.y ) },
				{ clip.lo.x, max( py0, clip.lo.y ), min( px0, clip.hi.x ), min( py1, clip.hi.y ) },
				{ max( px1, clip.lo.x ), max( py0, clip.lo.y ), clip.hi.x, min( py1, clip.hi.y ) },
				{ clip.lo.x, max( py1, clip.lo.y ), clip.hi.x, clip.hi.y },
			};
			for( Int b = 0; b < 4; b++ )
			{
				if( bands[ b ][ 2 ] <= bands[ b ][ 0 ] || bands[ b ][ 3 ] <= bands[ b ][ 1 ] )
					continue;
				clips[ clipCount ].lo.x = bands[ b ][ 0 ];
				clips[ clipCount ].lo.y = bands[ b ][ 1 ];
				clips[ clipCount ].hi.x = bands[ b ][ 2 ];
				clips[ clipCount ].hi.y = bands[ b ][ 3 ];
				clipCount++;
			}
		}
		else
			clips[ clipCount++ ] = clip;

		for( Int c = 0; c < clipCount; c++ )
		{
			TheDisplay->setClipRegion( &clips[ c ] );
			TheDisplay->enableClipping( TRUE );

			for( Int layer = last - 1; layer >= first; layer-- )
			{
				for( ControlBarScheme::ControlBarSchemeImageList::const_iterator it = m_currentScheme->m_layer[ layer ].begin();
						 it != m_currentScheme->m_layer[ layer ].end(); ++it )
				{
					const ControlBarSchemeImage *schemeImage = *it;
					if( schemeImage->m_image == NULL )
						continue;
					IRegion2D design, rect;
					design.lo.x = REAL_TO_INT_FLOOR( schemeImage->m_position.x * toDesignX );
					design.lo.y = REAL_TO_INT_FLOOR( schemeImage->m_position.y * toDesignY );
					design.hi.x = REAL_TO_INT_CEIL( ( schemeImage->m_position.x + schemeImage->m_size.x ) * toDesignX );
					design.hi.y = REAL_TO_INT_CEIL( ( schemeImage->m_position.y + schemeImage->m_size.y ) * toDesignY );
					ControlBarPanelDesignToScreen( p, &design, width, height, &rect );
					const Image *painting = noTabs && schemeImage->m_imageNoTabs != NULL ? schemeImage->m_imageNoTabs : schemeImage->m_image;
					TheDisplay->drawImage( painting, rect.lo.x + offset.x, rect.lo.y + offset.y,
																 rect.hi.x + offset.x, rect.hi.y + offset.y );
				}
			}
			TheDisplay->enableClipping( FALSE );
		}
	}

	// the radar window travels with the bar, so its frame needs no offset
	// (Key Grid's box round its glass is its own nine-slice, drawn with the console)
	const Image *const *frame = getRadarFrame();
	if( keyGrid )
		return;
	if( !foreground && frame )
		drawRadarFrame( frame );
	else if( !foreground )
		drawGrownRadarFrame();
}

//-----------------------------------------------------------------------------
void ControlBarSchemeManager::setControlBarSchemeByPlayerTemplate( const PlayerTemplate *pt, Bool useSmall)
{
	if(!pt)
		return;
	AsciiString side = pt->getSide();

	// if we don't have a side, set it to Observer shell
	if(side.isEmpty())
		side.set("Observer");
	// the squished bar keeps EA's pick: the side's Small scheme, and none ships, so "Default"
	AsciiString smallSide = side;
	smallSide.concat("Small");
	// a side with no bar of its own wears its country's or America's (findSchemeForFaction)
	ControlBarScheme *tempScheme = useSmall ? findSchemeForSide( smallSide ) : findSchemeForFaction( side );
	if(tempScheme)
	{
		DEBUG_LOG(("setControlBarSchemeByPlayer gave side %s the scheme of %s\n", side.str(), tempScheme->m_side.str()));
		m_currentScheme = tempScheme;
	}
	else
		m_currentScheme = findControlBarScheme("Default");
	if (m_currentScheme)
		m_currentScheme->init();
}
//-----------------------------------------------------------------------------
void ControlBarSchemeManager::setControlBarSchemeByPlayer(Player *p)
{
	GameWindow *communicatorButton = TheWindowManager->winGetWindowFromId( NULL, NAMEKEY("ControlBar.wnd:PopupCommunicator") );
	if (communicatorButton && TheControlBar)
	{
		if (TheRecorder->isMultiplayer())
			TheControlBar->setControlCommand(communicatorButton, TheControlBar->findCommandButton("NonCommand_Communicator") );
		else
			TheControlBar->setControlCommand(communicatorButton, TheControlBar->findCommandButton("NonCommand_BriefingHistory") );
	}

	if(!p)
		return;
	AsciiString side = p->getSide();

	// if we don't have a side, set it to Observer shell
	if(side.isEmpty())
		side.set("Observer");
	// the neutral and civilian players are of no country, and wear America's
	m_currentScheme = findSchemeForFaction( side );
	// none for the side, its country or America (the Boss challenge map's side found none): EA's Default,
	// and with not even that the bar keeps no scheme rather than the game reading a NULL one
	if( m_currentScheme == NULL )
		m_currentScheme = findControlBarScheme( "Default" );
	if( m_currentScheme == NULL )
	{
		DEBUG_LOG(("setControlBarSchemeByPlayer found no scheme for side %s, not even Default\n", side.str()));
		return;
	}
	DEBUG_LOG(("setControlBarSchemeByPlayer gave side %s the scheme of %s\n", side.str(), m_currentScheme->m_side.str()));
	m_currentScheme->init();
}


//-----------------------------------------------------------------------------
// PRIVATE FUNCTIONS //////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------
static void animSlideRight( ControlBarSchemeAnimation *anim )
{
	if(!anim->m_animImage || (anim->m_animDuration == 0))
		return;

	UnsignedInt currentFrame = anim->getCurrentFrame();
	ICoord2D startPos = anim->getStartPos();
	// if we're at the end, bring us to the beginning
	if(currentFrame == anim->m_animDuration)
	{
		anim->m_animImage->m_position.x = startPos.x;
		anim->m_animImage->m_position.y = startPos.y;
		anim->setCurrentFrame( 0 );
		return;
	}
	else if(currentFrame == 0)
	{
		// if we're at the beginning, save off the start position
		startPos.x = anim->m_animImage->m_position.x;
		startPos.y = anim->m_animImage->m_position.y;
		anim->setStartPos(startPos);
	}
	
	// now lets animate this bad boy!
	
	// now increment the frame
	currentFrame++;
	anim->setCurrentFrame(currentFrame);

	// now lets find what position we should be at.
	anim->m_animImage->m_position.x = startPos.x + (((anim->m_finalPos.x - startPos.x) * currentFrame) / anim->m_animDuration);


}

