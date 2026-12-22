/*
**	Copyright 2026 İlyas Akın
**	Additional terms under GNU GPL section 7 apply: see LICENSE.md.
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

// PosixInstallRoot.cpp: see PosixInstallRoot.h.  No engine state and no SDL: its own small library
// (installroot), so test_install_root links it alone.

#include "PosixDevice/Common/PosixInstallRoot.h"

#include <algorithm>
#include <glob.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "Common/EarlyOptions.h"	// findEarlyOptionValueIn: Registry.ini's reader
#include "posixpath.h"
#include "zhio.h"

namespace {

// The archive each game's folder is known by (Win32BIGFileSystem's BASE_GAME_ARCHIVE is Textures.big).
const char ZERO_HOUR_ARCHIVE[] = "INIZH.big";
const char BASE_GAME_ARCHIVE[] = "Textures.big";

// Win32BIGFileSystem::init's places for the base game, relative to the Zero Hour folder.
const char *const BASE_GAME_FOLDERS[] = { "", "ZH_Generals", "../Command & Conquer Generals",
	"../Command and Conquer Generals", "../Command & Conquer(tm) Generals" };		// the second: Steam's
const char FIRST_DECADE_GENERALS_FOLDER[] = "Command & Conquer(tm) Generals";

// The Zero Hour folder's names on the installs players have (retail, First Decade, Steam, EA App).
const char *const ZERO_HOUR_FOLDER_NAMES[] = {
	"Command & Conquer Generals Zero Hour",
	"Command and Conquer Generals Zero Hour",
	"Command & Conquer Generals - Zero Hour",
	"Command & Conquer(tm) Generals Zero Hour",
	"Zero Hour" };

bool isFolder( const std::string &path )
{
	struct stat status;
	return !path.empty() && stat( path.c_str(), &status ) == 0 && S_ISDIR( status.st_mode );
}

std::string join( const std::string &folder, const std::string &name )
{
	if (name.empty())
		return folder;
	return folder.empty() || folder[folder.size() - 1] == '/' ? folder + name : folder + "/" + name;
}

// A file directly in `folder`, in any case: zh_access resolves each component without regard to case
bool holds( const std::string &folder, const char *name )
{
	return zh_access( join( folder, name ).c_str(), F_OK ) == 0;
}

std::string realOf( const std::string &path )
{
	char real[ PATH_MAX ];
	return realpath( path.c_str(), real ) != NULL ? std::string( real ) : std::string();
}

bool isInside( const std::string &path, const std::string &folder )
{
	return !folder.empty() && (path == folder || (path.size() > folder.size() && path.compare( 0, folder.size(), folder ) == 0
		&& path[folder.size()] == '/'));
}

bool readRegistryValue( const std::string &file, const char *key, std::string &value )
{
	if (file.empty())
		return false;
	FILE *fp = zh_fopen( file.c_str(), "r" );
	if (fp == NULL)
		return false;
	char buffer[ 1024 ];
	const bool found = findEarlyOptionValueIn( fp, key, buffer, sizeof( buffer ) );
	fclose( fp );
	if (found)
		value = buffer;
	return found && !value.empty();
}

/// A folder the original Generals is installed in: its Textures.big at the top, or in First Decade's subfolder.
bool isGeneralsFolder( const std::string &generals )
{
	return holds( generals, BASE_GAME_ARCHIVE ) || holds( join( generals, FIRST_DECADE_GENERALS_FOLDER ), BASE_GAME_ARCHIVE );
}

bool holdsBaseGame( const std::string &zeroHour, const std::string &registryFile )
{
	for (size_t i = 0; i < sizeof( BASE_GAME_FOLDERS ) / sizeof( BASE_GAME_FOLDERS[0] ); ++i)
		if (holds( join( zeroHour, BASE_GAME_FOLDERS[i] ), BASE_GAME_ARCHIVE ))
			return true;
	// Registry.ini's Generals InstallPath, as GetStringFromGeneralsRegistry("", "InstallPath") reads it
	std::string generals;
	if (readRegistryValue( registryFile, "Generals\\InstallPath", generals ))
		return isGeneralsFolder( generals );
	return false;
}

/// The Steam libraries below `home` (P3, the Steam Deck): each Steam folder's own library and every other
/// library its steamapps/libraryfolders.vdf lists ("path" entries, an SD card's among them), in file
/// order, without repeats.  Read only; a missing or unreadable file lists nothing.
std::vector<std::string> steamLibraries( const std::string &home )
{
	static const char *const steamFolders[] = { ".local/share/Steam", ".steam/steam", ".steam/root",
		".var/app/com.valvesoftware.Steam/.local/share/Steam", "Library/Application Support/Steam" };
	std::vector<std::string> libraries;
	std::vector<std::string> seen;		// real paths, so ~/.steam/steam -> ~/.local/share/Steam is one library
	const auto add = [&]( const std::string &library )
	{
		const std::string key = realOf( library );
		for (size_t i = 0; i < seen.size(); ++i)
			if (seen[i] == key)
				return;
		seen.push_back( key );
		libraries.push_back( library );
	};
	for (size_t f = 0; f < sizeof( steamFolders ) / sizeof( steamFolders[0] ); ++f)
	{
		const std::string steam = join( home, steamFolders[f] );
		if (!isFolder( steam ))
			continue;
		add( steam );
		FILE *vdf = zh_fopen( join( steam, "steamapps/libraryfolders.vdf" ).c_str(), "rb" );
		if (vdf == NULL)
			continue;
		char line[ 4096 ];
		while (fgets( line, sizeof( line ), vdf ) != NULL)
		{
			// "path"		"/run/media/deck/SD/SteamLibrary", the value's backslashes escaped
			const char *key = strstr( line, "\"path\"" );
			if (key == NULL)
				continue;
			const char *open = strchr( key + 6, '"' );
			if (open == NULL)
				continue;
			std::string value;
			const char *c = open + 1;
			for (; *c != 0 && *c != '"'; ++c)
				value += (*c == '\\' && c[1] != 0) ? *++c : *c;
			if (*c == '"' && !value.empty())
				add( value );
		}
		fclose( vdf );
	}
	return libraries;
}

std::string argumentValue( const std::vector<std::string> &arguments, const char *name )
{
	for (size_t i = 0; i + 1 < arguments.size(); ++i)
		if (strcasecmp( arguments[i].c_str(), name ) == 0)
			return arguments[i + 1];
	return std::string();
}

bool wantsInstallList( const PosixInstallRequest &request )
{
	if (!request.chooseFromList)
		return false;
	for (const auto &arg : request.arguments)
		if (strcasecmp( arg.c_str(), "-chooseInstall" ) == 0)
			return true;
	return false;
}

// Match the archive reader's case-insensitive spelling. Keep the actual folder,
// even for a relative sibling or a symlink, for both the dialog and the loader.
std::string archiveFolder( const std::string &folder, const char *archive )
{
	std::string resolved;
	struct stat status;
	if (folder.empty() || !PosixPath_Resolve( folder.c_str(), POSIX_PATH_EXISTING, resolved )
		|| zh_stat( join( resolved, archive ).c_str(), &status ) != 0 || !S_ISREG( status.st_mode ))
		return {};
	return realOf( resolved );
}

std::string steamGenerals( const std::vector<std::string> &libraries, const std::vector<std::string> &forbidden )
{
	for (const auto &library : libraries)
	{
		const auto base = archiveFolder( join( library, "steamapps/common/Command and Conquer Generals" ), BASE_GAME_ARCHIVE );
		if (!base.empty() && std::none_of( forbidden.begin(), forbidden.end(),
			[&]( const std::string &dir ) { return isInside( base, realOf( dir ) ); } ))
			return base;
	}
	return {};
}

std::vector<std::string> knownInstallPlaces( const std::string &home, const std::vector<std::string> &libraries );

std::vector<PosixInstallation> installationList( const PosixInstallRequest &request, const std::string &registered )
{
	std::vector<PosixInstallation> installs;
	std::vector<std::string> forbidden;
	for (const auto &dir : request.forbidden)
		forbidden.push_back( realOf( dir ) );

	const auto allowed = [&]( const std::string &dir, bool portable ) {
		for (const auto &excluded : forbidden)
			if (isInside( dir, excluded ) && !(portable && isInside( dir, join( excluded, "GameData" ) )))
				return false;
		return !dir.empty();
	};
	const auto libraries = steamLibraries( request.home );
	const auto add = [&]( const std::string &candidate, bool saved = false, bool portable = false ) {
		const auto root = archiveFolder( candidate, ZERO_HOUR_ARCHIVE );
		if (!allowed( root, portable ))
			return;
		for (const auto &seen : installs)
			if (seen.root == root)
				return;

		// Only the saved Zero Hour may use the player's separately saved Generals.
		// Otherwise an unrelated, incomplete copy could borrow that base game.
		std::string base = archiveFolder( root, BASE_GAME_ARCHIVE );
		std::string previous;
		if (base.empty() && saved && readRegistryValue( request.registryFile, "Generals\\InstallPath", previous ))
		{
			base = archiveFolder( previous, BASE_GAME_ARCHIVE );
			if (base.empty())
				base = archiveFolder( join( previous, FIRST_DECADE_GENERALS_FOLDER ), BASE_GAME_ARCHIVE );
		}
		// Steam and the EA collection may also ship a reduced ZH_Generals.
		// Prefer their full sibling game when both are available.
		const bool steam = candidate.find( "/steamapps/common/" ) != std::string::npos;
		if (base.empty() && (steam || candidate.find( "/EA Games/" ) != std::string::npos))
			base = archiveFolder( join( root, "../Command and Conquer Generals" ), BASE_GAME_ARCHIVE );
		for (const char *relative : BASE_GAME_FOLDERS)
		{
			if (!base.empty())
				break;
			if (*relative)
				base = archiveFolder( join( root, relative ), BASE_GAME_ARCHIVE );
		}
		if (base.empty())
			base = archiveFolder( join( root, "../Generals" ), BASE_GAME_ARCHIVE );
		if (base.empty() && steam)
			base = steamGenerals( libraries, request.forbidden );
		if (allowed( base, portable ))
			installs.push_back( {root, base} );
	};

	add( request.portableRoot, false, true );
	add( registered, true );
	if (!request.insideAppBundle)
		add( request.executableDirectory );
	for (const auto &place : knownInstallPlaces( request.home, libraries ))
		add( place );

	// Look for manual copies and Wine installations only on opt-in launches.
	// Bound the scan to known layouts, including EA's nested collection.
	const auto scan = [&]( const std::string &pattern ) {
		glob_t found = {};
		if (glob( pattern.c_str(), 0, nullptr, &found ) == 0)
			for (size_t i = 0; i < found.gl_pathc; ++i)
				add( found.gl_pathv[i] );
		globfree( &found );
	};
	scan( join( request.home, "Games/*/" ) );
	scan( join( request.home, "Games/*/*Zero Hour/" ) );
	const auto wine = [&]( const std::string &drive ) {
		for (const char *publisher : {"EA Games", "Origin Games", "Electronic Arts", ""})
		{
			const auto parent = join( join( drive, "Program Files*" ), publisher );
			scan( join( parent, "*Zero Hour/" ) );
			scan( join( parent, "Command & Conquer The First Decade/*Zero Hour/" ) );
			scan( join( parent, "*Zero Hour/*Zero Hour/" ) );
		}
	};
	for (const char *prefix : {".wine", "Games/*", ".local/share/bottles/bottles/*",
		".var/app/com.usebottles.bottles/data/bottles/bottles/*"})
		wine( join( request.home, std::string( prefix ) + "/drive_c" ) );
	for (const auto &library : libraries)
		wine( join( library, "steamapps/compatdata/*/pfx/drive_c" ) );
	return installs;
}

}  // namespace

