#pragma once

#include "Scene\Level.h"

namespace CustomEngine
{
	// A static floor just below the rotating cube, and boxes of different sizes and rotations on both sides of the cube that fall
	// onto the floor and onto each other and come to rest, knocking each time they land (AddHitSound, AudioDemo.h).
	void CreatePhysicsDemo(Scene::Level& level);
}
