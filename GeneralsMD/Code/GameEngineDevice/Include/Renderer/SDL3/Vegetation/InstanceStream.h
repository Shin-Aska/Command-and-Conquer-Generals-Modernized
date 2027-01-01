#pragma once
#include "VegetationTypes.h"
#include <cassert>
#include <cstring>
#include <stdexcept>

namespace veg {

// Each topology is one dense run in the vertex shader's storage buffer. Keep
// surviving plants in place. When a prefix shrinks, move the last plant of
// that shape into each hole. Draw counts can shrink without a GPU write.
class InstanceStream {
    // A field patch has up to 20 * 20 * 16 tufts. One high bit marks dirty rows.
    static constexpr unsigned LocalBits=13, LocalMask=(1u<<LocalBits)-1;
    static_assert(detail::PATCH_CELLS*detail::PATCH_CELLS*detail::ROUNDS<=1<<LocalBits);
    static constexpr uint32_t Dirty=1u<<31;
    static_assert(BladeSide*BladeSide*detail::DENSE_ROUNDS<=1<<LocalBits);
    struct Source {
        const Plant* data=nullptr; // borrowed only until this frame is packed
        const GrassFade* fade=nullptr;
        uint64_t revision=0;
        unsigned wanted=0;
        std::vector<unsigned> places; // local plant -> row * Shapes + shape
    };
    struct Bucket {
        unsigned base=0;
        std::vector<uint32_t> keys; // row -> patch and local plant
    };
    std::vector<Source> sources;
    std::array<Bucket,Shapes> buckets;
    std::vector<unsigned> active,selected,touched;
    unsigned total=0,extent=0;
    bool full=false;

