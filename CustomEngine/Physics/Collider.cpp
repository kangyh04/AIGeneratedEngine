#include "Collider.h"

#include "PhysicsModule.h"

#include "..\Scene\World.h"
#include "..\Scene\WorldSnapshot.h"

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

	// The physics module takes the collider back with its own state (PhysicsModule::LoadState).
	void Collider::LoadState(const Json::Object&, const Scene::StateReader& reader)
	{
		m_physics = HasStarted() ? &reader.GetWorld().GetModule<PhysicsModule>() : nullptr;
	}

	void PhysicsModule::SetCollisionMesh(MeshCollider& collider, std::shared_ptr<const CollisionMesh> mesh)
	{
		collider.m_collisionMesh = std::move(mesh);
	}
}
