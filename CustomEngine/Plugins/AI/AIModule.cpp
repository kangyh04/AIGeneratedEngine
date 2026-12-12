#include "AIModule.h"

#include "BehaviorTreeComponent.h"
#include "NavAgent.h"

#include "..\..\Json\Json.h"
#include "..\..\Physics\Collider.h"
#include "..\..\Physics\Collision.h"
#include "..\..\Physics\Rigidbody.h"
#include "..\..\Scene\AssetPath.h"
#include "..\..\Scene\Level.h"
#include "..\..\Scene\World.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>

namespace AI
{
	namespace
	{
		constexpr float c_half = 0.5f;

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}

		// The text of a file of at most Json::c_maxTextBytes.
		std::string ReadTreeFile(const std::filesystem::path& path)
		{
			// Each step does nothing on a stream that failed before, so one check at the end covers them all.
			std::ifstream file(path, std::ios::binary | std::ios::ate);
			const std::streamoff size = file.tellg();
			if (size > static_cast<std::streamoff>(Json::c_maxTextBytes))
			{
				throw std::runtime_error(std::format("Cannot read the behavior tree file {}: it has {} bytes, more than the {} that JSON reading "
					"allows.", Utf8(path), size, Json::c_maxTextBytes));
			}
			std::string text(size > 0 ? static_cast<size_t>(size) : 0, '\0');
			file.seekg(0);
			file.read(text.data(), static_cast<std::streamsize>(text.size()));
			if (!file)
			{
				throw std::runtime_error(std::format("Cannot read the behavior tree file {}.", Utf8(path)));
			}
			return text;
		}

		class WorldAI final : public AIModule
		{
		public:
			WorldAI(const Scene::World& world, std::filesystem::path assetRoot, const Navigation::Settings& navMesh, GameObjectLeafTypes leafTypes) :
				m_world(world),
				m_assetRoot(std::move(assetRoot)),
				m_settings(navMesh),
				m_leafTypes(std::move(leafTypes))
			{
				// Checks the settings now rather than when the first agent starts.
				static_cast<void>(Navigation::NavMesh(m_settings, {}, {}, {}));
			}

			std::shared_ptr<const TreeAsset> LoadTree(std::string_view path) override
			{
				auto found = m_trees.find(path);
				if (found == m_trees.end())
				{
					const std::filesystem::path file = Scene::AssetFilePath(m_assetRoot, path);
					std::shared_ptr<const TreeAsset> asset = TreeAsset::Load(ReadTreeFile(file), std::format("Behavior tree file {}", Utf8(file)),
						m_leafTypes);
					found = m_trees.emplace(std::string(path), std::move(asset)).first;
				}
				return found->second;
			}

			const GameObjectLeafTypes& GetLeafTypes() const override
			{
				return m_leafTypes;
			}

			void Simulate(float deltaSeconds) override
			{
				for (BehaviorTreeComponent* const component : m_treeComponents)
				{
					if (Scene::World::CanTick(*component))
					{
						TickTree(*component);
					}
				}
				for (NavAgent* const agent : m_agents)
				{
					if (Scene::World::CanTick(*agent))
					{
						MoveAgent(*agent, deltaSeconds);
					}
				}
			}

			// A removed level leaves its nav mesh here, so that a level added later at the same address gets its own.
			void EndUpdate() override
			{
				const std::span<const std::unique_ptr<Scene::Level>> levels = m_world.GetLevels();
				std::erase_if(m_navMeshes, [levels](const auto& entry)
				{
					return std::ranges::none_of(levels, [&entry](const std::unique_ptr<Scene::Level>& level) { return level.get() == entry.first; });
				});
			}

		private:
			void AddTree(BehaviorTreeComponent& component) override
			{
				m_treeComponents.push_back(&component);
			}

			void RemoveTree(BehaviorTreeComponent& component) override
			{
				std::erase(m_treeComponents, &component);
			}

			void AddAgent(NavAgent& agent) override
			{
				const Scene::Level& level = agent.GetGameObject().GetLevel();
				if (!m_navMeshes.contains(&level))
				{
					const NavMeshShapes shapes = CollectNavMeshShapes(level);
					m_navMeshes.try_emplace(&level, m_settings, shapes.boxes, shapes.spheres, shapes.triangles);
				}
				m_agents.push_back(&agent);
			}

