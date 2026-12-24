#pragma once

#include "..\..\Scene\GameObject.h"

#include <cstdint>
#include <numbers>
#include <optional>
#include <vector>

namespace Navigation
{
	class NavMesh;
}

namespace AI
{
	class AIModule;

	// What became of a request of NavAgent::SetDestination.
	enum class MoveStatus
	{
		Moving,		// Along its path.
		Arrived,	// At the end of its path.
		NoPath,		// Not on the nav mesh, or no path joins the agent to the destination.
		Canceled,	// A later request replaced it, or NavAgent::Stop ended it.
	};

	// Moves its game object along paths of the nav mesh of its level (AIModule.h), which the AI module moves it on in Simulate: along
	// the ground at up to the speed of the request, speeding up and slowing down to stop at the end with the acceleration, and turning
	// about the y axis toward where it moves, its local +z axis forward. While where it goes is more than turnInPlaceAngle off its
	// forward axis it does not walk but stands and turns, after slowing down if it was walking. It turns the shorter way, and straight
	// back always toward the smaller yaw: from -x to +x over -z. Its height follows the nav mesh but changes in a frame by at
	// most maxClimb of the nav mesh for each cellSize that it moves along the ground, and never by more than maxClimb, so that the
	// height of the mesh, which can jump near the edges of its polygons, does not throw it up or down. The game object has to be a
	// root, and a Rigidbody on it kinematic, so that physics follows the moves (Rigidbody.h); the AI module throws std::logic_error
	// when it would move an agent that breaks this, and std::invalid_argument for a property out of its range. The path and the
	// requests are not saved in levels, only the properties.
	CLASS()
	class NavAgent : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void OnDestroy() override;
		void SaveState(Json::Object& state, const Scene::StateWriter& writer) const override;
		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override;

		// Finds a path now to the point of the nav mesh nearest to the destination within destinationSearch around it, replacing the
		// request before, and returns the id of the new request, larger than the ids before. The agent keeps its speed into the new
		// path; without one it slows down to a stop along the path it was on. Throws std::invalid_argument for a destination that is
		// not finite or a speed that is not finite and more than 0, and std::logic_error before Start.
		uint64_t SetDestination(const Math::Vector3& destination, float speed);

		// Throws std::invalid_argument for an id that this agent did not return.
		MoveStatus GetStatus(uint64_t request) const;

		// Cancels the request if the agent follows it, and does nothing otherwise, so that whoever asked stops only what it asked for.
		// The agent slows down to a stop along its path.
		void Stop(uint64_t request) noexcept;

		// Meters per second along the ground.
		float GetSpeed() const { return m_speed; }

		// Meters along the ground from where it is to the end of the path that it is on, also while it slows down to a stop on it; 0
		// without a path.
		float GetRemainingDistance() const;

		PROPERTY() float acceleration = 2.0f;	// Meters per second squared, more than 0.
		PROPERTY() float angularSpeed = 2.0f * std::numbers::pi_v<float>;	// Radians per second, more than 0.
		PROPERTY() float turnInPlaceAngle = std::numbers::pi_v<float>;	// Radians, more than 0; from pi on it always turns as it walks.
		PROPERTY() Math::Vector3 destinationSearch = { 0.5f, 0.5f, 0.5f };	// Half extents in meters, each 0 or more.

	private:
		friend class AIModule;

		void Move(float deltaSeconds);

		// A path of the nav mesh from where it is to the destination of a request, or nothing.
		std::optional<std::vector<Math::Vector3>> FindPath(const Navigation::NavMesh& navMesh, const Math::Vector3& destination) const;
		// Takes the path for the last request, or slows down to a stop along the path it was on without one.
		void Follow(std::optional<std::vector<Math::Vector3>> path, float speed) noexcept;

		AIModule* m_ai = nullptr;	// Set once Start has added the agent.
		std::vector<Math::Vector3> m_path;	// From where it found the path; empty once it stands.
		size_t m_nextCorner = 0;	// Of m_path, which it goes to.
		Math::Vector3 m_destination = {};	// Of the last request, as it was asked for.
		uint64_t m_lastRequest = 0;
		MoveStatus m_status = MoveStatus::Canceled;	// Of the last request.
		STATE() float m_maxSpeed = 0.0f;	// Of the request that it follows, 0 while it slows down to stop.
		STATE() float m_speed = 0.0f;
	};

	// Keeps the middles of agents out of a circle seen from above around the world position of its game object, which can have a parent
	// and whose scale does not count (Navigation::Exclusion). A nav mesh takes the exclusions that World would update when it is built
	// (AIModule.h), so enabling, moving or resizing one has an effect from the next AIModule::RebuildNavMesh on.
	CLASS()
	class NavExclusion : public Scene::Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() float radius = 1.0f;	// Meters, more than 0, or building the nav mesh throws std::invalid_argument.
	};
}
