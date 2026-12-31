#include "Vegetation/VegetationGpu.h"
#include "Vegetation/VegetationShaders.h"

namespace veg::gpu {

namespace {
void halve(std::vector<Pixel>& src,unsigned w,unsigned h) {
    for(unsigned j=0;j<h/2;++j) for(unsigned i=0;i<w/2;++i) {
        const unsigned a=j*2*w+i*2;
        Pixel result=0;
        for(int shift=0;shift<32;shift+=8) {
            unsigned sum=2;
            for(unsigned k:{a,a+1,a+w,a+w+1}) sum+=(src[k]>>shift)&255;
            result|=(sum>>2)<<shift;
        }
        src[j*w/2+i]=result;
    }
}

} // namespace

Texture Upload::texture(unsigned w,unsigned h,std::vector<Pixel> pixels,unsigned levels,uint64_t* bytes) {
    SDL_GPUTextureCreateInfo desc{};
    desc.type=SDL_GPU_TEXTURETYPE_2D;
    desc.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
    desc.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    desc.width=w;desc.height=h;
    desc.layer_count_or_depth=1;
    desc.num_levels=levels;
    auto tex=take(f,SDL_CreateGPUTexture(f.Device(),&desc));
    for(unsigned level=0;level<levels;level++) {
        unsigned n=w*h*4;
        // Match W3DGrassBuffer::uploadCutout. Downsample premultiplied,
        // then send straight-alpha pixels for the field's cutout test.
        std::vector<Pixel> straight;
        if(levels>1) {
            straight.resize(w*h);
            for(unsigned i=0;i<w*h;++i) {
                unsigned p=pixels[i],a=p>>24;
                if(!a) continue;
                auto channel=[&](int k){return ((p>>k)&255)*255/a;};
                straight[i]=(a<<24)|(channel(16)<<16)|(channel(8)<<8)|channel(0);
            }
        }
        f.Queue_Texture_Upload(tex.get(),level,w,h,upload(straight.empty()?pixels.data():straight.data(),n));
        if(bytes) *bytes+=n;
        if(level+1<levels) halve(pixels,w,h);
        w/=2;h/=2;
    }
    return tex;
}

unsigned SurfaceCache::prepare(SdlGpuFrame& f,const Surface& ground,Float4& marks,bool visible) {
    const auto& bends=ground.bends;
    const bool marked=ground.occupied || !ground.ash.empty() || !ground.wilt.empty() || bends.active();
    if(!marked && texture) {
        // No lasting marks remain. Drop the peak allocation after a
        // large fire even if the window stays open on the same map.
        texture.reset();upload.reset();capacity=height=0;
        source=0;directory.clear();
    }
    active=marked && visible;
    if(!active) return 0;
    const unsigned rows=roundUp(unsigned(ground.pages.size()),Surface::Columns)/Surface::Columns;
    constexpr unsigned side=Surface::AshSide,columns=Width/side;
    static_assert(side==10 && columns==54);
    const unsigned ashRows=(unsigned(ground.ash.size())+columns-1)/columns;
    static_assert(UnitBends::MaxSide<=Width);
    const unsigned afterPages=ground.height+rows*Surface::Side;
    const unsigned reserved=ashRows*side+(ground.wilt.empty()?0:ground.height);
    const unsigned needed=afterPages+bends.maps[0].height+bends.maps[1].height+reserved;
    if(height<needed) {
        // Doubling keeps normalized sample coordinates exactly equivalent
        // across resizes. An arbitrary new height rounds them differently.
        height=128;
        while(height<needed) height*=2;
        SDL_GPUTextureCreateInfo desc{};
        desc.type=SDL_GPU_TEXTURETYPE_2D;
        desc.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
        desc.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        desc.width=Width;desc.height=height;desc.layer_count_or_depth=desc.num_levels=1;
        texture=take(f,SDL_CreateGPUTexture(f.Device(),&desc));
        source=0;
    }
    marks={ground.border*CellSize,1.f/Surface::Size,float(ground.height),1.f/height};
    if(source!=ground.id) {
        versions.fill(0);bendVersions.fill(0);
        revision=directoryVersion=ashVersion=wiltVersion=0;source=ground.id;
        directory.clear();
    }
    if(revision==ground.revision) return 0;
    changed.clear();
    // An active toxin field can allocate this texture before the first
    // terrain stamp. Upload the empty directory too, even at revision 0.
    if(directory.empty() || directoryVersion!=ground.directoryVersion) {
        const unsigned w=ground.width,h=ground.height;
        unsigned top=0,end=h;
        if(!directory.empty()) {
            auto same=[&](unsigned y) {
                return !std::memcmp(ground.directory.data()+y*w,directory.data()+y*w,w*4);
            };
            while(top<end && same(top)) ++top;
            while(end>top && same(end-1)) --end;
        }
        if(end>top) changed.push_back({0,top,w,end-top,w,ground.directory.data()+top*w});
        directory=ground.directory;
    }
    unsigned total=changed.empty()?0:changed.back().size();
    // Grow the snapshots from opposite ends of the gap. Changing one
    // rectangle's bounds leaves the other in place for interpolation.
    for(unsigned i=0;i<bends.maps.size();++i) {
        const auto& map=bends.maps[i];
        const unsigned first=i?height-reserved-map.height:afterPages;
        if(!map.pixels.empty() && (bendRows[i]!=first || bendVersions[i]!=map.version)) {
            changed.push_back({0,first,unsigned(map.width),unsigned(map.height),
                               unsigned(map.width),map.pixels.data()});
            total+=changed.back().size();
        }
        bendRows[i]=first;
        bendVersions[i]=map.version;
    }
    const unsigned row=ground.wilt.empty()?0:height-reserved;
    if(row && (row!=wiltRow || ground.wiltVersion!=wiltVersion)) {
        const unsigned w=ground.width,h=ground.height;
        changed.push_back({0,row,w,h,w,ground.wilt.data()});
        total+=changed.back().size();
    }
    wiltRow=row;
    wiltVersion=ground.wiltVersion;
    // Fallout grows up from the bottom. Adding a transient page cannot move
    // an old scar, and a track crossing it never uploads its pixels again.
    if(ashVersion!=ground.ashVersion) {
        for(unsigned n=0;n<ground.ash.size();++n) {
            const auto& tile=ground.ash[n];
            if(tile.version<=ashVersion) continue;
            changed.push_back({n%columns*side,height-(1+n/columns)*side,side,side,side,tile.pixels.data()});
            total+=changed.back().size();
        }
        ashVersion=ground.ashVersion;
    }
    for(unsigned n=0;n<ground.pages.size();++n) {
        const auto& page=ground.pages[n];
        if(page.index<0 || versions[n]==page.version) continue;
        constexpr unsigned side=Surface::Side;
        unsigned x=n%Surface::Columns*side,y=ground.height+n/Surface::Columns*side;
        if(versions[n] && versions[n]==page.previous) {
            changed.push_back({x+page.x0,y+page.y0,unsigned(page.x1-page.x0),unsigned(page.y1-page.y0),side,
                page.pixels.data()+page.y0*side+page.x0});
        } else changed.push_back({x,y,side,side,side,page.pixels.data()});
        total+=changed.back().size();
        versions[n]=page.version;
    }
    directoryVersion=ground.directoryVersion;revision=ground.revision;
    if(!total) return 0;
    if(capacity<total) {
        capacity=roundUp(total,65536);
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;info.size=capacity;
        upload=take(f,SDL_CreateGPUTransferBuffer(f.Device(),&info));
    }
    auto* dst=static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(f.Device(),upload.get(),true));
    require(dst!=nullptr,"Map ground marks");
    for(const auto& r:changed) {
        if(r.w==r.stride) {std::memcpy(dst,r.start,r.size());dst+=r.size();}
        else for(unsigned j=0;j<r.h;++j) {
            std::memcpy(dst,r.start+j*r.stride,r.w*4);dst+=r.w*4;
        }
    }
    SDL_UnmapGPUTransferBuffer(f.Device(),upload.get());
    auto* cmd=SDL_AcquireGPUCommandBuffer(f.Device());
    require(cmd!=nullptr,"Ground mark transfer");
    auto* copy=SDL_BeginGPUCopyPass(cmd);
    if(!copy) {
        SDL_CancelGPUCommandBuffer(cmd);
        throw std::runtime_error("Cannot start ground mark copy pass");
    }
    auto region=[&](unsigned at,unsigned x,unsigned y,unsigned w,unsigned h){
        SDL_GPUTextureTransferInfo src{upload.get(),at,w,h};
        SDL_GPUTextureRegion target{texture.get(),0,0,x,y,0,w,h,1};
        SDL_UploadToGPUTexture(copy,&src,&target,false);
    };
    unsigned offset=0;
    for(const auto& r:changed) {
        region(offset,r.x,r.y,r.w,r.h);
        offset+=r.size();
    }
    SDL_EndGPUCopyPass(copy);
    require(SDL_SubmitGPUCommandBuffer(cmd),"Submit ground marks");
    return total;
}
void PlantBuffer::initScatter() {
    std::vector<unsigned char> code;
    std::string error;
    SDL3_StorageLayout layout;
    if(!SDL3_Compile_HLSL_To_SPIRV(shader::scatter,SDL3_ShaderStage::Compute,code,error))
        throw std::runtime_error("Instance update shader: "+error);
    auto compute=SDL3_Create_Storage_Compute_Pipeline(f.Device(),code,layout,error);
    if(!compute) throw std::runtime_error("Instance update pipeline: "+error);
    scatter=take(f,compute);
}
void PlantBuffer::initTemplates() {
    // Zero is reserved for the two-triangle field tuft in the live renderer.
    std::vector<uint16_t> indices{0,1,3,0,3,2};
    groups[0]={0,6};
    for(unsigned k=0;k<Shapes;++k) {
        // Only tall fields bend each blade independently. Other styles have
        // a fixed mask and only flowers, grain and dry stalks can have heads.
        unsigned style=k&7,shapeMask=(k>>3)&31;
        if(k!=fp::ROW_CROP && (!style || style>fp::DRY_GRASS || (style<fp::FLOWERS && k>=256) ||
            (style!=fp::TALL_FIELD && shapeMask!=(style==fp::WOODLAND?3u:0u)))) continue;
        auto pattern=templateIndices(k);
        groups[k].first=unsigned(indices.size());
        groups[k].count=unsigned(pattern.size());
        indices.insert(indices.end(),pattern.begin(),pattern.end());
    }
    uint64_t n=0;
    templates=copy(indices,SDL_GPU_BUFFERUSAGE_INDEX,1,n);
    indexBytes=unsigned(n);
}

