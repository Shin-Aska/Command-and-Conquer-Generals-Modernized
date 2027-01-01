// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <functional>
#include <istream>
#include <memory>
#include <vector>

namespace Mods {
// Inno's metadata uses independent raw LZMA streams. A data chunk may
// share a dictionary across several files, including ones we skip.
std::vector<unsigned char> unpackHeader(const unsigned char *data, size_t length);

class SolidStream {
    class Decoder;
    std::unique_ptr<Decoder> decoder;
    std::istream &stream;
    std::vector<unsigned char> bytes;
    size_t position = 0, cursor = 0;
    void chunk();
public:
    // LZMA2 has a dictionary selector and individually sized blocks.
    SolidStream(std::istream &input, unsigned dictionary);
    // LZMA1 has one bounded stream for the entire chunk.
    SolidStream(std::istream &input, size_t packed, size_t unpacked);
    ~SolidStream();
    void until(size_t end, const std::function<void(const unsigned char *, size_t)> &sink);
    void finishLzma1();
};
}
