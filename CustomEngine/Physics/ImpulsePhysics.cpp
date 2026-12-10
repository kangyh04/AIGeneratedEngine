#include "PhysicsModule.h"

#include "BroadPhase.h"
#include "Collider.h"
#include "Collision.h"
#include "ContactListener.h"
#include "Rigidbody.h"

#include "..\Math\Quaternion.h"
#include "..\Scene\World.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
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

		// The bounds of a shape reach this far beyond it, so that their rounding never drops a pair that Collide finds touching.
		// shortcut: a fixed length covers the rounding only within a few kilometers of the origin; scale it with the coordinates if
		// worlds grow larger.
		constexpr float c_boundsMargin = 1e-3f;	// Meters.

		// A pair of a continuous body solves at most this many impacts in a step and then passes on (Box2D's b2_maxSubSteps).
		constexpr int c_maxImpactsPerPair = 8;

		// An impact removes this part of the overlap beyond c_allowedOverlap in the rest of the step (Box2D's b2_toiBaumgarte).
		constexpr float c_impactCorrectionRate = 0.75f;

		// Impacts later than this in a step are left to the next one, whose contacts see them (Box2D's 10 * b2_epsilon of the step).
		constexpr float c_lastImpactSeconds = c_fixedStepSeconds * (1.0f - 10.0f * FLT_EPSILON);

		constexpr float c_noImpact = FLT_MAX;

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
			int32_t proxy = c_noProxy;	// In the broad phase while it has a collider and its game object was active in the last step.

			// Of a kinematic body in the last step, which give its velocity.
			Math::Vector3 lastPosition = {};
			Math::Quaternion lastRotation = {};
			bool hasLast = false;
		};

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
			int32_t layer;
			float inverseMass;
			std::array<float, 3> inverseInertia;	// Along the axes of the shape.
			float friction;
			float restitution;
			Motion velocity;
			Motion pseudoVelocity;	// Moves the body out of overlaps in this step and is then dropped.
			float sweepTime;		// Seconds into the step at which the body is where the shape is. It moves at both velocities around it.

			Math::Vector3 InverseInertiaTimes(const Math::Vector3& vector) const
			{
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
			throw std::logic_error(std::format("The game object \"{}\" has a collider of the type {}, which physics does not know.",
				collider.GetGameObject().name, collider.GetType().name));
		}

		// Puts the center and the axes of the shape where the transform of a root game object is.
		void ReadTransform(const Scene::GameObject& gameObject, Shape& shape)
		{
			// A level file or code can hold any value; NaN would pass every separating axis and reach uninitialized contact data.
			const Scene::Transform& transform = gameObject.transform;
			if (!IsFinite(transform.position))
			{
				ThrowInvalid(gameObject, std::format("a Rigidbody or a collider at the position ({}, {}, {}), which is not finite",
					transform.position.x, transform.position.y, transform.position.z));
			}
			if (!IsUnit(transform.rotation))
			{
				ThrowInvalid(gameObject, std::format("a Rigidbody or a collider with the rotation ({}, {}, {}, {}), which is not of length 1",
					transform.rotation.x, transform.rotation.y, transform.rotation.z, transform.rotation.w));
			}
			const Math::Matrix4x4 rotationMatrix = Math::ToMatrix(transform.rotation);
			shape.center = transform.position;
			for (int axis = 0; axis < 3; axis++)
			{
				shape.axes[axis] = { rotationMatrix.m[axis][0], rotationMatrix.m[axis][1], rotationMatrix.m[axis][2] };
			}
		}

		// The size of the collider of the type times the scale of its game object.
		void ReadShape(const Collider& collider, ShapeType type, Shape& shape)
		{
			const Scene::GameObject& gameObject = collider.GetGameObject();
			const Math::Vector3& scale = gameObject.transform.scale;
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
		Bounds ShapeBounds(const Shape& shape)
		{
			Math::Vector3 extent = { shape.radius, shape.radius, shape.radius };
			if (shape.type == ShapeType::Box)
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
			explicit ImpulsePhysics(BroadPhaseKind broadPhase) :
				m_broadPhase(CreateBroadPhase(broadPhase))
			{
				m_layerMasks.fill(c_allLayers);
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
				for (int step = 0; step < c_maxStepsPerFrame && m_unsimulatedSeconds >= c_fixedStepSeconds; step++)
				{
					Step();
					m_unsimulatedSeconds -= c_fixedStepSeconds;
				}
				// Drops the whole steps that the cap left and keeps the part of a step.
				m_unsimulatedSeconds = std::fmod(m_unsimulatedSeconds, c_fixedStepSeconds);
				SendEvents();
			}

			std::optional<RaycastHit> Raycast(const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance,
				uint32_t layerMask) const override
			{
				if (!IsFinite(origin))
				{
					throw std::invalid_argument(std::format("The ray starts at ({}, {}, {}), which is not finite.", origin.x, origin.y, origin.z));
				}
				if (!(std::abs(Math::Dot(direction, direction) - 1.0f) <= c_unitDirectionTolerance))
				{
					throw std::invalid_argument(std::format("The ray has the direction ({}, {}, {}), which is not of length 1.",
						direction.x, direction.y, direction.z));
				}
				if (!(maxDistance >= 0.0f))
				{
					throw std::invalid_argument(std::format("The ray has the distance {} instead of 0 or more.", maxDistance));
				}

				std::optional<RaycastHit> nearest;
				for (const Body& body : m_bodies)
				{
					if (body.collider == nullptr || body.collider->trigger || !body.gameObject->IsActiveInHierarchy())
					{
						continue;
					}
					CheckRoot(*body.gameObject);
					if (!HasLayer(layerMask, ReadLayer(body)))
					{
						continue;
					}
					const Shape shape = GetWorldShape(*body.collider);
					RayHit hit;
					// Each hit shortens the ray, so the last hit is the nearest; of two equally near, the body added later.
					if (CastRay(shape, origin, direction, nearest ? nearest->distance : maxDistance, hit))
					{
						nearest = RaycastHit{ body.collider, origin + direction * hit.distance, hit.normal, hit.distance };
					}
				}
				return nearest;
			}

		private:
			void AddRigidbody(Rigidbody& rigidbody) override
			{
				Body& body = FindOrAddBody(rigidbody.GetGameObject());
				if (body.rigidbody != nullptr)
				{
					throw std::logic_error(std::format("The game object \"{}\" has a second Rigidbody. A game object can have one.",
						rigidbody.GetGameObject().name));
				}
				body.rigidbody = &rigidbody;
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

				Body& body = FindOrAddBody(collider.GetGameObject());
				if (body.collider != nullptr)
				{
					throw std::logic_error(std::format("The game object \"{}\" has a second collider. A game object can have one.", gameObject.name));
				}
				body.collider = &collider;
				body.shapeType = shapeType;
			}

			void RemoveCollider(Collider& collider) override
			{
				const auto body = FindBody(collider.GetGameObject());
				assert(body != m_bodies.end() && body->collider == &collider && "the collider was not added");
				if (body->proxy != c_noProxy)
				{
					m_broadPhase->Remove(body->proxy);
					body->proxy = c_noProxy;
				}
				// Its pairs end without exit events.
				const uint32_t id = body->id;
				std::erase_if(m_pairs, [id](const Pair& pair)
					{
						return static_cast<uint32_t>(pair.key >> 32) == id || static_cast<uint32_t>(pair.key) == id;
					});
				body->collider = nullptr;
				if (body->rigidbody == nullptr)
				{
					m_bodies.erase(body);
				}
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
				for (Body& body : m_bodies)
				{
					Scene::GameObject& gameObject = *body.gameObject;
					CheckRoot(gameObject);
					const bool kinematic = body.rigidbody != nullptr && body.rigidbody->kinematic;
					const bool active = gameObject.IsActiveInHierarchy();
					if (!kinematic || !active)
					{
						body.hasLast = false;
					}
					if (!active)
					{
						if (body.proxy != c_noProxy)
						{
							m_broadPhase->Remove(body.proxy);
							body.proxy = c_noProxy;
						}
						continue;
					}

					// Value-initialized: no mass, no inertia and no velocity until the components give them.
					const Scene::Transform& transform = gameObject.transform;
					StepBody& step = m_stepBodies.emplace_back();
					step.body = &body;
					ReadTransform(gameObject, step.shape);
					step.rotation = transform.rotation;
					step.dynamic = body.rigidbody != nullptr && !kinematic;
					step.collides = body.collider != nullptr;

					if (step.collides)
					{
						ReadCollider(body, step);
						const Bounds bounds = ShapeBounds(step.shape);
						if (body.proxy == c_noProxy)
						{
							body.proxy = m_broadPhase->Add(body.id, bounds);
						}
						else
						{
							m_broadPhase->Move(body.proxy, bounds);
						}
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
								AngularVelocity(body.lastRotation, transform.rotation, c_fixedStepSeconds) };
						}
						body.lastPosition = transform.position;
						body.lastRotation = transform.rotation;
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

			static void ReadCollider(const Body& body, StepBody& step)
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
				ReadShape(*body.collider, body.shapeType, step.shape);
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
				if (!step.collides)
				{
					return;
				}
				if (step.shape.type == ShapeType::Box)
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
					const bool paired = trigger ? (a.body->rigidbody != nullptr || b.body->rigidbody != nullptr) : (a.dynamic || b.dynamic);
					ContactManifold contact;
					if (!paired || !HasLayer(m_layerMasks[a.layer], b.layer) || !Collide(a.shape, b.shape, contact))
					{
						continue;
					}
					m_stepPairs.push_back({ key, trigger, i, j });
					if (!trigger)
					{
						AddManifold(i, j, contact);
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

			// A pair of the last step that this step did not find. It ends without an event if a game object is inactive now; the pairs
			// of removed colliders are gone already (RemoveCollider).
			void EndPair(const Pair& pair)
			{
				const StepBody* const a = FindStepBody(static_cast<uint32_t>(pair.key >> 32));
				const StepBody* const b = FindStepBody(static_cast<uint32_t>(pair.key));
				if (a == nullptr || b == nullptr)
				{
					return;
				}
				assert(a->collides && b->collides && "RemoveCollider forgets the pairs of the collider");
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

			void AddManifold(uint32_t indexA, uint32_t indexB, const ContactManifold& contact)
			{
				const StepBody& a = m_stepBodies[indexA];
				const StepBody& b = m_stepBodies[indexB];
				const Manifold& manifold = m_manifolds.emplace_back(Manifold{
					.a = indexA,
					.b = indexB,
					.key = PairKey(a.body->id, b.body->id),
					.friction = Friction(a, b),
					.restitution = Restitution(a, b),
					.firstPoint = m_points.size(),
					.pointCount = contact.pointCount });

				// FindContacts tests the pairs in the order of their keys, so manifolds and kept points ascend by key.
				const std::span<const KeptPoint> kept = std::ranges::equal_range(m_keptPoints, manifold.key, {}, &KeptPoint::key);
				AddPoints(a, b, contact, kept, c_overlapCorrectionRate / c_fixedStepSeconds, manifold.restitution, m_points);
			}

			static float Friction(const StepBody& a, const StepBody& b)
			{
				return std::sqrt(a.friction * b.friction);
			}

			static float Restitution(const StepBody& a, const StepBody& b)
			{
				return std::max(a.restitution, b.restitution);
			}

			// Adds the points of the contact of the step bodies, each with the impulses of the kept point that matches it, and with
			// the push velocity of the push rate times the overlap beyond c_allowedOverlap.
			static void AddPoints(const StepBody& a, const StepBody& b, const ContactManifold& contact, std::span<const KeptPoint> kept,
				float pushRate, float restitution, std::vector<Point>& points)
			{
				Math::Vector3 tangent1;
				Math::Vector3 tangent2;
				Tangents(contact.normal, tangent1, tangent2);
				std::array<bool, c_maxContactPoints> taken = {};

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
				// Friction first, because not overlapping matters more (Box2D). Both tangents together, so that the friction can be
				// limited to a circle.
				for (Point& point : points)
				{
					const float limit = friction * point.normal.impulse;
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
					if (step.collides && !step.trigger && step.body->rigidbody != nullptr)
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
			static Bounds SweptBounds(const StepBody& body)
			{
				const Sweep sweep = SweepOf(body);
				const float start = body.dynamic ? body.sweepTime : 0.0f;
				const Bounds bounds = Union(ShapeBounds(Advance(sweep, start - body.sweepTime).shape),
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
				ContactManifold contact;
				if (!Collide(a.shape, b.shape, contact))
				{
					return false;
				}
				m_impactPoints.clear();
				AddPoints(a, b, contact, {}, c_impactCorrectionRate / (c_fixedStepSeconds - pair.time), Restitution(a, b), m_impactPoints);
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
		};
	}

	Shape GetWorldShape(const Collider& collider)
	{
		Shape shape = {};
		ReadTransform(collider.GetGameObject(), shape);
		ReadShape(collider, GetShapeType(collider), shape);
		return shape;
	}

	std::unique_ptr<PhysicsModule> CreateImpulsePhysicsModule(BroadPhaseKind broadPhase)
	{
		return std::make_unique<ImpulsePhysics>(broadPhase);
	}
}
