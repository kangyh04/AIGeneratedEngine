#include "NavAgent.h"

#include "AIModule.h"

#include "..\..\Physics\Rigidbody.h"
#include "..\..\Scene\Level.h"
#include "..\..\Scene\World.h"
#include "..\..\Scene\WorldSnapshot.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace AI
{
	namespace
	{
		constexpr Math::Vector3 c_forward = { 0.0f, 0.0f, 1.0f };
		constexpr Math::Vector3 c_up = { 0.0f, 1.0f, 0.0f };
		constexpr float c_halfTurn = std::numbers::pi_v<float>;
		constexpr float c_fullTurn = 2.0f * c_halfTurn;
		// A turn this close to half a turn, in radians, is straight back, where rounding would pick the side.
		constexpr float c_straightBackTolerance = 0.01f;

		float DistanceAlongGround(const Math::Vector3& from, const Math::Vector3& to)
		{
			return std::hypot(to.x - from.x, to.z - from.z);
		}

		bool IsPositive(float value)
		{
			return std::isfinite(value) && value > 0.0f;
		}

		[[noreturn]] void ThrowInvalid(const Scene::GameObject& gameObject, std::string_view property, float value)
		{
			throw std::invalid_argument(std::format("The game object \"{}\" has a NavAgent with the {} {}, which is not finite and more than 0.",
				gameObject.name, property, value));
		}
	}

	void NavAgent::Start()
	{
		AIModule& ai = GetGameObject().GetLevel().GetWorld().GetModule<AIModule>();
		ai.AddAgent(*this);
		m_ai = &ai;
	}

	// The world calls it also when Start threw before the agent was added.
	void NavAgent::OnDestroy()
	{
		if (m_ai != nullptr)
		{
			m_ai->RemoveAgent(*this);
			m_ai = nullptr;
		}
	}

	void NavAgent::SaveState(Json::Object& state, const Scene::StateWriter&) const
	{
		Json::Array path;
		for (const Math::Vector3& corner : m_path)
		{
			path.push_back(Scene::StateWriter::Write(corner));
		}
		state.push_back({ "path", std::move(path) });
		state.push_back({ "nextCorner", m_nextCorner });
		state.push_back({ "destination", Scene::StateWriter::Write(m_destination) });
		state.push_back({ "lastRequest", m_lastRequest });
		state.push_back({ "status", static_cast<int32_t>(m_status) });
	}

	// The AI module takes the agent back with its own state (AIModule).
	void NavAgent::LoadState(const Json::Object& state, const Scene::StateReader& reader)
	{
		m_ai = HasStarted() ? &reader.GetWorld().GetModule<AIModule>() : nullptr;
		if (state.empty())
		{
			return;
		}
		const Json::Array& path = reader.GetArray(state, "path");
		m_path.clear();
		for (const Json::Value& corner : path)
		{
			m_path.push_back(reader.Vector3(corner, "path"));
		}
		m_nextCorner = reader.GetNumber<size_t>(state, "nextCorner");
		if (!m_path.empty() && m_nextCorner >= m_path.size())
		{
			reader.Fail(std::format("the next corner {} is not one of the {} of the path", m_nextCorner, m_path.size()));
		}
		// Snapshots without the destination have at least where the path to it ends.
		if (const Json::Value* const destination = Scene::StateReader::Find(state, "destination"))
		{
			m_destination = reader.Vector3(*destination, "destination");
		}
		else if (!m_path.empty())
		{
			m_destination = m_path.back();
		}
		m_lastRequest = reader.GetNumber<uint64_t>(state, "lastRequest");
		const int32_t status = reader.GetNumber<int32_t>(state, "status");
		if (status < static_cast<int32_t>(MoveStatus::Moving) || status > static_cast<int32_t>(MoveStatus::Canceled))
		{
			reader.Fail(std::format("the status {} is not a MoveStatus", status));
		}
		m_status = static_cast<MoveStatus>(status);
	}

	uint64_t NavAgent::SetDestination(const Math::Vector3& destination, float speed)
	{
		if (!IsPositive(speed))
		{
			throw std::invalid_argument(std::format("A NavAgent cannot move at {} m/s, which is not finite and more than 0.", speed));
		}
		const Scene::GameObject& gameObject = GetGameObject();
		if (m_ai == nullptr)
		{
			throw std::logic_error(std::format("The NavAgent of the game object \"{}\" was asked to move while it has not started.",
				gameObject.name));
		}

		std::optional<std::vector<Math::Vector3>> path = FindPath(m_ai->GetNavMesh(gameObject.GetLevel()), destination);
		m_lastRequest++;
		m_destination = destination;
		Follow(std::move(path), speed);
		return m_lastRequest;
	}

	std::optional<std::vector<Math::Vector3>> NavAgent::FindPath(const Navigation::NavMesh& navMesh, const Math::Vector3& destination) const
	{
		// Both throw std::invalid_argument for a point that is not finite, and FindNearestPoint for half extents out of their range.
		const std::optional<Math::Vector3> end = navMesh.FindNearestPoint(destination, destinationSearch);
		return end ? navMesh.FindPath(GetGameObject().transform.position, *end) : std::nullopt;
	}

	void NavAgent::Follow(std::optional<std::vector<Math::Vector3>> path, float speed) noexcept
	{
		if (!path)
		{
			m_status = MoveStatus::NoPath;
			m_maxSpeed = 0.0f;
			return;
		}
		// The path starts where the agent is, so it goes on to the next point.
		m_maxSpeed = speed;
		m_path = std::move(*path);
		m_nextCorner = 1;
		m_status = m_path.size() > m_nextCorner ? MoveStatus::Moving : MoveStatus::Arrived;
		if (m_status == MoveStatus::Arrived)
		{
			m_path.clear();
			m_speed = 0.0f;
		}
	}

	float NavAgent::GetRemainingDistance() const
	{
		if (m_path.empty())
		{
			return 0.0f;
		}
		float remaining = DistanceAlongGround(GetGameObject().transform.position, m_path[m_nextCorner]);
		for (size_t corner = m_nextCorner + 1; corner < m_path.size(); corner++)
		{
			remaining += DistanceAlongGround(m_path[corner - 1], m_path[corner]);
		}
		return remaining;
	}

	MoveStatus NavAgent::GetStatus(uint64_t request) const
	{
		if (request == 0 || request > m_lastRequest)
		{
			throw std::invalid_argument(std::format("The NavAgent of the game object \"{}\" returned no request {}.", GetGameObject().name,
				request));
		}
		return request == m_lastRequest ? m_status : MoveStatus::Canceled;
	}

	void NavAgent::Stop(uint64_t request) noexcept
	{
		if (request != m_lastRequest || m_status != MoveStatus::Moving)
		{
			return;
		}
		m_status = MoveStatus::Canceled;
		m_maxSpeed = 0.0f;
	}

	void NavAgent::Move(float deltaSeconds)
	{
		Scene::GameObject& gameObject = GetGameObject();
		Scene::Transform& transform = gameObject.transform;
		if (transform.GetParent() != nullptr)
		{
			throw std::logic_error(std::format("The game object \"{}\" has a NavAgent but has a parent. A NavAgent moves only game objects "
				"without a parent.", gameObject.name));
		}
		if (const Physics::Rigidbody* const body = gameObject.GetComponent<Physics::Rigidbody>();
			body != nullptr && body->enabled && !body->kinematic)
		{
			throw std::logic_error(std::format("The game object \"{}\" has a NavAgent and a Rigidbody that is not kinematic, which physics "
				"would move too.", gameObject.name));
		}
		if (!IsPositive(acceleration))
		{
			ThrowInvalid(gameObject, "acceleration", acceleration);
		}
		if (!IsPositive(angularSpeed))
		{
			ThrowInvalid(gameObject, "angular speed", angularSpeed);
		}
		if (!IsPositive(turnInPlaceAngle))
		{
			ThrowInvalid(gameObject, "turn in place angle", turnInPlaceAngle);
		}
		if (m_path.empty())
		{
			return;
		}

		const Math::Vector3 forward = Math::Rotate(c_forward, transform.rotation);
		const float yaw = std::atan2(forward.x, forward.z);
		// The shorter turn toward a direction along the ground, from -pi to pi.
		const auto getTurn = [yaw](float x, float z) { return std::remainder(std::atan2(x, z) - yaw, c_fullTurn); };
		const float nextX = m_path[m_nextCorner].x - transform.position.x;
		const float nextZ = m_path[m_nextCorner].z - transform.position.z;
		const bool turnsInPlace = (nextX != 0.0f || nextZ != 0.0f) && std::abs(getTurn(nextX, nextZ)) > turnInPlaceAngle;

		// Slows down to stop where the rest of the path ends, or as soon as it can while it follows no request.
		const float remaining = GetRemainingDistance();
		// Slowing down by speedChange in each frame from a speed v covers v * v / (2 * acceleration) + v * deltaSeconds / 2, which
		// this speed makes the rest of the path, so that the agent arrives as slow as one frame of slowing down.
		const float speedChange = acceleration * deltaSeconds;
		const float halfChange = 0.5f * speedChange;
		const float stoppingSpeed = std::sqrt(halfChange * halfChange + 2.0f * acceleration * remaining) - halfChange;
		const float targetSpeed = turnsInPlace ? 0.0f : std::min(m_maxSpeed, stoppingSpeed);
		m_speed = m_speed < targetSpeed ? std::min(targetSpeed, m_speed + speedChange) : std::max(targetSpeed, m_speed - speedChange);
		if (m_speed == 0.0f && m_maxSpeed == 0.0f)
		{
			m_path.clear();
			return;
		}

		float x = transform.position.x;
		float z = transform.position.z;
		float step = m_speed * deltaSeconds;
		float moved = 0.0f;
		float headingX = 0.0f;
		float headingZ = 0.0f;
		while (m_nextCorner < m_path.size())
		{
			const Math::Vector3& corner = m_path[m_nextCorner];
			const float distance = std::hypot(corner.x - x, corner.z - z);
			if (distance > 0.0f)
			{
				headingX = corner.x - x;
				headingZ = corner.z - z;
			}
			if (distance > step)
			{
				x += headingX * (step / distance);
				z += headingZ * (step / distance);
				moved += step;
				break;
			}
			x = corner.x;
			z = corner.z;
			step -= distance;
			moved += distance;
			m_nextCorner++;
		}

		if (moved > 0.0f)
		{
			const Navigation::Settings& settings = m_ai->GetNavMeshSettings();
			const Navigation::NavMesh& navMesh = m_ai->GetNavMesh(gameObject.GetLevel());
			float y = transform.position.y;
			// Where FindPath takes a point to be on the mesh.
			const Math::Vector3 searchExtents = { settings.cellSize, settings.agentHeight, settings.cellSize };
			if (const std::optional<Math::Vector3> ground = navMesh.FindNearestPoint({ x, y, z }, searchExtents))
			{
				// As steep as the nav mesh lets a walkable surface be: maxClimb between columns of the grid.
				const float limit = std::min(settings.maxClimb, moved * settings.maxClimb / settings.cellSize);
				y = std::clamp(ground->y, y - limit, y + limit);
			}
			transform.position = { x, y, z };
		}
		if (moved > 0.0f || turnsInPlace)
		{
			const float maxTurn = angularSpeed * deltaSeconds;
			float turn = getTurn(headingX, headingZ);
			if (turn > c_halfTurn - c_straightBackTolerance)
			{
				turn -= c_fullTurn;
			}
			transform.rotation = Math::QuaternionFromAxisAngle(c_up, yaw + std::clamp(turn, -maxTurn, maxTurn));
		}

		if (m_nextCorner == m_path.size())
		{
			if (m_status == MoveStatus::Moving)
			{
				m_status = MoveStatus::Arrived;
			}
			m_path.clear();
			m_speed = 0.0f;
		}
	}
}
