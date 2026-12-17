// SPDX-License-Identifier: GPL-3.0-or-later
// RAR 2.9 LZ blocks. No solid archives, embedded programs or external tools.
#include "ArchiveCodes.h"
#include "Package.h"
#include "ZLib/zlib.h"
#include <cstdlib>
#include <deque>

namespace Mods::Package {
namespace {
void check(bool ok)
{
    if (!ok) throw std::runtime_error("Damaged or unsupported RAR data.");
}
struct Bits {
    std::istream &input;
    size_t left;
    unsigned buffer = 0, count = 0;

    unsigned get(unsigned n)
    {
        while (count < n) {
            check(left > 0);
            int byte = input.get();
            check(byte >= 0);
            --left;
            buffer = (buffer<<8) | unsigned(byte);
            count += 8;
        }
        count -= n;
        return (buffer>>count) & ((1u<<n)-1);
    }
};

// RA3 uses three standard transforms on separate regions of 32 KiB blocks.
// Identify them by size and CRC. Never interpret the embedded instructions.
enum class Transform { Delta, RGB, Audio };
struct Filter {
    size_t start;
    unsigned size, param, red;
    Transform kind;
    void apply(const unsigned char *src, unsigned char *out) const
    {
        const unsigned channels = kind == Transform::RGB ? 3 : param;
        for (unsigned c = 0; c < channels; ++c) {
            int prev = 0, slope = 0, delta[3]{}, weight[3]{}, error[7]{};
            unsigned sample = 0;
            for (unsigned i = c; i < size; i += channels) {
                int prediction = prev;
                unsigned char residual = *src++;
                if (kind == Transform::RGB && i >= param) {
                    // RGB uses a Paeth predictor. param is the scanline stride plus three.
                    int diagonal = out[i-param], above = out[i-param+3];
                    int a = std::abs(above-diagonal), b = std::abs(prev-diagonal);
                    int d = std::abs(prev+above-2*diagonal);
                    if (d < std::min(a, b)) prediction = diagonal;
                    else if (b < a) prediction = above;
                } else if (kind == Transform::Audio) {
                    // The audio predictor adjusts one of three weights every 32 samples.
                    delta[2] = delta[1];
                    delta[1] = slope-delta[0];
                    delta[0] = slope;
                    int correction = 0;
                    int signal = 8*int(int8_t(residual));
                    error[0] += std::abs(signal);
                    for (int j = 0; j < 3; ++j) {
                        correction += weight[j]*delta[j];
                        error[1+j*2] += std::abs(signal-delta[j]);
                        error[2+j*2] += std::abs(signal+delta[j]);
                    }
                    prediction += correction>>3;
                    if (sample++%32 == 0) {
                        int best = int(std::min_element(error, error+7)-error);
                        if (best) {
                            int &w = weight[(best-1)/2];
                            if ((best&1) && w >= -16) --w;
                            if (!(best&1) && w < 16) ++w;
                        }
                        std::fill_n(error, 7, 0);
                    }
                }
                out[i] = static_cast<unsigned char>(prediction-residual);
                slope = int8_t(out[i]-prev);
                prev = out[i];
            }
        }
        if (kind == Transform::RGB) {
            for (unsigned i = red; i+2 < size; i += 3) {
                out[i] += out[i+1];
                out[i+2] += out[i+1];
            }
        }
    }
};

struct Filters {
    struct Program { Transform kind; unsigned size; };
    Program programs[3]{};
    unsigned count = 0, current = 0;
    std::deque<Filter> pending;

