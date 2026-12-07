#include "Collision.h"

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>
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
	}

	// Ericson, "Real-Time Collision Detection", 5.3.2 (sphere) and 5.3.3 (slabs of a box).
	bool CastRay(const Shape& shape, const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance, RayHit& hit)
	{
		const Math::Vector3 offset = origin - shape.center;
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
}
