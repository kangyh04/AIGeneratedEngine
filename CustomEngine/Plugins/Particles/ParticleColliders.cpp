#include "ParticleColliders.h"

#include "..\..\Physics\Collider.h"
#include "..\..\Scene\World.h"

#include <algorithm>
#include <cmath>

namespace Particles
{
	namespace
	{
		float Distance(const Physics::Shape& shape, const Math::Vector3& point)
		{
			const Math::Vector3 offset = point - shape.center;
			if (shape.type == Physics::ShapeType::Sphere)
			{
				return std::max(Math::Length(offset) - shape.radius, 0.0f);
			}
			float squared = 0.0f;
			for (size_t axis = 0; axis < shape.axes.size(); axis++)
			{
				const float outside = std::abs(Math::Dot(offset, shape.axes[axis])) - shape.halfExtents[axis];
				if (outside > 0.0f)
				{
					squared += outside * outside;
				}
			}
			return std::sqrt(squared);
		}
	}

	void CollectColliders(const Scene::World& world, std::vector<Physics::Shape>& shapes)
	{
		for (const std::unique_ptr<Scene::Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
			{
				const Physics::Collider* const collider = gameObject->GetComponent<Physics::Collider>();
				if (collider == nullptr || collider->trigger || !gameObject->IsActiveInHierarchy())
				{
					continue;
				}
				shapes.push_back(Physics::GetWorldShape(*collider));
			}
		}
	}

	void SelectNearest(std::span<const Physics::Shape> shapes, const Math::Vector3& point, std::vector<Physics::Shape>& nearest)
	{
		nearest.assign(shapes.begin(), shapes.end());
		if (nearest.size() <= c_maxColliders)
		{
			return;
		}
		std::ranges::stable_sort(nearest, {}, [&](const Physics::Shape& shape) { return Distance(shape, point); });
		nearest.resize(c_maxColliders);
	}
}
