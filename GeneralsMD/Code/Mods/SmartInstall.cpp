// SPDX-License-Identifier: GPL-3.0-or-later
// Smart Install Maker 5.04 as used by Contra 009 Final Patch 3. Cabinet
// offsets include the four-byte MSCF signature omitted from each volume.
#include "ArchiveCodes.h"
#include "Package.h"
#include <iterator>
#include <string_view>

namespace Mods::Package {
namespace {
void check(bool ok)
{
    if (!ok) throw std::runtime_error("Damaged or unsupported Smart Install Maker package.");
}

// Only the data archives enabled for the English, legacy-hotkey configuration.
// generals.ctr is an executable. Other .ctr files include VPN configuration.
constexpr std::string_view selected[] = {
    "!contra009final.ctr", "!contra009final_en.ctr", "!contra009final_engvo.ctr",
    "!contra009final_newmusic.ctr", "!!contra009final_patch1.ctr",
    "!!contra009final_patch1_en.ctr", "!!contra009final_patch1_engvo.ctr",
    "!!!contra009final_patch2.ctr", "!!!contra009final_patch2_en.ctr",
    "!!!contra009final_patch2_engvo.ctr", "!!!contra009final_patch2_gamedata.ctr",
    "!!!!contra009final_patch3.ctr", "!!!!contra009final_patch3_en_legacy.ctr",
    "!!!!contra009final_patch3_engvo.ctr", "!!!!contra009final_patch3_gamedata.ctr"
};

std::string_view field(std::string_view &fields)
{
    auto end = fields.find('\0');
    check(end != fields.npos);
    auto value = fields.substr(0, end);
    fields.remove_prefix(end+1);
    return value;
}

std::vector<std::string> destinations(const Bytes &metadata)
{
    std::string_view fields(reinterpret_cast<const char *>(metadata.data()), metadata.size());
    // This layout has one shortcut and 70 numbered files. Never resolve
    // installer variables or accept arbitrary destinations from the table.
    for (unsigned i = 0; i < 129; ++i) {
        auto value = field(fields);
        if (i == 0) check(value == "Smart Install Maker v. 5.04");
        if (i == 67) check(value == "70");
    }
    std::vector<std::string> names;
    std::set<std::string> seen;
    for (unsigned i = 0; i < 70; ++i) {
        auto path = field(fields);
        check(path.substr(0, 7) == "@$&%04\\" && field(fields) == "2" && field(fields) == "1");
        std::string name(path.substr(7));
        auto lower = key(name);
        if (std::find(std::begin(selected), std::end(selected), lower) != std::end(selected)) {
            check(seen.insert(lower).second);
            names.push_back(name.substr(0, name.size()-4)+".big");
        } else names.emplace_back();
    }
    require(seen.size() == std::size(selected), "Incomplete Contra 009 installation data.");
    return names;
}

struct Part { uint64_t offset; unsigned bytes, blocks; };
struct File { std::string name; unsigned size; };
struct Folder {
    std::vector<Part> parts;
    std::vector<File> files;
    uint64_t bytes = 0;
};

// The first folder of each continuation volume resumes the last folder
// of its predecessor. Continued files have a repeated CFFILE record.
std::vector<Folder> directory(std::istream &in, uint64_t pos, uint64_t end,
                              const std::vector<std::string> &names, Progress &progress)
{
    std::vector<Folder> folders;
    uint64_t total = 0;
    size_t next = 0;
    for (unsigned volume = 0; pos < end; ++volume) {
        poll(&progress);
        check(volume < 1024 && end-pos >= 40);
        auto h = read(in, pos, size_t(std::min<uint64_t>(4096, end-pos)));
        unsigned size = le32(&h[4]), files = le32(&h[12]), count = le16(&h[22]), entries = le16(&h[24]);
        check(size >= 44 && size <= 8388612 && size-4 <= end-pos && le16(&h[20]) == 0x0103 &&
              le16(&h[28]) == 0 && le16(&h[30]) == volume && count >= 1 && count <= 2 && entries &&
              le16(&h[26]) == ((volume ? 1 : 0) | (pos+size-4 < end ? 2 : 0)));
        check(files >= 36+8*count && files <= h.size()+4);
        size_t base = folders.size()-(volume ? 1 : 0);
        unsigned first = 0;
        for (unsigned j = 0; j < count; ++j) {
            auto p = h.data()+(files-4-8*(count-j));
            unsigned start = le32(p), stop = j+1 < count ? le32(p+8) : size;
            // LZX compression (3), window size 2^21, one or more CFDATA records.
            check(le16(p+6) == 0x1503 && le16(p+4) && start >= files && start < stop && stop <= size);
            if (!j) first = start;
            if (!volume || j) folders.emplace_back();
            folders.back().parts.push_back({pos+start-4, stop-start, le16(p+4)});
        }
        check(first <= h.size()+4);
        std::string_view table(reinterpret_cast<const char *>(h.data()+(files-4)), first-files);
        for (unsigned j = 0; j < entries; ++j) {
            check(table.size() >= 17);
            auto p = reinterpret_cast<const unsigned char *>(table.data());
            unsigned length = le32(p), offset = le32(p+4), folder = le16(p+8);
            table.remove_prefix(16);
            auto id = field(table);
            bool before = folder == 0xfffd || folder == 0xffff;
            bool after = folder == 0xfffe || folder == 0xffff;
            check(before == (volume != 0 && j == 0) && after == (pos+size-4 < end && j+1 == entries));
            if (before) folder = 0;
            else if (after) folder = count-1;
            check(folder < count && length && length < 2*GiB);
            Folder &group = folders[base+folder];
            if (before) {
                check(next && id == std::to_string(next-1) && !group.files.empty() &&
                      group.files.back().size == length && uint64_t(offset)+length == group.bytes);
            } else {
                check(next < names.size() && id == std::to_string(next) && offset == group.bytes);
                group.files.push_back({names[next++], length});
                group.bytes += length;
                total += length;
                check(total <= 6*GiB && group.bytes <= GiB);
            }
        }
        check(table.empty());
        pos += size-4;
    }
    check(next == names.size());
    return folders;
}

// LZX packs codes MSB-first into little-endian 16-bit words. Each CAB
// frame ends on a word boundary, even when the LZX block spans frames.
struct Bits {
    const unsigned char *p, *end;
    uint64_t buffer = 0;
    unsigned count = 0;
    unsigned get(unsigned n)
    {
        while (count < n) {
            check(end-p >= 2);
            buffer = (buffer<<16)|le16(p);
            p += 2;
            count += 16;
        }
        count -= n;
        return unsigned(buffer>>count)&((1u<<n)-1);
    }
};

void widths(Bits &bits, unsigned char *out, unsigned size)
{
    // The pretree describes changes to the preceding block's code lengths.
    // Symbols 17 and 18 skip zero runs, 19 repeats a single changed length.
    unsigned char pre[20];
    for (auto &b : pre) b = static_cast<unsigned char>(bits.get(4));
    ArchiveCodes<20> codes;
    codes.build(pre);
    for (unsigned i = 0; i < size;) {
        unsigned sym = codes.read(bits), run = 1, value = 0;
        if (sym == 17) run = 4+bits.get(4);
        else if (sym == 18) run = 20+bits.get(5);
        else {
            if (sym == 19) {
                run = 4+bits.get(1);
                sym = codes.read(bits);
                check(sym <= 16);
            }
            value = (out[i]+17-sym)%17;
        }
        check(i+run <= size);
        std::fill_n(out+i, run, static_cast<unsigned char>(value));
        i += run;
    }
}

class Lzx {
    // With a 21-bit window there are 50 position slots and 8 length codes per slot.
    static constexpr unsigned window = 1u<<21;
    Bytes history = Bytes(window);
    unsigned at = 0, mode = 0, remaining = 0, translation = 0;
    bool pad = false; // uncompressed blocks of odd length include a final pad byte
    unsigned recent[3] = {1, 1, 1};
    unsigned char symbols[656]{}, lengths[249]{};
    ArchiveCodes<656> main;
    ArchiveCodes<249> length;
    ArchiveCodes<8> aligned;

