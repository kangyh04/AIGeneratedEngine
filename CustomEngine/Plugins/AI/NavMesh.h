#pragma once

#include "..\..\Math\Quaternion.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Navigation
{
	// Limits of the voxel grid that a nav mesh is built in, so that the geometry of an untrusted level takes bounded memory: building
	// takes memory in proportion to the columns and the spans.
	constexpr int32_t c_maxGridAxisCells = 2048;					// Columns along x or along z.
	constexpr int64_t c_maxGridColumns = int64_t{ 1 } << 20;		// Columns along x times columns along z.
	constexpr int32_t c_maxGridHeightCells = 1 << 15;				// Cells along y.
	constexpr int64_t c_maxSpans = int64_t{ 1 } << 20;				// Runs of filled cells in a column, counted for each shape.

	// A polygon of a nav mesh has at most this many vertices (Recast's default).
	constexpr size_t c_maxPolygonVertices = 6;

	// What an agent can walk on. Meters, with y up. A surface is walkable if it is no steeper than maxSlopeDegrees, has agentHeight
	// of free space above it and is at least agentRadius from walls and ledges. The grid quantizes all of it: agentRadius and
	// agentHeight round up to whole cells, maxClimb rounds down. Ground where columns on both sides of one differ in height by more
	// than maxClimb counts as steep, so slopes steeper than about atan(maxClimb / (2 cellSize)) are unwalkable too.
	struct Settings
	{
		float cellSize;			// Width of a column of the grid along x and z, more than 0.
		float cellHeight;		// Height of a cell of the grid, more than 0.
		float agentRadius;		// More than 0.
		float agentHeight;		// More than 0.
		float maxClimb;			// Steps up to this high connect; from 0 to less than agentHeight.
		float maxSlopeDegrees;	// Surfaces up to this steep are walkable; from 0 to less than 90.
	};

	// A solid box where it is in the world.
	struct Box
	{
		Math::Vector3 center;
		Math::Quaternion rotation;	// Of length 1: the rows of its matrix are the axes of the box.
		Math::Vector3 halfExtents;	// Along the axes of the box, each more than 0.
		std::string_view name;		// Names the box in error messages.
	};

	struct Sphere
	{
		Math::Vector3 center;
		float radius;			// More than 0.
		std::string_view name;	// Names the sphere in error messages.
	};

	// A surface without thickness, like a triangle of terrain. It faces the side that Math::Cross(corners[1] - corners[0],
	// corners[2] - corners[0]) points to and is walkable if that side is up and no steeper than the settings allow.
	struct Triangle
	{
		std::array<Math::Vector3, 3> corners;
		std::string_view name;	// Names the shape of the triangle in error messages.
	};

	// A circle seen from above that the middle of an agent stays out of; the agent radius does not widen it. It holds at every height,
	// so it also takes the ground of the floors above and below its center.
	struct Exclusion
	{
		Math::Vector3 center;	// Its height does not matter.
		float radius;			// More than 0.
		std::string_view name;	// Names the exclusion in error messages.
	};

	// Convex polygons on the walkable surfaces of solid shapes, and paths along them. Built once from the shapes; the same shapes and
	// settings give the same mesh and the same query results to the bit.
	class NavMesh
	{
	public:
		// Voxelizes the shapes, boxes and spheres as solids and triangles as surfaces, keeps the walkable cells, shrinks them by the
		// agent radius and turns them into polygons. Throws std::invalid_argument for a setting outside its range or a shape whose
		// values are not finite, whose size is not more than 0 or whose rotation is not of length 1, and std::runtime_error if the grid
		// would exceed a limit above. No shapes make an empty mesh. The columns of the grid that an exclusion overlaps are not walkable;
		// the edges of the polygons are simplified by up to one cell size, so the mesh and its paths can reach that far into the circle.
		// Exclusions are checked as shapes are, but do not grow the grid.
		NavMesh(const Settings& settings, std::span<const Box> boxes, std::span<const Sphere> spheres, std::span<const Triangle> triangles,
			std::span<const Exclusion> exclusions = {});

		// The point of the mesh nearest to the point, within the box of the half extents around it, or nothing. The height of the
		// mesh follows the walkable surface to about a cell height; in the half cell around the edge of a step it blends the two
		// heights. Throws std::invalid_argument if the point or a half extent is not finite or a half extent is less than 0.
		std::optional<Math::Vector3> FindNearestPoint(const Math::Vector3& point, const Math::Vector3& halfExtents) const;

		// A path along the polygons from the start to the end, as the points where it turns, starting at the start and ending at the
		// end, each at another place seen from above, so that a path between two points at one place is one point; or nothing if
		// there is no path or the start or the end is not on the mesh. A* picks the polygons, measuring through
		// the midpoints of the edges they share, and the path is the shortest through those polygons. A point is on the mesh if the
		// mesh is within one cell size of it horizontally and the agent height vertically, and the path starts and ends at the
		// nearest points of the mesh. Throws std::invalid_argument if a point is not finite.
		std::optional<std::vector<Math::Vector3>> FindPath(const Math::Vector3& start, const Math::Vector3& end) const;

		size_t GetPolygonCount() const;

		// Convex, clockwise seen from above, with three to c_maxPolygonVertices vertices; three in a row can lie on a line. A vertex
		// has the floor height of a cell at its corner, so polygons that share a corner can give it different heights.
		std::span<const Math::Vector3> GetPolygonVertices(size_t polygon) const;

		// For each edge, from vertex i to vertex i + 1, the polygon across it or -1.
		std::span<const int32_t> GetPolygonNeighbors(size_t polygon) const;

	private:
		struct Polygon
		{
			uint32_t firstVertex;	// In m_vertices and m_neighbors.
			uint32_t vertexCount;
			int32_t region;			// The cells it covers have it in m_floors.
			float minX;
			float maxX;
			float minZ;
			float maxZ;
			float minY;				// Of the cells of its region.
			float maxY;
		};

		// A walkable cell: the top of the solid below it, in cells above the grid origin, and its region.
		struct Floor
		{
			uint16_t height;
			int32_t region;
		};

		struct Location
		{
			Math::Vector3 point;
			int32_t polygon;
		};

		std::optional<Location> FindNearest(const Math::Vector3& point, const Math::Vector3& halfExtents) const;
		Math::Vector3 FindClosestPointXZ(int32_t polygon, const Math::Vector3& point) const;
		float GetHeight(int32_t polygon, float x, float z) const;
		std::optional<uint16_t> FindFloor(int32_t x, int32_t z, int32_t region) const;
		std::optional<std::vector<int32_t>> FindCorridor(const Location& start, const Location& end) const;
		std::vector<Math::Vector3> StraightenCorridor(const std::vector<int32_t>& corridor, const Math::Vector3& start,
			const Math::Vector3& end) const;

		Settings m_settings;
		Math::Vector3 m_origin = {};	// The lowest corner of the grid.
		int32_t m_width = 0;			// Columns along x.
		int32_t m_depth = 0;			// Columns along z.
		std::vector<Polygon> m_polygons;
		std::vector<Math::Vector3> m_vertices;
		std::vector<int32_t> m_neighbors;
		std::vector<uint32_t> m_columnFloors;	// For each column in rows along x, where its floors start in m_floors; one more at the end.
		std::vector<Floor> m_floors;
	};
}
