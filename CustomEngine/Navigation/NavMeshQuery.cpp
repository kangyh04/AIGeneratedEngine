// Queries of a nav mesh: the nearest point, and paths by A* over the polygons (Detour's dtNavMeshQuery::findPath, with the
// midpoints of the shared edges as the positions of the polygons) and the funnel algorithm (Mikko Mononen, "Simple Stupid Funnel
// Algorithm", 2010).

#include "NavMesh.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>
#include <functional>
#include <queue>
#include <stdexcept>
#include <utility>

namespace Navigation
{
	namespace
	{
		constexpr int32_t c_none = -1;

		// Near the edge of its polygon the cells around a point can all belong to other regions, since a simplified contour strays up
		// to a cell from the cells of its region; then the height comes from the nearest cell of the region within this many columns.
		constexpr int32_t c_floorSearchColumns = 2;

		bool IsFinite(const Math::Vector3& vector)
		{
			return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
		}

		// Twice the signed area of the triangle in the (x, z) plane: positive if c is left of a to b, counterclockwise.
		float Cross(const Math::Vector3& a, const Math::Vector3& b, const Math::Vector3& c)
		{
			return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
		}

		bool SameXZ(const Math::Vector3& a, const Math::Vector3& b)
		{
			return a.x == b.x && a.z == b.z;
		}
	}

	std::optional<uint16_t> NavMesh::FindFloor(int32_t x, int32_t z, int32_t region) const
	{
		if (x < 0 || x >= m_width || z < 0 || z >= m_depth)
		{
			return std::nullopt;
		}
		const size_t column = static_cast<size_t>(z) * static_cast<size_t>(m_width) + static_cast<size_t>(x);
		for (uint32_t index = m_columnFloors[column]; index < m_columnFloors[column + 1]; index++)
		{
			if (m_floors[index].region == region)
			{
				return m_floors[index].height;
			}
		}
		return std::nullopt;
	}

	// Blends the floors of the four nearest cells of the region of the polygon by their distance to the point, leaving out the cells
	// of other regions. A region has one cell per column, and its cells that touch are connected, so it blends one floor.
	float NavMesh::GetHeight(int32_t polygon, float x, float z) const
	{
		const int32_t region = m_polygons[polygon].region;
		const float gridX = (x - m_origin.x) / m_settings.cellSize - 0.5f;
		const float gridZ = (z - m_origin.z) / m_settings.cellSize - 0.5f;
		const float baseX = std::floor(gridX);
		const float baseZ = std::floor(gridZ);
		const float fractionX = gridX - baseX;
		const float fractionZ = gridZ - baseZ;
		float sum = 0.0f;
		float weights = 0.0f;
		for (int32_t dz = 0; dz < 2; dz++)
		{
			for (int32_t dx = 0; dx < 2; dx++)
			{
				const std::optional<uint16_t> floor = FindFloor(static_cast<int32_t>(baseX) + dx, static_cast<int32_t>(baseZ) + dz, region);
				if (floor)
				{
					const float weight = (dx == 0 ? 1.0f - fractionX : fractionX) * (dz == 0 ? 1.0f - fractionZ : fractionZ);
					sum += weight * static_cast<float>(*floor);
					weights += weight;
				}
			}
		}
		if (weights > 0.0f)
		{
			return m_origin.y + sum / weights * m_settings.cellHeight;
		}

		const int32_t cellX = static_cast<int32_t>(std::floor((x - m_origin.x) / m_settings.cellSize));
		const int32_t cellZ = static_cast<int32_t>(std::floor((z - m_origin.z) / m_settings.cellSize));
		std::optional<uint16_t> nearest;
		float nearestDistance = FLT_MAX;
		for (int32_t dz = -c_floorSearchColumns; dz <= c_floorSearchColumns; dz++)
		{
			for (int32_t dx = -c_floorSearchColumns; dx <= c_floorSearchColumns; dx++)
			{
				const std::optional<uint16_t> floor = FindFloor(cellX + dx, cellZ + dz, region);
				if (!floor)
				{
					continue;
				}
				const float offsetX = m_origin.x + (static_cast<float>(cellX + dx) + 0.5f) * m_settings.cellSize - x;
				const float offsetZ = m_origin.z + (static_cast<float>(cellZ + dz) + 0.5f) * m_settings.cellSize - z;
				const float distance = offsetX * offsetX + offsetZ * offsetZ;
				if (!nearest || distance < nearestDistance)
				{
					nearest = floor;
					nearestDistance = distance;
				}
			}
		}
		if (!nearest)
		{
			throw std::logic_error(std::format("Nav mesh polygon {} has no cell of its region near ({}, {}).", polygon, x, z));
		}
		return m_origin.y + static_cast<float>(*nearest) * m_settings.cellHeight;
	}

