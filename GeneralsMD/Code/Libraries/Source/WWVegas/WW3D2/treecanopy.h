// Copyright 2026 Generals Modernized contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <string_view>
#include <vector>

// Model-local geometry. UVs use W3D file coordinates (V increases upwards).
// The generator has no renderer, asset manager, filesystem or game RNG dependencies.
namespace TreeCanopy {
struct Point { float x, y, z; };
struct Vertex {
	Point p, normal;
	float u, v;
	unsigned color = 0xffffffff;
	bool cutout = false;
};
struct Mesh {
	std::vector<Vertex> vertices;
	std::vector<std::array<unsigned,3>> faces;
};
constexpr unsigned MaxTriangles = 200;
// An animated model or prop may contain just a few rigid tree meshes.
bool hasEmbeddedTrees(std::string_view model);
const char *embeddedProfile(std::string_view model, std::string_view mesh, std::string_view texture);
bool build(std::string_view name, const Mesh &source, Mesh &out, bool hasCutoutMask=true);
bool buildPalm(const Mesh &source, const Mesh *coarse, Mesh &out);
// Prepare a culled draw for animated leaves. Returns zero without changing
// the mesh, or the number of paired triangles at the start of the face list.
// Each pair is two front triangles followed by their reverses. The remaining
// original faces come next, then their reverses for two-sided rendering.
unsigned buildMovingLeaves(Mesh &mesh);
}
