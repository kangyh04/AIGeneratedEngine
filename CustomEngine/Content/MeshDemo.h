#pragma once

#include "Scene\GameObject.h"
#include "Scene\Level.h"

namespace CustomEngine
{
	// A pedestal on the floor in front of the boxes on the left: a stone base and a red column in one node, and a tinted stone crate
	// turned on top of it in a child node. On the right, a fox that looks around, walks and runs as the parameter "speed" of its
	// controller rises and falls (a blend tree of three clips). The build converts them from Assets\Meshes\Pedestal.gltf and
	// Assets\Meshes\Fox\Fox.gltf; the controller of the fox is Assets\Animations\FoxController.json.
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
