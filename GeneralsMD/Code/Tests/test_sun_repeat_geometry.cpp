#include "Platform/SunRepeatGeometryFast.h"
#include "../GameEngine/Include/Common/Errors.h"
#include <cstdio>
#include <cstdint>
#include <iostream>
#include <cstdlib>
#include <new>
#include <vector>
static size_t allocations = 0;
static bool refuseEngineAllocation = false;
void *operator new(size_t size) { ++allocations; if(refuseEngineAllocation){refuseEngineAllocation=false;throw ERROR_OUT_OF_MEMORY;} if (void *p = std::malloc(size ? size : 1)) return p; throw std::bad_alloc(); }
// OptionalAllocation uses the nothrow overload. The MinGW runtime DLL's copy
// can bypass the test executable's custom operator new and its failure probe.
void *operator new(size_t size, const std::nothrow_t &) noexcept {
    try { return ::operator new(size); } catch (...) { return nullptr; }
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, size_t) noexcept { std::free(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { std::free(p); }
// Checks stay active in the normal Release test build.
#define CHECK(condition) do { \
    if (!(condition)) { \
        std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #condition); \
        std::abort(); \
    } \
} while (0)
using namespace SunRepeatGeometry;
int main() {
    {
        float vertices[18] = {};
        uint16_t first[] = {0,1,2,3,4,5};
        uint16_t later[] = {65535,65535,65535,0,1,2,3,4,5};
        View a{vertices,sizeof(vertices),12,reinterpret_cast<uint8_t*>(first),sizeof(first),2,0,6,1,4,false};
        View b=a; b.Indices=reinterpret_cast<uint8_t*>(later); b.IndexBytes=sizeof(later); b.Start=3;
        unsigned path = 99;
        const size_t before = allocations;
        CHECK(ProveFast(&a,1,&b,1,&path)==Proven && path==IdenticalIndexStream);
        CHECK(allocations==before); // header path allocates no sort or descriptor scratch
        CHECK(ProveFast(&a,1,&b,1,&path,true)==Proven && path==IdenticalIndexStream); // original oracle
        first[0]=later[3]=6; // identical bytes alone cannot admit invalid referenced vertices
        CHECK(ProveFast(&a,1,&b,1,&path)==Format);
        first[0]=later[3]=0;
        b.VertexBytes=24; CHECK(ProveFast(&a,1,&b,1,&path)==Format); b.VertexBytes=sizeof(vertices);
        later[3]=1; later[4]=2; later[5]=0; // cyclic rotations stay conservative
        CHECK(ProveFast(&a,1,&b,1,&path)==Geometry && path==SortedIndexSuperset);
        later[3]=0; later[4]=1; later[5]=2;
        b.Count=3; CHECK(ProveFast(&a,1,&b,1,&path)==Proven && path==SortedIndexSuperset);
        b.Count=6; b.Start=99; CHECK(ProveFast(&a,1,&b,1,&path)==Format); b.Start=3;
        b.VertexIdentity=later; CHECK(ProveFast(&a,1,&b,1,&path)==Geometry); b.VertexIdentity=vertices;
        later[3]=3; CHECK(ProveFast(&a,1,&b,1,&path)==Geometry); later[3]=0;
        uint32_t wide[]={0,1,2,3,4,5};
        b.Indices=reinterpret_cast<uint8_t*>(wide); b.IndexBytes=sizeof(wide); b.IndexSize=4; b.Start=0;
        CHECK(ProveFast(&a,1,&b,1,&path)==Proven && path==SortedIndexSuperset);
        b=a; b.Count=a.Count=65536*3+3; b.IndexBytes=a.IndexBytes=uint64_t(a.Count)*2;
        CHECK(ProveFast(&a,1,&b,1,&path)==Bound); // budgets before memcmp or any index read
    }

    {
        // A later material pass can point at the same triangle above 16 bits.
        // Equal low bits on a different vertex must never discard a shadow.
        constexpr unsigned first = 65538;
        std::vector<uint32_t> stream(first + 6);
        for (unsigned i = 0; i < 6; ++i) stream[first + i] = 65536 + i % 3;
        View a{stream.data(), (65536u + 3) * 12, 12, reinterpret_cast<const uint8_t *>(stream.data()),
            stream.size() * sizeof(uint32_t), 4, first, 3, 1, 4, false};
        View b = a;
        b.Start += 3;
        unsigned path;
        CHECK(ProveFast(&a, 1, &b, 1, &path, true) == Proven && path == IdenticalIndexStream);
        stream[b.Start] = 0;
        CHECK(ProveFast(&a, 1, &b, 1, &path) == Geometry && path == SortedIndexSuperset);
        stream[a.Start] = stream[b.Start] = 65539;
        CHECK(ProveFast(&a, 1, &b, 1) == Format);
    }

    // Two primary triangles and their per-pass copies share the physical VB;
    // primary categories may be partitioned and indexed from other buffers.
    float vertices[18] = {};
    uint16_t indices[] = {0,1,2, 3,4,5, 3,4,5, 0,1,2};
    View primary{vertices, sizeof(vertices), 12, reinterpret_cast<uint8_t*>(indices), sizeof(indices), 2,0,6,1,4,false};
    View secondary=primary; secondary.Start=6;
    CHECK(ProveFast(&primary,1,&secondary,1)==Proven);
    // Coverage subset and repeated triangles are safe in min-depth composition.
    secondary.Count=3; CHECK(ProveFast(&primary,1,&secondary,1)==Proven);
    View partitioned[]={primary,primary}; partitioned[0].Count=3; partitioned[1].Start=3; partitioned[1].Count=3;
    CHECK(ProveFast(partitioned,2,&secondary,1)==Proven);
    refuseEngineAllocation=true;CHECK(ProveFast(partitioned,2,&secondary,1)==Allocation);CHECK(!refuseEngineAllocation);
    CHECK(ProveFast(partitioned,2,&secondary,1)==Proven);
    // Nearer authored geometry uses different vertices: do not call it redundant.
    secondary.Start=0; primary.Count=3; primary.Start=3;
    CHECK(ProveFast(&primary,1,&secondary,1)==Geometry);
    primary.Start=0; secondary.Cull=2; CHECK(ProveFast(&primary,1,&secondary,1)==Geometry);
    secondary=primary; secondary.Depth=8; CHECK(ProveFast(&primary,1,&secondary,1)==Format);
    secondary=primary; secondary.Strip=true; CHECK(ProveFast(&primary,1,&secondary,1)==Format);
    secondary=primary; secondary.Stride=16; CHECK(ProveFast(&primary,1,&secondary,1)==Geometry);
    secondary=primary; secondary.VertexIdentity=indices; CHECK(ProveFast(&primary,1,&secondary,1)==Geometry);
    secondary=primary; secondary.Start=99; CHECK(ProveFast(&primary,1,&secondary,1)==Format);
    secondary=primary; uint16_t reversed[]={2,1,0}; secondary.Indices=reinterpret_cast<uint8_t*>(reversed); secondary.IndexBytes=sizeof(reversed); secondary.Start=0;
    CHECK(ProveFast(&primary,1,&secondary,1)==Geometry);
    // Current bytes are reread on every call. No pointer-key proof survives mutation.
    indices[0]=5; secondary=primary; secondary.Start=9;
    CHECK(ProveFast(&primary,1,&secondary,1)==Geometry);
    indices[0]=0; CHECK(ProveFast(&primary,1,&secondary,1)==Proven);
    // Counterexample: near primary; farther ALWAYS; equal near secondary.
    auto draw=[](float depth,float source,unsigned function){return function==8 || source<=depth ? source:depth;};
    float full=draw(draw(draw(1,.25f,4),.75f,8),.25f,4);
    float omitted=draw(draw(1,.25f,4),.75f,8);
    CHECK(full!=omitted); CHECK(!MonotoneDepth(8)); CHECK(MonotoneDepth(2)&&MonotoneDepth(4));
    std::cout << "PASS fast identity/no-allocation/crosscheck/invalid-identical/rotation/width/budget plus repeat geometry: equal, subset, partition, nearer, cull, depth, strip, stride, ownership, bounds, winding, mutation, intervening ALWAYS\n";
}