			void RemoveAgent(NavAgent& agent) override
			{
				std::erase(m_agents, &agent);
			}

			const Navigation::NavMesh& GetNavMesh(const Scene::Level& level) const override
			{
				const auto found = m_navMeshes.find(&level);
				if (found == m_navMeshes.end())
				{
					throw std::logic_error("A level without a started NavAgent has no nav mesh.");
				}
				return found->second;
			}

			const Navigation::Settings& GetNavMeshSettings() const override
			{
				return m_settings;
			}

			const Scene::World& m_world;
			const std::filesystem::path m_assetRoot;
			const Navigation::Settings m_settings;
			const GameObjectLeafTypes m_leafTypes;
			std::map<std::string, std::shared_ptr<const TreeAsset>, std::less<>> m_trees;	// By asset path.
			std::map<const Scene::Level*, Navigation::NavMesh> m_navMeshes;
			std::vector<BehaviorTreeComponent*> m_treeComponents;	// In the order they started.
			std::vector<NavAgent*> m_agents;	// In the order they started.
		};
	}

	NavMeshShapes CollectNavMeshShapes(const Scene::Level& level)
	{
		NavMeshShapes shapes;
		for (const std::unique_ptr<Scene::GameObject>& gameObject : level.GetGameObjects())
		{
			if (gameObject->GetComponent<Physics::Rigidbody>() != nullptr)
			{
				continue;
			}
			const Scene::Transform& transform = gameObject->transform;
			for (const std::unique_ptr<Scene::Component>& component : gameObject->GetComponents())
			{
				const Physics::Collider* const collider = dynamic_cast<const Physics::Collider*>(component.get());
				if (collider == nullptr || collider->trigger || !Scene::World::CanTick(*collider))
				{
					continue;
				}
				if (transform.GetParent() != nullptr)
				{
					throw std::logic_error(std::format("The game object \"{}\" has a collider but has a parent. Physics and nav meshes take "
						"colliders only of game objects without a parent.", gameObject->name));
				}
				const Math::Vector3& scale = transform.scale;
				if (const Physics::BoxCollider* const box = dynamic_cast<const Physics::BoxCollider*>(collider))
				{
					const Math::Vector3 halfExtents = { std::abs(box->size.x * scale.x) * c_half, std::abs(box->size.y * scale.y) * c_half,
						std::abs(box->size.z * scale.z) * c_half };
					shapes.boxes.push_back({ transform.position, transform.rotation, halfExtents, gameObject->name });
				}
				else if (const Physics::SphereCollider* const sphere = dynamic_cast<const Physics::SphereCollider*>(collider))
				{
					const float largestScale = std::max({ std::abs(scale.x), std::abs(scale.y), std::abs(scale.z) });
					shapes.spheres.push_back({ transform.position, sphere->radius * largestScale, gameObject->name });
				}
				else if (const Physics::MeshCollider* const mesh = dynamic_cast<const Physics::MeshCollider*>(collider))
				{
					if (!mesh->HasStarted())
					{
						throw std::logic_error(std::format("The MeshCollider of the game object \"{}\" has no mesh for the nav mesh of its level: "
							"it starts after the first NavAgent of the level.", gameObject->name));
					}
					// The null physics module loads no meshes and collides nothing.
					if (mesh->GetCollisionMesh() == nullptr)
					{
						continue;
					}
					const Physics::MeshMap map = Physics::GetMeshMap(Physics::GetWorldShape(*mesh));
					const Physics::TriangleMesh& triangles = mesh->GetCollisionMesh()->triangles;
					for (uint32_t triangle = 0; triangle < triangles.triangles.size(); triangle++)
					{
						shapes.triangles.push_back({ Physics::GetWorldTriangle(map, triangles, triangle), gameObject->name });
					}
				}
			}
		}
		return shapes;
	}

	void AIModule::TickTree(BehaviorTreeComponent& component)
	{
		component.m_tree->Tick();
	}

	void AIModule::MoveAgent(NavAgent& agent, float deltaSeconds)
	{
		agent.Move(deltaSeconds);
	}

	std::unique_ptr<AIModule> CreateAIModule(const Scene::World& world, std::filesystem::path assetRoot, const Navigation::Settings& navMesh,
		GameObjectLeafTypes leafTypes)
	{
		return std::make_unique<WorldAI>(world, std::move(assetRoot), navMesh, std::move(leafTypes));
	}
}
