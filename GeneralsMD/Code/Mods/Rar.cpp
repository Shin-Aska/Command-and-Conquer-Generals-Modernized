// SPDX-License-Identifier: GPL-3.0-or-later
// libarchive handles RAR names, compression and filters. It can finish
// stored entries without checking their CRC and can accept a truncated
// end marker. Read just the framing and expected file checksums here.
#include "Package.h"
#include <algorithm>

namespace Mods::Package {
namespace {
constexpr char singleVolume[] = "Split or multi-volume RAR archives cannot be imported.";

struct Block {
    uint64_t length = 0, packed = 0, size = 0;
    bool file = false, end = false;
    std::optional<unsigned> crc;
};

Block legacyBlock(const Bytes &h, bool first)
{
    const unsigned type = h[2], flags = le16(&h[3]);
    Block b;
    b.length = le16(&h[5]);
    require(b.length >= 7);
    if (first) {
        require(type == 0x73 && b.length >= 13);
        require(!(flags&1),singleVolume);
        require(!(flags&0x80),"Encrypted RAR headers cannot be imported.");
    } else if (type == 0x7b) {
        require(!(flags&1),singleVolume);
        b.end = true;
    } else if (flags&0x8000) {
        require(b.length >= 11 && h.size() >= 11);
        b.packed = le32(&h[7]);
        if (type == 0x74) {
            require(b.length >= 32 && h.size() >= 32);
            require(!(flags&3),singleVolume);
            require(!(flags&4),"Encrypted RAR entry.");
            if (h[15]==2) require(!(le32(&h[28])&0x400),"RAR reparse point.");
            if (flags&0x100)
                require(b.length >= 40 && h.size() >= 40 && !le64(&h[32]),"RAR entry is too large.");
            b.file = true;
            b.size = le32(&h[11]);
            b.crc = le32(&h[16]);
        }
    } else require(type != 0x74);
    return b;
}

Block rar5Block(const Bytes &h, bool first)
{
    // RAR5 uses little-endian seven-bit groups. Never read a field from
    // the following block or allocate based on a header length.
    size_t pos = 4, limit = h.size();
    auto number = [&]() {
        uint64_t value = 0;
        for (unsigned shift=0;; shift+=7) {
            require(pos < limit);
            unsigned byte = h[pos++];
            require(shift < 63 || byte < 2);
            value |= uint64_t(byte&127) << shift;
            if (!(byte&128)) return value;
        }
    };
    Block b;
    const auto body = number();
    require(pos <= 7);
    b.length = pos+body;
    limit = size_t(std::min<uint64_t>(b.length,h.size()));
    const auto type = number(), flags = number();
    require(!(flags&0x18),singleVolume);
    if (flags&1) number(); // extra area size
    if (flags&2) b.packed = number();
    require(type != 4,"Encrypted RAR headers cannot be imported.");
    if (first) {
        require(type == 1);
        require(!(number()&1),singleVolume);
    } else if (type == 2) {
        b.file = true;
        const auto fileFlags = number();
        require(!(fileFlags&8),"Missing RAR file size.");
        b.size = number();
        number(); // attributes
        if (fileFlags&2) pos += 4; // Unix timestamp
        if (fileFlags&4) {
            require(pos+4 <= limit);
            b.crc = le32(&h[pos]);
        }
    } else if (type == 5) {
        require(!(number()&1),singleVolume);
        b.end = true;
    }
    return b;
}
} // namespace

void selectRarInstallerData(std::vector<Entry> &files)
{
    // The RA3 installer puts loose copies of its BIG's scripts alongside
    // the BIG. Keep its original profile's file set and canonical spelling.
    auto ra3 = [](const Entry &file){ return key(file.name) == "!00_ra3_datafile_z0.big"; };
    if (std::any_of(files.begin(),files.end(),ra3)) {
        files.erase(std::remove_if(files.begin(),files.end(),[&](const Entry &file){ return !ra3(file); }),files.end());
        require(files.size()==1,"Duplicate RA3 archive.");
        if (files[0].sourceName.empty()) files[0].sourceName = files[0].name;
        files[0].name = "!00_RA3_DataFile_Z0.big";
    }
}

std::vector<RarMember> rarMembers(std::istream &input, uint64_t start, uint64_t size,
                                  bool rar5, Progress &progress)
{
    // Reject split volumes before libarchive tries to follow them. Keep
    // directories in the ordinal count, but not comments or service records.
    std::vector<RarMember> members;
    uint64_t at = start+(rar5 ? 8 : 7);
    bool ended = false;
    for (size_t i=0; at<size; ++i) {
        poll(progress);
        require(i < 2*MaxFiles+2 && size-at >= 7);
        auto h = read(input,at,size_t(std::min<uint64_t>(size-at,96)));
        auto block = rar5 ? rar5Block(h,!i) : legacyBlock(h,!i);
        require(block.length <= size-at && block.packed <= size-at-block.length);
        at += block.length+block.packed;
        if (block.end) { ended = true; break; }
        if (!block.file) continue;
        require(members.size() < MaxFiles,"Too many files in archive.");
        members.push_back({block.size,block.crc});
    }
    // Old standalone RARs can omit the end record.
    require((!start && !rar5) || ended,"Missing RAR end marker.");
    return members;
}
} // namespace Mods::Package