// The frame uploader always cycles a buffer and writes from byte zero.
// A sparse batch must preserve the rest of storage. Submit its copy and
// compute pass together, after the preceding frame and before this draw.
// Only the scratch upload cycles. No extra GPU wait is needed.
void PlantBuffer::applyEdits(unsigned n,unsigned bytes) {
    // Reuse a small device-side buffer for larger edits, one dispatch at
    // a time. Only the staging buffer needs room for the entire batch.
    constexpr unsigned chunk=4096;
    const auto maxBytes=InstanceStream::changeBytes(chunk);
    if(scratch<std::min(maxBytes,bytes)) {
        scratch=roundUp(std::min(maxBytes,bytes),8192);
        changes=buffer(SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,scratch);
    }
    if(transferSize<bytes) {
        transferSize=roundUp(bytes,8192);
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size=transferSize;
        transfer=take(f,SDL_CreateGPUTransferBuffer(f.Device(),&info));
    }
    auto* dst=static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(f.Device(),transfer.get(),true));
    require(dst!=nullptr,"Map plant edits");
    for(unsigned first=0;first<n;first+=chunk)
        stream.writeChanges(dst+InstanceStream::changeBytes(first),first,std::min(chunk,n-first));
    SDL_UnmapGPUTransferBuffer(f.Device(),transfer.get());

    auto* cmd=SDL_AcquireGPUCommandBuffer(f.Device());
    require(cmd!=nullptr,"Plant edit command buffer");
    for(unsigned first=0;first<n;first+=chunk)
        scatterChunk(cmd,InstanceStream::changeBytes(first),std::min(chunk,n-first));
    require(SDL_SubmitGPUCommandBuffer(cmd),"Submit plant edits");
}