	// The point itself if it is inside the polygon seen from above, otherwise the nearest point of its edges; y is not set.
	Math::Vector3 NavMesh::FindClosestPointXZ(int32_t polygon, const Math::Vector3& point) const
	{
		const std::span<const Math::Vector3> vertices = GetPolygonVertices(polygon);
		const size_t count = vertices.size();
		bool inside = true;
		for (size_t i = 0; i < count && inside; i++)
		{
			inside = Cross(vertices[i], vertices[(i + 1) % count], point) >= 0.0f;
		}
		if (inside)
		{
			return point;
		}
		Math::Vector3 closest = point;
		float closestDistance = FLT_MAX;
		for (size_t i = 0; i < count; i++)
		{
			const Math::Vector3& a = vertices[i];
			const Math::Vector3& b = vertices[(i + 1) % count];
			const float edgeX = b.x - a.x;
			const float edgeZ = b.z - a.z;
			const float t = std::clamp(((point.x - a.x) * edgeX + (point.z - a.z) * edgeZ) / (edgeX * edgeX + edgeZ * edgeZ), 0.0f, 1.0f);
			const Math::Vector3 candidate = { a.x + edgeX * t, point.y, a.z + edgeZ * t };
			const float distance = (candidate.x - point.x) * (candidate.x - point.x) + (candidate.z - point.z) * (candidate.z - point.z);
			if (distance < closestDistance)
			{
				closest = candidate;
				closestDistance = distance;
			}
		}
		return closest;
	}

	std::optional<NavMesh::Location> NavMesh::FindNearest(const Math::Vector3& point, const Math::Vector3& halfExtents) const
	{
		// shortcut: tests every polygon; give the mesh a grid of polygons if queries on large meshes get slow.
		std::optional<Location> nearest;
		float nearestDistance = FLT_MAX;
		for (int32_t index = 0; index < static_cast<int32_t>(m_polygons.size()); index++)
		{
			const Polygon& polygon = m_polygons[index];
			if (polygon.maxX < point.x - halfExtents.x || polygon.minX > point.x + halfExtents.x || polygon.maxZ < point.z - halfExtents.z ||
				polygon.minZ > point.z + halfExtents.z || polygon.maxY < point.y - halfExtents.y || polygon.minY > point.y + halfExtents.y)
			{
				continue;
			}
			const Math::Vector3 closest = FindClosestPointXZ(index, point);
			if (std::abs(closest.x - point.x) > halfExtents.x || std::abs(closest.z - point.z) > halfExtents.z)
			{
				continue;
			}
			const float y = GetHeight(index, closest.x, closest.z);
			if (std::abs(y - point.y) > halfExtents.y)
			{
				continue;
			}
			const Math::Vector3 offset = { closest.x - point.x, y - point.y, closest.z - point.z };
			const float distance = Math::Dot(offset, offset);
			if (!nearest || distance < nearestDistance)
			{
				nearest = Location{ { closest.x, y, closest.z }, index };
				nearestDistance = distance;
			}
		}
		return nearest;
	}

