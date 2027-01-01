// SPDX-License-Identifier: GPL-3.0-or-later
#include "PreRTS.h"
#if defined(ZH_RENDERER_SDL_VULKAN)
#include "GameClient/MapPipelineCatalog.h"
#include "GameClient/CampaignManager.h"
#include "GameClient/MapUtil.h"
#include "Common/ClassicContent.h"
#include "Common/DataChunk.h"
#include "Common/MapReaderWriterInfo.h"
#include "Common/RandomMapGenerator.h"
#include <algorithm>
#include <chrono>
#include <set>

namespace {
// PolygonTrigger::ParsePolygonTriggersDataChunk installs global triggers and
// deletes the current ones. Inspect only the surface flags in the same format.
Bool readSurfaces(DataChunkInput &file, DataChunkInfo *info, void *context)
{
    auto &batch = *static_cast<MapPipelineBatch *>(context);
    if (info->version == K_TRIGGERS_VERSION_1) {
        batch.Lakes = true; // the loader creates a default plane for old maps
        return TRUE;
    }
    if (info->version < K_TRIGGERS_VERSION_2 || info->version > K_TRIGGERS_VERSION_4) return FALSE;
    const int count = file.readCount(10);
    for (int i = 0; i < count; ++i) {
        file.readAsciiString();
        if (info->version >= K_TRIGGERS_VERSION_4) file.readAsciiString();
        file.readInt(); // trigger ID
        const bool water = file.readByte() != 0;
        bool river = false;
        if (info->version >= K_TRIGGERS_VERSION_3) {
            river = file.readByte() != 0;
            file.readInt(); // river start
        }
        const int points = file.readCount(3 * sizeof(Int));
        if (water && points >= 3) {
            if (river) batch.Rivers = true;
            else batch.Lakes = true;
        }
        for (int p = 0; p < points; ++p) {
            file.readInt();
            file.readInt();
            file.readInt();
        }
    }
    return TRUE;
}

bool inspectMap(const std::string &path, MapPipelineBatch &batch)
{
    try {
        CachedFileInputStream stream;
        if (!stream.open(path.c_str())) return false;
        DataChunkInput input(&stream);
        if (!input.isValidFileType()) return false;
        input.registerParser("PolygonTriggers", AsciiString::TheEmptyString, readSurfaces);
        return input.parse(&batch);
    } catch (ErrorCode) {
        return false;
    }
}
}

void MapPipelineCatalog::begin()
{
    *this = {};
    std::set<std::string> seen;
    auto add = [&](AsciiString path) {
        if (path.isEmpty() || isGeneratedMapPath(path) || ClassicRemovedMapName(path)) return;
        path.toLower();
        std::string key = path.str();
        std::replace(key.begin(), key.end(), '\\', '/');
        if (seen.insert(key).second) paths.emplace_back(path.str());
    };
    if (TheCampaignManager) {
        for (const auto &path : TheCampaignManager->missionMapPaths()) add(path);
        // A campaign script can enable the breach grid after the first frame.
        batch.FloodGrid = !paths.empty();
    }
    const auto missions = paths.size();
    if (TheMapCache) {
        // The user map index may have been copied from a different profile.
        // Match the same two roots as the skirmish and custom mission lists.
        AsciiString shipped = TheMapCache->getMapDir(), user = TheMapCache->getUserMapDir();
        shipped.concat("\\");
        user.concat("\\");
        for (const auto &entry : *TheMapCache) {
            if (!entry.first.startsWithNoCase(shipped.str()) && !entry.first.startsWithNoCase(user.str())) continue;
            add(entry.first);
            if (entry.second.m_waypoints.count("WaveGuide1")) batch.FloodGrid = true;
        }
    }
    DEBUG_LOG(("ShaderCache: %u unique registered map paths including %u mission paths\n",
        unsigned(paths.size()), unsigned(missions)));
}

bool MapPipelineCatalog::scan()
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(5);
    while (scanned < paths.size()) {
        const auto &path = paths[scanned++];
        if (!inspectMap(path, batch)) {
            ++skipped;
            DEBUG_LOG(("ShaderCache: skipped unavailable map %s\n", path.c_str()));
        }
        if (std::chrono::steady_clock::now() >= until) break;
    }
    if (scanned < paths.size()) return false;
    // Missing content or older metadata must not suppress a shared variant.
    if (scanned == skipped) batch.Lakes = batch.Rivers = batch.FloodGrid = true;
    DEBUG_LOG(("ShaderCache: scanned %u maps, skipped %u, lake %d, river %d, flood %d\n",
        scanned - skipped, skipped, batch.Lakes, batch.Rivers, batch.FloodGrid));
    return true;
}
#endif
