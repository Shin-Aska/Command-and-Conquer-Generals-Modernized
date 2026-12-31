#pragma once

#include <array>
#include <cmath>
#include <string_view>
#include <vector>

namespace CinematicCloud
{
	// PLANE01 is also a common name on ordinary buildings. Require the full
	// W3D mesh name and its own cloud material, including the layer on B301.
	inline bool matches(const char *mesh, const char *path)
	{
		if (!mesh || !path) return false;
		static constexpr struct { std::string_view mesh, texture; } panels[] = {
			{"cine_biak01.plane01", "cine_biakclouds"},
			{"cine_biak02.plane01", "cine_biakclouds"},
			{"cine_b301.plane01", "cine_b3cloudsbottom"},
			{"cine_b301.plane02", "cine_b3cloudstop"},
			{"cine_b301.plane03", "cine_b3cloudsmid"},
			{"cine_b302.plane02", "cine_b3cloudstop"}
		};
		auto equal = [](std::string_view s, std::string_view lower) {
			if (s.size() != lower.size()) return false;
			for (size_t i = 0; i < s.size(); ++i) {
				const char c = s[i];
				if ((c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c) != lower[i]) return false;
			}
			return true;
		};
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
}
