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
			if (shape.type != Physics::ShapeType::Box)
			{
				const Spatial::Bounds bounds = Physics::GetBounds(shape);
				const Math::Vector3 outside = { std::max({ bounds.min.x - point.x, 0.0f, point.x - bounds.max.x }),
					std::max({ bounds.min.y - point.y, 0.0f, point.y - bounds.max.y }), std::max({ bounds.min.z - point.z, 0.0f, point.z - bounds.max.z }) };
				return Math::Length(outside);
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

	void CollectColliders(const Scene::World& world, std::vector<Collider>& colliders)
	{
		std::vector<Physics::Placement> placements;
		for (const std::unique_ptr<Scene::Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
			{
				const Physics::Collider* const collider = gameObject->GetComponent<Physics::Collider>();
				if (collider == nullptr || !collider->enabled || collider->trigger || !gameObject->IsActiveInHierarchy())
				{
					continue;
				}
				const Physics::MeshCollider* const meshCollider = dynamic_cast<const Physics::MeshCollider*>(collider);
				const Physics::CollisionMesh* const mesh = meshCollider != nullptr ? meshCollider->GetCollisionMesh() : nullptr;
				if (meshCollider != nullptr && mesh == nullptr)
				{
					continue;
				}
				Physics::GetPlacements(*collider, placements);
				for (const Physics::Placement& placement : placements)
				{
					const Physics::Shape shape = Physics::GetWorldShape(*collider, placement);
					// shortcut: the particle shader knows no capsules; give it them if particles should bounce off characters.
					if (shape.type != Physics::ShapeType::Capsule)
					{
						colliders.push_back({ shape, mesh });
					}
				}
			}
		}
	}

	void SelectNearest(std::span<const Collider> colliders, const Math::Vector3& point, std::vector<Collider>& nearest)
	{
		if (colliders.size() <= c_maxColliders)
		{
			nearest.assign(colliders.begin(), colliders.end());
			return;
		}
		// Each distance once; the index after it keeps colliders at the same distance in their order.
		std::vector<std::pair<float, size_t>> distances(colliders.size());
		for (size_t i = 0; i < colliders.size(); i++)
		{
			distances[i] = { Distance(colliders[i].shape, point), i };
		}
		std::ranges::partial_sort(distances, distances.begin() + c_maxColliders);
		nearest.clear();
		for (size_t i = 0; i < c_maxColliders; i++)
		{
			nearest.push_back(colliders[distances[i].second]);
		}
	}
}
