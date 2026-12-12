#pragma once

#include "Scene\CameraController.h"
#include "Scene\GameObject.h"

namespace CustomEngine
{
	// Turns and moves its game object like a free camera, with the camera controls of the input module of its world. Starts from the
	// rotation of the game object, which loses its roll.
	CLASS()
	class FreeCameraController : public Scene::Component
	{
		GENERATED_BODY()
	public:
		FreeCameraController() : Component(Scene::TickGroup::PrePhysics) {}

		void Start() override;
		void Update(float deltaSeconds) override;

	private:
		// Scene::CameraAngles, apart so that a snapshot of the world saves them.
		STATE() float m_yaw = 0.0f;
		STATE() float m_pitch = 0.0f;
	};
}
