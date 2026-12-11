#pragma once

#include "Plugins\AI\NavMesh.h"
#include "Scene\GameObject.h"
#include "Scene\Level.h"
#include "Scene\World.h"

#include <filesystem>
#include <memory>

namespace CustomEngine
{
	// What the fox can walk on, for the nav meshes of the AI module: it is about 0.28 m tall and 0.1 m from its middle to its sides,
	// and climbs the steps of the stairs (0.04 m) but not onto the platform (0.12 m).
	constexpr Navigation::Settings c_foxNavMeshSettings = {
		.cellSize = 0.02f,
		.cellHeight = 0.01f,
		.agentRadius = 0.1f,
		.agentHeight = 0.3f,
		.maxClimb = 0.05f,
		.maxSlopeDegrees = 30.0f,
	};

	// The AI module of the demo: nav meshes for the fox, and the leaves of NavigationLeaves.h for its behavior trees.
	std::unique_ptr<Scene::Module> CreateFoxAIModule(Scene::World& world, const std::filesystem::path& assetRoot);

	// Behind the cube on the right, a platform with a ramp up its left side and stairs down its front, all static colliders. The fox
	// patrols waypoints on the floor at its start, behind the cube, up the ramp onto the platform and down the stairs, pushing the
	// falling boxes that it walks into as a kinematic body; when it sees the camera it runs to the floor below it, and when it loses
	// sight of it, it runs to where it saw it last and then patrols again (Assets\AI\FoxTree.json, Plugins\AI\NavigationLeaves.h).
	// Its collider is on a layer of its own, which its sight leaves out.
	void CreateAIDemo(Scene::Level& level, Scene::GameObject& camera, Scene::GameObject& fox);

	// Sets the parameter "speed" of the Animator of its game object for the speed of its NavAgent, so that the paws keep still on the
	// ground at the walking and the running speed: the blend tree of the controller plays only the walk at 0.5 and only the run at 1.
	CLASS()
	class FoxDemoDriver : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Update(float deltaSeconds) override;
	};
}
