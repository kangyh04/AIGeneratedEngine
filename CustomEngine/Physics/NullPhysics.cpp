#include "PhysicsModule.h"

namespace Physics
{
	namespace
	{
		// Takes the place of the physics module: bodies keep their transforms and velocities, and nothing collides.
		class NullPhysics : public PhysicsModule
		{
		public:
			void SetGravity(const Math::Vector3&) override {}

			std::optional<RaycastHit> Raycast(const Math::Vector3&, const Math::Vector3&, float) const override
			{
				return std::nullopt;
			}

		private:
			void AddRigidbody(Rigidbody&) override {}
			void RemoveRigidbody(Rigidbody&) override {}
			void AddCollider(Collider&) override {}
			void RemoveCollider(Collider&) override {}
		};
	}

	std::unique_ptr<PhysicsModule> CreateNullPhysicsModule()
	{
		return std::make_unique<NullPhysics>();
	}
}
