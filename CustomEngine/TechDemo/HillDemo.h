#pragma once

#include "Plugins\Animation\InverseKinematics.h"
#include "Scene\World.h"

namespace CustomEngine
{
	// Ground of one mesh (Assets\Meshes\Hill), the same mesh drawn and collided, in a level of its own on the right of the character
	// course (CharacterDemo.h) and level with its floor, which it meets: a round hill that the character walks over, a mound with
	// faces too steep to walk up, and a rim along its far edges. A box (Assets\Prefabs\FallingBox.json, which throws debris that
	// bounces on the ground), a ball and a convex rock fall onto the hill and roll down. A closed ring lies on the ground as a mesh
	// trigger that logs what enters and leaves its tube (TriggerLog), and a fox patrols over the hill on the nav mesh of the level
	// (Assets\AI\HillFoxTree.json). The fox puts its feet on the ground (Animation::FootPlacement) and turns its head toward the
	// character when the character comes near (FoxLookDriver). The Scene::PrefabModule of the world throws std::runtime_error for a
	// prefab that it cannot read.
	void CreateHillDemo(Scene::World& world, Scene::GameObject& character);

	// Sets the weights of the LookAtIK of the neck and of the head of its game object from the distance along the ground to the
	// target of the head (c_lookDistance and c_fullLookDistance in HillDemo.cpp), the neck half as much as the head, before the
	// animation module solves them. Throws std::logic_error at the start without both.
	CLASS()
	class FoxLookDriver : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void Update(float deltaSeconds) override;

		PROPERTY() Animation::LookAtIK* neck = nullptr;
		PROPERTY() Animation::LookAtIK* head = nullptr;
	};
}
