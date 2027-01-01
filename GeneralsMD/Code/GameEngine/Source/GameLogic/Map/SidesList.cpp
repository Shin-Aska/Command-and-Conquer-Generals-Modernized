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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: SidesList.cpp /////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------
//                                                                          
//                       Westwood Studios Pacific.                          
//                                                                          
//                       Confidential Information                           
//                Copyright (C) 2001 - All Rights Reserved                  
//                                                                          
//-----------------------------------------------------------------------------
//
// Project:   RTS3
//
// File name: SidesList.cpp
//
// Created:   John Ahlquist, Nov 2001
//
// Desc:      Contains the information describing Sides (player, ai, neutral etc.)
//						in a scenario, including build lists for non-player sides.
//
//-----------------------------------------------------------------------------

#include "PreRTS.h"	// This must go first in EVERY cpp file int the GameEngine

#include "Common/DataChunk.h"
#include "Common/FileSystem.h"
#include "Common/GameState.h"
#include "Common/GlobalData.h"
#include "Common/ModManager.h"
#include "Common/PlayerTemplate.h"
#include "Common/RandomMapGenerator.h"
#include "Common/WellKnownKeys.h"
#include "Common/Xfer.h"
#include "GameLogic/AI.h"
#include "GameLogic/GameLogic.h"
#include "Common/Errors.h"
#include "GameLogic/Scripts.h"
#include "GameLogic/SidesList.h"
#include "GameLogic/SkirmishScripts.h"
#include "GameLogic/TerrainLogic.h"
#include <set>

static const Int K_SIDES_DATA_VERSION_1 = 1;
static const Int K_SIDES_DATA_VERSION_2 = 2;	// includes Team list.
static const Int K_SIDES_DATA_VERSION_3 = 3;	// includes Team list.

/* ********* SidesInfo class ****************************/
/**
 SidesInfo - Constructor.
*/
SidesInfo::SidesInfo(void) :
	m_pBuildList(NULL),
	m_scripts(NULL)
{
}

SidesInfo::SidesInfo(const SidesInfo& thatref) :
	m_pBuildList(NULL),
	m_scripts(NULL)
{
	*this = thatref;
}

/**
 SidesInfo - Destructor - 
*/
SidesInfo::~SidesInfo(void)
{
	clear();
}

void SidesInfo::init(const Dict* d)
{
	m_pBuildList->deleteInstance();
	m_pBuildList = NULL;
	m_dict.clear();
	if (m_scripts) 
		m_scripts->deleteInstance();
	m_scripts = NULL;
	if (d)
		m_dict = *d;
}

// ug, I hate having to overload stuff, but this makes it a lot easier to make copies safely
SidesInfo& SidesInfo::operator=(const SidesInfo& that)
{
	if (this != &that)
	{
		this->clear();
		this->m_dict = that.m_dict;

		BuildListInfo* thisBLTail = NULL;
		for (BuildListInfo* thatBL = that.m_pBuildList; thatBL; thatBL = thatBL->getNext())
		{
			BuildListInfo* thisBL = newInstance( BuildListInfo );	
			*thisBL = *thatBL;
			thisBL->setNextBuildList(NULL);

			if (thisBLTail)
				thisBLTail->setNextBuildList(thisBL);
			else
				this->m_pBuildList = thisBL;
				
			thisBLTail = thisBL;
		}

		if (that.m_scripts)
			this->m_scripts = that.m_scripts->duplicate();
		else
			this->m_scripts = NULL;
	}
	return *this;
}

/**
* SidesInfo::addToBuildList - Adds a build list entry as the nth entry.
*		
*/
void SidesInfo::addToBuildList(BuildListInfo *pBuildList, Int position)
{
	DEBUG_ASSERTLOG(pBuildList->getNext()==NULL, ("WARNING***Adding already linked element."));
	BuildListInfo *pCur = NULL;
	while (position) {
		position--;
		if (pCur==NULL) {
			pCur = m_pBuildList;
		} else {
			if (pCur->getNext()) {
				pCur = pCur->getNext();
			}	else {
				break; // at end of list.
			}
		}
	}
	if (pCur==NULL) {
		// add to front of list.
		pBuildList->setNextBuildList(m_pBuildList);
		m_pBuildList = pBuildList;
	}	else {
		pBuildList->setNextBuildList(pCur->getNext());
		pCur->setNextBuildList(pBuildList);
	}
}

/**
* SidesInfo::reorderInBuildList - Reorders a build list entry as the nth entry.
*		
*/
void SidesInfo::reorderInBuildList(BuildListInfo *pBuildList, Int newPosition)
{
	/*Int oldPos =*/ removeFromBuildList(pBuildList);
	addToBuildList(pBuildList, newPosition);
}

/**
* SidesInfo::removeFromBuildList - Removes a build list entry.
* Returns the position in the list that the item occupied.
*		
*/
Int SidesInfo::removeFromBuildList(BuildListInfo *pBuildList)
{
	DEBUG_ASSERTCRASH(pBuildList, ("Removing NULL list."));
	if (pBuildList==NULL) return 0;

	Int position = 0;

	if (pBuildList == m_pBuildList) {
		// First item in list, so update head.
		m_pBuildList = pBuildList->getNext();
	} else {
		position = 1;
		// Not the first item, so find the preceeding list element.
		BuildListInfo *pPrev = m_pBuildList;
		while (pPrev && (pPrev->getNext()!=pBuildList) ) {
			pPrev = pPrev->getNext();
			position++;
		}
		DEBUG_ASSERTCRASH(pPrev, ("Removing item not in list."));
		if (pPrev) {
			pPrev->setNextBuildList(pBuildList->getNext());
		}
	}
	pBuildList->setNextBuildList(NULL);
	return position;
}

/* ********* SidesList class ****************************/
/*extern*/ SidesList *TheSidesList = NULL;	 ///< singleton instance of SidesList
/**
 SidesList - Constructor.
*/
SidesList::SidesList(void) : m_numSides(0), m_numSkirmishSides(0), m_skirmishScriptsFromMap(false), m_forkAIMap(false)
{
}

/**
 SidesList - Destructor - 
*/
SidesList::~SidesList(void)
{
}

/**
 SidesList - reset - 
*/
void SidesList::reset(void)
{
	clear();
}

/**
 SidesList - clear - 
*/
void SidesList::clear(void)
{
	emptySides();
	emptyTeams();
	m_skirmishScriptsFromMap = false;
	m_forkAIMap = false;
}



