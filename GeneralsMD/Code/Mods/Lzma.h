// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <functional>
#include <istream>
#include <memory>
#include <vector>

namespace Mods {
// Inno's metadata uses independent raw LZMA streams. Its file data is one
// sequential LZMA2 stream with a shared dictionary, even for skipped files.
std::vector<unsigned char> unpackHeader(const unsigned char *data, size_t length);

class SolidStream {
    class Decoder;
    std::unique_ptr<Decoder> decoder;
    std::istream &stream;
    std::vector<unsigned char> bytes;
    size_t position = 0, cursor = 0;
    void chunk();
public:
    SolidStream(std::istream &input, unsigned dictionary);
    ~SolidStream();
    void until(size_t end, const std::function<void(const unsigned char *, size_t)> &sink);
};
}
