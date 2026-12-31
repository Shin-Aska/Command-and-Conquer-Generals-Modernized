#pragma once

#include <array>
#include <cmath>
#include <string_view>
#include <vector>

namespace CinematicCloud
{
	inline bool equal(std::string_view s, std::string_view lower)
	{
		if (s.size() != lower.size()) return false;
		for (size_t i = 0; i < s.size(); ++i) {
			const char c = s[i];
			if ((c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c) != lower[i]) return false;
		}
		return true;
	}

	// USA03 swaps the static mountain for the avalanche rig. Its TREE_*
	// children, rocks and animation helpers are separate meshes.
	inline bool mountainMesh(const char *name)
	{
		return name && (equal(name, "avmnt_a.avmnt00") || equal(name, "avmnt_c.avmnt00"));
	}

	// PLANE01 is also a common name on ordinary buildings. Match the full
	// W3D mesh and its material, including the scenery below the cloud layers.
	inline bool matches(const char *mesh, const char *path)
	{
		if (!mesh || !path) return false;
		static constexpr struct { std::string_view mesh, texture; } panels[] = {
			{"cine_biak01.plane01", "cine_biakclouds"},
			{"cine_biak02.plane01", "cine_biakclouds"},
			{"cine_b301.plane01", "cine_b3cloudsbottom"},
			{"cine_b301.plane02", "cine_b3cloudstop"},
			{"cine_b301.plane03", "cine_b3cloudsmid"},
			{"cine_b301.plane04", "cine_b3terrain"},
			{"cine_b302.plane02", "cine_b3cloudstop"},
			{"cine_sattelite1.plane01", "cine_earth"},
			{"cine_sattelite2.plane01", "cine_earth"},
			{"cine_sat02.plane01", "cine_earthhigh01"},
			{"cine_satp01.plane01", "cine_satphoto01"},
			{"cine_satp02.plane01", "cine_satphoto02"},
			{"cine_satp03.plane01", "cine_satphoto03"}
		};
		// The second bomber flies over a plain, untextured quad.
		if (!*path) return equal(mesh, "cine_b302.plane03");
		std::string_view texture(path);
		const auto slash = texture.find_last_of("/\\");
		if (slash != std::string_view::npos) texture.remove_prefix(slash + 1);
		if (texture.size() < 4) return false;
		const auto ext = texture.substr(texture.size() - 4);
		if (!equal(ext, ".tga") && !equal(ext, ".dds")) return false;
		texture.remove_suffix(4);
		const std::string_view name(mesh);
		for (const auto &panel : panels)
			if (equal(name, panel.mesh) && equal(texture, panel.texture)) return true;
		return false;
	}

	// World-space centre and two half edges of the posed quad. Solve for
	// the point directly over a root, including any slope of the panel.
	struct Panel
	{
		std::array<float, 3> centre, u, v;

		bool operator==(const Panel &p) const
		{
			return centre == p.centre && u == p.u && v == p.v;
		}

		// Conservative XY bounds for deciding which chunks need to track small props.
		bool overlapsChunk(float x, float y, float halfSide) const
		{
			return std::fabs(x - centre[0]) <= halfSide + std::fabs(u[0]) + std::fabs(v[0])
				&& std::fabs(y - centre[1]) <= halfSide + std::fabs(u[1]) + std::fabs(v[1]);
		}

		bool intersects(float x, float y, float ground, float top) const
		{
			const float det = u[0]*v[1] - u[1]*v[0];
			if (std::fabs(det) < 0.001f) return false;
			x -= centre[0];
			y -= centre[1];
			const float a = (x*v[1] - y*v[0]) / det;
			const float b = (y*u[0] - x*u[1]) / det;
			if (std::fabs(a) > 1.f || std::fabs(b) > 1.f) return false;
			const float z = centre[2] + a*u[2] + b*v[2];
			return ground <= z && z <= top;
		}
	};

	inline bool intersects(const std::vector<Panel> &panels, float x, float y, float ground, float top)
	{
		for (const Panel &panel : panels)
			if (panel.intersects(x, y, ground, top)) return true;
		return false;
	}

	struct Triangle
	{
		using Point = std::array<float, 3>;
		Point a, b, c;
	};

	// Sample the topmost face at this root. A lower fold of the mountain
	// can't expose a tree that's still entirely below the outer surface.
	inline bool crossesMountain(const std::vector<Triangle> &faces, float x, float y, float ground, float top)
	{
		bool hit = false;
		for (const auto &t : faces) {
			const float ux = t.b[0] - t.a[0], uy = t.b[1] - t.a[1];
			const float vx = t.c[0] - t.a[0], vy = t.c[1] - t.a[1];
			const float det = ux*vy - uy*vx;
			if (std::fabs(det) < 0.001f) continue;
			const float dx = x - t.a[0], dy = y - t.a[1];
			const float u = (dx*vy - dy*vx) / det;
			const float v = (dy*ux - dx*uy) / det;
			if (u < 0.f || v < 0.f || u+v > 1.f) continue;
			const float z = t.a[2] + u*(t.b[2]-t.a[2]) + v*(t.c[2]-t.a[2]);
			if (z > top) return false;
			if (z >= ground) hit = true;
		}
		return hit;
	}
}
