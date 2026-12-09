#include "pch.h"
#include "PhysicsDemo.h"

#include "AudioDemo.h"

#include "..\Physics\Collider.h"
#include "..\Physics\Rigidbody.h"
#include "..\Scene\MeshRenderer.h"

namespace CustomEngine
{
	namespace
	{
		struct FallingBox
		{
			const char* name;
			Math::Vector3 position;
			Math::Vector3 size;
			Math::Vector3 axis;	// Of the rotation it starts with.
			float angle;		// Radians.
		};

		// The top of the floor is 0.01 m below the bottom of the cube at y = -0.5; it reaches past both sides of the view.
		constexpr Math::Vector3 c_floorPosition = { 0.0f, -0.56f, -0.2f };
		constexpr Math::Vector3 c_floorSize = { 4.0f, 0.1f, 2.0f };

		// Far enough from the turning cube, whose corners reach 0.71 m from its axis, that it does not hide them. The lower box of
		// each side starts in view and the upper one above it, falling in later and onto it.
		constexpr FallingBox c_fallingBoxes[] = {
			{ "Falling box 1", { -1.3f, 0.5f, 0.2f }, { 0.3f, 0.3f, 0.3f }, { 1.0f, 0.0f, 1.0f }, 0.7f },
			{ "Falling box 2", { -1.25f, 1.1f, 0.15f }, { 0.2f, 0.35f, 0.2f }, { 0.0f, 0.0f, 1.0f }, 0.5f },
			{ "Falling box 3", { 1.3f, 0.6f, 0.1f }, { 0.4f, 0.2f, 0.25f }, { 0.0f, 1.0f, 1.0f }, 0.6f },
			{ "Falling box 4", { 1.35f, 1.3f, 0.15f }, { 0.25f, 0.25f, 0.25f }, { 1.0f, 1.0f, 0.0f }, 0.9f },
		};

		// The mesh and the collider are unit cubes, so the scale gives both the size.
		Scene::GameObject* AddBox(Scene::Level& level, const char* name, const Math::Vector3& position, const Math::Vector3& size)
		{
			Scene::GameObject* const box = level.CreateGameObject(name);
			box->transform.position = position;
			box->transform.scale = size;
			box->AddComponent<Scene::MeshRenderer>();
			box->AddComponent<Physics::BoxCollider>();
			return box;
		}
	}

	void CreatePhysicsDemo(Scene::Level& level)
	{
		AddBox(level, "Floor", c_floorPosition, c_floorSize);
		for (const FallingBox& falling : c_fallingBoxes)
		{
			Scene::GameObject* const box = AddBox(level, falling.name, falling.position, falling.size);
			box->transform.rotation = Math::QuaternionFromAxisAngle(falling.axis, falling.angle);
			box->AddComponent<Physics::Rigidbody>();
			AddHitSound(*box);
		}
	}
}
