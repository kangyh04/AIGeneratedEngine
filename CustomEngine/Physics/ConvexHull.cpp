#include "ConvexHull.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

namespace Physics
{
	namespace
	{
		// The points are floats, so a plane within a few roundings of a float of a point passes through it: John Lloyd's QuickHull3D
		// tolerance, 3 epsilon (|x| + |y| + |z|) of the largest coordinates, with the epsilon of float.
		constexpr double c_planeToleranceEpsilons = 3.0;

		// Points that are thinner than this part of their largest extent in some direction have no volume.
		constexpr double c_minThicknessRatio = 1e-5;

		// A triangle joins the face of a neighbor whose first triangle has a normal closer than this cosine to its own.
		constexpr double c_mergeCosine = 1.0 - 1e-6;

		// Cyclic Jacobi rotations zero the parts of a symmetric 3 x 3 matrix off its diagonal; each sweep squares how small they are,
		// so a few sweeps reach the rounding of double.
		constexpr int c_maxJacobiSweeps = 16;

		constexpr uint32_t c_none = UINT32_MAX;

		struct Point
		{
			double x;
			double y;
			double z;
		};

		Point operator+(const Point& a, const Point& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
		Point operator-(const Point& a, const Point& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
		Point operator*(const Point& a, double scalar) { return { a.x * scalar, a.y * scalar, a.z * scalar }; }
		double Dot(const Point& a, const Point& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
		Point Cross(const Point& a, const Point& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
		double Length(const Point& a) { return std::sqrt(Dot(a, a)); }

		// A triangle of the hull while it grows.
		struct Triangle
		{
			std::array<uint32_t, 3> vertices;	// Counterclockwise seen from outside.
			std::array<uint32_t, 3> neighbors;	// Across the edge from vertices[i] to vertices[(i + 1) % 3].
			Point normal;
			double offset;
			std::vector<uint32_t> outside;		// Points beyond the triangle that it holds until one of them extends the hull.
			bool alive = true;
			bool visible = false;
		};

		// An edge of a triangle, from vertices[edge] to vertices[(edge + 1) % 3].
		struct HalfEdge
		{
			uint32_t triangle;
			uint32_t edge;
		};

		[[noreturn]] void ThrowFlat(const std::string& why)
		{
			throw std::invalid_argument(std::format("The points have no volume: {}. A convex hull needs points that are not all in one "
				"plane.", why));
		}

		[[noreturn]] void ThrowTooMany(const std::string& what)
		{
			throw std::invalid_argument(std::format("The convex hull of the points has {}, more than the limit of {} vertices and {} "
				"faces. Make a simpler mesh for collision.", what, c_maxConvexVertices, c_maxConvexFaces));
		}

		class Quickhull
		{
		public:
			explicit Quickhull(std::vector<Point> points) :
				m_points(std::move(points))
			{
				Point largest = { 0.0, 0.0, 0.0 };
				for (const Point& point : m_points)
				{
					largest = { std::max(largest.x, std::abs(point.x)), std::max(largest.y, std::abs(point.y)), std::max(largest.z, std::abs(point.z)) };
				}
				m_tolerance = c_planeToleranceEpsilons * FLT_EPSILON * (largest.x + largest.y + largest.z);
			}

			void Build()
			{
				AddSimplex();
				for (;;)
				{
					const auto next = std::ranges::find_if(m_triangles, [](const Triangle& triangle)
						{
							return triangle.alive && !triangle.outside.empty();
						});
					if (next == m_triangles.end())
					{
						return;
					}
					AddPoint(static_cast<uint32_t>(next - m_triangles.begin()));
				}
			}

			const std::vector<Point>& GetPoints() const { return m_points; }
			const std::vector<Triangle>& GetTriangles() const { return m_triangles; }

		private:
			double Distance(const Triangle& triangle, uint32_t point) const
			{
				return Dot(triangle.normal, m_points[point]) - triangle.offset;
			}

			uint32_t AddTriangle(uint32_t a, uint32_t b, uint32_t c)
			{
				Triangle& triangle = m_triangles.emplace_back();
				triangle.vertices = { a, b, c };
				triangle.neighbors = { c_none, c_none, c_none };
				const Point normal = Cross(m_points[b] - m_points[a], m_points[c] - m_points[a]);
				triangle.normal = normal * (1.0 / Length(normal));
				triangle.offset = Dot(triangle.normal, m_points[a]);
				return static_cast<uint32_t>(m_triangles.size() - 1);
			}

			// The first tetrahedron, from points far apart (QuickHull3D's createInitialSimplex).
			void AddSimplex()
			{
				if (m_points.size() < 4)
				{
					ThrowFlat(std::format("they are {} different points, fewer than 4", m_points.size()));
				}
				std::array<uint32_t, 3> lowest = { 0, 0, 0 };
				std::array<uint32_t, 3> highest = { 0, 0, 0 };
				const auto coordinate = [&](uint32_t point, int axis)
				{
					return axis == 0 ? m_points[point].x : axis == 1 ? m_points[point].y : m_points[point].z;
				};
				for (uint32_t point = 1; point < m_points.size(); point++)
				{
					for (int axis = 0; axis < 3; axis++)
					{
						lowest[axis] = coordinate(point, axis) < coordinate(lowest[axis], axis) ? point : lowest[axis];
						highest[axis] = coordinate(point, axis) > coordinate(highest[axis], axis) ? point : highest[axis];
					}
				}
				int widest = 0;
				for (int axis = 1; axis < 3; axis++)
				{
					if (coordinate(highest[axis], axis) - coordinate(lowest[axis], axis) >
						coordinate(highest[widest], widest) - coordinate(lowest[widest], widest))
					{
						widest = axis;
					}
				}
				const double extent = coordinate(highest[widest], widest) - coordinate(lowest[widest], widest);
				const double minThickness = c_minThicknessRatio * extent;
				const uint32_t a = lowest[widest];
				const uint32_t b = highest[widest];

				const Point line = (m_points[b] - m_points[a]) * (1.0 / Length(m_points[b] - m_points[a]));
				uint32_t c = a;
				double farthest = 0.0;
				for (uint32_t point = 0; point < m_points.size(); point++)
				{
					const double distance = Length(Cross(m_points[point] - m_points[a], line));
					if (distance > farthest)
					{
						farthest = distance;
						c = point;
					}
				}
				if (farthest <= minThickness)
				{
					ThrowFlat("they lie on one line");
				}

				const Point planeNormal = Cross(m_points[b] - m_points[a], m_points[c] - m_points[a]);
				const Point normal = planeNormal * (1.0 / Length(planeNormal));
				uint32_t d = a;
				farthest = 0.0;
				for (uint32_t point = 0; point < m_points.size(); point++)
				{
					const double distance = std::abs(Dot(m_points[point] - m_points[a], normal));
					if (distance > farthest)
					{
						farthest = distance;
						d = point;
					}
				}
				if (farthest <= minThickness)
				{
					ThrowFlat("they lie in one plane");
				}

				// With d above the plane of a, b and c, these four turn counterclockwise seen from outside.
				uint32_t second = b;
				uint32_t third = c;
				if (Dot(m_points[d] - m_points[a], normal) < 0.0)
				{
					std::swap(second, third);
				}
				AddTriangle(a, third, second);
				AddTriangle(a, second, d);
				AddTriangle(a, d, third);
				AddTriangle(second, third, d);
				for (uint32_t triangle = 0; triangle < 4; triangle++)
				{
					for (uint32_t edge = 0; edge < 3; edge++)
					{
						m_triangles[triangle].neighbors[edge] = FindOpposite(triangle, edge, 4);
					}
				}
				m_vertexCount = 4;

				for (uint32_t point = 0; point < m_points.size(); point++)
				{
					if (point != a && point != b && point != c && point != d)
					{
						Assign(point, 0, 4);
					}
				}
			}

			// The triangle among the first `count` that has the edge in the other direction.
			uint32_t FindOpposite(uint32_t triangle, uint32_t edge, uint32_t count) const
			{
				const uint32_t from = m_triangles[triangle].vertices[edge];
				const uint32_t to = m_triangles[triangle].vertices[(edge + 1) % 3];
				for (uint32_t other = 0; other < count; other++)
				{
					for (uint32_t otherEdge = 0; otherEdge < 3; otherEdge++)
					{
						if (m_triangles[other].vertices[otherEdge] == to && m_triangles[other].vertices[(otherEdge + 1) % 3] == from)
						{
							return other;
						}
					}
				}
				return c_none;
			}

			// Gives the point to the first triangle from `first` to before `end` that it is beyond; a point beyond none is inside.
			void Assign(uint32_t point, uint32_t first, uint32_t end)
			{
				for (uint32_t triangle = first; triangle < end; triangle++)
				{
					if (Distance(m_triangles[triangle], point) > m_tolerance)
					{
						m_triangles[triangle].outside.push_back(point);
						return;
					}
				}
			}

			// Adds the point of the triangle's outside set that is farthest from it: removes the triangles that it sees and joins the
			// horizon around them to it.
			void AddPoint(uint32_t start)
			{
				const std::vector<uint32_t>& candidates = m_triangles[start].outside;
				uint32_t eye = candidates[0];
				for (const uint32_t point : candidates)
				{
					eye = Distance(m_triangles[start], point) > Distance(m_triangles[start], eye) ? point : eye;
				}
				if (++m_vertexCount > c_maxConvexVertices)
				{
					ThrowTooMany(std::format("more than {} vertices", c_maxConvexVertices));
				}

				std::vector<uint32_t> visible = { start };
				std::vector<HalfEdge> horizon;
				m_triangles[start].visible = true;
				for (size_t next = 0; next < visible.size(); next++)
				{
					const uint32_t triangle = visible[next];
					for (uint32_t edge = 0; edge < 3; edge++)
					{
						const uint32_t neighbor = m_triangles[triangle].neighbors[edge];
						if (m_triangles[neighbor].visible)
						{
							continue;
						}
						if (Distance(m_triangles[neighbor], eye) > m_tolerance)
						{
							m_triangles[neighbor].visible = true;
							visible.push_back(neighbor);
						}
						else
						{
							horizon.push_back({ triangle, edge });
						}
					}
				}

				// The horizon edges in order around it: each starts where the one before ends.
				for (size_t i = 1; i < horizon.size(); i++)
				{
					const uint32_t end = EdgeEnd(horizon[i - 1]);
					const auto next = std::find_if(horizon.begin() + static_cast<ptrdiff_t>(i), horizon.end(),
						[&](const HalfEdge& edge) { return EdgeStart(edge) == end; });
					if (next == horizon.end())
					{
						throw std::invalid_argument("The convex hull of the points cannot be built: rounding left a horizon that is not one loop, "
							"as points very close together can. Make a simpler mesh for collision.");
					}
					std::iter_swap(horizon.begin() + static_cast<ptrdiff_t>(i), next);
				}
				if (EdgeEnd(horizon.back()) != EdgeStart(horizon.front()))
				{
					throw std::invalid_argument("The convex hull of the points cannot be built: rounding left a horizon that is not closed, as "
						"points very close together can. Make a simpler mesh for collision.");
				}

				const uint32_t firstNew = static_cast<uint32_t>(m_triangles.size());
				const uint32_t count = static_cast<uint32_t>(horizon.size());
				for (uint32_t k = 0; k < count; k++)
				{
					const HalfEdge edge = horizon[k];
					const uint32_t from = EdgeStart(edge);
					const uint32_t to = EdgeEnd(edge);
					const uint32_t outer = m_triangles[edge.triangle].neighbors[edge.edge];
					const uint32_t added = AddTriangle(from, to, eye);
					m_triangles[added].neighbors = { outer, firstNew + (k + 1) % count, firstNew + (k + count - 1) % count };
					for (uint32_t& neighbor : m_triangles[outer].neighbors)
					{
						neighbor = neighbor == edge.triangle && OppositeOf(outer, neighbor, from, to) ? added : neighbor;
					}
				}

				for (const uint32_t triangle : visible)
				{
					m_triangles[triangle].alive = false;
					for (const uint32_t point : std::exchange(m_triangles[triangle].outside, {}))
					{
						if (point != eye)
						{
							Assign(point, firstNew, static_cast<uint32_t>(m_triangles.size()));
						}
					}
				}
			}

			uint32_t EdgeStart(const HalfEdge& edge) const { return m_triangles[edge.triangle].vertices[edge.edge]; }
			uint32_t EdgeEnd(const HalfEdge& edge) const { return m_triangles[edge.triangle].vertices[(edge.edge + 1) % 3]; }

			// Whether the slot of `outer` that holds the neighbor is the edge from `to` to `from`.
			bool OppositeOf(uint32_t outer, const uint32_t& slot, uint32_t from, uint32_t to) const
			{
				const Triangle& triangle = m_triangles[outer];
				const size_t edge = static_cast<size_t>(&slot - triangle.neighbors.data());
				return triangle.vertices[edge] == to && triangle.vertices[(edge + 1) % 3] == from;
			}

			std::vector<Point> m_points;
			std::vector<Triangle> m_triangles;
			double m_tolerance = 0.0;
			uint32_t m_vertexCount = 0;
		};

		// The faces of the hull from its triangles: each face is a triangle and the neighbors, and their neighbors, whose normals
		// are within c_mergeCosine of its normal. A group whose border is not one loop stays apart as triangles.
		struct Merged
		{
			std::vector<uint32_t> faceOf;			// The face of each triangle, c_none for dead triangles.
			std::vector<std::vector<uint32_t>> loops;	// The corners of each face, counterclockwise seen from outside.
			std::vector<Point> normals;
		};

		Merged MergeFaces(const std::vector<Point>& points, const std::vector<Triangle>& triangles)
		{
			Merged merged;
			merged.faceOf.assign(triangles.size(), c_none);
			for (uint32_t seed = 0; seed < triangles.size(); seed++)
			{
				if (!triangles[seed].alive || merged.faceOf[seed] != c_none)
				{
					continue;
				}
				const uint32_t face = static_cast<uint32_t>(merged.loops.size());
				std::vector<uint32_t> group = { seed };
				merged.faceOf[seed] = face;
				for (size_t next = 0; next < group.size(); next++)
				{
					for (const uint32_t neighbor : triangles[group[next]].neighbors)
					{
						if (merged.faceOf[neighbor] == c_none && Dot(triangles[neighbor].normal, triangles[seed].normal) >= c_mergeCosine)
						{
							merged.faceOf[neighbor] = face;
							group.push_back(neighbor);
						}
					}
				}

				std::vector<std::pair<uint32_t, uint32_t>> border;
				Point normal = { 0.0, 0.0, 0.0 };
				for (const uint32_t triangle : group)
				{
					const std::array<uint32_t, 3>& corners = triangles[triangle].vertices;
					normal = normal + Cross(points[corners[1]] - points[corners[0]], points[corners[2]] - points[corners[0]]);
					for (uint32_t edge = 0; edge < 3; edge++)
					{
						if (merged.faceOf[triangles[triangle].neighbors[edge]] != face)
						{
							border.push_back({ corners[edge], corners[(edge + 1) % 3] });
						}
					}
				}
				std::vector<uint32_t> loop = { border[0].first };
				for (size_t i = 1; i < border.size(); i++)
				{
					const auto next = std::find_if(border.begin() + static_cast<ptrdiff_t>(i), border.end(),
						[&](const std::pair<uint32_t, uint32_t>& edge) { return edge.first == border[i - 1].second; });
					if (next == border.end())
					{
						break;
					}
					std::iter_swap(border.begin() + static_cast<ptrdiff_t>(i), next);
					loop.push_back(border[i].first);
				}
				if (group.size() > 1 && (loop.size() != border.size() || border.back().second != border.front().first))
				{
					// Not one loop: each triangle of the group becomes a face of its own.
					for (const uint32_t triangle : group)
					{
						merged.faceOf[triangle] = static_cast<uint32_t>(merged.loops.size());
						const std::array<uint32_t, 3>& corners = triangles[triangle].vertices;
						merged.loops.push_back({ corners[0], corners[1], corners[2] });
						merged.normals.push_back(triangles[triangle].normal);
					}
					continue;
				}
				merged.loops.push_back(std::move(loop));
				merged.normals.push_back(normal * (1.0 / Length(normal)));
			}
			return merged;
		}

		Math::Vector3 ToVector(const Point& point)
		{
			return { static_cast<float>(point.x), static_cast<float>(point.y), static_cast<float>(point.z) };
		}

		// The volume, centroid and covariance of the solid from tetrahedra between a point inside it and the triangles of a fan over
		// each face: a tetrahedron of the origin and a, b, c has the volume det(a, b, c) / 6, the centroid (a + b + c) / 4 and the
		// integral of p p^T over it det(a, b, c) / 120 (a a^T + b b^T + c c^T + s s^T) with s = a + b + c (Tonon, "Explicit Exact
		// Formulas for the 3-D Tetrahedron Inertia Tensor in Terms of its Vertex Coordinates", 2004).
		void ComputeMass(const std::vector<Point>& vertices, const std::vector<std::vector<uint32_t>>& loops, ConvexHull& hull)
		{
			Point inside = { 0.0, 0.0, 0.0 };
			for (const Point& vertex : vertices)
			{
				inside = inside + vertex;
			}
			inside = inside * (1.0 / static_cast<double>(vertices.size()));

			double volume = 0.0;
			Point moment = { 0.0, 0.0, 0.0 };
			std::array<double, 6> second = {};	// xx, yy, zz, xy, yz, zx.
			for (const std::vector<uint32_t>& loop : loops)
			{
				for (size_t corner = 1; corner + 1 < loop.size(); corner++)
				{
					const Point a = vertices[loop[0]] - inside;
					const Point b = vertices[loop[corner]] - inside;
					const Point c = vertices[loop[corner + 1]] - inside;
					const double determinant = Dot(a, Cross(b, c));
					const Point sum = a + b + c;
					volume += determinant / 6.0;
					moment = moment + sum * (determinant / 24.0);
					const double weight = determinant / 120.0;
					second[0] += weight * (a.x * a.x + b.x * b.x + c.x * c.x + sum.x * sum.x);
					second[1] += weight * (a.y * a.y + b.y * b.y + c.y * c.y + sum.y * sum.y);
					second[2] += weight * (a.z * a.z + b.z * b.z + c.z * c.z + sum.z * sum.z);
					second[3] += weight * (a.x * a.y + b.x * b.y + c.x * c.y + sum.x * sum.y);
					second[4] += weight * (a.y * a.z + b.y * b.z + c.y * c.z + sum.y * sum.z);
					second[5] += weight * (a.z * a.x + b.z * b.x + c.z * c.x + sum.z * sum.x);
				}
			}
			const Point offset = moment * (1.0 / volume);
			hull.volume = static_cast<float>(volume);
			hull.centroid = ToVector(inside + offset);
			const std::array<double, 6> shift = { offset.x * offset.x, offset.y * offset.y, offset.z * offset.z, offset.x * offset.y,
				offset.y * offset.z, offset.z * offset.x };
			for (size_t i = 0; i < second.size(); i++)
			{
				hull.covariance[i] = static_cast<float>(second[i] / volume - shift[i]);
			}
		}

		// The unit quaternion whose matrix has the rows given, which are unit length, perpendicular and right-handed (Shepperd,
		// "Quaternion from Rotation Matrix", 1978): from the largest of w, x, y and z, which keeps the division away from 0.
		Math::Quaternion QuaternionOfRows(const std::array<Point, 3>& rows)
		{
			// The rotation takes the axis i to rows[i], so its matrix for column vectors has the rows as columns: r[i][j] = rows[j][i].
			const auto r = [&](int i, int j)
			{
				const Point& row = rows[static_cast<size_t>(j)];
				return i == 0 ? row.x : i == 1 ? row.y : row.z;
			};
			const double trace = r(0, 0) + r(1, 1) + r(2, 2);
			double x;
			double y;
			double z;
			double w;
			if (trace > 0.0)
			{
				const double s = 2.0 * std::sqrt(trace + 1.0);
				w = 0.25 * s;
				x = (r(2, 1) - r(1, 2)) / s;
				y = (r(0, 2) - r(2, 0)) / s;
				z = (r(1, 0) - r(0, 1)) / s;
			}
			else if (r(0, 0) > r(1, 1) && r(0, 0) > r(2, 2))
			{
				const double s = 2.0 * std::sqrt(1.0 + r(0, 0) - r(1, 1) - r(2, 2));
				w = (r(2, 1) - r(1, 2)) / s;
				x = 0.25 * s;
				y = (r(0, 1) + r(1, 0)) / s;
				z = (r(0, 2) + r(2, 0)) / s;
			}
			else if (r(1, 1) > r(2, 2))
			{
				const double s = 2.0 * std::sqrt(1.0 + r(1, 1) - r(0, 0) - r(2, 2));
				w = (r(0, 2) - r(2, 0)) / s;
				x = (r(0, 1) + r(1, 0)) / s;
				y = 0.25 * s;
				z = (r(1, 2) + r(2, 1)) / s;
			}
			else
			{
				const double s = 2.0 * std::sqrt(1.0 + r(2, 2) - r(0, 0) - r(1, 1));
				w = (r(1, 0) - r(0, 1)) / s;
				x = (r(0, 2) + r(2, 0)) / s;
				y = (r(1, 2) + r(2, 1)) / s;
				z = 0.25 * s;
			}
			return Math::Normalize(Math::Quaternion{ static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), static_cast<float>(w) });
		}
	}

	ConvexHull BuildConvexHull(std::span<const Math::Vector3> points)
	{
		std::vector<Math::Vector3> sorted(points.begin(), points.end());
		for (const Math::Vector3& point : sorted)
		{
			if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z))
			{
				throw std::invalid_argument(std::format("The point ({}, {}, {}) is not finite.", point.x, point.y, point.z));
			}
		}
		const auto less = [](const Math::Vector3& a, const Math::Vector3& b)
		{
			return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z;
		};
		std::ranges::sort(sorted, less);
		const auto same = [](const Math::Vector3& a, const Math::Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
		sorted.erase(std::unique(sorted.begin(), sorted.end(), same), sorted.end());
		std::vector<Point> unique;
		unique.reserve(sorted.size());
		for (const Math::Vector3& point : sorted)
		{
			unique.push_back({ point.x, point.y, point.z });
		}

		Quickhull quickhull(std::move(unique));
		quickhull.Build();
		const std::vector<Point>& all = quickhull.GetPoints();
		const std::vector<Triangle>& triangles = quickhull.GetTriangles();
		const Merged merged = MergeFaces(all, triangles);
		if (merged.loops.size() > c_maxConvexFaces)
		{
			ThrowTooMany(std::format("{} faces", merged.loops.size()));
		}

		// The vertices of the hull in the order of the points.
		std::vector<uint32_t> index(all.size(), c_none);
		for (const std::vector<uint32_t>& loop : merged.loops)
		{
			for (const uint32_t point : loop)
			{
				index[point] = 0;
			}
		}
		ConvexHull hull;
		std::vector<Point> vertices;
		for (uint32_t point = 0; point < all.size(); point++)
		{
			if (index[point] != c_none)
			{
				index[point] = static_cast<uint32_t>(vertices.size());
				vertices.push_back(all[point]);
				hull.vertices.push_back(ToVector(all[point]));
			}
		}

		std::vector<std::vector<uint32_t>> loops = merged.loops;
		for (uint32_t face = 0; face < loops.size(); face++)
		{
			for (uint32_t& corner : loops[face])
			{
				corner = index[corner];
			}
			const Point& normal = merged.normals[face];
			uint32_t support = 0;
			for (uint32_t vertex = 1; vertex < vertices.size(); vertex++)
			{
				support = Dot(normal, vertices[vertex]) > Dot(normal, vertices[support]) ? vertex : support;
			}
			hull.faces.push_back({ ToVector(normal), static_cast<float>(Dot(normal, vertices[support])), static_cast<uint32_t>(hull.faceVertices.size()),
				static_cast<uint32_t>(loops[face].size()), support });
			hull.faceVertices.insert(hull.faceVertices.end(), loops[face].begin(), loops[face].end());
		}

		// Each border between two faces once, from the face of the smaller index.
		for (uint32_t triangle = 0; triangle < triangles.size(); triangle++)
		{
			if (!triangles[triangle].alive)
			{
				continue;
			}
			for (uint32_t edge = 0; edge < 3; edge++)
			{
				const uint32_t face = merged.faceOf[triangle];
				const uint32_t other = merged.faceOf[triangles[triangle].neighbors[edge]];
				if (face < other)
				{
					hull.edges.push_back({ index[triangles[triangle].vertices[edge]], index[triangles[triangle].vertices[(edge + 1) % 3]], face, other });
				}
			}
		}
		ComputeMass(vertices, loops, hull);
		return hull;
	}

	MassFrame ComputeMassFrame(const ConvexHull& hull, const Math::Vector3& scale)
	{
		const std::array<double, 3> s = { scale.x, scale.y, scale.z };
		const std::array<float, 6>& k = hull.covariance;
		// The covariance of the scaled hull, S K S, and its inertia for the mass 1, trace(C) I - C.
		const double c[3][3] = {
			{ s[0] * s[0] * k[0], s[0] * s[1] * k[3], s[0] * s[2] * k[5] },
			{ s[1] * s[0] * k[3], s[1] * s[1] * k[1], s[1] * s[2] * k[4] },
			{ s[2] * s[0] * k[5], s[2] * s[1] * k[4], s[2] * s[2] * k[2] } };
		const double trace = c[0][0] + c[1][1] + c[2][2];
		double a[3][3];
		double v[3][3] = { { 1.0, 0.0, 0.0 }, { 0.0, 1.0, 0.0 }, { 0.0, 0.0, 1.0 } };
		for (int i = 0; i < 3; i++)
		{
			for (int j = 0; j < 3; j++)
			{
				a[i][j] = (i == j ? trace : 0.0) - c[i][j];
			}
		}

		// Jacobi: each rotation in the plane of p and q zeroes a[p][q], and v gathers them, so its columns become the eigenvectors.
		constexpr int c_pairs[3][2] = { { 0, 1 }, { 0, 2 }, { 1, 2 } };
		for (int sweep = 0; sweep < c_maxJacobiSweeps; sweep++)
		{
			if (a[0][1] == 0.0 && a[0][2] == 0.0 && a[1][2] == 0.0)
			{
				break;
			}
			for (const auto& pair : c_pairs)
			{
				const int p = pair[0];
				const int q = pair[1];
				if (a[p][q] == 0.0)
				{
					continue;
				}
				const double theta = (a[q][q] - a[p][p]) / (2.0 * a[p][q]);
				const double t = (theta >= 0.0 ? 1.0 : -1.0) / (std::abs(theta) + std::sqrt(theta * theta + 1.0));
				const double cosine = 1.0 / std::sqrt(t * t + 1.0);
				const double sine = t * cosine;
				for (int row = 0; row < 3; row++)
				{
					const double kp = a[row][p];
					const double kq = a[row][q];
					a[row][p] = cosine * kp - sine * kq;
					a[row][q] = sine * kp + cosine * kq;
				}
				for (int column = 0; column < 3; column++)
				{
					const double pk = a[p][column];
					const double qk = a[q][column];
					a[p][column] = cosine * pk - sine * qk;
					a[q][column] = sine * pk + cosine * qk;
				}
				a[p][q] = 0.0;
				a[q][p] = 0.0;
				for (int row = 0; row < 3; row++)
				{
					const double vp = v[row][p];
					const double vq = v[row][q];
					v[row][p] = cosine * vp - sine * vq;
					v[row][q] = sine * vp + cosine * vq;
				}
			}
		}

		std::array<Point, 3> axes;
		for (int axis = 0; axis < 3; axis++)
		{
			axes[static_cast<size_t>(axis)] = { v[0][axis], v[1][axis], v[2][axis] };
		}
		if (Dot(Cross(axes[0], axes[1]), axes[2]) < 0.0)
		{
			axes[2] = axes[2] * -1.0;
		}
		MassFrame frame;
		frame.center = { scale.x * hull.centroid.x, scale.y * hull.centroid.y, scale.z * hull.centroid.z };
		frame.rotation = QuaternionOfRows(axes);
		frame.inertia = { static_cast<float>(a[0][0]), static_cast<float>(a[1][1]), static_cast<float>(a[2][2]) };
		return frame;
	}
}
