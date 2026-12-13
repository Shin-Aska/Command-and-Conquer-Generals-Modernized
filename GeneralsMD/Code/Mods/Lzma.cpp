// SPDX-License-Identifier: GPL-3.0-or-later
// Narrow decoder for Inno Setup's raw LZMA1/LZMA2 blocks. Only lc=3, lp=0,
// pb=2 (properties 0x5d) are accepted. All distances, sizes and models are
// bounded independently of the installer and no executable filtering is used.
#include "Lzma.h"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace Mods {
namespace {
using Buffer = std::vector<unsigned char>;
using Prob = uint16_t;
void check(bool ok)
{
    if (!ok) throw std::runtime_error("Damaged or unsupported Inno compression.");
}

class Range {
    const unsigned char *p, *end;
    uint32_t width = ~0u, code = 0;
    void shift()
    {
        check(p < end);
        code = (code << 8) | *p++;
    }
    void normalize()
    {
        if (width < (1u << 24)) {
            width <<= 8;
            shift();
        }
    }
public:
    Range(const unsigned char *input, size_t length) : p(input), end(input + length)
    {
        check(length >= 5 && !*p++);
        for (int i=0; i<4; ++i) shift();
    }
    unsigned bit(Prob &prob)
    {
        uint32_t split = (width >> 11) * prob;
        unsigned digit = code >= split;
        if (digit) {
            code -= split;
            width -= split;
            prob -= prob >> 5;
        } else {
            width = split;
            prob += (2048 - prob) >> 5;
        }
        normalize();
        return digit;
    }
    unsigned tree(Prob *probs, unsigned bits)
    {
        unsigned node = 1;
        for (unsigned i=0; i<bits; ++i) node = node*2 + bit(probs[node]);
        return node - (1u << bits);
    }
    unsigned reverse(Prob *probs, unsigned bits)
    {
        unsigned node = 1, value = 0;
        for (unsigned i=0; i<bits; ++i) {
            unsigned b = bit(probs[node]);
            node = node*2 + b;
            value |= b << i;
        }
        return value;
    }
    uint32_t direct(unsigned bits)
    {
        uint32_t v = 0;
        while (bits--) {
            width >>= 1;
            v <<= 1;
            if (code >= width) { ++v; code -= width; }
            normalize();
        }
        return v;
    }
    bool finished() const { return p == end && code == 0; }
};

// Each probability starts at one half. Separate trees encode runs from the
// distance history and runs introducing a new distance.
template<size_t N> struct Model : std::array<Prob,N> {
    Model() { this->fill(1024); }
};
struct Length {
    Model<2> choice;
    Model<8> low[4], mid[4];
    Model<256> high;
    unsigned read(Range &r, unsigned pos)
    {
        if (!r.bit(choice[0])) return 2+r.tree(low[pos].data(),3);
        if (!r.bit(choice[1])) return 10+r.tree(mid[pos].data(),3);
        return 18+r.tree(high.data(),8);
    }
};
struct State {
    Model<4> match[12], shortRep[12];
    Model<12> repeat, first, second, third;
    Model<768> literals[8];
    Model<64> slots[4];
    Model<32> special[10];
    Model<16> align;
    Length length, repeatLength;
    uint32_t distance[4]{};
    unsigned state = 0;

