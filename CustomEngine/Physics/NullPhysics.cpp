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
			explicit NullPhysics(BroadPhaseKind broadPhase) : m_broadPhase(broadPhase) {}

			PhysicsStats GetStats() const override
			{
				return { m_broadPhase, 0, 0.0f };
			}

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

			void OverlapSphere(const Math::Vector3&, float, uint32_t, std::vector<Collider*>& colliders) const override
			{
				colliders.clear();
			}

			void OverlapBox(const Math::Vector3&, const Math::Vector3&, const Math::Quaternion&, uint32_t, std::vector<Collider*>& colliders) const override
			{
				colliders.clear();
			}

			void OverlapCapsule(const Math::Vector3&, const Math::Vector3&, float, uint32_t, std::vector<Collider*>& colliders) const override
			{
				colliders.clear();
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

			BroadPhaseKind m_broadPhase;
		};
	}

	std::unique_ptr<PhysicsModule> CreateNullPhysicsModule(BroadPhaseKind broadPhase, const std::filesystem::path&)
	{
		return std::make_unique<NullPhysics>(broadPhase);
	}
}
