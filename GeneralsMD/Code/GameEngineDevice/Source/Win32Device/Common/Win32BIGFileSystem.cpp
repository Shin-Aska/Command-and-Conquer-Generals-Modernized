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

//////// Win32BIGFileSystem.h ///////////////////////////
// Bryan Cleveland, August 2002
/////////////////////////////////////////////////////////////

// Built off Windows too (C1 (f)): nothing below is Win32 but ntohl and one message box, so macOS and
// Linux mount archives with this same code rather than a copy whose load order could drift.
#if defined(_WIN32)
#if defined(_WIN32) && defined(ZH_RENDERER_SDL_VULKAN)
#include <filesystem>
#endif
#include <winsock2.h>
#include "winsteam.h"
#include <windows.h>	// MessageBox, for the one thing a player has to be told before the menu
#else
#include "posixpath.h"
#include <arpa/inet.h>	// ntohl
#include "Common/MessageBoxFlags.h"
#endif
#include "Common/AudioAffect.h"
#include "Common/ModManager.h"
#include "Common/ModProfile.h"
#include "Common/ArchiveFile.h"
#include "Common/ArchiveFileSystem.h"
#include "Common/file.h"
#include "Common/GameAudio.h"
#include "Common/GameMemory.h"
#include "Common/LocalFileSystem.h"
#include "Win32Device/Common/Win32BIGFile.h"
#include "Win32Device/Common/Win32BIGFileSystem.h"
#include "Common/Registry.h"
#include "Common/EarlyOptions.h"
#include "Common/EarlyCommandLine.h"
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>
#include <string>
#include <vector>

#ifdef _INTERNAL
// for occasional debugging...
//#pragma optimize("", off)
//#pragma MESSAGE("************************************** WARNING, optimization disabled for debugging purposes")
#endif

static const char *BIGFileIdentifier = "BIGF";

// What makes a folder the base game's.  Textures.big is where the shell map's ground comes from,
// and an uninstalled copy takes it away while leaving its registry key behind.
static const char *const BASE_GAME_ARCHIVE = "Textures.big";

#if !defined(_WIN32)
// Keep the POSIX search in sync with PosixInstallRoot.cpp.
static const char *const BASE_GAME_DIRECTORIES[] = {
	"ZH_Generals\\",
	"..\\Command & Conquer Generals\\",
	"..\\Command and Conquer Generals\\",
	"..\\Command & Conquer(tm) Generals\\",
};

// The folder inside the First Decade's registered root that holds the base game.
static const char FIRST_DECADE_GENERALS_FOLDER[] = "Command & Conquer(tm) Generals\\";
#endif

static Bool holdsBaseGameArchives(const char *directory)
{
	AsciiString archive = directory;
	archive.concat(BASE_GAME_ARCHIVE);
	return TheLocalFileSystem->doesFileExist(archive.str());
}

// The game starts without the base archives and then looks and sounds broken: magenta ground and
// water, "Missing Audio File" for half the sound effects, no music and no tree models.  None of
// that names its own cause, and a player staring at a pink main menu has nothing to go on, so it is
// said here - before the menu, in the one place that knows.
static void reportMissingBaseGame(void)
{
	DEBUG_LOG(("Win32BIGFileSystem::init - no base game archives anywhere; most of the art and audio will be missing.\n"));
	// An unattended run (-headless or ZH_UNATTENDED) has nobody to press OK: a box here held a CI run for 38
	// minutes (W-ARM64), and a run without the base game's art could not have told anyone anything anyway.
	// The reason on stderr, and out.
	if (isUnattendedProcess())
	{
		fprintf(stderr, "generals: none of the base game's .big files could be found (Textures.big in the "
			"registered Generals folder, ZH_Generals or a sibling Command & Conquer Generals folder); an "
			"unattended run stops here rather than wait on a message box\n");
		fflush(stderr);
		_exit(2);
	}
#if defined(_WIN32)
	::MessageBox(NULL,
		"Zero Hour shares most of its artwork, sound effects and music with Command & Conquer Generals, "
		"and none of the base game's .big files could be found.\n\n"
		"Start Generals Modernized with -chooseData and select the folders for both games.",
		"Generals Modernized",
		MB_OK | MB_ICONWARNING | MB_TASKMODAL);
#else
	MessageBoxWrapper(
		"Zero Hour shares most of its artwork, sound effects and music with Command & Conquer Generals, "
		"and none of the base game's .big files could be found.\n\n"
		"Install Generals, or copy its .big files into a folder named ZH_Generals beside the game.",
		"Generals Modernized",
		MSGBOX_OK | MSGBOX_ICONWARNING | MSGBOX_TASKMODAL);
#endif
}

