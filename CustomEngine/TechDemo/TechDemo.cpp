#include "pch.h"

#include "AIDemo.h"
#include "AnimationDemo.h"
#include "AudioDemo.h"
#include "CharacterDemo.h"
#include "CullingDemo.h"
#include "HillDemo.h"
#include "MeadowDemo.h"
#include "MeshDemo.h"
#include "ParticleDemo.h"
#include "PhysicsDemo.h"
#include "PostProcessDemo.h"
#include "Rotator.h"
#include "SaveDemo.h"
#include "SpriteDemo.h"
#include "UIDemo.h"

#include "..\App.h"
#include "..\Audio\AudioListener.h"
#include "..\Input\FreeCameraController.h"
#include "..\Physics\Collider.h"
#include "..\Plugins\Animation\AnimationPlugin.h"
#include "..\Plugins\Network\NetworkPlugin.h"
#include "..\Plugins\Particles\ParticlePlugin.h"
#include "..\Scene\CameraComponent.h"
#include "..\Scene\MeshRenderer.h"

using namespace CustomEngine;

namespace
{
	constexpr wchar_t c_windowTitle[] = L"TechDemo";

	// The camera starts above the cube and looks down at it.
	constexpr Math::Vector3 c_cameraPosition = { 0.0f, 0.7f, 1.5f };
	constexpr Math::Vector3 c_cameraTarget = { 0.0f, -0.1f, 0.0f };

	// The corners of the turning cube of 1 m reach this far from its axis, so a sphere of this radius holds them as they turn.
	constexpr float c_cubeReach = 0.71f;

	// A camera that the input moves, looking down at a rotating cube, the physics demo around the cube, the animation demo above
	// it, the sprite demo around and over everything, the fox of the mesh demo moving by the AI demo, music, a campfire, and behind
	// the camera a character to control on a course of its own, with a hill of one mesh on its right and a meadow of many objects of
	// few game objects behind it, inactive until I, and far away a field of many game objects to watch culling and physics time in,
	// inactive until G. Keys save all of it and load it back, and change the post-processing.
	void CreateScene(Scene::World& world, const std::filesystem::path& assetRoot)
	{
		Scene::Level& level = world.AddLevel();

		Scene::GameObject* const camera = level.CreateGameObject("Camera");
		camera->transform.position = c_cameraPosition;
		camera->transform.rotation = Scene::CameraRotation(Scene::LookAtAngles(c_cameraPosition, c_cameraTarget));
		camera->AddComponent<Scene::CameraComponent>();
		camera->AddComponent<FreeCameraController>();
		camera->AddComponent<Audio::AudioListener>();

		Scene::GameObject* const cube = level.CreateGameObject("Cube");
		cube->AddComponent<Scene::MeshRenderer>();
		cube->AddComponent<Rotator>();
		cube->AddComponent<Physics::SphereCollider>()->radius = c_cubeReach;

		CreatePhysicsDemo(level);
		CreateAnimationDemo(level);
		CreateSpriteDemo(level);
		CreateAIDemo(level, *camera, CreateMeshDemo(level));
		CreateAudioDemo(level);
		CreatePostProcessDemo(*camera, CreateSaveDemo(level, *camera, CreateUIDemo(level)));
		CreateParticleDemo(world, assetRoot);
		CreateHillDemo(world, CreateCharacterDemo(world, *camera));
		CreateCullingDemo(world, *camera);
		CreateMeadowDemo(world, assetRoot, *camera);
	}

	// Their modules come after the graphics module and before the physics module, in this order.
	constexpr Plugin c_plugins[] = {
		{ .createModule = CreateFoxAIModule },
		Animation::c_plugin,
		Particles::c_plugin,
		Network::c_plugin,
	};
	constexpr Game c_game = { .windowTitle = c_windowTitle, .createScene = CreateScene, .plugins = c_plugins,
		.inputActions = "Input/Actions.json" };
}

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int showCommand)
{
	return RunGame(instance, showCommand, c_game);
}
