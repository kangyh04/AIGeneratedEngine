#pragma once

#include "Scene\GameObject.h"
#include "Scene\Level.h"

#include <string>

namespace CustomEngine
{
	// A static floor just below the rotating cube, and boxes of different sizes and rotations on both sides of the cube that fall
	// onto the floor and onto each other and come to rest, knocking each time they land (AddHitSound, AudioDemo.h).
	void CreatePhysicsDemo(Scene::Level& level);

	// A box of the size: a unit cube mesh and box collider scaled to it, static until a Rigidbody joins them.
	Scene::GameObject* AddBox(Scene::Level& level, std::string name, const Math::Vector3& position, const Math::Vector3& size);

	// Puts the falling boxes of the level back where they start, at rest, so that they fall again. The physics module reads the
	// transforms and the velocities of dynamic bodies at each step (Physics\Rigidbody.h), so this takes effect at the next step.
	// Throws std::logic_error for a falling box that the level lacks.
	void DropFallingBoxes(Scene::Level& level);
}
