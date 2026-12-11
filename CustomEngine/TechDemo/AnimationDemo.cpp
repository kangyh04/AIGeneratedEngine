#include "pch.h"
#include "AnimationDemo.h"

#include "Rotator.h"

#include "..\Plugins\Animation\Animator.h"
#include "..\Scene\MeshRenderer.h"

#include <cmath>
#include <variant>

namespace CustomEngine
{
	namespace
	{
		constexpr char c_controllerPath[] = "Animations/DemoController.json";

		// Behind the cube and above its top, so that the camera sees it over the cube without the cube hiding it.
		constexpr Math::Vector3 c_rootPosition = { 0.0f, 0.65f, -0.7f };

		// The head stands on the body, whose scale its local position and size take.
		constexpr float c_bodySize = 0.16f;
		constexpr Math::Vector3 c_headPosition = { 0.0f, 0.8f, 0.0f };
		constexpr float c_headSize = 0.6f;

		// Out of the reach of the body, which sways up to 0.45 m and is 0.16 m wide.
		constexpr Math::Vector3 c_spinnerPosition = { 0.8f, 0.0f, 0.0f };
		constexpr float c_spinnerSize = 0.14f;
		constexpr Math::Vector3 c_markerPosition = { -0.8f, 0.0f, 0.0f };
		constexpr float c_markerSize = 0.1f;

		// "speed" goes from 0 to 1 and back over 2 pi / c_speedRadiansPerSecond seconds.
		constexpr float c_speedRadiansPerSecond = 0.8f;
		constexpr float c_hopPeriodSeconds = 3.5f;
		constexpr float c_firstHopSeconds = 2.0f;

		Scene::GameObject* AddCube(Scene::Level& level, const char* name, Scene::GameObject* parent, const Math::Vector3& position, float size)
		{
			Scene::GameObject* const cube = level.CreateGameObject(name);
			cube->transform.SetParent(&parent->transform);
			cube->transform.position = position;
			cube->transform.scale = { size, size, size };
			cube->AddComponent<Scene::MeshRenderer>();
			return cube;
		}
	}

	void CreateAnimationDemo(Scene::Level& level)
	{
		Scene::GameObject* const root = level.CreateGameObject("Animated");
		root->transform.position = c_rootPosition;
		Scene::GameObject* const body = AddCube(level, "Body", root, {}, c_bodySize);
		AddCube(level, "Head", body, c_headPosition, c_headSize);
		AddCube(level, "Spinner", root, c_spinnerPosition, c_spinnerSize)->AddComponent<Rotator>();
		Scene::GameObject* const marker = AddCube(level, "Marker", root, c_markerPosition, c_markerSize);

		root->AddComponent<Animation::Animator>()->controller = c_controllerPath;
		root->AddComponent<AnimationDemoDriver>();
		root->AddComponent<PulseListener>()->marker = marker;
	}

	void AnimationDemoDriver::Update(float deltaSeconds)
	{
		Animation::Animator* const animator = GetGameObject().GetComponent<Animation::Animator>();
		m_seconds += deltaSeconds;
		animator->SetFloat("speed", 0.5f - 0.5f * std::cos(m_seconds * c_speedRadiansPerSecond));
		if (m_seconds >= c_firstHopSeconds + static_cast<float>(m_hops) * c_hopPeriodSeconds)
		{
			animator->SetTrigger("hop");
			m_hops++;
		}
	}

	void PulseListener::OnAnimationEvent(const Animation::AnimationEvent& event)
	{
		const float* const size = std::get_if<float>(&event.key.argument);
		if (event.key.name == "pulse" && size != nullptr && marker != nullptr)
		{
			marker->transform.scale = { *size, *size, *size };
		}
	}
}
