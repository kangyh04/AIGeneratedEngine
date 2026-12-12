#include "Rigidbody.h"

#include "PhysicsModule.h"

#include "..\Scene\World.h"
#include "..\Scene\WorldSnapshot.h"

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

	// The physics module takes the rigidbody back with its own state (PhysicsModule::LoadState).
	void Rigidbody::LoadState(const Json::Object&, const Scene::StateReader& reader)
	{
		m_physics = HasStarted() ? &reader.GetWorld().GetModule<PhysicsModule>() : nullptr;
	}
}
