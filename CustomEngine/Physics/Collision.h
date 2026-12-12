#pragma once

#include "ConvexHull.h"
#include "TriangleMesh.h"

#include "..\Math\Quaternion.h"
#include "..\Spatial\Bounds.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Physics
{
	enum class ShapeType
	{
		Box,
		Sphere,
		Capsule,		// The points within the radius of a segment along the y axis of the shape.
		ConvexHull,		// A convex polyhedron (ConvexHull.h).
		Triangle,		// One triangle, which collides on the side that it faces.
		TriangleMesh,	// The triangles of a mesh (TriangleMesh.h), each of which collides on the side that it faces.
	};

	// A collision shape where it is in the world.
	struct Shape
	{
		ShapeType type;
		Math::Vector3 center;
		std::array<Math::Vector3, 3> axes;	// The x, y and z axes of the shape: unit length, perpendicular and right-handed.
		std::array<float, 3> halfExtents;	// Of a box, along the axes.
		float radius;						// Of a sphere or a capsule.
		float halfHeight;					// Of a capsule: from the center to each end of its segment, 0 or more.

		// Of a convex hull and a triangle mesh, and of a triangle of a triangle mesh: the mesh, whose point p is at
		// center + axes * (meshAxes[0] p.x + meshAxes[1] p.y + meshAxes[2] p.z + meshOffset). meshAxes, where the axes of the mesh go
		// along the axes of the shape, have a determinant that is not 0; where it is negative the mesh is mirrored, and its triangles
		// still face the side that the normals of its vertices would.
		const ConvexHull* hull = nullptr;
		const TriangleMesh* triangleMesh = nullptr;
		std::array<Math::Vector3, 3> meshAxes = {};
		Math::Vector3 meshOffset = {};

		// Of a triangle: its corners along the axes from the center, counterclockwise seen from the side that it faces, and the
		// triangle of triangleMesh that it is, whose neighbors tell where it can be touched from beside; without a triangle mesh
		// it can be touched beside each edge.
		std::array<Math::Vector3, 3> corners = {};
		uint32_t triangle = 0;
	};

	// A mesh file as physics collides it, which colliders of the same file and kind share: its convex hull or its triangles.
	struct CollisionMesh
	{
		std::string path;		// The asset path of the mesh file.
		bool convex;
		ConvexHull hull;		// If convex.
		// The triangles of the mesh, or if convex those of the faces of the hull, each face cut into triangles from its first corner,
		// for modules that take the surface as triangles; physics collides them only if not convex.
		TriangleMesh triangles;
	};

	// Where the mesh of a convex hull or a triangle mesh shape is in the world (Shape::meshAxes): a point p of the mesh is at
	// origin + columns[0] p.x + columns[1] p.y + columns[2] p.z.
	struct MeshMap
	{
		Math::Vector3 origin;
		std::array<Math::Vector3, 3> columns;
		float determinant;	// Negative where the map mirrors the mesh.
	};

	MeshMap GetMeshMap(const Shape& shape);

	// The corners of a triangle of the mesh where the map puts them, counterclockwise seen from the side that the triangle faces,
	// as physics collides it: where the map mirrors the mesh, the corners 0, 2 and 1 of the mesh triangle.
	std::array<Math::Vector3, 3> GetWorldTriangle(const MeshMap& map, const TriangleMesh& mesh, uint32_t triangle);

	// A face of a box clipped by the four sides of another face has at most this many corners.
	constexpr int c_maxContactPoints = 8;

	struct ContactPoint
	{
		Math::Vector3 position;	// Halfway between the two surfaces.
		// How far the shapes overlap along the normal: 0 or more for boxes, spheres and capsules; for a convex hull or a triangle
		// a point can be slightly apart with a negative depth (Collide).
		float depth;
	};

	struct ContactManifold
	{
		Math::Vector3 normal;	// Unit length, from the first shape towards the second.
		std::array<ContactPoint, c_maxContactPoints> points;
		int pointCount;
	};

	// Fills `contact` and returns true if the shapes touch or overlap. A capsule touches at one point: where the sphere of its radius
	// around the point of its segment that lies deepest in the other shape, or nearest to it, does. A triangle touches only a shape
	// whose center is on the side that it faces, and pushes it out of that side; where the shape meets an edge or a corner of the
	// triangle that a neighbor in its mesh covers, the triangle pushes along its own normal instead, so that shapes slide over
	// the edges between triangles of a smooth surface without catching on them. Two triangles do not collide. Where a face of a
	// convex hull or a triangle touches, the points of the touching faces up to a millimeter apart join the contact with negative
	// depths. Throws std::invalid_argument for a triangle mesh: CollideMesh takes it.
	bool Collide(const Shape& a, const Shape& b, ContactManifold& contact);

	// Collide, and for a pair that has a convex hull or a triangle, also within the margin apart: such points have negative depths.
	// Pairs of boxes, spheres and capsules ignore the margin.
	bool Collide(const Shape& a, const Shape& b, float margin, ContactManifold& contact);

	// The contacts of a shape that is not a triangle mesh with the triangles of a triangle mesh within the margin, as Collide finds
	// them with each triangle, with normals from the shape towards the mesh. Contacts whose normals are within c_sameNormalCosine
	// of each other are one, with at most c_maxContactPoints points: more are cut to four that span them. Replaces `contacts`.
	void CollideMesh(const Shape& shape, const Shape& mesh, float margin, std::vector<ContactManifold>& contacts);
	constexpr float c_sameNormalCosine = 0.995f;

	// Whether the shapes touch or overlap. A triangle mesh overlaps a shape that a triangle touches, from either side, and a closed
	// one also a shape inside it or inside the shape. Two triangle meshes do not overlap.
	bool Overlap(const Shape& a, const Shape& b);

	struct RayHit
	{
		float distance;			// Along the ray, 0 or more.
		Math::Vector3 normal;	// Unit length, out of the surface where the ray enters.
	};

	// Fills `hit` and returns true if the ray from the origin along the unit direction enters the shape within the distance. A ray
	// that starts inside the shape does not hit it; one that starts on its surface does if it points inwards. A triangle, also of a
	// triangle mesh, is hit only on the side that it faces; of a mesh the nearest such triangle.
	bool CastRay(const Shape& shape, const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance, RayHit& hit);

	// The shortest distance between the surfaces of the shapes, or 0 if they touch or overlap; to a triangle mesh, the distance to its
	// nearest triangle. Throws std::invalid_argument for two triangle meshes.
	float Distance(const Shape& a, const Shape& b);

	struct CastHit
	{
		float distance;			// Along the direction, 0 or more.
		Math::Vector3 point;	// On the surface of the target, where the moved shape comes nearest to it.
		Math::Vector3 normal;	// Unit length, out of the target at the point.
	};

	// Moves the shape along the unit direction, without turning it, until its surface comes within `skin` of the surface of the
	// target, to within c_castTolerance short of that. Fills `hit` and returns true if that happens within the distance. Shapes
	// that overlap at the start, and shapes without rounding (boxes, convex hulls and triangles) that touch then, do not hit; a
	// shape that starts within the skin hits at 0 if it moves towards the target. A triangle, also of a triangle mesh as the target,
	// is hit only by a shape whose center starts on the side that it faces and that moves towards that side. Throws
	// std::invalid_argument for a moving triangle mesh.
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
	// twice `slop`, a convex hull or a triangle nothing, and the two add up. Under `slop` together they stop `slop` apart. With a
	// triangle mesh, the first time of its triangles that the other shape starts in front of; two triangle meshes never meet.
	std::optional<float> TimeOfImpact(const Sweep& a, const Sweep& b, float seconds, float slop);

	// The world bounds of the shape.
	Spatial::Bounds GetBounds(const Shape& shape);

	// How far the farthest point of a convex hull or a triangle mesh is from its center: turning moves none of its points faster than
	// this times the angular speed.
	float GetMeshReach(const Shape& shape);

	// Whether the point lies within the tolerance of a face of the convex hull, or of a triangle of the triangle mesh, whose outward
	// normal has a y of at least minUp.
	bool HasFaceFacingUp(const Shape& shape, const Math::Vector3& point, float tolerance, float minUp);
}
