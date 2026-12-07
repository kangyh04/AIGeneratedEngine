#pragma once

#include "..\Math\Vector.h"

#include <array>

namespace Physics
{
	enum class ShapeType
	{
		Box,
		Sphere,
	};

	// A collision shape where it is in the world.
	struct Shape
	{
		ShapeType type;
		Math::Vector3 center;
		std::array<Math::Vector3, 3> axes;	// The x, y and z axes of the shape: unit length and perpendicular.
		std::array<float, 3> halfExtents;	// Of a box, along the axes.
		float radius;						// Of a sphere.
	};

	// A face of a box clipped by the four sides of another face has at most this many corners.
	constexpr int c_maxContactPoints = 8;

	struct ContactPoint
	{
		Math::Vector3 position;	// Halfway between the two surfaces.
		float depth;			// How far the shapes overlap along the normal, 0 or more.
	};

	struct ContactManifold
	{
		Math::Vector3 normal;	// Unit length, from the first shape towards the second.
		std::array<ContactPoint, c_maxContactPoints> points;
		int pointCount;
	};

	// Fills `contact` and returns true if the shapes touch or overlap.
	bool Collide(const Shape& a, const Shape& b, ContactManifold& contact);

	struct RayHit
	{
		float distance;			// Along the ray, 0 or more.
		Math::Vector3 normal;	// Unit length, out of the surface where the ray enters.
	};

	// Fills `hit` and returns true if the ray from the origin along the unit direction enters the shape within the distance. A ray
	// that starts inside the shape does not hit it; one that starts on its surface does if it points inwards.
	bool CastRay(const Shape& shape, const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance, RayHit& hit);
}
