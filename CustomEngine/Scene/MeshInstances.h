#pragma once

#include "Component.h"

#include "..\Math\Matrix4x4.h"

#include <cstdint>
#include <vector>

namespace Scene
{
	// Copies the MeshRenderer and the collider of its game object to many objects without game objects of their own, like grass or
	// stones: the graphics module draws the mesh at each object and not at the game object itself, and physics collides the collider
	// at each object as a static collider. The arrays hold the transform of each object relative to the game object, like that of a
	// child game object, in the order in which the objects are drawn. Contacts, hits and queries name the game object and its
	// collider, not the object. Other components of the game object, like a SpriteRenderer, stay at the game object.
	// The modules that read the arrays throw std::logic_error when they differ in length (GetCount): the graphics and spatial modules
	// whenever they read them in a frame, physics when the collider starts and in each step and query after. Physics takes the
	// number of objects when the collider starts and throws std::logic_error there for none, and in the next step or query for
	// another number or a removed MeshInstances.
	// Physics throws std::logic_error at the start of a Rigidbody, a CharacterController or a collider of a game object that has
	// both a MeshInstances and a Rigidbody or a CharacterController, and std::invalid_argument for a game object with a collider
	// whose scale is not the same along each axis; the graphics module throws std::logic_error when it draws a game object that has
	// a MeshInstances and a SkinnedMeshRenderer, neither of which objects copy.
	CLASS()
	class MeshInstances : public Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() std::vector<Math::Vector3> positions;
		PROPERTY() std::vector<Math::Quaternion> rotations;	// Unit length.
		PROPERTY() std::vector<Math::Vector3> scales;
		PROPERTY() bool castShadows = true;	// Whether the objects are drawn into shadow maps.

		// The number of objects. Throws std::logic_error naming the game object when the arrays differ in length.
		uint32_t GetCount() const;

		// The matrix from the space of the object at the index to that of the game object, as Transform::GetLocalMatrix makes it.
		Math::Matrix4x4 GetLocalMatrix(uint32_t index) const;
	};
}
