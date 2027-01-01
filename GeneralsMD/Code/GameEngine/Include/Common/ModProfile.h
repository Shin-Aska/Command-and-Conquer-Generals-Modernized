// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>

class UnicodeString;

// EarlyOptions is also used in tools which do not link the game. Before the
// manager resolves a session all readers use the existing Vanilla location.
namespace Mods {
inline char *profileOverride()
{
    static char value[4096] = {};
    return value;
}
inline bool active() { return profileOverride()[0] != 0; }

// Derived from an existing save or replay header. This never changes the
// on-disk format. Null means Vanilla, an empty or malformed stamp is invalid.
struct RecordedMod {
    enum class Requirement { None, Vanilla, Version, GameData, Invalid };
    Requirement requirement = Requirement::None;
    std::string version; // Same 12-character label as Mods > Versions.
    bool matches() const { return requirement == Requirement::None; }
    static RecordedMod compare(const std::string *recorded, const std::string *loaded, bool sameData = true);
    UnicodeString message() const;
};
}