Win32BIGFileSystem::Win32BIGFileSystem() : ArchiveFileSystem() {
}

Win32BIGFileSystem::~Win32BIGFileSystem() {
}

// The base game's copy of a Zero Hour archive, lying beside the exe: X.big where XZH.big is there
// too. A merged Deluxe or repack folder, or a stray copy, puts them side by side, and the plain pass
// is first-wins alphabetically, so INI.big beat INIZH.big and the game stopped on the base game's
// GameData.ini ("UserDataLeafName", 32 v4.0.0 reports). Such an archive goes in after the Zero Hour
// ones without overwrite, as the base game's folder does. Music.big is Zero Hour's own name too, and a
// correct install has no other pair, so nothing changes for it.
static std::vector<AsciiString> theBaseGameTwins;

static Bool isBaseGameTwin(const AsciiString &path)
{
	const char *name = strrchr(path.str(), '\\');
	name = (name != NULL) ? name + 1 : path.str();
	const size_t length = strlen(name);
	if (length < 4 || strcasecmp(name + length - 4, ".big") != 0 || strcasecmp(name, "Music.big") == 0) {
		return FALSE;
	}
	if (length >= 6 && strncasecmp(name + length - 6, "ZH", 2) == 0) {
		return FALSE;
	}
	std::string twin(path.str(), path.getLength() - 4);
	twin += "ZH.big";
	return TheLocalFileSystem->doesFileExist(twin.c_str());
}