/**
* SidesList::ParseSidesDataChunk - read a Sides chunk.
* Format is the newer CHUNKY format.
*	See SidesList::WriteSidesDataChunk for the writer.
*	Input: DataChunkInput 
*		
*/
static Bool parseSidesInto(DataChunkInput &file, DataChunkInfo *info, void *userData)
{
	SidesList *sides = static_cast<SidesList *>(userData);
	if (!sides)
		return false;

	sides->clear();
	Int count = file.readInt();
	Int i, j;
	sides->emptySides();
	for (i=0; i<count; i++) 
	{
		if (i >= MAX_PLAYER_COUNT) break;
		Dict d =  file.readDict();
		sides->addSide(&d);
		BuildListInfo* pBuildList;
		Int count = file.readInt();
		for (j=0; j<count; j++) 
		{
			pBuildList = newInstance( BuildListInfo );
			pBuildList->setBuildingName(file.readAsciiString());
			pBuildList->setTemplateName(file.readAsciiString());
			Coord3D loc;
			loc.x = file.readReal();
			loc.y = file.readReal();
			loc.z = file.readReal();
			loc.z = 0; // force to ground level
			pBuildList->setLocation(loc);
			pBuildList->setAngle(file.readReal());
			pBuildList->setInitiallyBuilt(file.readByte());
			pBuildList->setNumRebuilds(file.readInt());
			if (info->version >= K_SIDES_DATA_VERSION_3)
			{
				pBuildList->setScript(file.readAsciiString());
				pBuildList->setHealth(file.readInt());
				pBuildList->setWhiner(file.readByte());
				pBuildList->setUnsellable(file.readByte());
				pBuildList->setRepairable(file.readByte());
			}
			sides->getSideInfo(i)->addToBuildList(pBuildList, j);
		}
	}	
	if (info->version >= K_SIDES_DATA_VERSION_2)
	{
		count = file.readInt();
		sides->emptyTeams();
		for (i=0; i<count; i++) 
		{
			Dict d =  file.readDict();
			sides->addTeam(&d);
		}
	}
	
	file.registerParser( AsciiString("PlayerScriptsList"), info->label, ScriptList::ParseScriptsDataChunk );
	if (!file.parse(NULL)) {
		throw(ERROR_CORRUPT_FILE_FORMAT);
	}
	ScriptList *scripts[MAX_PLAYER_COUNT];
	count = ScriptList::getReadScripts(scripts);
	for (i=0; i<count; i++) {
		if (i<sides->getNumSides()) {
			ScriptList *pSL = sides->getSideInfo(i)->getScriptList();
			pSL->deleteInstance();
			sides->getSideInfo(i)->setScriptList(scripts[i]);
			scripts[i] = NULL;
		} else {
			// Read in more players worth than we have.
			scripts[i]->deleteInstance();
			scripts[i] = NULL;
		}
	}
	sides->validateSides();

	DEBUG_ASSERTCRASH(file.atEndOfChunk(), ("Incorrect data file length."));
	return true;
}


Bool SidesList::ParseSidesDataChunk(DataChunkInput &file, DataChunkInfo *info, void *userData)
{
	return parseSidesInto(file, info, TheSidesList);
}

/**
* SidesList::WriteSidesDataChunk - Writes a Sides chunk.
* Format is the newer CHUNKY format.
*	See SidesList::ParseSidesDataChunk for the reader.
*	Input: DataChunkInput 
*		
*/
void SidesList::WriteSidesDataChunk(DataChunkOutput &chunkWriter)
{
	DEBUG_ASSERTCRASH(TheSidesList, ("TheSidesList is null"));
	if (TheSidesList==NULL) 
		return;
	/**********HEIGHT MAP DATA ***********************/
	chunkWriter.openDataChunk("SidesList", K_SIDES_DATA_VERSION_3);	
	
		chunkWriter.writeInt(TheSidesList->getNumSides());
		Int i;
		for (i=0; i<TheSidesList->getNumSides(); i++) {
			chunkWriter.writeDict(*TheSidesList->getSideInfo(i)->getDict());	
			BuildListInfo* pBuildList = TheSidesList->getSideInfo(i)->getBuildList();
			Int count = 0;
			while (pBuildList) {
				count++;
				pBuildList = pBuildList->getNext();
			}
			chunkWriter.writeInt(count);
			pBuildList = TheSidesList->getSideInfo(i)->getBuildList();
			while (pBuildList) {
				chunkWriter.writeAsciiString(pBuildList->getBuildingName());
				chunkWriter.writeAsciiString(pBuildList->getTemplateName());
				chunkWriter.writeReal(pBuildList->getLocation()->x);
				chunkWriter.writeReal(pBuildList->getLocation()->y);
				chunkWriter.writeReal(pBuildList->getLocation()->z);
				chunkWriter.writeReal(pBuildList->getAngle());
				chunkWriter.writeByte(pBuildList->isInitiallyBuilt());
				chunkWriter.writeInt(pBuildList->getNumRebuilds());
				// BEGIN stuff new to K_SIDES_DATA_VERSION_3
				chunkWriter.writeAsciiString(pBuildList->getScript());
				chunkWriter.writeInt(pBuildList->getHealth());
				chunkWriter.writeByte(pBuildList->getWhiner());
				chunkWriter.writeByte(pBuildList->getUnsellable());
				chunkWriter.writeByte(pBuildList->getRepairable());
				// END stuff new to K_SIDES_DATA_VERSION_3

				pBuildList = pBuildList->getNext();
			}
		}	
		
		// BEGIN stuff new to K_SIDES_DATA_VERSION_2
		chunkWriter.writeInt(TheSidesList->getNumTeams());
		for (i=0; i<TheSidesList->getNumTeams(); i++) {
			chunkWriter.writeDict(*TheSidesList->getTeamInfo(i)->getDict());	
		}
		// END stuff new to K_SIDES_DATA_VERSION_2

		ScriptList *scripts[MAX_PLAYER_COUNT];
		for (i=0; i<TheSidesList->getNumSides(); i++) {
			scripts[i] = TheSidesList->getSideInfo(i)->getScriptList();
		}
		ScriptList::WriteScriptsDataChunk(chunkWriter, scripts, TheSidesList->getNumSides());
	chunkWriter.closeDataChunk();

	Bool modified = TheSidesList->validateSides();
	DEBUG_ASSERTLOG(!modified, ("*** had to clean up sideslist on read"));
	modified = false;	// silence compiler warnings in release build
	
}

TeamsInfo *SidesList::findTeamInfo(AsciiString name, Int* index /*= NULL*/)
{
	return m_teamrec.findTeamInfo(name, index);
}

SidesInfo *SidesList::findSideInfo(AsciiString name, Int* index /*= NULL*/)
{
	for (int i = 0; i < m_numSides; i++) 
	{
		if (m_sides[i].getDict()->getAsciiString(TheKey_playerName) == name)
		{
			if (index)
				*index = i;
			return &m_sides[i];
		}
	}
	return NULL;
}

SidesInfo *SidesList::findSkirmishSideInfo(AsciiString name, Int* index /*= NULL*/)
{
	for (int i = 0; i < m_numSkirmishSides; i++) 
	{
		if (m_skirmishSides[i].getDict()->getAsciiString(TheKey_playerName) == name)
		{
			if (index)
				*index = i;
			return &m_skirmishSides[i];
		}
	}
	return NULL;
}

struct SkirmishScriptData
{
	Int playerDictCount = 0;
	AsciiString names[MAX_PLAYER_COUNT];
	Dict players[MAX_PLAYER_COUNT];
	TeamsInfoRec teams;
};

/**
* ParsePlayersDataChunk - read players names data chunk.
* Format is the newer CHUNKY format.
*	Input: DataChunkInput 
*		
*/
#define K_PLAYERS_NAMES_FOR_SCRIPTS_VERSION_1 1
#define K_PLAYERS_NAMES_FOR_SCRIPTS_VERSION_2 2

static Bool ParsePlayersDataChunk(DataChunkInput &file, DataChunkInfo *info, void *userData)
{
	SkirmishScriptData &data = *static_cast<SkirmishScriptData *>(userData);
	Int readDicts = 0;
	if (info->version >= K_PLAYERS_NAMES_FOR_SCRIPTS_VERSION_2) {
		readDicts = file.readInt();
	}
	Int numNames = file.readInt();
	data.playerDictCount = readDicts ? numNames : 0;
	Int i;
	for (i=0; i<numNames; i++) {
		if (i>=MAX_PLAYER_COUNT) break;
		data.names[i] = file.readAsciiString();
		if (readDicts) {
			data.players[i] = file.readDict();
		}
	}
	DEBUG_ASSERTCRASH(file.atEndOfChunk(), ("Unexpected data left over."));
	return true;
}

