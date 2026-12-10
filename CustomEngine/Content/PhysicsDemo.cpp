#include "pch.h"
#include "PhysicsDemo.h"

#include "AudioDemo.h"

#include "..\Particles\ParticleSystem.h"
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

		constexpr char c_debrisEffect[] = "Particles/Debris.json";

		Math::Quaternion StartRotation(const FallingBox& falling)
		{
			return Math::QuaternionFromAxisAngle(falling.axis, falling.angle);
		}
	}

	// The mesh and the collider are unit cubes, so the scale gives both the size.
	Scene::GameObject* AddBox(Scene::Level& level, std::string name, const Math::Vector3& position, const Math::Vector3& size)
	{
		Scene::GameObject* const box = level.CreateGameObject(std::move(name));
		box->transform.position = position;
		box->transform.scale = size;
		box->AddComponent<Scene::MeshRenderer>();
		box->AddComponent<Physics::BoxCollider>();
		return box;
	}

	void CreatePhysicsDemo(Scene::Level& level)
	{
		AddBox(level, "Floor", c_floorPosition, c_floorSize);
		for (const FallingBox& falling : c_fallingBoxes)
		{
			Scene::GameObject* const box = AddBox(level, falling.name, falling.position, falling.size);
			box->transform.rotation = StartRotation(falling);
			box->AddComponent<Physics::Rigidbody>();
			AddHitSound(*box);
			Particles::ParticleSystem* const debris = box->AddComponent<Particles::ParticleSystem>();
			debris->effect = c_debrisEffect;
			debris->playOnStart = false;
			box->AddComponent<DebrisBurst>();
		}
	}

	void DropFallingBoxes(Scene::Level& level)
	{
		const std::span<const std::unique_ptr<Scene::GameObject>> gameObjects = level.GetGameObjects();
		for (const FallingBox& falling : c_fallingBoxes)
		{
			const auto found = std::ranges::find_if(gameObjects, [&](const std::unique_ptr<Scene::GameObject>& gameObject)
			{
				return gameObject->name == falling.name;
			});
			if (found == gameObjects.end())
			{
				throw std::logic_error(std::format("The level has no falling box \"{}\".", falling.name));
			}
			Scene::GameObject& box = **found;
			box.transform.position = falling.position;
			box.transform.rotation = StartRotation(falling);
			Physics::Rigidbody& body = *box.GetComponent<Physics::Rigidbody>();
			body.linearVelocity = { 0.0f, 0.0f, 0.0f };
			body.angularVelocity = { 0.0f, 0.0f, 0.0f };
		}
	}

	void DebrisBurst::OnCollisionEnter(Physics::Collider&)
	{
		GetGameObject().GetComponent<Particles::ParticleSystem>()->Play();
	}
}