PosixInstallCheck PosixCheckInstallFolder( const std::string &folder, const std::vector<std::string> &forbidden )
{
	return PosixCheckInstallFolderWith( folder, forbidden, std::string() );
}

PosixInstallCheck PosixCheckInstallFolderWith( const std::string &folder, const std::vector<std::string> &forbidden,
	const std::string &registryFile )
{
	const std::string real = realOf( folder );
	if (real.empty() || !isFolder( real ))
		return INSTALL_NOT_A_FOLDER;
	for (size_t i = 0; i < forbidden.size(); ++i)
	{
		const std::string inside = realOf( forbidden[i] );
		if (isInside( real, inside ))
			return INSTALL_INSIDE_THE_APP;
	}
	if (!holds( real, ZERO_HOUR_ARCHIVE ))
		return INSTALL_NO_ZERO_HOUR;
	if (!holdsBaseGame( real, registryFile ))
		return INSTALL_NO_BASE_GAME;
	return INSTALL_OK;
}

std::string PosixInstallCheckMessage( PosixInstallCheck check, const std::string &folder )
{
	switch (check)
	{
		case INSTALL_OK:
			return std::string();
		case INSTALL_NOT_A_FOLDER:
			return "\"" + folder + "\" is not a folder.";
		case INSTALL_NO_ZERO_HOUR:
			return "\"" + folder + "\" is not a Command & Conquer Generals Zero Hour folder: it has no INIZH.big.\n\n"
				"Choose the folder Zero Hour is installed in, the one with INIZH.big in it.";
		case INSTALL_NO_BASE_GAME:
			return "\"" + folder + "\" holds Zero Hour, but not the original Command & Conquer Generals it needs: "
				"its Textures.big is not there, in a ZH_Generals folder inside it, or in a \"Command & Conquer "
				"Generals\" folder beside it.\n\n"
				"Copy Generals' .big files into a folder named ZH_Generals inside the Zero Hour folder, then choose "
				"the Zero Hour folder again.";
		case INSTALL_INSIDE_THE_APP:
			return "\"" + folder + "\" is inside the game's own app. Choose the folder your copy of Zero Hour is "
				"installed in.";
	}
	return std::string();
}