/// a SkirmishScripts.scb's ScriptTeams, kept whole until its players are known
/// (prepareForMP_or_Skirmish)
static Bool ParseTeamsDataChunk(DataChunkInput &file, DataChunkInfo *info, void *userData)
{
	SkirmishScriptData &data = *static_cast<SkirmishScriptData *>(userData);
	while (!file.atEndOfChunk()) {
		Dict teamDict = file.readDict();
		data.teams.addTeam(&teamDict);
	}
	return true;
}

SidesInfo *SidesList::findSkirmishSideFor(const PlayerTemplate *pt, TeamsInfoRec **teams)
{
	SidesInfo *found = findSkirmishSideNamed(pt->getSide(), teams);
	/* A faction the map's skirmish scripts were never written for (the fork's own, Turkiye) takes the
		 scripts of the original faction it is built on. */
	if (found == NULL)
	{
		const AsciiString oldSide = ThePlayerTemplateStore->getOldFactionSide(pt->getBaseSide());
		if (!oldSide.isEmpty() && oldSide != pt->getSide())
			found = findSkirmishSideNamed(oldSide, teams);
	}
	return found;
}

SidesInfo *SidesList::findSkirmishSideNamed(const AsciiString& side, TeamsInfoRec **teams)
{
	for (size_t i = 0; i < m_standInSkirmishSides.size(); ++i)
	{
		const PlayerTemplate *spt = ThePlayerTemplateStore->findPlayerTemplate(NAMEKEY(m_standInSkirmishSides[i].getDict()->getAsciiString(TheKey_playerFaction)));
		if (spt && spt->getSide() == side)
		{
			if (teams)
				*teams = &m_standInSkirmishTeamrec;
			return &m_standInSkirmishSides[i];
		}
	}
	for (Int i = 0; i < m_numSkirmishSides; ++i)
	{
		const PlayerTemplate *spt = ThePlayerTemplateStore->findPlayerTemplate(NAMEKEY(m_skirmishSides[i].getDict()->getAsciiString(TheKey_playerFaction)));
		if (spt && spt->getSide() == side)
		{
			if (teams)
				*teams = &m_skirmishTeamrec;
			return &m_skirmishSides[i];
		}
	}
	return NULL;
}

/*static*/ Bool SidesList::isForkAIMapPath(const AsciiString& mapPath)
{
	AsciiString path = mapPath;
	// a loaded save plays its own copy of the map from the save folder; the map it was started on decides
	if (TheGameState && TheGameState->isInSaveDirectory(path))
		path = TheGameState->getPristineMapName();
	if (path.isEmpty())
		return false;

	// The generator's maps sit in the player's own Maps folder, but the game made them.  Told by the
	// leaf name alone ("rmg_v<version>_..."), the way the lobby and the replay carry it: isGeneratedMapPath
	// also checks a template's CRC against this machine's copy of it, a local file.
	const char *back = path.reverseFind('\\');
	const char *forward = path.reverseFind('/');
	const char *sep = (forward != NULL && (back == NULL || forward > back)) ? forward : back;
	AsciiString leaf = sep ? sep + 1 : path.str();
	leaf.toLower();
	Int version = 0, seed = 0, players = 0, cells = 0;
	if (sscanf(leaf.str(), "rmg_v%d_%d_%dp_%dc", &version, &seed, &players, &cells) == 4 &&
			version == RANDOM_MAP_GENERATOR_VERSION)
		return true;

	// The player's own Maps folder first: with no user data folder it would be "Maps" itself, the
	// game's, and nothing tells the two apart, so the game's wins as it does for the lobby.  Then the
	// game's folder and its archives.  Anything else (a save's copy with no pristine name) is not ours.
	const AsciiString userData = TheGlobalData->getPath_UserData();
	if (!userData.isEmpty())
	{
		AsciiString userMaps = userData;
		userMaps.concat("Maps\\");
		if (path.startsWithNoCase(userMaps.str()))
			return false;
	}
	return path.startsWithNoCase("maps\\") || path.startsWithNoCase("maps/");
}

// Cold War Crisis 469 ships the same USA and Russia skirmish programs inside its
// multiplayer maps. MultiplayerScripts.scb contains the victory rules only. Read
// the two programs together with their team definitions, never the donor's map
// objects, civilian scripts, terrain, or player slots.
Bool SidesList_takeColdWarScripts(SidesList &source, std::vector<SidesInfo> &players, TeamsInfoRec &teams)
{
	SidesInfo *usa = source.findSideInfo("SkirmishUSA");
	SidesInfo *russia = source.findSideInfo("SkirmishRussia");
	auto hasScripts = [](SidesInfo *side, const char *faction) {
		return side && side->getDict()->getAsciiString(TheKey_playerFaction) == faction &&
			side->getScriptList() && (side->getScriptList()->getScript() || side->getScriptList()->getScriptGroup());
	};
	if (!hasScripts(usa, "FactionUSA") || !hasScripts(russia, "FactionRussia"))
		return false;

	TeamsInfoRec selected;
	Int usaTeams = 0, russiaTeams = 0;
	for (Int i = 0; i < source.getNumTeams(); ++i) {
		const Dict *team = source.getTeamInfo(i)->getDict();
		const AsciiString owner = team->getAsciiString(TheKey_teamOwner);
		if (owner == "SkirmishUSA") ++usaTeams;
		else if (owner == "SkirmishRussia") ++russiaTeams;
		else continue;
		selected.addTeam(team);
	}
	// A default team alone cannot run either faction's production scripts.
	if (usaTeams < 2 || russiaTeams < 2) return false;

	players.reserve(2);
	for (SidesInfo *side : {usa, russia}) {
		players.emplace_back();
		players.back().init(side->getDict());
		players.back().setScriptList(side->getScriptList());
		side->setScriptList(NULL);
	}
	teams = selected;
	return true;
}

static Bool isGeneratedSkirmish()
{
	AsciiString map = TheGlobalData->m_mapName;
	if (TheGameState && TheGameState->isInSaveDirectory(map))
		map = TheGameState->getPristineMapName();
	return isGeneratedMapPath(map);
}

// Rise of the Reds 1.85 retains team hooks for CombatZone on all five
// factions. Generated maps have no such area. Leave only those optional
// hooks unbound when the mod supplies neither a script nor a script group.
// Keep the team's invasion alerts and targeting rules in their own slots.
Int SidesList_removeUnusedCombatZoneHooks(TeamsInfoRec &teams, ScriptList *const *lists, Int count)
{
	std::set<AsciiString> defined;
	auto remember = [&](Script *first) {
		for (Script *s = first; s; s = s->getNext()) defined.insert(s->getName());
	};
	for (Int i = 0; i < count; ++i) {
		if (!lists[i]) continue;
		remember(lists[i]->getScript());
		for (ScriptGroup *g = lists[i]->getScriptGroup(); g; g = g->getNext()) {
			defined.insert(g->getName());
			remember(g->getScript());
		}
	}
	Int removed = 0;
	const NameKeyType resumeKey = NAMEKEY("teamGenericScriptHook1");
	for (Int i = 0; i < teams.getNumTeams(); ++i) {
		Dict *team = teams.getTeamInfo(i)->getDict();
		Bool exists;
		const auto create = team->getAsciiString(TheKey_teamOnCreateScript, &exists);
		if (exists && (create.endsWith(" Guard Combat Zone") || create.endsWith(" Guard Combat Zone Sequence")) &&
			!defined.count(create)) {
			team->remove(TheKey_teamOnCreateScript);
			++removed;
		}
		const auto resume = team->getAsciiString(resumeKey, &exists);
		if (exists && resume.endsWith(" Guard Combat Zone Resume") && !defined.count(resume)) {
			team->remove(resumeKey);
			++removed;
		}
	}
	return removed;
}

