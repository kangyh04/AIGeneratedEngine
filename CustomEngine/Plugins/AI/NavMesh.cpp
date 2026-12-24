// Builds a nav mesh in the steps of Recast (github.com/recastnavigation/recastnavigation): solid heightfield, walkable filters,
// open spans, erosion by the agent radius, regions, contours and convex polygons. The differences from Recast:
// - Boxes and spheres are rasterized as solids, so a span covers all of a shape in its column, not only its surface. Triangles are
//   rasterized as surfaces, as Recast rasterizes them.
// - Regions are monotone (rcBuildRegionsMonotone), but a row joins the region of the row before only where every pair of cells
//   that touch is connected. So a region has one cell per column and no holes, and cells of a region that touch are connected.
// - A contour edge between two regions runs between the corners where the region across changes, which both regions see alike;
//   wall edges are simplified within c_maxContourError. A simplified contour that is not a simple polygon falls back to the
//   cell corners.
// - Circles are cut out after the erosion (Exclusion), as rcMarkCylinderArea with the null area does, but at every height.
// - There is no detail mesh: the mesh keeps the floor height of each walkable cell, which queries interpolate (NavMeshQuery.cpp).
// Each step takes time in proportion to the spans and the columns, except triangulating and merging the polygons of a region.

#include "NavMesh.h"

#include "..\..\Math\Matrix4x4.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <format>
#include <numbers>
#include <stdexcept>
#include <string>

namespace Navigation
{
	namespace
	{
		// Directions from a column to its neighbors: -x, +z, +x, -z. Each turns a quarter from the one before.
		constexpr int c_directionCount = 4;
		constexpr int32_t c_offsetX[c_directionCount] = { -1, 0, 1, 0 };
		constexpr int32_t c_offsetZ[c_directionCount] = { 0, 1, 0, -1 };

		// Where the edge of a cell toward each direction starts, going counterclockwise around the cell in the (x, z) plane.
		constexpr int32_t c_edgeStartX[c_directionCount] = { 0, 1, 1, 0 };
		constexpr int32_t c_edgeStartZ[c_directionCount] = { 1, 1, 0, 0 };

		constexpr int32_t c_none = -1;

		// The walkable top of a span without a walkable surface.
		constexpr uint16_t c_noHeight = 0xFFFF;
		static_assert(c_maxGridHeightCells < c_noHeight, "Heights of cells stay below c_noHeight.");

		// The ceiling of open space that reaches above the grid, and a floor below every column, so that stepping off the grid or
		// into an empty column is a drop. Far enough that adding or taking a height of the grid stays in range.
		constexpr int32_t c_sky = 1 << 30;
		constexpr int32_t c_bottomless = -(1 << 30);

		// How far the squared length of a box rotation can be from 1, as for the transforms of physics.
		constexpr float c_unitRotationTolerance = 1e-3f;

		// Contour edges along walls stay within this many cells of the cells of their region (Recast's maxSimplificationError).
		constexpr double c_maxContourError = 1.0;

		// Erosion measures distances as Recast does: 2 to a side neighbor, 3 to a diagonal one.
		constexpr int32_t c_sideDistance = 2;
		constexpr int32_t c_diagonalDistance = 3;
		constexpr int32_t c_farDistance = 1 << 30;

		// A polygon edge that is not on a contour, between two polygons of one region. Contour edges have the region across them, 0
		// for a wall.
		constexpr int32_t c_insideRegion = -1;

		// Clipping a polygon to a line at most doubles its corners, and box faces have four before four clips.
		constexpr int c_maxClipVertices = 64;

		struct Grid
		{
			Math::Vector3 origin;	// The lowest corner.
			int32_t width;			// Columns along x.
			int32_t depth;			// Columns along z.
			int32_t height;			// Cells along y.
			float cellSize;
			float cellHeight;
			int32_t agentHeight;	// Cells of free space a walkable surface needs above it.
			int32_t climb;			// Cells.
			int32_t radius;			// Columns.
			float minNormalY;		// Of a walkable surface.

			int32_t Column(int32_t x, int32_t z) const
			{
				return z * width + x;
			}

			bool Contains(int32_t x, int32_t z) const
			{
				return x >= 0 && x < width && z >= 0 && z < depth;
			}

			size_t ColumnCount() const
			{
				return static_cast<size_t>(width) * static_cast<size_t>(depth);
			}
		};

		bool IsFinite(const Math::Vector3& vector)
		{
			return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
		}

		bool IsPositive(float value)
		{
			return value > 0.0f && value <= FLT_MAX;	// False for NaN and infinity.
		}

		void CheckSetting(bool valid, const char* name, float value, const char* range)
		{
			if (!valid)
			{
				throw std::invalid_argument(std::format("The nav mesh setting {} is {} instead of {}.", name, value, range));
			}
		}

		void CheckSettings(const Settings& settings)
		{
			CheckSetting(IsPositive(settings.cellSize), "cellSize", settings.cellSize, "more than 0");
			CheckSetting(IsPositive(settings.cellHeight), "cellHeight", settings.cellHeight, "more than 0");
			CheckSetting(IsPositive(settings.agentRadius), "agentRadius", settings.agentRadius, "more than 0");
			CheckSetting(IsPositive(settings.agentHeight), "agentHeight", settings.agentHeight, "more than 0");
			CheckSetting(settings.maxClimb >= 0.0f && settings.maxClimb < settings.agentHeight, "maxClimb", settings.maxClimb,
				"0 or more and less than agentHeight");
			CheckSetting(settings.maxSlopeDegrees >= 0.0f && settings.maxSlopeDegrees < 90.0f, "maxSlopeDegrees",
				settings.maxSlopeDegrees, "0 or more and less than 90");
		}

		[[noreturn]] void ThrowShape(const char* kind, std::string_view name, const std::string& what)
		{
			throw std::invalid_argument(std::format("The {} \"{}\" of the nav mesh has {}.", kind, name, what));
		}

		void CheckCenter(const char* kind, std::string_view name, const Math::Vector3& center)
		{
			if (!IsFinite(center))
			{
				ThrowShape(kind, name, std::format("the center ({}, {}, {}), which is not finite", center.x, center.y, center.z));
			}
		}

		void CheckBox(const Box& box)
		{
			CheckCenter("box", box.name, box.center);
			const Math::Quaternion& rotation = box.rotation;
			const float squaredLength = rotation.x * rotation.x + rotation.y * rotation.y + rotation.z * rotation.z + rotation.w * rotation.w;
			if (!(std::abs(squaredLength - 1.0f) <= c_unitRotationTolerance))
			{
				ThrowShape("box", box.name, std::format("the rotation ({}, {}, {}, {}), which is not of length 1", rotation.x, rotation.y,
					rotation.z, rotation.w));
			}
			const Math::Vector3& half = box.halfExtents;
			if (!IsPositive(half.x) || !IsPositive(half.y) || !IsPositive(half.z))
			{
				ThrowShape("box", box.name, std::format("the half extents ({}, {}, {}) instead of finite values more than 0", half.x, half.y,
					half.z));
			}
		}

		void CheckRound(const char* kind, std::string_view name, const Math::Vector3& center, float radius)
		{
			CheckCenter(kind, name, center);
			if (!IsPositive(radius))
			{
				ThrowShape(kind, name, std::format("the radius {} instead of a finite value more than 0", radius));
			}
		}

		void CheckTriangle(const Triangle& triangle)
		{
			for (const Math::Vector3& corner : triangle.corners)
			{
				if (!IsFinite(corner))
				{
					ThrowShape("triangle", triangle.name, std::format("the corner ({}, {}, {}), which is not finite", corner.x, corner.y,
						corner.z));
				}
			}
		}

		// The cells that cover the length, at least one; throws if they are more than the limit.
		int32_t CountCells(double length, double cellSize, const char* what, int32_t limit)
		{
			const double count = std::max(1.0, std::ceil(length / cellSize));
			if (!(count <= limit))
			{
				throw std::runtime_error(std::format("The nav mesh grid needs {} {}, more than the limit of {}.", count, what, limit));
			}
			return static_cast<int32_t>(count);
		}

		std::array<Math::Vector3, 3> GetAxes(const Box& box)
		{
			const Math::Matrix4x4 matrix = Math::ToMatrix(box.rotation);
			std::array<Math::Vector3, 3> axes;
			for (int axis = 0; axis < 3; axis++)
			{
				axes[axis] = { matrix.m[axis][0], matrix.m[axis][1], matrix.m[axis][2] };
			}
			return axes;
		}

		// Half the size of the bounds of the box along the world axes.
		Math::Vector3 GetReach(const Box& box)
		{
			const std::array<Math::Vector3, 3> axes = GetAxes(box);
			const float half[3] = { box.halfExtents.x, box.halfExtents.y, box.halfExtents.z };
			Math::Vector3 reach = { 0.0f, 0.0f, 0.0f };
			for (int axis = 0; axis < 3; axis++)
			{
				reach.x += std::abs(axes[axis].x) * half[axis];
				reach.y += std::abs(axes[axis].y) * half[axis];
				reach.z += std::abs(axes[axis].z) * half[axis];
			}
			return reach;
		}

