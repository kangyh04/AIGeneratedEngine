#include "NavigationLeaves.h"

#include "BehaviorTreeComponent.h"
#include "NavAgent.h"
#include "Sight.h"

#include "..\..\Math\Matrix4x4.h"
#include "..\..\Scene\Level.h"
#include "..\..\Scene\World.h"
#include "..\..\Scene\WorldSnapshot.h"

#include <cmath>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace AI
{
	namespace
	{
		constexpr Math::Vector3 c_origin = { 0.0f, 0.0f, 0.0f };
		constexpr char c_speed[] = "speed";

		Math::Vector3 WorldPosition(const Scene::GameObject& gameObject)
		{
			return Math::TransformPoint(c_origin, gameObject.transform.GetWorldMatrix());
		}

		template <typename T>
		T& Require(Scene::GameObject& gameObject, std::string_view leafType, std::string_view componentName)
		{
			if (T* const component = gameObject.GetComponent<T>())
			{
				return *component;
			}
			throw std::logic_error(std::format("The behavior tree leaf \"{}\" needs a {} on the game object \"{}\".", leafType, componentName,
				gameObject.name));
		}

		std::optional<std::string> CheckSpeed(const Parameters& parameters)
		{
			const float speed = parameters.Get<float>(c_speed);
			if (!(std::isfinite(speed) && speed > 0.0f))
			{
				return std::format("\"speed\" is {}, which is not finite and more than 0", speed);
			}
			return std::nullopt;
		}

		Status ToStatus(MoveStatus status)
		{
			switch (status)
			{
			case MoveStatus::Moving:
				return Status::Running;
			case MoveStatus::Arrived:
				return Status::Success;
			case MoveStatus::NoPath:
			case MoveStatus::Canceled:
				break;
			}
			return Status::Failure;
		}

		class CanSeeLeaf final : public Leaf
		{
		public:
			CanSeeLeaf(Scene::GameObject& gameObject, const Parameters& parameters) :
				m_gameObject(gameObject),
				m_seen(parameters.GetKey<Math::Vector3>("seen"))
			{
				GetSight();
			}

			Status Tick(Blackboard& blackboard) override
			{
				const Sight& sight = GetSight();
				if (!sight.CanSeeTarget())
				{
					return Status::Failure;
				}
				const Math::Vector3 target = WorldPosition(*sight.target);
				blackboard.Set(m_seen, { target.x, WorldPosition(m_gameObject).y, target.z });
				return Status::Success;
			}

		private:
			const Sight& GetSight() const
			{
				return Require<Sight>(m_gameObject, "canSee", "Sight");
			}

			Scene::GameObject& m_gameObject;
			Key<Math::Vector3> m_seen;
		};

		// Asks the NavAgent of its game object to move, and stops its own request when halted.
		class MoveLeaf : public Leaf
		{
		public:
			void Halt() noexcept override
			{
				StopRequest();
			}

			void SaveState(Json::Object& state, const Scene::StateWriter&) const override
			{
				state.push_back({ "request", m_request });
			}

			void LoadState(const Json::Object& state, const Scene::StateReader& reader) override
			{
				if (!state.empty())
				{
					m_request = reader.GetNumber<uint64_t>(state, "request");
				}
			}

		protected:
			MoveLeaf(Scene::GameObject& gameObject, std::string_view type, const Parameters& parameters) :
				m_gameObject(gameObject),
				m_type(type),
				m_speed(parameters.Get<float>(c_speed))
			{
				GetAgent();
			}

			// Replaces its own request.
			Status Request(const Math::Vector3& destination)
			{
				m_request = GetAgent().SetDestination(destination, m_speed);
				return Follow();
			}

			// The status of its request, which it forgets once it ends.
			Status Follow()
			{
				const Status status = ToStatus(GetAgent().GetStatus(m_request));
				if (status != Status::Running)
				{
					m_request = 0;
				}
				return status;
			}

			void StopRequest() noexcept
			{
				if (m_request == 0)
				{
					return;
				}
				if (NavAgent* const agent = m_gameObject.GetComponent<NavAgent>())
				{
					agent->Stop(m_request);
				}
				m_request = 0;
			}

			bool HasRequest() const
			{
				return m_request != 0;
			}

			Scene::GameObject& m_gameObject;

		private:
			NavAgent& GetAgent() const
			{
				return Require<NavAgent>(m_gameObject, m_type, "NavAgent");
			}

			std::string_view m_type;	// A literal.
			float m_speed;
			uint64_t m_request = 0;	// 0 for none.
		};

		class MoveToLeaf final : public MoveLeaf
		{
		public:
			MoveToLeaf(Scene::GameObject& gameObject, const Parameters& parameters) :
				MoveLeaf(gameObject, "moveTo", parameters),
				m_destination(parameters.GetKey<Math::Vector3>("destination"))
			{
			}

			Status Tick(Blackboard& blackboard) override
			{
				if (HasRequest())
				{
					return Follow();
				}
				const std::optional<Math::Vector3> destination = blackboard.Get(m_destination);
				return destination ? Request(*destination) : Status::Failure;
			}

		private:
			Key<Math::Vector3> m_destination;
		};

		class ChaseLeaf final : public MoveLeaf
		{
		public:
			ChaseLeaf(Scene::GameObject& gameObject, const Parameters& parameters) :
				MoveLeaf(gameObject, "chase", parameters),
				m_target(parameters.GetKey<Math::Vector3>("target"))
			{
			}

			Status Tick(Blackboard& blackboard) override
			{
				const std::optional<Math::Vector3> target = blackboard.Get(m_target);
				if (!target)
				{
					StopRequest();
					return Status::Failure;
				}
				return Request(*target);
			}

		private:
			Key<Math::Vector3> m_target;
		};

		class PatrolLeaf final : public MoveLeaf
		{
		public:
			PatrolLeaf(Scene::GameObject& gameObject, const Parameters& parameters) :
				MoveLeaf(gameObject, "patrol", parameters)
			{
			}

			Status Tick(Blackboard&) override
			{
				if (!HasRequest() && m_waypoint == nullptr)
				{
					m_waypoint = FindNearestWaypoint();
					if (m_waypoint == nullptr)
					{
						return Status::Failure;
					}
				}
				// A request arrives at once when the agent stands at the waypoint.
				const Status status = HasRequest() ? Follow() : Request(WorldPosition(*m_waypoint));
				if (status != Status::Success)
				{
					return status;
				}
				Scene::GameObject* const next = Require<Waypoint>(*m_waypoint, "patrol", "Waypoint").next;
				if (next == nullptr)
				{
					m_waypoint = nullptr;
					return Status::Success;
				}
				Require<Waypoint>(*next, "patrol", "Waypoint");
				m_waypoint = next;
				// At a next waypoint where it stands, it goes on from there on the next tick.
				const Status nextStatus = Request(WorldPosition(*next));
				return nextStatus == Status::Success ? Status::Running : nextStatus;
			}

			void SaveState(Json::Object& state, const Scene::StateWriter& writer) const override
			{
				MoveLeaf::SaveState(state, writer);
				state.push_back({ "waypoint", writer.Reference(m_waypoint) });
			}

			void LoadState(const Json::Object& state, const Scene::StateReader& reader) override
			{
				MoveLeaf::LoadState(state, reader);
				if (!state.empty())
				{
					m_waypoint = reader.GetReference<Scene::GameObject>(state, "waypoint");
				}
			}

		private:
			Scene::GameObject* FindNearestWaypoint() const
			{
				const Math::Vector3 position = WorldPosition(m_gameObject);
				Scene::GameObject* nearest = nullptr;
				float nearestDistance = std::numeric_limits<float>::infinity();
				for (const std::unique_ptr<Scene::GameObject>& gameObject : m_gameObject.GetLevel().GetGameObjects())
				{
					const Waypoint* const waypoint = gameObject->GetComponent<Waypoint>();
					if (waypoint == nullptr || !Scene::World::CanTick(*waypoint))
					{
						continue;
					}
					const float distance = Math::Length(WorldPosition(*gameObject) - position);
					if (distance < nearestDistance)
					{
						nearest = gameObject.get();
						nearestDistance = distance;
					}
				}
				return nearest;
			}

			Scene::GameObject* m_waypoint = nullptr;	// That it goes to, or nullptr before it picks the first.
		};
	}

	void RegisterNavigationLeaves(GameObjectLeafTypes& leafTypes)
	{
		leafTypes.Register("canSee", { { "seen", ValueType::Vector3, true } }, {},
			[](Scene::GameObject& gameObject, const Parameters& parameters) { return std::make_unique<CanSeeLeaf>(gameObject, parameters); });
		leafTypes.Register("moveTo", { { "destination", ValueType::Vector3, true }, { c_speed, ValueType::Float, false } }, CheckSpeed,
			[](Scene::GameObject& gameObject, const Parameters& parameters) { return std::make_unique<MoveToLeaf>(gameObject, parameters); });
		leafTypes.Register("chase", { { "target", ValueType::Vector3, true }, { c_speed, ValueType::Float, false } }, CheckSpeed,
			[](Scene::GameObject& gameObject, const Parameters& parameters) { return std::make_unique<ChaseLeaf>(gameObject, parameters); });
		leafTypes.Register("patrol", { { c_speed, ValueType::Float, false } }, CheckSpeed,
			[](Scene::GameObject& gameObject, const Parameters& parameters) { return std::make_unique<PatrolLeaf>(gameObject, parameters); });
	}
}
