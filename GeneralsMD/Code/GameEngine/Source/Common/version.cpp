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

// FILE: version.cpp //////////////////////////////////////////////////////
// Generals version number class
// Author: Matthew D. Campbell, November 2001

#include "PreRTS.h"	// This must go first in EVERY cpp file int the GameEngine

#include "GameClient/GameText.h"
#include "Common/version.h"
#include "BuildVersion.h"

Version *TheVersion = NULL;	///< The Version singleton

Version::Version()
{
	m_major = VERSION_MAJOR;
	m_minor = VERSION_MINOR;
	m_buildNum = VERSION_BUILDNUM;
	m_localBuildNum = 0;
	m_buildUser = AsciiString("somebody");
	m_buildLocation = AsciiString("somewhere");
#if defined _DEBUG || defined _INTERNAL
	m_showFullVersion = TRUE;
#else
	m_showFullVersion = FALSE;
#endif
}

void Version::setVersion(Int major, Int minor, Int buildNum,
												 Int localBuildNum, AsciiString user, AsciiString location,
												 AsciiString buildTime, AsciiString buildDate)
{
	m_major = major;
	m_minor = minor;
	m_buildNum = buildNum;
	m_localBuildNum = localBuildNum;
	m_buildUser = user;
	m_buildLocation = location;
	m_buildTime = buildTime;
	m_buildDate = buildDate;
}

UnsignedInt Version::getVersionNumber( void )
{
	// Replays and multiplayer CRCs use the upstream engine's compatibility ID.
	return (ZH_ENGINE_VERSION_MAJOR << 16) | ZH_ENGINE_VERSION_MINOR;
}

AsciiString Version::getAsciiVersion( void )
{
	AsciiString version;
	version.format("%d.%d.%d", m_major, m_minor, m_buildNum);
	return version;
}

AsciiString Version::getReleaseVersion( void )
{
	AsciiString version;
	version.format("v%s", getAsciiVersion().str());
	return version;
}

AsciiString Version::getClassicReleaseVersion( void )
{
	AsciiString version;
	version.format("%s-classic", getAsciiVersion().str());
	return version;
}

AsciiString Version::getPlayerVisibleVersion( void )
{
	AsciiString version;
	version.format("Generals Modernized %s", getReleaseVersion().str());
	return version;
}

UnicodeString Version::getUnicodeVersion( void )
{
	UnicodeString version;
	version.translate(getPlayerVisibleVersion());
	return version;
}

UnicodeString Version::getFullUnicodeVersion( void )
{
	UnicodeString version = getUnicodeVersion();
	if (m_localBuildNum)
	{
		UnicodeString localBuild;
		localBuild.format(u" (%d%c%c)", m_localBuildNum,
			m_buildUser.getCharAt(0), m_buildUser.getCharAt(1));
		version.concat(localBuild);
	}

#ifdef _DEBUG
	version.concat(UnicodeString(u" Debug"));
#endif

#ifdef _INTERNAL
	version.concat(UnicodeString(u" Internal"));
#endif

	return version;
}

AsciiString Version::getAsciiBuildTime( void )
{
	AsciiString timeStr;
	timeStr.format("%s %s", m_buildDate.str(), m_buildTime.str());

	return timeStr;
}

UnicodeString Version::getUnicodeBuildTime( void )
{
	UnicodeString build;
	UnicodeString dateStr;
	UnicodeString timeStr;

	dateStr.translate(m_buildDate);
	timeStr.translate(m_buildTime);
	build.format(TheGameText->fetch("Version:BuildTime").str(), dateStr.str(), timeStr.str());

	return build;
}

AsciiString Version::getAsciiBuildLocation( void )
{
	return AsciiString(m_buildLocation);
}

UnicodeString Version::getUnicodeBuildLocation( void )
{
	UnicodeString build;
	UnicodeString machine;

	machine.translate(AsciiString(m_buildLocation));
	build.format(TheGameText->fetch("Version:BuildMachine").str(), machine.str());

	return build;
}

AsciiString Version::getAsciiBuildUser( void )
{
	return AsciiString(m_buildUser);
}

UnicodeString Version::getUnicodeBuildUser( void )
{
	UnicodeString build;
	UnicodeString user;

	user.translate(AsciiString(m_buildUser));
	build.format(TheGameText->fetch("Version:BuildUser").str(), user.str());

	return build;
}
