#pragma once

#include "Bounds.h"
#include "Octree.h"

#include "..\Scene\Module.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace Scene
{
	class GameObject;
	class World;
}

namespace Spatial
{
	// The game objects of a world by where they are, as its components and modules see them: World::GetModule<Spatial::SpatialModule>().
	// - Each active game object (IsActiveInHierarchy) has bounds along the world axes that hold what its enabled components draw and collide, with
	//   the world matrix of its game object: the mesh of a Scene::MeshRenderer or, without a mesh file, its cube of 1 unit; the
	//   mesh of a Scene::SkinnedMeshRenderer in the pose that the graphics module draws (the bind pose while the poses are not of
	//   its mesh); the frame of a Sprites::SpriteRenderer, for a billboard in any turn; and the shape of a Physics::BoxCollider,
	//   SphereCollider, CharacterController, or MeshCollider once it has loaded its mesh. With a Scene::MeshInstances the mesh or
	//   cube and the collider are at each of its objects instead of at the game object, whose bounds hold all of them, and without
	//   objects there are none of them. A game object with none of these is the point at its position. Screen sprites and UI have
	//   no bounds in the world.
	// - The module computes the bounds once per frame, in EndUpdate after the deletes and before Render, and every query sees that
	//   refresh: a game object created, moved, changed, activated or deactivated since shows the change from the next refresh, and
	//   one destroyed since is found until the world deletes it. A query after the world deleted something since the refresh
	//   (World::GetDeleteCount), as in OnDestroy or in EndUpdate of a module before this one, refreshes first, so that no query
	//   returns a deleted game object; so does a query before the first refresh or after one that threw.
	// - It computes the bounds on the CPU, the same with any graphics module, and loads each mesh file and sprite sheet once: the
	//   meshes of all Scene::MeshRenderer and SkinnedMeshRenderer components of a level in the first refresh with the level, also
	//   of those that are not active or enabled, and any other mesh and the sheets when the bounds first need them. A refresh
	//   throws std::runtime_error, as the graphics module does, for a mesh file or a sprite sheet that it cannot read (so for a
	//   missing mesh file already in the first refresh with its level), a skinned mesh without a skeleton, a frame that its sheet
	//   lacks, and a pixelsPerUnit that is not finite and more than 0.
	// - Results are in the order of the levels of the world and of their game objects.
	class SpatialModule : public Scene::Module
	{
	public:
		// Replaces `gameObjects` with those whose bounds touch the sphere or lie in it. Throws std::invalid_argument for a center
		// that is not finite or a radius that is negative or not finite.
		virtual void FindInSphere(const Math::Vector3& center, float radius, std::vector<Scene::GameObject*>& gameObjects) = 0;

		// Replaces `gameObjects` with those whose bounds touch the box along the world axes or lie in it. Throws
		// std::invalid_argument for a box that is not finite or whose min is above its max on an axis.
		virtual void FindInBox(const Bounds& box, std::vector<Scene::GameObject*>& gameObjects) = 0;

		// The game object nearest to the point for which the filter returns true, measured from the point to its bounds (0 inside
		// them), if that is at most maxDistance; of game objects equally near, the first in order. nullptr if there is none. Throws
		// std::invalid_argument for a point that is not finite, a distance that is negative or NaN, or an empty filter.
		// shortcut: tests every game object within maxDistance; walk the octree nearest first if long distances in crowded worlds
		// get slow.
		virtual Scene::GameObject* FindNearest(const Math::Vector3& point, float maxDistance,
			const std::function<bool(const Scene::GameObject&)>& filter) = 0;

		// For code that draws a frame, like the graphics module in Render: the spans and the indices of FindInFrustum hold only until
		// the next refresh, which the next EndUpdate makes and any query makes after the world deleted something.

		// The active game objects of the refresh, in order. FindInFrustum returns indices into them.
		virtual std::span<Scene::GameObject* const> GetGameObjects() = 0;

		// The bounds of each of GetGameObjects, in their order.
		virtual std::span<const Bounds> GetBounds() = 0;
		// The bounds of the mesh or cube of the first Scene::MeshRenderer at each object of the Scene::MeshInstances of the game object
		// at the index into GetGameObjects, in the order of the objects; empty for a game object without both.
		virtual std::span<const Bounds> GetInstanceBounds(uint32_t index) = 0;

		// Replaces `indices` with the indices into GetGameObjects, ascending, of the game objects whose bounds may meet the frustum:
		// all those that meet it and some near its edges and corners (OverlapFrustum).
		virtual void FindInFrustum(const Frustum& frustum, std::vector<uint32_t>& indices) = 0;

	protected:
		SpatialModule() = default;
	};

	// The spatial module of the world, whose mesh files and sprite sheets are below the folder assetRoot. The world must outlive it.
	std::unique_ptr<SpatialModule> CreateSpatialModule(Scene::World& world, std::filesystem::path assetRoot);
}
