// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Platform/RenderWarmup.h"
#include <string>
#include <vector>

// Owned by the Options dialog. Read virtual files on the game thread, in
// short slices between UI updates. No scenario, player or world is created.
struct MapPipelineCatalog
{
    void begin();
    bool scan();

    MapPipelineBatch batch;
    unsigned scanned = 0, skipped = 0;
    std::vector<std::string> paths;
};