	std::optional<Math::Vector3> NavMesh::FindNearestPoint(const Math::Vector3& point, const Math::Vector3& halfExtents) const
	{
		if (!IsFinite(point))
		{
			throw std::invalid_argument(std::format("The nav mesh query point ({}, {}, {}) is not finite.", point.x, point.y, point.z));
		}
		if (!IsFinite(halfExtents) || halfExtents.x < 0.0f || halfExtents.y < 0.0f || halfExtents.z < 0.0f)
		{
			throw std::invalid_argument(std::format("The nav mesh query half extents ({}, {}, {}) are not finite values of 0 or more.",
				halfExtents.x, halfExtents.y, halfExtents.z));
		}
		const std::optional<Location> nearest = FindNearest(point, halfExtents);
		return nearest ? std::optional<Math::Vector3>(nearest->point) : std::nullopt;
	}

	// A* from polygon to polygon. A polygon is at the midpoint of the edge the search entered it by, the start and the end polygons
	// at the start and the end.
	std::optional<std::vector<int32_t>> NavMesh::FindCorridor(const Location& start, const Location& end) const
	{
		const size_t count = m_polygons.size();
		std::vector<float> costs(count, FLT_MAX);
		std::vector<float> totals(count, FLT_MAX);
		std::vector<Math::Vector3> positions(count);
		std::vector<int32_t> parents(count, c_none);
		using Entry = std::pair<float, int32_t>;
		std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
		costs[start.polygon] = 0.0f;
		totals[start.polygon] = Math::Length(end.point - start.point);
		positions[start.polygon] = start.point;
		open.push({ totals[start.polygon], start.polygon });
		while (!open.empty())
		{
			const auto [total, current] = open.top();
			open.pop();
			if (total != totals[current])
			{
				continue;	// Queued before the polygon got a cheaper cost.
			}
			if (current == end.polygon)
			{
				break;
			}
			const Polygon& polygon = m_polygons[current];
			for (uint32_t edge = 0; edge < polygon.vertexCount; edge++)
			{
				const int32_t neighbor = m_neighbors[polygon.firstVertex + edge];
				if (neighbor == c_none)
				{
					continue;
				}
				const Math::Vector3& a = m_vertices[polygon.firstVertex + edge];
				const Math::Vector3& b = m_vertices[polygon.firstVertex + (edge + 1) % polygon.vertexCount];
				const Math::Vector3 midpoint = (a + b) * 0.5f;
				float cost = costs[current] + Math::Length(midpoint - positions[current]);
				const float remaining = Math::Length(end.point - midpoint);
				if (neighbor == end.polygon)
				{
					cost += remaining;
				}
				if (cost < costs[neighbor])
				{
					costs[neighbor] = cost;
					totals[neighbor] = neighbor == end.polygon ? cost : cost + remaining;
					positions[neighbor] = midpoint;
					parents[neighbor] = current;
					open.push({ totals[neighbor], neighbor });
				}
			}
		}
		if (costs[end.polygon] == FLT_MAX)
		{
			return std::nullopt;
		}
		std::vector<int32_t> corridor;
		for (int32_t polygon = end.polygon; polygon != c_none; polygon = parents[polygon])
		{
			corridor.push_back(polygon);
		}
		std::ranges::reverse(corridor);
		return corridor;
	}

