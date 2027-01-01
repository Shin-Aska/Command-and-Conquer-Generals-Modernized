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

// FILE: ChallengeGenerals.h //////////////////////////////////////////////////////////////////////
// Author: Steve Copeland, 6/24/2003
// Desc:   This is a manager for data pertaining to the Generals' Challenge personas and related GUI.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file int the GameEngine

#include "GameClient/ChallengeGenerals.h"

#ifdef _INTERNAL
// for occasional debugging...
//#pragma optimize("", off)
//#pragma MESSAGE("************************************** WARNING, optimization disabled for debugging purposes")
#endif

ChallengeGenerals *TheChallengeGenerals = NULL;

ChallengeGenerals *createChallengeGenerals( void )
{
	return MSGNEW("ChallengeGenerals") ChallengeGenerals;
}


ChallengeGenerals::ChallengeGenerals() : m_PlayerTemplateNum(-1), m_currentDifficulty(DIFFICULTY_NORMAL)
{
}


ChallengeGenerals::~ChallengeGenerals()
{
	//dtor
}


void ChallengeGenerals::init( void )
{
	INI ini;
	ini.load( AsciiString( "Data\\INI\\ChallengeMode.ini" ), INI_LOAD_OVERWRITE, NULL );
}


void ChallengeGenerals::parseGeneralPersona(INI *ini, void *instance, void *store, const void *userData)
{
	static const FieldParse dataFieldParse[] = 
	{
		{ "StartsEnabled",			INI::parseBool, NULL, offsetof( GeneralPersona, m_bStartsEnabled ) },
		{ "BioNameString",			INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strBioName ) },
		{ "BioDOBString",			INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strBioDOB ) },
		{ "BioBirthplaceString",	INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strBioBirthplace ) },
		{ "BioStrategyString",		INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strBioStrategy ) },
		{ "BioRankString",			INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strBioRank ) },
		{ "BioBranchString",		INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strBioBranch ) },
		{ "BioClassNumberString",	INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strBioClassNumber ) },
		{ "BioPortraitSmall",		INI::parseMappedImage, NULL, offsetof( GeneralPersona, m_imageBioPortraitSmall ) },
		{ "BioPortraitLarge",		INI::parseMappedImage, NULL, offsetof( GeneralPersona, m_imageBioPortraitLarge ) },
		{ "Campaign",				INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strCampaign ) },
		{ "PlayerTemplate",			INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strPlayerTemplateName ) },
		{ "PortraitMovieLeftName",		INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strPortraitMovieLeftName ) },
		{ "PortraitMovieRightName",		INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strPortraitMovieRightName ) },
		{ "DefeatedImage",			INI::parseMappedImage, NULL, offsetof( GeneralPersona, m_imageDefeated ) },
		{ "VictoriousImage",		INI::parseMappedImage, NULL, offsetof( GeneralPersona, m_imageVictorious ) },
		{ "DefeatedString",			INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strDefeated ) },
		{ "VictoriousString",		INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strVictorious ) },
		{ "SelectionSound",			INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strSelectionSound ) },
		{ "TauntSound1",				INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strTauntSound1 ) },
		{ "TauntSound2",				INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strTauntSound2 ) },
		{ "TauntSound3",				INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strTauntSound3 ) },
		{ "WinSound",						INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strWinSound ) },
		{ "LossSound",					INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strLossSound ) },
		{ "PreviewSound",					INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strPreviewSound ) },
		{ "NameSound",					INI::parseAsciiString, NULL, offsetof( GeneralPersona, m_strNameSound ) },
		
		{ 0, 0, 0, 0 }
	};
	ini->initFromINI(store, dataFieldParse);
}

// Read numbered persona blocks, including legacy misspellings such as
// GeneraIPersona7. Consume out-of-range blocks without exposing a choice.
void ChallengeGenerals::parsePersonaBlock(INI *ini, void *instance, void * /*store*/, const void *userData)
{
	const char *name = (const char *)userData;
	Int end = (Int)strlen( name );
	Bool namesPersona = FALSE;
	for( Int at = 0; at + 7 <= end && !namesPersona; ++at )
		namesPersona = strncasecmp( name + at, "persona", 7 ) == 0;
	if( !namesPersona )
		throw INI_UNKNOWN_TOKEN;
	Int digits = end;
	while( digits > 0 && name[ digits - 1 ] >= '0' && name[ digits - 1 ] <= '9' )
		--digits;
	Int index = 0;
	for (Int i = digits; i < end && index < MAX_CHALLENGE_PERSONAS; ++i)
		index = index * 10 + (name[i] - '0');
	GeneralPersona unused;
	GeneralPersona *persona = &unused;
	if (digits < end && index < MAX_CHALLENGE_PERSONAS)
		persona = &static_cast<ChallengeGenerals *>(instance)->m_position[index];
	else
		DEBUG_LOG(("[LINE: %d in '%s'] ignored persona '%s'\n", ini->getLineNum(), ini->getFilename().str(), name));
	parseGeneralPersona(ini, instance, persona, NULL);
}

const FieldParse ChallengeGenerals::s_fieldParseTable[] =
{
	{ 0, ChallengeGenerals::parsePersonaBlock, NULL, 0 }
};


//-------------------------------------------------------------------------------------------------
/** Parse Gen Challenge entries */
//-------------------------------------------------------------------------------------------------
void INI::parseChallengeModeDefinition( INI* ini )
{
	if( TheChallengeGenerals )
	{
		ini->initFromINI( TheChallengeGenerals, TheChallengeGenerals->getFieldParse() );
	}
}

const GeneralPersona* ChallengeGenerals::getPlayerGeneralByCampaignName( AsciiString name, AsciiString player ) const
{
	// Multiple templates can share a ladder. Prefer the selected one on load.
	const GeneralPersona *first = NULL;
	for (const GeneralPersona &persona : m_position)
	{
		if (persona.getCampaign().isEmpty() || persona.getCampaign().compareNoCase(name.str()) != 0) continue;
		if (!first) first = &persona;
		if (player.isNotEmpty() && persona.getPlayerTemplateName().compareNoCase(player.str()) == 0)
			return &persona;
	}
	if (first) return first;
	DEBUG_ASSERTCRASH(NULL, ("Can't find General by Campaign Name"));
	return NULL;
}

const GeneralPersona* ChallengeGenerals::getGeneralByGeneralName( AsciiString name ) const
{
	for (Int i = 0; i < MAX_CHALLENGE_PERSONAS; i++)
	{
		AsciiString generalName = m_position[i].getBioName();
		if (generalName.isNotEmpty() && generalName.compareNoCase( name.str() ) == 0)
			return &m_position[i];
	}
	return NULL;
}

const GeneralPersona* ChallengeGenerals::getGeneralByTemplateName( AsciiString name ) const
{
	for (Int i = 0; i < MAX_CHALLENGE_PERSONAS; i++)
	{
		AsciiString templateName = m_position[i].getPlayerTemplateName();
		if (templateName.isNotEmpty() && templateName.compareNoCase( name.str() ) == 0)
			return &m_position[i];
	}
	return NULL;
}