namespace {

std::vector<std::string> knownInstallPlaces( const std::string &home, const std::vector<std::string> &libraries )
{
	std::vector<std::string> places;
	const size_t names = sizeof( ZERO_HOUR_FOLDER_NAMES ) / sizeof( ZERO_HOUR_FOLDER_NAMES[0] );
	for (size_t i = 0; i < names; ++i)
		places.push_back( join( join( home, "Games" ), ZERO_HOUR_FOLDER_NAMES[i] ) );
	for (size_t i = 0; i < names; ++i)
		places.push_back( join( "/Applications", ZERO_HOUR_FOLDER_NAMES[i] ) );

	// Steam's own libraries, including external drives listed in libraryfolders.vdf.
	for (size_t l = 0; l < libraries.size(); ++l)
		for (size_t i = 0; i < names; ++i)
			places.push_back( join( join( libraries[l], "steamapps/common" ), ZERO_HOUR_FOLDER_NAMES[i] ) );

	// Wine prefixes the players on Macs use: CrossOver's and Whisky's bottles, each a Windows drive
	static const char *const bottles[] = {
		"Library/Application Support/CrossOver/Bottles/*/drive_c",
		"Library/Containers/com.isaacmarovitz.Whisky/Bottles/*/drive_c" };
	static const char *const inside[] = {
		"Program Files*/EA Games",
		"Program Files*/Origin Games",
		"Program Files*/Steam/steamapps/common",
		"GOG Games",
		"Program Files*/GOG Games",
		"Program Files*/Command & Conquer The First Decade",
		"Program Files*" };
	for (size_t b = 0; b < sizeof( bottles ) / sizeof( bottles[0] ); ++b)
		for (size_t f = 0; f < sizeof( inside ) / sizeof( inside[0] ); ++f)
			for (size_t n = 0; n < names; ++n)
			{
				const std::string pattern = join( join( join( home, bottles[b] ), inside[f] ), ZERO_HOUR_FOLDER_NAMES[n] );
				glob_t found;
				if (glob( pattern.c_str(), 0, NULL, &found ) == 0)
					for (size_t k = 0; k < found.gl_pathc; ++k)
						places.push_back( found.gl_pathv[k] );
				globfree( &found );
			}
	return places;
}

}  // namespace

