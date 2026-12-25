// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Common/ModManager.h"
#include <istream>
#include <set>
#include <stdexcept>

namespace Mods::Package {
using ByteSink = std::function<void(const unsigned char *, size_t)>;
constexpr uint64_t GiB = 1024ull * 1024 * 1024;
constexpr size_t MaxFiles = 100000;
using Bytes = std::vector<unsigned char>;

inline void require(bool ok, const char *what = "Truncated or damaged mod package.")
{
    if (!ok) throw std::runtime_error(what);
}

inline void poll(const Progress &progress)
{
    if (progress.cancel) throw std::runtime_error("Import cancelled.");
}

inline void poll(const Progress *progress)
{
    if (progress) poll(*progress);
}

inline uint32_t le16(const unsigned char *p) { return p[0] | (uint32_t(p[1]) << 8); }
inline uint32_t le32(const unsigned char *p) { return le16(p) | (le16(p + 2) << 16); }
inline uint64_t le64(const unsigned char *p)
{
    return le32(p) | (uint64_t(le32(p+4)) << 32);
}

inline Bytes read(std::istream &in, uint64_t offset, size_t size)
{
    Bytes data(size);
    require(bool(in.seekg(std::streamoff(offset))));
    if (size) require(bool(in.read(reinterpret_cast<char *>(data.data()), std::streamsize(size))));
    return data;
}

struct Writer {
    fs::path root;
    Progress &progress;
    std::set<std::string> seen;
    uint64_t total = 0;

    void put(const std::string &name, uint64_t size, const std::function<void(const ByteSink &)> &produce);
};

void rar(std::istream &input, uint64_t start, uint64_t size, Writer &dest);
void smartInstall(std::istream &input, uint64_t size, Writer &dest);
void advance(Progress &progress, uint64_t bytes);
Mount fingerprint(const fs::path &root, Progress *progress = nullptr);
void retainBaseFiles(const fs::path &base, const fs::path &staging, Progress &progress,
                     const std::set<std::string> &omitted = {});
bool renameReduxWheel(std::string &data, const std::string &original, const std::string &replacement);
extern const CampaignMenu reduxCampaignMenu;
} // namespace Mods::Package
