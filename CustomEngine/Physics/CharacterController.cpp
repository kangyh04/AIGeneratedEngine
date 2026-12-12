#include "CharacterController.h"

#include "PhysicsModule.h"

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
}
