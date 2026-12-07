#include "PhysicsModule.h"

#include "Collider.h"
#include "Collision.h"
#include "ContactListener.h"
#include "Rigidbody.h"

#include "..\Math\Quaternion.h"
#include "..\Scene\World.h"

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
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
			float inverseMass;
			std::array<float, 3> inverseInertia;	// Along the axes of the shape.
			float friction;
			float restitution;
			Motion velocity;
			Motion pseudoVelocity;	// Moves the body out of overlaps in this step and is then dropped.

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

		// Two unit vectors that make a right-handed basis with the unit normal.
		void Tangents(const Math::Vector3& normal, Math::Vector3& tangent1, Math::Vector3& tangent2)
		{
			// 0.57735 is 1 / sqrt(3): some element of a unit vector reaches it, so the cross product below is never short.
			constexpr float c_minElement = 0.57735f;
			tangent1 = Math::Normalize(std::abs(normal.x) >= c_minElement ? Math::Vector3{ normal.y, -normal.x, 0.0f } :
				Math::Vector3{ 0.0f, normal.z, -normal.y });
			tangent2 = Math::Cross(normal, tangent1);
		}

		// Turns by the angular velocity for the time, around the world axes.
		Math::Quaternion Integrate(const Math::Quaternion& rotation, const Math::Vector3& angularVelocity, float seconds)
		{
			const float speedSquared = Math::Dot(angularVelocity, angularVelocity);
			if (speedSquared < FLT_MIN)
			{
				return rotation;
			}
			return Math::Normalize(rotation * Math::QuaternionFromAxisAngle(angularVelocity, std::sqrt(speedSquared) * seconds));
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
			void SetGravity(const Math::Vector3& gravity) override
			{
				m_gravity = gravity;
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

			std::optional<RaycastHit> Raycast(const Math::Vector3& origin, const Math::Vector3& direction, float maxDistance) const override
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
					Shape shape = {};
					ReadTransform(*body.gameObject, shape);
					ReadShape(body, shape);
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
				ShapeType shapeType;
				if (dynamic_cast<BoxCollider*>(&collider) != nullptr)
				{
					shapeType = ShapeType::Box;
				}
				else if (dynamic_cast<SphereCollider*>(&collider) != nullptr)
				{
					shapeType = ShapeType::Sphere;
				}
				else
				{
					throw std::logic_error(std::format("The game object \"{}\" has a collider of the type {}, which physics does not know.",
						gameObject.name, collider.GetType().name));
				}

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
				FindEvents();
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
				MoveBodies();
				KeepImpulses();
			}

			// Reads the transforms and the components of the active bodies.
			void GatherBodies()
			{
				m_stepBodies.clear();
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
					}
					if (step.dynamic)
					{
						ReadDynamic(*body.rigidbody, step);
					}
					else if (kinematic)
					{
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

			// Puts the center and the axes of the shape where the transform of a root game object is.
			static void ReadTransform(const Scene::GameObject& gameObject, Shape& shape)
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
				ReadShape(body, step.shape);
			}

			// The size of the collider times the scale of its game object.
			static void ReadShape(const Body& body, Shape& shape)
			{
				const Scene::GameObject& gameObject = *body.gameObject;
				const Math::Vector3& scale = gameObject.transform.scale;
				shape.type = body.shapeType;

				const Math::Vector3 absoluteScale = { std::abs(scale.x), std::abs(scale.y), std::abs(scale.z) };
				if (body.shapeType == ShapeType::Box)
				{
					const Math::Vector3& size = static_cast<const BoxCollider&>(*body.collider).size;
					shape.halfExtents = { 0.5f * size.x * absoluteScale.x, 0.5f * size.y * absoluteScale.y, 0.5f * size.z * absoluteScale.z };
					if (!IsPositive(shape.halfExtents[0]) || !IsPositive(shape.halfExtents[1]) || !IsPositive(shape.halfExtents[2]))
					{
						ThrowInvalid(gameObject, std::format("a BoxCollider whose size ({}, {}, {}) times the scale is not more than 0 on each axis",
							size.x, size.y, size.z));
					}
				}
				else
				{
					const float radius = static_cast<const SphereCollider&>(*body.collider).radius;
					shape.radius = radius * std::max({ absoluteScale.x, absoluteScale.y, absoluteScale.z });
					if (!IsPositive(shape.radius))
					{
						ThrowInvalid(gameObject, std::format("a SphereCollider whose radius {} times the scale is not more than 0", radius));
					}
				}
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

			// shortcut: every pair of colliders is tested, which takes time in the square of their number; add a broad phase (sweep and
			// prune, or a grid) when worlds hold more than a few hundred colliders.
			void FindContacts()
			{
				m_manifolds.clear();
				m_points.clear();
				m_stepPairs.clear();
				for (uint32_t i = 0; i < m_stepBodies.size(); i++)
				{
					if (!m_stepBodies[i].collides)
					{
						continue;
					}
					for (uint32_t j = i + 1; j < m_stepBodies.size(); j++)
					{
						const StepBody& a = m_stepBodies[i];
						const StepBody& b = m_stepBodies[j];
						if (!b.collides)
						{
							continue;
						}
						// A contact needs a body that it can push, and a trigger a body that something can move.
						const bool trigger = a.trigger || b.trigger;
						const bool paired = trigger ? (a.body->rigidbody != nullptr || b.body->rigidbody != nullptr) : (a.dynamic || b.dynamic);
						ContactManifold contact;
						if (!paired || !Collide(a.shape, b.shape, contact))
						{
							continue;
						}
						m_stepPairs.push_back({ PairKey(a, b), trigger, i, j });
						if (!trigger)
						{
							AddManifold(i, j, contact);
						}
					}
				}
			}

			static uint64_t PairKey(const StepBody& a, const StepBody& b)
			{
				return (static_cast<uint64_t>(a.body->id) << 32) | b.body->id;
			}

			// Compares the pairs of this step with those of the last one. Both ascend by key, because the bodies ascend by id.
			void FindEvents()
			{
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
						m_listeners.push_back(listener);
					}
				}
				for (ContactListener* const listener : m_listeners)
				{
					// Checked at each call, because a listener can deactivate or destroy either game object or another listener.
					if (!listener->HasStarted() || !Scene::World::CanTick(*listener) || !Scene::World::CanTick(own) ||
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
					.key = PairKey(a, b),
					.friction = std::sqrt(a.friction * b.friction),
					.restitution = std::max(a.restitution, b.restitution),
					.firstPoint = m_points.size(),
					.pointCount = contact.pointCount });

				Math::Vector3 tangent1;
				Math::Vector3 tangent2;
				Tangents(contact.normal, tangent1, tangent2);

				// Bodies are gathered in the order of their ids, so manifolds and kept points ascend by key.
				const std::span<const KeptPoint> kept = std::ranges::equal_range(m_keptPoints, manifold.key, {}, &KeptPoint::key);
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

					Point& point = m_points.emplace_back(Point{
						.normal = Row(a, b, contactPoint.position, contact.normal, normalImpulse),
						.tangent1 = Row(a, b, contactPoint.position, tangent1, Math::Dot(tangentImpulse, tangent1)),
						.tangent2 = Row(a, b, contactPoint.position, tangent2, Math::Dot(tangentImpulse, tangent2)),
						.pseudoImpulse = 0.0f,
						.bounceVelocity = 0.0f,
						.pushVelocity = c_overlapCorrectionRate / c_fixedStepSeconds * std::max(contactPoint.depth - c_allowedOverlap, 0.0f),
						.localA = localA,
						.localB = localB });
					const float approach = point.normal.Velocity(a.velocity, b.velocity);
					if (approach < -c_restitutionThreshold)
					{
						point.bounceVelocity = -manifold.restitution * approach;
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
					StepBody& a = m_stepBodies[manifold.a];
					StepBody& b = m_stepBodies[manifold.b];
					const std::span<Point> points = std::span(m_points).subspan(manifold.firstPoint, manifold.pointCount);

					// Friction first, because not overlapping matters more (Box2D). Both tangents together, so that the friction can be
					// limited to a circle.
					for (Point& point : points)
					{
						const float limit = manifold.friction * point.normal.impulse;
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
			}

			// Semi-implicit Euler: the new velocities move the dynamic bodies, which write their transforms and velocities back.
			void MoveBodies()
			{
				for (StepBody& step : m_stepBodies)
				{
					if (!step.dynamic)
					{
						continue;
					}
					Scene::Transform& transform = step.body->gameObject->transform;
					transform.position = step.shape.center + (step.velocity.linear + step.pseudoVelocity.linear) * c_fixedStepSeconds;
					transform.rotation = Integrate(step.rotation, step.velocity.angular + step.pseudoVelocity.angular, c_fixedStepSeconds);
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
			Math::Vector3 m_gravity = c_defaultGravity;
			float m_unsimulatedSeconds = 0.0f;
			std::vector<Pair> m_pairs;					// Of the last step, ascending by key.
			std::vector<ContactEvent> m_events;			// Of the steps of this frame, in order, until they are sent.
			std::vector<ContactListener*> m_listeners;	// Of the game object that an event is being sent to.

			// Lists of one step, kept so that their memory is reused.
			std::vector<StepBody> m_stepBodies;
			std::vector<Manifold> m_manifolds;
			std::vector<Point> m_points;
			std::vector<KeptPoint> m_keptPoints;	// Of the previous step until KeepImpulses.
			std::vector<Pair> m_stepPairs;
		};
	}

	std::unique_ptr<PhysicsModule> CreateImpulsePhysicsModule()
	{
		return std::make_unique<ImpulsePhysics>();
	}
}