void Win32BIGFileSystem::init() {
	DEBUG_ASSERTCRASH(TheLocalFileSystem != NULL, ("TheLocalFileSystem must be initialized before TheArchiveFileSystem."));
	if (TheLocalFileSystem == NULL) {
		return;
	}

	// Legacy world-art flags never mount Reforged packs in either graphics mode.
	m_hdPackSelection = HDPacks::None;

	//
	// The exe's own directory and no further down.  This used to walk every subdirectory under it,
	// which had two consequences.  A stray archive - one extracted into Data\INI, say - joined the
	// set without anyone asking, and since the INI CRC covers the INI files as resolved, that is a
	// silent "join denied, different INI set" for everyone who has not got the same stray file.  And
	// ZH_Generals\*.big, which the explicit pass below loads on purpose and in a particular order,
	// was found and parsed by this pass as well: fifteen archives opened twice at every start.
	//
#if defined(_WIN32)
	if (!WinSteam::zeroHourRoot().empty())
		DEBUG_LOG(("Win32BIGFileSystem::init - reading Zero Hour data from '%s'\n", WinSteam::zeroHourRoot().c_str()));
#endif
	loadBigFilesFromDirectory("", "*.big", FALSE, FALSE);

	// loadIntoDirectoryTree keeps the FIRST archive that claims a path and the plain
	// *.big pass above enumerates case-insensitively alphabetically, so INIZH.big claims
	// Data\INI\... before PatchINI.big is even looked at and the 1.04 patch content is
	// unreachable.  Re-load the patch archives with overwrite so they win, like retail.
	loadBigFilesFromDirectory("", "Patch*.big", TRUE, FALSE);

	// The base game's twins of Zero Hour archives that sat beside the exe, under Zero Hour's (isBaseGameTwin).
	for (size_t i = 0; i < theBaseGameTwins.size(); ++i) {
		ArchiveFile *twin = openArchiveFile(theBaseGameTwins[i].str());
		if (twin != NULL) {
			loadIntoDirectoryTree(twin, theBaseGameTwins[i], FALSE);
			m_archiveFileMap[theBaseGameTwins[i]] = twin;
		}
	}
	theBaseGameTwins.clear();

    // A merged installation already supplied both games in the first pass.
    if (!holdsBaseGameArchives(""))
    {
      AsciiString installPath;
#if defined(_WIN32)
      // WinMain selected a pair. An independent registry lookup here used to
      // load a retail base game underneath a Steam Zero Hour installation.
      installPath = WinSteam::generalsRoot().c_str();
#else
      // A one-launch choice must not inherit a different installation's saved base.
      installPath = PosixPath_Generals_Root().c_str();
      if (installPath.isEmpty())
        GetStringFromGeneralsRegistry("", "InstallPath", installPath );
      if (!installPath.isEmpty() && !installPath.endsWith("\\"))
      {
        installPath.concat("\\");
      }
      if (!installPath.isEmpty() && !holdsBaseGameArchives(installPath.str()))
      {
        AsciiString firstDecade = installPath;
        firstDecade.concat(FIRST_DECADE_GENERALS_FOLDER);
        if (holdsBaseGameArchives(firstDecade.str()))
        {
          installPath = firstDecade;
        }
      }
      // An uninstalled retail or First Decade copy leaves its key behind, and trusting it loaded
      // no base archive at all: the water and the ground came up magenta and black on the shell map.
      if (installPath.isEmpty() || !holdsBaseGameArchives(installPath.str()))
      {
        DEBUG_LOG(("Win32BIGFileSystem::init - no base game archives in the registered folder '%s'\n", installPath.str()));
        installPath.clear();
        for (Int i = 0; i < (Int)ARRAY_SIZE(BASE_GAME_DIRECTORIES) && installPath.isEmpty(); i++)
        {
          if (holdsBaseGameArchives(BASE_GAME_DIRECTORIES[i]))
          {
            installPath = BASE_GAME_DIRECTORIES[i];
          }
        }
      }
#endif
      if (installPath.isEmpty())
      {
        reportMissingBaseGame();
      }
      else
      {
        // Loaded second on purpose: loadIntoDirectoryTree does not overwrite, so the
        // Zero Hour bigs already in the tree win over the base game's copies.
        DEBUG_LOG(("Win32BIGFileSystem::init - loading the base game's archives from '%s'\n", installPath.str()));
        loadBigFilesFromDirectory(installPath, "*.big");
        m_baseGameDirectory = installPath;
      }
    }

	// A texture EA ships comes from EA's archive: the plain pass is first-wins alphabetically, so a
	// stray "!skins.big" beside the exe used to claim every unit texture it carried over TexturesZH.big.
	// Before the Reforged art, which may still go over them.
	keepRetailTextures();

    // ... except where that costs resolution: a number of the base game's textures were shipped
    // downscaled in TexturesZH.big, and load order alone made those the ones the game uses.
    prioritizeLargerFiles(TGA_DIR_PATH, "TexturesZH.big", "Textures.big");


	if (Mods::active()) {
		// The archive tree still contains only game data here. FileSystem's
		// normal lookup already sees the mod and would match its own files.
		const auto &mod = Mods::current();
		const size_t before = mod.members.size() + mod.loose.size();
		Mods::resolveFilePriority([this](const char *path) {
			// W3D tries DDS before TGA, including for localized UI artwork.
			// A mod DDS must not displace a game TGA under game priority.
			return doesFileExist(path) || isRetailTexture(path) || TheLocalFileSystem->doesFileExist(path);
		});
		DEBUG_LOG(("MOD PRIORITY %s, skipped %u conflicting mod entries\n",
			mod.priority == Mods::FilePriority::Game ? "game" : "mod",
			unsigned(before - mod.members.size() - mod.loose.size())));
		// Overlay in reverse order: the lexically first archive wins conflicts.
		const auto &archives = mod.archives;
		for (auto it = archives.rbegin(); it != archives.rend(); ++it) {
			ArchiveFile *archive = openArchiveFile(it->c_str());
			if (!archive) throw std::runtime_error("Cannot mount mod archive " + *it);
			mountOverRetail(archive, AsciiString(it->c_str()));
		}
	} else if (getEarlyHDPortraitsEnabled()) {
		// The shipped portraits are opt-in at startup and never found by a root/wildcard scan.
		// Their members are private texture resources, not another gameplay/INI overlay.
		std::vector<std::string> candidates;
#if defined(_WIN32)
		char executable[MAX_PATH * 2];
		const DWORD length = GetModuleFileNameA(NULL, executable, sizeof(executable));
		if (length && length < sizeof(executable)) {
			char *slash = strrchr(executable, '\\');
			if (slash) {
				*slash = '\0';
				candidates.push_back(std::string(executable) + "\\Portraits\\modernizedimageportraits.big");
			}
		}
#else
		for (const std::string &overlay : PosixPath_Overlays())
			candidates.push_back(overlay + "/Portraits/modernizedimageportraits.big");
#endif
		for (const std::string &candidate : candidates) {
			if (!TheLocalFileSystem->doesFileExist(candidate.c_str())) continue;
			ArchiveFile *archive = openArchiveFile(candidate.c_str());
			if (!archive) continue;
			mountHDPortraitArchive(archive, AsciiString(candidate.c_str()));
			DEBUG_LOG(("HDPortraits: private archive %s\n", candidate.c_str()));
			break;
		}
	}
}

void Win32BIGFileSystem::reset() {
}

void Win32BIGFileSystem::update() {
}

void Win32BIGFileSystem::postProcessLoad() {
}

