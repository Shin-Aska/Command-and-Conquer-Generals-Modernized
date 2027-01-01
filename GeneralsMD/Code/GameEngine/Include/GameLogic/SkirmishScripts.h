// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

class AsciiString;
namespace Mods { struct Mount; }

namespace SkirmishScripts
{
enum class Source { Map, Game, Mod, Unavailable };
enum class Conflict { None, Bypassed, WrongProvider };

struct Selection
{
	Source source = Source::Game;
	Conflict conflict = Conflict::None;
	bool pinned = false;
	std::string file;
	std::string provider;
	std::string alternative;
	std::string expectedPackage;
};

// The negotiated rule is authoritative in replays and network games. A local
// skirmish can offer a different choice before the match is recorded.
const char *path(bool enhanced);
Selection select(const Mods::Mount &mod, bool mapScripts, bool enhanced);
Selection preview(const AsciiString &map, bool enhanced);
}