std::vector<std::string> PosixKnownInstallPlaces( const std::string &home )
{
	return knownInstallPlaces( home, steamLibraries( home ) );
}

bool PosixChooseInstallRoot( const PosixInstallRequest &request, PosixInstallChoice &choice )
{
	choice = PosixInstallChoice();
	choice.writeInstallPath = false;
	choice.writeGeneralsInstallPath = false;

	// 1. -root: as given, as harnesses and development runs have always used it
	const std::string argument = argumentValue( request.arguments, "-root" );
	if (!argument.empty())
	{
		choice.root = argument;
		choice.source = ROOT_FROM_ARGUMENT;
		return true;
	}

	const bool list = wantsInstallList( request );
	if (!list && !request.portableRoot.empty())
	{
		choice.root = request.portableRoot;
		choice.source = ROOT_FROM_ARGUMENT;
		return true;
	}

	// 2. Registry.ini's InstallPath, while it still holds the game
	std::string registered;
	readRegistryValue( request.registryFile, "InstallPath", registered );
	if (list)
	{
		const auto installs = installationList( request, registered );
		if (!installs.empty())
		{
			choice.source = ROOT_FROM_INSTALL_LIST;
			const int index = installs.size() == 1 ? 0 : request.chooseFromList( installs, request.chooserContext );
			if (index < 0 || static_cast<size_t>( index ) >= installs.size())
			{
				choice.problem = "Installation selection cancelled.";
				return false;
			}
			choice.root = installs[index].root;
			choice.generals = installs[index].generals;
			return true;
		}
		// No usable pair. Fall through to the normal manual folder chooser.
	}
	else if (!registered.empty() && PosixCheckInstallFolderWith( registered, request.forbidden, request.registryFile ) == INSTALL_OK)
	{
		choice.root = realOf( registered );
		choice.source = ROOT_FROM_REGISTRY;
		return true;
	}

	if (!list && !request.insideAppBundle)
	{
		// 5. an unpacked build: the executable's directory, as always
		choice.root = request.executableDirectory;
		choice.source = ROOT_FROM_EXECUTABLE;
		return !choice.root.empty();
	}

	// 3. the known places, silently: nothing is written for a folder the player did not choose
	if (!list)
	{
		const auto libraries = steamLibraries( request.home );
		std::string steamRoot;
		for (const auto &place : knownInstallPlaces( request.home, libraries ))
		{
			const auto check = PosixCheckInstallFolderWith( place, request.forbidden, request.registryFile );
			if (check == INSTALL_OK)
			{
				choice.root = realOf( place );
				choice.source = ROOT_FROM_KNOWN_PLACE;
				return true;
			}
			// Prefer any complete installation before pairing games on separate Steam drives.
			if (check == INSTALL_NO_BASE_GAME && steamRoot.empty() && std::any_of( libraries.begin(), libraries.end(),
				[&]( const std::string &library ) { return isInside( place, join( library, "steamapps/common" ) ); } ))
				steamRoot = archiveFolder( place, ZERO_HOUR_ARCHIVE );
		}
		if (!steamRoot.empty())
		{
			choice.generals = steamGenerals( libraries, request.forbidden );
			if (!choice.generals.empty())
			{
				choice.root = steamRoot;
				choice.source = ROOT_FROM_KNOWN_PLACE;
				return true;
			}
		}
	}

	// 4. the player's choice, asked again with the reason until it validates or they cancel
	if (request.chooser == NULL)
	{
		choice.problem = "The Zero Hour folder is not known, and there is no way to ask for it here: start the game with "
			"-root <folder>.";
		return false;
	}
	std::string why;
	for (;;)
	{
		std::string chosen;
		if (!request.chooser( CHOOSE_ZERO_HOUR, why, chosen, request.chooserContext ))
		{
			choice.problem = "No Zero Hour folder was chosen, so the game will close.\n\nStart it again to choose the "
				"folder where Command & Conquer Generals Zero Hour is installed.";
			return false;
		}
		const PosixInstallCheck check = PosixCheckInstallFolderWith( chosen, request.forbidden, request.registryFile );
		if (check == INSTALL_OK)
		{
			choice.root = realOf( chosen );
			choice.source = ROOT_FROM_CHOOSER;
			choice.writeInstallPath = true;
			return true;
		}
		if (check == INSTALL_NO_BASE_GAME)
		{
			// Zero Hour, with its base game somewhere the game does not look: ask for that folder too
			std::string generalsWhy = "\"" + chosen + "\" holds Zero Hour. It also needs the original Command & Conquer "
				"Generals, which is not inside it or beside it.\n\nChoose the folder Generals is installed in, the one "
				"with Textures.big in it.";
			for (;;)
			{
				std::string generals;
				if (!request.chooser( CHOOSE_GENERALS, generalsWhy, generals, request.chooserContext ))
				{
					choice.problem = "No Command & Conquer Generals folder was chosen, so the game will close.\n\nStart "
						"it again to choose the Zero Hour folder and then the Generals folder.";
					return false;
				}
				bool forbidden = false;
				for (size_t i = 0; i < request.forbidden.size(); ++i)
					forbidden = forbidden || isInside( realOf( generals ), realOf( request.forbidden[i] ) );
				if (!forbidden && isFolder( realOf( generals ) ) && isGeneralsFolder( realOf( generals ) ))
				{
					choice.root = realOf( chosen );
					choice.generals = realOf( generals );
					choice.source = ROOT_FROM_CHOOSER;
					choice.writeInstallPath = true;
					choice.writeGeneralsInstallPath = true;
					return true;
				}
				generalsWhy = forbidden ? PosixInstallCheckMessage( INSTALL_INSIDE_THE_APP, generals )
					: "\"" + generals + "\" is not the original Command & Conquer Generals folder: it has no "
					"Textures.big.\n\nChoose the folder Generals is installed in, the one with Textures.big in it.";
			}
		}
		why = PosixInstallCheckMessage( check, chosen );
	}
}