		Grid MakeGrid(const Settings& settings, std::span<const Box> boxes, std::span<const Sphere> spheres,
			std::span<const Triangle> triangles)
		{
			Grid grid = {};
			grid.cellSize = settings.cellSize;
			grid.cellHeight = settings.cellHeight;
			grid.agentHeight = CountCells(settings.agentHeight, settings.cellHeight, "cells for the agent height", c_maxGridHeightCells);
			grid.radius = CountCells(settings.agentRadius, settings.cellSize, "columns for the agent radius", c_maxGridAxisCells);
			grid.climb = static_cast<int32_t>(std::floor(static_cast<double>(settings.maxClimb) / settings.cellHeight));
			grid.minNormalY = static_cast<float>(std::cos(settings.maxSlopeDegrees * std::numbers::pi / 180.0));
			if (boxes.empty() && spheres.empty() && triangles.empty())
			{
				return grid;
			}

			Math::Vector3 low = { FLT_MAX, FLT_MAX, FLT_MAX };
			Math::Vector3 high = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
			const auto include = [&](const Math::Vector3& center, const Math::Vector3& reach)
			{
				low = { std::min(low.x, center.x - reach.x), std::min(low.y, center.y - reach.y), std::min(low.z, center.z - reach.z) };
				high = { std::max(high.x, center.x + reach.x), std::max(high.y, center.y + reach.y), std::max(high.z, center.z + reach.z) };
			};
			for (const Box& box : boxes)
			{
				include(box.center, GetReach(box));
			}
			for (const Sphere& sphere : spheres)
			{
				include(sphere.center, { sphere.radius, sphere.radius, sphere.radius });
			}
			for (const Triangle& triangle : triangles)
			{
				for (const Math::Vector3& corner : triangle.corners)
				{
					include(corner, { 0.0f, 0.0f, 0.0f });
				}
			}
			if (!IsFinite(low) || !IsFinite(high))
			{
				throw std::runtime_error("The shapes of the nav mesh reach beyond the range of float.");
			}

			grid.origin = low;
			grid.width = CountCells(static_cast<double>(high.x) - low.x, settings.cellSize, "columns along x", c_maxGridAxisCells);
			grid.depth = CountCells(static_cast<double>(high.z) - low.z, settings.cellSize, "columns along z", c_maxGridAxisCells);
			grid.height = CountCells(static_cast<double>(high.y) - low.y, settings.cellHeight, "cells along y", c_maxGridHeightCells);
			if (static_cast<int64_t>(grid.width) * grid.depth > c_maxGridColumns)
			{
				throw std::runtime_error(std::format("The nav mesh grid needs {} by {} columns, more than the limit of {}.", grid.width,
					grid.depth, c_maxGridColumns));
			}
			return grid;
		}

		// Rasterization (RecastRasterization.cpp) ---------------------------------------------------------------------------------

		// Filled cells of a column that one shape covers.
		struct ShapeSpan
		{
			int32_t column;
			uint16_t bottom;		// The lowest filled cell.
			uint16_t top;			// One above the highest filled cell: the floor of the space above.
			uint16_t walkableTop;	// The highest top of a walkable surface in the span, or c_noHeight.
			auto operator<=>(const ShapeSpan&) const = default;
		};

		void AddSpan(std::vector<ShapeSpan>& spans, const ShapeSpan& span)
		{
			if (static_cast<int64_t>(spans.size()) >= c_maxSpans)
			{
				throw std::runtime_error(std::format("The shapes of the nav mesh fill more than the limit of {} spans.", c_maxSpans));
			}
			spans.push_back(span);
		}

		// What a shape fills of one column.
		struct ColumnExtent
		{
			float minY = FLT_MAX;
			float maxY = -FLT_MAX;
			float maxWalkableY = -FLT_MAX;	// The highest point of a walkable surface.
			bool covered = false;			// The shape fills some area of the column, not only its edge.
		};

		uint16_t ToCell(const Grid& grid, float y, bool roundUp)
		{
			const double cells = (static_cast<double>(y) - grid.origin.y) / grid.cellHeight;
			return static_cast<uint16_t>(std::clamp(roundUp ? std::ceil(cells) : std::floor(cells), 0.0, static_cast<double>(grid.height)));
		}

		void AddExtent(std::vector<ShapeSpan>& spans, const Grid& grid, int32_t column, const ColumnExtent& extent)
		{
			uint16_t bottom = ToCell(grid, extent.minY, false);
			uint16_t top = ToCell(grid, extent.maxY, true);
			if (top <= bottom)
			{
				bottom = std::min(bottom, static_cast<uint16_t>(grid.height - 1));
				top = bottom + 1;
			}
			const uint16_t walkableTop = extent.maxWalkableY > -FLT_MAX ? ToCell(grid, extent.maxWalkableY, true) : c_noHeight;
			AddSpan(spans, { column, bottom, top, walkableTop });
		}

		// The columns whose squares the bounds overlap, clamped to the grid; empty if first > last.
		struct ColumnRange
		{
			int32_t firstX;
			int32_t lastX;
			int32_t firstZ;
			int32_t lastZ;
		};

		ColumnRange GetColumns(const Grid& grid, const Math::Vector3& low, const Math::Vector3& high)
		{
			const auto first = [&](float value, float origin, int32_t count)
			{
				return static_cast<int32_t>(std::clamp(std::floor((static_cast<double>(value) - origin) / grid.cellSize), 0.0,
					static_cast<double>(count - 1)));
			};
			const auto last = [&](float value, float origin, int32_t count)
			{
				return static_cast<int32_t>(std::clamp(std::ceil((static_cast<double>(value) - origin) / grid.cellSize) - 1.0, 0.0,
					static_cast<double>(count - 1)));
			};
			return { first(low.x, grid.origin.x, grid.width), last(high.x, grid.origin.x, grid.width), first(low.z, grid.origin.z, grid.depth),
				last(high.z, grid.origin.z, grid.depth) };
		}

		struct ClipPolygon
		{
			std::array<Math::Vector3, c_maxClipVertices> points;
			int count;
		};

		// Keeps the part where sign * (the x or z coordinate - value) >= 0, putting the new corners exactly on the line, so that a
		// polygon that only touches the line clips to no area.
		void Clip(const ClipPolygon& polygon, bool alongZ, float value, float sign, ClipPolygon& result)
		{
			result.count = 0;
			for (int i = 0; i < polygon.count; i++)
			{
				const Math::Vector3& a = polygon.points[i];
				const Math::Vector3& b = polygon.points[(i + 1) % polygon.count];
				const float distanceA = sign * ((alongZ ? a.z : a.x) - value);
				const float distanceB = sign * ((alongZ ? b.z : b.x) - value);
				if (distanceA >= 0.0f)
				{
					result.points[result.count++] = a;
				}
				if ((distanceA > 0.0f && distanceB < 0.0f) || (distanceA < 0.0f && distanceB > 0.0f))
				{
					Math::Vector3 point = a + (b - a) * (distanceA / (distanceA - distanceB));
					(alongZ ? point.z : point.x) = value;
					result.points[result.count++] = point;
				}
			}
		}

		struct Face
		{
			ClipPolygon corners;
			bool walkable;
			Math::Vector3 low;
			Math::Vector3 high;
		};

