#pragma once

#include "..\Math\Quaternion.h"

#include <array>
#include <optional>

namespace Physics
{
	enum class ShapeType
	{
		Box,
		Sphere,
		Capsule,	// The points within the radius of a segment along the y axis of the shape.
	};

	// A collision shape where it is in the world.
	struct Shape
	{
		ShapeType type;
		Math::Vector3 center;
		std::array<Math::Vector3, 3> axes;	// The x, y and z axes of the shape: unit length and perpendicular.
		std::array<float, 3> halfExtents;	// Of a box, along the axes.
		float radius;						// Of a sphere or a capsule.
		float halfHeight;					// Of a capsule: from the center to each end of its segment, 0 or more.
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

	// Fills `contact` and returns true if the shapes touch or overlap. A capsule touches at one point: where the sphere of its radius
	// around the point of its segment that lies deepest in the other shape, or nearest to it, does.
	bool Collide(const Shape& a, const Shape& b, ContactManifold& contact);

	struct RayHit
	{
		float distance;			// Along the ray, 0 or more.
		Math::Vector3 normal;	// Unit length, out of the surface where the ray enters.
	};

	// Fills `hit` and returns true if the ray from the origin along the unit direction enters the shape within the distance. A ray
	// that starts inside the shape does not hit it; one that starts on its surface does if it points inwards.
	bool CastRay(const Shape& shape, const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance, RayHit& hit);

	// The shortest distance between the surfaces of the shapes, or 0 if they touch or overlap.
	float Distance(const Shape& a, const Shape& b);

	struct CastHit
	{
		float distance;			// Along the direction, 0 or more.
		Math::Vector3 point;	// On the surface of the target, where the moved shape comes nearest to it.
		Math::Vector3 normal;	// Unit length, out of the target at the point.
	};

	// Moves the shape along the unit direction, without turning it, until its surface comes within `skin` of the surface of the
	// target, to within c_castTolerance short of that. Fills `hit` and returns true if that happens within the distance. Shapes
	// that overlap at the start, and boxes that touch then, do not hit; a shape that starts within the skin hits at 0 if it moves
	// towards the target.
	bool CastShape(const Shape& shape, const Shape& target, const Math::Vector3& direction, float maxDistance, float skin, CastHit& hit);
	constexpr float c_castTolerance = 1e-4f;	// Meters.

	// Turns the unit rotation by the angular velocity, in radians per second around the world axes, for the time.
	Math::Quaternion Integrate(const Math::Quaternion& rotation, const Math::Vector3& angularVelocity, float seconds);

	// A shape that moves at constant velocities, turning around its center.
	struct Sweep
	{
		Shape shape;					// Where it starts.
		Math::Quaternion rotation;		// Of the shape where it starts: the rows of its matrix are the axes of the shape.
		Math::Vector3 linearVelocity;	// Meters per second.
		Math::Vector3 angularVelocity;	// Radians per second around the world axes.
	};

	// The same motion, starting where the sweep has the shape after the time.
	Sweep Advance(const Sweep& sweep, float seconds);

	// The first time within `seconds` at which the shapes overlap by about three times `slop`, the overlap that contacts keep at
	// rest, or nothing; also nothing if they overlap that much at the start (Box2D's b2TimeOfImpact). Shapes thinner than about
	// four times `slop` stop at a smaller overlap: a sphere or a capsule counts its radius, a box half of its smallest edge up to
	// twice `slop`, and the two add up. Under `slop` together they stop apart.
	std::optional<float> TimeOfImpact(const Sweep& a, const Sweep& b, float seconds, float slop);
}
