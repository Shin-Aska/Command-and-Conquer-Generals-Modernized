// SPDX-License-Identifier: GPL-3.0-or-later
#include "Package.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string_view>
#ifdef NOMINMAX
#undef NOMINMAX // The W3D headers supply their own definition.
#endif
#include "w3d_file.h"

namespace Mods {
namespace {
using View = std::string_view;

// Read only the directly nested W3D chunks we need. An unfamiliar layout or a
// bad length means no match, never an import failure or a partial match.
template<class T>
bool unpack(View bytes, T &value)
{
    if (bytes.size() != sizeof(T)) return false;
    std::memcpy(&value,bytes.data(),sizeof(T));
    return true;
}

std::vector<View> chunks(View bytes, uint32_t type)
{
    std::vector<View> found;
    while (!bytes.empty()) {
        uint32_t header[2];
        if (!unpack(bytes.substr(0,8),header)) return {};
        bytes.remove_prefix(8);
        const auto length = header[1] & 0x7fffffffu;
        if (length > bytes.size()) return {};
        if (header[0] == type) found.push_back(bytes.substr(0,length));
        bytes.remove_prefix(length);
    }
    return found;
}

View single(View bytes, uint32_t type)
{
    const auto matches = chunks(bytes,type);
    return matches.size() == 1 ? matches.front() : View{};
}

std::string nameOf(View bytes)
{
    auto end = bytes.find('\0');
    return end == View::npos ? std::string() : key(std::string(bytes.substr(0,end)));
}

bool textureFile(View file)
{
    const auto dot = file.find_last_of('.');
    return dot != file.npos && (file.substr(dot) == ".tga" || file.substr(dot) == ".dds");
}

// A tile may be a subdivided grid or a thin box. Require a broad, nearly
// horizontal footprint for these layouts so a fountain or prop cannot match.
bool surfaceTile(const W3dMeshHeader3Struct &header)
{
    return header.NumTris >= 2 && header.NumVertices >= 4 &&
           header.Max.X - header.Min.X >= 100.f && header.Max.Y - header.Min.Y >= 100.f &&
           header.Max.Z >= header.Min.Z && header.Max.Z - header.Min.Z <= 1.f;
}

bool surfaceGeometry(View mesh, const W3dMeshHeader3Struct &header, bool tile)
{
    if (!tile && (header.NumTris != 2 || header.NumVertices < 4 || header.NumVertices > 6 ||
        !(header.Max.Z >= header.Min.Z && header.Max.Z-header.Min.Z < .1f) ||
        !(header.Max.X > header.Min.X && header.Max.Y > header.Min.Y))) return false;
    auto vertices = single(mesh,W3D_CHUNK_VERTICES);
    if (vertices.size() != size_t(header.NumVertices) * sizeof(W3dVectorStruct)) return false;
    unsigned corners = 0;
    while (!vertices.empty()) {
        W3dVectorStruct v;
        if (!unpack(vertices.substr(0,sizeof(v)),v) ||
            !(v.X >= header.Min.X && v.X <= header.Max.X && v.Y >= header.Min.Y && v.Y <= header.Max.Y &&
              v.Z >= header.Min.Z && v.Z <= header.Max.Z)) return false;
        // Quads can duplicate vertices and grids can add interior vertices.
        // Both must actually reach all four corners of the reported bounds.
        if ((v.X == header.Min.X || v.X == header.Max.X) && (v.Y == header.Min.Y || v.Y == header.Max.Y))
            corners |= 1u << ((v.X == header.Max.X ? 1 : 0) + (v.Y == header.Max.Y ? 2 : 0));
        else if (!tile) return false;
        vertices.remove_prefix(sizeof(v));
    }
    return corners == 15;
}

bool waterName(const std::string &name)
{
    return name.find("water") != name.npos || name.find("ocean") != name.npos;
}

bool bumpShader(View shaders, View pass)
{
    uint32_t id;
    if (!unpack(single(pass,W3D_CHUNK_SHADER_IDS),id) || id >= shaders.size()/sizeof(W3dShaderStruct)) return false;
    W3dShaderStruct shader;
    return unpack(shaders.substr(id*sizeof(shader),sizeof(shader)),shader) &&
           (shader.PriGradient == W3DSHADER_PRIGRADIENT_BUMPENVMAP ||
            shader.PriGradient == W3DSHADER_PRIGRADIENT_BUMPENVMAPLUMINANCE);
}

WaterOverlay identifyMesh(const std::string &name, View mesh, bool tiled)
{
    W3dMeshHeader3Struct header;
    if (!unpack(single(mesh,W3D_CHUNK_MESH_HEADER3),header)) return {};
    const bool tile = surfaceTile(header);
    if ((tiled && !tile) || !surfaceGeometry(mesh,header,tile)) return {};
    const auto part = nameOf({header.MeshName,sizeof(header.MeshName)});
    const auto parent = nameOf({header.ContainerName,sizeof(header.ContainerName)});
    if (part.empty() || (parent.empty() ? part : parent) != name) return {};
    const bool reflection = part == "reflection" || isReduxWaterOverlay(name.c_str()) ||
        (name.find("refl") != name.npos && (name.find("water") != name.npos || name.find("ocn") != name.npos));

    W3dMaterialInfoStruct info;
    if (!unpack(single(mesh,W3D_CHUNK_MATERIAL_INFO),info) || !info.PassCount || info.PassCount > 4) return {};
    const auto passes = chunks(mesh,W3D_CHUNK_MATERIAL_PASS);
    const auto shaders = single(mesh,W3D_CHUNK_SHADERS);
    const auto textures = chunks(single(mesh,W3D_CHUNK_TEXTURES),W3D_CHUNK_TEXTURE);
    const auto materials = chunks(single(mesh,W3D_CHUNK_VERTEX_MATERIALS),W3D_CHUNK_VERTEX_MATERIAL);
    if (passes.size() != info.PassCount || textures.size() != info.TextureCount ||
        materials.size() != info.VertexMaterialCount ||
        (!shaders.empty() && shaders.size() != size_t(info.ShaderCount) * sizeof(W3dShaderStruct))) return {};

    bool water = false, projected = false, bumpSurface = false;
    for (const auto pass : passes) {
        uint32_t material;
        W3dVertexMaterialStruct vertex;
        if (!unpack(single(pass,W3D_CHUNK_VERTEX_MATERIAL_IDS),material) || material >= materials.size() ||
            !unpack(single(materials[material],W3D_CHUNK_VERTEX_MATERIAL_INFO),vertex)) return {};
        const auto stages = chunks(pass,W3D_CHUNK_TEXTURE_STAGE);
        if (stages.size() > 2) return {};
        const bool bump = (vertex.Attributes & W3DVERTMAT_STAGE0_MAPPING_MASK) == W3DVERTMAT_STAGE0_MAPPING_BUMPENV;
        std::string texture[2];
        for (unsigned j = 0; j < stages.size(); ++j) {
            uint32_t id;
            if (!unpack(single(stages[j],W3D_CHUNK_TEXTURE_IDS),id) || id >= textures.size()) return {};
            texture[j] = nameOf(single(textures[id],W3D_CHUNK_TEXTURE_NAME));
            if (texture[j].empty()) return {};
            // Lava and other effects reuse water reflection maps as their
            // distortion input. That input alone says nothing about the surface.
            if (j != 0 || !bump || texture[j].find("refl") == std::string::npos)
                water |= waterName(texture[j]);
        }
        if (!bump || stages.size() != 2 || !textureFile(texture[0]) || !textureFile(texture[1])) continue;

        // Keep the original screen-quad signature. On a broad surface
        // the bound shader identifies EnvBump regardless of how the mod
        // generates coordinates for the second texture (sky, ripples, etc.).
        const bool bound = bumpShader(shaders,pass);
        if ((shaders.empty() || bound) &&
            (vertex.Attributes & W3DVERTMAT_STAGE1_MAPPING_MASK) == W3DVERTMAT_STAGE1_MAPPING_SCREEN)
            projected = true;
        if (tile && bound) bumpSurface = true;
    }
    // Sky-only reflections sometimes have no water texture at all. Require
    // a water surface name as well as the geometry and the bound shader.
    if (bumpSurface && (water || waterName(name) || name.compare(0,3,"wtr") == 0))
        return {info.PassCount,true,true};
    if (!water || !(reflection || (projected && passes.size() > 1))) return {};
    return {info.PassCount,projected || isReduxWaterOverlay(name.c_str()),projected};
}

WaterOverlay identify(const std::string &name, View bytes)
{
    const auto meshes = chunks(bytes,W3D_CHUNK_MESH);
    const bool tiled = meshes.size() > 1;
    WaterOverlay result;
    for (const auto mesh : meshes) {
        // Only a whole decorative surface may be hidden. One reflecting
        // submesh must never hide a building or a boat that contains it.
        const auto tile = identifyMesh(name,mesh,tiled);
        if (!tile.layers || (tiled && !tile.envBump)) return {};
        if (tile.layers > result.layers) result = tile;
    }
    return result;
}
} // namespace

// The two Redux releases and GeneralsZH_forGenerals use the same additive
// skylight quad. Other mods ship unrelated models also named BloomBox.
bool Package::bloomBoxPlane(const Bytes &bytes)
{
    const auto mesh = single({reinterpret_cast<const char *>(bytes.data()),bytes.size()},W3D_CHUNK_MESH);
    W3dMeshHeader3Struct header;
    W3dShaderStruct shader;
    if (!unpack(single(mesh,W3D_CHUNK_MESH_HEADER3),header) ||
        nameOf({header.ContainerName,sizeof(header.ContainerName)}) != "bloombox" ||
        !surfaceGeometry(mesh,header,false) ||
        !unpack(single(mesh,W3D_CHUNK_SHADERS),shader) || shader.DestBlend != W3DSHADER_DESTBLENDFUNC_ONE)
        return false;
    const auto texture = single(single(mesh,W3D_CHUNK_TEXTURES),W3D_CHUNK_TEXTURE);
    const auto pass = single(mesh,W3D_CHUNK_MATERIAL_PASS);
    uint32_t shaderId, textureId;
    return nameOf(single(texture,W3D_CHUNK_TEXTURE_NAME)) == "skylight.tga" &&
           unpack(single(pass,W3D_CHUNK_SHADER_IDS),shaderId) && shaderId == 0 &&
           unpack(single(single(pass,W3D_CHUNK_TEXTURE_STAGE),W3D_CHUNK_TEXTURE_IDS),textureId) && textureId == 0;
}

bool Package::waterSurfaceCandidate(std::istream &input, uint64_t offset, size_t size)
{
    // Skip the hierarchy and animation tables without loading them. Only
    // the first mesh header is needed to rule out most large models.
    for (unsigned i=0; i<8 && size >= 8; ++i) {
        const auto chunk = read(input,offset,(std::min)(size,16+sizeof(W3dMeshHeader3Struct)));
        const auto type = le32(chunk.data());
        const size_t length = le32(chunk.data()+4) & 0x7fffffffu;
        if (length > size-8) return false;
        if (type == W3D_CHUNK_MESH) {
            W3dMeshHeader3Struct header;
            if (length < 8+sizeof(header) || le32(chunk.data()+8) != W3D_CHUNK_MESH_HEADER3 ||
                le32(chunk.data()+12) != sizeof(header)) return false;
            std::memcpy(&header,chunk.data()+16,sizeof(header));
            return surfaceTile(header);
        }
        offset += 8+length;
        size -= 8+length;
    }
    return false;
}

// The Redux wheel exporters lost the final damage suffix in the 16-byte name
// fields. Give the damaged set its own hierarchy, mesh containers and HLOD.
// Only rewrite those fields, leaving subobjects, textures and geometry intact.
bool Package::renameReduxWheel(std::string &data, const std::string &original, const std::string &replacement)
{
    if (original.size() != W3D_NAME_LEN - 1 || replacement.size() != original.size()) return false;
    const View file(data);
    const auto hierarchy = single(single(file,W3D_CHUNK_HIERARCHY),W3D_CHUNK_HIERARCHY_HEADER);
    const auto hlod = single(file,W3D_CHUNK_HLOD);
    const auto header = single(hlod,W3D_CHUNK_HLOD_HEADER);
    const auto meshes = chunks(file,W3D_CHUNK_MESH);
    const auto parts = chunks(single(hlod,W3D_CHUNK_HLOD_LOD_ARRAY),W3D_CHUNK_HLOD_SUB_OBJECT);
    if (meshes.empty() || meshes.size() != parts.size()) return false;

    std::vector<size_t> fields;
    auto field = [&](View chunk, size_t offset, char separator = '\0') {
        const auto value = chunk.substr(offset,W3D_NAME_LEN);
        if (value.size() != W3D_NAME_LEN || value.back() != separator ||
            key(std::string(value.substr(0,original.size()))) != original) return false;
        fields.push_back(size_t(value.data() - file.data()));
        return true;
    };
    if (hierarchy.size() != sizeof(W3dHierarchyStruct) || header.size() != sizeof(W3dHLodHeaderStruct) ||
        !field(hierarchy,offsetof(W3dHierarchyStruct,Name)) ||
        !field(header,offsetof(W3dHLodHeaderStruct,Name)) ||
        !field(header,offsetof(W3dHLodHeaderStruct,HierarchyName))) return false;
    for (auto mesh : meshes) {
        const auto info = single(mesh,W3D_CHUNK_MESH_HEADER3);
        if (info.size() != sizeof(W3dMeshHeader3Struct) ||
            !field(info,offsetof(W3dMeshHeader3Struct,ContainerName))) return false;
    }
    for (auto part : parts) {
        if (part.size() != sizeof(W3dHLodSubObjectStruct) ||
            !field(part,offsetof(W3dHLodSubObjectStruct,Name),'.')) return false;
    }
    for (auto offset : fields)
        std::memcpy(data.data()+offset,replacement.data(),replacement.size());
    return true;
}

void Mount::indexWaterModel(const std::string &name, const std::vector<unsigned char> &bytes)
{
    // An overriding loose file may no longer be a water model.
    waterModels.erase(name);
    if (bytes.empty()) return;
    const auto model = identify(name,{reinterpret_cast<const char *>(bytes.data()),bytes.size()});
    if (model.layers) waterModels.emplace(name,model);
}

WaterOverlay Mount::waterModel(const char *model) const
{
    if (waterModels.empty() || !model) return {};
    char name[W3D_NAME_LEN];
    size_t n = 0;
    while (model[n]) {
        if (n == sizeof(name)-1) return {};
        const char c = model[n];
        name[n++] = c >= 'A' && c <= 'Z' ? char(c + ('a'-'A')) : c;
    }
    const auto found = waterModels.find(View(name,n));
    return found == waterModels.end() ? WaterOverlay{} : found->second;
}

bool Mount::hideWaterModel(const char *model, bool modern) const
{
    if (!modern && water == WaterRendering::Enabled) return false;
    // Retain the known-package fallback for variants outside the bounded art scan.
    if (replaceWaterOverlays(modern) && isReduxWaterOverlay(model)) return true;
    return !waterModels.empty() && waterModel(model).hide(water,modern);
}

WaterOverlay Mount::waterSummary() const
{
    WaterOverlay summary;
    for (const auto &item : waterModels) {
        summary.layers = (std::max)(summary.layers,item.second.layers);
        summary.replaceModern |= item.second.replaceModern;
        summary.envBump |= item.second.envBump;
    }
    return summary;
}
} // namespace Mods
