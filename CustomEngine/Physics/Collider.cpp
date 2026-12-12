#include "Collider.h"

#include "PhysicsModule.h"

#include "..\Scene\World.h"

#include <utility>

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

	void PhysicsModule::SetCollisionMesh(MeshCollider& collider, std::shared_ptr<const CollisionMesh> mesh)
	{
		collider.m_collisionMesh = std::move(mesh);
	}
}
