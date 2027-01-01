// Copyright 2026 Generals Modernized contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// No WW3D ownership crosses the thread boundary. All geometry is in the original
// vertex's bone space. An index in a generated level always identifies a source
// vertex, including its exact material attributes and bone assignment.
namespace AutoMeshLOD {
constexpr int FullGeometry = 4;
constexpr unsigned MaxLevels = 4;
using Index = uint32_t;
using Triangle = std::array<Index, 3>;
struct Point {
	float x, y, z;
};
struct Vertex {
	Point position, normal;
	float uv[4];
	uint32_t color[2];
	uint32_t bone;
};
struct Source {
	std::vector<Vertex> vertices;
	std::vector<Triangle> triangles;
};
struct Level {
	// Source indices, in ascending order to keep the skin fill grouped by bone.
	std::vector<Index> vertices;
	std::vector<Triangle> triangles;
	// Index in the preceding (finer) level. Targets stay fixed during a morph.
	std::vector<Index> target;
	float error = 0;
};
using Chain = std::vector<Level>;

Chain simplify(const Source &source);
bool validate(const Source &source, const Chain &levels);
float pixelLimit(int detail);
int select(const Chain &levels, float pixelsPerUnit, int detail, int current);

struct Request;
using Ticket = std::shared_ptr<Request>;
void configure(const char *directory, int detail, bool busy);
void shutdown();
bool enabled();
bool canSubmit(size_t vertices, size_t triangles, bool visible);
Ticket submit(Source &&source, bool animated, const char *name);
const Chain *result(const Ticket &ticket);
void prioritize(const Ticket &ticket);
}
