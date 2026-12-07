#include "Collider.h"

#include "PhysicsModule.h"

#include "..\Scene\World.h"

namespace Physics
{
	void Collider::Start()
	{
		PhysicsModule& physics = GetGameObject().GetLevel().GetWorld().GetModule<PhysicsModule>();
		physics.AddCollider(*this);
		m_physics = &physics;
	}

	// The world calls it also when Start threw before the collider was added.
	void Collider::OnDestroy()
	{
		if (m_physics != nullptr)
		{
			m_physics->RemoveCollider(*this);
			m_physics = nullptr;
		}
	}
}
