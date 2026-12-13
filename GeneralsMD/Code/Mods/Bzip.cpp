// SPDX-License-Identifier: GPL-3.0-or-later
// Bounded, read-only decoder for Clickteam's ordinary (non-randomized) BZh streams.
// Keep the importer identical on Windows and POSIX, including standalone packages.
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <istream>
#include <stdexcept>
#include <vector>

namespace Mods {
namespace {
void check(bool ok)
{
    if (!ok) throw std::runtime_error("Damaged or unsupported bzip2 stream.");
}

struct Bits {
    std::istream &input;
    size_t left;
    uint64_t buffer = 0;
    int count = 0;

    uint32_t get(int n)
    {
        while (count < n) {
            check(left != 0);
            --left;
            int byte = input.get();
            check(byte >= 0);
            buffer = (buffer << 8) | unsigned(byte);
            count += 8;
        }
        count -= n;
        return uint32_t(buffer >> count) & uint32_t((uint64_t(1) << n) - 1);
    }
};

// Canonical Huffman codes of lengths 1..20. Each selector chooses 50 symbols.
struct Codes {
    unsigned first[21]{}, start[21]{}, counts[21]{}, symbols[258]{};
    void read(Bits &bits, unsigned size)
    {
        int len = bits.get(5);
        unsigned lengths[258];
        for (unsigned i = 0; i < size; ++i) {
            for (;;) {
                check(len >= 1 && len <= 20);
                if (!bits.get(1)) break;
                len += bits.get(1) ? -1 : 1;
            }
            lengths[i] = len;
            ++counts[len];
        }
        unsigned at = 0;
        for (unsigned n = 1; n <= 20; ++n) {
            first[n] = 2 * (first[n-1] + counts[n-1]);
            check(first[n] + counts[n] <= (1u << n));
            start[n] = at;
            for (unsigned j = 0; j < size; ++j)
                if (lengths[j] == n) symbols[at++] = j;
        }
    }
    unsigned decode(Bits &bits) const
    {
        unsigned code = 0;
        for (int n = 1; n <= 20; ++n) {
            code = code * 2 + bits.get(1);
            if (code - first[n] < counts[n])
                return symbols[start[n] + code - first[n]];
        }
        throw std::runtime_error("Invalid bzip2 Huffman code.");
    }
};

unsigned char front(unsigned char *table, unsigned i)
{
    unsigned char byte = table[i];
    std::move_backward(table, table + i, table + i + 1);
    table[0] = byte;
    return byte;
}

uint32_t crc(const std::vector<unsigned char> &bytes)
{
    static const auto table = [] {
        std::array<uint32_t, 256> entries{};
        for (unsigned i = 0; i < 256; ++i) {
            uint32_t v = i << 24;
            for (int j = 0; j < 8; ++j)
                v = (v << 1) ^ ((v >> 31) ? 0x04c11db7u : 0);
            entries[i] = v;
        }
        return entries;
    }();
    uint32_t v = ~0u;
    for (unsigned char b : bytes) v = (v << 8) ^ table[(v >> 24) ^ b];
    return ~v;
}

void block(Bits &bits, unsigned limit, size_t available, std::vector<unsigned char> &output)
{
    check(bits.get(1) == 0);
    unsigned row = bits.get(24);
    unsigned mask = bits.get(16), size = 0;
    unsigned char alphabet[256];
    for (unsigned i = 0; i < 16; ++i)
        if (mask & (0x8000u >> i))
            for (unsigned j = 0; j < 16; ++j)
                if (bits.get(1)) alphabet[size++] = static_cast<unsigned char>(i * 16 + j);
    unsigned groups = bits.get(3), selectors = bits.get(15);
    check(size && groups >= 2 && groups <= 6 && selectors && selectors <= 18002);
    unsigned char order[] = {0,1,2,3,4,5};
    std::vector<unsigned char> select(selectors);
    for (auto &id : select) {
        unsigned i = 0;
        while (bits.get(1)) check(++i < groups);
        id = front(order, i);
    }
    Codes tables[6];
    for (unsigned i = 0; i < groups; ++i) tables[i].read(bits, size + 2);
    std::vector<unsigned char> last;
    last.reserve(limit);
    unsigned weight = 1;
    for (unsigned pos = 0; ; ++pos) {
        check(pos / 50 < selectors);
        unsigned sym = tables[select[pos / 50]].decode(bits);
        if (sym == size + 1) break;
        if (sym < 2) {
            unsigned run = weight * (sym + 1);
            check(run <= limit - last.size());
            last.insert(last.end(), run, alphabet[0]);
            weight *= 2;
        } else {
            check(last.size() < limit);
            last.push_back(front(alphabet, sym - 1));
            weight = 1;
        }
    }
    // Invert the Burrows-Wheeler transform, then undo the first run-length pass.
    check(row < last.size());
    unsigned base[257]{};
    for (auto b : last) ++base[b + 1];
    for (unsigned k = 1; k < 257; ++k) base[k] += base[k-1];
    std::vector<unsigned> next(last.size());
    for (unsigned k = 0; k < last.size(); ++k) next[base[last[k]]++] = k;
    output.clear();
    int previous = -1, repeats = 0;
    for (size_t k = 0; k < last.size(); ++k) {
        row = next[row];
        unsigned char b = last[row];
        if (repeats == 4) {
            check(b <= available - output.size());
            output.insert(output.end(), b, static_cast<unsigned char>(previous));
            previous = -1;
            repeats = 0;
        } else {
            check(output.size() < available);
            output.push_back(b);
            repeats = b == previous ? repeats + 1 : 1;
            previous = b;
        }
    }
    check(repeats != 4);
}
} // namespace

void decodeBzip(std::istream &source, size_t packed, size_t bytes,
                const std::function<void(const unsigned char *, size_t)> &write)
{
    Bits bits{source, packed};
    check(bits.get(24) == 0x425a68);
    unsigned factor = bits.get(8) - '0';
    check(factor >= 1 && factor <= 9);
    uint32_t combined = 0;
    std::vector<unsigned char> output;
    for (;;) {
        uint32_t tag = bits.get(24), tail = bits.get(24), checksum = bits.get(32);
        if (tag == 0x177245 && tail == 0x385090) {
            check(combined == checksum && !bytes && !bits.left);
            return;
        }
        check(tag == 0x314159 && tail == 0x265359);
        block(bits, factor * 100000, bytes, output);
        check(crc(output) == checksum);
        combined = ((combined << 1) | (combined >> 31)) ^ checksum;
        write(output.data(), output.size());
        bytes -= output.size();
    }
}
} // namespace Mods