static Bool loadColdWarScripts(std::vector<SidesInfo> &players, TeamsInfoRec &teams, std::string *sourcePath = NULL)
{
	// Both generated maps and ordinary skirmish maps such as Golden Oasis
	// need these factions when the map has no AI scripts of its own.
	const auto &mod = Mods::current();
	if (mod.family != Mods::ModFamily::ColdWarCrisis || mod.priority != Mods::FilePriority::Mod ||
		mod.contains("data/scripts/skirmishscripts.scb")) return false;

	for (const char *path : {"maps/mp_cold_war_day/mp_cold_war_day.map", "maps/mp_coastline_day/mp_coastline_day.map"}) {
		if (!mod.contains(path)) continue;
		CachedFileInputStream input;
		if (!input.open(path)) continue;
		SidesList source;
		DataChunkInput file(&input);
		file.registerParser("SidesList", AsciiString::TheEmptyString, parseSidesInto);
		if (file.parse(&source) && SidesList_takeColdWarScripts(source, players, teams)) {
			if (sourcePath) *sourcePath = path;
			DEBUG_LOG(("Skirmish: using Cold War Crisis USA and Russia scripts from %s (%d teams)\n",
				path, teams.getNumTeams()));
			return true;
		}
	}
	DEBUG_LOG(("Cold War Crisis: no complete USA and Russia skirmish scripts found in the installed maps.\n"));
	return false;
}

static Bool hasSkirmishScripts(SidesInfo *side)
{
	if (side->getDict()->getAsciiString(TheKey_playerFaction) == "FactionCivilian")
		return FALSE;
	ScriptList *scripts = side->getScriptList();
	return scripts && (scripts->getScript() || scripts->getScriptGroup());
}

const char *SkirmishScripts::path(bool enhanced)
{
	return enhanced ? "data\\Scripts\\SkirmishScriptsEnhanced.scb" : "data\\Scripts\\SkirmishScripts.scb";
}

static std::string scriptLeaf(const std::string &name)
{
	auto leaf = name.substr(name.find_last_of("/\\") + 1);
#ifdef _WIN32
	// The file index holds native narrow paths. The lobby renders UTF-8.
	const auto utf8 = std::filesystem::path(leaf).u8string();
	return std::string(utf8.begin(), utf8.end());
#else
	return leaf;
#endif
}

static std::string scriptProvider(const Mods::Mount &mod, const std::string &key)
{
	const auto loose = mod.loose.find(key);
	if (loose != mod.loose.end()) return scriptLeaf(loose->second);
	const auto archive = mod.members.find(key);
	if (archive != mod.members.end() && archive->second < mod.archives.size())
		return scriptLeaf(mod.archives[archive->second]);
	return {};
}

SkirmishScripts::Selection SkirmishScripts::select(const Mods::Mount &mod, bool mapScripts, bool enhanced)
{
	Selection result;
	if (mapScripts) {
		result.source = Source::Map;
		return result;
	}

	const std::string standard = Mods::key(path(false));
	const std::string selected = Mods::key(path(enhanced));
	result.file = scriptLeaf(path(enhanced));
	result.provider = scriptProvider(mod, selected);
	result.source = mod.contains(selected) ? Source::Mod : Source::Game;

	// A package pin can be satisfied by the archive index yet lose to the
	// player's file priority. Check the actual winner again after filtering.
	const auto required = mod.requiredProviders.find(standard);
	const auto winner = mod.sources.find(standard);
	const bool pinned = required != mod.requiredProviders.end();
	result.pinned = pinned;
	result.alternative = scriptProvider(mod, standard);
	if (pinned && (!mod.contains(standard) || winner == mod.sources.end() || winner->second != required->second)) {
		result.conflict = Conflict::WrongProvider;
		result.expectedPackage = required->second.substr(0, 12);
	} else if (enhanced && (pinned || (mod.contains(standard) && !mod.contains(selected)))) {
		// A legacy mod may ship its own standard script without a manifest.
		// Let the player decide whether to use it. Compatible enhanced scripts
		// supplied by the mod remain selectable.
		result.conflict = Conflict::Bypassed;
	}
	return result;
}

SkirmishScripts::Selection SkirmishScripts::preview(const AsciiString &map, bool enhanced)
{
	Selection unavailable;
	unavailable.source = Source::Unavailable;
	try {
		// Parse the selected map into an isolated sides list. Map names, player
		// counts and the presence of civilian scripts cannot establish precedence.
		CachedFileInputStream input;
		if (!input.open(map)) return unavailable;
		SidesList sides;
		DataChunkInput file(&input);
		file.registerParser("SidesList", AsciiString::TheEmptyString, parseSidesInto);
		if (!file.parse(&sides)) return unavailable;
		for (Int i = 0; i < sides.getNumSides(); ++i)
			if (hasSkirmishScripts(sides.getSideInfo(i)))
				return select(Mods::current(), true, enhanced);
		std::vector<SidesInfo> players;
		TeamsInfoRec teams;
		std::string source;
		if (loadColdWarScripts(players, teams, &source)) {
			auto result = select(Mods::current(), true, enhanced);
			result.provider = scriptLeaf(source);
			return result;
		}
		auto result = select(Mods::current(), false, enhanced);
		if (!TheFileSystem->doesFileExist(path(enhanced)) && result.conflict == Conflict::None)
			result.source = Source::Unavailable;
		return result;
	} catch (ErrorCode) {
		return unavailable;
	}
}

// The standard AI checks whether this player has lost both its builder and
// command center before starting the sell-off timer. Both tests must be in
// the same AND clause. Enemy references and names of shared teams are common.
static Bool checksStartingObjects(Script *first, const AsciiString &builder, const AsciiString &center)
{
	for (Script *s = first; s; s = s->getNext()) {
		for (OrCondition *clause = s->getOrCondition(); clause; clause = clause->getNextOrCondition()) {
			Bool hasBuilder = false, hasCenter = false;
			for (Condition *c = clause->getFirstAndCondition(); c; c = c->getNext()) {
				if (c->getConditionType() != Condition::PLAYER_HAS_OBJECT_COMPARISON || c->getNumParameters() != 4 ||
					c->getParameter(0)->getString() != THIS_PLAYER || c->getParameter(1)->getInt() != Parameter::LESS_EQUAL ||
					c->getParameter(2)->getInt() != 0) continue;
				const AsciiString &type = c->getParameter(3)->getString();
				if (type == builder) hasBuilder = true;
				if (type == center) hasCenter = true;
			}
			if (hasBuilder && hasCenter) return true;
		}
	}
	return false;
}