    void begin(Bits &bits)
    {
        mode = bits.get(3);
        remaining = bits.get(24);
        check(mode >= 1 && mode <= 3 && remaining);
        if (mode == 3) {
            pad = (remaining&1) != 0;
            bits.get(bits.count ? bits.count : 16);
            check(bits.end-bits.p >= 12);
            for (auto &offset : recent) { offset = le32(bits.p); bits.p += 4; }
            return;
        }
        if (mode == 2) {
            unsigned char tree[8];
            for (auto &b : tree) b = static_cast<unsigned char>(bits.get(3));
            aligned.build(tree);
        }
        widths(bits, symbols, 256);
        widths(bits, symbols+256, 400);
        widths(bits, lengths, 249);
        main.build(symbols);
        length.build(lengths);
    }

    unsigned distance(Bits &bits, unsigned slot)
    {
        if (slot < 3) {
            std::swap(recent[0], recent[slot]);
            return recent[0];
        }
        // Each slot covers a power-of-two range. Above slot 35 each
        // additional slot covers another 128 KiB of the dictionary.
        unsigned extra = std::min(17u, slot/2-1);
        unsigned offset = ((slot < 36 ? 2+(slot&1) : slot-34)<<extra)-2;
        if (mode == 2 && extra >= 3) {
            offset += bits.get(extra-3)<<3;
            offset += aligned.read(bits);
        } else offset += bits.get(extra);
        recent[2] = recent[1];
        recent[1] = recent[0];
        return recent[0] = offset;
    }

public:
    void unpack(const Bytes &packed, Bytes &frame, unsigned size)
    {
        Bits bits{packed.data(), packed.data()+packed.size()};
        if (!at && bits.get(1)) {
            unsigned high = bits.get(16);
            translation = (high<<16)|bits.get(16);
        }
        unsigned start = at, end = at+size;
        while (at < end) {
            if (!remaining) begin(bits);
            unsigned available = std::min(remaining, end-at);
            if (mode == 3) {
                check(size_t(bits.end-bits.p) >= available);
                std::copy_n(bits.p, available, history.data()+at%window);
                bits.p += available;
                at += available;
                remaining -= available;
                if (!remaining && pad) {
                    check(bits.p < bits.end);
                    ++bits.p;
                }
                continue;
            }
            unsigned symbol = main.read(bits);
            if (symbol < 256) {
                history[at++%window] = static_cast<unsigned char>(symbol);
                --remaining;
            } else {
                unsigned n = 2+(symbol&7);
                if (n == 9) n += length.read(bits);
                unsigned offset = distance(bits, (symbol-256)/8);
                check(n <= available && offset && offset <= window && offset <= at);
                for (unsigned i = 0; i < n; ++i, ++at) history[at%window] = history[(at-offset)%window];
                remaining -= n;
            }
        }
        check(bits.p == bits.end);
        frame.assign(history.data()+start%window, history.data()+start%window+size);
        // Undo the optional Intel E8 preprocessing in the output only.
        if (translation) {
            for (unsigned i = 0; i+10 < size; ++i) {
                if (frame[i] != 0xe8) continue;
                int64_t pos = start+i, value = int32_t(le32(&frame[i+1]));
                if (value >= -pos && value < translation) {
                    uint32_t relative = uint32_t(value >= 0 ? value-pos : value+translation);
                    for (unsigned j = 0; j < 4; ++j) frame[i+1+j] = static_cast<unsigned char>(relative>>(8*j));
                }
                i += 4;
            }
        }
    }
    bool finished() const { return remaining == 0; }
};

uint32_t checksum(const unsigned char *p, unsigned n)
{
    // CAB XORs little-endian words, but folds any tail bytes MSB first.
    uint32_t value = 0, tail = 0;
    while (n >= 4) { value ^= le32(p); p += 4; n -= 4; }
    while (n--) tail = (tail<<8)|*p++;
    return value^tail;
}

// A zero unpacked length indicates a frame split over two cabinets. Keep
// dictionary state across these boundaries and across files in a folder.
class FolderStream {
    std::istream &input;
    const Folder &folder;
    size_t index = 0, cursor = 0, used = 0;
    unsigned blocks = 0;
    uint64_t left;
    Bytes part, packed, frame;
    Lzx lzx;

