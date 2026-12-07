#include "pch.h"
#include "FreeCameraController.h"

#include "..\Input\InputModule.h"
#include "..\Scene\World.h"

namespace CustomEngine
{
	void FreeCameraController::Start()
	{
		m_angles = Scene::CameraAnglesFromRotation(GetGameObject().transform.rotation);
	}

	void FreeCameraController::Update(float deltaSeconds)
	{
		Input::InputModule& input = GetGameObject().GetLevel().GetWorld().GetModule<Input::InputModule>();
		const Input::CameraControls controls = input.GetCameraControls(deltaSeconds);
		Scene::Transform& transform = GetGameObject().transform;

		// UpdateCamera reads and writes only the position and the rotation.
		Scene::Camera camera = { transform.position, transform.rotation };
		Scene::UpdateCamera(camera, m_angles, controls.move, controls.look, controls.fast, deltaSeconds);
		transform.position = camera.position;
		transform.rotation = camera.rotation;
	}
}
