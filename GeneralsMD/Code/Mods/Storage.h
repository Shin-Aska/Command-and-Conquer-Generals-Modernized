// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Common/ModManager.h"

namespace Mods::Storage {
void plain(const fs::path &path);

using FileId = std::pair<uint64_t,uint64_t>;
struct FileInfo {
    FileId id;
    uint64_t links, allocated;
};
FileInfo fileInfo(const fs::path &path);

// Each tree is relative to source. Publish the new location only after all
// copies have been checked, then unlink just the entries in the transfer.
bool transfer(const fs::path &source, const fs::path &destination,
              const std::vector<fs::path> &trees, Progress &progress,
              const std::function<void()> &publish);
}
