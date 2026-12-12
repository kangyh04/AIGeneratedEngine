#pragma once

#include "Scene\World.h"

namespace CustomEngine
{
	// Ground of one mesh (Assets\Meshes\Hill), the same mesh drawn and collided, in a level of its own on the right of the character
	// course (CharacterDemo.h) and level with its floor, which it meets: a round hill that the character walks over, a mound with
	// faces too steep to walk up, and a rim along its far edges. A box (Assets\Prefabs\FallingBox.json, which throws debris that
	// bounces on the ground), a ball and a convex rock fall onto the hill and roll down. A closed ring lies on the ground as a mesh
	// trigger that logs what enters and leaves its tube (TriggerLog), and a fox patrols over the hill on the nav mesh of the level
	// (Assets\AI\HillFoxTree.json). The Scene::PrefabModule of the world throws std::runtime_error for a prefab that it cannot read.
	void CreateHillDemo(Scene::World& world);
}
