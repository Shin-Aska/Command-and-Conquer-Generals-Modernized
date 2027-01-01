// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
#include <stdexcept>

namespace Mods::Package {
// Canonical Huffman codes for LZX and Deflate64. Missing codes (including an
// empty secondary alphabet) are only valid if never used.
template<unsigned N> class ArchiveCodes {
    unsigned first[17]{}, count[17]{}, start[17]{};
    uint16_t symbols[N]{};
public:
    void build(const unsigned char *lengths)
    {
        std::fill_n(count, 17, 0u);
        for (unsigned i = 0; i < N; ++i) {
            if (lengths[i] > 16) throw std::runtime_error("Invalid code length.");
            if (lengths[i]) ++count[lengths[i]];
        }
        unsigned next[17]{};
        for (unsigned n = 1; n <= 16; ++n) {
            first[n] = 2*(first[n-1]+count[n-1]);
            if (first[n]+count[n] > (1u<<n)) throw std::runtime_error("Invalid Huffman table.");
            next[n] = start[n] = start[n-1]+count[n-1];
        }
        for (unsigned i = 0; i < N; ++i)
            if (lengths[i]) symbols[next[lengths[i]]++] = uint16_t(i);
    }
    // Deflate requires a complete tree except for a single one-bit code
    // or an unused distance alphabet. Other formats allow missing codes.
    bool complete(bool allowTrivial = false) const
    {
        const unsigned used = first[16]+count[16];
        return used == (1u<<16) || (allowTrivial && used == (count[1]<<15));
    }
    template<class Bits> unsigned read(Bits &bits) const
    {
        unsigned code = 0;
        for (unsigned n = 1; n <= 16; ++n) {
            code = code*2 + bits.get(1);
            if (code-first[n] < count[n]) return symbols[start[n]+code-first[n]];
        }
        throw std::runtime_error("Invalid Huffman code.");
    }
};
} // namespace Mods::Package
