/*
**	Copyright 2026 İlyas Akın
**	Additional terms under GNU GPL section 7 apply: see LICENSE.md.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
#pragma once

#include "obbox.h"
#include "vector4.h"
#include "W3DSmoothMotion.h"

namespace ProjectileTrail
{
	// The rendered model already contains this picture's rotation, scale and motion blend.
	// Missile models face local +X. The rear face also works for an off-centre model origin.
	struct Nozzle
	{
		Vector3 position;
		Vector3 forward;
		float length;
		float radiusSquared;

		// Limit clipping to the body. After a tight turn some of the old trail
		// can lie ahead of the nozzle but well outside the missile.
		bool covers(const Vector3 &point) const
		{
			const Vector3 offset = point - position;
			const float distance = Vector3::Dot_Product(offset, forward);
			return distance >= 0.0f && distance <= length &&
				(offset - forward * distance).Length2() <= radiusSquared;
		}
	};

	inline bool nozzleFromBox(const OBBoxClass &box, Nozzle &nozzle)
	{
		const Vector3 axis = box.Basis.Get_X_Vector();
		const float scale = axis.Length();
		if (!(scale > 0.0001f && box.Extent.X > 0.0f))
			return false;
		nozzle.forward = axis / scale;
		const float y = box.Basis.Get_Y_Vector().Length() * box.Extent.Y;
		const float z = box.Basis.Get_Z_Vector().Length() * box.Extent.Z;
		nozzle.radiusSquared = y * y + z * z;
		// Seat the centre of the glowing sprite just outside the fin tips so the
		// missile's depth does not hide half of the flame when seen broadside.
		const float clearance = 0.2f * (y < z ? y : z);
		nozzle.length = 2.0f * scale * box.Extent.X + clearance;
		nozzle.position = box.Center - axis * box.Extent.X - nozzle.forward * clearance;
		return nozzle.position.Is_Valid();
	}

	// Never extend a trail across a jump that would snap the model itself.
	inline bool continuous(float distanceSquared)
	{
		return distanceSquared <= SMOOTH_SNAP_DISTANCE_UNITS * SMOOTH_SNAP_DISTANCE_UNITS;
	}

	// Clip points that would run up inside the missile, then extend the visible end to the
	// nozzle. Only the draw buffers change. The next frame starts with the original particles.
	inline int join(const Nozzle &nozzle, Vector3 *points, float *widths, Vector4 *colors,
		unsigned *personalities, int count, int capacity, bool smoke)
	{
		if (count <= 0 || count > capacity || capacity < 2 ||
			!continuous((points[count - 1] - nozzle.position).Length2()))
			return count;
		int end = count;
		while (end && nozzle.covers(points[end - 1]))
			--end;
		if (!end)
			return 0;
		if (!continuous((points[end - 1] - nozzle.position).Length2()))
			return count;

		// If there is no spare slot, reuse the newest one. Keep the tip's authored colour
		// and width even when a turn brought several recent samples inside the model.
		if (end == capacity)
			--end;
		points[end] = nozzle.position;
		widths[end] = widths[count - 1];
		colors[end] = colors[count - 1];
		personalities[end] = personalities[end - 1] ^ 1u;
		// Smoke starts transparent and takes three ticks to reach full strength.
		// Carry some of the nearby opacity through the join instead of extending
		// an invisible tip. The colours already include the system's visibility.
		if (smoke)
		{
			float peak = colors[end].W;
			for (int i = end - 1; i >= 0 && i >= end - 4; --i)
				if (colors[i].W > peak) peak = colors[i].W;
			if (colors[end - 1].W < peak * 0.75f) colors[end - 1].W = peak * 0.75f;
			if (colors[end].W < peak * 0.55f) colors[end].W = peak * 0.55f;
		}
		return end + 1;
	}

	// Only the soft puffs under a rocket's ribbon need extra cards. Base the spacing on
	// the local puff size and travel, independent of how often the scene is presented.
	enum { MaxExtraPuffs = 3 };
	inline int extraPuffs(float distanceSquared, float spacing)
	{
		if (!(spacing > 0.0f) || !continuous(distanceSquared))
			return 0;
		int n = 0;
		while (n < MaxExtraPuffs && distanceSquared > spacing * spacing * (n + 1) * (n + 1))
			++n;
		return n;
	}
}
