#include "pch.h"
#include "FreeCameraController.h"

#include "..\Input\InputModule.h"
#include "..\Scene\World.h"

namespace CustomEngine
{
	void FreeCameraController::Start()
	{
		const Scene::CameraAngles angles = Scene::CameraAnglesFromRotation(GetGameObject().transform.rotation);
		m_yaw = angles.yaw;
		m_pitch = angles.pitch;
	}

	void FreeCameraController::Update(float deltaSeconds)
	{
		Input::InputModule& input = GetGameObject().GetLevel().GetWorld().GetModule<Input::InputModule>();
		const Input::CameraControls controls = input.GetCameraControls(deltaSeconds);
		Scene::Transform& transform = GetGameObject().transform;

		// UpdateCamera reads and writes only the position and the rotation.
		Scene::Camera camera = { transform.position, transform.rotation };
		Scene::CameraAngles angles = { m_yaw, m_pitch };
		Scene::UpdateCamera(camera, angles, controls.move, controls.look, controls.fast, deltaSeconds);
		m_yaw = angles.yaw;
		m_pitch = angles.pitch;
		transform.position = camera.position;
		transform.rotation = camera.rotation;
	}
}
