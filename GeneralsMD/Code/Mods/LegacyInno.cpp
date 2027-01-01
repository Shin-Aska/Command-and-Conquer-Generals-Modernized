// SPDX-License-Identifier: GPL-3.0-or-later
// Single-slice Inno Setup 5.1.2 (ANSI). Only read embedded files below
// {app}. Never resolve installer constants, scripts or external sources.
#include "Package.h"
#include "Lzma.h"
#include "ZLib/zlib.h"
#include "global.h"
#include "md5.h"
#include <cstring>

namespace Mods::Package {
namespace {
constexpr size_t recordSize = 69;
constexpr const char *unsupported = "Unsupported legacy Inno installer. Choose an extracted mod folder.";

bool skipFileStrings(const Bytes &info, size_t &at)
{
    // Font name, components, tasks, languages, check, after-install and
    // before-install. Each is stored as a byte count followed by ANSI text.
    for (unsigned i=0; i<7; ++i) {
        if (info.size()-at < 4) return false;
        const auto length = le32(&info[at]);
        at += 4;
        if (length > info.size()-at) return false;
        at += length;
    }
    return true;
}

std::vector<Entry> destinations(const Bytes &info, const Bytes &locations)
{
    const size_t count = locations.size()/recordSize;
    require(count && count <= MaxFiles && locations.size()%recordSize == 0,unsupported);
    std::vector<Entry> files;
    // File records have an empty source, a counted destination, then seven
    // counted font/condition strings, a Windows version range and a fixed
    // tail. Shortcuts and directories also contain {app} strings.
    for (size_t at=8; at+6 <= info.size(); ++at) {
        if (info[at] != '{' || std::memcmp(&info[at],"{app}\\",6) || le32(&info[at-8])) continue;
        const auto length = le32(&info[at-4]);
        if (length <= 6 || length > info.size()-at) continue;
        size_t tail = at+length;
        if (!skipFileStrings(info,tail) || info.size()-tail < 43) continue;
        const auto index = le32(&info[tail+20]);
        if (index >= count || info[tail+42] != 0) continue;
        require(files.size() < MaxFiles && length <= 246,unsupported);
        std::string name(info.begin()+at+6,info.begin()+at+length);
        require(name.find_first_of("{}") == name.npos,unsupported);
        // offset is the location-table index until the data chunk is read.
        files.push_back({safe(std::move(name)),le64(&locations[index*recordSize+20]),0,index});
        at = tail+42;
    }
    selectDataFiles(files);
    require(!files.empty(),unsupported);
    return files;
}

void extractChunks(std::istream &input, uint64_t start, uint64_t limit, const Bytes &locations,
                   const std::vector<Entry> &files, Writer &dest)
{
    std::vector<const Entry *> selected(locations.size()/recordSize);
    for (const auto &file : files) {
        require(!selected[file.offset], "Duplicate Inno file location.");
        selected[file.offset] = &file;
    }
    auto record = [&](size_t i){ return locations.data()+i*recordSize; };
    uint64_t previous = start, total = 0;
    for (size_t first=0, end; first<selected.size(); first=end) {
        poll(dest.progress);
        const auto *head = record(first);
        const uint64_t chunk = start+le32(head+8), packed = le64(head+28);
        constexpr unsigned compressed = 0x80, encrypted = 0x40;
        const auto compression = head[68]&compressed;
        require(chunk >= previous && chunk+4 <= limit && packed <= limit-chunk-4,unsupported);
        previous = chunk+4+packed;
        // Solid files share a chunk. Count skipped bytes against the same
        // expansion budget, and decode them only when the dictionary is needed.
        uint64_t extent = 0;
        bool needed = false;
        for (end=first; end<selected.size() && le32(record(end)+8) == le32(head+8); ++end) {
            const auto *r = record(end);
            const uint64_t size = le64(r+20);
            require(!le64(r) && le64(r+12) == extent && le64(r+28) == packed &&
                    (r[68]&(encrypted|compressed)) == compression && size <= MaxPackageBytes-total,unsupported);
            extent += size;
            total += size;
            if (selected[end]) {
                require(!(r[68]&0x18),unsupported); // uninstaller or executable transform
                needed = true;
            }
        }
        if (!needed) continue;
        auto magic = read(input,chunk,4);
        require(!std::memcmp(magic.data(),"zlb\x1a",4),unsupported);
        std::unique_ptr<SolidStream> stream;
        if (compression) stream = std::make_unique<SolidStream>(input,packed,extent);
        else require(packed == extent,unsupported);
        for (size_t i=first; i<end; ++i) {
            auto *r = record(i);
            const uint64_t offset = le64(r+12), size = le64(r+20);
            if (!selected[i]) {
                if (stream) stream->until(offset+size,[&](const unsigned char *,size_t){ poll(dest.progress); });
                continue;
            }
            dest.put(selected[i]->name,size,[&](const ByteSink &sink) {
                // Inno 5.1 stores the RSA Data Security, Inc. MD5 Message-Digest
                // Algorithm checksum for each file, even in a solid stream.
                MD5_CTX context;
                MD5Init(&context);
                auto write = [&](const unsigned char *data, size_t n) {
                    MD5Update(&context,const_cast<unsigned char *>(data),unsigned(n));
                    sink(data,n);
                };
                if (stream) stream->until(offset+size,write);
                else {
                    require(bool(input.seekg(std::streamoff(chunk+4+offset))));
                    copy(input,size,write);
                }
                unsigned char digest[16];
                MD5Final(digest,&context);
                require(!std::memcmp(digest,r+36,16), "Inno content checksum mismatch.");
            });
        }
        if (stream) stream->finishLzma1();
    }
}
} // namespace

void legacyInno(std::istream &input, const Bytes &stub, uint64_t size, Writer &dest)
{
    // The stub also contains a copy of the loader magic. Follow the offset
    // and its complement in the DOS header to find the actual offset table.
    const uint64_t loader = le32(&stub[0x34]);
    require(loader+40 <= size && (loader ^ le32(&stub[0x38])) == 0xffffffffu,unsupported);
    auto h = read(input,loader,40);
    require(!std::memcmp(h.data(),"rDlPtS07\x87" "eVx",12) &&
            le32(&h[36]) == crc32(0,h.data(),36) &&
            le32(&h[12]) >= loader+40 && le32(&h[12]) <= size,unsupported);
    const uint64_t metadata = le32(&h[28]), start = le32(&h[32]);
    require(start && start < metadata && metadata+64 <= loader,unsupported);
    auto header = read(input,metadata,64);
    constexpr char version[] = "Inno Setup Setup Data (5.1.2)";
    require(!std::memcmp(header.data(),version,sizeof(version)),unsupported);
    uint64_t at = metadata+header.size();
    auto info = innoTable(input,at,false);
    auto locations = innoTable(input,at,false);
    require(at <= loader,unsupported);
    extractChunks(input,start,metadata,locations,destinations(info,locations),dest);
}
} // namespace Mods::Package
