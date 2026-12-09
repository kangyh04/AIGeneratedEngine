#pragma once

#include "Scene\GameObject.h"
#include "Scene\Level.h"

namespace CustomEngine
{
	// A pedestal on the floor in front of the boxes on the left: a stone base and a red column in one node, and a tinted stone crate
	// turned on top of it in a child node. On the right, a fox that looks around, walks and runs as the parameter "speed" of its
	// controller rises and falls (a blend tree of three clips), stepping as its paws touch the ground (AddFootstepSound, AudioDemo.h)
	// at the events of clips that a second layer of the controller plays in step with the first. The build converts them from
	// Assets\Meshes\Pedestal.gltf and Assets\Meshes\Fox\Fox.gltf; the controller of the fox is Assets\Animations\FoxController.json.
	// The materials and the lights: in the sky at the top right, gold spheres, metal in the upper row and dielectric in the lower,
	// rougher from left to right (Assets\Meshes\MaterialSpheres.gltf); at the top left, beveled tiles whose tangents the build
	// computes from their normal texture (Assets\Meshes\NormalTile.gltf); and a glowing lamp (Assets\Meshes\Lamp.gltf) right of the
	// pedestal with a point light in it. A directional light shines low from the back right, from the sun of the environment, and a
	// spot light on the fox, and the environment of a dirt road under a clear sky lights everything from all around and shows behind
	// it (Assets\Environments\aarfontein_dirt_road_1k.hdr).
	void CreateMeshDemo(Scene::Level& level);

	// Moves the parameter "speed" of the Animator of its game object from 0 to 1 and back with the time.
	CLASS()
	class FoxDemoDriver : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Update(float deltaSeconds) override;

	private:
		float m_seconds = 0.0f;
	};
}