    void read(Bits &bits, size_t at, size_t size)
    {
        unsigned flags = bits.get(8), len = (flags&7)+1;
        if (len == 7) len = 7+bits.get(8);
        check((flags&0x18) == 0x10 && (flags&7) != 7 && pending.size() < 128);
        unsigned left = len*8;
        auto read = [&](unsigned n) {
            check(n <= left);
            left -= n;
            return bits.get(n);
        };
        // These transforms need only non-negative 4, 8 or 16 bit arguments.
        auto number = [&]() {
            unsigned prefix = read(2);
            check(prefix < 3);
            unsigned value = read(4u<<prefix);
            check(prefix != 1 || value >= 16);
            return value;
        };
        if (flags&128) {
            unsigned index = number();
            if (!index) count = 0;
            current = index ? index-1 : 0;
        }
        check(current <= count && current < 3);
        auto &p = programs[current];
        size_t start = at+number()+((flags&64) ? 258 : 0);
        if (flags&32) p.size = number();
        check(start < size && p.size && p.size <= size-start && start%32768+p.size <= 32768 &&
              (pending.empty() || start >= pending.back().start+pending.back().size));
        unsigned mask = read(7);
        check(mask == 1 || mask == 3);
        unsigned param = number(), red = mask == 3 ? number() : 0;
        if (current == count) {
            check(flags&32);
            unsigned length = number();
            unsigned char data[216];
            check(length <= sizeof(data));
            for (unsigned i = 0; i < length; ++i) data[i] = static_cast<unsigned char>(read(8));
            auto crc = crc32(0, data, length);
            if (length == 29 && crc == 0x0e06077d) p.kind = Transform::Delta;
            else if (length == 149 && crc == 0x1c2c5dc8) p.kind = Transform::RGB;
            else if (length == 216 && crc == 0xbc85e701) p.kind = Transform::Audio;
            else throw std::runtime_error("Unsupported RAR filter.");
            ++count;
        }
        check(left < 8 && !read(left));
        if (p.kind == Transform::RGB) check(mask == 3 && param >= 6 && red < 3);
        else check(mask == 1 && param && param <= 32);
        pending.push_back({start, p.size, param, red, p.kind});
    }
};

struct Tables {
    ArchiveCodes<299> main;
    ArchiveCodes<60> offsets;
    ArchiveCodes<17> low;
    ArchiveCodes<28> lengths;
    unsigned char widths[404]{};
    unsigned nibble = 0, repeats = 0;

    void read(Bits &bits)
    {
        bits.count = 0;
        if (bits.get(1)) throw std::runtime_error("Unsupported RAR PPM block.");
        if (!bits.get(1)) std::fill_n(widths, 404, 0);
        nibble = repeats = 0;
        unsigned char header[20]{};
        for (unsigned i = 0; i < 20;) {
            auto size = bits.get(4);
            if (size == 15) {
                unsigned zeros = bits.get(4);
                if (zeros) {
                    i += zeros+2;
                    check(i <= 20);
                    continue;
                }
            }
            header[i++] = static_cast<unsigned char>(size);
        }
        ArchiveCodes<20> codes;
        codes.build(header);
        for (unsigned i = 0; i < 404;) {
            unsigned sym = codes.read(bits);
            if (sym < 16) {
                widths[i] = (widths[i]+sym)&15;
                ++i;
            } else {
                unsigned n = (sym&1) ? 11+bits.get(7) : 3+bits.get(3);
                check((sym >= 18 || i) && i+n <= 404);
                std::fill_n(widths+i, n, sym >= 18 ? 0 : widths[i-1]);
                i += n;
            }
        }
        // A single length stream encodes all four alphabets in this order.
        main.build(widths);
        offsets.build(widths+299);
        low.build(widths+359);
        lengths.build(widths+376);
    }

