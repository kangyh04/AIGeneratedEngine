#pragma once

#include "Scene\GameObject.h"
#include "Scene\World.h"

namespace CustomEngine
{
	// A field of about 900 game objects in a level of its own, far from the other demos: rocks, balls and boxes on a floor, fixed
	// colliders but for some that fall onto the floor, for watching how many of them the camera pass draws as the camera turns and
	// how long physics takes with each broad phase (-broadphase=). The field starts inactive, so that it costs the other demos
	// nothing; G activates it and moves `camera` there (CullingDemoViews).
	void CreateCullingDemo(Scene::World& world, Scene::GameObject& camera);

	// G moves `camera` to the edge of the culling demo looking into the field, then looking out of it, then back to where it was,
	// while the camera has a FreeCameraController, which it replaces so that the controller starts from the new rotation. It
	// activates the other game objects of its level with the first view and deactivates them on the way back. While the camera is
	// at the field it logs every 2 seconds how many game objects the camera pass drew of those that draw, the physics
	// time per frame and the broad phase. Throws std::logic_error at the start without a camera.
	CLASS()
	class CullingDemoViews : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void Update(float deltaSeconds) override;

		PROPERTY() Scene::GameObject* camera = nullptr;

	private:
		void NextView();
		void SetFieldActive(bool active);

		STATE() uint32_t m_view = 0;	// 0 where the camera was before the first view, then 1 + an index of the views.
		STATE() Math::Vector3 m_returnPosition = {};
		STATE() Math::Quaternion m_returnRotation = {};
		STATE() float m_seconds = 0.0f;	// Since the last log line.
		STATE() uint32_t m_frames = 0;
		STATE() float m_physicsMilliseconds = 0.0f;
		STATE() uint32_t m_physicsSteps = 0;
	};
}
