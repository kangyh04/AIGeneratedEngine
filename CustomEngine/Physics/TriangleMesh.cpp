#include "TriangleMesh.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>
#include <stdexcept>
#include <tuple>

namespace Physics
{
	namespace
	{
		bool IsFinite(const Math::Vector3& vector)
		{
			return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
		}

		float Coordinate(const Math::Vector3& vector, int axis)
		{
			return axis == 0 ? vector.x : axis == 1 ? vector.y : vector.z;
		}

		// One edge of one triangle, by its vertices with the smaller first, for finding the triangles that share it.
		struct EdgeUse
		{
			uint32_t low;
			uint32_t high;
			uint32_t triangle;
			uint32_t edge;
			bool forward;	// Whether the triangle goes from low to high.
		};

		Math::Vector3 Normal(const TriangleMesh& mesh, const TriangleMesh::Triangle& triangle)
		{
			const Math::Vector3& a = mesh.vertices[triangle.vertices[0]];
			const Math::Vector3 normal = Math::Cross(mesh.vertices[triangle.vertices[1]] - a, mesh.vertices[triangle.vertices[2]] - a);
			const float length = Math::Length(normal);
			return length > 0.0f ? normal / length : Math::Vector3{ 0.0f, 0.0f, 0.0f };
		}

		// Links the triangles that share edges and finds what kind each edge is and whether the mesh is closed.
		void Connect(TriangleMesh& mesh)
		{
			std::vector<EdgeUse> uses;
			uses.reserve(3 * mesh.triangles.size());
			for (uint32_t triangle = 0; triangle < mesh.triangles.size(); triangle++)
			{
				const std::array<uint32_t, 3>& corners = mesh.triangles[triangle].vertices;
				for (uint32_t edge = 0; edge < 3; edge++)
				{
					const uint32_t from = corners[edge];
					const uint32_t to = corners[(edge + 1) % 3];
					uses.push_back({ std::min(from, to), std::max(from, to), triangle, edge, from < to });
				}
			}
			std::ranges::sort(uses, {}, [](const EdgeUse& use) { return std::tie(use.low, use.high, use.triangle, use.edge); });

			mesh.closed = true;
			for (size_t first = 0; first < uses.size();)
			{
				size_t end = first + 1;
				while (end < uses.size() && uses[end].low == uses[first].low && uses[end].high == uses[first].high)
				{
					end++;
				}
				const bool pair = end - first == 2 && uses[first].forward != uses[first + 1].forward;
				mesh.closed = mesh.closed && pair;
				if (pair)
				{
					for (const auto& [self, other] : { std::pair(uses[first], uses[first + 1]), std::pair(uses[first + 1], uses[first]) })
					{
						mesh.triangles[self.triangle].neighbors[self.edge] = other.triangle;
					}
				}
				first = end;
			}

			for (TriangleMesh::Triangle& triangle : mesh.triangles)
			{
				const Math::Vector3 normal = Normal(mesh, triangle);
				for (uint32_t edge = 0; edge < 3; edge++)
				{
					const uint32_t neighbor = triangle.neighbors[edge];
					triangle.edges[edge] = EdgeKind::Open;
					if (neighbor == TriangleMesh::c_noNeighbor)
					{
						continue;
					}
					const TriangleMesh::Triangle& other = mesh.triangles[neighbor];
					const Math::Vector3 otherNormal = Normal(mesh, other);
					if (Math::Dot(normal, normal) == 0.0f || Math::Dot(otherNormal, otherNormal) == 0.0f)
					{
						continue;	// A triangle without area bends nowhere: the edge stays open.
					}
					// The corner of the neighbor that is not on the edge.
					const uint32_t from = triangle.vertices[edge];
					const uint32_t to = triangle.vertices[(edge + 1) % 3];
					uint32_t far = other.vertices[0];
					for (const uint32_t corner : other.vertices)
					{
						far = corner != from && corner != to ? corner : far;
					}
					const bool flat = Math::Dot(normal, otherNormal) >= c_flatEdgeCosine;
					const bool convex = Math::Dot(normal, mesh.vertices[far] - mesh.vertices[from]) < 0.0f;
					triangle.edges[edge] = !flat && convex ? EdgeKind::Convex : EdgeKind::Inner;
				}
			}
		}

