// SPDX-License-Identifier: GPL-3.0-or-later
#include "Package.h"

namespace Mods::Package {
// Both conversions put Special Operations on the GLA story button. Their
// MainMenu.wnd uses the Challenge caption there and omits the separate ladder.
const CampaignMenu reduxCampaignMenu = {
    {
        {"USA",   "GUI:USA",                "TOOLTIP:Campaign1"},
        {"China", "GUI:CHINA_CAPS",         "TOOLTIP:Campaign2"},
        {"GLA",   "GUI:Generals_Challenge", "TOOLTIP:Campaign3"}
    },
    true, // Hide Challenge when no persona has a campaign.
    true  // Do not offer the original Generals campaigns alongside these stories.
};
} // namespace Mods::Package