    void next()
    {
        packed.clear();
        for (;;) {
            if (!blocks) {
                check(index < folder.parts.size() && cursor == part.size());
                const auto &span = folder.parts[index++];
                part = read(input, span.offset, span.bytes);
                blocks = span.blocks;
                cursor = 0;
            }
            check(cursor+8 <= part.size());
            auto h = part.data()+cursor;
            unsigned n = le16(h+4), size = le16(h+6);
            cursor += 8+n;
            --blocks;
            check(n && cursor <= part.size() && packed.size()+n <= 32768+6144);
            require((checksum(h+8, n)^le32(h+4)) == le32(h), "Cabinet checksum mismatch.");
            packed.insert(packed.end(), h+8, h+8+n);
            if (!size) { check(!blocks); continue; }
            check(size == std::min<uint64_t>(left, 32768));
            lzx.unpack(packed, frame, size);
            left -= size;
            used = 0;
            return;
        }
    }
public:
    FolderStream(std::istream &in, const Folder &f) : input(in), folder(f), left(f.bytes) {}
    void consume(unsigned size, const ByteSink &sink)
    {
        while (size) {
            if (used == frame.size()) next();
            auto n = std::min<size_t>(size, frame.size()-used);
            sink(frame.data()+used, n);
            used += n;
            size -= unsigned(n);
        }
    }
    void finish() const
    {
        check(!left && lzx.finished() && !blocks && index == folder.parts.size() &&
              used == frame.size() && cursor == part.size());
    }
};
} // namespace

void smartInstall(std::istream &input, uint64_t size, Writer &dest)
{
    check(size >= 36);
    auto footer = read(input, size-36, 36);
    uint64_t meta = le64(footer.data()), end = le64(&footer[16]), start = le64(&footer[24]);
    check(meta < end && end-meta <= 1024*1024 && end < start && start-end == le64(&footer[8]) &&
          start < size-36 && footer[32] == 1 && footer[33] == 4);
    auto names = destinations(read(input, meta, size_t(end-meta)));
    auto groups = directory(input, start, size-36, names, dest.progress);
    for (const auto &group : groups) {
        FolderStream stream(input, group);
        for (const auto &file : group.files) {
            if (file.name.empty()) {
                stream.consume(file.size,[&](const unsigned char *, size_t) { poll(&dest.progress); });
            } else {
                dest.put(file.name, file.size,[&](const ByteSink &sink) { stream.consume(file.size, sink); });
            }
        }
        stream.finish();
    }
}
} // namespace Mods::Package
