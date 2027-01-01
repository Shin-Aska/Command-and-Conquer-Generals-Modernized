#pragma once

#include "VegetationSurface.h"
#include "InstanceStream.h"
#include "SdlGpuFrame.h"
#include "sdl3shadercompile.h"
#include "sdl3storage.h"
#include <SDL3/SDL.h>
#include <memory>
#include <string>

namespace veg::gpu {
struct Retire {
    SdlGpuFrame* frame=nullptr;
    void operator()(SDL_GPUBuffer* ptr) const {frame->Release_After_Batch(nullptr,ptr);}
    void operator()(SDL_GPUTexture* ptr) const {frame->Release_After_Batch(ptr,nullptr);}
    void operator()(SDL_GPUShader* ptr) const {SDL_ReleaseGPUShader(frame->Device(),ptr);}
    void operator()(SDL_GPUSampler* ptr) const {SDL_ReleaseGPUSampler(frame->Device(),ptr);}
    void operator()(SDL_GPUGraphicsPipeline* ptr) const {SDL_ReleaseGPUGraphicsPipeline(frame->Device(),ptr);}
    void operator()(SDL_GPUComputePipeline* ptr) const {SDL_ReleaseGPUComputePipeline(frame->Device(),ptr);}
    void operator()(SDL_GPUTransferBuffer* ptr) const {SDL_ReleaseGPUTransferBuffer(frame->Device(),ptr);}
};
template<typename T> using Resource=std::unique_ptr<T,Retire>;
using Buffer=Resource<SDL_GPUBuffer>;
using Texture=Resource<SDL_GPUTexture>;
using Program=Resource<SDL_GPUGraphicsPipeline>;

struct Float4 {float x,y,z,w;};

constexpr unsigned roundUp(unsigned size,unsigned step) {return (size+step-1)/step*step;}
inline void require(bool ok,const std::string& msg) {
    if(!ok) throw std::runtime_error(msg+" ("+SDL_GetError()+")");
}

// SDL retains GPU references beyond submission. Before submission we retire
// replaced buffers through the frame, so recordings never reference freed data.
template<typename T> Resource<T> take(SdlGpuFrame& f,T* ptr) {
    if(!ptr) throw std::runtime_error(std::string("SDL GPU creation failed: ")+SDL_GetError());
    return Resource<T>(ptr,Retire{&f});
}

inline Resource<SDL_GPUShader> compile(SdlGpuFrame& f,const std::string& source,bool vs,bool storage) {
    std::string log;
    std::vector<unsigned char> code;
    if(!SDL3_Compile_HLSL_To_SPIRV(source,vs,code,log))
        throw std::runtime_error("HLSL compile failed: "+log);
    SDL3_StorageLayout layout{};
    auto ptr=storage?SDL3_Create_Storage_Graphics_Shader(f.Device(),code,SDL3_ShaderStage::Vertex,layout,log):
                     SDL3_Create_Shader(f.Device(),code,vs,log);
    if(!ptr) throw std::runtime_error("Shader creation failed: "+log);
    return take(f,ptr);
}

struct Upload {
    explicit Upload(SdlGpuFrame& frame):f(frame) {}
    SdlGpuFrame& f;
    uint32_t upload(const void* data,unsigned bytes) {
        uint32_t offset;
        auto ptr=f.Upload_Space(roundUp(bytes,4),offset);
        require(ptr!=nullptr,"Upload arena");
        std::memcpy(ptr,data,bytes);
        std::memset(ptr+bytes,0,roundUp(bytes,4)-bytes);
        return offset;
    }

    Buffer buffer(unsigned usage,unsigned bytes) {
        SDL_GPUBufferCreateInfo info{};
        info.size=roundUp(bytes,4);
        info.usage=usage;
        return take(f,SDL_CreateGPUBuffer(f.Device(),&info));
    }

    template<typename T> Buffer copy(const std::vector<T>& data,unsigned usage,unsigned step,uint64_t& total) {
        const unsigned n=unsigned(data.size()),size=roundUp(roundUp(n,step)*sizeof(T),4);
        auto result=buffer(usage,size);
        unsigned bytes=n*sizeof(T);
        f.Queue_Buffer_Upload(result.get(),upload(data.data(),bytes),roundUp(bytes,4));
        total+=size;
        return result;
    }

    Texture texture(unsigned w,unsigned h,std::vector<Pixel> pixels,unsigned levels=1,uint64_t* bytes=nullptr);
    struct Stream {
        Buffer buffer;
        std::vector<uint8_t> previous;
        unsigned capacity=0;
    };
    template<typename T> bool stage(Stream& recordsGpu,const std::vector<T>& records) {
        if(records.empty()) return false;
        unsigned count=unsigned(records.size()*sizeof(T));
        if(recordsGpu.previous.size()==count && !std::memcmp(recordsGpu.previous.data(),records.data(),count)) return false;
        if(recordsGpu.capacity<count) {
            recordsGpu.capacity=roundUp(count,4096);
            recordsGpu.buffer=buffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,recordsGpu.capacity);
        }
        f.Queue_Buffer_Upload(recordsGpu.buffer.get(),upload(records.data(),count),count);
        recordsGpu.previous.resize(count);
        std::memcpy(recordsGpu.previous.data(),records.data(),count);
        return true;
    }


};

struct SurfaceCache {
    static constexpr unsigned Width=Surface::Side*Surface::Columns;
    Texture texture;
    Resource<SDL_GPUTransferBuffer> upload;
    unsigned height=0,capacity=0;
    uint64_t source=0;
    uint64_t revision=0,directoryVersion=0,ashVersion=0,wiltVersion=0;
    unsigned wiltRow=0;
    std::array<unsigned,2> bendRows{};
    std::array<uint64_t,2> bendVersions{};
    std::array<uint64_t,Surface::MaxPages> versions{};
    struct Rect {
        unsigned x,y,w,h,stride;
        const Pixel* start;
        unsigned size() const {return w*h*4;}
    };
    std::vector<Rect> changed;
    std::vector<Pixel> directory;
    bool active=false;
    unsigned bytes() const {return Width*height*4;}
    template<class Patch> static bool touches(const Surface& s,const Patch& p) {
        const int lastY=std::min(s.height-1,(p.y+p.side)/Surface::Cells);
        const int lastX=std::min(s.width-1,(p.x+p.side)/Surface::Cells);
        for(int j=p.y/Surface::Cells;j<=lastY;++j)
            for(int i=p.x/Surface::Cells;i<=lastX;++i)
                if(s.directory[j*s.width+i]) return true;
        return false;
    }
    unsigned prepare(SdlGpuFrame& f,const Surface& ground,Float4& marks,bool visible);
};

struct Group {unsigned first,count;};
struct PlantBuffer : Upload {
    explicit PlantBuffer(SdlGpuFrame& frame):Upload(frame) {}
    struct Update {unsigned replacements,instanceBytes,edits;};
    Buffer templates,storage;
    unsigned indexBytes=0,capacity=0;
    std::array<Group,Shapes> groups{};
    InstanceStream stream;
    Resource<SDL_GPUComputePipeline> scatter;
    Resource<SDL_GPUTransferBuffer> transfer;
    Buffer changes;
    unsigned scratch=0,transferSize=0;
    void initScatter();
    Update updatePlants();
private:
    void initTemplates();
    void applyEdits(unsigned n,unsigned bytes);
    void scatterChunk(SDL_GPUCommandBuffer* cmd,unsigned offset,unsigned n);
};
} // namespace veg::gpu
