#include "AIModule.h"

#include "BehaviorTreeComponent.h"
#include "NavAgent.h"

#include "..\..\Json\Json.h"
#include "..\..\Math\Matrix4x4.h"
#include "..\..\Physics\Collider.h"
#include "..\..\Physics\Collision.h"
#include "..\..\Physics\Rigidbody.h"
#include "..\..\Scene\AssetPath.h"
#include "..\..\Scene\Level.h"
#include "..\..\Scene\World.h"
#include "..\..\Scene\WorldSnapshot.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace AI
{
	namespace
	{
		constexpr float c_half = 0.5f;

		// The numbers of a shape of a nav mesh in a snapshot: the center, rotation and half extents of a box, the center and radius of
		// a sphere or an exclusion, the corners of a triangle.
		constexpr size_t c_boxNumbers = 10;
		constexpr size_t c_sphereNumbers = 4;
		constexpr size_t c_triangleNumbers = 9;
		static_assert(c_sphereNumbers <= c_boxNumbers && c_triangleNumbers <= c_boxNumbers, "a box has the most numbers");

		// Names the shapes of a nav mesh that a snapshot loaded in errors.
		constexpr std::string_view c_savedShape = "a shape saved with the nav mesh";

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

		struct LevelNavMesh
		{
			NavMeshShapes shapes;
			Navigation::NavMesh mesh;
		};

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

			void RebuildNavMesh(const Scene::Level& level) override
			{
				const auto found = m_navMeshes.find(&level);
				if (found == m_navMeshes.end())
				{
					return;
				}
				// Everything that can throw comes before the first change.
				LevelNavMesh rebuilt = BuildNavMesh(CollectNavMeshShapes(level));
				std::vector<std::pair<NavAgent*, std::optional<Path>>> paths;
				for (NavAgent* const agent : m_agents)
				{
					if (&agent->GetGameObject().GetLevel() == &level && IsMoving(*agent))
					{
						paths.emplace_back(agent, FindPathAgain(*agent, rebuilt.mesh));
					}
				}
				found->second = std::move(rebuilt);
				for (auto& [agent, path] : paths)
				{
					FollowPath(*agent, std::move(path));
				}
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

			// The order of the trees and the agents, in which they tick and move, and the shapes of the nav mesh of each level; the trees
			// and the agents keep the rest.
			void SaveState(Json::Object& modules, const Scene::StateWriter& writer) const override
			{
				Json::Array trees;
				for (const BehaviorTreeComponent* const component : m_treeComponents)
				{
					trees.push_back(writer.Reference(component));
				}
				Json::Array agents;
				for (const NavAgent* const agent : m_agents)
				{
					agents.push_back(writer.Reference(agent));
				}
				// In the order of the levels, which addresses do not keep.
				Json::Array navMeshes;
				for (const std::unique_ptr<Scene::Level>& level : m_world.GetLevels())
				{
					if (const auto found = m_navMeshes.find(level.get()); found != m_navMeshes.end())
					{
						navMeshes.push_back(WriteNavMesh(writer.Reference(*level), found->second.shapes));
					}
				}
				Json::Object state;
				state.push_back({ "trees", std::move(trees) });
				state.push_back({ "agents", std::move(agents) });
				state.push_back({ "navMeshes", std::move(navMeshes) });
				modules.push_back({ std::string(c_stateName), std::move(state) });
			}

			std::function<void()> LoadState(const Json::Object& modules, const Scene::StateReader& moduleReader) override
			{
				const Json::Value* const value = Scene::StateReader::Find(modules, c_stateName);
				const Scene::StateReader reader = moduleReader.At(c_stateName);
				const Json::Object empty;
				const Json::Object& state = value != nullptr ? moduleReader.Object(*value, c_stateName) : empty;
				auto loaded = std::make_shared<LoadedState>();
				loaded->trees = reader.GetStartedList<BehaviorTreeComponent>(state, "trees");
				loaded->agents = reader.GetStartedList<NavAgent>(state, "agents");
				if (const Json::Value* const navMeshes = Scene::StateReader::Find(state, "navMeshes"))
				{
					const Json::Array& entries = reader.Array(*navMeshes, "navMeshes");
					for (size_t i = 0; i < entries.size(); i++)
					{
						const Scene::StateReader at = reader.At(std::format("navMeshes[{}]", i));
						const Json::Object& entry = at.Object(entries[i], "navMesh");
						const Scene::Level& level = at.GetLevel(at.Get(entry, "level"), "level");
						NavMeshShapes shapes = ReadNavMesh(entry, at);
						try
						{
							if (!loaded->navMeshes.emplace(&level, BuildNavMesh(std::move(shapes))).second)
							{
								at.Fail("the level has a nav mesh before");
							}
						}
						catch (const std::invalid_argument& error)
						{
							at.Fail(std::format("the shapes do not make a nav mesh: {}", error.what()));
						}
					}
				}
				for (const NavAgent* const agent : loaded->agents)
				{
					if (!loaded->navMeshes.contains(&agent->GetGameObject().GetLevel()))
					{
						reader.Fail(std::format("the level of the started NavAgent of \"{}\" has no nav mesh", agent->GetGameObject().name));
					}
				}
				return [this, loaded]
					{
						assert(m_treeComponents.empty() && m_agents.empty() && "the trees and agents of the levels that a load replaces are removed first");
						m_treeComponents = std::move(loaded->trees);
						m_agents = std::move(loaded->agents);
						m_navMeshes = std::move(loaded->navMeshes);
					};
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
			static constexpr std::string_view c_stateName = "ai";

			// What LoadState read, until it is put in place.
			struct LoadedState
			{
				std::vector<BehaviorTreeComponent*> trees;
				std::vector<NavAgent*> agents;
				std::map<const Scene::Level*, LevelNavMesh> navMeshes;
			};

			static Json::Value WriteNavMesh(Json::Value level, const NavMeshShapes& shapes)
			{
				const auto add = [](Json::Array& numbers, const auto&... values) { (numbers.push_back(values), ...); };
				Json::Array boxes;
				for (const Navigation::Box& box : shapes.boxes)
				{
					Json::Array numbers;
					add(numbers, box.center.x, box.center.y, box.center.z, box.rotation.x, box.rotation.y, box.rotation.z, box.rotation.w,
						box.halfExtents.x, box.halfExtents.y, box.halfExtents.z);
					boxes.push_back(std::move(numbers));
				}
				Json::Array spheres;
				for (const Navigation::Sphere& sphere : shapes.spheres)
				{
					Json::Array numbers;
					add(numbers, sphere.center.x, sphere.center.y, sphere.center.z, sphere.radius);
					spheres.push_back(std::move(numbers));
				}
				Json::Array triangles;
				for (const Navigation::Triangle& triangle : shapes.triangles)
				{
					Json::Array numbers;
					for (const Math::Vector3& corner : triangle.corners)
					{
						add(numbers, corner.x, corner.y, corner.z);
					}
					triangles.push_back(std::move(numbers));
				}
				Json::Array exclusions;
				for (const Navigation::Exclusion& exclusion : shapes.exclusions)
				{
					Json::Array numbers;
					add(numbers, exclusion.center.x, exclusion.center.y, exclusion.center.z, exclusion.radius);
					exclusions.push_back(std::move(numbers));
				}
				Json::Object navMesh;
				navMesh.push_back({ "level", std::move(level) });
				navMesh.push_back({ "boxes", std::move(boxes) });
				navMesh.push_back({ "spheres", std::move(spheres) });
				navMesh.push_back({ "triangles", std::move(triangles) });
				navMesh.push_back({ "exclusions", std::move(exclusions) });
				return navMesh;
			}

			// Each shape as an array of `count` floats.
			template <typename TRead>
			static void ReadShapes(const Json::Object& navMesh, const Scene::StateReader& reader, std::string_view name, size_t count, TRead read)
			{
				const Json::Array& shapes = reader.GetArray(navMesh, name);
				for (const Json::Value& shape : shapes)
				{
					const Json::Array& values = reader.Array(shape, count, name);
					std::array<float, c_boxNumbers> numbers = {};
					for (size_t i = 0; i < count; i++)
					{
						numbers[i] = reader.Number<float>(values[i], name);
					}
					read(numbers);
				}
			}

			static NavMeshShapes ReadNavMesh(const Json::Object& navMesh, const Scene::StateReader& reader)
			{
				NavMeshShapes shapes;
				ReadShapes(navMesh, reader, "boxes", c_boxNumbers, [&](const auto& n)
					{
						shapes.boxes.push_back({ { n[0], n[1], n[2] }, { n[3], n[4], n[5], n[6] }, { n[7], n[8], n[9] }, c_savedShape });
					});
				ReadShapes(navMesh, reader, "spheres", c_sphereNumbers, [&](const auto& n)
					{
						shapes.spheres.push_back({ { n[0], n[1], n[2] }, n[3], c_savedShape });
					});
				ReadShapes(navMesh, reader, "triangles", c_triangleNumbers, [&](const auto& n)
					{
						shapes.triangles.push_back({ { Math::Vector3{ n[0], n[1], n[2] }, Math::Vector3{ n[3], n[4], n[5] }, Math::Vector3{ n[6], n[7], n[8] } },
							c_savedShape });
					});
				// Snapshots without the member have no exclusions.
				if (Scene::StateReader::Find(navMesh, "exclusions") != nullptr)
				{
					ReadShapes(navMesh, reader, "exclusions", c_sphereNumbers, [&](const auto& n)
						{
							shapes.exclusions.push_back({ { n[0], n[1], n[2] }, n[3], c_savedShape });
						});
				}
				return shapes;
			}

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
					m_navMeshes.emplace(&level, BuildNavMesh(CollectNavMeshShapes(level)));
				}
				m_agents.push_back(&agent);
			}

			// The shapes keep no names, which name game objects only while the mesh is built.
			LevelNavMesh BuildNavMesh(NavMeshShapes shapes) const
			{
				Navigation::NavMesh mesh(m_settings, shapes.boxes, shapes.spheres, shapes.triangles, shapes.exclusions);
				for (Navigation::Box& box : shapes.boxes)
				{
					box.name = c_savedShape;
				}
				for (Navigation::Sphere& sphere : shapes.spheres)
				{
					sphere.name = c_savedShape;
				}
				for (Navigation::Triangle& triangle : shapes.triangles)
				{
					triangle.name = c_savedShape;
				}
				for (Navigation::Exclusion& exclusion : shapes.exclusions)
				{
					exclusion.name = c_savedShape;
				}
				return { std::move(shapes), std::move(mesh) };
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
				return found->second.mesh;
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
			// Built from the level when its first agent started or by RebuildNavMesh. A snapshot saves the shapes, as the level can change
			// since.
			std::map<const Scene::Level*, LevelNavMesh> m_navMeshes;
			std::vector<BehaviorTreeComponent*> m_treeComponents;	// In the order they started.
			std::vector<NavAgent*> m_agents;	// In the order they started.
		};
	}

	NavMeshShapes CollectNavMeshShapes(const Scene::Level& level)
	{
		NavMeshShapes shapes;
		std::vector<Physics::Placement> placements;
		for (const std::unique_ptr<Scene::GameObject>& gameObject : level.GetGameObjects())
		{
			for (const std::unique_ptr<Scene::Component>& component : gameObject->GetComponents())
			{
				if (const NavExclusion* const exclusion = dynamic_cast<const NavExclusion*>(component.get());
					exclusion != nullptr && Scene::World::CanTick(*exclusion))
				{
					const Math::Vector3 center = Math::TransformPoint({ 0.0f, 0.0f, 0.0f }, gameObject->transform.GetWorldMatrix());
					shapes.exclusions.push_back({ center, exclusion->radius, gameObject->name });
				}
			}
			if (const Physics::Rigidbody* const body = gameObject->GetComponent<Physics::Rigidbody>(); body != nullptr && body->enabled)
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
				if (const Physics::BoxCollider* const box = dynamic_cast<const Physics::BoxCollider*>(collider))
				{
					Physics::GetPlacements(*collider, placements);
					for (const Physics::Placement& placement : placements)
					{
						const Math::Vector3& scale = placement.scale;
						const Math::Vector3 halfExtents = { std::abs(box->size.x * scale.x) * c_half, std::abs(box->size.y * scale.y) * c_half,
							std::abs(box->size.z * scale.z) * c_half };
						shapes.boxes.push_back({ placement.position, placement.rotation, halfExtents, gameObject->name });
					}
				}
				else if (const Physics::SphereCollider* const sphere = dynamic_cast<const Physics::SphereCollider*>(collider))
				{
					Physics::GetPlacements(*collider, placements);
					for (const Physics::Placement& placement : placements)
					{
						const Math::Vector3& scale = placement.scale;
						const float largestScale = std::max({ std::abs(scale.x), std::abs(scale.y), std::abs(scale.z) });
						shapes.spheres.push_back({ placement.position, sphere->radius * largestScale, gameObject->name });
					}
				}
				else if (const Physics::MeshCollider* const mesh = dynamic_cast<const Physics::MeshCollider*>(collider))
				{
					if (!mesh->HasStarted())
					{
						throw std::logic_error(std::format("The MeshCollider of the game object \"{}\" has no mesh for the nav mesh of its level: "
							"it has not started before the nav mesh is built.", gameObject->name));
					}
					// The null physics module loads no meshes and collides nothing.
					if (mesh->GetCollisionMesh() == nullptr)
					{
						continue;
					}
					const Physics::TriangleMesh& triangles = mesh->GetCollisionMesh()->triangles;
					Physics::GetPlacements(*collider, placements);
					for (const Physics::Placement& placement : placements)
					{
						const Physics::MeshMap map = Physics::GetMeshMap(Physics::GetWorldShape(*mesh, placement));
						for (uint32_t triangle = 0; triangle < triangles.triangles.size(); triangle++)
						{
							shapes.triangles.push_back({ Physics::GetWorldTriangle(map, triangles, triangle), gameObject->name });
						}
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

	bool AIModule::IsMoving(const NavAgent& agent)
	{
		return agent.m_status == MoveStatus::Moving;
	}

	std::optional<AIModule::Path> AIModule::FindPathAgain(const NavAgent& agent, const Navigation::NavMesh& navMesh)
	{
		return agent.FindPath(navMesh, agent.m_destination);
	}

	void AIModule::FollowPath(NavAgent& agent, std::optional<Path> path) noexcept
	{
		agent.Follow(std::move(path), agent.m_maxSpeed);
	}

	std::unique_ptr<AIModule> CreateAIModule(const Scene::World& world, std::filesystem::path assetRoot, const Navigation::Settings& navMesh,
		GameObjectLeafTypes leafTypes)
	{
		return std::make_unique<WorldAI>(world, std::move(assetRoot), navMesh, std::move(leafTypes));
	}
}