// Some exported SCBs reorder ScriptsPlayers independently of PlayerScriptsList.
// Accept only a complete, unique permutation. Keep the empty neutral slot and
// leave the sole remaining program for the civilian player.
Int SidesList_bindSkirmishScripts(ScriptList **lists, const AsciiString *names, const Dict *players, Int count)
{
	if (count < 4 || count > MAX_PLAYER_COUNT) return 0;
	ScriptList *ordered[MAX_PLAYER_COUNT] = {};
	Bool used[MAX_PLAYER_COUNT] = {};
	Int neutral = -1, civilian = -1;
	for (Int i = 0; i < count; ++i) {
		Bool exists;
		if (!lists[i] || players[i].getAsciiString(TheKey_playerName, &exists) != names[i] || !exists) return 0;
		const AsciiString faction = players[i].getAsciiString(TheKey_playerFaction, &exists);
		if (!exists) return 0;
		if (names[i].isEmpty() && faction.isEmpty()) {
			if (neutral >= 0 || lists[i]->getScript() || lists[i]->getScriptGroup()) return 0;
			neutral = i;
			ordered[i] = lists[i];
			used[i] = true;
		} else if (faction == "FactionCivilian") {
			if (civilian >= 0) return 0;
			civilian = i;
		}
	}
	if (neutral < 0 || civilian < 0) return 0;
	for (Int i = 0; i < count; ++i) {
		if (i == neutral || i == civilian) continue;
		const auto *pt = ThePlayerTemplateStore->findPlayerTemplate(NAMEKEY(players[i].getAsciiString(TheKey_playerFaction)));
		if (!pt || !pt->isPlayableSide() || !names[i].startsWith("Skirmish") ||
			pt->getSide() != names[i].str() + strlen("Skirmish")) return 0;
		const AsciiString builder = pt->getStartingUnit(0), center = pt->getStartingBuilding();
		if (builder.isEmpty() || center.isEmpty() || builder == center) return 0;
		for (Int j = 0; j < count; ++j) {
			Bool match = checksStartingObjects(lists[j]->getScript(), builder, center);
			for (ScriptGroup *g = lists[j]->getScriptGroup(); g && !match; g = g->getNext())
				match = checksStartingObjects(g->getScript(), builder, center);
			if (!match) continue;
			if (ordered[i] || used[j]) return 0;
			ordered[i] = lists[j];
			used[j] = true;
		}
		if (!ordered[i]) return 0;
	}
	for (Int i = 0; i < count; ++i)
		if (!used[i]) ordered[civilian] = lists[i];
	Int moved = 0;
	for (Int i = 0; i < count; ++i) {
		if (ordered[i] != lists[i]) ++moved;
		lists[i] = ordered[i];
	}
	return moved;
}

void SidesList::prepareForMP_or_Skirmish(void)
{
	m_forkAIMap = TheGameLogic->isMatchRuleEnabled(MATCH_RULE_ENHANCED_STRATEGIC_AI)
		&& (TheGameLogic->getMatchRulesVersion() >= 1 || isForkAIMapPath(TheGlobalData->m_mapName));
	m_skirmishTeamrec.clear();
	Int i;
	for (i = 0; i < getNumTeams(); i++)
	{
		Dict *tdict = getTeamInfo(i)->getDict();
		m_skirmishTeamrec.addTeam(tdict);
	}
	m_teamrec.clear();

	for (i = 0; i < MAX_PLAYER_COUNT; i++) {
		m_skirmishSides[i].clear();
	}
	m_numSkirmishSides = 0;

	for (i = 0; i < m_numSides; i++) 
	{
		m_skirmishSides[m_numSkirmishSides] = m_sides[i];
		m_numSkirmishSides++;
		if (m_sides[i].getDict()->getAsciiString(TheKey_playerFaction) == "FactionCivilian") {
			// Don't remove FactionCivilian.
			continue;
		}
		if (m_numSides == 1) break;	// can't remove the last side.
		removeSide(i);
		i--;
	}
	Bool gotScripts = false;
	for (i=0; i<m_numSkirmishSides; i++) {
		if (hasSkirmishScripts(&m_skirmishSides[i])) {
			gotScripts = true;
			break;
		}
	}
	m_skirmishScriptsFromMap = gotScripts;
	if (gotScripts)
		DEBUG_LOG(("Skirmish map brings its own scripts: fork AI off, map %s\n", TheGlobalData->m_mapName.str()));
	m_standInSkirmishSides.clear();
	m_standInSkirmishTeamrec.clear();
	if (!gotScripts && loadColdWarScripts(m_standInSkirmishSides, m_standInSkirmishTeamrec)) {
		m_skirmishScriptsFromMap = true;
		m_forkAIMap = false;
		return;
	}
	if (!gotScripts) {
		// The standard scripts include focused corrections to the original build and paradrop orders.
		// Enhanced AI is an explicit host rule. Authored map scripts take precedence over both files.
		const AsciiString path = SkirmishScripts::path(m_forkAIMap);
		const auto choice = SkirmishScripts::select(Mods::current(), false, m_forkAIMap);
		DEBUG_LOG(("Skirmish scripts: %s from %s\n", path.str(),
			choice.provider.empty() ? "game" : choice.provider.c_str()));
		if (!TheFileSystem->doesFileExist(path.str()))
		{
			DEBUG_LOG(("Required skirmish script file is missing: %s\n", path.str()));
			throw ERROR_CORRUPT_FILE_FORMAT;
		}
		DEBUG_LOG(("Skirmish map using standard scripts %s: fork AI %s, map %s\n", path.str(),
							 m_forkAIMap ? "on" : "off", TheGlobalData->m_mapName.str()));
		m_skirmishTeamrec.clear();
		CachedFileInputStream theInputStream;
		if (theInputStream.open(path)) { 
				ChunkInputStream *pStrm = &theInputStream;
				DataChunkInput file( pStrm );
				file.registerParser( AsciiString("PlayerScriptsList"), AsciiString::TheEmptyString, ScriptList::ParseScriptsDataChunk );
				file.registerParser( AsciiString("ScriptsPlayers"), AsciiString::TheEmptyString, ParsePlayersDataChunk );
				file.registerParser( AsciiString("ScriptTeams"), AsciiString::TheEmptyString, ParseTeamsDataChunk );
				SkirmishScriptData data;
				if (!file.parse(&data)) {
					DEBUG_LOG(("ERROR - Unable to read in skirmish scripts.\n"));
					return;
				}
				ScriptList *scripts[MAX_PLAYER_COUNT];
				Int count = ScriptList::getReadScripts(scripts);
				const auto &mod = Mods::current();
				if (!m_forkAIMap && choice.source == SkirmishScripts::Source::Mod && count == data.playerDictCount) {
					const Int moved = SidesList_bindSkirmishScripts(scripts, data.names, data.players, count);
					if (moved) DEBUG_LOG(("Skirmish: rebound %d script lists to their starting factions.\n", moved));
				}
				if (mod.family == Mods::ModFamily::RiseOfTheReds && mod.priority == Mods::FilePriority::Mod &&
					!m_forkAIMap && isGeneratedSkirmish() && !TheTerrainLogic->getTriggerAreaByName("CombatZone")) {
					const Int unused = SidesList_removeUnusedCombatZoneHooks(data.teams, scripts, count);
					DEBUG_LOG(("Skirmish: %d unused CombatZone hooks on generated Rise of the Reds map.\n", unused));
				}
				Int i;
				for (i=0; i<count; i++) {
					Int curSide = -1;
					Int j;
					for (j=0; j<m_numSkirmishSides; j++) {
 						AsciiString name = getSkirmishSideInfo(j)->getDict()->getAsciiString(TheKey_playerName);
						if (name == data.names[i]) {
							curSide = j;
							break;
						}
					}
					if (curSide == -1) {
						/* A map saved before a faction existed has no skirmish player for it: every retail map
							 lacks ShockWave's Armor, Special Weapons and Salvage generals.  Player::initFromDict then
							 found no scripts, made the seat human with no AI, and the base stood idle - and the
							 takeover click handed it to whoever clicked it.  The file's own player for that side
							 stands in, kept beside the map's, which nearly fill m_skirmishSides.
							 Both shipped .scb files name their players and carry no dict for them, so the faction
							 comes from the name, Skirmish<side>; without it a general on a base-game map such as
							 Scorched Earth fell through to the base side's scripts (findSkirmishSideFor), which ask
							 for ChinaPowerPlant and ChinaSupplyCenter, and its base never earned a credit. */
						const PlayerTemplate *pt = ThePlayerTemplateStore->findPlayerTemplate(NAMEKEY(data.players[i].getAsciiString(TheKey_playerFaction)));
						if (pt == NULL && data.names[i].startsWith("Skirmish")) {
							const AsciiString side = data.names[i].str() + strlen("Skirmish");
							for (Int t = 0; t < ThePlayerTemplateStore->getPlayerTemplateCount() && pt == NULL; ++t) {
								const PlayerTemplate *candidate = ThePlayerTemplateStore->getNthPlayerTemplate(t);
								if (candidate && candidate->isPlayableSide() && candidate->getSide() == side)
									pt = candidate;
							}
						}
						if (scripts[i] && pt && pt->isPlayableSide() && findSkirmishSideNamed(pt->getSide(), NULL) == NULL) {
							DEBUG_LOG(("Skirmish map has no player for %s, using %s from the standard scripts\n", pt->getSide().str(), data.names[i].str()));
							Dict standIn = data.players[i];
							standIn.setAsciiString(TheKey_playerName, data.names[i]);
							standIn.setAsciiString(TheKey_playerFaction, pt->getName());
							m_standInSkirmishSides.push_back(SidesInfo());
							m_standInSkirmishSides.back().init(&standIn);
							m_standInSkirmishSides.back().setScriptList(scripts[i]);
							scripts[i] = NULL;
						}
						if (scripts[i])
							scripts[i]->deleteInstance();
						continue;
					}

					ScriptList *pSL = getSkirmishSideInfo(curSide)->getScriptList();
					getSkirmishSideInfo(curSide)->setScriptList(scripts[i]);
					scripts[i] = NULL;
					if (pSL)
						pSL->deleteInstance();
					scripts[i] = NULL;
				}
				for (Int t = 0; t < data.teams.getNumTeams(); ++t) {
					const Dict *teamDict = data.teams.getTeamInfo(t)->getDict();
					const AsciiString owner = teamDict->getAsciiString(TheKey_teamOwner);
					if (findSkirmishSideInfo(owner)) {
						addSkirmishTeam(teamDict);
						continue;
					}
					for (size_t s = 0; s < m_standInSkirmishSides.size(); ++s) {
						if (m_standInSkirmishSides[s].getDict()->getAsciiString(TheKey_playerName) == owner) {
							m_standInSkirmishTeamrec.addTeam(teamDict);
							break;
						}
					}
				}
		}


	}
}


