#pragma once

#include "Collision.h"

#include "..\Scene\GameObject.h"

#include <memory>
#include <string>
#include <vector>

namespace Physics
{
	class PhysicsModule;

	// The shape that the physics module collides, centered on its game object, which has to be a root and can have one collider.
	// Without a Rigidbody the collider is static: it stays where its transform puts it. The scale of the transform scales the shape.
	// With a Scene::MeshInstances on the game object, which physics reads when the collider starts and which has to have objects
	// then, the collider is a static one at each object instead (GetPlacements).
	// Two touching colliders use the square root of the product of their friction and the larger restitution. A trigger pushes
	// nothing and is pushed by nothing: it only reports what overlaps it (ContactListener.h), and rays pass through it. Colliders on
	// layers that do not collide (PhysicsModule::SetLayersCollide) pass through each other without events. A CharacterController
	// (CharacterController.h) is a collider too.
	CLASS()
	class Collider : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void OnDestroy() override;
		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override;

		PROPERTY() float friction = 0.6f;		// 0 or more.
		PROPERTY() float restitution = 0.0f;	// From 0 (no bounce) to 1.
		PROPERTY() bool trigger = false;
		PROPERTY() int32_t layer = 0;			// From 0 to c_layerCount - 1 (PhysicsModule.h).

	protected:
		Collider() = default;

		PhysicsModule* m_physics = nullptr;	// Set once Start has added the collider.
	};

	// A box along the axes of its game object. The size of each axis is multiplied by the absolute scale factor of the axis.
	CLASS()
	class BoxCollider : public Collider
	{
		GENERATED_BODY()
	public:
		PROPERTY() Math::Vector3 size = { 1.0f, 1.0f, 1.0f };	// Edge lengths in meters, each more than 0.
	};

	// The radius is multiplied by the largest absolute scale factor.
	CLASS()
	class SphereCollider : public Collider
	{
		GENERATED_BODY()
	public:
		PROPERTY() float radius = 0.5f;	// Meters, more than 0.
	};

	// The mesh file (Meshes\MeshFile.h) at the asset path `mesh`, the file that a MeshRenderer of the same path draws, in the space
	// of its game object: each scale factor scales its axis, and a negative one mirrors the mesh, whose triangles still face the
	// side that their vertex normals face. Start loads the file once for all colliders of the same path and kind in the world.
	// A convex collider is the convex hull of the vertices, with points at the same position as one, of at most c_maxConvexVertices
	// vertices and c_maxConvexFaces faces (ConvexHull.h), and can be static, kinematic or dynamic: a dynamic one turns around the
	// center of mass of the solid hull, and Rigidbody::linearVelocity is the velocity of that point. Otherwise the collider is the
	// triangles, each of which collides only on the side that it faces, the front that it is drawn from: a shape behind a triangle
	// passes through it, and rays and sweeps hit only fronts. Such a collider is static or kinematic, collides with no other
	// triangle collider, and as a trigger needs a closed mesh, each edge of which two triangles share, one each way round; the
	// trigger also reports a shape wholly inside the mesh. The physics module throws std::runtime_error naming the game object and
	// the path for a path or a file that it cannot read, and std::invalid_argument for a skinned mesh, a convex hull without
	// volume or over the limits, and a triangle collider that is dynamic, or a trigger of an open mesh.
	CLASS()
	class MeshCollider : public Collider
	{
		GENERATED_BODY()
	public:
		PROPERTY() std::string mesh;		// Like "Meshes/Pedestal.mesh"; read when the collider starts.
		PROPERTY() bool convex = false;		// Read when the collider starts.

		// What Start loaded, or nullptr before it did.
		const CollisionMesh* GetCollisionMesh() const { return m_collisionMesh.get(); }

	private:
		friend class PhysicsModule;

		std::shared_ptr<const CollisionMesh> m_collisionMesh;
	};

	// Where a collider is, like the transform of a root game object.
	struct Placement
	{
		Math::Vector3 position;
		Math::Quaternion rotation;
		Math::Vector3 scale;
	};

	// Replaces `placements` with where the collider collides now, in order: the transform of its game object, a root, or with a
	// Scene::MeshInstances on the game object, the transform of each of its objects after that of the game object, as for a child
	// game object. Throws std::logic_error for a MeshInstances whose arrays differ in length, and std::invalid_argument naming the
	// game object for a MeshInstances on a game object whose scale is not the same along each axis, which would slant turned objects
	// in a way that the shapes of physics cannot. Defined with the physics module (ImpulsePhysics.cpp), like the functions below.
	void GetPlacements(const Collider& collider, std::vector<Placement>& placements);

	// The shape that the physics module collides for the collider at the placement. Throws std::invalid_argument naming the game
	// object for a position that is not finite, a rotation that is not of length 1, a size that the scale does not leave above 0
	// or a capsule that physics cannot use, and std::logic_error for a collider that is not a box, a sphere, a mesh or a
	// CharacterController, or a MeshCollider that has not started or whose path or kind changed since.
	Shape GetWorldShape(const Collider& collider, const Placement& placement);

	// The shape at the transform of the game object of the collider, a root without a Scene::MeshInstances. Throws as the one above,
	// and std::logic_error for a game object with a MeshInstances.
	Shape GetWorldShape(const Collider& collider);
}
