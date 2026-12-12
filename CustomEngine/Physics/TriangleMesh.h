#pragma once

#include "..\Spatial\Bounds.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Physics
{
	// How the surface bends at an edge of a triangle, seen from the side that the triangle faces.
	enum class EdgeKind : uint8_t
	{
		Open,	// No triangle shares the edge the other way round, or more than one does: it can be touched from beside.
		Convex,	// The neighbor bends away by more than c_flatEdgeCosine: the edge is a ridge.
		Inner,	// The neighbor lies in the same plane or bends towards the front: nothing touches the edge before the faces.
	};

	// Neighbors whose normals are closer than this cosine (about 0.8 degrees) are in one plane.
	constexpr float c_flatEdgeCosine = 0.9999f;

	// The triangles of a mesh in the space of the mesh, each of which collides on one side, with a tree of bounds over them (a
	// bounding volume hierarchy). Corners at the same position are one vertex.
	struct TriangleMesh
	{
		static constexpr uint32_t c_noNeighbor = UINT32_MAX;

		struct Triangle
		{
			// Counterclockwise seen from the side that it faces: Cross(b - a, c - a) points out of its front.
			std::array<uint32_t, 3> vertices;
			// The triangle across the edge from vertices[i] to vertices[(i + 1) % 3] that has the edge the other way round, if the
			// edge is not open.
			std::array<uint32_t, 3> neighbors;
			std::array<EdgeKind, 3> edges;
		};

		struct Node
		{
			Spatial::Bounds bounds;
			uint32_t first;	// Of a leaf, into order; of an inner node, its second child, which follows the subtree of the first.
			uint32_t count;	// The triangles of a leaf; 0 for an inner node, whose first child follows it.
		};

		std::vector<Math::Vector3> vertices;
		std::vector<Triangle> triangles;
		std::vector<Node> nodes;		// The root first.
		std::vector<uint32_t> order;	// The triangles of the leaves, in their order.
		// Whether each edge has exactly two triangles, one each way round, so that the mesh bounds a solid.
		bool closed;
	};

	// A leaf of the tree holds at most this many triangles.
	constexpr uint32_t c_maxLeafTriangles = 4;

	// The walks of the tree keep at most this many nodes to visit. A tree of n triangles split at the median is about
	// log2(n / c_maxLeafTriangles) deep, far below this for any mesh within Meshes::c_maxTriangles.
	constexpr uint32_t c_maxTreeDepth = 64;

	// The triangles of the corners given, each counterclockwise seen from the side that it faces. Drops triangles that two corners
	// at the same position make a line. Throws std::invalid_argument for a corner outside the positions, a position that is not
	// finite, or no triangle left.
	TriangleMesh BuildTriangleMesh(std::span<const Math::Vector3> positions, std::span<const std::array<uint32_t, 3>> triangles);

	Spatial::Bounds TriangleBounds(const TriangleMesh& mesh, uint32_t triangle);

	// Replaces `found` with the triangles whose bounds overlap or touch the bounds, ascending.
	void FindTriangles(const TriangleMesh& mesh, const Spatial::Bounds& bounds, std::vector<uint32_t>& found);

	// Replaces `found` with the triangles of the leaves whose bounds the ray from the origin along the direction crosses within the
	// distance, ascending; the direction need not be of length 1, and the distance counts in its lengths.
	void FindTrianglesAlongRay(const TriangleMesh& mesh, const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance,
		std::vector<uint32_t>& found);
}
