#pragma once

#include "BehaviorTree.h"

#include "NavMesh.h"
#include "..\..\Scene\Module.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace Scene
{
	class GameObject;
	class Level;
	class World;
}

namespace AI
{
	class BehaviorTreeComponent;
	class NavAgent;

	// Leaf types whose leaves act on the game object of a BehaviorTreeComponent.
	using GameObjectLeafTypes = LeafTypes<Scene::GameObject>;

	// The shapes that the nav mesh of a level is built from, named after their game objects, which they refer to.
	struct NavMeshShapes
	{
		std::vector<Navigation::Box> boxes;
		std::vector<Navigation::Sphere> spheres;
		std::vector<Navigation::Triangle> triangles;
		std::vector<Navigation::Exclusion> exclusions;
	};

	// The BoxCollider, SphereCollider and MeshCollider components of the level that World would update (Scene::World::CanTick), that
	// are not triggers and whose game object has no Rigidbody: the colliders that physics keeps still. Each is where its game object
	// is, or at each object of a Scene::MeshInstances of it (Physics::GetPlacements), with its size or radius scaled as physics scales
	// it (Collider.h); a mesh collider gives the triangles of its collision mesh
	// where physics collides them (Physics::GetWorldTriangle), a convex one those of the faces of its hull. Throws std::logic_error
	// for such a collider whose game object has a parent, which physics does not support, and for a MeshCollider that has not started.
	// A started MeshCollider without a collision mesh, as the null physics module leaves it, gives nothing. The exclusions are the
	// NavExclusion components (NavAgent.h) that World would update, also of game objects with a parent or a Rigidbody.
	NavMeshShapes CollectNavMeshShapes(const Scene::Level& level);

	// The AI of a world, as its components see it: World::GetModule<AI::AIModule>().
	// - The nav mesh of a level is built from CollectNavMeshShapes when the first NavAgent of the level starts: for agents that the level
	//   holds when it is added, in its first frame. Later changes of the colliders and exclusions change it only through RebuildNavMesh.
	// - In Simulate, after the updates of the PrePhysics group, it ticks the tree of each BehaviorTreeComponent and then moves each
	//   NavAgent that World would update, each kind in the order they started. Added to the world before the physics module, the
	//   agents that it moves take part in the steps of the same frame.
	// The same world with the same frame times gives the same results.
	class AIModule : public Scene::Module
	{
	public:
		// The behavior tree at the asset path (Scene::AssetFilePath) below the asset root of the module, loaded once with the leaf
		// types of the module and then shared. Throws std::runtime_error for a path that Scene::AssetFilePath rejects, a file that
		// cannot be read, or text that TreeAsset::Load rejects.
		virtual std::shared_ptr<const TreeAsset> LoadTree(std::string_view path) = 0;

		virtual const GameObjectLeafTypes& GetLeafTypes() const = 0;

		// Builds the nav mesh of the level again, before it returns, from what CollectNavMeshShapes gives now; does nothing for a level
		// that has none yet, which the start of its first NavAgent builds. Each agent of the level whose request is Moving gets a new
		// path to the destination that it was asked for, under the same request and at the speed it has; without a path the request
		// becomes NoPath, as from NavAgent::SetDestination, also for an agent that stands where the new mesh has no ground. The other
		// agents stay as they are. Between frames or during one, also from a leaf of a behavior tree. Throws what CollectNavMeshShapes,
		// Navigation::NavMesh and NavAgent::SetDestination throw, and then leaves the nav mesh and the agents as they were.
		virtual void RebuildNavMesh(const Scene::Level& level) = 0;

	protected:
		using Path = std::vector<Math::Vector3>;

		AIModule() = default;

		// For the implementations, which the components do not befriend.
		static void TickTree(BehaviorTreeComponent& component);
		static void MoveAgent(NavAgent& agent, float deltaSeconds);
		static bool IsMoving(const NavAgent& agent);
		// A path of the nav mesh for the last request of the agent, or nothing.
		static std::optional<Path> FindPathAgain(const NavAgent& agent, const Navigation::NavMesh& navMesh);
		// Goes on with the last request of the agent along the path, or ends it without one.
		static void FollowPath(NavAgent& agent, std::optional<Path> path) noexcept;

	private:
		friend class BehaviorTreeComponent;
		friend class NavAgent;

		// From Start and OnDestroy of the components. AddAgent builds the nav mesh of the level of the agent if it has none.
		virtual void AddTree(BehaviorTreeComponent& component) = 0;
		virtual void RemoveTree(BehaviorTreeComponent& component) = 0;
		virtual void AddAgent(NavAgent& agent) = 0;
		virtual void RemoveAgent(NavAgent& agent) = 0;

		// Of a level that holds a started agent.
		virtual const Navigation::NavMesh& GetNavMesh(const Scene::Level& level) const = 0;
		virtual const Navigation::Settings& GetNavMeshSettings() const = 0;
	};

	// The AI of the world, whose nav meshes have the settings, whose trees are files below the folder assetRoot and whose leaves have
	// the leaf types. Throws std::invalid_argument for settings that Navigation::NavMesh rejects.
	std::unique_ptr<AIModule> CreateAIModule(const Scene::World& world, std::filesystem::path assetRoot, const Navigation::Settings& navMesh,
		GameObjectLeafTypes leafTypes);
}