Bool SidesList::isPlayerDefaultTeam(TeamsInfo *t)
{
	// if our name is "teamfoo" and there is a player named "foo", we are a player-default team.
	AsciiString tname = t->getDict()->getAsciiString(TheKey_teamName);
	if (tname.startsWith("team"))
	{
		const char* rest = tname.str() + 4;
		for (int j = 0; j < m_numSides; j++)
		{
			AsciiString pname = m_sides[j].getDict()->getAsciiString(TheKey_playerName);
			if (strcmp(pname.str(), rest) == 0)
			{
				return true;
			}
		}
	}
	return false;
}

void SidesList::emptySides() 
{ 
	Int i;

	m_numSides = 0;
	m_numSkirmishSides = 0;
	for (i = 0; i < MAX_PLAYER_COUNT; i++) {
		m_sides[i].clear();
		m_skirmishSides[i].clear();
	}
	m_standInSkirmishSides.clear();
}

void SidesList::emptyTeams()
{
	m_teamrec.clear();
	m_skirmishTeamrec.clear();
	m_standInSkirmishTeamrec.clear();
}

void SidesList::addSide(const Dict* d)
{
	DEBUG_ASSERTCRASH(m_numSides < MAX_PLAYER_COUNT, ("too many players"));
	if (m_numSides < MAX_PLAYER_COUNT)
		m_sides[m_numSides++].init(d);
}

void SidesList::addTeam(const Dict* d)
{
	m_teamrec.addTeam(d);
}

void SidesList::addSkirmishTeam(const Dict* d)
{
	m_skirmishTeamrec.addTeam(d);
}

void SidesList::removeSide(Int i)
{
	if (i < 0 || i >= m_numSides || m_numSides <= 1)
		return;

	for ( ; i < m_numSides-1; i++)
		m_sides[i] = m_sides[i+1];

	for ( ; i < MAX_PLAYER_COUNT; i++)
		m_sides[i].clear();

	--m_numSides;
}

void SidesList::removeTeam(Int i)
{
	m_teamrec.removeTeam(i);
}

Bool SidesList::validateAllyEnemyList(const AsciiString& tname, AsciiString& allies)
{
		// owners/allies/enemies must be players.

	Bool modified = false;

	AsciiString str, newstr, token;
	
	str = allies;
	newstr.clear();
	while (str.nextToken(&token))
	{
		if (token == tname)
		{
			modified = true;
			continue;	// no allies/enemies with self
		}

		SidesInfo *si = findSideInfo(token);
		if (!si)
		{
			modified = true;
			continue;	// player not found.
		}

		if (!newstr.isEmpty())
			newstr.concat(" ");
		newstr.concat(token);
	}

	allies = newstr;
	return modified;
}

void SidesList::addPlayerByTemplate(AsciiString playerTemplateName)
{
	AsciiString playerName;
	UnicodeString playerDisplayName;
	Bool isHuman = false;

	if (playerTemplateName.isEmpty())
	{
		playerName.set("");	// magic code for "neutral"
		playerDisplayName = u"Neutral";
		isHuman = false;
	}
	else
	{
		playerName.set("Plyr");
		if (playerTemplateName.startsWith("Faction"))
		{
			playerName.concat(playerTemplateName.str() + 7);
		}
		else
		{
			playerName.concat(playerTemplateName);
		}
		playerDisplayName.translate(playerName);
		isHuman = true;
		// special-case "civilian"...
		if (playerName == "PlyrCivilian")
			isHuman = false;
	}

	Dict d;

	d.clear();
	d.setAsciiString(TheKey_playerName, playerName);	
	d.setBool(TheKey_playerIsHuman, isHuman);
	d.setUnicodeString(TheKey_playerDisplayName, playerDisplayName);
	d.setAsciiString(TheKey_playerFaction, playerTemplateName);
	d.setAsciiString(TheKey_playerAllies, AsciiString::TheEmptyString);
	d.setAsciiString(TheKey_playerEnemies, AsciiString::TheEmptyString);

	addSide(&d);

	AsciiString playerTeamName;
	playerTeamName.set("team");
	playerTeamName.concat(playerName);

	d.clear();
	d.setAsciiString(TheKey_teamName, playerTeamName);
	d.setAsciiString(TheKey_teamOwner, playerName);
	d.setBool(TheKey_teamIsSingleton, true);
	addTeam(&d);
}