		// Fills a box as a solid: in each column it covers, from the lowest to the highest point of its faces in that column.
		void RasterizeBox(const Box& box, const Grid& grid, std::vector<ShapeSpan>& spans)
		{
			const std::array<Math::Vector3, 3> axes = GetAxes(box);
			const float half[3] = { box.halfExtents.x, box.halfExtents.y, box.halfExtents.z };
			std::array<Face, 6> faces;
			for (int face = 0; face < 6; face++)
			{
				const int axis = face / 2;
				const float sign = face % 2 == 0 ? 1.0f : -1.0f;
				const Math::Vector3 normal = axes[axis] * sign;
				const Math::Vector3 center = box.center + normal * half[axis];
				const Math::Vector3 u = axes[(axis + 1) % 3] * half[(axis + 1) % 3];
				const Math::Vector3 v = axes[(axis + 2) % 3] * half[(axis + 2) % 3];
				Face& result = faces[face];
				result.corners.count = 4;
				result.corners.points[0] = center - u - v;
				result.corners.points[1] = center + u - v;
				result.corners.points[2] = center + u + v;
				result.corners.points[3] = center - u + v;
				result.walkable = normal.y >= grid.minNormalY;
				result.low = { FLT_MAX, FLT_MAX, FLT_MAX };
				result.high = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
				for (int corner = 0; corner < 4; corner++)
				{
					const Math::Vector3& point = result.corners.points[corner];
					result.low = { std::min(result.low.x, point.x), std::min(result.low.y, point.y), std::min(result.low.z, point.z) };
					result.high = { std::max(result.high.x, point.x), std::max(result.high.y, point.y), std::max(result.high.z, point.z) };
				}
			}

			const Math::Vector3 reach = GetReach(box);
			const ColumnRange columns = GetColumns(grid, box.center - reach, box.center + reach);
			ClipPolygon clipped;
			ClipPolygon temporary;
			for (int32_t z = columns.firstZ; z <= columns.lastZ; z++)
			{
				const float z0 = grid.origin.z + static_cast<float>(z) * grid.cellSize;
				const float z1 = grid.origin.z + static_cast<float>(z + 1) * grid.cellSize;
				for (int32_t x = columns.firstX; x <= columns.lastX; x++)
				{
					const float x0 = grid.origin.x + static_cast<float>(x) * grid.cellSize;
					const float x1 = grid.origin.x + static_cast<float>(x + 1) * grid.cellSize;
					ColumnExtent extent;
					for (const Face& face : faces)
					{
						if (face.high.x < x0 || face.low.x > x1 || face.high.z < z0 || face.low.z > z1)
						{
							continue;
						}
						Clip(face.corners, false, x0, 1.0f, temporary);
						Clip(temporary, false, x1, -1.0f, clipped);
						Clip(clipped, true, z0, 1.0f, temporary);
						Clip(temporary, true, z1, -1.0f, clipped);
						float area = 0.0f;
						for (int i = 0; i < clipped.count; i++)
						{
							const Math::Vector3& a = clipped.points[i];
							const Math::Vector3& b = clipped.points[(i + 1) % clipped.count];
							area += a.x * b.z - b.x * a.z;
							extent.minY = std::min(extent.minY, a.y);
							extent.maxY = std::max(extent.maxY, a.y);
							if (face.walkable)
							{
								extent.maxWalkableY = std::max(extent.maxWalkableY, a.y);
							}
						}
						extent.covered = extent.covered || area != 0.0f;
					}
					if (extent.covered)
					{
						AddExtent(spans, grid, grid.Column(x, z), extent);
					}
				}
			}
		}

		// The surface of a sphere is as steep as the angle at its center from the top, so the flattest and highest point of a column is
		// the one nearest to the center horizontally.
		void RasterizeSphere(const Sphere& sphere, const Grid& grid, std::vector<ShapeSpan>& spans)
		{
			const float radius = sphere.radius;
			const float maxWalkableDistance = radius * std::sqrt(std::max(0.0f, 1.0f - grid.minNormalY * grid.minNormalY));
			const Math::Vector3 reach = { radius, radius, radius };
			const ColumnRange columns = GetColumns(grid, sphere.center - reach, sphere.center + reach);
			for (int32_t z = columns.firstZ; z <= columns.lastZ; z++)
			{
				const float z0 = grid.origin.z + static_cast<float>(z) * grid.cellSize;
				const float z1 = grid.origin.z + static_cast<float>(z + 1) * grid.cellSize;
				const float distanceZ = std::max({ z0 - sphere.center.z, 0.0f, sphere.center.z - z1 });
				for (int32_t x = columns.firstX; x <= columns.lastX; x++)
				{
					const float x0 = grid.origin.x + static_cast<float>(x) * grid.cellSize;
					const float x1 = grid.origin.x + static_cast<float>(x + 1) * grid.cellSize;
					const float distanceX = std::max({ x0 - sphere.center.x, 0.0f, sphere.center.x - x1 });
					const float squaredDistance = distanceX * distanceX + distanceZ * distanceZ;
					if (!(squaredDistance < radius * radius))
					{
						continue;
					}
					const float halfHeight = std::sqrt(radius * radius - squaredDistance);
					ColumnExtent extent;
					extent.minY = sphere.center.y - halfHeight;
					extent.maxY = sphere.center.y + halfHeight;
					if (squaredDistance <= maxWalkableDistance * maxWalkableDistance)
					{
						extent.maxWalkableY = extent.maxY;
					}
					extent.covered = true;
					AddExtent(spans, grid, grid.Column(x, z), extent);
				}
			}
		}

		// Fills the surface of a triangle as rasterizeTri does: in each column where it keeps at least three corners after clipping to
		// the square of the column, from the lowest to the highest of them. So an upright triangle fills the columns it runs through,
		// and one that only touches a column along an edge does not fill it.
		void RasterizeTriangle(const Triangle& triangle, const Grid& grid, std::vector<ShapeSpan>& spans)
		{
			const std::array<Math::Vector3, 3>& corners = triangle.corners;
			const Math::Vector3 normal = Math::Cross(corners[1] - corners[0], corners[2] - corners[0]);
			const float length = Math::Length(normal);
			const bool walkable = length > 0.0f && normal.y >= grid.minNormalY * length;
			ClipPolygon polygon;
			polygon.count = 3;
			Math::Vector3 low = corners[0];
			Math::Vector3 high = corners[0];
			for (int corner = 0; corner < 3; corner++)
			{
				const Math::Vector3& point = corners[corner];
				polygon.points[corner] = point;
				low = { std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z) };
				high = { std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z) };
			}

