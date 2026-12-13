// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// EarlyOptions is also used in tools which do not link the game. Before the
// manager resolves a session all readers use the existing Vanilla location.
namespace Mods {
inline char *profileOverride()
{
    static char value[4096] = {};
    return value;
}
inline bool active() { return profileOverride()[0] != 0; }
}