		// Builds the subtree of the triangles order[first] to order[first + count - 1] and returns its root.
		uint32_t BuildNode(TriangleMesh& mesh, const std::vector<Spatial::Bounds>& bounds, const std::vector<Math::Vector3>& centroids, uint32_t first,
			uint32_t count)
		{
			const uint32_t node = static_cast<uint32_t>(mesh.nodes.size());
			mesh.nodes.push_back({ bounds[mesh.order[first]], first, count });
			Spatial::Bounds centroidBounds = { centroids[mesh.order[first]], centroids[mesh.order[first]] };
			for (uint32_t i = first + 1; i < first + count; i++)
			{
				mesh.nodes[node].bounds = Union(mesh.nodes[node].bounds, bounds[mesh.order[i]]);
				centroidBounds = Union(centroidBounds, centroids[mesh.order[i]]);
			}
			const Math::Vector3 extent = centroidBounds.max - centroidBounds.min;
			const int axis = extent.x >= extent.y && extent.x >= extent.z ? 0 : extent.y >= extent.z ? 1 : 2;
			// Triangles whose centroids are at one point cannot be split.
			if (count <= c_maxLeafTriangles || Coordinate(extent, axis) == 0.0f)
			{
				return node;
			}
			const uint32_t half = count / 2;
			const auto begin = mesh.order.begin() + first;
			std::nth_element(begin, begin + half, begin + count, [&](uint32_t a, uint32_t b)
				{
					const float alongA = Coordinate(centroids[a], axis);
					const float alongB = Coordinate(centroids[b], axis);
					return alongA != alongB ? alongA < alongB : a < b;
				});
			BuildNode(mesh, bounds, centroids, first, half);
			const uint32_t second = BuildNode(mesh, bounds, centroids, first + half, count - half);
			mesh.nodes[node].first = second;
			mesh.nodes[node].count = 0;
			return node;
		}

		// Calls leaf(node) for each leaf whose bounds `enter` accepts, depth first.
		template <typename TEnter, typename TLeaf>
		void Walk(const TriangleMesh& mesh, TEnter enter, TLeaf leaf)
		{
			std::array<uint32_t, c_maxTreeDepth> stack;
			size_t size = 0;
			stack[size++] = 0;
			while (size > 0)
			{
				const TriangleMesh::Node& node = mesh.nodes[stack[--size]];
				if (!enter(node.bounds))
				{
					continue;
				}
				if (node.count > 0)
				{
					leaf(node);
					continue;
				}
				stack[size++] = node.first;
				stack[size++] = static_cast<uint32_t>(&node - mesh.nodes.data()) + 1;
			}
		}
	}

