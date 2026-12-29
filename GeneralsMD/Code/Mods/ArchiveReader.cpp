// SPDX-License-Identifier: GPL-3.0-or-later
// Read RAR and 7z payloads through libarchive. Only Writer creates files.
#include "Package.h"
#include "Lib/ScopedUtf8Ctype.h"
#include "ZLib/zlib.h"
#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <string_view>

namespace Mods::Package {
namespace {
using Enable = int (*)(struct archive *);
struct Format {
    std::string_view magic;
    Enable enable;
};
constexpr Format formats[] = {
    {{"Rar!\x1a\x07\x00",7},archive_read_support_format_rar},
    {{"Rar!\x1a\x07\x01\x00",8},archive_read_support_format_rar5},
    {{"7z\xbc\xaf\x27\x1c",6},archive_read_support_format_7zip}
};

// The stub can contain a copy of its own signature. Check the first
// header before treating a match in the bounded installer prefix as data.
bool startHeader(Enable format, const unsigned char *p, size_t n)
{
    if (format == archive_read_support_format_7zip)
        return n >= 26 && le32(p+2) == crc32(0,p+6,20);
    if (format == archive_read_support_format_rar) {
        if (n < 13 || p[2] != 0x73) return false;
        const auto length = le16(p+5);
        return length >= 13 && length <= n && le16(p) == (crc32(0,p+2,length-2)&0xffff);
    }
    // RAR5 stores a variable-length header size after the CRC.
    unsigned length = 0;
    for (unsigned i=4; i<7 && i<n; ++i) {
        length |= unsigned(p[i]&0x7f) << ((i-4)*7);
        if (!(p[i]&0x80))
            return length && length <= n-i-1 && (p[i+1] == 1 || p[i+1] == 4) &&
                   le32(p) == crc32(0,p+4,i-3+length);
    }
    return false;
}

// A seekable view makes all offsets relative to the archive, including
// 7z's end header. The executable prefix is never visible to the decoder.
struct Source {
    std::istream &file;
    Progress &progress;
    la_int64_t start, length, position = 0;
    std::array<char,65536> buffer;

    static la_int64_t seek(struct archive *, void *opaque, la_int64_t delta, int whence)
    {
        auto &s = *static_cast<Source *>(opaque);
        const auto base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? s.position :
                          whence == SEEK_END ? s.length : -1;
        if (base < 0 || delta < -base || delta > s.length-base || s.progress.cancel)
            return ARCHIVE_FATAL;
        if (!s.file.seekg(std::streamoff(s.start+base+delta))) return ARCHIVE_FATAL;
        return s.position = base+delta;
    }

    static la_ssize_t pull(struct archive *, void *opaque, const void **data)
    {
        auto &s = *static_cast<Source *>(opaque);
        const auto n = std::min<la_int64_t>(s.buffer.size(),s.length-s.position);
        if (s.progress.cancel || !s.file.read(s.buffer.data(),std::streamsize(n))) return -1;
        *data = s.buffer.data();
        s.position += n;
        return la_ssize_t(n);
    }

    // The inventory pass can skip packed data without reading it all.
    static la_int64_t skip(struct archive *a, void *opaque, la_int64_t count)
    {
        if (count <= 0) return 0;
        return seek(a,opaque,count,SEEK_CUR) < 0 ? ARCHIVE_FATAL : count;
    }
};

class Reader {
    Source &source;
    std::unique_ptr<struct archive,decltype(&archive_read_free)> handle{archive_read_new(),archive_read_free};
    void check(int status)
    {
        poll(source.progress);
        if (status == ARCHIVE_OK) return;
        auto reason = archive_error_string(handle.get());
        throw std::runtime_error(reason ? reason : "Unsupported or damaged RAR or 7z archive.");
    }
public:
    Reader(Source &input, Enable format) : source(input)
    {
        require(bool(handle),"Cannot allocate archive reader.");
        auto *a = handle.get();
        check(format(a));
        check(archive_read_support_filter_none(a));
        check(archive_read_set_seek_callback(a,Source::seek));
        require(Source::seek(a,&source,0,SEEK_SET) == 0);
        check(archive_read_open2(a,&source,nullptr,Source::pull,Source::skip,nullptr));
    }