ArchiveFile * Win32BIGFileSystem::openArchiveFile(const Char *filename) {
	// Reject before the local filesystem opens/parses content, including direct archive opens.
	if (!isArchiveAllowed(AsciiString(filename))) return NULL;
	File *fp = TheLocalFileSystem->openFile(filename, File::READ | File::BINARY);
	AsciiString archiveFileName;
	archiveFileName = filename;
	archiveFileName.toLower();
	UnsignedInt archiveFileSize = 0;
	Int numLittleFiles = 0;

	DEBUG_LOG(("Win32BIGFileSystem::openArchiveFile - opening BIG file %s\n", filename));

	if (fp == NULL) {
		DEBUG_CRASH(("Could not open archive file %s for parsing", filename));
		return NULL;
	}

	AsciiString asciibuf;
	char buffer[_MAX_PATH];
	fp->read(buffer, 4); // read the "BIG" at the beginning of the file.
	buffer[4] = 0;
	// BIGR uses the same directory and offsets as BIGF. Only accept it
	// for an archive from the validated, active mod, never a retail scan.
	const auto &mounted = Mods::current().archives;
	const bool modArchive = Mods::active() && std::find(mounted.begin(), mounted.end(), filename) != mounted.end();
	if (strcmp(buffer, BIGFileIdentifier) != 0 && !(modArchive && strcmp(buffer, "BIGR") == 0)) {
#if defined(_WIN32)
		DEBUG_CRASH(("Error reading BIG file identifier in file %s", filename));
#else
		// Quietly, and once for each such file: macOS leaves a "._" AppleDouble companion beside every
		// file it copies onto exFAT or FAT, and "*.big" finds them, so an install that came off such a
		// volume has twenty of these.  They are not archives and nothing is lost by leaving them out
		// (C1, PR (f)).
		DEBUG_LOG(("Win32BIGFileSystem::openArchiveFile - %s is not a BIG archive (no BIGF), left out\n", filename));
#endif
		fp->close();
		fp = NULL;
		return NULL;
	}

	// Allocated after the checks above, not before them: both of those returns used to walk away
	// from a Win32BIGFile that had just been made. A directory of files that are not archives
	// leaked one per file.
	ArchiveFile *archiveFile = NEW Win32BIGFile;

	// read in the file size.
	fp->read(&archiveFileSize, 4);

	DEBUG_LOG(("Win32BIGFileSystem::openArchiveFile - size of archive file is %u bytes\n", archiveFileSize));

//	char t;

	// read in the number of files contained in this BIG file.
	// change the order of the bytes cause the file size is in reverse byte order for some reason.
	fp->read(&numLittleFiles, 4);
	numLittleFiles = ntohl(numLittleFiles);

	DEBUG_LOG(("Win32BIGFileSystem::openArchiveFile - %d are contained in archive\n", numLittleFiles));

	// A directory entry is at least nine bytes (offset, size, a one-letter name's terminator). A
	// count that cannot fit is a broken download: one INIZH.big claimed 503382016 files, and the
	// listing below then read garbage names past its buffer until the stack guard killed the game.
	const Int64 fileSize = fp->size64();
	if (numLittleFiles < 0 || fileSize < 0x10 || numLittleFiles > (fileSize - 0x10) / 9) {
		DEBUG_LOG(("Win32BIGFileSystem::openArchiveFile - %s is damaged: %d files claimed in %lld bytes, left out\n",
			filename, numLittleFiles, (long long)fileSize));
		delete archiveFile;
		fp->close();
		return NULL;
	}
//	for (Int i = 0; i < 2; ++i) {
//		t = buffer[i];
//		buffer[i] = buffer[(4-i)-1];
//		buffer[(4-i)-1] = t;
//	}

	// seek to the beginning of the directory listing.
	fp->seek(0x10, File::START);
	// read in each directory listing.
	ArchivedFileInfo *fileInfo = NEW ArchivedFileInfo;

	for (Int i = 0; i < numLittleFiles; ++i) {
		UnsignedInt filesize = 0;
		UnsignedInt fileOffset = 0;
		fp->read(&fileOffset, 4);
		fp->read(&filesize, 4);

		filesize = ntohl(filesize);
		fileOffset = ntohl(fileOffset);

		fileInfo->m_archiveFilename = archiveFileName;
		fileInfo->m_offset = fileOffset;
		fileInfo->m_size = filesize;
		
		// read in the path name of the file.
		Int pathIndex = -1;
		do {
			++pathIndex;
			if (pathIndex >= _MAX_PATH - 1 || fp->read(buffer + pathIndex, 1) != 1) {
				// a name longer than any path, or the file ending inside one: the same broken download
				DEBUG_LOG(("Win32BIGFileSystem::openArchiveFile - %s is damaged at entry %d, left out\n", filename, i));
				delete fileInfo;
				delete archiveFile;
				fp->close();
				return NULL;
			}
		} while (buffer[pathIndex] != 0);

		// Directory scans enumerate individual archives. Apply the validated
		// mount here so scans and direct opens see the same set of mod files.
		const Char *member = modArchive ? Mods::bigMemberPath(filename, buffer) : buffer;
		if (modArchive) {
			const auto path = Mods::key(member);
			const auto &mod = Mods::current();
			const auto winner = mod.members.find(path);
			if (winner == mod.members.end() || mod.loose.count(path) || winner->second >= mod.archives.size() ||
				mod.archives[winner->second] != filename) continue;
		}

		Int filenameIndex = pathIndex;
		// the index test first: a name with no separator used to read buffer[-1] before the test stopped it
		while ((filenameIndex >= 0) && (buffer[filenameIndex] != '\\') && (buffer[filenameIndex] != '/')) {
			--filenameIndex;
		}

		fileInfo->m_filename = (char *)(buffer + filenameIndex + 1);
		fileInfo->m_filename.toLower();
		buffer[filenameIndex + 1] = 0;

		AsciiString path;
		path = member;

		AsciiString debugpath;
		debugpath = path;
		debugpath.concat(fileInfo->m_filename);
//		DEBUG_LOG(("Win32BIGFileSystem::openArchiveFile - adding file %s to archive file %s, file number %d\n", debugpath.str(), fileInfo->m_archiveFilename.str(), i));

		archiveFile->addFile(path, fileInfo);
	}

	archiveFile->attachFile(fp);

	delete fileInfo;
	fileInfo = NULL;

	// leave fp open as the archive file will be using it.

	return archiveFile;
}

