#include "Collision.h"

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <format>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Physics
{
	namespace
	{
		// The box-box test prefers face axes over edge axes, and the faces of the first box over those of the second, unless another
		// axis separates clearly more, so that the contact does not flip between features from one step to the next (Gregorius,
		// "Robust Contact Creation for Physics Simulations", GDC 2015).
		constexpr float c_edgeAxisTolerance = 0.9f;
		constexpr float c_faceAxisTolerance = 0.98f;
		constexpr float c_absoluteAxisTolerance = 0.0025f;	// Meters.

		// Edges closer to parallel than this (the sine of the angle between them) leave the separation to the face axes.
		constexpr float c_minEdgeCrossLength = 1e-3f;

		constexpr Math::Vector3 c_up = { 0.0f, 1.0f, 0.0f };

		using Polygon = std::array<Math::Vector3, c_maxContactPoints>;

		Math::Vector3 Midpoint(const Math::Vector3& a, const Math::Vector3& b)
		{
			return (a + b) * 0.5f;
		}

		bool SphereSphere(const Shape& a, const Shape& b, ContactManifold& contact)
		{
			const Math::Vector3 offset = b.center - a.center;
			const float radii = a.radius + b.radius;
			const float distanceSquared = Math::Dot(offset, offset);
			if (distanceSquared > radii * radii)
			{
				return false;
			}
			const float distance = std::sqrt(distanceSquared);
			// Spheres at the same center are pushed apart along y.
			contact.normal = distance > 0.0f ? offset / distance : c_up;
			contact.points[0] = { Midpoint(a.center + contact.normal * a.radius, b.center - contact.normal * b.radius), radii - distance };
			contact.pointCount = 1;
			return true;
		}

		// The normal points from the box to the sphere.
		bool BoxSphere(const Shape& box, const Shape& sphere, ContactManifold& contact)
		{
			const Math::Vector3 offset = sphere.center - box.center;
			std::array<float, 3> local;
			Math::Vector3 closest = box.center;
			bool inside = true;
			for (int axis = 0; axis < 3; axis++)
			{
				local[axis] = Math::Dot(offset, box.axes[axis]);
				inside = inside && std::abs(local[axis]) <= box.halfExtents[axis];
				closest = closest + box.axes[axis] * std::clamp(local[axis], -box.halfExtents[axis], box.halfExtents[axis]);
			}

			const Math::Vector3 toCenter = sphere.center - closest;
			const float distanceSquared = Math::Dot(toCenter, toCenter);
			if (!inside && distanceSquared > sphere.radius * sphere.radius)
			{
				return false;
			}
			const float distance = std::sqrt(distanceSquared);
			if (!inside && distance > 0.0f)
			{
				contact.normal = toCenter / distance;
				contact.points[0] = { Midpoint(closest, sphere.center - contact.normal * sphere.radius), sphere.radius - distance };
			}
			else
			{
				// The center is inside the box, where the closest point is only rounding away from it: leave through the nearest face.
				int nearest = 0;
				for (int axis = 1; axis < 3; axis++)
				{
					if (box.halfExtents[axis] - std::abs(local[axis]) < box.halfExtents[nearest] - std::abs(local[nearest]))
					{
						nearest = axis;
					}
				}
				const float toFace = box.halfExtents[nearest] - std::abs(local[nearest]);
				contact.normal = box.axes[nearest] * (local[nearest] < 0.0f ? -1.0f : 1.0f);
				contact.points[0] = { Midpoint(sphere.center + contact.normal * toFace, sphere.center - contact.normal * sphere.radius),
					toFace + sphere.radius };
			}
			contact.pointCount = 1;
			return true;
		}

		// Half the length of the box along a unit axis.
		float ProjectedRadius(const Shape& box, const Math::Vector3& axis)
		{
			return box.halfExtents[0] * std::abs(Math::Dot(box.axes[0], axis)) + box.halfExtents[1] * std::abs(Math::Dot(box.axes[1], axis)) +
				box.halfExtents[2] * std::abs(Math::Dot(box.axes[2], axis));
		}

		struct AxisQuery
		{
			float separation = -FLT_MAX;	// Negative while the boxes overlap along the axis.
			Math::Vector3 normal;			// The axis, pointing from the first box towards the second.
			int indexA;						// The axis of the first box that the axis is or crosses.
			int indexB;
		};

		// False if the unit axis separates the boxes. Otherwise keeps it in `best` if the boxes overlap less along it.
		bool TestAxis(const Shape& a, const Shape& b, const Math::Vector3& offset, const Math::Vector3& axis, int indexA, int indexB,
			AxisQuery& best)
		{
			const float distance = Math::Dot(offset, axis);
			const float separation = std::abs(distance) - ProjectedRadius(a, axis) - ProjectedRadius(b, axis);
			if (separation > 0.0f)
			{
				return false;
			}
			if (separation > best.separation)
			{
				best = { separation, distance < 0.0f ? axis * -1.0f : axis, indexA, indexB };
			}
			return true;
		}

		// Keeps the part of the convex polygon where Dot(point, normal) <= offset (Sutherland-Hodgman). Rounding can make the polygon
		// cross the plane more than twice; a point beyond the capacity is then dropped.
		int Clip(Polygon& polygon, int count, const Math::Vector3& normal, float offset)
		{
			Polygon clipped;
			int clippedCount = 0;
			const auto keep = [&](const Math::Vector3& point)
			{
				if (clippedCount < c_maxContactPoints)
				{
					clipped[clippedCount++] = point;
				}
			};
			for (int i = 0; i < count; i++)
			{
				const Math::Vector3& start = polygon[i];
				const Math::Vector3& end = polygon[(i + 1) % count];
				const float startDistance = Math::Dot(start, normal) - offset;
				const float endDistance = Math::Dot(end, normal) - offset;
				if (startDistance <= 0.0f)
				{
					keep(start);
				}
				if ((startDistance <= 0.0f) != (endDistance <= 0.0f))
				{
					keep(Math::Lerp(start, end, startDistance / (startDistance - endDistance)));
				}
			}
			std::copy_n(clipped.begin(), clippedCount, polygon.begin());
			return clippedCount;
		}

		// Box-Box of Box2D-Lite in three dimensions: the face of `incident` that faces the reference face (the face of `reference` along
		// `referenceAxis` whose outward normal is `referenceNormal`) is clipped by the sides of the reference face, and its corners
		// below the reference face are the contact points.
		void FaceContact(const Shape& reference, int referenceAxis, const Math::Vector3& referenceNormal, const Shape& incident,
			ContactManifold& contact)
		{
			int incidentAxis = 0;
			for (int axis = 1; axis < 3; axis++)
			{
				if (std::abs(Math::Dot(incident.axes[axis], referenceNormal)) > std::abs(Math::Dot(incident.axes[incidentAxis], referenceNormal)))
				{
					incidentAxis = axis;
				}
			}
			const float facing = Math::Dot(incident.axes[incidentAxis], referenceNormal) > 0.0f ? -1.0f : 1.0f;
			const Math::Vector3 faceCenter = incident.center + incident.axes[incidentAxis] * (facing * incident.halfExtents[incidentAxis]);
			const int u = (incidentAxis + 1) % 3;
			const int v = (incidentAxis + 2) % 3;
			const Math::Vector3 alongU = incident.axes[u] * incident.halfExtents[u];
			const Math::Vector3 alongV = incident.axes[v] * incident.halfExtents[v];
			Polygon polygon = { faceCenter + alongU + alongV, faceCenter - alongU + alongV, faceCenter - alongU - alongV,
				faceCenter + alongU - alongV };
			int count = 4;

			for (int side = 1; side < 3; side++)
			{
				const int axis = (referenceAxis + side) % 3;
				const float center = Math::Dot(reference.center, reference.axes[axis]);
				count = Clip(polygon, count, reference.axes[axis], center + reference.halfExtents[axis]);
				count = Clip(polygon, count, reference.axes[axis] * -1.0f, reference.halfExtents[axis] - center);
			}

			const float faceOffset = Math::Dot(reference.center, referenceNormal) + reference.halfExtents[referenceAxis];
			contact.pointCount = 0;
			for (int i = 0; i < count; i++)
			{
				const float separation = Math::Dot(polygon[i], referenceNormal) - faceOffset;
				if (separation <= 0.0f)
				{
					contact.points[contact.pointCount++] = { polygon[i] - referenceNormal * (separation * 0.5f), -separation };
				}
			}
		}

		// One point between the edge of the first box that lies furthest along the normal and the edge of the second box that lies
		// furthest against it.
		void EdgeContact(const Shape& a, const Shape& b, const AxisQuery& query, ContactManifold& contact)
		{
			Math::Vector3 onA = a.center;
			Math::Vector3 onB = b.center;
			for (int axis = 0; axis < 3; axis++)
			{
				if (axis != query.indexA)
				{
					onA = onA + a.axes[axis] * (Math::Dot(a.axes[axis], query.normal) > 0.0f ? a.halfExtents[axis] : -a.halfExtents[axis]);
				}
				if (axis != query.indexB)
				{
					onB = onB + b.axes[axis] * (Math::Dot(b.axes[axis], query.normal) > 0.0f ? -b.halfExtents[axis] : b.halfExtents[axis]);
				}
			}

			// The closest points of the two lines (Ericson, Real-Time Collision Detection, 5.1.8), kept on the edges.
			const Math::Vector3& directionA = a.axes[query.indexA];
			const Math::Vector3& directionB = b.axes[query.indexB];
			const Math::Vector3 between = onA - onB;
			const float cosine = Math::Dot(directionA, directionB);
			const float alongA = Math::Dot(directionA, between);
			const float alongB = Math::Dot(directionB, between);
			const float denominator = 1.0f - cosine * cosine;	// More than 0: parallel edges have no edge axis.
			const float s = std::clamp((cosine * alongB - alongA) / denominator, -a.halfExtents[query.indexA], a.halfExtents[query.indexA]);
			const float t = std::clamp((alongB - cosine * alongA) / denominator, -b.halfExtents[query.indexB], b.halfExtents[query.indexB]);

			contact.normal = query.normal;
			contact.points[0] = { Midpoint(onA + directionA * s, onB + directionB * t), -query.separation };
			contact.pointCount = 1;
		}

		// The separating axis test of two boxes (Ericson, Real-Time Collision Detection, 4.4.1) on the 15 axes, written with the axes
		// themselves instead of the rotation between the boxes.
		bool BoxBox(const Shape& a, const Shape& b, ContactManifold& contact)
		{
			const Math::Vector3 offset = b.center - a.center;
			AxisQuery faceA;
			AxisQuery faceB;
			AxisQuery edges;
			for (int axis = 0; axis < 3; axis++)
			{
				if (!TestAxis(a, b, offset, a.axes[axis], axis, 0, faceA) || !TestAxis(a, b, offset, b.axes[axis], 0, axis, faceB))
				{
					return false;
				}
			}
			for (int axisA = 0; axisA < 3; axisA++)
			{
				for (int axisB = 0; axisB < 3; axisB++)
				{
					const Math::Vector3 cross = Math::Cross(a.axes[axisA], b.axes[axisB]);
					const float length = Math::Length(cross);
					if (length >= c_minEdgeCrossLength && !TestAxis(a, b, offset, cross / length, axisA, axisB, edges))
					{
						return false;
					}
				}
			}

			if (edges.separation > c_edgeAxisTolerance * std::max(faceA.separation, faceB.separation) + c_absoluteAxisTolerance)
			{
				EdgeContact(a, b, edges, contact);
				return true;
			}
			if (faceB.separation > c_faceAxisTolerance * faceA.separation + c_absoluteAxisTolerance)
			{
				contact.normal = faceB.normal;
				FaceContact(b, faceB.indexB, faceB.normal * -1.0f, a, contact);
			}
			else
			{
				contact.normal = faceA.normal;
				FaceContact(a, faceA.indexA, faceA.normal, b, contact);
			}
			return contact.pointCount > 0;
		}


		Math::Vector3 AlongAxes(const Shape& shape, const Math::Vector3& local)
		{
			return shape.axes[0] * local.x + shape.axes[1] * local.y + shape.axes[2] * local.z;
		}

		// A box as the cube from -1 to 1 scaled by its half extents.
		MeshMap GetBoxMap(const Shape& box)
		{
			MeshMap map;
			map.origin = box.center;
			for (int axis = 0; axis < 3; axis++)
			{
				map.columns[axis] = box.axes[axis] * box.halfExtents[axis];
			}
			map.determinant = box.halfExtents[0] * box.halfExtents[1] * box.halfExtents[2];
			return map;
		}

		Math::Vector3 ToWorld(const MeshMap& map, const Math::Vector3& point)
		{
			return map.origin + map.columns[0] * point.x + map.columns[1] * point.y + map.columns[2] * point.z;
		}

		// The rows of the inverse of the map, each times its determinant.
		std::array<Math::Vector3, 3> Cofactors(const MeshMap& map)
		{
			return { Math::Cross(map.columns[1], map.columns[2]), Math::Cross(map.columns[2], map.columns[0]),
				Math::Cross(map.columns[0], map.columns[1]) };
		}

		// A world direction in the space of the mesh, where a point moved along it moves along the result for the same time.
		Math::Vector3 DirectionToMesh(const MeshMap& map, const Math::Vector3& direction)
		{
			const std::array<Math::Vector3, 3> cofactors = Cofactors(map);
			return Math::Vector3{ Math::Dot(cofactors[0], direction), Math::Dot(cofactors[1], direction), Math::Dot(cofactors[2], direction) } /
				map.determinant;
		}

		Math::Vector3 ToMesh(const MeshMap& map, const Math::Vector3& point)
		{
			return DirectionToMesh(map, point - map.origin);
		}

		// The direction in the space of the mesh along which mesh points lie further where their world points lie further along the
		// world direction: Dot(result, v) is Dot(direction, world point of v) less a constant.
		Math::Vector3 TransposeToMesh(const MeshMap& map, const Math::Vector3& direction)
		{
			return { Math::Dot(map.columns[0], direction), Math::Dot(map.columns[1], direction), Math::Dot(map.columns[2], direction) };
		}

		// A normal of the mesh in the world, of length 1: the cofactors map normals, and turn them round where the map mirrors.
		Math::Vector3 NormalToWorld(const MeshMap& map, const Math::Vector3& normal)
		{
			const std::array<Math::Vector3, 3> cofactors = Cofactors(map);
			const Math::Vector3 mapped = cofactors[0] * normal.x + cofactors[1] * normal.y + cofactors[2] * normal.z;
			return Math::Normalize(map.determinant < 0.0f ? mapped * -1.0f : mapped);
		}

		Spatial::Bounds MapBounds(const Spatial::Bounds& bounds, auto&& map)
		{
			Spatial::Bounds result = {};
			for (int corner = 0; corner < 8; corner++)
			{
				const Math::Vector3 point = map(Math::Vector3{ corner & 1 ? bounds.max.x : bounds.min.x, corner & 2 ? bounds.max.y : bounds.min.y,
					corner & 4 ? bounds.max.z : bounds.min.z });
				result = corner == 0 ? Spatial::Bounds{ point, point } : Union(result, point);
			}
			return result;
		}

		// The bounds of the corners of the bounds in the other space.
		Spatial::Bounds ToMeshBounds(const MeshMap& map, const Spatial::Bounds& bounds)
		{
			return MapBounds(bounds, [&](const Math::Vector3& point) { return ToMesh(map, point); });
		}

		Spatial::Bounds ToWorldBounds(const MeshMap& map, const Spatial::Bounds& bounds)
		{
			return MapBounds(bounds, [&](const Math::Vector3& point) { return ToWorld(map, point); });
		}

		Spatial::Bounds Widen(const Spatial::Bounds& bounds, float margin)
		{
			const Math::Vector3 grow = { margin, margin, margin };
			return { bounds.min - grow, bounds.max + grow };
		}

		// The world plane of a face of a convex hull.
		void FacePlane(const MeshMap& map, const ConvexHull& hull, const ConvexHull::Face& face, Math::Vector3& normal, float& offset)
		{
			normal = NormalToWorld(map, face.normal);
			offset = Math::Dot(normal, ToWorld(map, hull.vertices[face.supportVertex]));
		}

		// Edge i of a triangle goes from corner i to corner (i + 1) % 3. A mirrored triangle has the corners 0, 2 and 1 of its mesh
		// triangle, whose edges are then 2, 1 and 0.
		constexpr std::array<int, 3> c_mirroredCorners = { 0, 2, 1 };
		constexpr std::array<int, 3> c_mirroredEdges = { 2, 1, 0 };

		bool IsMirrored(const Shape& shape)
		{
			return Math::Dot(shape.meshAxes[0], Math::Cross(shape.meshAxes[1], shape.meshAxes[2])) < 0.0f;
		}

		// A triangle of the triangle mesh as a shape of its own.
		Shape TriangleOf(const Shape& mesh, uint32_t index)
		{
			Shape triangle = mesh;
			triangle.type = ShapeType::Triangle;
			triangle.triangle = index;
			const std::array<uint32_t, 3>& vertices = mesh.triangleMesh->triangles[index].vertices;
			const bool mirrored = IsMirrored(mesh);
			for (int corner = 0; corner < 3; corner++)
			{
				const Math::Vector3& point = mesh.triangleMesh->vertices[vertices[mirrored ? c_mirroredCorners[corner] : corner]];
				triangle.corners[corner] = mesh.meshAxes[0] * point.x + mesh.meshAxes[1] * point.y + mesh.meshAxes[2] * point.z + mesh.meshOffset;
			}
			return triangle;
		}

		// A triangle in the world with what decides where it can push.
		struct WorldTriangle
		{
			std::array<Math::Vector3, 3> corners;	// Counterclockwise seen from the front.
			Math::Vector3 normal;					// Length 1, out of the front.
			std::array<Math::Vector3, 3> outward;	// Of each edge: length 1, in the plane of the triangle, away from it.
			std::array<EdgeKind, 3> edges;
			std::array<Math::Vector3, 3> neighborOutward;	// Of each convex edge: the outward of the neighbor at the edge.
		};

		// Of the edge from `from` to `to`, in the plane of the normal, away from the far corner.
		Math::Vector3 Outward(const Math::Vector3& from, const Math::Vector3& to, const Math::Vector3& far, const Math::Vector3& normal)
		{
			const Math::Vector3 outward = Math::Normalize(Math::Cross(to - from, normal));
			return Math::Dot(outward, far - from) > 0.0f ? outward * -1.0f : outward;
		}

		// False for a triangle without area, which collides with nothing. Finds the outward of the neighbors only if asked.
		bool MakeWorldTriangle(const Shape& shape, bool neighbors, WorldTriangle& triangle)
		{
			for (int corner = 0; corner < 3; corner++)
			{
				triangle.corners[corner] = shape.center + AlongAxes(shape, shape.corners[corner]);
			}
			const Math::Vector3 normal = Math::Cross(triangle.corners[1] - triangle.corners[0], triangle.corners[2] - triangle.corners[0]);
			const float length = Math::Length(normal);
			if (!(length > 0.0f))
			{
				return false;
			}
			triangle.normal = normal / length;
			triangle.edges = { EdgeKind::Open, EdgeKind::Open, EdgeKind::Open };
			const TriangleMesh* const mesh = shape.triangleMesh;
			const MeshMap map = mesh != nullptr ? GetMeshMap(shape) : MeshMap{};
			const bool mirrored = mesh != nullptr && map.determinant < 0.0f;
			for (int edge = 0; edge < 3; edge++)
			{
				const Math::Vector3& from = triangle.corners[edge];
				const Math::Vector3& to = triangle.corners[(edge + 1) % 3];
				triangle.outward[edge] = Outward(from, to, triangle.corners[(edge + 2) % 3], triangle.normal);
				if (mesh == nullptr)
				{
					continue;
				}
				const TriangleMesh::Triangle& source = mesh->triangles[shape.triangle];
				const int sourceEdge = mirrored ? c_mirroredEdges[edge] : edge;
				triangle.edges[edge] = source.edges[sourceEdge];
				if (!neighbors || triangle.edges[edge] != EdgeKind::Convex)
				{
					continue;
				}
				const TriangleMesh::Triangle& neighbor = mesh->triangles[source.neighbors[sourceEdge]];
				std::array<Math::Vector3, 3> corners;
				int far = 0;
				for (int corner = 0; corner < 3; corner++)
				{
					const uint32_t vertex = neighbor.vertices[corner];
					corners[corner] = ToWorld(map, mesh->vertices[vertex]);
					far = vertex != source.vertices[sourceEdge] && vertex != source.vertices[(sourceEdge + 1) % 3] ? corner : far;
				}
				const Math::Vector3 neighborNormal = Math::Normalize(Math::Cross(corners[1] - corners[0], corners[2] - corners[0]));
				triangle.neighborOutward[edge] = Outward(from, to, corners[far], mirrored ? neighborNormal * -1.0f : neighborNormal);
			}
			return true;
		}

		// GJK (van den Bergen, "Collision Detection in Interactive 3D Environments", 4.3) measures the distance between cores, the
		// shapes without a rounded skin: the core of a sphere is its center and the one of a capsule its segment, which the radius
		// grows into the shape.
		constexpr int c_maxDistanceIterations = 20;	// Box2D's b2Distance; a point or a box has at most eight support points.
		// A support point that comes closer than the current one by less than this part of the distance ends the search.
		constexpr float c_distanceTolerance = 1e-5f;
		constexpr float c_touchingDistance = 1e-6f;	// Meters: closer cores touch.

		// Box2D's b2TimeOfImpact in units of its b2_linearSlop: an impact leaves the shapes three slops deep, deeper than contacts
		// keep them at rest, so that resting contacts never make impacts, and is found to within a quarter of a slop. A box has a
		// skin of two slops, Box2D's b2_polygonRadius, so that the distance of the cores sees how deep the boxes are.
		constexpr float c_impactDepthSlops = 3.0f;
		constexpr float c_impactToleranceSlops = 0.25f;
		constexpr float c_boxSkinSlops = 2.0f;
		constexpr int c_maxImpactIterations = 20;	// Box2D's k_maxIterations.

		// A sweep moves at most this many steps of conservative advancement towards a target.
		constexpr int c_maxCastIterations = 32;
		// A shape that starts within the skin hits only if it moves towards the target faster than this part of its speed: rounding
		// leaves a shape that slides along the target, after its motion lost the part along the normal, moving towards it slightly.
		constexpr float c_minStartApproach = 1e-3f;

		// The search along the segment of a capsule shrinks it by a third or more each time, to a millionth of it.
		constexpr int c_segmentSearchIterations = 34;

		// A point of the shape b minus a point of the shape a.
		struct SimplexPoint
		{
			Math::Vector3 point;
			Math::Vector3 onA;	// The points of the cores whose difference it is.
			Math::Vector3 onB;
			int cornerA;	// Which corners of the cores give it, to see when GJK comes back to a point that it has.
			int cornerB;
		};

		// Of the corners of a simplex: the point that they give is the sum of the corners times these.
		using Weights = std::array<float, 4>;

		// The radius that grows the core of the shape into it: boxes, convex hulls and triangles are their own cores.
		float Rounding(const Shape& shape)
		{
			return shape.type == ShapeType::Sphere || shape.type == ShapeType::Capsule ? shape.radius : 0.0f;
		}

		// The point of the core furthest along the direction.
		Math::Vector3 Support(const Shape& core, const Math::Vector3& direction, int& corner)
		{
			corner = 0;
			if (core.type == ShapeType::Sphere)
			{
				return core.center;
			}
			if (core.type == ShapeType::Capsule)
			{
				const bool positive = Math::Dot(direction, core.axes[1]) >= 0.0f;
				corner = positive ? 1 : 0;
				return core.center + core.axes[1] * (positive ? core.halfHeight : -core.halfHeight);
			}
			if (core.type == ShapeType::ConvexHull)
			{
				const MeshMap map = GetMeshMap(core);
				const Math::Vector3 along = TransposeToMesh(map, direction);
				const std::vector<Math::Vector3>& vertices = core.hull->vertices;
				for (int vertex = 1; vertex < static_cast<int>(vertices.size()); vertex++)
				{
					corner = Math::Dot(vertices[vertex], along) > Math::Dot(vertices[corner], along) ? vertex : corner;
				}
				return ToWorld(map, vertices[corner]);
			}
			if (core.type == ShapeType::Triangle)
			{
				const Math::Vector3 along = { Math::Dot(core.axes[0], direction), Math::Dot(core.axes[1], direction), Math::Dot(core.axes[2], direction) };
				for (int vertex = 1; vertex < 3; vertex++)
				{
					corner = Math::Dot(core.corners[vertex], along) > Math::Dot(core.corners[corner], along) ? vertex : corner;
				}
				return core.center + AlongAxes(core, core.corners[corner]);
			}
			Math::Vector3 point = core.center;
			for (int axis = 0; axis < 3; axis++)
			{
				const bool positive = Math::Dot(direction, core.axes[axis]) >= 0.0f;
				point = point + core.axes[axis] * (positive ? core.halfExtents[axis] : -core.halfExtents[axis]);
				corner |= positive ? 1 << axis : 0;
			}
			return point;
		}

		// The point of the difference of the cores, b minus a, furthest along the direction.
		SimplexPoint Support(const Shape& a, const Shape& b, const Math::Vector3& direction)
		{
			SimplexPoint result;
			result.onA = Support(a, direction * -1.0f, result.cornerA);
			result.onB = Support(b, direction, result.cornerB);
			result.point = result.onB - result.onA;
			return result;
		}

		// The point of the segment closest to the origin. `kept` gets a bit for each end that the point needs, and `weights` the
		// weights of the ends.
		Math::Vector3 ClosestOnSegment(const Math::Vector3& a, const Math::Vector3& b, int& kept, Weights& weights)
		{
			const Math::Vector3 ab = b - a;
			const float along = -Math::Dot(a, ab);
			if (along <= 0.0f)
			{
				kept = 0b01;
				weights = { 1.0f, 0.0f };
				return a;
			}
			const float lengthSquared = Math::Dot(ab, ab);
			if (along >= lengthSquared)
			{
				kept = 0b10;
				weights = { 0.0f, 1.0f };
				return b;
			}
			kept = 0b11;
			const float t = along / lengthSquared;
			weights = { 1.0f - t, t };
			return a + ab * t;
		}

		// The point of the triangle closest to the origin, from the region of the origin (Ericson, Real-Time Collision Detection,
		// 5.1.5). `kept` gets a bit for each corner that the point needs, and `weights` the weights of the corners.
		Math::Vector3 ClosestOnTriangle(const Math::Vector3& a, const Math::Vector3& b, const Math::Vector3& c, int& kept, Weights& weights)
		{
			const Math::Vector3 ab = b - a;
			const Math::Vector3 ac = c - a;
			const float d1 = -Math::Dot(ab, a);
			const float d2 = -Math::Dot(ac, a);
			if (d1 <= 0.0f && d2 <= 0.0f)
			{
				kept = 0b001;
				weights = { 1.0f, 0.0f, 0.0f };
				return a;
			}
			const float d3 = -Math::Dot(ab, b);
			const float d4 = -Math::Dot(ac, b);
			if (d3 >= 0.0f && d4 <= d3)
			{
				kept = 0b010;
				weights = { 0.0f, 1.0f, 0.0f };
				return b;
			}
			const float vc = d1 * d4 - d3 * d2;
			if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
			{
				kept = 0b011;
				const float t = d1 / (d1 - d3);
				weights = { 1.0f - t, t, 0.0f };
				return a + ab * t;
			}
			const float d5 = -Math::Dot(ab, c);
			const float d6 = -Math::Dot(ac, c);
			if (d6 >= 0.0f && d5 <= d6)
			{
				kept = 0b100;
				weights = { 0.0f, 0.0f, 1.0f };
				return c;
			}
			const float vb = d5 * d2 - d1 * d6;
			if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
			{
				kept = 0b101;
				const float t = d2 / (d2 - d6);
				weights = { 1.0f - t, 0.0f, t };
				return a + ac * t;
			}
			const float va = d3 * d6 - d5 * d4;
			if (va <= 0.0f && d4 - d3 >= 0.0f && d5 - d6 >= 0.0f)
			{
				kept = 0b110;
				const float t = (d4 - d3) / ((d4 - d3) + (d5 - d6));
				weights = { 0.0f, 1.0f - t, t };
				return b + (c - b) * t;
			}
			kept = 0b111;
			const float sum = va + vb + vc;
			const float v = vb / sum;
			const float w = vc / sum;
			weights = { 1.0f - v - w, v, w };
			return a + ab * v + ac * w;
		}

		// The point of the tetrahedron closest to the origin: the closest of the points of the faces that have the origin outside
		// (Ericson, 5.1.6). `kept` gets a bit for each corner that the point needs, all four if the origin is inside, and `weights`
		// the weights of the corners.
		Math::Vector3 ClosestOnTetrahedron(const std::array<SimplexPoint, 4>& corners, int& kept, Weights& weights)
		{
			// Each face, and the corner opposite it.
			constexpr int c_faces[4][4] = { { 0, 1, 2, 3 }, { 0, 2, 3, 1 }, { 0, 3, 1, 2 }, { 1, 3, 2, 0 } };
			kept = 0b1111;
			Math::Vector3 closest = { 0.0f, 0.0f, 0.0f };
			float closestSquared = FLT_MAX;
			for (const auto& face : c_faces)
			{
				const Math::Vector3& a = corners[face[0]].point;
				const Math::Vector3& b = corners[face[1]].point;
				const Math::Vector3& c = corners[face[2]].point;
				const Math::Vector3 normal = Math::Cross(b - a, c - a);
				const float opposite = Math::Dot(corners[face[3]].point - a, normal);
				// The face of a flat tetrahedron cannot tell the sides apart, so the origin counts as outside it.
				if (opposite != 0.0f && -Math::Dot(a, normal) * opposite >= 0.0f)
				{
					continue;
				}
				int faceKept;
				Weights faceWeights;
				const Math::Vector3 point = ClosestOnTriangle(a, b, c, faceKept, faceWeights);
				const float squared = Math::Dot(point, point);
				if (squared < closestSquared)
				{
					closestSquared = squared;
					closest = point;
					kept = 0;
					weights = {};
					for (int corner = 0; corner < 3; corner++)
					{
						kept |= (faceKept >> corner & 1) << face[corner];
						weights[face[corner]] = faceWeights[corner];
					}
				}
			}
			return closest;
		}

		// The point of the simplex closest to the origin. Drops the corners that the point does not need, and gives the weights of
		// those that it keeps.
		Math::Vector3 Reduce(std::array<SimplexPoint, 4>& simplex, int& count, Weights& weights)
		{
			int kept = 0b1;
			weights = { 1.0f };
			Math::Vector3 closest = simplex[0].point;
			if (count == 2)
			{
				closest = ClosestOnSegment(simplex[0].point, simplex[1].point, kept, weights);
			}
			else if (count == 3)
			{
				closest = ClosestOnTriangle(simplex[0].point, simplex[1].point, simplex[2].point, kept, weights);
			}
			else if (count == 4)
			{
				closest = ClosestOnTetrahedron(simplex, kept, weights);
			}
			int keptCount = 0;
			for (int corner = 0; corner < count; corner++)
			{
				if (kept >> corner & 1)
				{
					weights[keptCount] = weights[corner];
					simplex[keptCount++] = simplex[corner];
				}
			}
			count = keptCount;
			return closest;
		}

		// The distance between the cores, and if it is more than 0 in `normal` its unit direction from a to b and in `onA` and `onB`
		// the closest points of the cores. 0 if they touch or overlap.
		float CoreDistance(const Shape& a, const Shape& b, Math::Vector3& normal, Math::Vector3& onA, Math::Vector3& onB)
		{
			std::array<SimplexPoint, 4> simplex;
			simplex[0] = Support(a, b, a.center - b.center);
			int count = 1;
			Math::Vector3 closest = simplex[0].point;
			onA = simplex[0].onA;
			onB = simplex[0].onB;
			float lastSquared = FLT_MAX;
			for (int iteration = 0; iteration < c_maxDistanceIterations; iteration++)
			{
				Weights weights;
				const Math::Vector3 reduced = Reduce(simplex, count, weights);
				const float squared = Math::Dot(reduced, reduced);
				if (count == 4 || squared <= c_touchingDistance * c_touchingDistance)
				{
					return 0.0f;
				}
				// Rounding in a flat simplex of large shapes can take the point further away, which GJK never does, so it ends with
				// the last point (Bullet's btGjkPairDetector).
				if (squared >= lastSquared)
				{
					break;
				}
				closest = reduced;
				lastSquared = squared;
				onA = { 0.0f, 0.0f, 0.0f };
				onB = { 0.0f, 0.0f, 0.0f };
				for (int corner = 0; corner < count; corner++)
				{
					onA = onA + simplex[corner].onA * weights[corner];
					onB = onB + simplex[corner].onB * weights[corner];
				}
				const SimplexPoint next = Support(a, b, closest * -1.0f);
				const bool repeated = std::any_of(simplex.begin(), simplex.begin() + count, [&](const SimplexPoint& point)
					{
						return point.cornerA == next.cornerA && point.cornerB == next.cornerB;
					});
				if (repeated || squared - Math::Dot(closest, next.point) <= c_distanceTolerance * squared)
				{
					break;
				}
				simplex[count++] = next;
			}
			const float distance = Math::Length(closest);
			normal = closest / distance;
			return distance;
		}

		// The core that GJK measures and the radius around it. A box has a skin of up to twice the slop, less if it is thinner.
		Shape Core(const Shape& shape, float slop, float& radius)
		{
			if (shape.type != ShapeType::Box)
			{
				radius = Rounding(shape);
				return shape;
			}
			Shape core = shape;
			radius = std::min({ c_boxSkinSlops * slop, shape.halfExtents[0], shape.halfExtents[1], shape.halfExtents[2] });
			for (float& halfExtent : core.halfExtents)
			{
				halfExtent -= radius;
			}
			return core;
		}

		// How far the core reaches from its center: turning moves none of its points faster than this times the angular speed.
		float Reach(const Shape& core)
		{
			if (core.type == ShapeType::ConvexHull || core.type == ShapeType::Triangle)
			{
				return GetMeshReach(core);
			}
			if (core.type != ShapeType::Box)
			{
				return core.type == ShapeType::Capsule ? core.halfHeight : 0.0f;
			}
			const std::array<float, 3>& half = core.halfExtents;
			return std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
		}

		// The distance from the point to the surface of the shape, negative inside it; a triangle has no inside.
		float SignedDistance(const Shape& shape, const Math::Vector3& point)
		{
			if (shape.type == ShapeType::Triangle)
			{
				std::array<Math::Vector3, 3> corners;
				for (int corner = 0; corner < 3; corner++)
				{
					corners[corner] = shape.center + AlongAxes(shape, shape.corners[corner]) - point;
				}
				int kept;
				Weights weights;
				return Math::Length(ClosestOnTriangle(corners[0], corners[1], corners[2], kept, weights));
			}
			if (shape.type == ShapeType::ConvexHull)
			{
				Shape core = {};
				core.type = ShapeType::Sphere;
				core.center = point;
				core.axes = shape.axes;
				Math::Vector3 normal;
				Math::Vector3 onPoint;
				Math::Vector3 onHull;
				const float outside = CoreDistance(core, shape, normal, onPoint, onHull);
				if (outside > 0.0f)
				{
					return outside;
				}
				const MeshMap map = GetMeshMap(shape);
				float deepest = -FLT_MAX;
				for (const ConvexHull::Face& face : shape.hull->faces)
				{
					float offset;
					FacePlane(map, *shape.hull, face, normal, offset);
					deepest = std::max(deepest, Math::Dot(normal, point) - offset);
				}
				return std::min(deepest, 0.0f);
			}
			const Math::Vector3 offset = point - shape.center;
			if (shape.type == ShapeType::Box)
			{
				float outsideSquared = 0.0f;
				float deepest = -FLT_MAX;
				for (int axis = 0; axis < 3; axis++)
				{
					const float outside = std::abs(Math::Dot(offset, shape.axes[axis])) - shape.halfExtents[axis];
					outsideSquared += outside > 0.0f ? outside * outside : 0.0f;
					deepest = std::max(deepest, outside);
				}
				return outsideSquared > 0.0f ? std::sqrt(outsideSquared) : deepest;
			}
			// A sphere is a capsule without length.
			const float along = shape.type == ShapeType::Capsule ?
				std::clamp(Math::Dot(offset, shape.axes[1]), -shape.halfHeight, shape.halfHeight) : 0.0f;
			return Math::Length(offset - shape.axes[1] * along) - shape.radius;
		}

		// The sphere of the radius of the capsule around the point of its segment that lies deepest in the other shape, or nearest
		// to it. For a sphere that is the point nearest to its center. Otherwise the distance to the convex shape is convex along the
		// segment, so a ternary search finds the point; where the distance is flat, as along a face, both ends of the search move in
		// and keep it off the ends of the flat part.
		// shortcut: near the nearest point between two capsules apart the distance is too flat for float to rank, which leaves the
		// point off by up to about 5e-4 of the distance; find the nearest points of the segments directly if that shows.
		Shape SphereOfCapsule(const Shape& capsule, const Shape& other)
		{
			Shape sphere = capsule;
			sphere.type = ShapeType::Sphere;
			if (other.type == ShapeType::Sphere)
			{
				const float along = Math::Dot(other.center - capsule.center, capsule.axes[1]);
				sphere.center = capsule.center + capsule.axes[1] * std::clamp(along, -capsule.halfHeight, capsule.halfHeight);
				return sphere;
			}
			float low = -capsule.halfHeight;
			float high = capsule.halfHeight;
			for (int iteration = 0; iteration < c_segmentSearchIterations; iteration++)
			{
				const float third = (high - low) / 3.0f;
				const float lower = SignedDistance(other, capsule.center + capsule.axes[1] * (low + third));
				const float upper = SignedDistance(other, capsule.center + capsule.axes[1] * (high - third));
				if (lower <= upper)
				{
					high -= third;
				}
				if (upper <= lower)
				{
					low += third;
				}
			}
			sphere.center = capsule.center + capsule.axes[1] * (0.5f * (low + high));
			return sphere;
		}

		// Contacts of convex hulls and triangles: the separating axis test of convex polyhedra with the Gauss map (Gregorius, "The
		// Separating Axis Test between Convex Polyhedra", GDC 2013), with the same preferences as BoxBox, and clipping as FaceContact.

		// A push closer to the normal of a triangle than this cosine pushes along its face.
		constexpr float c_faceNormalCosine = 0.9999f;
		// A point closer to an edge of a triangle than this, or beyond it, touches the edge.
		constexpr float c_featureTolerance = 1e-3f;	// Meters.
		// How far a push can lean out of the directions in which an edge pushes, as a cosine.
		constexpr float c_pushTolerance = 1e-3f;
		// Points of one contact closer than this are one point.
		constexpr float c_samePointDistance = 1e-4f;	// Meters.
		// Clipped points up to this far beyond the margin stay in a contact that the separating axis test found, with negative
		// depths, so that rounding or a slight tilt does not leave a face resting on two of its corners (as Box2D's polygon radius).
		constexpr float c_clipSkin = 1e-3f;	// Meters.
		// A contact of more than c_maxContactPoints points keeps this many (Gregorius, "Robust Contact Creation for Physics
		// Simulations", GDC 2015).
		constexpr int c_reducedContactPoints = 4;
		// Bounds of shapes widen by this before they find the triangles of a mesh, so that rounding drops no touching triangle.
		constexpr float c_meshQueryMargin = 1e-3f;	// Meters.
		// A ray hits a triangle also this far beyond an edge, so that a ray along an edge between two triangles hits one.
		constexpr float c_rayEdgeTolerance = 1e-5f;	// Meters.
		// Turning by an angle moves a point at the distance r from the center at most r angle^2 / 8 off the line between where it
		// starts and ends, which is at most r angle^2 / 8.
		constexpr float c_arcDivisor = 8.0f;

		// A convex polytope in the world: a box, a convex hull, or the front of a triangle, whose edges then have the plane of the
		// triangle on one side and the outward of the edge on the other: the directions in which the front of a triangle pushes.
		struct Polytope
		{
			struct Face
			{
				Math::Vector3 normal;
				float offset;
				uint32_t first;	// Into faceVertices.
				uint32_t count;
			};

			struct Edge
			{
				uint32_t a;
				uint32_t b;
				Math::Vector3 normalA;	// Of the faces on both sides.
				Math::Vector3 normalB;
			};

			Math::Vector3 center;
			std::vector<Math::Vector3> vertices;
			std::vector<Face> faces;
			std::vector<uint32_t> faceVertices;
			std::vector<Edge> edges;
		};

		const ConvexHull& UnitCube()
		{
			static const ConvexHull cube = []
				{
					std::array<Math::Vector3, 8> corners;
					for (int corner = 0; corner < 8; corner++)
					{
						corners[corner] = { corner & 1 ? 1.0f : -1.0f, corner & 2 ? 1.0f : -1.0f, corner & 4 ? 1.0f : -1.0f };
					}
					return BuildConvexHull(corners);
				}();
			return cube;
		}

		// A box or a convex hull.
		void MakePolytope(const Shape& shape, Polytope& polytope)
		{
			const bool box = shape.type == ShapeType::Box;
			const ConvexHull& hull = box ? UnitCube() : *shape.hull;
			const MeshMap map = box ? GetBoxMap(shape) : GetMeshMap(shape);
			polytope.center = shape.center;
			polytope.vertices.clear();
			for (const Math::Vector3& vertex : hull.vertices)
			{
				polytope.vertices.push_back(ToWorld(map, vertex));
			}
			polytope.faces.clear();
			for (const ConvexHull::Face& face : hull.faces)
			{
				const Math::Vector3 normal = NormalToWorld(map, face.normal);
				polytope.faces.push_back({ normal, Math::Dot(normal, polytope.vertices[face.supportVertex]), face.firstVertex, face.vertexCount });
			}
			polytope.faceVertices = hull.faceVertices;
			polytope.edges.clear();
			for (const ConvexHull::Edge& edge : hull.edges)
			{
				polytope.edges.push_back({ edge.vertexA, edge.vertexB, polytope.faces[edge.faceA].normal, polytope.faces[edge.faceB].normal });
			}
		}

		void MakePolytope(const WorldTriangle& triangle, Polytope& polytope)
		{
			polytope.center = (triangle.corners[0] + triangle.corners[1] + triangle.corners[2]) / 3.0f;
			polytope.vertices.assign(triangle.corners.begin(), triangle.corners.end());
			polytope.faces = { { triangle.normal, Math::Dot(triangle.normal, triangle.corners[0]), 0, 3 } };
			polytope.faceVertices = { 0, 1, 2 };
			polytope.edges.clear();
			for (uint32_t edge = 0; edge < 3; edge++)
			{
				polytope.edges.push_back({ edge, (edge + 1) % 3, triangle.normal, triangle.outward[edge] });
			}
		}

		float LowestAlong(const Polytope& polytope, const Math::Vector3& direction)
		{
			float lowest = FLT_MAX;
			for (const Math::Vector3& vertex : polytope.vertices)
			{
				lowest = std::min(lowest, Math::Dot(vertex, direction));
			}
			return lowest;
		}

		struct FaceQuery
		{
			float separation = -FLT_MAX;	// Negative while b sticks into a across the face.
			uint32_t face = 0;
		};

		// The face of a across which b sticks in least. Without `front`, every face; with it, the faces whose normals do not lean
		// along it, the normal of a triangle b that pushes only out of its front.
		FaceQuery QueryFaces(const Polytope& a, const Polytope& b, const Math::Vector3* front)
		{
			FaceQuery best;
			for (uint32_t face = 0; face < a.faces.size(); face++)
			{
				const Polytope::Face& candidate = a.faces[face];
				if (front != nullptr && Math::Dot(candidate.normal, *front) > 0.0f)
				{
					continue;
				}
				const float separation = LowestAlong(b, candidate.normal) - candidate.offset;
				if (separation > best.separation)
				{
					best = { separation, face };
				}
			}
			return best;
		}

		// Whether the arcs of the Gauss map from a to b and from c to d cross: then the edges of the arcs make a face of the
		// Minkowski difference, whose normal is a separating axis to test.
		bool IsMinkowskiFace(const Math::Vector3& a, const Math::Vector3& b, const Math::Vector3& c, const Math::Vector3& d)
		{
			const Math::Vector3 bxa = Math::Cross(b, a);
			const Math::Vector3 dxc = Math::Cross(d, c);
			const float cba = Math::Dot(c, bxa);
			const float dba = Math::Dot(d, bxa);
			const float adc = Math::Dot(a, dxc);
			const float bdc = Math::Dot(b, dxc);
			return cba * dba < 0.0f && adc * bdc < 0.0f && cba * bdc > 0.0f;
		}

		struct EdgeQuery
		{
			float separation = -FLT_MAX;
			Math::Vector3 normal;	// From a towards b.
			uint32_t edgeA = 0;
			uint32_t edgeB = 0;
		};

		// The pair of edges along whose axis the polytopes overlap least, with `front` as QueryFaces.
		EdgeQuery QueryEdges(const Polytope& a, const Polytope& b, const Math::Vector3* front)
		{
			EdgeQuery best;
			for (uint32_t i = 0; i < a.edges.size(); i++)
			{
				const Polytope::Edge& edgeA = a.edges[i];
				const Math::Vector3& startA = a.vertices[edgeA.a];
				const Math::Vector3 alongA = a.vertices[edgeA.b] - startA;
				for (uint32_t j = 0; j < b.edges.size(); j++)
				{
					const Polytope::Edge& edgeB = b.edges[j];
					if (!IsMinkowskiFace(edgeA.normalA, edgeA.normalB, edgeB.normalA * -1.0f, edgeB.normalB * -1.0f))
					{
						continue;
					}
					const Math::Vector3& startB = b.vertices[edgeB.a];
					const Math::Vector3 alongB = b.vertices[edgeB.b] - startB;
					const Math::Vector3 cross = Math::Cross(alongA, alongB);
					const float length = Math::Length(cross);
					if (!(length >= c_minEdgeCrossLength * Math::Length(alongA) * Math::Length(alongB)))
					{
						continue;
					}
					// Out of a at its edge.
					Math::Vector3 normal = cross / length;
					normal = Math::Dot(normal, startA - a.center) < 0.0f ? normal * -1.0f : normal;
					if (front != nullptr && Math::Dot(normal, *front) > 0.0f)
					{
						continue;
					}
					const float separation = Math::Dot(normal, startB - startA);
					if (separation > best.separation)
					{
						best = { separation, normal, i, j };
					}
				}
			}
			return best;
		}

		// Clip for polygons of any size.
		void ClipPolygon(std::vector<Math::Vector3>& polygon, const Math::Vector3& normal, float offset, std::vector<Math::Vector3>& clipped)
		{
			clipped.clear();
			for (size_t i = 0; i < polygon.size(); i++)
			{
				const Math::Vector3& start = polygon[i];
				const Math::Vector3& end = polygon[(i + 1) % polygon.size()];
				const float startDistance = Math::Dot(start, normal) - offset;
				const float endDistance = Math::Dot(end, normal) - offset;
				if (startDistance <= 0.0f)
				{
					clipped.push_back(start);
				}
				if ((startDistance <= 0.0f) != (endDistance <= 0.0f))
				{
					clipped.push_back(Math::Lerp(start, end, startDistance / (startDistance - endDistance)));
				}
			}
			polygon.swap(clipped);
		}

		// As FaceContact: the face of `incident` that faces the reference face most, clipped by the sides of the reference face, and
		// of it the points within the margin and c_clipSkin of the plane of the reference face.
		void ClipFaces(const Polytope& reference, uint32_t referenceFace, const Polytope& incident, float margin, std::vector<ContactPoint>& points)
		{
			const Polytope::Face& face = reference.faces[referenceFace];
			uint32_t incidentFace = 0;
			for (uint32_t candidate = 1; candidate < incident.faces.size(); candidate++)
			{
				if (Math::Dot(incident.faces[candidate].normal, face.normal) < Math::Dot(incident.faces[incidentFace].normal, face.normal))
				{
					incidentFace = candidate;
				}
			}
			const Polytope::Face& other = incident.faces[incidentFace];
			std::vector<Math::Vector3> polygon;
			std::vector<Math::Vector3> clipped;
			for (uint32_t corner = 0; corner < other.count; corner++)
			{
				polygon.push_back(incident.vertices[incident.faceVertices[other.first + corner]]);
			}
			Math::Vector3 middle = { 0.0f, 0.0f, 0.0f };
			for (uint32_t corner = 0; corner < face.count; corner++)
			{
				middle = middle + reference.vertices[reference.faceVertices[face.first + corner]];
			}
			middle = middle / static_cast<float>(face.count);
			for (uint32_t corner = 0; corner < face.count && !polygon.empty(); corner++)
			{
				const Math::Vector3& from = reference.vertices[reference.faceVertices[face.first + corner]];
				const Math::Vector3& to = reference.vertices[reference.faceVertices[face.first + (corner + 1) % face.count]];
				const Math::Vector3 side = Outward(from, to, middle, face.normal);
				ClipPolygon(polygon, side, Math::Dot(side, from), clipped);
			}
			points.clear();
			for (const Math::Vector3& point : polygon)
			{
				const float separation = Math::Dot(point, face.normal) - face.offset;
				if (separation <= margin + c_clipSkin)
				{
					points.push_back({ point - face.normal * (separation * 0.5f), -separation });
				}
			}
		}

		// The points as one contact: all of them if they fit, otherwise four that span them: the deepest, the furthest from it, the
		// one that makes the largest triangle with those, and the one that adds the most area to that triangle.
		bool ToContact(const Math::Vector3& normal, const std::vector<ContactPoint>& points, ContactManifold& contact)
		{
			contact.normal = normal;
			contact.pointCount = 0;
			if (points.size() <= static_cast<size_t>(c_maxContactPoints))
			{
				for (const ContactPoint& point : points)
				{
					contact.points[contact.pointCount++] = point;
				}
				return contact.pointCount > 0;
			}
			// Twice the area of the triangle, positive where it turns counterclockwise around the normal.
			const auto area = [&](size_t a, size_t b, size_t c)
			{
				return Math::Dot(Math::Cross(points[b].position - points[a].position, points[c].position - points[a].position), normal);
			};
			const auto best = [&](auto&& score)
			{
				size_t chosen = 0;
				for (size_t i = 1; i < points.size(); i++)
				{
					chosen = score(i) > score(chosen) ? i : chosen;
				}
				return chosen;
			};
			const size_t first = best([&](size_t i) { return points[i].depth; });
			const size_t second = best([&](size_t i)
				{
					const Math::Vector3 offset = points[i].position - points[first].position;
					return Math::Dot(offset, offset);
				});
			const size_t third = best([&](size_t i) { return std::abs(area(first, second, i)); });
			// How far outside the triangle the point lies, by the area that it adds beyond its furthest edge.
			const float turn = area(first, second, third) < 0.0f ? -1.0f : 1.0f;
			const auto outside = [&](size_t i)
			{
				return std::max({ -turn * area(first, second, i), -turn * area(second, third, i), -turn * area(third, first, i) });
			};
			const size_t fourth = best(outside);
			for (const size_t i : { first, second, third })
			{
				contact.points[contact.pointCount++] = points[i];
			}
			if (outside(fourth) > 0.0f)
			{
				contact.points[contact.pointCount++] = points[fourth];
			}
			static_assert(c_reducedContactPoints == 4, "the deepest, the furthest, the widest triangle and the most area added");
			return true;
		}

		// The closest points of the segments from p1 to q1 and from p2 to q2, both longer than 0 (Ericson, "Real-Time Collision
		// Detection", 5.1.9).
		void ClosestOnSegments(const Math::Vector3& p1, const Math::Vector3& q1, const Math::Vector3& p2, const Math::Vector3& q2,
			Math::Vector3& onFirst, Math::Vector3& onSecond)
		{
			const Math::Vector3 d1 = q1 - p1;
			const Math::Vector3 d2 = q2 - p2;
			const Math::Vector3 r = p1 - p2;
			const float a = Math::Dot(d1, d1);
			const float e = Math::Dot(d2, d2);
			const float f = Math::Dot(d2, r);
			const float c = Math::Dot(d1, r);
			const float b = Math::Dot(d1, d2);
			const float denominator = a * e - b * b;
			float s = denominator > 0.0f ? std::clamp((b * f - c * e) / denominator, 0.0f, 1.0f) : 0.0f;
			float t = (b * s + f) / e;
			if (t < 0.0f)
			{
				t = 0.0f;
				s = std::clamp(-c / a, 0.0f, 1.0f);
			}
			else if (t > 1.0f)
			{
				t = 1.0f;
				s = std::clamp((b - c) / a, 0.0f, 1.0f);
			}
			onFirst = p1 + d1 * s;
			onSecond = p2 + d2 * t;
		}

		void EdgeContactOf(const Polytope& a, const Polytope& b, const EdgeQuery& query, ContactManifold& contact)
		{
			const Polytope::Edge& edgeA = a.edges[query.edgeA];
			const Polytope::Edge& edgeB = b.edges[query.edgeB];
			Math::Vector3 onA;
			Math::Vector3 onB;
			ClosestOnSegments(a.vertices[edgeA.a], a.vertices[edgeA.b], b.vertices[edgeB.a], b.vertices[edgeB.b], onA, onB);
			contact.normal = query.normal;
			contact.points[0] = { Midpoint(onA, onB), -query.separation };
			contact.pointCount = 1;
		}

		// Two boxes, a box and a convex hull or two convex hulls, within the margin.
		bool PolytopePolytope(const Shape& a, const Shape& b, float margin, ContactManifold& contact)
		{
			Polytope first;
			Polytope second;
			MakePolytope(a, first);
			MakePolytope(b, second);
			const FaceQuery faceA = QueryFaces(first, second, nullptr);
			if (faceA.separation > margin)
			{
				return false;
			}
			const FaceQuery faceB = QueryFaces(second, first, nullptr);
			if (faceB.separation > margin)
			{
				return false;
			}
			const EdgeQuery edges = QueryEdges(first, second, nullptr);
			if (edges.separation > margin)
			{
				return false;
			}
			if (edges.separation > c_edgeAxisTolerance * std::max(faceA.separation, faceB.separation) + c_absoluteAxisTolerance)
			{
				EdgeContactOf(first, second, edges, contact);
				return true;
			}
			std::vector<ContactPoint> points;
			if (faceB.separation > c_faceAxisTolerance * faceA.separation + c_absoluteAxisTolerance)
			{
				ClipFaces(second, faceB.face, first, margin, points);
				return ToContact(second.faces[faceB.face].normal * -1.0f, points, contact);
			}
			ClipFaces(first, faceA.face, second, margin, points);
			return ToContact(first.faces[faceA.face].normal, points, contact);
		}

		// The normal points from the convex hull to the sphere, as BoxSphere.
		bool HullSphere(const Shape& hull, const Shape& sphere, float margin, ContactManifold& contact)
		{
			Math::Vector3 normal;
			Math::Vector3 onHull;
			Math::Vector3 onCenter;
			const float distance = CoreDistance(hull, sphere, normal, onHull, onCenter);
			if (distance > sphere.radius + margin)
			{
				return false;
			}
			if (distance > 0.0f)
			{
				contact.normal = normal;
				contact.points[0] = { Midpoint(onHull, sphere.center - normal * sphere.radius), sphere.radius - distance };
			}
			else
			{
				// The center is inside the hull, or so near its surface that the closest point is rounding: leave through the nearest face.
				const MeshMap map = GetMeshMap(hull);
				float toFace = FLT_MAX;
				for (const ConvexHull::Face& face : hull.hull->faces)
				{
					Math::Vector3 faceNormal;
					float offset;
					FacePlane(map, *hull.hull, face, faceNormal, offset);
					const float inside = offset - Math::Dot(faceNormal, sphere.center);
					if (inside < toFace)
					{
						toFace = inside;
						contact.normal = faceNormal;
					}
				}
				contact.points[0] = { Midpoint(sphere.center + contact.normal * toFace, sphere.center - contact.normal * sphere.radius),
					toFace + sphere.radius };
			}
			contact.pointCount = 1;
			return true;
		}

		// Whether the triangle pushes a shape that touches it at the point along `push`, the unit direction from the triangle to the
		// shape. It pushes along its normal anywhere, and at an edge or a corner also along the directions that only that edge or
		// corner can push in: out over an open edge, and between its normal and the one of the neighbor at a convex edge. Where a
		// neighbor covers the edge, flat or bending towards the front, only the faces push, which keeps shapes that slide over a
		// smooth surface from catching on the edges between its triangles.
		bool CanPush(const WorldTriangle& triangle, const Math::Vector3& point, const Math::Vector3& push)
		{
			if (Math::Dot(push, triangle.normal) >= c_faceNormalCosine)
			{
				return true;
			}
			int nearCount = 0;
			int nearEdge = 0;
			for (int edge = 0; edge < 3; edge++)
			{
				if (Math::Dot(point - triangle.corners[edge], triangle.outward[edge]) > -c_featureTolerance)
				{
					if (triangle.edges[edge] == EdgeKind::Inner)
					{
						return false;
					}
					nearCount++;
					nearEdge = edge;
				}
			}
			if (nearCount != 1)
			{
				// Inside the face, which pushes only along its normal, or at a corner between edges that no neighbor covers.
				return nearCount > 1;
			}
			if (Math::Dot(push, triangle.outward[nearEdge]) < -c_pushTolerance)
			{
				return false;
			}
			return triangle.edges[nearEdge] != EdgeKind::Convex || Math::Dot(push, triangle.neighborOutward[nearEdge]) >= -c_pushTolerance;
		}

		// The normal points from the sphere to the triangle.
		bool SphereTriangle(const Shape& sphere, const WorldTriangle& triangle, float margin, ContactManifold& contact)
		{
			const float height = Math::Dot(triangle.normal, sphere.center - triangle.corners[0]);
			if (height < 0.0f)
			{
				return false;
			}
			int kept;
			Weights weights;
			Math::Vector3 closest = sphere.center + ClosestOnTriangle(triangle.corners[0] - sphere.center, triangle.corners[1] - sphere.center,
				triangle.corners[2] - sphere.center, kept, weights);
			const Math::Vector3 toCenter = sphere.center - closest;
			float distance = Math::Length(toCenter);
			if (distance > sphere.radius + margin)
			{
				return false;
			}
			Math::Vector3 push = distance > 0.0f ? toCenter / distance : triangle.normal;
			if (!CanPush(triangle, closest, push))
			{
				// The face pushes instead, where the center lies over it; elsewhere a neighbor does.
				closest = sphere.center - triangle.normal * height;
				for (int edge = 0; edge < 3; edge++)
				{
					if (Math::Dot(closest - triangle.corners[edge], triangle.outward[edge]) > c_featureTolerance)
					{
						return false;
					}
				}
				distance = height;
				push = triangle.normal;
			}
			contact.normal = push * -1.0f;
			contact.points[0] = { Midpoint(closest, sphere.center - push * sphere.radius), sphere.radius - distance };
			contact.pointCount = 1;
			return true;
		}

		const ContactPoint& Deepest(const ContactManifold& contact)
		{
			int deepest = 0;
			for (int i = 1; i < contact.pointCount; i++)
			{
				deepest = contact.points[i].depth > contact.points[deepest].depth ? i : deepest;
			}
			return contact.points[deepest];
		}

		// The normal points from the box or the convex hull to the triangle.
		bool PolytopeTriangle(const Shape& shape, const Shape& triangleShape, const WorldTriangle& triangle, float margin, ContactManifold& contact)
		{
			if (Math::Dot(triangle.normal, shape.center - triangle.corners[0]) < 0.0f)
			{
				return false;
			}
			// The axes below are only those along which the front pushes, which cannot tell that the shapes are apart.
			Math::Vector3 normal;
			Math::Vector3 onShape;
			Math::Vector3 onTriangle;
			if (CoreDistance(shape, triangleShape, normal, onShape, onTriangle) > margin)
			{
				return false;
			}
			Polytope polytope;
			Polytope front;
			MakePolytope(shape, polytope);
			MakePolytope(triangle, front);
			const FaceQuery faceA = QueryFaces(polytope, front, &triangle.normal);
			const FaceQuery faceB = QueryFaces(front, polytope, nullptr);
			const EdgeQuery edges = QueryEdges(polytope, front, &triangle.normal);
			if (std::max({ faceA.separation, faceB.separation, edges.separation }) > margin)
			{
				return false;
			}
			std::vector<ContactPoint> points;
			if (edges.separation > c_edgeAxisTolerance * std::max(faceA.separation, faceB.separation) + c_absoluteAxisTolerance)
			{
				EdgeContactOf(polytope, front, edges, contact);
				if (CanPush(triangle, contact.points[0].position, edges.normal * -1.0f))
				{
					return true;
				}
			}
			else if (faceA.separation > c_faceAxisTolerance * faceB.separation + c_absoluteAxisTolerance)
			{
				ClipFaces(polytope, faceA.face, front, margin, points);
				if (ToContact(polytope.faces[faceA.face].normal, points, contact) && CanPush(triangle, Deepest(contact).position, contact.normal * -1.0f))
				{
					return true;
				}
			}
			// The front of the triangle pushes along its normal.
			ClipFaces(front, 0, polytope, margin, points);
			return ToContact(triangle.normal * -1.0f, points, contact);
		}

		float FurthestCorner(const Spatial::Bounds& bounds, const Math::Vector3& point)
		{
			float furthest = 0.0f;
			for (int corner = 0; corner < 8; corner++)
			{
				const Math::Vector3 position = { corner & 1 ? bounds.max.x : bounds.min.x, corner & 2 ? bounds.max.y : bounds.min.y,
					corner & 4 ? bounds.max.z : bounds.min.z };
				furthest = std::max(furthest, Math::Length(position - point));
			}
			return furthest;
		}

		// Of a ray from a point inside or outside a closed mesh, in the space of the mesh: 1 if it crosses the triangle, either way
		// round, 0 if it misses it, and -1 if it passes so near an edge or starts so near the triangle that counting is not safe
		// (the ray-triangle test of Moeller and Trumbore, "Fast, Minimum Storage Ray/Triangle Intersection", 1997).
		int CrossTriangle(const TriangleMesh& mesh, uint32_t index, const Math::Vector3& origin, const Math::Vector3& direction)
		{
			// Of the barycentric coordinates and of the distance along the unit direction in the units of the mesh.
			constexpr float c_parityTolerance = 1e-6f;
			const std::array<uint32_t, 3>& corners = mesh.triangles[index].vertices;
			const Math::Vector3& a = mesh.vertices[corners[0]];
			const Math::Vector3 ab = mesh.vertices[corners[1]] - a;
			const Math::Vector3 ac = mesh.vertices[corners[2]] - a;
			const Math::Vector3 p = Math::Cross(direction, ac);
			const float determinant = Math::Dot(ab, p);
			if (std::abs(determinant) <= c_parityTolerance * Math::Length(ab) * Math::Length(ac))
			{
				return -1;	// Along the plane of the triangle.
			}
			const Math::Vector3 s = origin - a;
			const float u = Math::Dot(s, p) / determinant;
			const Math::Vector3 q = Math::Cross(s, ab);
			const float v = Math::Dot(direction, q) / determinant;
			const float t = Math::Dot(ac, q) / determinant;
			if (t < -c_parityTolerance || u < -c_parityTolerance || v < -c_parityTolerance || u + v > 1.0f + c_parityTolerance)
			{
				return 0;
			}
			const bool unsure = t <= c_parityTolerance || u <= c_parityTolerance || v <= c_parityTolerance || u + v >= 1.0f - c_parityTolerance;
			return unsure ? -1 : 1;
		}

		// Whether the point in the space of the closed mesh is inside it: a ray from it crosses the mesh an odd number of times. A ray
		// that grazes an edge cannot count, so another direction is tried.
		bool IsInside(const TriangleMesh& mesh, const Math::Vector3& point)
		{
			// Directions along no axis and no diagonal, which rays of meshes made of boxes and regular shapes rarely graze.
			constexpr Math::Vector3 c_directions[] = { { 0.5373f, 0.6828f, 0.4951f }, { -0.3612f, 0.8124f, -0.4577f }, { 0.7254f, -0.1906f, -0.6614f } };
			std::vector<uint32_t> found;
			int crossings = 0;
			for (const Math::Vector3& direction : c_directions)
			{
				FindTrianglesAlongRay(mesh, point, direction, FLT_MAX, found);
				crossings = 0;
				bool unsure = false;
				for (const uint32_t index : found)
				{
					const int crossing = CrossTriangle(mesh, index, point, direction);
					unsure = unsure || crossing < 0;
					crossings += crossing > 0 ? 1 : 0;
				}
				if (!unsure)
				{
					break;
				}
			}
			// shortcut: a point whose rays all graze edges counts the crossings of the last ray, which can be off by one; add
			// directions if closed triggers report points near their edges wrongly.
			return crossings % 2 == 1;
		}

		// The first time of the triangles of the triangle mesh b that a starts in front of.
		std::optional<float> MeshTimeOfImpact(const Sweep& a, const Sweep& b, float seconds, float slop)
		{
			const Sweep endA = Advance(a, seconds);
			const Sweep endB = Advance(b, seconds);
			const float angleA = Math::Length(a.angularVelocity) * seconds;
			const float angleB = Math::Length(b.angularVelocity) * seconds;
			Spatial::Bounds swept = Union(GetBounds(a.shape), GetBounds(endA.shape));
			const float meshReach = std::max(FurthestCorner(swept, b.shape.center), FurthestCorner(swept, endB.shape.center));
			// shortcut: for a mesh that turns while it moves, widens by the arc of the turn but not by how the turn bends the path of
			// the move in the space of the mesh; widen by the move times the angle too if fast bodies pass through such meshes.
			swept = Widen(swept, Reach(a.shape) * std::min(angleA * angleA / c_arcDivisor, 1.0f) +
				meshReach * std::min(angleB * angleB / c_arcDivisor, 1.0f) + c_meshQueryMargin);
			std::vector<uint32_t> found;
			FindTriangles(*b.shape.triangleMesh, Union(ToMeshBounds(GetMeshMap(b.shape), swept), ToMeshBounds(GetMeshMap(endB.shape), swept)), found);
			std::optional<float> first;
			for (const uint32_t index : found)
			{
				Sweep triangle = b;
				triangle.shape = TriangleOf(b.shape, index);
				WorldTriangle world;
				if (!MakeWorldTriangle(triangle.shape, false, world) || Math::Dot(world.normal, a.shape.center - world.corners[0]) < 0.0f)
				{
					continue;
				}
				const std::optional<float> time = TimeOfImpact(a, triangle, first ? *first : seconds, slop);
				if (time && (!first || *time < *first))
				{
					first = time;
				}
			}
			return first;
		}
	}

	// Ericson, "Real-Time Collision Detection", 5.3.2 (sphere) and 5.3.3 (slabs of a box), and the slabs of the faces of a convex
	// hull (Cyrus and Beck, "Generalized Two- and Three-Dimensional Clipping", 1978). A capsule is entered through its round side
	// between the ends of its segment or through one of the spheres at the ends, whichever comes first. A triangle mesh is hit at
	// the nearest triangle of the leaves of its tree that the ray crosses.
	bool CastRay(const Shape& shape, const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance, RayHit& hit)
	{
		if (shape.type == ShapeType::TriangleMesh)
		{
			const MeshMap map = GetMeshMap(shape);
			std::vector<uint32_t> found;
			FindTrianglesAlongRay(*shape.triangleMesh, ToMesh(map, origin), DirectionToMesh(map, direction), maxDistance, found);
			bool any = false;
			for (const uint32_t index : found)
			{
				RayHit triangleHit;
				if (CastRay(TriangleOf(shape, index), origin, direction, any ? hit.distance : maxDistance, triangleHit))
				{
					hit = triangleHit;
					any = true;
				}
			}
			return any;
		}
		if (shape.type == ShapeType::Triangle)
		{
			WorldTriangle triangle;
			if (!MakeWorldTriangle(shape, false, triangle))
			{
				return false;
			}
			const float speed = Math::Dot(direction, triangle.normal);
			if (!(speed < 0.0f))
			{
				return false;	// From behind or along the plane.
			}
			const float distance = Math::Dot(triangle.corners[0] - origin, triangle.normal) / speed;
			if (distance < 0.0f || distance > maxDistance)
			{
				return false;
			}
			const Math::Vector3 point = origin + direction * distance;
			for (int edge = 0; edge < 3; edge++)
			{
				if (Math::Dot(point - triangle.corners[edge], triangle.outward[edge]) > c_rayEdgeTolerance)
				{
					return false;
				}
			}
			hit = { distance, triangle.normal };
			return true;
		}
		if (shape.type == ShapeType::ConvexHull)
		{
			const MeshMap map = GetMeshMap(shape);
			float entry = -FLT_MAX;
			float exit = FLT_MAX;
			for (const ConvexHull::Face& face : shape.hull->faces)
			{
				Math::Vector3 normal;
				float offset;
				FacePlane(map, *shape.hull, face, normal, offset);
				const float outside = Math::Dot(normal, origin) - offset;
				const float speed = Math::Dot(normal, direction);
				if (speed == 0.0f)
				{
					if (outside > 0.0f)
					{
						return false;	// Parallel to the plane and outside it.
					}
					continue;
				}
				const float time = -outside / speed;
				if (speed < 0.0f && time > entry)
				{
					entry = time;
					hit.normal = normal;
				}
				exit = speed > 0.0f ? std::min(exit, time) : exit;
			}
			// From inside, every plane is entered behind the origin.
			if (entry > exit || entry < 0.0f || entry > maxDistance)
			{
				return false;
			}
			hit.distance = entry;
			return true;
		}
		const Math::Vector3 offset = origin - shape.center;
		if (shape.type == ShapeType::Capsule)
		{
			const Math::Vector3& axis = shape.axes[1];
			const float along = Math::Dot(offset, axis);
			const Math::Vector3 fromSegment = offset - axis * std::clamp(along, -shape.halfHeight, shape.halfHeight);
			const float radiusSquared = shape.radius * shape.radius;
			if (Math::Dot(fromSegment, fromSegment) < radiusSquared)
			{
				return false;
			}

			// The side: the ray and the offset across the axis meet the circle of the radius, from outside the infinite cylinder.
			bool found = false;
			const Math::Vector3 across = offset - axis * along;
			const float speedAlong = Math::Dot(direction, axis);
			const Math::Vector3 directionAcross = direction - axis * speedAlong;
			const float speedSquared = Math::Dot(directionAcross, directionAcross);
			if (speedSquared > 0.0f && Math::Dot(across, across) >= radiusSquared)
			{
				// From where the ray passes nearest to the axis, which keeps its precision when the origin is far away.
				const float nearestTime = -Math::Dot(across, directionAcross) / speedSquared;
				const Math::Vector3 nearest = across + directionAcross * nearestTime;
				const float inside = radiusSquared - Math::Dot(nearest, nearest);
				const float time = nearestTime - std::sqrt(std::max(inside, 0.0f) / speedSquared);
				if (inside >= 0.0f && time >= 0.0f && time <= maxDistance && std::abs(along + speedAlong * time) <= shape.halfHeight)
				{
					hit = { time, Math::Normalize(across + directionAcross * time) };
					maxDistance = time;
					found = true;
				}
			}
			for (const float end : { -shape.halfHeight, shape.halfHeight })
			{
				Shape sphere = shape;
				sphere.type = ShapeType::Sphere;
				sphere.center = shape.center + axis * end;
				RayHit endHit;
				if (CastRay(sphere, origin, direction, maxDistance, endHit))
				{
					hit = endHit;
					maxDistance = endHit.distance;
					found = true;
				}
			}
			return found;
		}
		if (shape.type == ShapeType::Sphere)
		{
			const float along = Math::Dot(offset, direction);
			if (Math::Dot(offset, offset) < shape.radius * shape.radius || along > 0.0f)
			{
				return false;	// Inside, or outside and pointing away.
			}
			// From the part of the offset across the ray, which keeps its precision when the origin is far away.
			const Math::Vector3 across = offset - direction * along;
			const float discriminant = shape.radius * shape.radius - Math::Dot(across, across);
			if (discriminant < 0.0f)
			{
				return false;
			}
			hit.distance = -along - std::sqrt(discriminant);
			if (hit.distance > maxDistance)
			{
				return false;
			}
			hit.normal = Math::Normalize(offset + direction * hit.distance);
			return true;
		}

		float entry = -FLT_MAX;
		float exit = FLT_MAX;
		int entryAxis = -1;
		for (int axis = 0; axis < 3; axis++)
		{
			const float start = Math::Dot(offset, shape.axes[axis]);
			const float speed = Math::Dot(direction, shape.axes[axis]);
			const float half = shape.halfExtents[axis];
			if (speed == 0.0f)
			{
				if (std::abs(start) > half)
				{
					return false;	// Parallel to the slab and outside it.
				}
				continue;
			}
			float slabEntry = (-half - start) / speed;
			float slabExit = (half - start) / speed;
			if (slabEntry > slabExit)
			{
				std::swap(slabEntry, slabExit);
			}
			if (slabEntry > entry)
			{
				entry = slabEntry;
				entryAxis = axis;
			}
			exit = std::min(exit, slabExit);
		}
		// From inside, every slab is entered behind the origin.
		if (entry > exit || entry < 0.0f || entry > maxDistance)
		{
			return false;
		}
		assert(entryAxis >= 0 && "a unit direction crosses the slab of some axis");
		hit.distance = entry;
		hit.normal = shape.axes[entryAxis] * (Math::Dot(direction, shape.axes[entryAxis]) > 0.0f ? -1.0f : 1.0f);
		return true;
	}

	MeshMap GetMeshMap(const Shape& shape)
	{
		MeshMap map;
		map.origin = shape.center + AlongAxes(shape, shape.meshOffset);
		for (int column = 0; column < 3; column++)
		{
			map.columns[column] = AlongAxes(shape, shape.meshAxes[column]);
		}
		map.determinant = Math::Dot(map.columns[0], Math::Cross(map.columns[1], map.columns[2]));
		return map;
	}

	std::array<Math::Vector3, 3> GetWorldTriangle(const MeshMap& map, const TriangleMesh& mesh, uint32_t triangle)
	{
		const std::array<uint32_t, 3>& vertices = mesh.triangles[triangle].vertices;
		const bool mirrored = map.determinant < 0.0f;
		std::array<Math::Vector3, 3> corners;
		for (int corner = 0; corner < 3; corner++)
		{
			corners[corner] = ToWorld(map, mesh.vertices[vertices[mirrored ? c_mirroredCorners[corner] : corner]]);
		}
		return corners;
	}

	bool Collide(const Shape& a, const Shape& b, ContactManifold& contact)
	{
		return Collide(a, b, 0.0f, contact);
	}

	bool Collide(const Shape& a, const Shape& b, float margin, ContactManifold& contact)
	{
		if (a.type == ShapeType::TriangleMesh || b.type == ShapeType::TriangleMesh)
		{
			throw std::invalid_argument("Collide does not take a triangle mesh; CollideMesh does.");
		}
		if (a.type == ShapeType::Capsule)
		{
			return Collide(SphereOfCapsule(a, b), b, margin, contact);
		}
		if (b.type == ShapeType::Capsule)
		{
			return Collide(a, SphereOfCapsule(b, a), margin, contact);
		}
		if (a.type == ShapeType::Triangle)
		{
			if (b.type == ShapeType::Triangle || !Collide(b, a, margin, contact))
			{
				return false;
			}
			contact.normal = contact.normal * -1.0f;
			return true;
		}
		if (b.type == ShapeType::Triangle)
		{
			WorldTriangle triangle;
			if (!MakeWorldTriangle(b, true, triangle))
			{
				return false;
			}
			return a.type == ShapeType::Sphere ? SphereTriangle(a, triangle, margin, contact) : PolytopeTriangle(a, b, triangle, margin, contact);
		}
		if (a.type == ShapeType::ConvexHull || b.type == ShapeType::ConvexHull)
		{
			if (a.type == ShapeType::Sphere)
			{
				if (!HullSphere(b, a, margin, contact))
				{
					return false;
				}
				contact.normal = contact.normal * -1.0f;
				return true;
			}
			return b.type == ShapeType::Sphere ? HullSphere(a, b, margin, contact) : PolytopePolytope(a, b, margin, contact);
		}
		if (a.type == ShapeType::Box && b.type == ShapeType::Box)
		{
			return BoxBox(a, b, contact);
		}
		if (a.type == ShapeType::Sphere && b.type == ShapeType::Sphere)
		{
			return SphereSphere(a, b, contact);
		}
		if (a.type == ShapeType::Box)
		{
			return BoxSphere(a, b, contact);
		}
		if (!BoxSphere(b, a, contact))
		{
			return false;
		}
		contact.normal = contact.normal * -1.0f;
		return true;
	}

	void CollideMesh(const Shape& shape, const Shape& mesh, float margin, std::vector<ContactManifold>& contacts)
	{
		if (shape.type == ShapeType::TriangleMesh)
		{
			throw std::invalid_argument("Two triangle meshes do not collide.");
		}
		contacts.clear();
		const MeshMap map = GetMeshMap(mesh);
		std::vector<uint32_t> found;
		FindTriangles(*mesh.triangleMesh, ToMeshBounds(map, Widen(GetBounds(shape), margin + c_meshQueryMargin)), found);
		struct Group
		{
			Math::Vector3 normal;
			std::vector<ContactPoint> points;
		};
		std::vector<Group> groups;
		for (const uint32_t index : found)
		{
			ContactManifold contact;
			if (!Collide(shape, TriangleOf(mesh, index), margin, contact))
			{
				continue;
			}
			auto group = std::ranges::find_if(groups, [&](const Group& candidate)
				{
					return Math::Dot(candidate.normal, contact.normal) >= c_sameNormalCosine;
				});
			if (group == groups.end())
			{
				groups.push_back({ contact.normal, {} });
				group = groups.end() - 1;
			}
			for (int i = 0; i < contact.pointCount; i++)
			{
				const ContactPoint& point = contact.points[i];
				const bool same = std::ranges::any_of(group->points, [&](const ContactPoint& kept)
					{
						const Math::Vector3 offset = kept.position - point.position;
						return Math::Dot(offset, offset) < c_samePointDistance * c_samePointDistance;
					});
				if (!same)
				{
					group->points.push_back(point);
				}
			}
		}
		for (const Group& group : groups)
		{
			ContactManifold contact;
			if (ToContact(group.normal, group.points, contact))
			{
				contacts.push_back(contact);
			}
		}
	}

	// A shape overlaps a triangle mesh where it reaches a triangle, from either side; the solid shape also reaches a triangle that
	// lies inside it. Otherwise a shape is inside a closed mesh if its center is.
	bool Overlap(const Shape& a, const Shape& b)
	{
		if (a.type == ShapeType::TriangleMesh && b.type == ShapeType::TriangleMesh)
		{
			return false;
		}
		if (a.type == ShapeType::TriangleMesh)
		{
			return Overlap(b, a);
		}
		if (b.type != ShapeType::TriangleMesh)
		{
			return Distance(a, b) == 0.0f;
		}
		const MeshMap map = GetMeshMap(b);
		std::vector<uint32_t> found;
		FindTriangles(*b.triangleMesh, ToMeshBounds(map, Widen(GetBounds(a), c_meshQueryMargin)), found);
		for (const uint32_t index : found)
		{
			Math::Vector3 normal;
			Math::Vector3 onA;
			Math::Vector3 onTriangle;
			if (CoreDistance(a, TriangleOf(b, index), normal, onA, onTriangle) <= Rounding(a))
			{
				return true;
			}
		}
		return b.triangleMesh->closed && IsInside(*b.triangleMesh, ToMesh(map, a.center));
	}

	float Distance(const Shape& a, const Shape& b)
	{
		if (a.type == ShapeType::TriangleMesh && b.type == ShapeType::TriangleMesh)
		{
			throw std::invalid_argument("Distance does not take two triangle meshes.");
		}
		if (a.type == ShapeType::TriangleMesh)
		{
			return Distance(b, a);
		}
		if (b.type == ShapeType::TriangleMesh)
		{
			// shortcut: measures every triangle; walk the tree nearest first if distances to large meshes are asked for often.
			float nearest = FLT_MAX;
			for (uint32_t index = 0; index < b.triangleMesh->triangles.size() && nearest > 0.0f; index++)
			{
				nearest = std::min(nearest, Distance(a, TriangleOf(b, index)));
			}
			return nearest;
		}
		Math::Vector3 normal;
		Math::Vector3 onA;
		Math::Vector3 onB;
		return std::max(CoreDistance(a, b, normal, onA, onB) - Rounding(a) - Rounding(b), 0.0f);
	}

	// Conservative advancement as in TimeOfImpact, of the moving shape alone and without turning, on the exact shapes. It aims
	// half the tolerance beyond the stop, so that a head-on approach does not land on it, where two boxes would touch.
	bool CastShape(const Shape& shape, const Shape& target, const Math::Vector3& direction, float maxDistance, float skin, CastHit& hit)
	{
		if (shape.type == ShapeType::TriangleMesh)
		{
			throw std::invalid_argument("CastShape does not move a triangle mesh.");
		}
		if (target.type == ShapeType::TriangleMesh)
		{
			const Spatial::Bounds start = GetBounds(shape);
			// Beyond the furthest corner of the mesh the sweep meets nothing, which keeps the swept bounds finite.
			const float reachable = std::min(maxDistance, FurthestCorner(GetBounds(target), shape.center) + Math::Length(start.max - start.min));
			Shape moved = shape;
			moved.center = shape.center + direction * reachable;
			std::vector<uint32_t> found;
			FindTriangles(*target.triangleMesh, ToMeshBounds(GetMeshMap(target), Widen(Union(start, GetBounds(moved)), skin + c_castTolerance +
				c_meshQueryMargin)), found);
			bool any = false;
			for (const uint32_t index : found)
			{
				CastHit triangleHit;
				if (CastShape(shape, TriangleOf(target, index), direction, any ? hit.distance : maxDistance, skin, triangleHit))
				{
					hit = triangleHit;
					any = true;
				}
			}
			return any;
		}
		if (target.type == ShapeType::Triangle)
		{
			WorldTriangle triangle;
			if (!MakeWorldTriangle(target, false, triangle) || Math::Dot(direction, triangle.normal) >= 0.0f ||
				Math::Dot(triangle.normal, shape.center - triangle.corners[0]) < 0.0f)
			{
				return false;
			}
		}
		const float touching = Rounding(shape) + Rounding(target);
		const float stop = touching + skin;
		const float aim = stop + 0.5f * c_castTolerance;
		Shape moved = shape;
		float distance = 0.0f;
		for (int iteration = 0; iteration < c_maxCastIterations; iteration++)
		{
			moved.center = shape.center + direction * distance;
			Math::Vector3 normal;
			Math::Vector3 onMoved;
			Math::Vector3 onTarget;
			const float gap = CoreDistance(moved, target, normal, onMoved, onTarget);
			if (iteration == 0 && (gap == 0.0f || gap < touching))
			{
				return false;
			}
			// The distance between convex shapes is convex along the motion, so it never shrinks faster than at the start, and not at
			// all if they do not approach along the line between their closest points.
			const float approach = Math::Dot(direction, normal);
			if (gap < stop + c_castTolerance)
			{
				if (iteration == 0 && approach <= c_minStartApproach)
				{
					return false;
				}
				hit = { distance, onTarget - normal * Rounding(target), normal * -1.0f };
				return true;
			}
			if (approach <= 0.0f)
			{
				return false;
			}
			distance += (gap - aim) / approach;
			if (!(distance <= maxDistance))
			{
				return false;
			}
		}
		// shortcut: a shape that grazes a curved target can take more steps than this to come within the tolerance and then misses
		// it, like TimeOfImpact; a controller pushes itself out of what it then overlaps. Raise the count if sweeps miss targets.
		return false;
	}

	Math::Quaternion Integrate(const Math::Quaternion& rotation, const Math::Vector3& angularVelocity, float seconds)
	{
		const float speedSquared = Math::Dot(angularVelocity, angularVelocity);
		if (speedSquared < FLT_MIN)
		{
			return rotation;
		}
		return Math::Normalize(rotation * Math::QuaternionFromAxisAngle(angularVelocity, std::sqrt(speedSquared) * seconds));
	}

	Sweep Advance(const Sweep& sweep, float seconds)
	{
		Sweep advanced = sweep;
		advanced.shape.center = sweep.shape.center + sweep.linearVelocity * seconds;
		advanced.rotation = Integrate(sweep.rotation, sweep.angularVelocity, seconds);
		const Math::Matrix4x4 rotationMatrix = Math::ToMatrix(advanced.rotation);
		for (int axis = 0; axis < 3; axis++)
		{
			advanced.shape.axes[axis] = { rotationMatrix.m[axis][0], rotationMatrix.m[axis][1], rotationMatrix.m[axis][2] };
		}
		return advanced;
	}

	// Conservative advancement (Mirtich, "Impulse-based Dynamic Simulation of Rigid Body Systems", 1996) on the distance of
	// the cores: no point of a core comes closer along the direction between the closest points faster than the linear velocities
	// along it plus the angular speeds times the reach of the cores, so a step of the distance beyond the target over that speed
	// never passes the first time at which the target is reached.
	std::optional<float> TimeOfImpact(const Sweep& a, const Sweep& b, float seconds, float slop)
	{
		if (a.shape.type == ShapeType::TriangleMesh && b.shape.type == ShapeType::TriangleMesh)
		{
			return std::nullopt;
		}
		if (a.shape.type == ShapeType::TriangleMesh)
		{
			return TimeOfImpact(b, a, seconds, slop);
		}
		if (b.shape.type == ShapeType::TriangleMesh)
		{
			return MeshTimeOfImpact(a, b, seconds, slop);
		}
		float radiusA;
		float radiusB;
		Sweep coreA = a;
		Sweep coreB = b;
		coreA.shape = Core(a.shape, slop, radiusA);
		coreB.shape = Core(b.shape, slop, radiusB);
		const float target = std::max(slop, radiusA + radiusB - c_impactDepthSlops * slop);
		const float tolerance = c_impactToleranceSlops * slop;
		const float turning = Math::Length(a.angularVelocity) * Reach(coreA.shape) + Math::Length(b.angularVelocity) * Reach(coreB.shape);

		float time = 0.0f;
		for (int iteration = 0; iteration < c_maxImpactIterations; iteration++)
		{
			Math::Vector3 normal;
			Math::Vector3 onA;
			Math::Vector3 onB;
			const float distance = CoreDistance(Advance(coreA, time).shape, Advance(coreB, time).shape, normal, onA, onB);
			if (distance < target + tolerance)
			{
				// Shapes that are that deep at the start are left to their contact.
				return iteration == 0 ? std::nullopt : std::optional<float>(time);
			}
			const float approach = Math::Dot(a.linearVelocity - b.linearVelocity, normal) + turning;
			if (approach <= 0.0f)
			{
				return std::nullopt;
			}
			time += (distance - target) / approach;
			if (time > seconds)
			{
				return std::nullopt;
			}
		}
		// shortcut: advancement takes many steps while the shapes turn fast and their closest points approach slowly, and gives up
		// here like Box2D's root finder, missing the impact; port Box2D's separating functions if fast turning bodies pass through.
		return std::nullopt;
	}

	Spatial::Bounds GetBounds(const Shape& shape)
	{
		if (shape.type == ShapeType::TriangleMesh)
		{
			return ToWorldBounds(GetMeshMap(shape), shape.triangleMesh->nodes[0].bounds);
		}
		if (shape.type == ShapeType::ConvexHull || shape.type == ShapeType::Triangle)
		{
			const MeshMap map = GetMeshMap(shape);
			Spatial::Bounds bounds = {};
			const size_t count = shape.type == ShapeType::Triangle ? shape.corners.size() : shape.hull->vertices.size();
			for (size_t i = 0; i < count; i++)
			{
				const Math::Vector3 point = shape.type == ShapeType::Triangle ? shape.center + AlongAxes(shape, shape.corners[i]) :
					ToWorld(map, shape.hull->vertices[i]);
				bounds = i == 0 ? Spatial::Bounds{ point, point } : Union(bounds, point);
			}
			return bounds;
		}
		Math::Vector3 extent = { shape.radius, shape.radius, shape.radius };
		if (shape.type == ShapeType::Capsule)
		{
			const Math::Vector3& axis = shape.axes[1];
			extent = extent + Math::Vector3{ std::abs(axis.x), std::abs(axis.y), std::abs(axis.z) } * shape.halfHeight;
		}
		else if (shape.type == ShapeType::Box)
		{
			extent = { 0.0f, 0.0f, 0.0f };
			for (int axis = 0; axis < 3; axis++)
			{
				const Math::Vector3& direction = shape.axes[axis];
				extent = extent + Math::Vector3{ std::abs(direction.x), std::abs(direction.y), std::abs(direction.z) } * shape.halfExtents[axis];
			}
		}
		return { shape.center - extent, shape.center + extent };
	}

	float GetMeshReach(const Shape& shape)
	{
		float reach = 0.0f;
		if (shape.type == ShapeType::Triangle)
		{
			for (const Math::Vector3& corner : shape.corners)
			{
				reach = std::max(reach, Math::Length(corner));
			}
		}
		else if (shape.type == ShapeType::ConvexHull)
		{
			const MeshMap map = GetMeshMap(shape);
			for (const Math::Vector3& vertex : shape.hull->vertices)
			{
				reach = std::max(reach, Math::Length(ToWorld(map, vertex) - shape.center));
			}
		}
		else if (shape.type == ShapeType::TriangleMesh)
		{
			reach = FurthestCorner(GetBounds(shape), shape.center);
		}
		return reach;
	}

	bool HasFaceFacingUp(const Shape& shape, const Math::Vector3& point, float tolerance, float minUp)
	{
		if (shape.type == ShapeType::ConvexHull)
		{
			Polytope polytope;
			MakePolytope(shape, polytope);
			for (const Polytope::Face& face : polytope.faces)
			{
				if (face.normal.y < minUp || std::abs(Math::Dot(face.normal, point) - face.offset) > tolerance)
				{
					continue;
				}
				Math::Vector3 middle = { 0.0f, 0.0f, 0.0f };
				for (uint32_t corner = 0; corner < face.count; corner++)
				{
					middle = middle + polytope.vertices[polytope.faceVertices[face.first + corner]];
				}
				middle = middle / static_cast<float>(face.count);
				bool inside = true;
				for (uint32_t corner = 0; corner < face.count && inside; corner++)
				{
					const Math::Vector3& from = polytope.vertices[polytope.faceVertices[face.first + corner]];
					const Math::Vector3& to = polytope.vertices[polytope.faceVertices[face.first + (corner + 1) % face.count]];
					inside = Math::Dot(point - from, Outward(from, to, middle, face.normal)) <= tolerance;
				}
				if (inside)
				{
					return true;
				}
			}
			return false;
		}
		if (shape.type != ShapeType::TriangleMesh)
		{
			return false;
		}
		std::vector<uint32_t> found;
		FindTriangles(*shape.triangleMesh, ToMeshBounds(GetMeshMap(shape), Widen(Spatial::Bounds{ point, point }, tolerance + c_meshQueryMargin)), found);
		for (const uint32_t index : found)
		{
			WorldTriangle triangle;
			if (!MakeWorldTriangle(TriangleOf(shape, index), false, triangle) || triangle.normal.y < minUp ||
				std::abs(Math::Dot(triangle.normal, point - triangle.corners[0])) > tolerance)
			{
				continue;
			}
			bool inside = true;
			for (int edge = 0; edge < 3; edge++)
			{
				inside = inside && Math::Dot(point - triangle.corners[edge], triangle.outward[edge]) <= tolerance;
			}
			if (inside)
			{
				return true;
			}
		}
		return false;
	}
}
