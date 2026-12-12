#include "Collision.h"

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <optional>
#include <utility>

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

		// The radius that grows the core of the shape into it: a box is its own core.
		float Rounding(const Shape& shape)
		{
			return shape.type == ShapeType::Box ? 0.0f : shape.radius;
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
				radius = shape.radius;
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
			if (core.type != ShapeType::Box)
			{
				return core.type == ShapeType::Capsule ? core.halfHeight : 0.0f;
			}
			const std::array<float, 3>& half = core.halfExtents;
			return std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
		}

		// The distance from the point to the surface of the shape, negative inside it.
		float SignedDistance(const Shape& shape, const Math::Vector3& point)
		{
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
	}

	// Ericson, "Real-Time Collision Detection", 5.3.2 (sphere) and 5.3.3 (slabs of a box). A capsule is entered through its round
	// side between the ends of its segment or through one of the spheres at the ends, whichever comes first.
	bool CastRay(const Shape& shape, const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance, RayHit& hit)
	{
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

	bool Collide(const Shape& a, const Shape& b, ContactManifold& contact)
	{
		if (a.type == ShapeType::Capsule)
		{
			return Collide(SphereOfCapsule(a, b), b, contact);
		}
		if (b.type == ShapeType::Capsule)
		{
			return Collide(a, SphereOfCapsule(b, a), contact);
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

	float Distance(const Shape& a, const Shape& b)
	{
		Math::Vector3 normal;
		Math::Vector3 onA;
		Math::Vector3 onB;
		return std::max(CoreDistance(a, b, normal, onA, onB) - Rounding(a) - Rounding(b), 0.0f);
	}

	// Conservative advancement as in TimeOfImpact, of the moving shape alone and without turning, on the exact shapes. It aims
	// half the tolerance beyond the stop, so that a head-on approach does not land on it, where two boxes would touch.
	bool CastShape(const Shape& shape, const Shape& target, const Math::Vector3& direction, float maxDistance, float skin, CastHit& hit)
	{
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
}