Bool SidesList::validateSides()
{
	Bool modified = false;

	// ensure we have at least one player, and at least one neutral player.
	Int i;
	Int neutral = -1;
	Int num = getNumSides();
	for (i = 0; i < num; i++)
	{
		if (getSideInfo(i)->getDict()->getAsciiString(TheKey_playerName).isEmpty())
		{
			neutral = i;
			break;
		}
	}
	if (neutral == -1)
	{
		addPlayerByTemplate(AsciiString::TheEmptyString);
		modified = true;
	}

	// now ensure that every player has a proper "default team"
	for (i = 0; i < getNumSides(); i++) 
	{
		Dict *pdict = getSideInfo(i)->getDict();
		AsciiString pname = pdict->getAsciiString(TheKey_playerName);
		AsciiString tname("team");
		tname.concat(pname);
		TeamsInfo *ti = findTeamInfo(tname);
		if (ti)
		{
			// make sure the team owner points back to the player.
			if (ti->getDict()->getAsciiString(TheKey_teamOwner) != pname)
			{
				DEBUG_CRASH(("hmm, team owner mismatch (%s) (%s), this should not normally be possible",ti->getDict()->getAsciiString(TheKey_teamOwner).str(), pname.str()));
				ti->getDict()->setAsciiString(TheKey_teamOwner, pname);
				modified = true;
			}
			// default teams are always singletons.
			if (!ti->getDict()->getBool(TheKey_teamIsSingleton))
			{
				DEBUG_CRASH(("hmm, this should not normally be possible"));
				ti->getDict()->setBool(TheKey_teamIsSingleton, true);
				modified = true;
			}
		}
		else
		{
			// Skirmish setup moves every team to the templates. It keeps civilian
			// sides or, on maps without civilians, the last side (removeSide
			// cannot empty the list). Recreate their teams here in the original
			// order after the lobby, observer and neutral teams.
			Int templateIndex = -1;
			const Bool retained = findSkirmishSideInfo(pname, &templateIndex) &&
				(pdict->getAsciiString(TheKey_playerFaction) == "FactionCivilian" ||
				 (i == 0 && templateIndex == m_numSkirmishSides - 1));
			if (!retained)
				DEBUG_LOG(("*** default team for player %s missing (should not be possible), adding it...\n",tname.str()));
			Dict d;
			d.setAsciiString(TheKey_teamName, tname);
			d.setAsciiString(TheKey_teamOwner, pname);
			d.setBool(TheKey_teamIsSingleton, true);
			addTeam(&d);
			modified = true;
		}

		AsciiString allies = pdict->getAsciiString(TheKey_playerAllies);
		AsciiString enemies = pdict->getAsciiString(TheKey_playerEnemies);

		// ensure all teams have valid allies & enemies.
		// (note that owners can be teams or players, but allies/enemies can only be teams.)
		if (validateAllyEnemyList(pname, allies))
		{
			DEBUG_LOG(("bad allies...\n"));
			pdict->setAsciiString(TheKey_playerAllies, allies);
			modified = true;
		}

		if (validateAllyEnemyList(pname, enemies))
		{
			DEBUG_LOG(("bad enemies...\n"));
			pdict->setAsciiString(TheKey_playerEnemies, enemies);
			modified = true;
		}
	}

	// ensure there's no overlap between team names and player names.
	// (if there is, the player wins and the team is whacked.)
validate_team_names:
	for (i = 0; i < getNumTeams(); i++)
	{
		Dict *tdict = getTeamInfo(i)->getDict();
		AsciiString tname = tdict->getAsciiString(TheKey_teamName);
		if (findSideInfo(tname))
		{
			DEBUG_CRASH(("name %s is duplicate between player and team, removing...\n",tname.str()));
			removeTeam(i);
			modified = true;
			goto validate_team_names;
		}
	}

	for (i = 0; i < getNumTeams(); i++)
	{
		Dict *tdict = getTeamInfo(i)->getDict();
		AsciiString tname = tdict->getAsciiString(TheKey_teamName);
		AsciiString towner = tdict->getAsciiString(TheKey_teamOwner);
		SidesInfo* si = findSideInfo(towner);
		if (si == NULL || towner == tname)
		{
			DEBUG_LOG(("bad owner %s; reparenting to neutral...\n",towner.str()));
			tdict->setAsciiString(TheKey_teamOwner, AsciiString::TheEmptyString);
			modified = true;
		}
//		if (tdict->getType(NAMEKEY(AsciiString("teamAllies"))) != Dict::DICT_NONE)
//			tdict->remove(NAMEKEY(AsciiString("teamAllies")));
//		if (tdict->getType(NAMEKEY(AsciiString("teamEnemies"))) != Dict::DICT_NONE)
//			tdict->remove(NAMEKEY(AsciiString("teamEnemies")));

	}

	return modified;
}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void SidesList::crc( Xfer *xfer )
{

}  // end crc

// ------------------------------------------------------------------------------------------------
/** Xfer method 
	* Version Info:
	* 1: Initial version */
// ------------------------------------------------------------------------------------------------
void SidesList::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	// xfer num sides
	Int sideCount = getNumSides();
	xfer->xferInt( &sideCount );
	if( sideCount != getNumSides() )
	{

		DEBUG_CRASH(( "SidesList::xfer - The sides list size has changed, this was not supposed to happen, you must version this method and figure out how to translate between old and new versions now\n" ));
		throw SC_INVALID_DATA;

	}  // end if

	// side data
	ScriptList *scriptList;
	Bool scriptListPresent;
	for( Int i = 0; i < sideCount; ++i )
	{

		// xfer script list data that can change
		scriptList = getSideInfo( i )->getScriptList();
		scriptListPresent = scriptList ? TRUE : FALSE;
		xfer->xferBool( &scriptListPresent );
		if( (scriptList == NULL && scriptListPresent == TRUE) ||
				(scriptList != NULL && scriptListPresent == FALSE) )
		{

			DEBUG_CRASH(( "SidesList::xfer - script list missing/present mismatch\n" ));
			throw SC_INVALID_DATA;

		}  // end if
		if( scriptListPresent )
			xfer->xferSnapshot( scriptList );

	}  // end for i

}  // end xfer

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void SidesList::loadPostProcess( void )
{

}  // end loadPostProcess

/* ********* BuildListInfo class ****************************/
/**
 BuildListInfo - Constructor.
*/
BuildListInfo::BuildListInfo(void) :
m_nextBuildList(NULL),
m_renderObj(NULL),
m_shadowObj(NULL),
m_isInitiallyBuilt(false),
m_numRebuilds(0),
m_angle(0),
m_script(AsciiString::TheEmptyString),
m_health(100),
m_whiner(true),
m_unsellable(false),
m_repairable(true),
m_objectID(INVALID_ID),
m_objectTimestamp(0),
m_underConstruction(false),
m_isSupplyBuilding(false),
m_desiredGatherers(0),
m_currentGatherers(0),
m_automaticallyBuild(true),
m_priorityBuild(false),
m_buildingName(AsciiString::TheEmptyString)
{
	// Added by Sadullah Nader
	// these initialized values are necessary!!!
	m_location.zero();
	m_rallyPointOffset.x = 0.0f;
	m_rallyPointOffset.y = 0.0f;
	m_selected = FALSE;

	Int i;
	for (i=0; i<MAX_RESOURCE_GATHERERS; i++) 
	{
		m_resourceGatherers[i] = INVALID_ID;
	}
}


