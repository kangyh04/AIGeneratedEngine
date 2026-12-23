#include "Sight.h"

#include "..\..\Math\Matrix4x4.h"
#include "..\..\Physics\Collider.h"
#include "..\..\Scene\Level.h"
#include "..\..\Scene\World.h"

#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <stdexcept>

namespace AI
{
	namespace
	{
		constexpr Math::Vector3 c_origin = { 0.0f, 0.0f, 0.0f };
		constexpr Math::Vector3 c_forward = { 0.0f, 0.0f, 1.0f };
		constexpr float c_fullTurn = 2.0f * std::numbers::pi_v<float>;
	}

	bool Sight::CanSeeTarget() const
	{
		const Scene::GameObject& gameObject = GetGameObject();
		if (!(std::isfinite(range) && range >= 0.0f))
		{
			throw std::invalid_argument(std::format("The game object \"{}\" has a Sight with the range {}, which is not finite and 0 or more.",
				gameObject.name, range));
		}
		if (!(fieldOfView >= 0.0f && fieldOfView <= c_fullTurn))
		{
			throw std::invalid_argument(std::format("The game object \"{}\" has a Sight with the field of view {}, which is not from 0 to 2 pi.",
				gameObject.name, fieldOfView));
		}
		if (!std::isfinite(eyeHeight))
		{
			throw std::invalid_argument(std::format("The game object \"{}\" has a Sight with the eye height {}, which is not finite.",
				gameObject.name, eyeHeight));
		}
		if (!enabled || target == nullptr)
		{
			return false;
		}
		const Physics::PhysicsModule& physics = gameObject.GetLevel().GetWorld().GetModule<Physics::PhysicsModule>();

		const Math::Matrix4x4 world = gameObject.transform.GetWorldMatrix();
		const Math::Vector3 eye = Math::TransformPoint(c_origin, world) + Math::Vector3{ 0.0f, eyeHeight, 0.0f };
		const Math::Vector3 toTarget = Math::TransformPoint(c_origin, target->transform.GetWorldMatrix()) - eye;
		const float distance = Math::Length(toTarget);
		if (!(distance <= range))
		{
			return false;
		}
		if (distance == 0.0f)
		{
			return true;
		}
		const Math::Vector3 direction = toTarget / distance;
		const Math::Vector3 forward = Math::Normalize(Math::TransformDirection(c_forward, world));
		if (!(Math::Dot(forward, direction) >= std::cos(fieldOfView / 2.0f)))
		{
			return false;
		}
		const std::optional<Physics::RaycastHit> hit = physics.Raycast(eye, direction, distance, layerMask);
		return !hit || &hit->collider->GetGameObject() == target;
	}
}
