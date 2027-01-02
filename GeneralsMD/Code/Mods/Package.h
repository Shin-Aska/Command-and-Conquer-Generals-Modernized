// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Common/ModManager.h"
#include <istream>
#include <optional>
#include <set>
#include <stdexcept>

namespace Mods::Package {
using ByteSink = std::function<void(const unsigned char *, size_t)>;
constexpr uint64_t GiB = 1024ull * 1024 * 1024;
constexpr uint64_t MaxFileBytes = 3 * GiB + GiB / 2;
constexpr uint64_t MaxPackageBytes = 100 * GiB;
constexpr size_t MaxFiles = 100000;
using Bytes = std::vector<unsigned char>;

inline void require(bool ok, const char *what = "Truncated or damaged mod package.")
{
    if (!ok) throw std::runtime_error(what);
}

inline uint64_t checkedPackageSize(uint64_t total, uint64_t size)
{
    require(size <= MaxFileBytes, "Mod file exceeds the 3.5 GiB limit.");
    if (total > MaxPackageBytes - size)
        throw std::runtime_error("Mod exceeds the " + std::to_string(MaxPackageBytes/GiB) + " GiB limit.");
    return total + size;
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

inline bool executableHeader(const Bytes &header)
{
    // Windows MZ and Linux ELF self-extractors can be read on either OS.
    return header.size() >= 4 && (le16(header.data()) == 0x5a4d || le32(header.data()) == 0x464c457f);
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

struct Entry {
    std::string name;
    uint64_t size = 0, packed = 0, offset = 0; // ZIP byte offset or source entry ordinal
    unsigned method = 0;
    std::optional<unsigned> checksum = {};
    std::string sourceName = {}; // Original path before renaming, or raw ZIP filename bytes.
};

struct RarMember {
    uint64_t size;
    std::optional<unsigned> checksum;
};

std::string safe(std::string path);
// Use validated paths to select one root and keep only mountable files.
void selectDataFiles(std::vector<Entry> &files);
void selectSmartInstallData(std::vector<Entry> &files);
bool selectDownload(std::vector<Entry> &files, bool selfExtracting);
void unpackInstaller(Writer &dest);
bool readArchive(std::istream &input, uint64_t size, const Bytes &header, Writer &dest);
std::vector<RarMember> rarMembers(std::istream &input, uint64_t start, uint64_t size,
                                  bool rar5, Progress &progress);
void selectRarInstallerData(std::vector<Entry> &files);
void copy(std::istream &input, uint64_t bytes, const ByteSink &sink);
Bytes innoTable(std::istream &input, uint64_t &at, bool wideSize);
void legacyInno(std::istream &input, const Bytes &stub, uint64_t size, Writer &dest);
void deflate64(std::istream &input, size_t packed, size_t size, const ByteSink &sink, Progress &progress);
void smartInstall(std::istream &input, uint64_t size, Writer &dest);
void advance(Progress &progress, uint64_t bytes);
Mount fingerprint(const fs::path &root, Progress *progress = nullptr);
void retainBaseFiles(const fs::path &base, const fs::path &staging, Progress &progress,
                     const std::set<std::string> &omitted = {});
bool waterSurfaceCandidate(std::istream &input, uint64_t offset, size_t size);
bool bloomBoxPlane(const Bytes &bytes);
bool renameReduxWheel(std::string &data, const std::string &original, const std::string &replacement);
void identifyMod(Mount &mount, const std::string &version);
void adaptRevolution(Mount &mount);
extern const CampaignMenu reduxCampaignMenu;
} // namespace Mods::Package
