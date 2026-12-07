#include "Rigidbody.h"

#include "PhysicsModule.h"

#include "..\Scene\World.h"

namespace Physics
{
	void Rigidbody::Start()
	{
		PhysicsModule& physics = GetGameObject().GetLevel().GetWorld().GetModule<PhysicsModule>();
		physics.AddRigidbody(*this);
		m_physics = &physics;
	}

	// The world calls it also when Start threw before the rigidbody was added.
	void Rigidbody::OnDestroy()
	{
		if (m_physics != nullptr)
		{
			m_physics->RemoveRigidbody(*this);
			m_physics = nullptr;
		}
	}
}
