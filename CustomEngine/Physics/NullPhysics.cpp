#include "PhysicsModule.h"

#include "CharacterController.h"

namespace Physics
{
	namespace
	{
		// Takes the place of the physics module: bodies keep their transforms and velocities, and nothing collides.
		class NullPhysics : public PhysicsModule
		{
		public:
			void SetGravity(const Math::Vector3&) override {}
			void SetLayersCollide(int32_t, int32_t, bool) override {}

			std::optional<RaycastHit> Raycast(const Math::Vector3&, const Math::Vector3&, float, uint32_t) const override
			{
				return std::nullopt;
			}

			std::optional<SweepHit> SweepSphere(const Math::Vector3&, float, const Math::Vector3&, float, uint32_t, const Collider*) const override
			{
				return std::nullopt;
			}

			std::optional<SweepHit> SweepCapsule(const Math::Vector3&, const Math::Vector3&, float, const Math::Vector3&, float, uint32_t,
				const Collider*) const override
			{
				return std::nullopt;
			}

			std::optional<SweepHit> SweepBox(const Math::Vector3&, const Math::Vector3&, const Math::Quaternion&, const Math::Vector3&, float,
				uint32_t, const Collider*) const override
			{
				return std::nullopt;
			}

		private:
			void AddRigidbody(Rigidbody&) override {}
			void RemoveRigidbody(Rigidbody&) override {}
			void AddCollider(Collider&) override {}
			void RemoveCollider(Collider&) override {}

			ControllerCollisions MoveController(CharacterController&, const Math::Vector3&) override
			{
				return {};
			}
		};
	}

	std::unique_ptr<PhysicsModule> CreateNullPhysicsModule(BroadPhaseKind, const std::filesystem::path&)
	{
		return std::make_unique<NullPhysics>();
	}
}