    // Read a complete inventory first so an enclosing folder and mutually
    // exclusive archives are handled exactly as in folder and ZIP imports.
    template<class Visit> size_t walk(Visit visit)
    {
        auto *a = handle.get();
        uint64_t total = 0;
        size_t i = 0;
        for (;; ++i) {
            poll(source.progress);
            archive_entry *entry = nullptr;
            int rc = archive_read_next_header(a,&entry);
            if (rc == ARCHIVE_EOF) break;
            check(rc);
            require(i < MaxFiles,"Too many files in archive.");
            require(!archive_entry_is_encrypted(entry),"Encrypted archives cannot be imported.");
            const auto type = archive_entry_filetype(entry);
            require((type == AE_IFREG || type == AE_IFDIR) && !archive_entry_hardlink(entry) &&
                    !archive_entry_symlink(entry) && !archive_entry_sparse_count(entry),
                    "Archive links and special files cannot be imported.");
            const char *path = archive_entry_pathname_utf8(entry);
            require(path && *path,"Cannot decode archive filename.");
            std::string name(path);
            if (type == AE_IFDIR && (name.back() == '/' || name.back() == '\\')) name.pop_back();
            name = safe(std::move(name));
            const uint64_t size = archive_entry_size(entry);
            require(size < 2*GiB && (total += size) <= 6*GiB,"Mod is too large.");
            if (type == AE_IFDIR) require(!size);
            else {
                require(archive_entry_size_is_set(entry),"Missing archive file size.");
                if (visit(Entry{std::move(name),size,0,i})) continue;
            }
            check(archive_read_data_skip(a));
        }
        require(archive_read_has_encrypted_entries(a) <= 0,"Encrypted archives cannot be imported.");
        check(archive_read_close(a));
        return i;
    }

    void data(const Entry &entry, const ByteSink &sink)
    {
        // Read through the end of each selected member to verify its CRC.
        std::array<unsigned char,65536> bytes;
        unsigned sum = 0;
        for (;;) {
            auto n = archive_read_data(handle.get(),bytes.data(),bytes.size());
            if (n < 0) check(int(n));
            if (!n) break;
            if (entry.checksum) sum = unsigned(crc32(sum,bytes.data(),unsigned(n)));
            sink(bytes.data(),size_t(n));
        }
        require(!entry.checksum || sum == entry.checksum,"RAR content checksum mismatch.");
    }
};
} // namespace

bool readArchive(std::istream &input, uint64_t size, const Bytes &header, Writer &dest)
{
    const bool sfx = executableHeader(header);
    if (!sfx && std::memcmp(header.data(),"Rar!",4) && std::memcmp(header.data(),"7z\xbc\xaf",4))
        return false;
    Bytes prefix;
    if (!sfx) prefix = read(input,0,8);
    const auto &bytes = sfx ? header : prefix;
    std::string_view view(reinterpret_cast<const char *>(bytes.data()),bytes.size());
    size_t start = view.npos;
    Enable enable = nullptr;
    for (auto format : formats) {
        for (auto at=view.find(format.magic); at<start; at=view.find(format.magic,at+1)) {
            const auto after = at+format.magic.size();
            if (!sfx && at != 0) break;
            if (sfx && !startHeader(format.enable,bytes.data()+after,bytes.size()-after)) continue;
            start = at;
            enable = format.enable;
            break;
        }
    }
    if (!enable) return false;
    require(size <= uint64_t(std::numeric_limits<la_int64_t>::max()));
#ifndef _WIN32
    // libarchive converts 7z's UTF-16 names through the calling thread's locale.
    const ScopedUtf8Ctype utf8;
#endif
    Source source{input,dest.progress,la_int64_t(start),la_int64_t(size-start),0,{}};
    const bool rar = enable != archive_read_support_format_7zip;
    std::vector<RarMember> members;
    if (rar) members = rarMembers(input,start,size,enable==archive_read_support_format_rar5,dest.progress);
    std::vector<Entry> files;
    const auto count = Reader(source,enable).walk([&](Entry entry) {
        if (rar) {
            require(entry.offset < members.size() && entry.size == members[entry.offset].size,
                    "Inconsistent RAR member.");
            entry.checksum = members[entry.offset].checksum;
        }
        files.push_back(std::move(entry));
        return false;
    });
    require(!rar || count == members.size(),"Incomplete RAR directory.");
    const bool wrapped = selectDownload(files,sfx);
    if (sfx && enable == archive_read_support_format_rar) selectRarInstallerData(files);

    Reader reader(source,enable);
    auto next = files.begin();
    const auto seen = reader.walk([&](const Entry &entry) {
        if (next == files.end() || entry.offset != next->offset) return false;
        const auto &original = next->sourceName.empty() ? next->name : next->sourceName;
        require(entry.name == original && entry.size == next->size,"Archive changed during import.");
        dest.put(wrapped ? ".installer-data" : next->name,entry.size,
                 [&](const ByteSink &sink){ reader.data(*next,sink); });
        ++next;
        return true;
    });
    require(seen == count && next == files.end(),"Missing archive member.");
    if (wrapped) unpackInstaller(dest);
    return true;
}
} // namespace Mods::Package
