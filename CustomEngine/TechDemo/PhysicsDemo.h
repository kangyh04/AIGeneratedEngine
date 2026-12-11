#pragma once

#include "Physics\ContactListener.h"
#include "Scene\GameObject.h"
#include "Scene\Level.h"

#include <string>

namespace CustomEngine
{
	// A static floor just below the rotating cube, and boxes of different sizes and rotations on both sides of the cube that fall
	// onto the floor and onto each other and come to rest, knocking (HitSound, AudioDemo.h) and throwing debris (DebrisBurst) each
	// time they land. The boxes are copies of Assets\Prefabs\FallingBox.json from the Scene::PrefabModule of the world, which
	// throws std::runtime_error for a prefab that it cannot read.
	void CreatePhysicsDemo(Scene::Level& level);

	// A box of the size: a unit cube mesh and box collider scaled to it, static until a Rigidbody joins them.
	Scene::GameObject* AddBox(Scene::Level& level, std::string name, const Math::Vector3& position, const Math::Vector3& size);

	// Destroys the falling boxes of the level, found by their names, and instantiates new ones where they start, so that they fall
	// again. The old boxes leave at the end of the frame and the new ones start in the next.
	void DropFallingBoxes(Scene::Level& level);

	// Plays the particle system of its game object from the start when its collider starts to touch another one. The particles
	// spawn around the game object, as contacts have no point.
	CLASS()
	class DebrisBurst : public Scene::Component, public Physics::ContactListener
	{
		GENERATED_BODY()
	public:
		void OnCollisionEnter(Physics::Collider& other) override;
	};
}
