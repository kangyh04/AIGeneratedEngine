#include "pch.h"
#include "MeshDemo.h"

#include "..\Animation\Animator.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\SkinnedMeshRenderer.h"

namespace CustomEngine
{
	namespace
	{
		constexpr char c_pedestalMesh[] = "Meshes/Pedestal.mesh";

		// On the top of the floor near its front edge, left of the walking figure and in front of the falling boxes.
		constexpr Math::Vector3 c_pedestalPosition = { -1.25f, -0.51f, 0.62f };

		constexpr char c_foxMesh[] = "Meshes/Fox/Fox.mesh";
		constexpr char c_foxController[] = "Animations/FoxController.json";

		// On the top of the floor at its front right, seen from the side as it faces right: out of the reach of the corners of the
		// cube (0.71 m from its axis), below the bubbles, and in front of the sign but lower on the screen. The model is about 80
		// units tall and 155 long, so the scale makes it 0.28 m tall and 0.54 m long.
		constexpr Math::Vector3 c_foxPosition = { 0.78f, -0.51f, 0.62f };
		constexpr float c_foxScale = 0.0035f;
		constexpr float c_foxYawRadians = std::numbers::pi_v<float> / 2.0f;
		constexpr Math::Vector3 c_upAxis = { 0.0f, 1.0f, 0.0f };

		// "speed" goes from 0 to 1 and back over 2 pi / c_speedRadiansPerSecond seconds.
		constexpr float c_speedRadiansPerSecond = 0.5f;
	}

	void CreateMeshDemo(Scene::Level& level)
	{
		Scene::GameObject* const pedestal = level.CreateGameObject("Pedestal");
		pedestal->transform.position = c_pedestalPosition;
		pedestal->AddComponent<Scene::MeshRenderer>()->mesh = c_pedestalMesh;

		Scene::GameObject* const fox = level.CreateGameObject("Fox");
		fox->transform.position = c_foxPosition;
		fox->transform.rotation = Math::QuaternionFromAxisAngle(c_upAxis, c_foxYawRadians);
		fox->transform.scale = { c_foxScale, c_foxScale, c_foxScale };
		fox->AddComponent<Scene::SkinnedMeshRenderer>()->mesh = c_foxMesh;
		fox->AddComponent<Animation::Animator>()->controller = c_foxController;
		fox->AddComponent<FoxDemoDriver>();
	}

	void FoxDemoDriver::Update(float deltaSeconds)
	{
		m_seconds += deltaSeconds;
		GetGameObject().GetComponent<Animation::Animator>()->SetFloat("speed", 0.5f - 0.5f * std::cos(m_seconds * c_speedRadiansPerSecond));
	}
}
