// SPDX-License-Identifier: GPL-3.0-or-later
// ZIP method 9. The 64 KiB history, long match 285 and two extra distance
// codes are incompatible with the raw DEFLATE stream handled by zlib.
#include "ArchiveCodes.h"
#include "Package.h"

namespace Mods::Package {
namespace {
void check(bool ok)
{
    require(ok, "Damaged Deflate64 stream.");
}

struct Bits {
    std::streambuf &input;
    size_t left;
    unsigned buffer = 0, count = 0;

    // Fields are little-endian. ArchiveCodes reads the Huffman codes a
    // single bit at a time in transmission order.
    unsigned get(unsigned n)
    {
        while (count < n) {
            check(left != 0);
            int byte = input.sbumpc();
            check(byte >= 0);
            --left;
            buffer |= unsigned(byte) << count;
            count += 8;
        }
        unsigned value = buffer & ((1u << n)-1);
        buffer >>= n;
        count -= n;
        return value;
    }
};

struct Tables {
    ArchiveCodes<288> literals;
    ArchiveCodes<32> distances;

    void fixed()
    {
        unsigned char widths[288];
        std::fill_n(widths,144,8);
        std::fill_n(widths+144,112,9);
        std::fill_n(widths+256,24,7);
        std::fill_n(widths+280,8,8);
        literals.build(widths);
        std::fill_n(widths,32,5);
        distances.build(widths);
    }

    void dynamic(Bits &bits)
    {
        const unsigned nl = bits.get(5)+257, nd = bits.get(5)+1, nc = bits.get(4)+4;
        check(nl <= 286);
        constexpr unsigned order[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
        unsigned char codeWidths[19]{};
        for (unsigned i=0; i<nc; ++i) codeWidths[order[i]] = static_cast<unsigned char>(bits.get(3));
        ArchiveCodes<19> codes;
        codes.build(codeWidths);
        check(codes.complete());
        // Repeats may cross the boundary between alphabets.
        unsigned char widths[288+32]{};
        for (unsigned i=0; i<nl+nd;) {
            unsigned sym = codes.read(bits);
            if (sym < 16) {
                widths[i++] = static_cast<unsigned char>(sym);
                continue;
            }
            unsigned n = sym == 16 ? 3+bits.get(2) : sym == 17 ? 3+bits.get(3) : 11+bits.get(7);
            check((sym != 16 || i) && i+n <= nl+nd);
            std::fill_n(widths+i,n,sym == 16 ? widths[i-1] : 0);
            i += n;
        }
        check(widths[256] != 0);
        distances.build(widths+nl);
        std::fill(widths+nl,widths+288,0);
        literals.build(widths);
        check(literals.complete(true) && distances.complete(true));
    }
};
} // namespace

void deflate64(std::istream &input, size_t packed, size_t size, const ByteSink &sink, Progress &progress)
{
    Bits bits{*input.rdbuf(),packed};
    constexpr size_t window = 65536;
    Bytes history(window);
    size_t at = 0;
    auto emit = [&](unsigned char byte) {
        history[at++ % window] = byte;
        if (at % window == 0) sink(history.data(),window);
    };
    bool final;
    do {
        poll(progress);
        final = bits.get(1) != 0;
        unsigned type = bits.get(2);
        check(type != 3);
        if (!type) {
            bits.get(bits.count); // stored block starts at the next byte
            unsigned n = bits.get(16);
            check((n ^ bits.get(16)) == 0xffff && n <= size-at);
            while (n--) emit(static_cast<unsigned char>(bits.get(8)));
            continue;
        }
        Tables codes;
        if (type == 1) codes.fixed();
        else codes.dynamic(bits);
        for (;;) {
            unsigned sym = codes.literals.read(bits);
            if (sym == 256) break;
            if (sym < 256) {
                check(at < size);
                emit(static_cast<unsigned char>(sym));
                continue;
            }
            check(sym <= 285);
            unsigned length = sym-257;
            if (sym == 285) length = bits.get(16);
            else if (length >= 8) {
                unsigned extra = length/4-1;
                length = ((4+(length&3)) << extra) + bits.get(extra);
            }
            length += 3;
            unsigned distance = codes.distances.read(bits);
            if (distance >= 4) {
                unsigned extra = distance/2-1;
                distance = ((2+(distance&1)) << extra) + bits.get(extra);
            }
            ++distance;
            check(distance <= at && length <= size-at);
            while (length--) emit(history[(at-distance) % window]);
        }
    } while (!final);
    check(at == size && !bits.left);
    if (at % window) sink(history.data(),at % window);
}
} // namespace Mods::Package