/**
 BuildListInfo - Destructor - note - if linked, deletes linked items.
*/
BuildListInfo::~BuildListInfo(void)
{
	if (m_nextBuildList) {
		BuildListInfo *cur = m_nextBuildList;
		BuildListInfo *next;
		while (cur) {
			next = cur->getNext();
			cur->setNextBuildList(NULL); // prevents recursion. 
			cur->deleteInstance();
			cur = next; 
		}
	}
}

void BuildListInfo::parseStructure(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
{
	const char* c = ini->getNextToken();
	AsciiString tTemplateName(c);

	static const FieldParse myFieldParse[] = 
		{
			{ "Name",				INI::parseAsciiString,		NULL, offsetof( BuildListInfo, m_buildingName	 ) },
			{ "Location",		INI::parseCoord2D,				NULL, offsetof( BuildListInfo, m_location ) },
      { "Rebuilds",		INI::parseInt,						NULL, offsetof( BuildListInfo, m_numRebuilds ) },
      { "Angle",			INI::parseAngleReal,			NULL, offsetof( BuildListInfo, m_angle ) },
      { "InitiallyBuilt",			INI::parseBool,		NULL, offsetof( BuildListInfo, m_isInitiallyBuilt ) },
      { "RallyPointOffset",			INI::parseCoord2D,		NULL, offsetof( BuildListInfo, m_rallyPointOffset ) },
      { "AutomaticallyBuild",			INI::parseBool,	NULL, offsetof( BuildListInfo, m_automaticallyBuild ) },
			{ NULL,							NULL,											NULL, 0 }  // keep this last
		};

	BuildListInfo *buildInfo = newInstance( BuildListInfo );
	buildInfo->setTemplateName(tTemplateName);
	ini->initFromINI(buildInfo, myFieldParse);
	((AISideBuildList*)instance)->addInfo(buildInfo);
}


/**
 BuildListInfo - Duplicate - note - if linked, duplicates linked items.
*/
BuildListInfo *BuildListInfo::duplicate(void)
{
	BuildListInfo *first = newInstance( BuildListInfo );
	*first = *this;
	first->m_nextBuildList = NULL;
	BuildListInfo *next = this->m_nextBuildList;
	BuildListInfo *cur = first;
	while (next) {
		BuildListInfo *link = newInstance( BuildListInfo );
		*link = *next;
		link->m_nextBuildList = NULL;
		cur->m_nextBuildList = link;
		cur = link;
		next = next->m_nextBuildList;
	}
	return first;
}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void BuildListInfo::crc( Xfer *xfer )
{

}  // end crc

// ------------------------------------------------------------------------------------------------
/** Xfer method
	* Version Info:
	* 1: Initial version */
// ------------------------------------------------------------------------------------------------
void BuildListInfo::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 2;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	xfer->xferAsciiString( &m_buildingName );
	xfer->xferAsciiString( &m_templateName );
	xfer->xferCoord3D( &m_location );
	xfer->xferCoord2D( &m_rallyPointOffset );
	xfer->xferReal( &m_angle );
	xfer->xferBool( &m_isInitiallyBuilt );
	xfer->xferUnsignedInt( &m_numRebuilds );
	xfer->xferAsciiString( &m_script );
	xfer->xferInt( &m_health );
	xfer->xferBool( &m_whiner );
	xfer->xferBool( &m_unsellable );
	xfer->xferBool( &m_repairable );
	xfer->xferBool( &m_automaticallyBuild );
	// m_renderObj we don't need to xfer this, its for the editor only
	// m_shadowObj we don't need to xfer this, its for the editor only
	// m_selected we don't need to xfer this, its for the editor only
	xfer->xferObjectID( &m_objectID );
	xfer->xferUnsignedInt( &m_objectTimestamp );
	xfer->xferBool( &m_underConstruction );
	xfer->xferUser( m_resourceGatherers, sizeof( ObjectID ) * MAX_RESOURCE_GATHERERS );
	xfer->xferBool( &m_isSupplyBuilding );
	xfer->xferInt( &m_desiredGatherers );
	xfer->xferBool( &m_priorityBuild );
	if (version>=2) {
		xfer->xferInt(&m_currentGatherers);
	}

}  // end xfer

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void BuildListInfo::loadPostProcess( void )
{

}  // end loadPostProcess

/* ********* TeamsInfoRec class ****************************/
TeamsInfoRec::TeamsInfoRec() : 
	m_numTeams(0), m_numTeamsAllocated(0), m_teams(NULL)
{
}

TeamsInfoRec::TeamsInfoRec(const TeamsInfoRec& thatref) : 
	m_numTeams(0), m_numTeamsAllocated(0), m_teams(NULL)
{
	*this = thatref;
}

TeamsInfoRec::~TeamsInfoRec() 
{
	clear();
}

// ug, I hate having to overload stuff, but this makes it a lot easier to make copies safely
TeamsInfoRec& TeamsInfoRec::operator=(const TeamsInfoRec& thatref)
{
	const TeamsInfoRec* that = &thatref;
	if (this != that)
	{
		this->clear();
		for (int i = 0; i < that->m_numTeams; i++) 
		{
			this->addTeam(that->m_teams[i].getDict());
		}
	}
	return *this;
}

void TeamsInfoRec::clear() 
{ 
	Int i;

	for (i = 0; i < m_numTeamsAllocated; i++) 
		m_teams[i].clear(); 

	m_numTeams = 0; 
	m_numTeamsAllocated = 0;
	delete [] m_teams;
	m_teams = NULL;
}

TeamsInfo *TeamsInfoRec::findTeamInfo(AsciiString name, Int* index /*= NULL*/)
{
	for (int i = 0; i < m_numTeams; i++) 
	{
		if (m_teams[i].getDict()->getAsciiString(TheKey_teamName) == name)
		{
			if (index)
				*index = i;
			return &m_teams[i];
		}
	}
	return NULL;
}

void TeamsInfoRec::addTeam(const Dict* d)
{
	enum
	{
		TEAM_ALLOC_CHUNK = 8	///< how many teams to alloc at a time
	};

	DEBUG_ASSERTCRASH(m_numTeams < 2048, ("%d teams have been allocated (so far). This seems excessive.", m_numTeams ));
	if (m_numTeams >= m_numTeamsAllocated)
	{
	// pool[]ify
		TeamsInfo* nti = NEW TeamsInfo[m_numTeamsAllocated + TEAM_ALLOC_CHUNK];	// throws on failure
		
		Int i;

		for (i = 0; i < m_numTeams; i++)
			nti[i] = m_teams[i];

		for ( ; i < m_numTeamsAllocated + TEAM_ALLOC_CHUNK; i++) 
			nti[i].clear(); 
		
		delete [] m_teams;

		m_teams = nti;
		m_numTeamsAllocated += TEAM_ALLOC_CHUNK;
	}

	m_teams[m_numTeams++].init(d);
}

void TeamsInfoRec::removeTeam(Int i)
{
	if (i < 0 || i >= m_numTeams || m_numTeams <= 1)
		return;

	for ( ; i < m_numTeams-1; i++)
		m_teams[i] = m_teams[i+1];

	for ( ; i < m_numTeamsAllocated; i++)
		m_teams[i].clear();

	--m_numTeams;
}
