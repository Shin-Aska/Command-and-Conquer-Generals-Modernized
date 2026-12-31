// Copyright 2026 Generals Modernized contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

struct IDirect3DDevice9;
struct IDirect3DVertexBuffer9;

// W3D uses one bone per vertex. The device only borrows these inputs during
// Compute. The output has the existing 44-byte XYZNDUV2 stream layout.
namespace Skinning {
constexpr unsigned Stride = 44;
struct Bone { float rows[12]; };
struct Source {
    uint64_t id;
    unsigned vertices;
    const void *positions, *normals;
    const uint16_t *links;
    const unsigned *diffuse;
    const void *uv0, *uv1;
};
struct Stream {
    void *buffer = nullptr;
    unsigned offset = 0;
};
struct CpuUpload {
    const void *data;
    unsigned vertices;
    Stream *output;
};
struct Job {
    Source source;
    const Bone *pose;
    unsigned bones;
    Stream *output;
};

// Only the currently bound dynamic VB may be redirected. A batch can mix
// GPU skins, small CPU meshes and temporary geometry used for LOD morphs.
struct Range {
    unsigned base, count;
    Stream stream;
};
struct Binding {
    IDirect3DVertexBuffer9 *owner = nullptr;
    const Range *ranges = nullptr;
    unsigned count = 0;

    Stream find(IDirect3DVertexBuffer9 *vb, unsigned base, unsigned first, unsigned vertices) const
    {
        if (vb && vb == owner) {
            for (unsigned i = 0; i < count; ++i) {
                const auto &r = ranges[i];
                if (r.base == base && first <= r.count && vertices <= r.count - first)
                    return r.stream;
            }
        }
        return {};
    }
};

struct Frame {
    uint64_t picture, device, scene;
};
class GpuCache;
Frame CurrentFrame(IDirect3DDevice9 *device, unsigned renderFrame);
const char *Shader();
void Compute(IDirect3DDevice9 *device, const Job *jobs, unsigned count);
void Upload(IDirect3DDevice9 *device, const CpuUpload *jobs, unsigned count);
void Bind(IDirect3DDevice9 *device, const Binding &binding);
void Presented(GpuCache *cache);
}