    uint32_t offset(Range &r, unsigned n)
    {
        unsigned slot = r.tree(slots[std::min(n-2,3u)].data(),6);
        if (slot < 4) return slot;
        unsigned extra = slot/2 - 1;
        unsigned base = (2u | (slot&1)) << extra;
        if (slot < 14) return base + r.reverse(special[slot-4].data(),extra);
        return base + (r.direct(extra-4) << 4) + r.reverse(align.data(),4);
    }
};

class History {
    Buffer dictionary;
    size_t used = 0;
    std::unique_ptr<State> context;
    unsigned char previous(uint32_t distance) const
    {
        check(distance < used && distance < dictionary.size());
        return dictionary[(used-1-distance)%dictionary.size()];
    }
public:
    explicit History(size_t capacity) : dictionary(capacity) {}
    void clear() { used = 0; context.reset(); }
    void reset() { context = std::make_unique<State>(); }
    void append(Buffer &out, unsigned char byte)
    {
        dictionary[used++%dictionary.size()] = byte;
        out.push_back(byte);
    }
    void unpack(Range &r, Buffer &out, size_t limit, bool terminated)
    {
        check(bool(context));
        auto &s = *context;
        auto &state = s.state;
        auto &rep = s.distance;
        while (out.size() < limit) {
            unsigned pos = used & 3;
            if (!r.bit(s.match[state][pos])) {
                auto &model = s.literals[used ? previous(0)>>5 : 0];
                unsigned node = 1;
                if (state >= 7) {
                    unsigned prediction = previous(rep[0]);
                    while (node < 256) {
                        unsigned guess = (prediction >> 7) & 1;
                        prediction <<= 1;
                        unsigned b = r.bit(model[256+(guess<<8)+node]);
                        node = node*2+b;
                        if (guess != b) break;
                    }
                }
                while (node < 256) node = node*2 + r.bit(model[node]);
                append(out,static_cast<unsigned char>(node));
                state = state < 4 ? 0 : state < 10 ? state-3 : state-6;
                continue;
            }
            unsigned n;
            if (!r.bit(s.repeat[state])) {
                n = s.length.read(r,pos);
                auto distance = s.offset(r,n);
                if (distance == UINT32_MAX) {
                    check(terminated && r.finished());
                    return;
                }
                rep[3]=rep[2]; rep[2]=rep[1]; rep[1]=rep[0]; rep[0]=distance;
                state = state < 7 ? 7 : 10;
            } else {
                if (!r.bit(s.first[state])) {
                    if (!r.bit(s.shortRep[state][pos])) {
                        state = state < 7 ? 9 : 11;
                        append(out,previous(rep[0]));
                        continue;
                    }
                } else {
                    unsigned index = !r.bit(s.second[state]) ? 1 : 2+r.bit(s.third[state]);
                    auto distance = rep[index];
                    while (index) { rep[index]=rep[index-1]; --index; }
                    rep[0] = distance;
                }
                n = s.repeatLength.read(r,pos);
                state = state < 7 ? 8 : 11;
            }
            check(n <= limit-out.size());
            while (n--) append(out,previous(rep[0]));
        }
        check(!terminated && r.finished());
    }
};
} // namespace

Buffer unpackHeader(const unsigned char *data, size_t length)
{
    check(length > 5 && data[0]==0x5d && data[1]==0 && data[2]==0 && data[3]==32 && data[4]==0);
    Range range(data+5,length-5);
    History history(2*1024*1024);
    history.reset();
    Buffer result;
    history.unpack(range,result,16*1024*1024,true);
    return result;
}

class SolidStream::Decoder : public History {
public:
    explicit Decoder(size_t n) : History(n) {}
};

SolidStream::SolidStream(std::istream &input, unsigned dictionary) : stream(input)
{
    check(dictionary <= 28);
    decoder = std::make_unique<Decoder>((2u+(dictionary&1))<<(dictionary/2+11));
}
SolidStream::~SolidStream() = default;

void SolidStream::chunk()
{
    auto byte = [&]() -> unsigned {
        int v = stream.get();
        check(v >= 0);
        return unsigned(v);
    };
    auto length = [&]() { unsigned high=byte(); return 1+(high<<8)+byte(); };
    bytes.clear();
    cursor = 0;
    unsigned control = byte();
    if (control==1 || control >= 224) decoder->clear();
    if (control == 1 || control == 2) {
        for (unsigned n=length(); n; --n) decoder->append(bytes,static_cast<unsigned char>(byte()));
        return;
    }
    check(control >= 128);
    unsigned size = ((control&31)<<16) + length();
    Buffer packed(length());
    if (control >= 192) check(byte() == 0x5d);
    if (control >= 160) decoder->reset();
    check(bool(stream.read(reinterpret_cast<char *>(packed.data()),packed.size())));
    Range range(packed.data(),packed.size());
    decoder->unpack(range,bytes,size,false);
}

void SolidStream::until(size_t end, const std::function<void(const unsigned char *, size_t)> &sink)
{
    check(position <= end && end <= 6ull*1024*1024*1024);
    while (position < end) {
        if (cursor == bytes.size()) chunk();
        size_t amount = std::min(bytes.size()-cursor,end-position);
        sink(bytes.data()+cursor,amount);
        position += amount;
        cursor += amount;
    }
}
} // namespace Mods