    unsigned distance(Bits &bits)
    {
        auto slot = offsets.read(bits);
        if (slot < 4) return slot+1;
        // Large distances use a separate alphabet for the low four bits.
        unsigned extra = slot < 34 ? slot/2-1 : slot < 48 ? 16 : 18;
        unsigned base = (slot < 34 ? 2+(slot&1) : slot < 48 ? slot-32 : slot-44) << extra;
        if (extra < 4) return 1+base+bits.get(extra);
        base += bits.get(extra-4)<<4;
        if (repeats) --repeats;
        else {
            unsigned value = low.read(bits);
            if (value == 16) repeats = 15;
            else nibble = value;
        }
        return 1+base+nibble;
    }
};
unsigned length(Bits &bits, unsigned slot)
{
    if (slot < 8) return slot;
    unsigned extra = slot/4-1;
    return ((4+(slot&3))<<extra)+bits.get(extra);
}

void decodeRar(std::istream &input, size_t packed, size_t size, const ByteSink &sink, Progress &progress)
{
    Bits bits{input, packed};
    Tables codes;
    constexpr unsigned window = 1u<<22, block = 32768;
    std::vector<unsigned char> buffer(window);
    unsigned last = 0, history[4]{};
    size_t at = 0;
    Filters filters;
    std::vector<unsigned char> output(block);
    auto flush = [&](size_t n) {
        auto base = at-n;
        auto src = &buffer[base%window];
        if (filters.pending.empty() || filters.pending.front().start >= at) return sink(src, n);
        // Matches reference the original, unfiltered dictionary.
        std::copy_n(src, n, output.begin());
        while (!filters.pending.empty() && filters.pending.front().start < at) {
            auto &filter = filters.pending.front();
            check(filter.start >= base && filter.start+filter.size <= at);
            auto offset = filter.start-base;
            filter.apply(src+offset, output.data()+offset);
            filters.pending.pop_front();
        }
        sink(output.data(), n);
    };
    auto append = [&](unsigned char value) {
        buffer[at++%window] = value;
        if (at%block == 0) flush(block);
    };
    codes.read(bits);
    for (;;) {
        unsigned sym = codes.main.read(bits);
        if (sym < 256) {
            check(at < size);
            append(static_cast<unsigned char>(sym));
        } else if (sym == 256) {
            if (bits.get(1)) { poll(&progress); codes.read(bits); continue; }
            bits.get(1);
            check(at == size && !bits.left);
            if (at%block) flush(at%block);
            return;
        } else if (sym == 257) {
            filters.read(bits, at, size);
        } else {
            unsigned index = 3, dist;
            if (sym <= 262) {
                index = sym == 258 ? 0 : sym-259;
                dist = history[index];
                if (sym != 258) last = 2+length(bits, codes.lengths.read(bits));
            } else if (sym <= 270) {
                constexpr unsigned base[] = {1, 5, 9, 17, 33, 65, 129, 193}, extra[] = {2, 2, 3, 4, 5, 6, 6, 6};
                dist = base[sym-263]+bits.get(extra[sym-263]);
                last = 2;
            } else {
                last = 3+length(bits, sym-271);
                dist = codes.distance(bits);
                last += (dist >= 8192)+(dist >= 262144);
            }
            check(dist && dist <= window && dist <= at && last && last <= size-at);
            while (index) { history[index] = history[index-1]; --index; }
            history[0] = dist;
            for (unsigned i = 0; i < last; ++i) append(buffer[(at-dist)%window]);
        }
    }
}
} // namespace

// This single-volume SFX carries one Zero Hour mod. The installer's separate
// script copies already live in the BIG. Ignore all other names and commands.
void rar(std::istream &input, uint64_t start, uint64_t size, Writer &dest)
{
    constexpr char archive[] = "!00_RA3_DataFile_Z0.big";
    bool found = false;
    for (unsigned i = 0; i < MaxFiles; ++i) {
        poll(&dest.progress);
        auto head = read(input, start, 7);
        unsigned type = head[2], flags = le16(&head[3]), length = le16(&head[5]);
        check(length >= 7 && length <= 4096 && start+length <= size);
        auto h = read(input, start, length);
        start += length;
        check((crc32(0, h.data()+2, length-2)&0xffff) == le16(h.data()));
        if (!i) {
            check(type == 0x73 && !(flags&~0x40u) && length == 13);
            continue;
        }
        if (type == 0x7b) {
            check(start == size && !(flags&~0x4000u));
            require(found, "Unsupported RAR installer. Choose an extracted mod folder.");
            return;
        }
        check((type == 0x74 || type == 0x7a) && length >= 32 && (flags&0x8000));
        unsigned packed = le32(&h[7]), bytes = le32(&h[11]), nameLength = le16(&h[26]);
        check(nameLength <= length-32 && start+packed <= size);
        std::string name(h.begin()+32, h.begin()+32+nameLength);
        if (type == 0x74 && key(name) == key(archive)) {
            check(!found && (flags&~0x1000u) == 0x80c0 && h[15] == 2 && h[24] == 29 && h[25] == 0x33);
            found = true;
            dest.put(archive, bytes,[&](const ByteSink &sink) {
                unsigned sum = 0;
                decodeRar(input, packed, bytes,[&](const unsigned char *data, size_t n) {
                    sum = unsigned(crc32(sum, data, unsigned(n)));
                    sink(data, n);
                }, dest.progress);
                require(sum == le32(&h[16]), "RAR content checksum mismatch.");
            });
        }
        start += packed;
    }
    throw std::runtime_error("Too many RAR records.");
}
} // namespace Mods::Package
