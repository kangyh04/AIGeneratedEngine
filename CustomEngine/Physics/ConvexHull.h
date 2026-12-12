#pragma once

#include "..\Math\Quaternion.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Physics
{
	// The most vertices and faces that a convex hull can have, PhysX's limit for a convex mesh (PhysX 5.4.1 "Geometry", "Convex
	// Meshes").
	constexpr uint32_t c_maxConvexVertices = 255;
	constexpr uint32_t c_maxConvexFaces = 255;

	// A convex polyhedron in the space of the mesh that it was built from.
	struct ConvexHull
	{
		struct Face
		{
			Math::Vector3 normal;	// Unit length, out of the hull.
			float offset;			// Dot(normal, point) of the points on the plane of the face, which no vertex is beyond.
			uint32_t firstVertex;	// Into faceVertices, which hold the corners of the face counterclockwise seen from outside.
			uint32_t vertexCount;
			uint32_t supportVertex;	// The vertex furthest along the normal; also under any linear map of the hull.
		};

		// Where two faces meet, each edge once.
		struct Edge
		{
			uint32_t vertexA;
			uint32_t vertexB;
			uint32_t faceA;
			uint32_t faceB;
		};

		std::vector<Math::Vector3> vertices;
		std::vector<Face> faces;
		std::vector<uint32_t> faceVertices;	// Indices into vertices.
		std::vector<Edge> edges;

		// Of the solid of uniform density.
		float volume;
		Math::Vector3 centroid;
		// The covariance of its points: the integral of (p - centroid)(p - centroid)^T over it, divided by the volume, as xx, yy, zz,
		// xy, yz and zx.
		std::array<float, 6> covariance;
	};

	// The convex hull of the points (quickhull: Barber, Dobkin and Huhdanpaa, "The Quickhull Algorithm for Convex Hulls", 1996),
	// whose vertices are some of the points, with the triangles that lie in one plane merged into one face. Points that are the
	// same are one point. Throws std::invalid_argument for points that have no volume, because they are fewer than four or lie in
	// one plane, and for a hull of more than c_maxConvexVertices vertices or c_maxConvexFaces faces.
	ConvexHull BuildConvexHull(std::span<const Math::Vector3> points);

	// Where the hull scaled by the factors along its axes turns as a solid of uniform density: its center of mass and its principal
	// axes, along which its inertia is diagonal.
	struct MassFrame
	{
		Math::Vector3 center;			// In the scaled space of the hull.
		Math::Quaternion rotation;		// The rows of its matrix are the principal axes, right-handed, in the scaled space of the hull.
		std::array<float, 3> inertia;	// The moments of inertia around the principal axes for the mass 1.
	};

	// The scale can have any sign on each axis but not 0.
	MassFrame ComputeMassFrame(const ConvexHull& hull, const Math::Vector3& scale);
}