void Win32BIGFileSystem::closeArchiveFile(const Char *filename) {
	// Need to close the specified big file
	ArchiveFileMap::iterator it =  m_archiveFileMap.find(filename);
	if (it == m_archiveFileMap.end()) {
		return;
	}

	if (strcasecmp(filename, MUSIC_BIG) == 0) {
		// Stop the current audio
		TheAudio->stopAudio(AudioAffect_Music);

		// No need to turn off other audio, as the lookups will just fail.
	}
	DEBUG_ASSERTCRASH(strcasecmp(filename, MUSIC_BIG) == 0 || isHDPortraitArchive(AsciiString(filename)), ("Attempting to close Archive file '%s', need to add code to handle its shutdown correctly.", filename));

	// may need to do some other processing here first.
	
	if (it->second == m_hdPortraitArchive) m_hdPortraitArchive = NULL;
	delete (it->second);
	m_archiveFileMap.erase(it);
}

void Win32BIGFileSystem::closeAllArchiveFiles() {
}

void Win32BIGFileSystem::closeAllFiles() {
}

Bool Win32BIGFileSystem::loadBigFilesFromDirectory(AsciiString dir, AsciiString fileMask, Bool overwrite, Bool searchSubdirectories) {

	FilenameList filenameList;
	TheLocalFileSystem->getFileListInDirectory(dir, AsciiString(""), fileMask, filenameList, searchSubdirectories);

	Bool actuallyAdded = FALSE;
	FilenameListIter it = filenameList.begin();
	while (it != filenameList.end()) {
		if (isHDPortraitArchive(*it)) { ++it; continue; }
		if (HDPacks::isArtArchive((*it).str())) { ++it; continue; }

		if (dir.isEmpty() && isBaseGameTwin(*it)) {
			if (std::find(theBaseGameTwins.begin(), theBaseGameTwins.end(), *it) == theBaseGameTwins.end()) {
				DEBUG_LOG(("Win32BIGFileSystem::loadBigFilesFromDirectory - %s is the base game's, goes in after Zero Hour's.\n", (*it).str()));
				theBaseGameTwins.push_back(*it);
			}
			it++;
			continue;
		}

		ArchiveFile *archiveFile = openArchiveFile((*it).str());

		if (archiveFile != NULL) {
			DEBUG_LOG(("Win32BIGFileSystem::loadBigFilesFromDirectory - loading %s into the directory tree.\n", (*it).str()));
			loadIntoDirectoryTree(archiveFile, *it, overwrite);
			m_archiveFileMap[(*it)] = archiveFile;
			DEBUG_LOG(("Win32BIGFileSystem::loadBigFilesFromDirectory - %s inserted into the archive file map.\n", (*it).str()));
			actuallyAdded = TRUE;
		}

		it++;
	}

	return actuallyAdded;
}