	// The funnel algorithm over the edges between the polygons of the corridor, seen from above. The funnel keeps a left and a right
	// side from its apex; an edge narrows each side unless it crosses the other side, whose point then becomes a corner of the path
	// and the new apex, and the scan restarts from the edge of that point. Equal points count as narrowing, so that edges that
	// share a vertex with the apex do not stop the scan.
	std::vector<Math::Vector3> NavMesh::StraightenCorridor(const std::vector<int32_t>& corridor, const Math::Vector3& start,
		const Math::Vector3& end) const
	{
		struct Portal
		{
			Math::Vector3 left;
			Math::Vector3 right;
		};
		std::vector<Portal> portals = { { start, start } };
		for (size_t i = 1; i < corridor.size(); i++)
		{
			const Polygon& polygon = m_polygons[corridor[i - 1]];
			uint32_t edge = 0;
			while (edge < polygon.vertexCount && m_neighbors[polygon.firstVertex + edge] != corridor[i])
			{
				edge++;
			}
			if (edge == polygon.vertexCount)
			{
				throw std::logic_error(std::format("Nav mesh polygons {} and {} of a path do not share an edge.", corridor[i - 1], corridor[i]));
			}
			// Leaving a polygon whose vertices go counterclockwise in (x, z), the end of the edge is on the left.
			portals.push_back({ m_vertices[polygon.firstVertex + (edge + 1) % polygon.vertexCount], m_vertices[polygon.firstVertex + edge] });
		}
		portals.push_back({ end, end });

		std::vector<Math::Vector3> path = { start };
		const auto addCorner = [&](const Math::Vector3& corner, size_t portal)
		{
			if (!SameXZ(corner, path.back()))
			{
				const int32_t polygon = corridor[std::min(portal, corridor.size() - 1)];
				path.push_back({ corner.x, GetHeight(polygon, corner.x, corner.z), corner.z });
			}
		};
		Math::Vector3 apex = start;
		Math::Vector3 left = start;
		Math::Vector3 right = start;
		size_t apexIndex = 0;
		size_t leftIndex = 0;
		size_t rightIndex = 0;
		// Each restart moves the apex to a later portal, so the scan starts from each portal at most once.
		const size_t maxSteps = portals.size() * portals.size();
		size_t steps = 0;
		for (size_t i = 1; i < portals.size(); i++)
		{
			if (++steps > maxSteps)
			{
				throw std::logic_error(std::format("The funnel of a nav mesh path through {} polygons does not end.", corridor.size()));
			}
			const Math::Vector3& nextLeft = portals[i].left;
			const Math::Vector3& nextRight = portals[i].right;
			if (Cross(apex, right, nextRight) >= 0.0f)
			{
				if (SameXZ(apex, right) || Cross(apex, left, nextRight) < 0.0f)
				{
					right = nextRight;
					rightIndex = i;
				}
				else
				{
					addCorner(left, leftIndex);
					apex = left;
					apexIndex = leftIndex;
					right = apex;
					rightIndex = apexIndex;
					i = apexIndex;
					continue;
				}
			}
			if (Cross(apex, left, nextLeft) <= 0.0f)
			{
				if (SameXZ(apex, left) || Cross(apex, right, nextLeft) > 0.0f)
				{
					left = nextLeft;
					leftIndex = i;
				}
				else
				{
					addCorner(right, rightIndex);
					apex = right;
					apexIndex = rightIndex;
					left = apex;
					leftIndex = apexIndex;
					i = apexIndex;
					continue;
				}
			}
		}
		if (SameXZ(path.back(), end))
		{
			path.back() = end;
		}
		else
		{
			path.push_back(end);
		}
		return path;
	}

	std::optional<std::vector<Math::Vector3>> NavMesh::FindPath(const Math::Vector3& start, const Math::Vector3& end) const
	{
		if (!IsFinite(start) || !IsFinite(end))
		{
			throw std::invalid_argument(std::format("The nav mesh path from ({}, {}, {}) to ({}, {}, {}) has a point that is not finite.",
				start.x, start.y, start.z, end.x, end.y, end.z));
		}
		const Math::Vector3 extents = { m_settings.cellSize, m_settings.agentHeight, m_settings.cellSize };
		const std::optional<Location> from = FindNearest(start, extents);
		const std::optional<Location> to = FindNearest(end, extents);
		if (!from || !to)
		{
			return std::nullopt;
		}
		if (from->polygon == to->polygon)
		{
			return SameXZ(from->point, to->point) ? std::vector<Math::Vector3>{ to->point } : std::vector<Math::Vector3>{ from->point, to->point };
		}
		const std::optional<std::vector<int32_t>> corridor = FindCorridor(*from, *to);
		if (!corridor)
		{
			return std::nullopt;
		}
		return StraightenCorridor(*corridor, from->point, to->point);
	}
}
