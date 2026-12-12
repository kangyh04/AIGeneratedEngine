#pragma once

#include "..\Math\Vector.h"

#include <algorithm>

namespace Spatial
{
	// An axis-aligned box.
	struct Bounds
	{
		Math::Vector3 min;
		Math::Vector3 max;
	};

	// True if the boxes overlap or touch.
	inline bool Overlap(const Bounds& a, const Bounds& b)
	{
		return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y && a.min.z <= b.max.z &&
			b.min.z <= a.max.z;
	}

	// The smallest box that holds both.
	inline Bounds Union(const Bounds& a, const Bounds& b)
	{
		return { { std::min(a.min.x, b.min.x), std::min(a.min.y, b.min.y), std::min(a.min.z, b.min.z) },
			{ std::max(a.max.x, b.max.x), std::max(a.max.y, b.max.y), std::max(a.max.z, b.max.z) } };
	}

	// The smallest box that holds the box and the point.
	inline Bounds Union(const Bounds& bounds, const Math::Vector3& point)
	{
		return Union(bounds, Bounds{ point, point });
	}
}