	TriangleMesh BuildTriangleMesh(std::span<const Math::Vector3> positions, std::span<const std::array<uint32_t, 3>> triangles)
	{
		for (size_t i = 0; i < positions.size(); i++)
		{
			if (!IsFinite(positions[i]))
			{
				throw std::invalid_argument(std::format("The position {} ({}, {}, {}) is not finite.", i, positions[i].x, positions[i].y,
					positions[i].z));
			}
		}

		// One vertex for each position, in the order of the positions.
		std::vector<uint32_t> sorted(positions.size());
		for (uint32_t i = 0; i < sorted.size(); i++)
		{
			sorted[i] = i;
		}
		std::ranges::sort(sorted, [&](uint32_t a, uint32_t b)
			{
				const Math::Vector3& p = positions[a];
				const Math::Vector3& q = positions[b];
				return p.x != q.x ? p.x < q.x : p.y != q.y ? p.y < q.y : p.z != q.z ? p.z < q.z : a < b;
			});
		std::vector<uint32_t> weld(positions.size());
		for (size_t i = 0; i < sorted.size(); i++)
		{
			const bool same = i > 0 && positions[sorted[i]].x == positions[sorted[i - 1]].x && positions[sorted[i]].y == positions[sorted[i - 1]].y &&
				positions[sorted[i]].z == positions[sorted[i - 1]].z;
			weld[sorted[i]] = same ? weld[sorted[i - 1]] : sorted[i];
		}
		TriangleMesh mesh;
		std::vector<uint32_t> index(positions.size(), TriangleMesh::c_noNeighbor);
		for (uint32_t i = 0; i < positions.size(); i++)
		{
			if (weld[i] == i)
			{
				index[i] = static_cast<uint32_t>(mesh.vertices.size());
				mesh.vertices.push_back(positions[i]);
			}
		}

		for (size_t i = 0; i < triangles.size(); i++)
		{
			std::array<uint32_t, 3> corners;
			for (size_t corner = 0; corner < 3; corner++)
			{
				if (triangles[i][corner] >= positions.size())
				{
					throw std::invalid_argument(std::format("The triangle {} has the corner {}, outside the {} positions.", i, triangles[i][corner],
						positions.size()));
				}
				corners[corner] = index[weld[triangles[i][corner]]];
			}
			if (corners[0] != corners[1] && corners[1] != corners[2] && corners[2] != corners[0])
			{
				mesh.triangles.push_back({ corners, { TriangleMesh::c_noNeighbor, TriangleMesh::c_noNeighbor, TriangleMesh::c_noNeighbor }, {} });
			}
		}
		if (mesh.triangles.empty())
		{
			throw std::invalid_argument(std::format("None of the {} triangles has three corners at different positions.", triangles.size()));
		}
		Connect(mesh);

		std::vector<Spatial::Bounds> bounds(mesh.triangles.size());
		std::vector<Math::Vector3> centroids(mesh.triangles.size());
		mesh.order.resize(mesh.triangles.size());
		for (uint32_t triangle = 0; triangle < mesh.triangles.size(); triangle++)
		{
			bounds[triangle] = TriangleBounds(mesh, triangle);
			const std::array<uint32_t, 3>& corners = mesh.triangles[triangle].vertices;
			centroids[triangle] = (mesh.vertices[corners[0]] + mesh.vertices[corners[1]] + mesh.vertices[corners[2]]) / 3.0f;
			mesh.order[triangle] = triangle;
		}
		BuildNode(mesh, bounds, centroids, 0, static_cast<uint32_t>(mesh.triangles.size()));
		return mesh;
	}

	Spatial::Bounds TriangleBounds(const TriangleMesh& mesh, uint32_t triangle)
	{
		const std::array<uint32_t, 3>& corners = mesh.triangles[triangle].vertices;
		const Spatial::Bounds bounds = { mesh.vertices[corners[0]], mesh.vertices[corners[0]] };
		return Union(Union(bounds, mesh.vertices[corners[1]]), mesh.vertices[corners[2]]);
	}

	void FindTriangles(const TriangleMesh& mesh, const Spatial::Bounds& bounds, std::vector<uint32_t>& found)
	{
		found.clear();
		Walk(mesh, [&](const Spatial::Bounds& node) { return Overlap(node, bounds); }, [&](const TriangleMesh::Node& leaf)
			{
				for (uint32_t i = leaf.first; i < leaf.first + leaf.count; i++)
				{
					if (Overlap(TriangleBounds(mesh, mesh.order[i]), bounds))
					{
						found.push_back(mesh.order[i]);
					}
				}
			});
		std::ranges::sort(found);
	}

	// The slabs of the bounds (Ericson, "Real-Time Collision Detection", 5.3.3).
	void FindTrianglesAlongRay(const TriangleMesh& mesh, const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance,
		std::vector<uint32_t>& found)
	{
		found.clear();
		const auto crosses = [&](const Spatial::Bounds& bounds)
		{
			float entry = 0.0f;
			float exit = maxDistance;
			for (int axis = 0; axis < 3; axis++)
			{
				const float start = Coordinate(origin, axis);
				const float speed = Coordinate(direction, axis);
				const float low = Coordinate(bounds.min, axis);
				const float high = Coordinate(bounds.max, axis);
				if (speed == 0.0f)
				{
					if (start < low || start > high)
					{
						return false;
					}
					continue;
				}
				const float first = (low - start) / speed;
				const float second = (high - start) / speed;
				entry = std::max(entry, std::min(first, second));
				exit = std::min(exit, std::max(first, second));
			}
			return entry <= exit;
		};
		Walk(mesh, crosses, [&](const TriangleMesh::Node& leaf)
			{
				found.insert(found.end(), mesh.order.begin() + leaf.first, mesh.order.begin() + leaf.first + leaf.count);
			});
		std::ranges::sort(found);
	}
}
