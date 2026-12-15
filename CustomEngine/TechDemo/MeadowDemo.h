#pragma once

#include "Scene\GameObject.h"
#include "Scene\World.h"

#include <filesystem>

namespace CustomEngine
{
	// A meadow in a level of its own from Assets\Levels\Meadow.json, behind the floor of the character course, of few game objects
	// with many objects each (Scene::MeshInstances): tufts of grass that cast no shadows, pebbles along a path, and rocks with colliders, onto which
	// balls fall. Meshes and how the level was made: Assets\Meshes\Meadow\README.md. The meadow starts inactive, so that it costs the
	// other demos nothing; I activates it and moves `camera` there (MeadowViews).
	void CreateMeadowDemo(Scene::World& world, const std::filesystem::path& assetRoot, Scene::GameObject& camera);

	// I moves `camera` to the edge of the meadow, then above it, then back to where it was, while the camera has a
	// FreeCameraController, which it replaces so that the controller starts from the new rotation. It activates the other game
	// objects of its level with the first view and deactivates them on the way back, and logs the numbers of objects of their
	// MeshInstances. Throws std::logic_error at the start without a camera.
	CLASS()
	class MeadowViews : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void Update(float deltaSeconds) override;

		PROPERTY() Scene::GameObject* camera = nullptr;

	private:
		void NextView();
		void SetMeadowActive(bool active);

		STATE() uint32_t m_view = 0;	// 0 where the camera was before the first view, then 1 + an index of the views.
		STATE() Math::Vector3 m_returnPosition = {};
		STATE() Math::Quaternion m_returnRotation = {};
	};
}