void PlantBuffer::scatterChunk(SDL_GPUCommandBuffer* cmd,unsigned offset,unsigned n) {
    auto* copy=SDL_BeginGPUCopyPass(cmd);
    if(!copy) {
        SDL_CancelGPUCommandBuffer(cmd);
        throw std::runtime_error("Plant edit copy pass failed");
    }
    const SDL_GPUTransferBufferLocation src{transfer.get(),offset};
    const SDL_GPUBufferRegion region{changes.get(),0,InstanceStream::changeBytes(n)};
    SDL_UploadToGPUBuffer(copy,&src,&region,offset==0);
    SDL_EndGPUCopyPass(copy);

    const uint32_t params[4]={n,0,0,0};
    SDL_PushGPUComputeUniformData(cmd,0,params,sizeof(params));
    SDL_GPUStorageBufferReadWriteBinding output{};
    output.buffer=storage.get();
    auto* pass=SDL_BeginGPUComputePass(cmd,nullptr,0,&output,1);
    if(!pass) {
        SDL_CancelGPUCommandBuffer(cmd);
        throw std::runtime_error("Plant edit compute pass failed");
    }
    SDL_BindGPUComputePipeline(pass,scatter.get());
    auto* input=changes.get();
    SDL_BindGPUComputeStorageBuffers(pass,0,&input,1);
    SDL_DispatchGPUCompute(pass,(n+63)/64,1,1);
    SDL_EndGPUComputePass(pass);
}


PlantBuffer::Update PlantBuffer::updatePlants() {
    Update result{};
    if(!stream.size()) return result;
    if(!templates) initTemplates();
    if(stream.span()>capacity) {
        capacity=roundUp(stream.span(),512);
        storage=buffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ|SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,
                       capacity*sizeof(Plant));
    }
    if(stream.replace()) {
        result.replacements=1;
        result.instanceBytes=stream.span()*sizeof(Plant);
        uint32_t start;
        auto* dst=f.Upload_Space(result.instanceBytes,start);
        require(dst!=nullptr,"Instance upload");
        stream.writeAll(dst);
        f.Queue_Buffer_Upload(storage.get(),start,result.instanceBytes);
    } else if(stream.changes()) {
        result.edits=stream.changes();
        result.instanceBytes=InstanceStream::changeBytes(result.edits);
        applyEdits(result.edits,result.instanceBytes);
    }
    return result;
}
} // namespace veg::gpu