			const ColumnRange columns = GetColumns(grid, low, high);
			ClipPolygon clipped;
			ClipPolygon temporary;
			for (int32_t z = columns.firstZ; z <= columns.lastZ; z++)
			{
				const float z0 = grid.origin.z + static_cast<float>(z) * grid.cellSize;
				const float z1 = grid.origin.z + static_cast<float>(z + 1) * grid.cellSize;
				for (int32_t x = columns.firstX; x <= columns.lastX; x++)
				{
					const float x0 = grid.origin.x + static_cast<float>(x) * grid.cellSize;
					const float x1 = grid.origin.x + static_cast<float>(x + 1) * grid.cellSize;
					Clip(polygon, false, x0, 1.0f, temporary);
					Clip(temporary, false, x1, -1.0f, clipped);
					Clip(clipped, true, z0, 1.0f, temporary);
					Clip(temporary, true, z1, -1.0f, clipped);
					if (clipped.count < 3)
					{
						continue;
					}
					ColumnExtent extent;
					for (int i = 0; i < clipped.count; i++)
					{
						extent.minY = std::min(extent.minY, clipped.points[i].y);
						extent.maxY = std::max(extent.maxY, clipped.points[i].y);
					}
					if (walkable)
					{
						extent.maxWalkableY = extent.maxY;
					}
					extent.covered = true;
					AddExtent(spans, grid, grid.Column(x, z), extent);
				}
			}
		}

		// Solid spans (RecastFilter.cpp) -------------------------------------------------------------------------------------------

		struct SolidSpan
		{
			uint16_t bottom;
			uint16_t top;
			uint16_t walkableTop;
			bool walkable;
		};

		// For each column its solid spans from the bottom up, apart from one another.
		struct Heightfield
		{
			std::vector<int32_t> columnStarts;	// For each column in rows along x, its first span; one more at the end.
			std::vector<SolidSpan> spans;
		};

		uint16_t HigherWalkableTop(uint16_t a, uint16_t b)
		{
			if (a == c_noHeight)
			{
				return b;
			}
			return b == c_noHeight ? a : std::max(a, b);
		}

		// Joins the spans of the shapes that overlap or touch in a column, so that the result does not depend on the order of the
		// shapes.
		Heightfield JoinSpans(std::vector<ShapeSpan>& shapeSpans, const Grid& grid)
		{
			std::ranges::sort(shapeSpans);
			Heightfield field;
			field.columnStarts.resize(grid.ColumnCount() + 1);
			size_t next = 0;
			for (size_t column = 0; column < grid.ColumnCount(); column++)
			{
				const size_t start = field.spans.size();
				field.columnStarts[column] = static_cast<int32_t>(start);
				for (; next < shapeSpans.size() && shapeSpans[next].column == static_cast<int32_t>(column); next++)
				{
					const ShapeSpan& shapeSpan = shapeSpans[next];
					if (field.spans.size() > start && field.spans.back().top >= shapeSpan.bottom)
					{
						SolidSpan& last = field.spans.back();
						last.top = std::max(last.top, shapeSpan.top);
						last.walkableTop = HigherWalkableTop(last.walkableTop, shapeSpan.walkableTop);
						continue;
					}
					field.spans.push_back({ shapeSpan.bottom, shapeSpan.top, shapeSpan.walkableTop, false });
				}
			}
			field.columnStarts[grid.ColumnCount()] = static_cast<int32_t>(field.spans.size());
			return field;
		}

		// The floor of the open space above the span with the index in the column.
		int32_t CeilingAbove(const Heightfield& field, int32_t column, int32_t index)
		{
			return index + 1 < field.columnStarts[column + 1] ? field.spans[index + 1].bottom : c_sky;
		}

		// A span is walkable if a walkable surface reaches to within the climb of its top: a low obstacle on a floor stays walkable.
		void MarkWalkable(Heightfield& field, const Grid& grid)
		{
			for (SolidSpan& span : field.spans)
			{
				span.walkable = span.walkableTop != c_noHeight && span.top - span.walkableTop <= grid.climb;
			}
		}

		// An obstacle within the climb above a walkable span of its column is walkable too (rcFilterLowHangingWalkableObstacles).
		void FilterLowObstacles(Heightfield& field, const Grid& grid)
		{
			for (size_t column = 0; column < grid.ColumnCount(); column++)
			{
				bool belowWalkable = false;
				int32_t belowTop = 0;
				for (int32_t index = field.columnStarts[column]; index < field.columnStarts[column + 1]; index++)
				{
					SolidSpan& span = field.spans[index];
					const bool walkable = span.walkable;
					if (!walkable && belowWalkable && span.top - belowTop <= grid.climb)
					{
						span.walkable = true;
					}
					belowWalkable = walkable;
					belowTop = span.top;
				}
			}
		}

		// Unwalkable: a span from which the agent can step down more than the climb into a neighboring column, and one whose reachable
		// neighbors differ by more than the climb, which is steep ground (rcFilterLedgeSpans). Off the grid is a drop.
		void FilterLedges(Heightfield& field, const Grid& grid)
		{
			for (int32_t z = 0; z < grid.depth; z++)
			{
				for (int32_t x = 0; x < grid.width; x++)
				{
					const int32_t column = grid.Column(x, z);
					// In each neighboring column, the lowest open space that the spans from here up can share with it: spans go up, so
					// a space too low for one is too low for the next. Space -1 is below the first span.
					std::array<int32_t, c_directionCount> lowestSpaces = { -1, -1, -1, -1 };
					for (int32_t index = field.columnStarts[column]; index < field.columnStarts[column + 1]; index++)
					{
						SolidSpan& span = field.spans[index];
						if (!span.walkable)
						{
							continue;
						}
						const int32_t floor = span.top;
						const int32_t ceiling = CeilingAbove(field, column, index);
						int32_t lowestDrop = INT32_MAX;
						int32_t lowestReachable = floor;
						int32_t highestReachable = floor;
						const auto consider = [&](int32_t neighborFloor, int32_t neighborCeiling)
						{
							if (std::min(ceiling, neighborCeiling) - std::max(floor, neighborFloor) < grid.agentHeight)
							{
								return;
							}
							const int32_t drop = neighborFloor - floor;
							lowestDrop = std::min(lowestDrop, drop);
							if (std::abs(drop) <= grid.climb)
							{
								lowestReachable = std::min(lowestReachable, neighborFloor);
								highestReachable = std::max(highestReachable, neighborFloor);
							}
						};
						for (int direction = 0; direction < c_directionCount; direction++)
						{
							const int32_t neighborX = x + c_offsetX[direction];
							const int32_t neighborZ = z + c_offsetZ[direction];
							if (!grid.Contains(neighborX, neighborZ))
							{
								consider(c_bottomless, c_sky);
								continue;
							}
							const int32_t first = field.columnStarts[grid.Column(neighborX, neighborZ)];
							const int32_t count = field.columnStarts[grid.Column(neighborX, neighborZ) + 1] - first;
							const auto spaceFloor = [&](int32_t space) { return space < 0 ? c_bottomless : static_cast<int32_t>(field.spans[first + space].top); };
							const auto spaceCeiling = [&](int32_t space) { return space + 1 < count ? static_cast<int32_t>(field.spans[first + space + 1].bottom) : c_sky; };
							int32_t& lowest = lowestSpaces[direction];
							while (spaceCeiling(lowest) < floor + grid.agentHeight)
							{
								lowest++;
							}
							for (int32_t space = lowest; space < count && spaceFloor(space) <= ceiling - grid.agentHeight; space++)
							{
								consider(spaceFloor(space), spaceCeiling(space));
							}
						}
						if (lowestDrop < -grid.climb || highestReachable - lowestReachable > grid.climb)
						{
							span.walkable = false;
						}
					}
				}
			}
		}

		// Unwalkable: a span with less free space above it than the agent height (rcFilterWalkableLowHeightSpans). Links need that space
		// anyway; this keeps the open spans of a column more than the agent height apart, so that BuildOpenField looks at few of them.
		void FilterLowCeilings(Heightfield& field, const Grid& grid)
		{
			for (size_t column = 0; column < grid.ColumnCount(); column++)
			{
				for (int32_t index = field.columnStarts[column]; index < field.columnStarts[column + 1]; index++)
				{
					SolidSpan& span = field.spans[index];
					if (span.walkable && CeilingAbove(field, static_cast<int32_t>(column), index) - span.top < grid.agentHeight)
					{
						span.walkable = false;
					}
				}
			}
		}

		// Open spans (rcBuildCompactHeightfield) ---------------------------------------------------------------------------------

		// The free space above a walkable span.
		struct OpenSpan
		{
			int32_t floor;
			int32_t ceiling;	// c_sky if nothing is above.
			std::array<int32_t, c_directionCount> links;	// The connected open span in each neighboring column, or c_none.
		};

		struct OpenField
		{
			std::vector<int32_t> columnStarts;	// For each column in rows along x, its first open span; one more at the end.
			std::vector<OpenSpan> spans;
		};

		// Two open spans of neighboring columns connect if the agent fits through and can step between their floors. Open spans of a
		// column are more than the agent height apart, so at most two are within the climb of a span; since maxClimb is less than
		// agentHeight, at most one of them shares the agent height of space with it, and the link goes both ways.
		OpenField BuildOpenField(const Heightfield& field, const Grid& grid)
		{
			OpenField open;
			open.columnStarts.resize(grid.ColumnCount() + 1);
			for (size_t column = 0; column < grid.ColumnCount(); column++)
			{
				open.columnStarts[column] = static_cast<int32_t>(open.spans.size());
				for (int32_t index = field.columnStarts[column]; index < field.columnStarts[column + 1]; index++)
				{
					if (field.spans[index].walkable)
					{
						open.spans.push_back({ field.spans[index].top, CeilingAbove(field, static_cast<int32_t>(column), index),
							{ c_none, c_none, c_none, c_none } });
					}
				}
			}
			open.columnStarts[grid.ColumnCount()] = static_cast<int32_t>(open.spans.size());

			for (int32_t z = 0; z < grid.depth; z++)
			{
				for (int32_t x = 0; x < grid.width; x++)
				{
					const int32_t column = grid.Column(x, z);
					// In each neighboring column, the lowest span that the spans from here up can step to.
					std::array<int32_t, c_directionCount> lowestCandidates = {};
					for (int direction = 0; direction < c_directionCount; direction++)
					{
						const int32_t neighborX = x + c_offsetX[direction];
						const int32_t neighborZ = z + c_offsetZ[direction];
						lowestCandidates[direction] = grid.Contains(neighborX, neighborZ) ? open.columnStarts[grid.Column(neighborX, neighborZ)] : c_none;
					}
					for (int32_t index = open.columnStarts[column]; index < open.columnStarts[column + 1]; index++)
					{
						OpenSpan& span = open.spans[index];
						for (int direction = 0; direction < c_directionCount; direction++)
						{
							int32_t& candidate = lowestCandidates[direction];
							if (candidate == c_none)
							{
								continue;
							}
							const int32_t end = open.columnStarts[grid.Column(x + c_offsetX[direction], z + c_offsetZ[direction]) + 1];
							while (candidate < end && open.spans[candidate].floor < span.floor - grid.climb)
							{
								candidate++;
							}
							for (int32_t neighbor = candidate; neighbor < end && open.spans[neighbor].floor <= span.floor + grid.climb; neighbor++)
							{
								const OpenSpan& other = open.spans[neighbor];
								if (std::min(span.ceiling, other.ceiling) - std::max(span.floor, other.floor) >= grid.agentHeight)
								{
									span.links[direction] = neighbor;
									break;
								}
							}
						}
					}
				}
			}
			return open;
		}

		// Erosion (rcErodeWalkableArea) ------------------------------------------------------------------------------------------

		// Removes the open spans nearer than the agent radius to a span that misses a neighbor: a wall, a ledge or the edge of the grid.
		std::vector<bool> Erode(const OpenField& open, const Grid& grid)
		{
			std::vector<int32_t> distances(open.spans.size());
			for (size_t index = 0; index < open.spans.size(); index++)
			{
				const std::array<int32_t, c_directionCount>& links = open.spans[index].links;
				distances[index] = std::ranges::find(links, c_none) != links.end() ? 0 : c_farDistance;
			}
			const auto relax = [&](int32_t index, int sideDirection, int diagonalDirection)
			{
				const int32_t side = open.spans[index].links[sideDirection];
				if (side == c_none)
				{
					return;
				}
				distances[index] = std::min(distances[index], distances[side] + c_sideDistance);
				const int32_t diagonal = open.spans[side].links[diagonalDirection];
				if (diagonal != c_none)
				{
					distances[index] = std::min(distances[index], distances[diagonal] + c_diagonalDistance);
				}
			};
			// The first pass reaches from -x and -z, the second from +x and +z, each with the diagonal beyond the side neighbor.
			for (int32_t index = 0; index < static_cast<int32_t>(open.spans.size()); index++)
			{
				relax(index, 0, 3);
				relax(index, 3, 2);
			}
			for (int32_t index = static_cast<int32_t>(open.spans.size()) - 1; index >= 0; index--)
			{
				relax(index, 2, 1);
				relax(index, 1, 0);
			}

			std::vector<bool> removed(open.spans.size());
			for (size_t index = 0; index < open.spans.size(); index++)
			{
				removed[index] = distances[index] < grid.radius * c_sideDistance;
			}
			return removed;
		}

		// Removes the open spans of the columns whose squares overlap the circle, at every height.
		void Exclude(const Exclusion& exclusion, const OpenField& open, const Grid& grid, std::vector<bool>& removed)
		{
			// In double, which holds the square of every float.
			const double radius = exclusion.radius;
			const Math::Vector3 reach = { exclusion.radius, exclusion.radius, exclusion.radius };
			const ColumnRange columns = GetColumns(grid, exclusion.center - reach, exclusion.center + reach);
			const auto distance = [&](float origin, int32_t cell, float center)
			{
				const double low = origin + static_cast<double>(cell) * grid.cellSize;
				const double high = origin + static_cast<double>(cell + 1) * grid.cellSize;
				return std::max({ low - center, 0.0, center - high });
			};
			for (int32_t z = columns.firstZ; z <= columns.lastZ; z++)
			{
				const double distanceZ = distance(grid.origin.z, z, exclusion.center.z);
				for (int32_t x = columns.firstX; x <= columns.lastX; x++)
				{
					const double distanceX = distance(grid.origin.x, x, exclusion.center.x);
					if (distanceX * distanceX + distanceZ * distanceZ >= radius * radius)
					{
						continue;
					}
					const int32_t column = grid.Column(x, z);
					for (int32_t index = open.columnStarts[column]; index < open.columnStarts[column + 1]; index++)
					{
						removed[index] = true;
					}
				}
			}
		}

		// Regions (rcBuildRegionsMonotone) ---------------------------------------------------------------------------------------

		bool IsLinked(const OpenField& open, const std::vector<bool>& removed, int32_t index, int direction)
		{
			const int32_t link = open.spans[index].links[direction];
			return link != c_none && !removed[link];
		}

		// Region numbers from 1 for the open spans that are not removed, 0 for the others. Goes along rows of increasing z. A run of
		// connected spans along x takes the region of the row before if it connects to that region alone, no other run of its row
		// does, and it connects to each cell of that region that it touches; otherwise it starts a region. A run has one span in each
		// column of its range, and so has a region in a row, so the run touches as many cells of the region as their ranges share.
		// Cells of a region that neighbor each other are so always linked, and the contour of a region is a simple polygon.
		std::vector<int32_t> BuildRegions(const OpenField& open, const Grid& grid, const std::vector<bool>& removed, int32_t& regionCount)
		{
			struct Run
			{
				int32_t firstX;
				int32_t lastX;
				int32_t regionBefore = 0;	// The region of the spans it connects to in the row before, 0 if none.
				int32_t connections = 0;	// Its spans that connect to that region.
				bool joins = true;			// False once it connects to two regions.
				int32_t region = 0;
			};
			// The columns of each region in the last row it has cells in.
			struct Range
			{
				int32_t firstX;
				int32_t lastX;
			};
			std::vector<int32_t> regions(open.spans.size(), 0);
			std::vector<int32_t> runOfSpan(open.spans.size(), c_none);
			std::vector<Run> runs;
			std::vector<Range> ranges(1);
			std::vector<int32_t> runsJoining(1);	// For each region, the runs of this row that would join it.
			for (int32_t z = 0; z < grid.depth; z++)
			{
				runs.clear();
				for (int32_t x = 0; x < grid.width; x++)
				{
					const int32_t column = grid.Column(x, z);
					for (int32_t index = open.columnStarts[column]; index < open.columnStarts[column + 1]; index++)
					{
						if (removed[index])
						{
							continue;
						}
						int32_t run;
						if (IsLinked(open, removed, index, 0))
						{
							run = runOfSpan[open.spans[index].links[0]];
						}
						else
						{
							run = static_cast<int32_t>(runs.size());
							runs.push_back({ x, x });
						}
						runOfSpan[index] = run;
						Run& current = runs[run];
						current.lastX = x;
						if (IsLinked(open, removed, index, 3))
						{
							const int32_t before = regions[open.spans[index].links[3]];
							if (current.regionBefore == 0 || current.regionBefore == before)
							{
								current.regionBefore = before;
								current.connections++;
							}
							else
							{
								current.joins = false;
							}
						}
					}
				}

				for (Run& run : runs)
				{
					if (run.regionBefore == 0)
					{
						continue;
					}
					const Range& range = ranges[run.regionBefore];
					const int32_t shared = std::min(run.lastX, range.lastX) - std::max(run.firstX, range.firstX) + 1;
					run.joins = run.joins && run.connections == shared;
					if (run.joins)
					{
						runsJoining[run.regionBefore]++;
					}
				}
				for (Run& run : runs)
				{
					if (run.joins && run.regionBefore != 0 && runsJoining[run.regionBefore] == 1)
					{
						run.region = run.regionBefore;
					}
					else
					{
						run.region = static_cast<int32_t>(ranges.size());
						ranges.emplace_back();
						runsJoining.push_back(0);
					}
				}
				for (const Run& run : runs)
				{
					runsJoining[run.regionBefore] = 0;
					ranges[run.region] = { run.firstX, run.lastX };
				}

				for (int32_t x = 0; x < grid.width; x++)
				{
					const int32_t column = grid.Column(x, z);
					for (int32_t index = open.columnStarts[column]; index < open.columnStarts[column + 1]; index++)
					{
						if (!removed[index])
						{
							regions[index] = runs[runOfSpan[index]].region;
						}
					}
				}
			}
			regionCount = static_cast<int32_t>(ranges.size());
			return regions;
		}

		// Contours (RecastContour.cpp) -------------------------------------------------------------------------------------------

		struct Point
		{
			int32_t x;
			int32_t z;
		};

		// Twice the signed area of the triangle in the (x, z) plane: positive if c is left of a to b, counterclockwise.
		int64_t Cross(const Point& a, const Point& b, const Point& c)
		{
			return static_cast<int64_t>(b.x - a.x) * (c.z - a.z) - static_cast<int64_t>(b.z - a.z) * (c.x - a.x);
		}

		int64_t Dot(const Point& origin, const Point& a, const Point& b)
		{
			return static_cast<int64_t>(a.x - origin.x) * (b.x - origin.x) + static_cast<int64_t>(a.z - origin.z) * (b.z - origin.z);
		}

		int64_t SquaredLength(const Point& a, const Point& b)
		{
			return Dot(a, b, b);
		}

		// A corner of a cell, counterclockwise around its region, with the edge that starts at it.
		struct ContourVertex
		{
			Point corner;
			uint16_t height;	// The floor of the cell of the region whose edge starts here.
			int32_t across;		// The region across the edge, 0 for a wall.
		};

		// Walks the edges of the cells of the region that face other cells, keeping the region on the left. Starts at the -z edge of
		// its first cell, which is on the boundary because that cell is in the first row of the region. Cells of a region that touch
		// are connected, so the walk follows links.
		std::vector<ContourVertex> TraceContour(const OpenField& open, const std::vector<int32_t>& regions, int32_t region, Point startCell,
			int32_t startSpan, int32_t cellCount)
		{
			const auto linkInRegion = [&](int32_t index, int direction)
			{
				const int32_t link = open.spans[index].links[direction];
				return link != c_none && regions[link] == region ? link : c_none;
			};
			std::vector<ContourVertex> contour;
			Point cell = startCell;
			int32_t span = startSpan;
			int direction = 3;
			const int64_t maxSteps = 4 * static_cast<int64_t>(cellCount) + c_directionCount;
			do
			{
				if (static_cast<int64_t>(contour.size()) > maxSteps)
				{
					throw std::logic_error(std::format("The contour of nav mesh region {} does not close.", region));
				}
				const int32_t link = open.spans[span].links[direction];
				contour.push_back({ { cell.x + c_edgeStartX[direction], cell.z + c_edgeStartZ[direction] },
					static_cast<uint16_t>(open.spans[span].floor), link == c_none ? 0 : regions[link] });

				// The edge ends where the next one of the cell starts; the boundary goes on along it, along the side neighbor or around
				// the diagonal one.
				const int turnLeft = (direction + 3) % c_directionCount;
				const int32_t side = linkInRegion(span, turnLeft);
				if (side == c_none)
				{
					direction = turnLeft;
					continue;
				}
				const int32_t diagonal = linkInRegion(side, direction);
				if (diagonal == c_none)
				{
					cell = { cell.x + c_offsetX[turnLeft], cell.z + c_offsetZ[turnLeft] };
					span = side;
					continue;
				}
				cell = { cell.x + c_offsetX[turnLeft] + c_offsetX[direction], cell.z + c_offsetZ[turnLeft] + c_offsetZ[direction] };
				span = diagonal;
				direction = (direction + 1) % c_directionCount;
			}
			while (span != startSpan || direction != 3);
			return contour;
		}

		double SquaredDistanceToSegment(const Point& point, const Point& a, const Point& b)
		{
			const double length = static_cast<double>(SquaredLength(a, b));
			const double t = std::clamp(static_cast<double>(Dot(a, b, point)) / length, 0.0, 1.0);
			const double dx = a.x + t * (b.x - a.x) - point.x;
			const double dz = a.z + t * (b.z - a.z) - point.z;
			return dx * dx + dz * dz;
		}

		// Removes the vertices that lie on a line between their neighbors and that the contour may lose: not where the region across
		// changes, which the region across needs too.
		std::vector<int32_t> RemoveStraightVertices(const std::vector<ContourVertex>& contour, const std::vector<int32_t>& indices,
			const std::vector<bool>& kept)
		{
			const auto straight = [&](int32_t a, int32_t b, int32_t c)
			{
				const Point& pa = contour[a].corner;
				const Point& pb = contour[b].corner;
				const Point& pc = contour[c].corner;
				return !kept[b] && Cross(pa, pb, pc) == 0 && Dot(pb, pa, pc) < 0;
			};
			std::vector<int32_t> result;
			for (int32_t index : indices)
			{
				result.push_back(index);
				while (result.size() >= 3 && straight(result[result.size() - 3], result[result.size() - 2], result.back()))
				{
					result.erase(result.end() - 2);
				}
			}
			while (result.size() > 3)
			{
				if (straight(result[result.size() - 2], result.back(), result.front()))
				{
					result.pop_back();
				}
				else if (straight(result.back(), result.front(), result[1]))
				{
					result.erase(result.begin());
				}
				else
				{
					break;
				}
			}
			return result;
		}

		bool SegmentsTouch(const Point& a, const Point& b, const Point& c, const Point& d)
		{
			const auto sign = [](int64_t value) { return (value > 0) - (value < 0); };
			const int sideC = sign(Cross(a, b, c));
			const int sideD = sign(Cross(a, b, d));
			const int sideA = sign(Cross(c, d, a));
			const int sideB = sign(Cross(c, d, b));
			if (sideC == 0 && sideD == 0)
			{
				return std::max(a.x, b.x) >= std::min(c.x, d.x) && std::max(c.x, d.x) >= std::min(a.x, b.x) &&
					std::max(a.z, b.z) >= std::min(c.z, d.z) && std::max(c.z, d.z) >= std::min(a.z, b.z);
			}
			return sideC * sideD <= 0 && sideA * sideB <= 0;
		}

		// Counterclockwise with an area, no edge of no length or folding back onto the one before, no two other edges touching.
		bool IsSimplePolygon(const std::vector<Point>& points)
		{
			const size_t count = points.size();
			if (count < 3)
			{
				return false;
			}
			int64_t area = 0;
			for (size_t i = 0; i < count; i++)
			{
				area += Cross({ 0, 0 }, points[i], points[(i + 1) % count]);
				const Point& before = points[(i + count - 1) % count];
				const Point& after = points[(i + 1) % count];
				const bool repeated = points[i].x == after.x && points[i].z == after.z;
				if (repeated || (Cross(before, points[i], after) == 0 && Dot(points[i], before, after) > 0))
				{
					return false;
				}
			}
			if (area <= 0)
			{
				return false;
			}
			for (size_t i = 0; i < count; i++)
			{
				for (size_t j = i + 2; j < count; j++)
				{
					if (i == 0 && j == count - 1)
					{
						continue;
					}
					if (SegmentsTouch(points[i], points[i + 1], points[j], points[(j + 1) % count]))
					{
						return false;
					}
				}
			}
			return true;
		}

		std::vector<Point> GetCorners(const std::vector<ContourVertex>& contour, const std::vector<int32_t>& indices)
		{
			std::vector<Point> corners;
			for (int32_t index : indices)
			{
				corners.push_back(contour[index].corner);
			}
			return corners;
		}

		// The indices of the vertices of the raw contour that the simplified contour keeps, and of those that the unsimplified one
		// keeps. Keeps every vertex where the region across changes and every vertex along other regions; along walls adds the
		// farthest vertex from an edge while it is farther than c_maxContourError (rcBuildContours' simplifyContour).
		struct ContourChoices
		{
			std::vector<int32_t> simplified;
			std::vector<int32_t> unsimplified;
		};

		ContourChoices SimplifyContour(const std::vector<ContourVertex>& contour)
		{
			const int32_t count = static_cast<int32_t>(contour.size());
			std::vector<bool> changes(count);
			std::vector<int32_t> simplified;
			for (int32_t i = 0; i < count; i++)
			{
				changes[i] = contour[i].across != contour[(i + count - 1) % count].across;
				if (changes[i])
				{
					simplified.push_back(i);
				}
			}
			if (simplified.empty())
			{
				// All walls: starts from the lowest and the highest corner.
				const auto lower = [&](int32_t a, int32_t b)
				{
					const Point& pa = contour[a].corner;
					const Point& pb = contour[b].corner;
					return pa.x < pb.x || (pa.x == pb.x && pa.z < pb.z);
				};
				int32_t lowest = 0;
				int32_t highest = 0;
				for (int32_t i = 1; i < count; i++)
				{
					lowest = lower(i, lowest) ? i : lowest;
					highest = lower(highest, i) ? i : highest;
				}
				simplified = { std::min(lowest, highest), std::max(lowest, highest) };
			}

			const double maxSquaredError = c_maxContourError * c_maxContourError;
			for (size_t i = 0; i < simplified.size();)
			{
				const int32_t a = simplified[i];
				const int32_t b = simplified[(i + 1) % simplified.size()];
				const int32_t span = (b - a + count) % count;
				if (contour[a].across != 0)
				{
					if (span > 1)
					{
						simplified.insert(simplified.begin() + static_cast<ptrdiff_t>(i) + 1, (a + 1) % count);
					}
					i++;
					continue;
				}
				int32_t farthest = c_none;
				double farthestDistance = maxSquaredError;
				for (int32_t step = 1; step < span; step++)
				{
					const int32_t k = (a + step) % count;
					const double distance = SquaredDistanceToSegment(contour[k].corner, contour[a].corner, contour[b].corner);
					if (distance > farthestDistance)
					{
						farthest = k;
						farthestDistance = distance;
					}
				}
				if (farthest == c_none)
				{
					i++;
				}
				else
				{
					simplified.insert(simplified.begin() + static_cast<ptrdiff_t>(i) + 1, farthest);
				}
			}

			std::vector<int32_t> all(count);
			for (int32_t i = 0; i < count; i++)
			{
				all[i] = i;
			}
			return { RemoveStraightVertices(contour, simplified, changes), RemoveStraightVertices(contour, all, changes) };
		}

		// Polygons (RecastMesh.cpp) ----------------------------------------------------------------------------------------------

		using Triangle = std::array<int32_t, 3>;

		// Ear clipping of a simple counterclockwise polygon, cutting the ear with the shortest diagonal first; nothing if it has fewer
		// than three points, finds no ear or is left with a triangle that does not turn left. An ear tip turns left and its triangle
		// holds no other vertex, also not on its edges.
		std::optional<std::vector<Triangle>> Triangulate(const std::vector<Point>& points)
		{
			if (points.size() < 3)
			{
				return std::nullopt;
			}
			std::vector<int32_t> remaining(points.size());
			for (size_t i = 0; i < points.size(); i++)
			{
				remaining[i] = static_cast<int32_t>(i);
			}
			const auto isEar = [&](size_t i)
			{
				const size_t count = remaining.size();
				const Point& a = points[remaining[(i + count - 1) % count]];
				const Point& b = points[remaining[i]];
				const Point& c = points[remaining[(i + 1) % count]];
				if (Cross(a, b, c) <= 0)
				{
					return false;
				}
				for (size_t j = 0; j < count; j++)
				{
					if (j == i || j == (i + count - 1) % count || j == (i + 1) % count)
					{
						continue;
					}
					const Point& p = points[remaining[j]];
					if (Cross(a, b, p) >= 0 && Cross(b, c, p) >= 0 && Cross(c, a, p) >= 0)
					{
						return false;
					}
				}
				return true;
			};
			std::vector<bool> ears(remaining.size());
			for (size_t i = 0; i < remaining.size(); i++)
			{
				ears[i] = isEar(i);
			}

			std::vector<Triangle> triangles;
			while (remaining.size() > 3)
			{
				const size_t count = remaining.size();
				const auto findShortest = [&]()
				{
					size_t best = count;
					int64_t bestLength = 0;
					for (size_t i = 0; i < count; i++)
					{
						if (!ears[i])
						{
							continue;
						}
						const int64_t length = SquaredLength(points[remaining[(i + count - 1) % count]], points[remaining[(i + 1) % count]]);
						if (best == count || length < bestLength)
						{
							best = i;
							bestLength = length;
						}
					}
					return best;
				};
				size_t ear = findShortest();
				if (ear == count)
				{
					// Cutting an ear only changes its neighbors, but recheck all before giving up.
					for (size_t i = 0; i < count; i++)
					{
						ears[i] = isEar(i);
					}
					ear = findShortest();
					if (ear == count)
					{
						return std::nullopt;
					}
				}
				triangles.push_back({ remaining[(ear + count - 1) % count], remaining[ear], remaining[(ear + 1) % count] });
				remaining.erase(remaining.begin() + static_cast<ptrdiff_t>(ear));
				ears.erase(ears.begin() + static_cast<ptrdiff_t>(ear));
				const size_t before = (ear + remaining.size() - 1) % remaining.size();
				const size_t after = ear % remaining.size();
				ears[before] = isEar(before);
				ears[after] = isEar(after);
			}
			if (Cross(points[remaining[0]], points[remaining[1]], points[remaining[2]]) <= 0)
			{
				return std::nullopt;
			}
			triangles.push_back({ remaining[0], remaining[1], remaining[2] });
			return triangles;
		}

		// A convex polygon of contour vertices, with the kind of the edge that starts at each: the region across, 0 for a wall, or
		// c_insideRegion.
		struct ContourPolygon
		{
			std::vector<int32_t> vertices;
			std::vector<int32_t> edges;
		};

		// Merges neighboring polygons while the result is convex and has at most c_maxPolygonVertices, the pairs with the longer
		// shared edge first (getPolyMergeValue). Merging keeps the lengths of the other shared edges, and a pair that cannot merge
		// cannot after more merges either, as its polygons only gain vertices and their corners only widen. So one pass over the
		// shared edges from the longest merges the same pairs as picking the longest edge of a pair that can merge each time.
		std::vector<ContourPolygon> MergePolygons(const std::vector<Point>& points, const std::vector<int32_t>& contourEdges,
			const std::vector<Triangle>& triangles)
		{
			// The edges of the polygons inside the contour, from corner to corner, with the polygon that has each.
			struct InnerEdge
			{
				int32_t from;
				int32_t to;
				int32_t polygon;
				auto operator<=>(const InnerEdge&) const = default;
			};
			const int32_t count = static_cast<int32_t>(points.size());
			std::vector<ContourPolygon> polygons;
			std::vector<InnerEdge> innerEdges;
			for (const Triangle& triangle : triangles)
			{
				ContourPolygon polygon;
				for (int corner = 0; corner < 3; corner++)
				{
					const int32_t from = triangle[corner];
					const int32_t to = triangle[(corner + 1) % 3];
					const bool inner = to != (from + 1) % count;
					polygon.vertices.push_back(from);
					polygon.edges.push_back(inner ? c_insideRegion : contourEdges[from]);
					if (inner)
					{
						innerEdges.push_back({ from, to, static_cast<int32_t>(polygons.size()) });
					}
				}
				polygons.push_back(std::move(polygon));
			}
			// One edge goes from each corner to another at most once, so changing the polygon of an edge keeps the order.
			std::ranges::sort(innerEdges);
			const auto twice = std::ranges::adjacent_find(innerEdges, [](const InnerEdge& a, const InnerEdge& b) { return a.from == b.from && a.to == b.to; });
			if (twice != innerEdges.end())
			{
				throw std::logic_error(std::format("Two nav mesh triangles have the edge from contour vertex {} to {}.", twice->from, twice->to));
			}
			const auto findInnerEdge = [&](int32_t from, int32_t to) -> InnerEdge&
			{
				const auto found = std::ranges::lower_bound(innerEdges, InnerEdge{ from, to, INT32_MIN });
				if (found == innerEdges.end() || found->from != from || found->to != to)
				{
					throw std::logic_error(std::format("Nav mesh triangles have no edge from contour vertex {} to {}.", from, to));
				}
				return *found;
			};

			struct SharedEdge
			{
				int64_t squaredLength;
				int32_t from;
				int32_t to;
			};
			std::vector<SharedEdge> sharedEdges;
			for (const InnerEdge& edge : innerEdges)
			{
				if (edge.from < edge.to)
				{
					sharedEdges.push_back({ SquaredLength(points[edge.from], points[edge.to]), edge.from, edge.to });
				}
			}
			std::ranges::sort(sharedEdges, [](const SharedEdge& a, const SharedEdge& b)
			{
				if (a.squaredLength != b.squaredLength)
				{
					return a.squaredLength > b.squaredLength;
				}
				return a.from != b.from ? a.from < b.from : a.to < b.to;
			});

			std::vector<bool> mergedAway(polygons.size(), false);
			for (const SharedEdge& shared : sharedEdges)
			{
				const int32_t first = findInnerEdge(shared.from, shared.to).polygon;
				const int32_t second = findInnerEdge(shared.to, shared.from).polygon;
				ContourPolygon& a = polygons[first];
				const ContourPolygon& b = polygons[second];
				const size_t sizeA = a.vertices.size();
				const size_t sizeB = b.vertices.size();
				if (sizeA + sizeB - 2 > c_maxPolygonVertices)
				{
					continue;
				}
				// The shared edge goes from `from` to `to` in the first polygon and back in the second.
				const size_t edgeA = static_cast<size_t>(std::ranges::find(a.vertices, shared.from) - a.vertices.begin());
				const size_t edgeB = static_cast<size_t>(std::ranges::find(b.vertices, shared.to) - b.vertices.begin());
				const auto hasEdge = [](const ContourPolygon& polygon, size_t edge, int32_t to)
				{
					return edge < polygon.vertices.size() && polygon.vertices[(edge + 1) % polygon.vertices.size()] == to;
				};
				if (first == second || !hasEdge(a, edgeA, shared.to) || !hasEdge(b, edgeB, shared.from))
				{
					throw std::logic_error(std::format("Merged nav mesh polygons lost the edge from contour vertex {} to {}.", shared.from, shared.to));
				}
				// The corners where the two meet have to stay convex.
				const Point& beforeFrom = points[a.vertices[(edgeA + sizeA - 1) % sizeA]];
				const Point& afterFrom = points[b.vertices[(edgeB + 2) % sizeB]];
				const Point& beforeTo = points[b.vertices[(edgeB + sizeB - 1) % sizeB]];
				const Point& afterTo = points[a.vertices[(edgeA + 2) % sizeA]];
				if (Cross(beforeFrom, points[shared.from], afterFrom) < 0 || Cross(beforeTo, points[shared.to], afterTo) < 0)
				{
					continue;
				}

				// From the end of the shared edge around the first polygon to its start, then around the second polygon.
				ContourPolygon merged;
				for (size_t step = 1; step < sizeA; step++)
				{
					const size_t i = (edgeA + step) % sizeA;
					merged.vertices.push_back(a.vertices[i]);
					merged.edges.push_back(a.edges[i]);
				}
				for (size_t step = 1; step < sizeB; step++)
				{
					const size_t i = (edgeB + step) % sizeB;
					merged.vertices.push_back(b.vertices[i]);
					merged.edges.push_back(b.edges[i]);
				}
				for (size_t i = 0; i < merged.vertices.size(); i++)
				{
					if (merged.edges[i] == c_insideRegion)
					{
						findInnerEdge(merged.vertices[i], merged.vertices[(i + 1) % merged.vertices.size()]).polygon = first;
					}
				}
				a = std::move(merged);
				mergedAway[second] = true;
			}

			std::vector<ContourPolygon> result;
			for (size_t polygon = 0; polygon < polygons.size(); polygon++)
			{
				if (!mergedAway[polygon])
				{
					result.push_back(std::move(polygons[polygon]));
				}
			}
			return result;
		}

		// A polygon of the mesh in grid coordinates, before it knows its neighbors.
		struct GridPolygon
		{
			std::vector<ContourVertex> vertices;	// With the kind of the edge that starts at each in `across`.
			int32_t region;
		};

		void AddRegionPolygons(const std::vector<ContourVertex>& contour, int32_t region, std::vector<GridPolygon>& polygons)
		{
			const ContourChoices choices = SimplifyContour(contour);
			std::vector<int32_t> indices = choices.simplified;
			std::vector<Point> points = GetCorners(contour, indices);
			std::optional<std::vector<Triangle>> triangles;
			if (IsSimplePolygon(points))
			{
				triangles = Triangulate(points);
			}
			if (!triangles)
			{
				indices = choices.unsimplified;
				points = GetCorners(contour, indices);
				if (IsSimplePolygon(points))
				{
					triangles = Triangulate(points);
				}
				if (!triangles)
				{
					throw std::logic_error(std::format("The contour of nav mesh region {} does not triangulate.", region));
				}
			}

			std::vector<int32_t> edges;
			for (int32_t index : indices)
			{
				edges.push_back(contour[index].across);
			}
			for (const ContourPolygon& merged : MergePolygons(points, edges, *triangles))
			{
				GridPolygon polygon;
				polygon.region = region;
				for (size_t i = 0; i < merged.vertices.size(); i++)
				{
					ContourVertex vertex = contour[indices[merged.vertices[i]]];
					vertex.across = merged.edges[i];
					polygon.vertices.push_back(vertex);
				}
				polygons.push_back(std::move(polygon));
			}
		}

		// The polygons across each edge: the one of the same region across an inner edge, or of the region across a contour edge,
		// with the same corners the other way round.
		std::vector<int32_t> FindNeighbors(const std::vector<GridPolygon>& polygons)
		{
			struct Edge
			{
				int32_t region;
				int32_t across;
				int32_t fromX;
				int32_t fromZ;
				int32_t toX;
				int32_t toZ;
				int32_t polygon;
				auto operator<=>(const Edge&) const = default;
			};
			std::vector<Edge> edges;
			for (int32_t p = 0; p < static_cast<int32_t>(polygons.size()); p++)
			{
				const GridPolygon& polygon = polygons[p];
				const size_t count = polygon.vertices.size();
				for (size_t i = 0; i < count; i++)
				{
					const ContourVertex& from = polygon.vertices[i];
					const ContourVertex& to = polygon.vertices[(i + 1) % count];
					if (from.across != 0)
					{
						const int32_t across = from.across == c_insideRegion ? polygon.region : from.across;
						edges.push_back({ polygon.region, across, from.corner.x, from.corner.z, to.corner.x, to.corner.z, p });
					}
				}
			}
			std::ranges::sort(edges);
			const auto twice = std::ranges::adjacent_find(edges, [](const Edge& a, const Edge& b)
			{
				return a.region == b.region && a.across == b.across && a.fromX == b.fromX && a.fromZ == b.fromZ && a.toX == b.toX && a.toZ == b.toZ;
			});
			if (twice != edges.end())
			{
				throw std::logic_error(std::format("Nav mesh polygons {} and {} have the same edge.", twice->polygon, std::next(twice)->polygon));
			}

			std::vector<int32_t> neighbors;
			for (const GridPolygon& polygon : polygons)
			{
				const size_t count = polygon.vertices.size();
				for (size_t i = 0; i < count; i++)
				{
					const ContourVertex& from = polygon.vertices[i];
					const ContourVertex& to = polygon.vertices[(i + 1) % count];
					int32_t neighbor = c_none;
					if (from.across != 0)
					{
						const int32_t across = from.across == c_insideRegion ? polygon.region : from.across;
						const Edge key = { across, polygon.region, to.corner.x, to.corner.z, from.corner.x, from.corner.z, INT32_MIN };
						const auto found = std::ranges::lower_bound(edges, key);
						if (found != edges.end() && found->region == key.region && found->across == key.across && found->fromX == key.fromX &&
							found->fromZ == key.fromZ && found->toX == key.toX && found->toZ == key.toZ)
						{
							neighbor = found->polygon;
						}
					}
					neighbors.push_back(neighbor);
				}
			}
			return neighbors;
		}
	}

	NavMesh::NavMesh(const Settings& settings, std::span<const Box> boxes, std::span<const Sphere> spheres,
		std::span<const Navigation::Triangle> triangles, std::span<const Exclusion> exclusions)
		: m_settings(settings)
	{
		CheckSettings(settings);
		for (const Box& box : boxes)
		{
			CheckBox(box);
		}
		for (const Sphere& sphere : spheres)
		{
			CheckRound("sphere", sphere.name, sphere.center, sphere.radius);
		}
		for (const Navigation::Triangle& triangle : triangles)
		{
			CheckTriangle(triangle);
		}
		for (const Exclusion& exclusion : exclusions)
		{
			CheckRound("exclusion", exclusion.name, exclusion.center, exclusion.radius);
		}
		const Grid grid = MakeGrid(settings, boxes, spheres, triangles);
		if (boxes.empty() && spheres.empty() && triangles.empty())
		{
			return;
		}
		m_origin = grid.origin;
		m_width = grid.width;
		m_depth = grid.depth;

		std::vector<ShapeSpan> shapeSpans;
		for (const Box& box : boxes)
		{
			RasterizeBox(box, grid, shapeSpans);
		}
		for (const Sphere& sphere : spheres)
		{
			RasterizeSphere(sphere, grid, shapeSpans);
		}
		for (const Navigation::Triangle& triangle : triangles)
		{
			RasterizeTriangle(triangle, grid, shapeSpans);
		}
		Heightfield field = JoinSpans(shapeSpans, grid);
		shapeSpans = {};
		MarkWalkable(field, grid);
		FilterLowObstacles(field, grid);
		FilterLedges(field, grid);
		FilterLowCeilings(field, grid);
		const OpenField open = BuildOpenField(field, grid);
		field = {};
		std::vector<bool> removed = Erode(open, grid);
		for (const Exclusion& exclusion : exclusions)
		{
			Exclude(exclusion, open, grid, removed);
		}
		int32_t regionCount = 0;
		const std::vector<int32_t> regions = BuildRegions(open, grid, removed, regionCount);

		// The first cell of each region in rows along x, the number of its cells and the range of its floors.
		std::vector<Point> startCells(regionCount);
		std::vector<int32_t> startSpans(regionCount, c_none);
		std::vector<int32_t> cellCounts(regionCount, 0);
		std::vector<int32_t> lowestFloors(regionCount, c_sky);
		std::vector<int32_t> highestFloors(regionCount, 0);
		m_columnFloors.resize(grid.ColumnCount() + 1);
		for (int32_t z = 0; z < grid.depth; z++)
		{
			for (int32_t x = 0; x < grid.width; x++)
			{
				const int32_t column = grid.Column(x, z);
				m_columnFloors[column] = static_cast<uint32_t>(m_floors.size());
				for (int32_t index = open.columnStarts[column]; index < open.columnStarts[column + 1]; index++)
				{
					const int32_t region = regions[index];
					if (region == 0)
					{
						continue;
					}
					if (startSpans[region] == c_none)
					{
						startCells[region] = { x, z };
						startSpans[region] = index;
					}
					const int32_t floor = open.spans[index].floor;
					cellCounts[region]++;
					lowestFloors[region] = std::min(lowestFloors[region], floor);
					highestFloors[region] = std::max(highestFloors[region], floor);
					m_floors.push_back({ static_cast<uint16_t>(floor), region });
				}
			}
		}
		m_columnFloors[grid.ColumnCount()] = static_cast<uint32_t>(m_floors.size());

		std::vector<GridPolygon> polygons;
		for (int32_t region = 1; region < regionCount; region++)
		{
			AddRegionPolygons(TraceContour(open, regions, region, startCells[region], startSpans[region], cellCounts[region]), region, polygons);
		}

		const std::vector<int32_t> neighbors = FindNeighbors(polygons);
		m_neighbors = neighbors;
		for (const GridPolygon& gridPolygon : polygons)
		{
			Polygon polygon = {};
			polygon.firstVertex = static_cast<uint32_t>(m_vertices.size());
			polygon.vertexCount = static_cast<uint32_t>(gridPolygon.vertices.size());
			polygon.region = gridPolygon.region;
			polygon.minX = polygon.minZ = FLT_MAX;
			polygon.maxX = polygon.maxZ = -FLT_MAX;
			for (const ContourVertex& vertex : gridPolygon.vertices)
			{
				const Math::Vector3 position = { grid.origin.x + static_cast<float>(vertex.corner.x) * grid.cellSize,
					grid.origin.y + static_cast<float>(vertex.height) * grid.cellHeight,
					grid.origin.z + static_cast<float>(vertex.corner.z) * grid.cellSize };
				m_vertices.push_back(position);
				polygon.minX = std::min(polygon.minX, position.x);
				polygon.maxX = std::max(polygon.maxX, position.x);
				polygon.minZ = std::min(polygon.minZ, position.z);
				polygon.maxZ = std::max(polygon.maxZ, position.z);
			}
			polygon.minY = grid.origin.y + static_cast<float>(lowestFloors[polygon.region]) * grid.cellHeight;
			polygon.maxY = grid.origin.y + static_cast<float>(highestFloors[polygon.region]) * grid.cellHeight;
			m_polygons.push_back(polygon);
		}
	}

	size_t NavMesh::GetPolygonCount() const
	{
		return m_polygons.size();
	}

	std::span<const Math::Vector3> NavMesh::GetPolygonVertices(size_t polygon) const
	{
		const Polygon& p = m_polygons.at(polygon);
		return { m_vertices.data() + p.firstVertex, p.vertexCount };
	}

	std::span<const int32_t> NavMesh::GetPolygonNeighbors(size_t polygon) const
	{
		const Polygon& p = m_polygons.at(polygon);
		return { m_neighbors.data() + p.firstVertex, p.vertexCount };
	}
}
