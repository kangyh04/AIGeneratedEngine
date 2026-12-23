#include "PhysicsModule.h"

#include "BroadPhase.h"
#include "CharacterController.h"
#include "Collider.h"
#include "Collision.h"
#include "ContactListener.h"
#include "Rigidbody.h"

#include "..\Math\Quaternion.h"
#include "..\Meshes\MeshFile.h"
#include "..\Scene\AssetPath.h"
#include "..\Scene\MeshInstances.h"
#include "..\Scene\World.h"
#include "..\Scene\WorldSnapshot.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Physics
{
	namespace
	{
		// Sequential impulses with warm starting (Catto, "Iterative Dynamics with Temporal Coherence", 2005, and "Fast and Simple
		// Physics using Sequential Impulses", GDC 2006). The overlap is removed with split impulses, which move the bodies without
		// changing their velocities, so that correcting it adds no energy (Catto, "Modeling and Solving Constraints", GDC 2009).
		constexpr int c_velocityIterations = 10;

		// Each step removes this part of the overlap beyond c_allowedOverlap. The slack keeps resting contacts touching from one step to
		// the next, which warm starting needs (Box2D-Lite's k_biasFactor and k_allowedPenetration).
		constexpr float c_overlapCorrectionRate = 0.2f;
		constexpr float c_allowedOverlap = 0.01f;	// Meters.

		// Slower contacts do not bounce, so that resting bodies do not jitter (Box2D's b2_velocityThreshold).
		constexpr float c_restitutionThreshold = 1.0f;	// Meters per second.

		// A contact point this close to one of the previous step, relative to either body, starts with its impulses.
		constexpr float c_contactMatchDistance = 0.05f;	// Meters.

		// How far the squared length of a transform rotation can be from 1. Math::ToMatrix and Math::Rotate allow the same.
		constexpr float c_unitRotationTolerance = 1e-3f;

		// How far the squared length of a ray direction can be from 1, far above the rounding of Math::Normalize.
		constexpr float c_unitDirectionTolerance = 1e-3f;

		// The bounds of a shape reach this far beyond it, so that their rounding never drops a pair that Collide finds touching or a
		// collider that a query hits.
		// shortcut: a fixed length covers the rounding only within a few kilometers of the origin; scale it with the coordinates if
		// worlds grow larger.
		constexpr float c_boundsMargin = 1e-3f;	// Meters.

		// A pair of a continuous body solves at most this many impacts in a step and then passes on (Box2D's b2_maxSubSteps).
		constexpr int c_maxImpactsPerPair = 8;

		// An impact removes this part of the overlap beyond c_allowedOverlap in the rest of the step (Box2D's b2_toiBaumgarte).
		constexpr float c_impactCorrectionRate = 0.75f;

		// An impact of shapes without rounding, convex hulls and triangles, leaves them c_allowedOverlap apart (TimeOfImpact): its
		// contacts reach this many times that far, with negative depths that let the shapes close the gap in the rest of the step.
		constexpr float c_impactMarginOverlaps = 2.0f;

		// Impacts later than this in a step are left to the next one, whose contacts see them (Box2D's 10 * b2_epsilon of the step).
		constexpr float c_lastImpactSeconds = c_fixedStepSeconds * (1.0f - 10.0f * FLT_EPSILON);

		constexpr float c_noImpact = FLT_MAX;

		// A character controller slides along what it meets at most this many times in each part of a move, and pushes itself out
		// of at most this many overlaps before it moves.
		constexpr int c_maxSlideIterations = 4;
		constexpr int c_maxDepenetrationIterations = 4;
		// Shorter motions of a character controller are not swept.
		constexpr float c_minControllerMove = 1e-6f;	// Meters.
		// A point this close to the plane of a face of a box lies on that face.
		constexpr float c_faceTolerance = 1e-3f;	// Meters.
		constexpr float c_maxSlopeLimit = 90.0f;	// Degrees.
		constexpr float c_radiansPerDegree = std::numbers::pi_v<float> / 180.0f;

		constexpr uint32_t c_noPlatform = UINT32_MAX;
		constexpr uint32_t c_noPlace = UINT32_MAX;

		constexpr size_t c_pairValues = 2;	// The key and whether a trigger, of a pair in a snapshot.
		constexpr Math::Quaternion c_noRotation = { 0.0f, 0.0f, 0.0f, 1.0f };
		constexpr Math::Vector3 c_up = { 0.0f, 1.0f, 0.0f };

		// The values that ReadQueryInputs reads: the position, rotation and scale, whether the collider is a trigger, and the properties
		// of its shape, at most those of a CharacterController.
		constexpr size_t c_commonInputCount = 11;
		constexpr size_t c_maxShapeInputs = 6;
		constexpr size_t c_queryInputCount = c_commonInputCount + c_maxShapeInputs;

		struct Motion
		{
			Math::Vector3 linear;
			Math::Vector3 angular;
		};

		// What a game object gives the simulation: a Rigidbody, a collider or both.
		struct Body
		{
			Scene::GameObject* gameObject;
			uint32_t id;	// Ascends in the order bodies are added, which fixes the order of the contacts.
			Rigidbody* rigidbody = nullptr;
			Collider* collider = nullptr;
			ShapeType shapeType = ShapeType::Box;
			// Of a collider at the objects of the MeshInstances of its game object: the index of its object, and the number of objects
			// when the collider started. c_noPlace and 0 for a collider at its game object.
			uint32_t place = c_noPlace;
			uint32_t placeCount = 0;
			// In the broad phase while it has a collider that was enabled and whose game object was active in the last step or in a
			// query that tested it since. Queries update it.
			mutable int32_t proxy = c_noProxy;
			// What GetWorldShape read (ReadQueryInputs) when the proxy was last made to hold the shape of the collider; the swept bounds
			// that a step can give it since hold that shape too.
			mutable std::array<float, c_queryInputCount> queryInputs = {};

			// Of a kinematic body in the last step, which give its velocity.
			Math::Vector3 lastPosition = {};
			Math::Quaternion lastRotation = {};
			bool hasLast = false;

			// Of a character controller: the kinematic body that it stood on at the end of its last move, where that was then, and
			// where the move left the controller.
			uint32_t platformId = c_noPlatform;
			Math::Vector3 platformPosition = {};
			Math::Quaternion platformRotation = {};
			Math::Vector3 riderPosition = {};
		};

		bool IsController(const Body& body)
		{
			return body.collider != nullptr && body.shapeType == ShapeType::Capsule;
		}

		// A body whose Rigidbody is not enabled is a static collider.
		bool HasEnabledRigidbody(const Body& body)
		{
			return body.rigidbody != nullptr && body.rigidbody->enabled;
		}

		bool HasEnabledCollider(const Body& body)
		{
			return body.collider != nullptr && body.collider->enabled;
		}

		// A body that something moves, which triggers report (ContactListener.h).
		bool Moves(const Body& body)
		{
			return HasEnabledRigidbody(body) || IsController(body);
		}

		bool IsDynamic(const Body& body)
		{
			return HasEnabledRigidbody(body) && !body.rigidbody->kinematic;
		}

		// A body of an active game object during one step.
		struct StepBody
		{
			Body* body;
			Shape shape;			// Its center and axes are the position and the rotation of the body also without a collider.
			Math::Quaternion rotation;
			bool dynamic;
			bool collides;
			bool trigger;
			bool continuous;		// A dynamic body with a collider that is not a trigger and whose Rigidbody asks for impacts.
			bool upright;			// A dynamic body that turns only around the world y axis.
			int32_t layer;
			float inverseMass;
			std::array<float, 3> inverseInertia;	// Along the axes of the shape.
			float friction;
			float restitution;
			Motion velocity;
			Motion pseudoVelocity;	// Moves the body out of overlaps in this step and is then dropped.
			float sweepTime;		// Seconds into the step at which the body is where the shape is. It moves at both velocities around it.
			// Of a dynamic convex hull, whose shape is centered on its center of mass and turned to its principal axes: the center of
			// mass and the rotation to those axes in the scaled space of its game object.
			Math::Vector3 massCenter;
			Math::Quaternion massRotation;

			Math::Vector3 InverseInertiaTimes(const Math::Vector3& vector) const
			{
				if (upright)
				{
					const float inertia = shape.axes[0].y * shape.axes[0].y / inverseInertia[0] + shape.axes[1].y * shape.axes[1].y / inverseInertia[1] +
						shape.axes[2].y * shape.axes[2].y / inverseInertia[2];
					return { 0.0f, vector.y / inertia, 0.0f };
				}
				return shape.axes[0] * (inverseInertia[0] * Math::Dot(shape.axes[0], vector)) +
					shape.axes[1] * (inverseInertia[1] * Math::Dot(shape.axes[1], vector)) +
					shape.axes[2] * (inverseInertia[2] * Math::Dot(shape.axes[2], vector));
			}

			// In the coordinates of the shape axes, relative to the center.
			Math::Vector3 ToLocal(const Math::Vector3& point) const
			{
				const Math::Vector3 offset = point - shape.center;
				return { Math::Dot(offset, shape.axes[0]), Math::Dot(offset, shape.axes[1]), Math::Dot(offset, shape.axes[2]) };
			}
		};

		// One direction at one contact point, and the impulse along it in this step.
		struct Row
		{
			Math::Vector3 direction;
			Math::Vector3 crossA;	// The offset of the point from body a crossed with the direction.
			Math::Vector3 crossB;
			Math::Vector3 angularA;	// The inverse inertia of body a times crossA.
			Math::Vector3 angularB;
			float mass;				// The inverse of the effective mass along the direction.
			float impulse;

			Row(const StepBody& a, const StepBody& b, const Math::Vector3& point, const Math::Vector3& rowDirection, float startImpulse) :
				direction(rowDirection),
				crossA(Math::Cross(point - a.shape.center, rowDirection)),
				crossB(Math::Cross(point - b.shape.center, rowDirection)),
				angularA(a.InverseInertiaTimes(crossA)),
				angularB(b.InverseInertiaTimes(crossB)),
				mass(1.0f / (a.inverseMass + b.inverseMass + Math::Dot(crossA, angularA) + Math::Dot(crossB, angularB))),
				impulse(startImpulse)
			{
			}

			// How fast the point of b moves away from the point of a along the direction.
			float Velocity(const Motion& a, const Motion& b) const
			{
				return Math::Dot(b.linear - a.linear, direction) + Math::Dot(b.angular, crossB) - Math::Dot(a.angular, crossA);
			}

			// Pushes b along the direction and a against it.
			void Apply(Motion& a, float inverseMassA, Motion& b, float inverseMassB, float amount) const
			{
				a.linear = a.linear - direction * (amount * inverseMassA);
				a.angular = a.angular - angularA * amount;
				b.linear = b.linear + direction * (amount * inverseMassB);
				b.angular = b.angular + angularB * amount;
			}
		};

		struct Point
		{
			Row normal;
			Row tangent1;
			Row tangent2;
			float pseudoImpulse;
			float bounceVelocity;	// The normal velocity that restitution asks for.
			float pushVelocity;		// The normal pseudo velocity that removes the overlap beyond the slack in this step.
			Math::Vector3 localA;	// The point relative to each body, to find it again in the next step.
			Math::Vector3 localB;
		};

		// The contact of two step bodies.
		struct Manifold
		{
			uint32_t a;	// Indices of the step bodies, a before b.
			uint32_t b;
			uint64_t key;
			float friction;
			float restitution;
			size_t firstPoint;
			int pointCount;
		};

		// A point of the previous step and its impulses.
		struct KeptPoint
		{
			uint64_t key;	// Of its manifold. The kept points ascend by it.
			Math::Vector3 localA;
			Math::Vector3 localB;
			float normalImpulse;
			Math::Vector3 tangentImpulse;	// In world space, because the tangents of the next step can differ.
		};

		// Two step bodies whose colliders touch in a step, and that make events.
		struct Pair
		{
			uint64_t key;	// The ids of the bodies, as Manifold::key.
			bool trigger;
			uint32_t a;		// Indices of the step bodies, valid only in the step that found the pair.
			uint32_t b;
		};

		// Two step bodies, one of them continuous, whose bounds overlap while they move in a step.
		struct ImpactPair
		{
			uint64_t key;
			uint32_t a;		// Indices of the step bodies, a before b.
			uint32_t b;
			float time;		// Seconds into the step of the next impact, or c_noImpact.
			int impacts;	// Solved in this step.
		};

		enum class ContactEventType
		{
			CollisionEnter,
			CollisionExit,
			TriggerEnter,
			TriggerExit,
		};

		struct ContactEvent
		{
			ContactEventType type;
			Collider* a;
			Collider* b;
		};

		bool IsPositive(float value)
		{
			return value > 0.0f && value <= FLT_MAX;	// False for NaN and infinity.
		}

		bool IsFinite(const Math::Vector3& vector)
		{
			return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
		}

		// False for NaN and infinity too.
		bool IsUnit(const Math::Quaternion& rotation)
		{
			const float squaredLength = rotation.x * rotation.x + rotation.y * rotation.y + rotation.z * rotation.z + rotation.w * rotation.w;
			return std::abs(squaredLength - 1.0f) <= c_unitRotationTolerance;
		}

		[[noreturn]] void ThrowInvalid(const Scene::GameObject& gameObject, const std::string& what)
		{
			throw std::invalid_argument(std::format("The game object \"{}\" has {}.", gameObject.name, what));
		}

		bool IsLayer(int32_t layer)
		{
			return layer >= 0 && layer < c_layerCount;
		}

		bool HasLayer(uint32_t layerMask, int32_t layer)
		{
			return (layerMask >> layer & 1u) != 0;
		}

		// Rejects a collider of a type that physics does not know.
		ShapeType GetShapeType(const Collider& collider)
		{
			if (dynamic_cast<const BoxCollider*>(&collider) != nullptr)
			{
				return ShapeType::Box;
			}
			if (dynamic_cast<const SphereCollider*>(&collider) != nullptr)
			{
				return ShapeType::Sphere;
			}
			if (dynamic_cast<const CharacterController*>(&collider) != nullptr)
			{
				return ShapeType::Capsule;
			}
			if (const MeshCollider* const mesh = dynamic_cast<const MeshCollider*>(&collider))
			{
				return mesh->convex ? ShapeType::ConvexHull : ShapeType::TriangleMesh;
			}
			throw std::logic_error(std::format("The game object \"{}\" has a collider of the type {}, which physics does not know.",
				collider.GetGameObject().name, collider.GetType().name));
		}

		// The x, y and z axes that the unit rotation turns.
		std::array<Math::Vector3, 3> Axes(const Math::Quaternion& rotation)
		{
			const Math::Matrix4x4 rotationMatrix = Math::ToMatrix(rotation);
			std::array<Math::Vector3, 3> axes;
			for (int axis = 0; axis < 3; axis++)
			{
				axes[axis] = { rotationMatrix.m[axis][0], rotationMatrix.m[axis][1], rotationMatrix.m[axis][2] };
			}
			return axes;
		}

		Placement PlacementOf(const Scene::Transform& transform)
		{
			return { transform.position, transform.rotation, transform.scale };
		}

		// The transform of the object at the index after that of the game object, a root, as for a child game object. Throws for a scale
		// that is not the same along each axis, with which turned objects would slant.
		Placement PlaceObject(const Scene::GameObject& gameObject, const Scene::MeshInstances& instances, uint32_t object)
		{
			const Scene::Transform& transform = gameObject.transform;
			const Math::Vector3& scale = transform.scale;
			if (!(scale.x == scale.y && scale.y == scale.z))
			{
				ThrowInvalid(gameObject, std::format("a MeshInstances and a collider, and the scale ({}, {}, {}), which is not the same along "
					"each axis", scale.x, scale.y, scale.z));
			}
			return { transform.position + Math::Rotate(instances.positions[object] * scale.x, transform.rotation),
				instances.rotations[object] * transform.rotation, instances.scales[object] * scale.x };
		}

		[[noreturn]] void ThrowChangedObjects(const Scene::GameObject& gameObject, const Scene::MeshInstances* instances, uint32_t placeCount)
		{
			constexpr std::string_view c_readOnce = "Physics reads the objects only when the collider starts.";
			if (instances == nullptr)
			{
				throw std::logic_error(std::format("The game object \"{}\" has no MeshInstances, whose objects physics took when its collider "
					"started. {}", gameObject.name, c_readOnce));
			}
			throw std::logic_error(std::format("The MeshInstances of the game object \"{}\" has {} objects instead of the {} that physics took "
				"when its collider started. {}", gameObject.name, instances->GetCount(), placeCount, c_readOnce));
		}

		// Where the collider of the body is. `instances` is the MeshInstances of its game object.
		Placement PlacementOf(const Body& body, const Scene::MeshInstances* instances)
		{
			if (body.place == c_noPlace)
			{
				return PlacementOf(body.gameObject->transform);
			}
			if (instances == nullptr || instances->GetCount() != body.placeCount)
			{
				ThrowChangedObjects(*body.gameObject, instances, body.placeCount);
			}
			return PlaceObject(*body.gameObject, *instances, body.place);
		}

		Placement PlacementOf(const Body& body)
		{
			return PlacementOf(body, body.place == c_noPlace ? nullptr : body.gameObject->GetComponent<Scene::MeshInstances>());
		}

		// Finds the MeshInstances of the game objects of bodies, once for the bodies of a collider one after another, as in the order
		// of the bodies.
		class InstancesFinder
		{
		public:
			const Scene::MeshInstances* Find(const Body& body)
			{
				if (body.place == c_noPlace)
				{
					return nullptr;
				}
				if (body.collider != m_collider)
				{
					m_collider = body.collider;
					m_instances = body.gameObject->GetComponent<Scene::MeshInstances>();
				}
				return m_instances;
			}

		private:
			const Collider* m_collider = nullptr;
			const Scene::MeshInstances* m_instances = nullptr;
		};

		// Puts the center and the axes of the shape at the placement of a collider or of a Rigidbody of the game object.
		void ReadPlacement(const Scene::GameObject& gameObject, const Placement& placement, Shape& shape)
		{
			// A level file or code can hold any value; NaN would pass every separating axis and reach uninitialized contact data.
			if (!IsFinite(placement.position))
			{
				ThrowInvalid(gameObject, std::format("a Rigidbody or a collider at the position ({}, {}, {}), which is not finite",
					placement.position.x, placement.position.y, placement.position.z));
			}
			if (!IsUnit(placement.rotation))
			{
				ThrowInvalid(gameObject, std::format("a Rigidbody or a collider with the rotation ({}, {}, {}, {}), which is not of length 1",
					placement.rotation.x, placement.rotation.y, placement.rotation.z, placement.rotation.w));
			}
			shape.center = placement.position;
			shape.axes = Axes(placement.rotation);
		}

		// Upright and unscaled, whatever the transform (CharacterController.h). Checks the properties that only moves use as well,
		// so that a level with a controller that cannot move fails at its first step.
		void ReadCapsule(const CharacterController& controller, Shape& shape)
		{
			const Scene::GameObject& gameObject = controller.GetGameObject();
			if (!IsPositive(controller.radius))
			{
				ThrowInvalid(gameObject, std::format("a CharacterController whose radius {} is not more than 0", controller.radius));
			}
			if (!(controller.height >= 2.0f * controller.radius && controller.height <= FLT_MAX))
			{
				ThrowInvalid(gameObject, std::format("a CharacterController whose height {} is not finite and at least twice its radius {}",
					controller.height, controller.radius));
			}
			if (!(controller.slopeLimit > 0.0f && controller.slopeLimit < c_maxSlopeLimit))
			{
				ThrowInvalid(gameObject, std::format("a CharacterController whose slope limit {} is not more than 0 and less than {} degrees",
					controller.slopeLimit, c_maxSlopeLimit));
			}
			if (!(controller.stepOffset >= 0.0f && controller.stepOffset <= controller.height))
			{
				ThrowInvalid(gameObject, std::format("a CharacterController whose step offset {} is not from 0 to its height {}",
					controller.stepOffset, controller.height));
			}
			if (!IsPositive(controller.skinWidth))
			{
				ThrowInvalid(gameObject, std::format("a CharacterController whose skin width {} is not more than 0", controller.skinWidth));
			}
			if (!(controller.pushSpeed >= 0.0f && controller.pushSpeed <= FLT_MAX))
			{
				ThrowInvalid(gameObject, std::format("a CharacterController whose push speed {} is not 0 or more", controller.pushSpeed));
			}
			if (controller.trigger)
			{
				ThrowInvalid(gameObject, "a CharacterController that is a trigger, which it cannot be");
			}
			shape.axes = Axes(c_noRotation);
			shape.radius = controller.radius;
			shape.halfHeight = 0.5f * controller.height - controller.radius;
		}

		// The faces of the hull cut into triangles from their first corners, counterclockwise seen from outside as the faces.
		std::vector<std::array<uint32_t, 3>> FaceTriangles(const ConvexHull& hull)
		{
			std::vector<std::array<uint32_t, 3>> triangles;
			for (const ConvexHull::Face& face : hull.faces)
			{
				const uint32_t* const corners = hull.faceVertices.data() + face.firstVertex;
				for (uint32_t corner = 2; corner < face.vertexCount; corner++)
				{
					triangles.push_back({ corners[0], corners[corner - 1], corners[corner] });
				}
			}
			return triangles;
		}

		[[noreturn]] void ThrowOpenTrigger(const Scene::GameObject& gameObject, const std::string& path)
		{
			ThrowInvalid(gameObject, std::format("a MeshCollider that is a trigger and not convex, whose mesh \"{}\" is not closed; a triangle "
				"trigger needs a closed mesh, each edge of which two triangles share, one each way round", path));
		}

		// The mesh that Start loaded for the collider, scaled by the scale of its placement along each axis.
		void ReadMesh(const MeshCollider& collider, const Math::Vector3& scale, Shape& shape)
		{
			const Scene::GameObject& gameObject = collider.GetGameObject();
			const CollisionMesh* const mesh = collider.GetCollisionMesh();
			if (mesh == nullptr)
			{
				throw std::logic_error(std::format("The MeshCollider of the game object \"{}\" has not started.", gameObject.name));
			}
			if (mesh->path != collider.mesh || mesh->convex != collider.convex)
			{
				throw std::logic_error(std::format("The MeshCollider of the game object \"{}\" changed its mesh from \"{}\" ({}) to \"{}\" ({}) "
					"after it started. Physics reads the mesh only when the collider starts.", gameObject.name, mesh->path,
					mesh->convex ? "convex" : "triangles", collider.mesh, collider.convex ? "convex" : "triangles"));
			}
			if (!IsFinite(scale) || scale.x == 0.0f || scale.y == 0.0f || scale.z == 0.0f)
			{
				ThrowInvalid(gameObject, std::format("a MeshCollider and the scale ({}, {}, {}), which is not finite or 0 on an axis", scale.x,
					scale.y, scale.z));
			}
			if (!mesh->convex && collider.trigger && !mesh->triangles.closed)
			{
				ThrowOpenTrigger(gameObject, mesh->path);
			}
			shape.hull = mesh->convex ? &mesh->hull : nullptr;
			shape.triangleMesh = mesh->convex ? nullptr : &mesh->triangles;
			shape.meshAxes = { Math::Vector3{ scale.x, 0.0f, 0.0f }, Math::Vector3{ 0.0f, scale.y, 0.0f }, Math::Vector3{ 0.0f, 0.0f, scale.z } };
			shape.meshOffset = { 0.0f, 0.0f, 0.0f };
		}

		// The size of the collider of the type times the scale of its placement.
		void ReadShape(const Collider& collider, ShapeType type, const Math::Vector3& scale, Shape& shape)
		{
			const Scene::GameObject& gameObject = collider.GetGameObject();
			shape.type = type;

			const Math::Vector3 absoluteScale = { std::abs(scale.x), std::abs(scale.y), std::abs(scale.z) };
			if (type == ShapeType::Box)
			{
				const Math::Vector3& size = static_cast<const BoxCollider&>(collider).size;
				shape.halfExtents = { 0.5f * size.x * absoluteScale.x, 0.5f * size.y * absoluteScale.y, 0.5f * size.z * absoluteScale.z };
				if (!IsPositive(shape.halfExtents[0]) || !IsPositive(shape.halfExtents[1]) || !IsPositive(shape.halfExtents[2]))
				{
					ThrowInvalid(gameObject, std::format("a BoxCollider whose size ({}, {}, {}) times the scale is not more than 0 on each axis",
						size.x, size.y, size.z));
				}
			}
			else if (type == ShapeType::Capsule)
			{
				ReadCapsule(static_cast<const CharacterController&>(collider), shape);
			}
			else if (type == ShapeType::ConvexHull || type == ShapeType::TriangleMesh)
			{
				ReadMesh(static_cast<const MeshCollider&>(collider), scale, shape);
			}
			else
			{
				const float radius = static_cast<const SphereCollider&>(collider).radius;
				shape.radius = radius * std::max({ absoluteScale.x, absoluteScale.y, absoluteScale.z });
				if (!IsPositive(shape.radius))
				{
					ThrowInvalid(gameObject, std::format("a SphereCollider whose radius {} times the scale is not more than 0", radius));
				}
			}
		}

		// The axis-aligned box around the shape, widened by c_boundsMargin.
		Spatial::Bounds ShapeBounds(const Shape& shape)
		{
			if (shape.type == ShapeType::ConvexHull || shape.type == ShapeType::TriangleMesh)
			{
				const Spatial::Bounds bounds = GetBounds(shape);
				const Math::Vector3 margin = { c_boundsMargin, c_boundsMargin, c_boundsMargin };
				return { bounds.min - margin, bounds.max + margin };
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
			extent = extent + Math::Vector3{ c_boundsMargin, c_boundsMargin, c_boundsMargin };
			return { shape.center - extent, shape.center + extent };
		}

		// What GetWorldShape reads of the collider of the body at its placement, apart from the path of a mesh, which ReadMesh compares
		// with the mesh that it loaded: while these stay, so do the shape, its bounds and whether physics can use it.
		std::array<float, c_queryInputCount> ReadQueryInputs(const Body& body, const Placement& placement)
		{
			const Collider& collider = *body.collider;
			std::array<float, c_queryInputCount> inputs = { placement.position.x, placement.position.y, placement.position.z,
				placement.rotation.x, placement.rotation.y, placement.rotation.z, placement.rotation.w, placement.scale.x, placement.scale.y,
				placement.scale.z, collider.trigger ? 1.0f : 0.0f };
			const auto properties = [&](std::initializer_list<float> values)
			{
				assert(values.size() <= c_maxShapeInputs && "the properties fit");
				std::ranges::copy(values, inputs.begin() + c_commonInputCount);
			};
			switch (body.shapeType)
			{
			case ShapeType::Box:
			{
				const Math::Vector3& size = static_cast<const BoxCollider&>(collider).size;
				properties({ size.x, size.y, size.z });
				break;
			}
			case ShapeType::Sphere:
				properties({ static_cast<const SphereCollider&>(collider).radius });
				break;
			case ShapeType::Capsule:
			{
				const CharacterController& controller = static_cast<const CharacterController&>(collider);
				properties({ controller.radius, controller.height, controller.slopeLimit, controller.stepOffset, controller.skinWidth,
					controller.pushSpeed });
				break;
			}
			default:
				properties({ static_cast<const MeshCollider&>(collider).convex ? 1.0f : 0.0f });
				break;
			}
			return inputs;
		}

		// Two unit vectors that make a right-handed basis with the unit normal.
		void Tangents(const Math::Vector3& normal, Math::Vector3& tangent1, Math::Vector3& tangent2)
		{
			// 0.57735 is 1 / sqrt(3): some element of a unit vector reaches it, so the cross product below is never short.
			constexpr float c_minElement = 0.57735f;
			tangent1 = Math::Normalize(std::abs(normal.x) >= c_minElement ? Math::Vector3{ normal.y, -normal.x, 0.0f } :
				Math::Vector3{ 0.0f, normal.z, -normal.y });
			tangent2 = Math::Cross(normal, tangent1);
		}

		// The angular velocity that turns from one rotation to the other in the time, the shorter way.
		Math::Vector3 AngularVelocity(const Math::Quaternion& from, const Math::Quaternion& to, float seconds)
		{
			const Math::Quaternion turn = Math::Conjugate(from) * to;
			const float sign = turn.w < 0.0f ? -1.0f : 1.0f;
			const Math::Vector3 axis = Math::Vector3{ turn.x, turn.y, turn.z } * sign;
			const float sine = Math::Length(axis);	// Of half the angle.
			if (sine == 0.0f)
			{
				return { 0.0f, 0.0f, 0.0f };
			}
			const float angle = 2.0f * std::atan2(sine, turn.w * sign);
			return axis * (angle / (sine * seconds));
		}

		class ImpulsePhysics : public PhysicsModule
		{
		public:
			ImpulsePhysics(BroadPhaseKind broadPhase, const std::filesystem::path& assetRoot) :
				m_broadPhase(CreateBroadPhase(broadPhase)),
				m_assetRoot(assetRoot),
				m_stats{ broadPhase, 0, 0.0f }
			{
				m_layerMasks.fill(c_allLayers);
			}

			PhysicsStats GetStats() const override
			{
				return m_stats;
			}

			void SetGravity(const Math::Vector3& gravity) override
			{
				m_gravity = gravity;
			}

			void SetLayersCollide(int32_t layerA, int32_t layerB, bool collide) override
			{
				for (const int32_t layer : { layerA, layerB })
				{
					if (!IsLayer(layer))
					{
						throw std::invalid_argument(std::format("There is no layer {}. The layers are 0 to {}.", layer, c_layerCount - 1));
					}
				}
				const uint32_t bitA = 1u << layerA;
				const uint32_t bitB = 1u << layerB;
				m_layerMasks[layerA] = collide ? m_layerMasks[layerA] | bitB : m_layerMasks[layerA] & ~bitB;
				m_layerMasks[layerB] = collide ? m_layerMasks[layerB] | bitA : m_layerMasks[layerB] & ~bitA;
			}

			void Simulate(float deltaSeconds) override
			{
				assert(deltaSeconds >= 0.0f && "the time of a frame cannot be negative");
				m_events.clear();
				m_unsimulatedSeconds += deltaSeconds;
				const auto start = std::chrono::steady_clock::now();
				int steps = 0;
				for (; steps < c_maxStepsPerFrame && m_unsimulatedSeconds >= c_fixedStepSeconds; steps++)
				{
					Step();
					m_unsimulatedSeconds -= c_fixedStepSeconds;
				}
				m_stats.steps = static_cast<uint32_t>(steps);
				m_stats.stepMilliseconds = m_stepsTimed ?
					std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count() : 0.0f;
				// Drops the whole steps that the cap left and keeps the part of a step.
				m_unsimulatedSeconds = std::fmod(m_unsimulatedSeconds, c_fixedStepSeconds);
				SendEvents();
			}

			std::optional<RaycastHit> Raycast(const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance,
				uint32_t layerMask) const override
			{
				CheckStart("ray", origin);
				CheckPath("ray", direction, maxDistance);
				UpdateQueryBounds(layerMask, nullptr, QueryBodies::All);
				m_broadPhase->FindAlong({ origin, origin }, direction, maxDistance, m_queryIds);
				std::optional<RaycastHit> nearest;
				for (const uint32_t id : m_queryIds)
				{
					const Body& body = BodyWithId(id);
					if (!IsQueried(body, layerMask, nullptr))
					{
						continue;
					}
					const Shape shape = GetWorldShape(*body.collider, PlacementOf(body));
					RayHit hit;
					// Each hit shortens the ray, so the last hit is the nearest; of two equally near, the body added later.
					if (CastRay(shape, origin, direction, nearest ? nearest->distance : maxDistance, hit))
					{
						nearest = RaycastHit{ body.collider, origin + direction * hit.distance, hit.normal, hit.distance };
					}
				}
				return nearest;
			}

			std::optional<SweepHit> SweepSphere(const Math::Vector3& center, float radius, const Math::Vector3& direction, float maxDistance,
				uint32_t layerMask, const Collider* ignored) const override
			{
				CheckStart("sweep", center);
				CheckRadius("sweep", radius);
				CheckPath("sweep", direction, maxDistance);
				UpdateQueryBounds(layerMask, ignored, QueryBodies::All);
				return FindNearestHit(SphereShape(center, radius), direction, maxDistance, 0.0f, layerMask, ignored, nullptr);
			}

			std::optional<SweepHit> SweepCapsule(const Math::Vector3& pointA, const Math::Vector3& pointB, float radius,
				const Math::Vector3& direction, float maxDistance, uint32_t layerMask, const Collider* ignored) const override
			{
				CheckStart("sweep", pointA);
				CheckStart("sweep", pointB);
				CheckRadius("sweep", radius);
				CheckPath("sweep", direction, maxDistance);
				UpdateQueryBounds(layerMask, ignored, QueryBodies::All);
				return FindNearestHit(CapsuleShape(pointA, pointB, radius), direction, maxDistance, 0.0f, layerMask, ignored, nullptr);
			}

			std::optional<SweepHit> SweepBox(const Math::Vector3& center, const Math::Vector3& halfExtents, const Math::Quaternion& rotation,
				const Math::Vector3& direction, float maxDistance, uint32_t layerMask, const Collider* ignored) const override
			{
				CheckStart("sweep", center);
				CheckBox("sweep", halfExtents, rotation);
				CheckPath("sweep", direction, maxDistance);
				UpdateQueryBounds(layerMask, ignored, QueryBodies::All);
				return FindNearestHit(BoxShape(center, halfExtents, rotation), direction, maxDistance, 0.0f, layerMask, ignored, nullptr);
			}

			void OverlapSphere(const Math::Vector3& center, float radius, uint32_t layerMask, std::vector<Collider*>& colliders) const override
			{
				CheckOverlapPoint("center", center);
				CheckRadius("overlap", radius);
				FindOverlaps(SphereShape(center, radius), layerMask, colliders);
			}

			void OverlapBox(const Math::Vector3& center, const Math::Vector3& halfExtents, const Math::Quaternion& rotation,
				uint32_t layerMask, std::vector<Collider*>& colliders) const override
			{
				CheckOverlapPoint("center", center);
				CheckBox("overlap", halfExtents, rotation);
				FindOverlaps(BoxShape(center, halfExtents, rotation), layerMask, colliders);
			}

			void OverlapCapsule(const Math::Vector3& pointA, const Math::Vector3& pointB, float radius, uint32_t layerMask,
				std::vector<Collider*>& colliders) const override
			{
				CheckOverlapPoint("point", pointA);
				CheckOverlapPoint("point", pointB);
				CheckRadius("overlap", radius);
				FindOverlaps(CapsuleShape(pointA, pointB, radius), layerMask, colliders);
			}

			// All that the next steps read besides the components and the transforms: the bodies in their order with their ids, the
			// time not simulated yet, the pairs and the impulses of the last step, the gravity and the layers. The broad phase starts
			// over on load, which changes no result (BroadPhaseKind); the stats and the loaded meshes are not state.
			void SaveState(Json::Object& modules, const Scene::StateWriter& writer) const override
			{
				Json::Array bodies;
				for (const Body& body : m_bodies)
				{
					Json::Object entry;
					entry.push_back({ "id", body.id });
					entry.push_back({ "rigidbody", writer.Reference(body.rigidbody) });
					entry.push_back({ "collider", writer.Reference(body.collider) });
					if (body.place != c_noPlace)
					{
						entry.push_back({ "place", body.place });
					}
					entry.push_back({ "hasLast", body.hasLast });
					entry.push_back({ "lastPosition", writer.Write(body.lastPosition) });
					entry.push_back({ "lastRotation", writer.Write(body.lastRotation) });
					entry.push_back({ "platformId", body.platformId != c_noPlatform ? Json::Value(body.platformId) : Json::Value() });
					entry.push_back({ "platformPosition", writer.Write(body.platformPosition) });
					entry.push_back({ "platformRotation", writer.Write(body.platformRotation) });
					entry.push_back({ "riderPosition", writer.Write(body.riderPosition) });
					bodies.push_back(std::move(entry));
				}
				Json::Array pairs;
				for (const Pair& pair : m_pairs)
				{
					pairs.push_back(Json::Array{ pair.key, pair.trigger });
				}
				Json::Array keptPoints;
				for (const KeptPoint& point : m_keptPoints)
				{
					Json::Object entry;
					entry.push_back({ "key", point.key });
					entry.push_back({ "localA", writer.Write(point.localA) });
					entry.push_back({ "localB", writer.Write(point.localB) });
					entry.push_back({ "normalImpulse", point.normalImpulse });
					entry.push_back({ "tangentImpulse", writer.Write(point.tangentImpulse) });
					keptPoints.push_back(std::move(entry));
				}
				Json::Object state;
				state.push_back({ "nextBodyId", m_nextBodyId });
				state.push_back({ "unsimulatedSeconds", m_unsimulatedSeconds });
				state.push_back({ "gravity", writer.Write(m_gravity) });
				state.push_back({ "layerMasks", Json::Array(m_layerMasks.begin(), m_layerMasks.end()) });
				state.push_back({ "bodies", std::move(bodies) });
				state.push_back({ "pairs", std::move(pairs) });
				state.push_back({ "keptPoints", std::move(keptPoints) });
				modules.push_back({ std::string(c_stateName), std::move(state) });
			}

			std::function<void()> LoadState(const Json::Object& modules, const Scene::StateReader& moduleReader) override
			{
				const auto loaded = std::make_shared<LoadedState>();
				loaded->layerMasks.fill(c_allLayers);
				if (const Json::Value* const value = Scene::StateReader::Find(modules, c_stateName))
				{
					ReadState(moduleReader.Object(*value, c_stateName), moduleReader.At(c_stateName), *loaded);
				}
				CheckBodies(loaded->bodies, moduleReader);

				// The meshes that Start loaded, loaded again so that a file that changed is read as it is now.
				for (const Body& body : loaded->bodies)
				{
					if (MeshCollider* const collider = dynamic_cast<MeshCollider*>(body.collider))
					{
						std::shared_ptr<const CollisionMesh> mesh = LoadCollisionMesh(*collider);
						if (!mesh->convex && collider->trigger && !mesh->triangles.closed)
						{
							ThrowOpenTrigger(collider->GetGameObject(), mesh->path);
						}
						loaded->meshes.emplace_back(collider, std::move(mesh));
					}
				}

				return [this, loaded]
					{
						assert(m_bodies.empty() && "the colliders and rigidbodies of the levels that a load replaces are removed first");
						m_broadPhase = CreateBroadPhase(m_stats.broadPhase);
						m_bodies = std::move(loaded->bodies);
						m_nextBodyId = loaded->nextBodyId;
						m_layerMasks = loaded->layerMasks;
						m_gravity = loaded->gravity;
						m_unsimulatedSeconds = loaded->unsimulatedSeconds;
						m_pairs = std::move(loaded->pairs);
						m_keptPoints = std::move(loaded->keptPoints);
						m_events.clear();
						for (auto& [collider, mesh] : loaded->meshes)
						{
							SetCollisionMesh(*collider, std::move(mesh));
						}
					};
			}

		private:
			static constexpr std::string_view c_stateName = "physics";

			// What LoadState read, until it is put in place.
			struct LoadedState
			{
				std::vector<Body> bodies;
				uint32_t nextBodyId = 0;
				std::array<uint32_t, c_layerCount> layerMasks;
				Math::Vector3 gravity = c_defaultGravity;
				float unsimulatedSeconds = 0.0f;
				std::vector<Pair> pairs;
				std::vector<KeptPoint> keptPoints;
				std::vector<std::pair<MeshCollider*, std::shared_ptr<const CollisionMesh>>> meshes;
			};

			static void ReadState(const Json::Object& state, const Scene::StateReader& reader, LoadedState& loaded)
			{
				loaded.nextBodyId = reader.GetNumber<uint32_t>(state, "nextBodyId");
				loaded.unsimulatedSeconds = reader.GetNumber<float>(state, "unsimulatedSeconds");
				if (!(loaded.unsimulatedSeconds >= 0.0f && loaded.unsimulatedSeconds < c_fixedStepSeconds))
				{
					reader.Fail(std::format("\"unsimulatedSeconds\" is {} instead of from 0 to below a step", loaded.unsimulatedSeconds));
				}
				loaded.gravity = reader.GetVector3(state, "gravity");
				const Json::Array& layerMasks = reader.Array(reader.Get(state, "layerMasks"), c_layerCount, "layerMasks");
				for (size_t i = 0; i < layerMasks.size(); i++)
				{
					loaded.layerMasks[i] = reader.Number<uint32_t>(layerMasks[i], "layerMasks");
				}

				const Json::Array& bodies = reader.GetArray(state, "bodies");
				for (size_t i = 0; i < bodies.size(); i++)
				{
					const Scene::StateReader at = reader.At(std::format("bodies[{}]", i));
					const Json::Object& entry = at.Object(bodies[i], "body");
					Body body = { .gameObject = nullptr, .id = at.GetNumber<uint32_t>(entry, "id") };
					body.rigidbody = at.GetReference<Rigidbody>(entry, "rigidbody");
					body.collider = at.GetReference<Collider>(entry, "collider");
					body.hasLast = at.GetBool(entry, "hasLast");
					body.lastPosition = at.GetVector3(entry, "lastPosition");
					body.lastRotation = at.GetQuaternion(entry, "lastRotation");
					const Json::Value& platformId = at.Get(entry, "platformId");
					body.platformId = platformId.IsNull() ? c_noPlatform : at.Number<uint32_t>(platformId, "platformId");
					body.platformPosition = at.GetVector3(entry, "platformPosition");
					body.platformRotation = at.GetQuaternion(entry, "platformRotation");
					body.riderPosition = at.GetVector3(entry, "riderPosition");
					// Components of types that this program lacks are null.
					if (body.rigidbody == nullptr && body.collider == nullptr)
					{
						continue;
					}
					if ((!loaded.bodies.empty() && body.id <= loaded.bodies.back().id) || body.id >= loaded.nextBodyId)
					{
						at.Fail(std::format("the id {} does not ascend in the bodies below \"nextBodyId\"", body.id));
					}
					body.gameObject = body.rigidbody != nullptr ? &body.rigidbody->GetGameObject() : &body.collider->GetGameObject();
					if (body.rigidbody != nullptr && body.collider != nullptr && &body.collider->GetGameObject() != body.gameObject)
					{
						at.Fail("the rigidbody and the collider are on different game objects");
					}
					// The collider of a game object with a MeshInstances is at one of its objects, as AddCollider put it.
					const Scene::MeshInstances* const instances = body.gameObject->GetComponent<Scene::MeshInstances>();
					const Json::Value* const place = Scene::StateReader::Find(entry, "place");
					if ((instances != nullptr) != (place != nullptr) || (instances != nullptr && (body.collider == nullptr || body.rigidbody != nullptr)))
					{
						at.Fail("the body has a place without a collider of a game object with a MeshInstances, or such a collider without a place");
					}
					if (instances != nullptr)
					{
						body.place = at.Number<uint32_t>(*place, "place");
						body.placeCount = instances->GetCount();
						if (body.place >= body.placeCount)
						{
							at.Fail(std::format("the place {} is not of one of the {} objects of the MeshInstances", body.place, body.placeCount));
						}
					}
					if (body.collider != nullptr)
					{
						body.shapeType = GetShapeType(*body.collider);
					}
					if (IsController(body) && body.rigidbody != nullptr)
					{
						at.Fail("a CharacterController has a Rigidbody");
					}
					loaded.bodies.push_back(body);
				}

				const Json::Array& pairs = reader.GetArray(state, "pairs");
				for (size_t i = 0; i < pairs.size(); i++)
				{
					const std::string what = std::format("pairs[{}]", i);
					const Json::Array& pair = reader.Array(pairs[i], c_pairValues, what);
					const uint64_t key = reader.Number<uint64_t>(pair[0], what);
					if ((!loaded.pairs.empty() && key <= loaded.pairs.back().key) || !HasCollider(loaded.bodies, static_cast<uint32_t>(key >> 32)) ||
						!HasCollider(loaded.bodies, static_cast<uint32_t>(key)))
					{
						reader.Fail(std::format("\"{}\" does not ascend or is not of two bodies with colliders", what));
					}
					loaded.pairs.push_back({ key, reader.Bool(pair[1], what), 0, 0 });
				}

				const Json::Array& keptPoints = reader.GetArray(state, "keptPoints");
				for (size_t i = 0; i < keptPoints.size(); i++)
				{
					const Scene::StateReader at = reader.At(std::format("keptPoints[{}]", i));
					const Json::Object& entry = at.Object(keptPoints[i], "point");
					const KeptPoint point = { at.GetNumber<uint64_t>(entry, "key"), at.GetVector3(entry, "localA"), at.GetVector3(entry, "localB"),
						at.GetNumber<float>(entry, "normalImpulse"), at.GetVector3(entry, "tangentImpulse") };
					if (!loaded.keptPoints.empty() && point.key < loaded.keptPoints.back().key)
					{
						at.Fail("the keys of the points do not ascend");
					}
					loaded.keptPoints.push_back(point);
				}
			}

			static bool HasCollider(const std::vector<Body>& bodies, uint32_t id)
			{
				const auto found = std::ranges::lower_bound(bodies, id, {}, &Body::id);
				return found != bodies.end() && found->id == id && found->collider != nullptr;
			}

			// Each started Rigidbody and collider of the snapshot is in one body, and a collider of a game object with a MeshInstances in
			// one for each of its objects, as Start put them there.
			static void CheckBodies(const std::vector<Body>& bodies, const Scene::StateReader& reader)
			{
				std::set<std::pair<const Scene::Component*, uint32_t>> inBodies;	// With the place of a collider.
				const Body* previous = nullptr;
				for (const Body& body : bodies)
				{
					// RemoveCollider finds the bodies of the objects of a collider one after another, in the order of the objects.
					const bool follows = previous != nullptr && previous->collider == body.collider && previous->place + 1 == body.place;
					if (body.place != c_noPlace && (body.place == 0 ? previous != nullptr && previous->collider == body.collider : !follows))
					{
						reader.Fail(std::format("the physics state has the bodies of the objects of the MeshInstances of the game object \"{}\" "
							"out of order", body.gameObject->name));
					}
					previous = &body;
					for (const Scene::Component* const component : { static_cast<const Scene::Component*>(body.rigidbody),
						static_cast<const Scene::Component*>(body.collider) })
					{
						if (component == nullptr)
						{
							continue;
						}
						const uint32_t place = component == body.collider ? body.place : c_noPlace;
						if (!component->HasStarted() || !inBodies.insert({ component, place }).second)
						{
							reader.Fail(std::format("the physics state names the {} of the game object \"{}\", which did not start or is in "
								"another body", component->GetType().name, component->GetGameObject().name));
						}
					}
				}
				size_t started = reader.GetStarted<Rigidbody>().size();
				for (const Collider* const collider : reader.GetStarted<Collider>())
				{
					const Scene::MeshInstances* const instances = collider->GetGameObject().GetComponent<Scene::MeshInstances>();
					if (instances != nullptr && instances->GetCount() == 0)
					{
						reader.Fail(std::format("the collider of the game object \"{}\" started at the objects of its MeshInstances, which has none",
							collider->GetGameObject().name));
					}
					started += instances != nullptr ? instances->GetCount() : 1;
				}
				if (started != inBodies.size())
				{
					reader.Fail(std::format("the physics state has {} rigidbodies and colliders at their places, but {} started", inBodies.size(),
						started));
				}
			}

			static void CheckStart(const char* query, const Math::Vector3& point)
			{
				if (!IsFinite(point))
				{
					throw std::invalid_argument(std::format("The {} starts at ({}, {}, {}), which is not finite.", query, point.x, point.y, point.z));
				}
			}

			static void CheckPath(const char* query, const Math::Vector3& direction, float maxDistance)
			{
				if (!(std::abs(Math::Dot(direction, direction) - 1.0f) <= c_unitDirectionTolerance))
				{
					throw std::invalid_argument(std::format("The {} has the direction ({}, {}, {}), which is not of length 1.", query,
						direction.x, direction.y, direction.z));
				}
				if (!(maxDistance >= 0.0f))
				{
					throw std::invalid_argument(std::format("The {} has the distance {} instead of 0 or more.", query, maxDistance));
				}
			}

			static void CheckOverlapPoint(const char* name, const Math::Vector3& point)
			{
				if (!IsFinite(point))
				{
					throw std::invalid_argument(std::format("The overlap has the {} ({}, {}, {}), which is not finite.", name, point.x, point.y,
						point.z));
				}
			}

			static void CheckRadius(const char* query, float radius)
			{
				if (!IsPositive(radius))
				{
					throw std::invalid_argument(std::format("The {} has the radius {} instead of more than 0.", query, radius));
				}
			}

			static void CheckBox(const char* query, const Math::Vector3& halfExtents, const Math::Quaternion& rotation)
			{
				if (!IsPositive(halfExtents.x) || !IsPositive(halfExtents.y) || !IsPositive(halfExtents.z))
				{
					throw std::invalid_argument(std::format("The {} has the half extents ({}, {}, {}) instead of more than 0 on each axis.", query,
						halfExtents.x, halfExtents.y, halfExtents.z));
				}
				if (!IsUnit(rotation))
				{
					throw std::invalid_argument(std::format("The {} has the rotation ({}, {}, {}, {}), which is not of length 1.", query,
						rotation.x, rotation.y, rotation.z, rotation.w));
				}
			}

			static Shape SphereShape(const Math::Vector3& center, float radius)
			{
				Shape sphere = {};
				sphere.type = ShapeType::Sphere;
				sphere.center = center;
				sphere.axes = Axes(c_noRotation);
				sphere.radius = radius;
				return sphere;
			}

			static Shape CapsuleShape(const Math::Vector3& pointA, const Math::Vector3& pointB, float radius)
			{
				Shape capsule = {};
				capsule.type = ShapeType::Capsule;
				capsule.center = (pointA + pointB) * 0.5f;
				capsule.axes = Axes(c_noRotation);
				capsule.radius = radius;
				const Math::Vector3 segment = pointB - pointA;
				const float length = Math::Length(segment);
				if (length > 0.0f)
				{
					// Any axes across the segment: a capsule is round around it.
					capsule.axes[1] = segment / length;
					Tangents(capsule.axes[1], capsule.axes[2], capsule.axes[0]);
					capsule.halfHeight = 0.5f * length;
				}
				return capsule;
			}

			static Shape BoxShape(const Math::Vector3& center, const Math::Vector3& halfExtents, const Math::Quaternion& rotation)
			{
				Shape box = {};
				box.type = ShapeType::Box;
				box.center = center;
				box.axes = Axes(rotation);
				box.halfExtents = { halfExtents.x, halfExtents.y, halfExtents.z };
				return box;
			}

			// Whether rays, sweeps and overlaps with the layer mask test the collider of the body (PhysicsModule::Raycast). Throws like a
			// step for a game object with a parent or a collider on a layer that does not exist.
			static bool IsQueried(const Body& body, uint32_t layerMask, const Collider* ignored)
			{
				if (!HasEnabledCollider(body) || body.collider == ignored || body.collider->trigger || !body.gameObject->IsActiveInHierarchy())
				{
					return false;
				}
				CheckRoot(*body.gameObject);
				return HasLayer(layerMask, ReadLayer(body));
			}

			// Which bodies UpdateQueryBounds updates.
			enum class QueryBodies
			{
				All,
				NotDynamic,
				Dynamic,
			};

			// Makes the bounds in the broad phase of each collider that a query with the layer mask tests hold its shape where its
			// transform puts it now, so that the query finds it there. Throws for a collider that physics cannot use, of the colliders
			// in the order of the bodies, as a query that tests each in that order does. The bounds of a collider whose transform and
			// properties stayed since they were made to hold it are kept, so steady colliders cost little.
			// shortcut: each query reads every collider that it tests, which is most of the time of a query in worlds of thousands of
			// colliders; have Scene mark the transforms and properties that change if such worlds make queries slow.
			void UpdateQueryBounds(uint32_t layerMask, const Collider* ignored, QueryBodies bodies) const
			{
				InstancesFinder finder;
				for (const Body& body : m_bodies)
				{
					if (!IsQueried(body, layerMask, ignored) || (bodies == QueryBodies::NotDynamic && IsDynamic(body)) ||
						(bodies == QueryBodies::Dynamic && !IsDynamic(body)))
					{
						continue;
					}
					const Placement placement = PlacementOf(body, finder.Find(body));
					const std::array<float, c_queryInputCount> inputs = ReadQueryInputs(body, placement);
					// NaN differs from itself, so GetWorldShape below throws for it as it would for a query.
					if (body.proxy != c_noProxy && inputs == body.queryInputs && KeepsMesh(body))
					{
						continue;
					}
					SetProxy(body, ShapeBounds(GetWorldShape(*body.collider, placement)));
					body.queryInputs = inputs;
				}
			}

			// Whether a MeshCollider has the path from which it loaded its mesh, as ReadMesh asks; other colliders have no path.
			static bool KeepsMesh(const Body& body)
			{
				if (body.shapeType != ShapeType::ConvexHull && body.shapeType != ShapeType::TriangleMesh)
				{
					return true;
				}
				const MeshCollider& collider = static_cast<const MeshCollider&>(*body.collider);
				const CollisionMesh* const mesh = collider.GetCollisionMesh();
				return mesh != nullptr && mesh->path == collider.mesh;
			}

			void SetProxy(const Body& body, const Spatial::Bounds& bounds) const
			{
				if (body.proxy == c_noProxy)
				{
					body.proxy = m_broadPhase->Add(body.id, bounds);
				}
				else
				{
					m_broadPhase->Move(body.proxy, bounds);
				}
			}

			// Of an id from the broad phase, which holds only bodies with colliders.
			const Body& BodyWithId(uint32_t id) const
			{
				const auto found = std::ranges::lower_bound(m_bodies, id, {}, &Body::id);
				assert(found != m_bodies.end() && found->id == id && "the broad phase holds only bodies that physics has");
				return *found;
			}

			// The nearest collider that the shape moving along the unit direction comes within the skin of (CastShape), of the ones whose
			// bounds in the broad phase, which UpdateQueryBounds made hold them, the bounds of the shape reach on the way. The others
			// cannot be hit, so the colliders are tested in the order of the bodies as if all were.
			// hitBody: set to the body of the hit, if not nullptr.
			std::optional<SweepHit> FindNearestHit(const Shape& shape, const Math::Vector3& direction, float maxDistance, float skin,
				uint32_t layerMask, const Collider* ignored, const Body** hitBody) const
			{
				// CastShape stops up to its tolerance beyond the skin.
				const float reach = skin + c_castTolerance;
				const Spatial::Bounds bounds = ShapeBounds(shape);
				const Math::Vector3 grow = { reach, reach, reach };
				m_broadPhase->FindAlong({ bounds.min - grow, bounds.max + grow }, direction, maxDistance, m_queryIds);
				std::optional<SweepHit> nearest;
				for (const uint32_t id : m_queryIds)
				{
					const Body& body = BodyWithId(id);
					if (!IsQueried(body, layerMask, ignored))
					{
						continue;
					}
					CastHit hit;
					// Each hit shortens the sweep, so the last hit is the nearest; of two equally near, the body added later.
					if (CastShape(shape, GetWorldShape(*body.collider, PlacementOf(body)), direction, nearest ? nearest->distance : maxDistance, skin,
						hit))
					{
						nearest = SweepHit{ body.collider, hit.point, hit.normal, hit.distance };
						if (hitBody != nullptr)
						{
							*hitBody = &body;
						}
					}
				}
				return nearest;
			}

			// The colliders that the shape touches or holds or that hold it (Overlap), of the ones whose bounds in the broad phase, which
			// UpdateQueryBounds made hold them, overlap the bounds of the shape, in the order of the bodies.
			void FindOverlaps(const Shape& shape, uint32_t layerMask, std::vector<Collider*>& colliders) const
			{
				UpdateQueryBounds(layerMask, nullptr, QueryBodies::All);
				m_broadPhase->FindOverlapping(ShapeBounds(shape), m_queryIds);
				colliders.clear();
				for (const uint32_t id : m_queryIds)
				{
					const Body& body = BodyWithId(id);
					// The bodies of the objects of a collider come one after another; the collider is listed once.
					if ((colliders.empty() || colliders.back() != body.collider) && IsQueried(body, layerMask, nullptr) &&
						Overlap(shape, GetWorldShape(*body.collider, PlacementOf(body))))
					{
						colliders.push_back(body.collider);
					}
				}
			}

			void AddRigidbody(Rigidbody& rigidbody) override
			{
				if (rigidbody.GetGameObject().GetComponent<Scene::MeshInstances>() != nullptr)
				{
					ThrowInstancesWith(rigidbody.GetGameObject(), "a Rigidbody");
				}
				Body& body = FindOrAddBody(rigidbody.GetGameObject());
				if (body.rigidbody != nullptr)
				{
					throw std::logic_error(std::format("The game object \"{}\" has a second Rigidbody. A game object can have one.",
						rigidbody.GetGameObject().name));
				}
				if (IsController(body))
				{
					ThrowControllerWithRigidbody(*body.gameObject);
				}
				body.rigidbody = &rigidbody;
			}

			[[noreturn]] static void ThrowInstancesWith(const Scene::GameObject& gameObject, std::string_view component)
			{
				throw std::logic_error(std::format("The game object \"{}\" has a MeshInstances and {}. The objects of a MeshInstances are "
					"static colliders.", gameObject.name, component));
			}

			[[noreturn]] static void ThrowControllerWithRigidbody(const Scene::GameObject& gameObject)
			{
				throw std::logic_error(std::format("The game object \"{}\" has a CharacterController and a Rigidbody. A CharacterController "
					"moves without one.", gameObject.name));
			}

			void RemoveRigidbody(Rigidbody& rigidbody) override
			{
				const auto body = FindBody(rigidbody.GetGameObject());
				assert(body != m_bodies.end() && body->rigidbody == &rigidbody && "the rigidbody was not added");
				body->rigidbody = nullptr;
				if (body->collider == nullptr)
				{
					m_bodies.erase(body);
				}
			}

			void AddCollider(Collider& collider) override
			{
				const Scene::GameObject& gameObject = collider.GetGameObject();
				const ShapeType shapeType = GetShapeType(collider);
				// Before the body, so that a mesh that cannot be loaded leaves nothing behind.
				if (MeshCollider* const meshCollider = dynamic_cast<MeshCollider*>(&collider))
				{
					std::shared_ptr<const CollisionMesh> mesh = LoadCollisionMesh(*meshCollider);
					if (!mesh->convex && meshCollider->trigger && !mesh->triangles.closed)
					{
						ThrowOpenTrigger(gameObject, mesh->path);
					}
					SetCollisionMesh(*meshCollider, std::move(mesh));
				}

				if (const Scene::MeshInstances* const instances = gameObject.GetComponent<Scene::MeshInstances>())
				{
					AddInstancedCollider(collider, shapeType, *instances);
					return;
				}
				Body& body = FindOrAddBody(collider.GetGameObject());
				if (body.collider != nullptr)
				{
					ThrowSecondCollider(gameObject);
				}
				if (shapeType == ShapeType::Capsule && body.rigidbody != nullptr)
				{
					ThrowControllerWithRigidbody(gameObject);
				}
				body.collider = &collider;
				body.shapeType = shapeType;
			}

			[[noreturn]] static void ThrowSecondCollider(const Scene::GameObject& gameObject)
			{
				throw std::logic_error(std::format("The game object \"{}\" has a second collider. A game object can have one.", gameObject.name));
			}

			// A static body for each object, one after another.
			void AddInstancedCollider(Collider& collider, ShapeType shapeType, const Scene::MeshInstances& instances)
			{
				Scene::GameObject& gameObject = collider.GetGameObject();
				if (shapeType == ShapeType::Capsule)
				{
					ThrowInstancesWith(gameObject, "a CharacterController");
				}
				const auto found = FindBody(gameObject);
				if (found != m_bodies.end())
				{
					if (found->collider != nullptr)
					{
						ThrowSecondCollider(gameObject);
					}
					ThrowInstancesWith(gameObject, "a Rigidbody");
				}
				const uint32_t count = instances.GetCount();
				if (count == 0)
				{
					// Objects added later would be drawn and collide nowhere, as physics reads them only here.
					throw std::logic_error(std::format("The MeshInstances of the game object \"{}\" has no objects when its collider starts. "
						"Physics reads the objects only then.", gameObject.name));
				}
				for (uint32_t object = 0; object < count; object++)
				{
					m_bodies.push_back({ .gameObject = &gameObject, .id = m_nextBodyId++, .collider = &collider, .shapeType = shapeType,
						.place = object, .placeCount = count });
				}
			}

			void RemoveCollider(Collider& collider) override
			{
				// The bodies of the objects of a MeshInstances come one after another, with ids one after another; a collider that did not
				// start has none.
				const auto first = std::ranges::find(m_bodies, &collider, &Body::collider);
				if (first == m_bodies.end())
				{
					return;
				}
				const auto end = std::find_if(first, m_bodies.end(), [&](const Body& body) { return body.collider != &collider; });
				const uint32_t firstId = first->id;
				const uint32_t lastId = std::prev(end)->id;
				for (auto body = first; body != end; ++body)
				{
					if (body->proxy != c_noProxy)
					{
						m_broadPhase->Remove(body->proxy);
						body->proxy = c_noProxy;
					}
					body->collider = nullptr;
				}
				// Its pairs end without exit events.
				const auto removed = [&](uint32_t id) { return id >= firstId && id <= lastId; };
				std::erase_if(m_pairs, [&](const Pair& pair)
					{
						return removed(static_cast<uint32_t>(pair.key >> 32)) || removed(static_cast<uint32_t>(pair.key));
					});
				m_bodies.erase(std::remove_if(first, end, [](const Body& body) { return body.rigidbody == nullptr; }), end);
			}

			// The mesh of the path and kind of the collider: loaded once and kept for the life of the module.
			std::shared_ptr<const CollisionMesh> LoadCollisionMesh(const MeshCollider& collider)
			{
				const auto key = std::pair(collider.mesh, collider.convex);
				if (const auto found = m_meshes.find(key); found != m_meshes.end())
				{
					return found->second;
				}
				const Scene::GameObject& gameObject = collider.GetGameObject();
				Meshes::MeshData data;
				try
				{
					data = Meshes::LoadMeshFile(Scene::AssetFilePath(m_assetRoot, collider.mesh));
				}
				catch (const std::runtime_error& error)
				{
					throw std::runtime_error(std::format("The game object \"{}\" has a MeshCollider whose mesh \"{}\" cannot be read: {}",
						gameObject.name, collider.mesh, error.what()));
				}
				if (!data.skeleton.joints.empty())
				{
					ThrowInvalid(gameObject, std::format("a MeshCollider of the skinned mesh \"{}\", which physics does not collide; use a mesh "
						"without a skeleton", collider.mesh));
				}

				std::vector<Math::Vector3> positions;
				positions.reserve(data.vertices.size());
				for (const Meshes::MeshVertex& vertex : data.vertices)
				{
					positions.push_back(vertex.position);
				}
				// Mesh files face the side from which their triangles turn clockwise; triangle meshes face counterclockwise.
				std::vector<std::array<uint32_t, 3>> triangles;
				triangles.reserve(data.triangles.size());
				for (const Meshes::Meshlet& meshlet : data.meshlets)
				{
					for (uint32_t triangle = 0; triangle < meshlet.triangleCount; triangle++)
					{
						const uint32_t packed = data.triangles[meshlet.firstTriangle + triangle];
						const auto corner = [&](uint32_t index)
						{
							return data.meshletVertices[meshlet.firstVertex + (packed >> (index * Meshes::c_triangleIndexBits) & Meshes::c_triangleIndexMask)];
						};
						triangles.push_back({ corner(0), corner(2), corner(1) });
					}
				}

				const auto mesh = std::make_shared<CollisionMesh>();
				mesh->path = collider.mesh;
				mesh->convex = collider.convex;
				try
				{
					if (collider.convex)
					{
						mesh->hull = BuildConvexHull(positions);
						mesh->triangles = BuildTriangleMesh(mesh->hull.vertices, FaceTriangles(mesh->hull));
					}
					else
					{
						mesh->triangles = BuildTriangleMesh(positions, triangles);
					}
				}
				catch (const std::invalid_argument& error)
				{
					ThrowInvalid(gameObject, std::format("a MeshCollider of the mesh \"{}\", which physics cannot use: {}", collider.mesh, error.what()));
				}
				m_meshes.emplace(key, mesh);
				return mesh;
			}

			std::vector<Body>::iterator FindBody(const Scene::GameObject& gameObject)
			{
				return std::ranges::find(m_bodies, &gameObject, &Body::gameObject);
			}

			// shortcut: finding a body walks the list, so adding n bodies takes time in n squared; keep an index from game object to body
			// when worlds hold thousands of them.
			Body& FindOrAddBody(Scene::GameObject& gameObject)
			{
				const auto found = FindBody(gameObject);
				if (found != m_bodies.end())
				{
					return *found;
				}
				m_bodies.push_back({ .gameObject = &gameObject, .id = m_nextBodyId++ });
				return m_bodies.back();
			}

			// What a move of a character controller found so far (MoveController).
			struct ControllerMove
			{
				const CharacterController* controller;
				uint32_t layerMask;
				float skin;
				float minGroundNormal;	// The y of the normal of the steepest ground: the cosine of the slope limit.
				float maxGroundEdge;	// The highest y at which the edge of a box is ground.
				ControllerCollisions collisions = {};
				std::vector<ControllerColliderHit> hits = {};
				size_t firstSideHit = 0;	// The hits of the sideways part, which push, are from this one to before the next.
				size_t endSideHit = 0;
				Collider* ground = nullptr;
				bool steep = false;	// Whether it came down onto something that it cannot stand on.
				bool dynamicBoundsUpdated = false;	// For FindMoveHit.
				const Body* hitBody = nullptr;		// Of the last hit of FindMoveHit.
			};

			ControllerCollisions MoveController(CharacterController& controller, const Math::Vector3& displacement) override
			{
				Scene::GameObject& gameObject = controller.GetGameObject();
				if (!IsFinite(displacement))
				{
					throw std::invalid_argument(std::format("The CharacterController of the game object \"{}\" moves by ({}, {}, {}), which is "
						"not finite.", gameObject.name, displacement.x, displacement.y, displacement.z));
				}
				CheckRoot(gameObject);
				const auto found = FindBody(gameObject);
				assert(found != m_bodies.end() && found->collider == &controller && "the controller was not added");
				Body& body = *found;
				Shape capsule = GetWorldShape(controller);
				ControllerMove move = {
					.controller = &controller,
					.layerMask = m_layerMasks[ReadLayer(body)],
					.skin = controller.skinWidth,
					.minGroundNormal = std::cos(controller.slopeLimit * c_radiansPerDegree) };
				FollowPlatform(body, capsule);
				UpdateQueryBounds(move.layerMask, &controller, QueryBodies::NotDynamic);
				Depenetrate(move, capsule);
				// An edge as high as the step offset above the ground that the controller stands on, the skin below its bottom.
				move.maxGroundEdge = capsule.center.y - capsule.halfHeight - capsule.radius - move.skin + controller.stepOffset + c_castTolerance;

				// While grounded it rises first and comes back down by as much, which climbs steps and slopes.
				const float sideways = Math::Length(Math::Vector3{ displacement.x, 0.0f, displacement.z });
				// shortcut: a call that moves further sideways than stepOffset / tan(slopeLimit) rises more than stepOffset and climbs
				// steps that high; split long moves into several calls if a frame can move that far.
				const float rise = controller.IsGrounded() && displacement.y <= 0.0f && sideways > 0.0f ?
					std::max(controller.stepOffset, sideways * std::tan(controller.slopeLimit * c_radiansPerDegree)) : 0.0f;
				const Math::Vector3 start = capsule.center;
				MoveInParts(move, capsule, displacement, rise);
				if (rise > 0.0f && move.steep)
				{
					// The rise took it over something that it cannot stand on: it moves again without rising.
					capsule.center = start;
					move.collisions = {};
					move.hits.clear();
					move.ground = nullptr;
					move.steep = false;
					MoveInParts(move, capsule, displacement, 0.0f);
				}

				for (size_t hit = move.firstSideHit; hit < move.endSideHit; hit++)
				{
					Push(move.hits[hit], controller.pushSpeed);
				}
				gameObject.transform.position = capsule.center;
				KeepPlatform(body, move.ground);
				// Listeners can move controllers and add components, which moves the bodies in memory: nothing else is used after this.
				SendControllerHits(controller, move.hits);
				return move.collisions;
			}

			// Carries the capsule of the controller with the kinematic body that it stood on at the end of its last move, as if fixed
			// to it, and turns its game object by the part of the turn of the body around the y axis. A controller that code put
			// elsewhere since has left the body.
			void FollowPlatform(Body& body, Shape& capsule) const
			{
				if (body.platformId == c_noPlatform)
				{
					return;
				}
				const auto platform = std::ranges::lower_bound(m_bodies, body.platformId, {}, &Body::id);
				const Math::Vector3& rider = body.riderPosition;
				if (platform == m_bodies.end() || platform->id != body.platformId || !HasEnabledRigidbody(*platform) ||
					!platform->rigidbody->kinematic || (platform->collider != nullptr && !platform->collider->enabled) ||
					!platform->gameObject->IsActiveInHierarchy() || capsule.center.x != rider.x || capsule.center.y != rider.y ||
					capsule.center.z != rider.z)
				{
					body.platformId = c_noPlatform;
					return;
				}
				CheckRoot(*platform->gameObject);
				Shape checked = {};
				ReadPlacement(*platform->gameObject, PlacementOf(platform->gameObject->transform), checked);
				const Scene::Transform& transform = platform->gameObject->transform;
				const Math::Vector3 local = Math::Rotate(capsule.center - body.platformPosition, Math::Conjugate(body.platformRotation));
				capsule.center = transform.position + Math::Rotate(local, transform.rotation);
				// The turn in world space, and of it the twist around the y axis (swing-twist decomposition).
				const Math::Quaternion turn = Math::Conjugate(body.platformRotation) * transform.rotation;
				if (turn.y != 0.0f)
				{
					Math::Quaternion& rotation = body.gameObject->transform.rotation;
					rotation = Math::Normalize(rotation * Math::Normalize(Math::Quaternion{ 0.0f, turn.y, 0.0f, turn.w }));
				}
			}

			// Remembers the ground if it is a kinematic body, which the next move follows.
			void KeepPlatform(Body& body, const Collider* ground)
			{
				body.platformId = c_noPlatform;
				if (ground == nullptr)
				{
					return;
				}
				const Body& platform = *FindBody(ground->GetGameObject());
				if (HasEnabledRigidbody(platform) && platform.rigidbody->kinematic)
				{
					body.platformId = platform.id;
					body.platformPosition = platform.gameObject->transform.position;
					body.platformRotation = platform.gameObject->transform.rotation;
					body.riderPosition = body.gameObject->transform.position;
				}
			}

			// Pushes the capsule out of the colliders that do not get out of its way, deepest first, to the skin away from them, of the
			// ones whose bounds in the broad phase, which MoveController made hold them, overlap its bounds. The steps push dynamic bodies
			// out of it instead.
			void Depenetrate(const ControllerMove& move, Shape& capsule) const
			{
				std::vector<ContactManifold> contacts;
				for (int iteration = 0; iteration < c_maxDepenetrationIterations; iteration++)
				{
					float deepest = 0.0f;
					Math::Vector3 normal = {};
					m_broadPhase->FindOverlapping(ShapeBounds(capsule), m_queryIds);
					for (const uint32_t id : m_queryIds)
					{
						const Body& other = BodyWithId(id);
						if (!IsQueried(other, move.layerMask, move.controller) || IsDynamic(other) ||
							!FindContacts(capsule, GetWorldShape(*other.collider, PlacementOf(other)), false, 0.0f, contacts))
						{
							continue;
						}
						for (const ContactManifold& contact : contacts)
						{
							for (int point = 0; point < contact.pointCount; point++)
							{
								if (contact.points[point].depth > deepest)
								{
									deepest = contact.points[point].depth;
									normal = contact.normal;
								}
							}
						}
					}
					if (deepest == 0.0f)
					{
						return;
					}
					capsule.center = capsule.center - normal * (deepest + move.skin);
				}
			}

			// Up by the upward part of the displacement and the rise, sideways by the horizontal part, and down by the downward part
			// and as far as it rose for the rise (CharacterController::Move).
			void MoveInParts(ControllerMove& move, Shape& capsule, const Math::Vector3& displacement, float rise) const
			{
				const float up = std::max(displacement.y, 0.0f);
				const float rose = MoveUp(move, capsule, up + rise, up > 0.0f);
				move.firstSideHit = move.hits.size();
				MoveSideways(move, capsule, { displacement.x, 0.0f, displacement.z });
				move.endSideHit = move.hits.size();
				MoveDown(move, capsule, (rise > 0.0f ? rose : 0.0f) + std::max(-displacement.y, 0.0f));
			}

			// Stops at what it meets, which is above the capsule if the displacement asked to move up. Returns how far it moved.
			float MoveUp(ControllerMove& move, Shape& capsule, float distance, bool asked) const
			{
				if (!(distance > c_minControllerMove))
				{
					return 0.0f;
				}
				const std::optional<SweepHit> hit = FindMoveHit(move, capsule, c_up, distance);
				const float moved = hit ? hit->distance : distance;
				capsule.center = capsule.center + c_up * moved;
				if (hit && asked)
				{
					move.collisions.above = true;
					AddHit(move, *hit, c_up);
				}
				return moved;
			}

			// Slides along what it meets as along a vertical wall, so that it climbs nothing; MoveInParts rises for steps and slopes.
			// Stops where the rest of the motion would turn back.
			void MoveSideways(ControllerMove& move, Shape& capsule, const Math::Vector3& motion) const
			{
				Math::Vector3 remaining = motion;
				for (int slide = 0; slide < c_maxSlideIterations; slide++)
				{
					const float length = Math::Length(remaining);
					if (!(length > c_minControllerMove))
					{
						return;
					}
					const Math::Vector3 direction = remaining / length;
					const std::optional<SweepHit> hit = FindMoveHit(move, capsule, direction, length);
					if (!hit)
					{
						capsule.center = capsule.center + remaining;
						return;
					}
					capsule.center = capsule.center + direction * hit->distance;
					move.collisions.sides = true;
					AddHit(move, *hit, direction);
					Math::Vector3 wall = { hit->normal.x, 0.0f, hit->normal.z };
					const float wallLength = Math::Length(wall);
					if (wallLength == 0.0f)
					{
						return;
					}
					wall = wall / wallLength;
					remaining = direction * (length - hit->distance);
					remaining = remaining - wall * std::min(Math::Dot(remaining, wall), 0.0f);
					if (Math::Dot(remaining, motion) <= 0.0f)
					{
						return;
					}
				}
			}

			// Stops on ground and slides down along what is steeper.
			void MoveDown(ControllerMove& move, Shape& capsule, float distance) const
			{
				Math::Vector3 remaining = c_up * -distance;
				for (int slide = 0; slide < c_maxSlideIterations; slide++)
				{
					const float length = Math::Length(remaining);
					if (!(length > c_minControllerMove))
					{
						return;
					}
					const Math::Vector3 direction = remaining / length;
					const std::optional<SweepHit> hit = FindMoveHit(move, capsule, direction, length);
					if (!hit)
					{
						capsule.center = capsule.center + remaining;
						return;
					}
					capsule.center = capsule.center + direction * hit->distance;
					AddHit(move, *hit, direction);
					if (IsGround(*hit, GetWorldShape(*hit->collider, PlacementOf(*move.hitBody)), move.minGroundNormal, move.maxGroundEdge))
					{
						move.collisions.below = true;
						move.ground = hit->collider;
						return;
					}
					move.collisions.sides = true;
					move.steep = true;
					remaining = direction * (length - hit->distance);
					remaining = remaining - hit->normal * std::min(Math::Dot(remaining, hit->normal), 0.0f);
				}
			}

			// FindNearestHit for a part of the move. The first one makes the bounds of the dynamic bodies hold them: MoveController made
			// those of the others hold them before it pushed the capsule out of them, so that each throws where a test of all colliders
			// would.
			std::optional<SweepHit> FindMoveHit(ControllerMove& move, const Shape& capsule, const Math::Vector3& direction, float distance) const
			{
				if (!move.dynamicBoundsUpdated)
				{
					UpdateQueryBounds(move.layerMask, move.controller, QueryBodies::Dynamic);
					move.dynamicBoundsUpdated = true;
				}
				return FindNearestHit(capsule, direction, distance, move.skin, move.layerMask, move.controller, &move.hitBody);
			}

			static void AddHit(ControllerMove& move, const SweepHit& hit, const Math::Vector3& direction)
			{
				move.hits.push_back({ hit.collider, hit.point, hit.normal, direction });
			}

			// Whether the capsule can stand where it touched the collider. On a box, a convex hull or a triangle mesh the face that the
			// point lies on decides, also at its edges, up to the height of a step: a capsule that steps onto a box touches its edge
			// first, with a normal that leans as far as its round bottom reaches over it, and one that a higher box stopped touches its
			// edge the same way (PhysX's constrained climbing).
			static bool IsGround(const SweepHit& hit, const Shape& shape, float minGroundNormal, float maxGroundEdge)
			{
				if (hit.normal.y >= minGroundNormal)
				{
					return true;
				}
				if (hit.point.y > maxGroundEdge)
				{
					return false;
				}
				if (shape.type == ShapeType::ConvexHull || shape.type == ShapeType::TriangleMesh)
				{
					return HasFaceFacingUp(shape, hit.point, c_faceTolerance, minGroundNormal);
				}
				if (shape.type != ShapeType::Box)
				{
					return false;
				}
				const Math::Vector3 offset = hit.point - shape.center;
				for (int axis = 0; axis < 3; axis++)
				{
					const float along = Math::Dot(offset, shape.axes[axis]);
					const float faceUp = along < 0.0f ? -shape.axes[axis].y : shape.axes[axis].y;
					if (std::abs(along) >= shape.halfExtents[axis] - c_faceTolerance && faceUp >= minGroundNormal)
					{
						return true;
					}
				}
				return false;
			}

			// Unity's example of OnControllerColliderHit: a dynamic body that the controller meets sideways moves at least at the push
			// speed along the horizontal direction of the move, whatever its mass. The steps let it push what is behind it.
			void Push(const ControllerColliderHit& hit, float pushSpeed)
			{
				Body& body = *FindBody(hit.collider->GetGameObject());
				const Math::Vector3 horizontal = { hit.moveDirection.x, 0.0f, hit.moveDirection.z };
				const float length = Math::Length(horizontal);
				if (!IsDynamic(body) || length == 0.0f)
				{
					return;
				}
				const Math::Vector3 direction = horizontal / length;
				Math::Vector3& velocity = body.rigidbody->linearVelocity;
				velocity = velocity + direction * std::max(pushSpeed - Math::Dot(velocity, direction), 0.0f);
			}

			// Like Send, with the hits of a move for the listeners of the controller.
			static void SendControllerHits(CharacterController& controller, std::span<const ControllerColliderHit> hits)
			{
				// Its own list, because a listener of a contact event can move a controller while Send walks m_listeners.
				std::vector<std::pair<Scene::Component*, ContactListener*>> listeners;
				for (const std::unique_ptr<Scene::Component>& component : controller.GetGameObject().GetComponents())
				{
					if (ContactListener* const listener = dynamic_cast<ContactListener*>(component.get()))
					{
						listeners.push_back({ component.get(), listener });
					}
				}
				for (const ControllerColliderHit& hit : hits)
				{
					for (const auto& [component, listener] : listeners)
					{
						if (!component->HasStarted() || !Scene::World::CanTick(*component) || !Scene::World::CanTick(controller) ||
							!Scene::World::CanTick(*hit.collider))
						{
							continue;
						}
						listener->OnControllerColliderHit(hit);
					}
				}
			}

			void Step()
			{
				GatherBodies();
				// Before gravity, so that restitution reflects the velocity of the impact, not that plus the gravity of this step.
				FindContacts();
				for (StepBody& body : m_stepBodies)
				{
					if (body.dynamic)
					{
						body.velocity.linear = body.velocity.linear + m_gravity * c_fixedStepSeconds;
					}
				}
				WarmStart();
				for (int iteration = 0; iteration < c_velocityIterations; iteration++)
				{
					SolveContacts();
				}
				if (m_continuousBodies > 0)
				{
					SolveImpacts();
				}
				FindEvents();
				MoveBodies();
				KeepImpulses();
			}

			// Reads the transforms and the components of the active bodies, and gives the bounds of their colliders to the broad phase.
			void GatherBodies()
			{
				m_stepBodies.clear();
				m_continuousBodies = 0;
				InstancesFinder finder;
				for (Body& body : m_bodies)
				{
					Scene::GameObject& gameObject = *body.gameObject;
					CheckRoot(gameObject);
					// A character controller is kinematic too: its moves give it a velocity, which pushes dynamic bodies.
					const bool active = gameObject.IsActiveInHierarchy();
					const bool collides = active && HasEnabledCollider(body);
					const bool hasRigidbody = active && HasEnabledRigidbody(body);
					const bool controller = collides && IsController(body);
					const bool kinematic = controller || (hasRigidbody && body.rigidbody->kinematic);
					if (!kinematic)
					{
						body.hasLast = false;
					}
					if (!collides && body.proxy != c_noProxy)
					{
						m_broadPhase->Remove(body.proxy);
						body.proxy = c_noProxy;
					}
					if (!collides && !hasRigidbody)
					{
						continue;
					}

					// Value-initialized: no mass, no inertia and no velocity until the components give them.
					const Scene::Transform& transform = gameObject.transform;
					StepBody& step = m_stepBodies.emplace_back();
					step.body = &body;
					const Placement placement = PlacementOf(body, finder.Find(body));
					ReadPlacement(gameObject, placement, step.shape);
					// The capsule of a controller does not turn with its game object.
					step.rotation = controller ? c_noRotation : placement.rotation;
					step.dynamic = hasRigidbody && !kinematic;
					step.collides = collides;

					if (step.collides)
					{
						ReadCollider(body, placement.scale, step);
						// The shape of GetWorldShape: queries keep its bounds while the placement and the properties stay.
						SetProxy(body, ShapeBounds(step.shape));
						body.queryInputs = ReadQueryInputs(body, placement);
					}
					if (step.dynamic)
					{
						ReadDynamic(*body.rigidbody, step);
						step.continuous = step.collides && !step.trigger && body.rigidbody->continuous;
						m_continuousBodies += step.continuous ? 1 : 0;
					}
					else if (kinematic)
					{
						// Code put it where it is for the end of the step, and it comes from where it was.
						step.sweepTime = c_fixedStepSeconds;
						// shortcut: a kinematic body that code moves once per frame gets the whole move in the first step of the frame and
						// stands still in the others; spread the move over the steps if pushing looks uneven when frames take several steps.
						if (body.hasLast)
						{
							step.velocity = { (transform.position - body.lastPosition) / c_fixedStepSeconds,
								AngularVelocity(body.lastRotation, step.rotation, c_fixedStepSeconds) };
						}
						body.lastPosition = transform.position;
						body.lastRotation = step.rotation;
						body.hasLast = true;
					}
				}
			}

			static void CheckRoot(const Scene::GameObject& gameObject)
			{
				if (gameObject.transform.GetParent() != nullptr)
				{
					throw std::logic_error(std::format("The game object \"{}\" has a Rigidbody or a collider but has a parent. "
						"Physics moves only game objects without a parent.", gameObject.name));
				}
			}

			static void ReadCollider(const Body& body, const Math::Vector3& scale, StepBody& step)
			{
				const Collider& collider = *body.collider;
				if (!(collider.friction >= 0.0f && collider.friction <= FLT_MAX))
				{
					ThrowInvalid(*body.gameObject, std::format("a collider whose friction is {} instead of 0 or more", collider.friction));
				}
				if (!(collider.restitution >= 0.0f && collider.restitution <= 1.0f))
				{
					ThrowInvalid(*body.gameObject, std::format("a collider whose restitution is {} instead of 0 to 1", collider.restitution));
				}
				step.friction = collider.friction;
				step.restitution = collider.restitution;
				step.trigger = collider.trigger;
				step.layer = ReadLayer(body);
				ReadShape(*body.collider, body.shapeType, scale, step.shape);
			}

			static int32_t ReadLayer(const Body& body)
			{
				const int32_t layer = body.collider->layer;
				if (!IsLayer(layer))
				{
					ThrowInvalid(*body.gameObject, std::format("a collider on the layer {} instead of 0 to {}", layer, c_layerCount - 1));
				}
				return layer;
			}

			// The inertia is the one of a solid shape of the mass. Without a collider nothing turns the body.
			static void ReadDynamic(const Rigidbody& rigidbody, StepBody& step)
			{
				if (!IsPositive(rigidbody.mass))
				{
					ThrowInvalid(rigidbody.GetGameObject(), std::format("a Rigidbody whose mass is {} instead of more than 0", rigidbody.mass));
				}
				if (!IsFinite(rigidbody.linearVelocity) || !IsFinite(rigidbody.angularVelocity))
				{
					const Math::Vector3& linear = rigidbody.linearVelocity;
					const Math::Vector3& angular = rigidbody.angularVelocity;
					ThrowInvalid(rigidbody.GetGameObject(), std::format("a Rigidbody whose velocity ({}, {}, {}) or angular velocity ({}, {}, {}) "
						"is not finite", linear.x, linear.y, linear.z, angular.x, angular.y, angular.z));
				}
				step.inverseMass = 1.0f / rigidbody.mass;
				step.velocity = { rigidbody.linearVelocity, rigidbody.angularVelocity };
				step.upright = rigidbody.upright;
				if (step.upright)
				{
					step.velocity.angular.x = 0.0f;
					step.velocity.angular.z = 0.0f;
				}
				if (!step.collides)
				{
					return;
				}
				if (step.shape.type == ShapeType::TriangleMesh)
				{
					ThrowInvalid(rigidbody.GetGameObject(), "a MeshCollider that is not convex and a Rigidbody that is not kinematic; triangles "
						"collide only on static and kinematic bodies");
				}
				if (step.shape.type == ShapeType::ConvexHull)
				{
					ReadHullMass(rigidbody.GetGameObject().transform, step);
				}
				else if (step.shape.type == ShapeType::Box)
				{
					// A box of edges 2h has the moment m (hy^2 + hz^2) / 3 around x, and so on.
					const std::array<float, 3>& half = step.shape.halfExtents;
					for (int axis = 0; axis < 3; axis++)
					{
						const float first = half[(axis + 1) % 3];
						const float second = half[(axis + 2) % 3];
						step.inverseInertia[axis] = 3.0f * step.inverseMass / (first * first + second * second);
					}
				}
				else
				{
					// A solid ball has the moment 2 m r^2 / 5.
					const float inverse = 2.5f * step.inverseMass / (step.shape.radius * step.shape.radius);
					step.inverseInertia = { inverse, inverse, inverse };
				}
			}

			// Puts the shape of a dynamic convex hull on its center of mass, turned to its principal axes, along which its inertia is
			// that of the solid hull of the mass.
			static void ReadHullMass(const Scene::Transform& transform, StepBody& step)
			{
				const Math::Vector3& scale = transform.scale;
				const MassFrame frame = ComputeMassFrame(*step.shape.hull, scale);
				step.massCenter = frame.center;
				step.massRotation = frame.rotation;
				step.rotation = frame.rotation * transform.rotation;
				step.shape.center = transform.position + Math::Rotate(frame.center, transform.rotation);
				step.shape.axes = Axes(step.rotation);
				// A point v of the mesh is at scale * v - center in the scaled space, and the principal axes measure that.
				const std::array<Math::Vector3, 3> principal = Axes(frame.rotation);
				const std::array<float, 3> factors = { scale.x, scale.y, scale.z };
				for (int axis = 0; axis < 3; axis++)
				{
					const auto along = [&](const Math::Vector3& vector) { return axis == 0 ? vector.x : axis == 1 ? vector.y : vector.z; };
					step.shape.meshAxes[axis] = { along(principal[0]) * factors[axis], along(principal[1]) * factors[axis],
						along(principal[2]) * factors[axis] };
				}
				step.shape.meshOffset = { -Math::Dot(principal[0], frame.center), -Math::Dot(principal[1], frame.center),
					-Math::Dot(principal[2], frame.center) };
				for (int axis = 0; axis < 3; axis++)
				{
					step.inverseInertia[axis] = step.inverseMass / frame.inertia[axis];
				}
			}

			// The contacts of the shapes, with normals from a to b; for a trigger only whether they overlap. Two triangle meshes never
			// touch.
			static bool FindContacts(const Shape& a, const Shape& b, bool trigger, float margin, std::vector<ContactManifold>& contacts)
			{
				contacts.clear();
				const bool meshA = a.type == ShapeType::TriangleMesh;
				const bool meshB = b.type == ShapeType::TriangleMesh;
				if (!meshA && !meshB)
				{
					ContactManifold contact;
					if (!Collide(a, b, margin, contact))
					{
						return false;
					}
					contacts.push_back(contact);
					return true;
				}
				if (meshA && meshB)
				{
					return false;
				}
				if (trigger)
				{
					return Overlap(a, b);
				}
				CollideMesh(meshA ? b : a, meshA ? a : b, margin, contacts);
				for (ContactManifold& contact : contacts)
				{
					contact.normal = meshA ? contact.normal * -1.0f : contact.normal;
				}
				return !contacts.empty();
			}

			void FindContacts()
			{
				m_manifolds.clear();
				m_points.clear();
				m_stepPairs.clear();
				// Every broad phase finds the same pairs, those whose bounds overlap; testing them in the order of their keys makes the
				// results the same to the bit whichever broad phase found them.
				m_broadPhase->FindPairs(m_candidates);
				std::ranges::sort(m_candidates);
				for (const uint64_t key : m_candidates)
				{
					const uint32_t i = StepIndex(static_cast<uint32_t>(key >> 32));
					const uint32_t j = StepIndex(static_cast<uint32_t>(key));
					const StepBody& a = m_stepBodies[i];
					const StepBody& b = m_stepBodies[j];
					// A contact needs a body that it can push, and a trigger a body that something can move.
					const bool trigger = a.trigger || b.trigger;
					const bool paired = trigger ? (Moves(*a.body) || Moves(*b.body)) : (a.dynamic || b.dynamic);
					if (!paired || !HasLayer(m_layerMasks[a.layer], b.layer) || !FindContacts(a.shape, b.shape, trigger, 0.0f, m_contacts))
					{
						continue;
					}
					m_stepPairs.push_back({ key, trigger, i, j });
					if (!trigger)
					{
						AddManifolds(i, j, m_contacts);
					}
				}
			}

			// Of the step body of a body in the broad phase.
			uint32_t StepIndex(uint32_t id) const
			{
				const StepBody* const step = FindStepBody(id);
				assert(step != nullptr && step->collides && "the broad phase holds only the colliders of active bodies");
				return static_cast<uint32_t>(step - m_stepBodies.data());
			}

			// Compares the pairs of this step with those of the last one. Both ascend by key (FindContacts). A pair that met only in
			// an impact touched in this step.
			void FindEvents()
			{
				for (const Pair& impact : m_impacts)
				{
					const auto at = std::ranges::lower_bound(m_stepPairs, impact.key, {}, &Pair::key);
					if (at == m_stepPairs.end() || at->key != impact.key)
					{
						m_stepPairs.insert(at, impact);
					}
				}
				m_impacts.clear();
				size_t last = 0;
				for (const Pair& pair : m_stepPairs)
				{
					for (; last < m_pairs.size() && m_pairs[last].key < pair.key; last++)
					{
						EndPair(m_pairs[last]);
					}
					if (last < m_pairs.size() && m_pairs[last].key == pair.key)
					{
						const bool wasTrigger = m_pairs[last++].trigger;
						if (wasTrigger == pair.trigger)
						{
							continue;
						}
						AddEvent(wasTrigger ? ContactEventType::TriggerExit : ContactEventType::CollisionExit, m_stepBodies[pair.a], m_stepBodies[pair.b]);
					}
					AddEvent(pair.trigger ? ContactEventType::TriggerEnter : ContactEventType::CollisionEnter, m_stepBodies[pair.a], m_stepBodies[pair.b]);
				}
				for (; last < m_pairs.size(); last++)
				{
					EndPair(m_pairs[last]);
				}
				std::swap(m_pairs, m_stepPairs);
			}

			// A pair of the last step that this step did not find. It ends without an event if a collider is not enabled or a game object
			// is inactive now; the pairs of removed colliders are gone already (RemoveCollider).
			void EndPair(const Pair& pair)
			{
				const StepBody* const a = FindStepBody(static_cast<uint32_t>(pair.key >> 32));
				const StepBody* const b = FindStepBody(static_cast<uint32_t>(pair.key));
				if (a == nullptr || b == nullptr || !a->collides || !b->collides)
				{
					return;
				}
				AddEvent(pair.trigger ? ContactEventType::TriggerExit : ContactEventType::CollisionExit, *a, *b);
			}

			// The step body of an active body, or nullptr.
			const StepBody* FindStepBody(uint32_t id) const
			{
				const auto found = std::ranges::lower_bound(m_stepBodies, id, {}, [](const StepBody& step) { return step.body->id; });
				return found != m_stepBodies.end() && found->body->id == id ? &*found : nullptr;
			}

			void AddEvent(ContactEventType type, const StepBody& a, const StepBody& b)
			{
				m_events.push_back({ type, a.body->collider, b.body->collider });
			}

			// Nothing a listener does changes the bodies or the events while they are sent: World adds and removes colliders and
			// rigidbodies only in Start and OnDestroy, outside Simulate, and destroyed components stay until the end of the frame.
			void SendEvents()
			{
				for (const ContactEvent& event : m_events)
				{
					Send(event.type, *event.a, *event.b);
					Send(event.type, *event.b, *event.a);
				}
			}

			// shortcut: each event walks the components of the game object and casts each; keep the listeners of each body when game
			// objects have many components and contacts are many.
			void Send(ContactEventType type, Collider& own, Collider& other)
			{
				// Gathered before the first call, so that a listener that adds components does not change the list being walked.
				m_listeners.clear();
				for (const std::unique_ptr<Scene::Component>& component : own.GetGameObject().GetComponents())
				{
					if (ContactListener* const listener = dynamic_cast<ContactListener*>(component.get()))
					{
						m_listeners.push_back({ component.get(), listener });
					}
				}
				for (const auto& [component, listener] : m_listeners)
				{
					// Checked at each call, because a listener can deactivate or destroy either game object or another listener.
					if (!component->HasStarted() || !Scene::World::CanTick(*component) || !Scene::World::CanTick(own) ||
						!Scene::World::CanTick(other))
					{
						continue;
					}
					switch (type)
					{
					case ContactEventType::CollisionEnter:
						listener->OnCollisionEnter(other);
						break;
					case ContactEventType::CollisionExit:
						listener->OnCollisionExit(other);
						break;
					case ContactEventType::TriggerEnter:
						listener->OnTriggerEnter(other);
						break;
					case ContactEventType::TriggerExit:
						listener->OnTriggerExit(other);
						break;
					}
				}
			}

			// One manifold for each contact of the pair, whose points share the kept points of the pair.
			void AddManifolds(uint32_t indexA, uint32_t indexB, std::span<const ContactManifold> contacts)
			{
				const StepBody& a = m_stepBodies[indexA];
				const StepBody& b = m_stepBodies[indexB];
				const uint64_t key = PairKey(a.body->id, b.body->id);
				// FindContacts tests the pairs in the order of their keys, so manifolds and kept points ascend by key.
				const std::span<const KeptPoint> kept = std::ranges::equal_range(m_keptPoints, key, {}, &KeptPoint::key);
				m_taken.assign(kept.size(), false);
				for (const ContactManifold& contact : contacts)
				{
					const Manifold& manifold = m_manifolds.emplace_back(Manifold{
						.a = indexA,
						.b = indexB,
						.key = key,
						.friction = Friction(a, b),
						.restitution = Restitution(a, b),
						.firstPoint = m_points.size(),
						.pointCount = contact.pointCount });
					AddPoints(a, b, contact, kept, m_taken, c_overlapCorrectionRate / c_fixedStepSeconds, 1.0f / c_fixedStepSeconds, manifold.restitution,
						m_points);
				}
			}

			static float Friction(const StepBody& a, const StepBody& b)
			{
				return std::sqrt(a.friction * b.friction);
			}

			static float Restitution(const StepBody& a, const StepBody& b)
			{
				return std::max(a.restitution, b.restitution);
			}

			// Adds the points of the contact of the step bodies, each with the impulses of the kept point that matches it and that no
			// point took before, and with the push velocity of the push rate times the overlap beyond c_allowedOverlap. A point apart,
			// of negative depth, lets the bodies close the gap at the gap times the closing rate unless restitution asks for a bounce.
			static void AddPoints(const StepBody& a, const StepBody& b, const ContactManifold& contact, std::span<const KeptPoint> kept,
				std::vector<bool>& taken, float pushRate, float closingRate, float restitution, std::vector<Point>& points)
			{
				Math::Vector3 tangent1;
				Math::Vector3 tangent2;
				Tangents(contact.normal, tangent1, tangent2);

				for (int i = 0; i < contact.pointCount; i++)
				{
					const ContactPoint& contactPoint = contact.points[i];
					const Math::Vector3 localA = a.ToLocal(contactPoint.position);
					const Math::Vector3 localB = b.ToLocal(contactPoint.position);

					const KeptPoint* match = nullptr;
					float matchDistance = c_contactMatchDistance * c_contactMatchDistance;
					for (size_t k = 0; k < kept.size(); k++)
					{
						const Math::Vector3 offsetA = kept[k].localA - localA;
						const Math::Vector3 offsetB = kept[k].localB - localB;
						const float distance = std::min(Math::Dot(offsetA, offsetA), Math::Dot(offsetB, offsetB));
						if (!taken[k] && distance < matchDistance)
						{
							match = &kept[k];
							matchDistance = distance;
						}
					}
					float normalImpulse = 0.0f;
					Math::Vector3 tangentImpulse = { 0.0f, 0.0f, 0.0f };
					if (match != nullptr)
					{
						taken[match - kept.data()] = true;
						normalImpulse = match->normalImpulse;
						tangentImpulse = match->tangentImpulse;
					}

					Point& point = points.emplace_back(Point{
						.normal = Row(a, b, contactPoint.position, contact.normal, normalImpulse),
						.tangent1 = Row(a, b, contactPoint.position, tangent1, Math::Dot(tangentImpulse, tangent1)),
						.tangent2 = Row(a, b, contactPoint.position, tangent2, Math::Dot(tangentImpulse, tangent2)),
						.pseudoImpulse = 0.0f,
						.bounceVelocity = 0.0f,
						.pushVelocity = pushRate * std::max(contactPoint.depth - c_allowedOverlap, 0.0f),
						.localA = localA,
						.localB = localB });
					const float approach = point.normal.Velocity(a.velocity, b.velocity);
					if (approach < -c_restitutionThreshold)
					{
						point.bounceVelocity = -restitution * approach;
					}
					if (contactPoint.depth < 0.0f && point.bounceVelocity == 0.0f)
					{
						point.bounceVelocity = contactPoint.depth * closingRate;
					}
				}
			}

			// Starts from the impulses of the previous step, so that resting contacts need few iterations.
			void WarmStart()
			{
				for (const Manifold& manifold : m_manifolds)
				{
					StepBody& a = m_stepBodies[manifold.a];
					StepBody& b = m_stepBodies[manifold.b];
					for (const Point& point : std::span(m_points).subspan(manifold.firstPoint, manifold.pointCount))
					{
						for (const Row* row : { &point.normal, &point.tangent1, &point.tangent2 })
						{
							row->Apply(a.velocity, a.inverseMass, b.velocity, b.inverseMass, row->impulse);
						}
					}
				}
			}

			void SolveContacts()
			{
				for (const Manifold& manifold : m_manifolds)
				{
					SolvePoints(manifold.friction, std::span(m_points).subspan(manifold.firstPoint, manifold.pointCount), m_stepBodies[manifold.a],
						m_stepBodies[manifold.b]);
				}
			}

			// One iteration over the points of a contact of the step bodies.
			static void SolvePoints(float friction, std::span<Point> points, StepBody& a, StepBody& b)
			{
				// An upright body cannot lean onto some of the points, so the first one that is solved takes its whole weight. Its friction
				// goes by the mean instead, or it would turn a body that slides.
				// shortcut: the mean is of one contact; take it over all that carry the body when one slides across several colliders.
				const bool even = a.upright || b.upright;
				float mean = 0.0f;
				if (even)
				{
					for (const Point& point : points)
					{
						mean += point.normal.impulse / static_cast<float>(points.size());
					}
				}

				// Friction first, because not overlapping matters more (Box2D). Both tangents together, so that the friction can be
				// limited to a circle.
				for (Point& point : points)
				{
					const float limit = friction * (even ? mean : point.normal.impulse);
					float impulse1 = point.tangent1.impulse - point.tangent1.mass * point.tangent1.Velocity(a.velocity, b.velocity);
					float impulse2 = point.tangent2.impulse - point.tangent2.mass * point.tangent2.Velocity(a.velocity, b.velocity);
					const float length = std::sqrt(impulse1 * impulse1 + impulse2 * impulse2);
					if (length > limit)
					{
						impulse1 *= limit / length;
						impulse2 *= limit / length;
					}
					point.tangent1.Apply(a.velocity, a.inverseMass, b.velocity, b.inverseMass, impulse1 - point.tangent1.impulse);
					point.tangent2.Apply(a.velocity, a.inverseMass, b.velocity, b.inverseMass, impulse2 - point.tangent2.impulse);
					point.tangent1.impulse = impulse1;
					point.tangent2.impulse = impulse2;
				}

				for (Point& point : points)
				{
					Row& normal = point.normal;
					const float impulse = std::max(normal.impulse - normal.mass * (normal.Velocity(a.velocity, b.velocity) - point.bounceVelocity), 0.0f);
					normal.Apply(a.velocity, a.inverseMass, b.velocity, b.inverseMass, impulse - normal.impulse);
					normal.impulse = impulse;

					const float pseudoImpulse = std::max(point.pseudoImpulse +
						normal.mass * (point.pushVelocity - normal.Velocity(a.pseudoVelocity, b.pseudoVelocity)), 0.0f);
					normal.Apply(a.pseudoVelocity, a.inverseMass, b.pseudoVelocity, b.inverseMass, pseudoImpulse - point.pseudoImpulse);
					point.pseudoImpulse = pseudoImpulse;
				}
			}

			// Box2D's b2World::SolveTOI with Box2D's b2Island::SolveTOI for the pair alone: the pair of the earliest impact moves to it
			// and solves its contact for the rest of the step, and the pairs of its bodies look again along their new sweeps, until no
			// pair meets before the end of the step. Pairs that touch at the start of their sweeps are left to their contacts.
			void SolveImpacts()
			{
				// The broad phase with the bounds that each body sweeps in the step finds the pairs that can meet in it. The next
				// step gives it the bounds where the bodies are again.
				for (const StepBody& step : m_stepBodies)
				{
					if (step.collides && !step.trigger && Moves(*step.body))
					{
						m_broadPhase->Move(step.body->proxy, SweptBounds(step));
					}
				}
				m_broadPhase->FindPairs(m_candidates);
				std::ranges::sort(m_candidates);
				m_impactPairs.clear();
				for (const uint64_t key : m_candidates)
				{
					const uint32_t i = StepIndex(static_cast<uint32_t>(key >> 32));
					const uint32_t j = StepIndex(static_cast<uint32_t>(key));
					if (CanMeet(m_stepBodies[i], m_stepBodies[j]))
					{
						m_impactPairs.push_back({ key, i, j, c_noImpact, 0 });
					}
				}
				for (ImpactPair& pair : m_impactPairs)
				{
					pair.time = FindImpact(pair);
				}

				for (;;)
				{
					// The earliest; of two at the same time, the one of the smaller key.
					ImpactPair* next = nullptr;
					for (ImpactPair& pair : m_impactPairs)
					{
						if (pair.time <= c_lastImpactSeconds && (next == nullptr || pair.time < next->time))
						{
							next = &pair;
						}
					}
					if (next == nullptr)
					{
						break;
					}
					next->impacts++;
					if (!SolveImpact(*next))
					{
						next->time = c_noImpact;
						continue;
					}
					m_impacts.push_back({ next->key, false, next->a, next->b });
					const uint32_t movedA = m_stepBodies[next->a].dynamic ? next->a : UINT32_MAX;
					const uint32_t movedB = m_stepBodies[next->b].dynamic ? next->b : UINT32_MAX;
					// The new sweeps of the moved bodies can reach colliders that the old ones did not (b2Body::SynchronizeFixtures
					// and b2ContactManager::FindNewContacts).
					// shortcut: each impact finds all pairs again, which with AllPairs or SweepAndPrune costs about what their search
					// of a step costs; skip bodies whose new bounds lie within the old ones, or give the broad phase a query of one
					// box, if scenes with many impacts make steps slow.
					for (const uint32_t moved : { movedA, movedB })
					{
						if (moved != UINT32_MAX)
						{
							m_broadPhase->Move(m_stepBodies[moved].body->proxy, SweptBounds(m_stepBodies[moved]));
						}
					}
					m_broadPhase->FindPairs(m_candidates);
					for (const uint64_t key : m_candidates)
					{
						const uint32_t i = StepIndex(static_cast<uint32_t>(key >> 32));
						const uint32_t j = StepIndex(static_cast<uint32_t>(key));
						if ((i == movedA || i == movedB || j == movedA || j == movedB) && CanMeet(m_stepBodies[i], m_stepBodies[j]))
						{
							const auto at = std::ranges::lower_bound(m_impactPairs, key, {}, &ImpactPair::key);
							if (at == m_impactPairs.end() || at->key != key)
							{
								m_impactPairs.insert(at, { key, i, j, c_noImpact, 0 });
							}
						}
					}
					for (ImpactPair& pair : m_impactPairs)
					{
						if (pair.a == movedA || pair.a == movedB || pair.b == movedA || pair.b == movedB)
						{
							pair.time = FindImpact(pair);
						}
					}
				}
			}

			// Whether the bodies of a pair can have an impact.
			bool CanMeet(const StepBody& a, const StepBody& b) const
			{
				return (a.continuous || b.continuous) && !a.trigger && !b.trigger && HasLayer(m_layerMasks[a.layer], b.layer);
			}

			// The bounds of the shape of a moving step body for the rest of the step: from the start of the step, or from the sweep
			// time of a dynamic body, which an impact moves.
			static Spatial::Bounds SweptBounds(const StepBody& body)
			{
				const Sweep sweep = SweepOf(body);
				const float start = body.dynamic ? body.sweepTime : 0.0f;
				const Spatial::Bounds bounds = Union(ShapeBounds(Advance(sweep, start - body.sweepTime).shape),
					ShapeBounds(Advance(sweep, c_fixedStepSeconds - body.sweepTime).shape));
				// Turning by an angle moves a point at a distance r from the center at most r (1 - cos(angle / 2)) off the line
				// between where it starts and ends, which is at most r angle^2 / 8, and never further than r from the center.
				constexpr float c_arcDivisor = 8.0f;
				const float angle = Math::Length(sweep.angularVelocity) * c_fixedStepSeconds;
				float reach = 0.0f;
				if (body.shape.type == ShapeType::Box)
				{
					const std::array<float, 3>& half = body.shape.halfExtents;
					reach = std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
				}
				else if (body.shape.type == ShapeType::ConvexHull || body.shape.type == ShapeType::TriangleMesh)
				{
					reach = GetMeshReach(body.shape);
				}
				const float margin = reach * std::min(angle * angle / c_arcDivisor, 1.0f);
				const Math::Vector3 grow = { margin, margin, margin };
				return { bounds.min - grow, bounds.max + grow };
			}

			// How the step body moves around its sweep time.
			static Sweep SweepOf(const StepBody& body)
			{
				return { body.shape, body.rotation, body.velocity.linear + body.pseudoVelocity.linear,
					body.velocity.angular + body.pseudoVelocity.angular };
			}

			// The step body where its sweep has it at the time, with that as its sweep time.
			static StepBody At(const StepBody& body, float time)
			{
				const Sweep sweep = Advance(SweepOf(body), time - body.sweepTime);
				StepBody moved = body;
				moved.shape = sweep.shape;
				moved.rotation = sweep.rotation;
				moved.sweepTime = time;
				return moved;
			}

			// Seconds into the step of the next impact of the pair, from the later start of the sweeps of its bodies; those of
			// kinematic and static bodies hold for the whole step.
			float FindImpact(const ImpactPair& pair) const
			{
				if (pair.impacts >= c_maxImpactsPerPair)
				{
					return c_noImpact;
				}
				const StepBody& a = m_stepBodies[pair.a];
				const StepBody& b = m_stepBodies[pair.b];
				const float start = std::max(a.dynamic ? a.sweepTime : 0.0f, b.dynamic ? b.sweepTime : 0.0f);
				const std::optional<float> impact = TimeOfImpact(Advance(SweepOf(a), start - a.sweepTime), Advance(SweepOf(b), start - b.sweepTime),
					c_fixedStepSeconds - start, c_allowedOverlap);
				return impact ? start + *impact : c_noImpact;
			}

			// Moves the dynamic bodies of the pair to the time of its impact and solves their contact there without the others, for
			// the rest of the step. Its impulses start from 0 and are not kept, because they can be large (Box2D). False, moving
			// nothing, if the shapes do not touch there.
			bool SolveImpact(const ImpactPair& pair)
			{
				StepBody a = At(m_stepBodies[pair.a], pair.time);
				StepBody b = At(m_stepBodies[pair.b], pair.time);
				if (!FindContacts(a.shape, b.shape, false, c_impactMarginOverlaps * c_allowedOverlap, m_contacts))
				{
					return false;
				}
				m_impactPoints.clear();
				m_taken.clear();
				const float rest = c_fixedStepSeconds - pair.time;
				for (const ContactManifold& contact : m_contacts)
				{
					AddPoints(a, b, contact, {}, m_taken, c_impactCorrectionRate / rest, 1.0f / rest, Restitution(a, b), m_impactPoints);
				}
				const float friction = Friction(a, b);
				for (int iteration = 0; iteration < c_velocityIterations; iteration++)
				{
					SolvePoints(friction, m_impactPoints, a, b);
				}
				// A kinematic body keeps the sweep that its transform gives.
				if (a.dynamic)
				{
					m_stepBodies[pair.a] = a;
				}
				if (b.dynamic)
				{
					m_stepBodies[pair.b] = b;
				}
				return true;
			}

			// Semi-implicit Euler: the new velocities move the dynamic bodies from their sweep times on, and they write their
			// transforms and velocities back.
			void MoveBodies()
			{
				for (StepBody& step : m_stepBodies)
				{
					if (!step.dynamic)
					{
						continue;
					}
					Scene::Transform& transform = step.body->gameObject->transform;
					const float seconds = c_fixedStepSeconds - step.sweepTime;
					transform.position = step.shape.center + (step.velocity.linear + step.pseudoVelocity.linear) * seconds;
					transform.rotation = Integrate(step.rotation, step.velocity.angular + step.pseudoVelocity.angular, seconds);
					if (step.shape.type == ShapeType::ConvexHull)
					{
						// Back from the center of mass and the principal axes to the game object.
						transform.rotation = Math::Normalize(Math::Conjugate(step.massRotation) * transform.rotation);
						transform.position = transform.position - Math::Rotate(step.massCenter, transform.rotation);
					}
					step.body->rigidbody->linearVelocity = step.velocity.linear;
					step.body->rigidbody->angularVelocity = step.velocity.angular;
				}
			}

			void KeepImpulses()
			{
				m_keptPoints.clear();
				for (const Manifold& manifold : m_manifolds)
				{
					for (const Point& point : std::span(m_points).subspan(manifold.firstPoint, manifold.pointCount))
					{
						m_keptPoints.push_back({ manifold.key, point.localA, point.localB, point.normal.impulse,
							point.tangent1.direction * point.tangent1.impulse + point.tangent2.direction * point.tangent2.impulse });
					}
				}
			}

			std::vector<Body> m_bodies;	// In the order of their ids.
			uint32_t m_nextBodyId = 0;
			std::unique_ptr<BroadPhase> m_broadPhase;
			std::filesystem::path m_assetRoot;
			PhysicsStats m_stats;
			// By asset path and whether convex.
			std::map<std::pair<std::string, bool>, std::shared_ptr<const CollisionMesh>> m_meshes;
			std::array<uint32_t, c_layerCount> m_layerMasks;	// The layers that each layer collides with.
			Math::Vector3 m_gravity = c_defaultGravity;
			float m_unsimulatedSeconds = 0.0f;
			std::vector<Pair> m_pairs;					// Of the last step, ascending by key.
			std::vector<ContactEvent> m_events;			// Of the steps of this frame, in order, until they are sent.
			// Of the game object that an event is being sent to, with the component that each is.
			std::vector<std::pair<Scene::Component*, ContactListener*>> m_listeners;

			// Lists of one step, kept so that their memory is reused.
			std::vector<StepBody> m_stepBodies;
			std::vector<Manifold> m_manifolds;
			std::vector<Point> m_points;
			std::vector<KeptPoint> m_keptPoints;	// Of the previous step until KeepImpulses.
			std::vector<Pair> m_stepPairs;
			std::vector<uint64_t> m_candidates;	// Keys of the pairs from the broad phase.
			int m_continuousBodies = 0;
			std::vector<ImpactPair> m_impactPairs;	// Ascending by key.
			std::vector<Point> m_impactPoints;
			std::vector<Pair> m_impacts;		// The pairs whose impacts SolveImpacts solved, until FindEvents.
			std::vector<ContactManifold> m_contacts;	// Of the pair being tested.
			std::vector<bool> m_taken;		// Which kept points of the pair being added a point took.

			mutable std::vector<uint32_t> m_queryIds;	// Of the bodies that the broad phase gave the query being made.
		};
	}

	void GetPlacements(const Collider& collider, std::vector<Placement>& placements)
	{
		placements.clear();
		const Scene::GameObject& gameObject = collider.GetGameObject();
		const Scene::MeshInstances* const instances = gameObject.GetComponent<Scene::MeshInstances>();
		if (instances == nullptr)
		{
			placements.push_back(PlacementOf(gameObject.transform));
			return;
		}
		const uint32_t count = instances->GetCount();
		for (uint32_t object = 0; object < count; object++)
		{
			placements.push_back(PlaceObject(gameObject, *instances, object));
		}
	}

	Shape GetWorldShape(const Collider& collider, const Placement& placement)
	{
		Shape shape = {};
		ReadPlacement(collider.GetGameObject(), placement, shape);
		ReadShape(collider, GetShapeType(collider), placement.scale, shape);
		return shape;
	}

	Shape GetWorldShape(const Collider& collider)
	{
		const Scene::GameObject& gameObject = collider.GetGameObject();
		if (gameObject.GetComponent<Scene::MeshInstances>() != nullptr)
		{
			throw std::logic_error(std::format("The collider of the game object \"{}\" is at the objects of its MeshInstances, not at the game "
				"object.", gameObject.name));
		}
		return GetWorldShape(collider, PlacementOf(gameObject.transform));
	}

	std::unique_ptr<PhysicsModule> CreateImpulsePhysicsModule(BroadPhaseKind broadPhase, const std::filesystem::path& assetRoot)
	{
		return std::make_unique<ImpulsePhysics>(broadPhase, assetRoot);
	}
}