    Plant plant(uint32_t key) const {
        const Source& s=sources[(key&~Dirty)>>LocalBits];
        assert(s.data && (key&LocalMask)<s.wanted);
        Plant out=s.data[key&LocalMask];
        if(s.fade) s.fade->pack(out,key&LocalMask);
        return out;
    }
    void shrink(Source& source) {
        while(source.places.size()>source.wanted) {
            const unsigned pos=source.places.back(), row=pos/Shapes;
            auto& keys=buckets[pos%Shapes].keys;
            if(row+1!=keys.size()) {
                uint32_t moved=keys.back()&~Dirty;
                sources[moved>>LocalBits].places[moved&LocalMask]=pos;
                keys[row]=moved|Dirty;
                touched.push_back(pos);
            }
            keys.pop_back();
            source.places.pop_back();
        }
    }
    void append(unsigned id,bool rebuild) {
        auto& source=sources[id];
        auto& places=source.places;
        if(places.capacity()<source.wanted) places.reserve(source.wanted+source.wanted/8+4);
        for(unsigned j=unsigned(places.size());j<source.wanted;++j) {
            const unsigned shape=source.data[j].shape();
            auto& keys=buckets[shape].keys;
            const unsigned pos=unsigned(keys.size())*Shapes+shape;
            places.push_back(pos);
            keys.push_back((id<<LocalBits)|j|(rebuild?0:Dirty));
            if(!rebuild) touched.push_back(pos);
        }
    }
    void layout(bool slack,unsigned expected=0) {
        extent=0;
        for(auto& b:buckets) {
            const auto n=unsigned(b.keys.size());
            b.base=extent;
            extent+=n;
            if(slack && n) extent+=n/10+8;
            // Give each observed shape proportional space for the rest of a
            // streamed view. Never transfer an unfilled tail to the GPU.
            if(expected>total && n) extent+=unsigned(uint64_t(n)*(expected-total)/total);
        }
        full=true;
        touched.clear();
        if(expected>total+total/4 && total) {
            full=false;
            for(unsigned k=0;k<Shapes;++k) {
                auto& keys=buckets[k].keys;
                for(unsigned row=0;row<keys.size();++row) {
                    keys[row]&=~Dirty;
                    touched.push_back(row*Shapes+k);
                }
            }
        }
    }
    void rebalance() {
        // Find the nearest valid base, leaving room for all later groups.
        // A small group's growth should not force a full-buffer rewrite.
        unsigned end=0,remaining=total;
        for(unsigned k=0;k<Shapes;++k) {
            auto& b=buckets[k];
            const auto n=unsigned(b.keys.size());
            const unsigned base=std::clamp(b.base,end,extent-remaining);
            if(b.base!=base) {
                const bool right=base>b.base;
                const unsigned shift=right?base-b.base:b.base-base;
                // Preserve the physical slots of the two runs' intersection.
                // Only the wrapped end and previously dirty rows need edits.
                if(shift<n) {
                    auto begin=b.keys.begin();
                    std::rotate(begin,begin+(right?shift:n-shift),b.keys.end());
                }
                for(unsigned i=0;i<n;++i) {
                    auto& key=b.keys[i];
                    const unsigned pos=i*Shapes+k;
                    if(shift<n) sources[(key&~Dirty)>>LocalBits].places[key&LocalMask]=pos;
                    if((key&Dirty) || (right?n-i<=shift:i<shift)) {
                        key|=Dirty;
                        touched.push_back(pos);
                    }
                }
                b.base=base;
            }
            end=base+n;
            remaining-=n;
        }
    }

public:
    void begin(size_t patches) {
        if(sources.empty()) {
            if(patches>Dirty>>LocalBits) throw std::runtime_error("Too many plant patches");
            sources.resize(patches);
        }
        for(unsigned id:active) {
            sources[id].wanted=0;
            sources[id].data=nullptr;
        }
        selected.clear();
        touched.clear();
        full=false;
    }
    void select(unsigned id,const Plant* data,unsigned count,uint64_t revision=0,const GrassFade* fade=nullptr) {
        if(!count) return;
        auto& s=sources[id];
        assert(!s.wanted && count<=LocalMask+1);
        // A slot can be reused for a new terrain patch or rebaked after a building
        // moves. Equal counts need not mean the same roots or even the same shapes.
        if(s.revision!=revision) {
            total-=unsigned(s.places.size());
            shrink(s);
            s.revision=revision;
        }
        s.wanted=count;
        s.data=data;
        s.fade=fade;
        if(fade) {
            assert(fade->count()==count);
            for(unsigned i=fade->firstChanged;i<count && i<s.places.size();++i) {
                const unsigned pos=s.places[i];
                buckets[pos%Shapes].keys[pos/Shapes]|=Dirty;
                touched.push_back(pos);
            }
        }
        selected.push_back(id);
    }
    void finish(bool sorted,unsigned expected=0) {
        unsigned removed=0,added=0;
        for(unsigned id:active) {
            const Source& s=sources[id];
            if(s.places.size()>s.wanted) removed+=unsigned(s.places.size())-s.wanted;
        }
        for(unsigned id:selected) {
            const Source& s=sources[id];
            if(s.wanted>s.places.size()) added+=s.wanted-unsigned(s.places.size());
        }
        if(!added && !removed && touched.empty()) return;
        if(!sorted) std::sort(selected.begin(),selected.end());
        const unsigned previous=total;
        total=previous+added-removed;
        const bool rebuild=!previous || removed>previous/2;
        if(rebuild) for(auto& b:buckets) b.keys.clear();
        for(unsigned id:active) {
            auto& s=sources[id];
            if(rebuild) s.places.clear();
            else shrink(s);
            if(!s.wanted) std::vector<unsigned>().swap(s.places);
        }
        for(unsigned id:selected) append(id,rebuild);
        active.swap(selected);

        if(rebuild) {layout(false,expected);return;}
        if(total>extent) {layout(true,expected);return;}
        rebalance();
        // A row may have been moved repeatedly, removed, or reused in this
        // frame. Emit its final value once, never competing writes to one slot.
        unsigned n=0;
        for(unsigned pos:touched) {
            auto& keys=buckets[pos%Shapes].keys;
            const unsigned row=pos/Shapes;
            if(row>=keys.size() || !(keys[row]&Dirty)) continue;
            keys[row]&=~Dirty;
            touched[n++]=pos;
        }
        touched.resize(n);
        if(n*4>total*3 && !expected) layout(true);
    }
    unsigned base(unsigned shape) const {return buckets[shape].base;}
    unsigned count(unsigned shape) const {return unsigned(buckets[shape].keys.size());}
    unsigned size() const {return total;}
    unsigned span() const {return extent;}
    bool replace() const {return full;}
    unsigned changes() const {return unsigned(touched.size());}
    static constexpr unsigned changeBytes(unsigned n) {
        return ((n+3)/4)*16+n*sizeof(Plant);
    }
    void writeAll(void* dst) {
        std::memset(dst,0,extent*sizeof(Plant));
        for(auto& b:buckets) {
            unsigned offset=b.base;
            for(auto& key:b.keys) {
                key&=~Dirty;
                const Plant row=plant(key);
                std::memcpy(static_cast<uint8_t*>(dst)+offset++*sizeof(Plant),&row,sizeof(Plant));
            }
        }
    }
    void writeChanges(void* dst,unsigned first,unsigned n) const {
        assert(first+n<=changes());
        const unsigned header=(n+3)/4*16;
        auto out=static_cast<uint8_t*>(dst);
        std::memset(out+4*n,0,header-4*n);
        for(unsigned i=0;i<n;++i) {
            const auto pos=touched[first+i],row=pos/Shapes;
            const auto& b=buckets[pos%Shapes];
            uint32_t dest=b.base+row;
            std::memcpy(out+4*i,&dest,4);
            const Plant value=plant(b.keys[row]);
            std::memcpy(out+header+i*sizeof(Plant),&value,sizeof(Plant));
        }
    }
    uint64_t hostBytes() const {
        uint64_t n=sources.capacity()*sizeof(Source)
            +(active.capacity()+selected.capacity()+touched.capacity())*sizeof(unsigned);
        for(auto id:active) n+=sources[id].places.capacity()*sizeof(unsigned);
        for(const auto& b:buckets) n+=b.keys.capacity()*sizeof(uint32_t);
        return n;
    }

    // Verification reads actual device bytes. Check both directions of the
    // mapping, including rows relocated by growth of a neighbouring shape.
    bool matches(const void* bytes,size_t size) const {
        if(size<extent*sizeof(Plant)) return false;
        const auto* data=static_cast<const uint8_t*>(bytes);
        size_t expected=0,actual=0,end=0;
        for(auto id:active) {
            const auto& s=sources[id];
            if(s.wanted!=s.places.size()) return false;
            expected+=s.wanted;
        }
        for(unsigned k=0;k<Shapes;++k) {
            const auto& b=buckets[k];
            if(b.base<end || b.base+b.keys.size()>extent) return false;
            end=b.base+b.keys.size();
            for(unsigned row=0;row<b.keys.size();++row) {
                const auto key=b.keys[row],id=key>>LocalBits,j=key&LocalMask;
                if(id>=sources.size()) return false;
                const auto& s=sources[id];
                if(j>=s.wanted || s.places[j]!=row*Shapes+k || s.data[j].shape()!=k) return false;
                const Plant value=plant(key);
                if(std::memcmp(data+(b.base+row)*sizeof(Plant),&value,sizeof(Plant))) return false;
            }
            actual+=b.keys.size();
        }
        return actual==total && expected==total;
    }
};
} // namespace veg
