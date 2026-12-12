#include "CharacterController.h"

#include "PhysicsModule.h"

#include "..\Scene\WorldSnapshot.h"

#include <format>
#include <stdexcept>

namespace Physics
{
	ControllerCollisions CharacterController::Move(const Math::Vector3& displacement)
	{
		if (m_physics == nullptr)
		{
			throw std::logic_error(std::format("The CharacterController of the game object \"{}\" moves before Start or after OnDestroy.",
				GetGameObject().name));
		}
		m_collisions = m_physics->MoveController(*this, displacement);
		return m_collisions;
	}

	void CharacterController::SaveState(Json::Object& state, const Scene::StateWriter&) const
	{
		state.push_back({ "below", m_collisions.below });
		state.push_back({ "sides", m_collisions.sides });
		state.push_back({ "above", m_collisions.above });
	}

	void CharacterController::LoadState(const Json::Object& state, const Scene::StateReader& reader)
	{
		Collider::LoadState(state, reader);
		if (!state.empty())
		{
			m_collisions = { reader.GetBool(state, "below"), reader.GetBool(state, "sides"), reader.GetBool(state, "above") };
		}
	}
}
