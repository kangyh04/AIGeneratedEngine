#include "pch.h"
#include "MeadowDemo.h"

#include "..\Common\Log.h"
#include "..\Input\FreeCameraController.h"
#include "..\Input\InputModule.h"
#include "..\Scene\AssetPath.h"
#include "..\Scene\CameraController.h"
#include "..\Scene\LevelFile.h"
#include "..\Scene\MeshInstances.h"

namespace CustomEngine
{
	namespace
	{
		// Where the level puts the middle of the meadow: its ground of 48 m starts at the back edge of the floor of the character course
		// (x from -6 to 6, z from 6 to 18, its top at y = -0.51) and is level with it.
		constexpr Math::Vector3 c_origin = { 0.0f, -0.51f, 42.0f };

		// From above the edge of the meadow at +z, looking at its middle, and from high above that edge.
		constexpr Math::Vector3 c_viewPositions[] = { { 0.0f, 2.0f, 26.0f }, { 0.0f, 18.0f, 30.0f } };
		constexpr Math::Vector3 c_viewTarget = { 0.0f, 0.0f, 0.0f };
		constexpr const char* c_viewNames[] = { "가장자리에서 본다", "위에서 본다" };

		constexpr int c_viewKey = 'I';
	}

	void CreateMeadowDemo(Scene::World& world, const std::filesystem::path& assetRoot, Scene::GameObject& camera)
	{
		Scene::Level& level = Scene::LevelFile::LoadFile(world, Scene::AssetFilePath(assetRoot, "Levels/Meadow.json"), assetRoot);
		level.CreateGameObject("Meadow views")->AddComponent<MeadowViews>()->camera = &camera;
	}

	void MeadowViews::Start()
	{
		if (camera == nullptr)
		{
			throw std::logic_error(std::format("The MeadowViews of the game object \"{}\" has no camera.", GetGameObject().name));
		}
	}

	void MeadowViews::Update(float)
	{
		if (GetGameObject().GetLevel().GetWorld().GetModule<Input::InputModule>().WasKeyPressed(c_viewKey))
		{
			NextView();
		}
	}

	void MeadowViews::NextView()
	{
		FreeCameraController* const controller = camera->GetComponent<FreeCameraController>();
		if (controller == nullptr)
		{
			Log("풀밭 장면: 자유 카메라일 때만 I로 옮긴다");
			return;
		}
		Scene::Transform& transform = camera->transform;
		if (m_view == 0)
		{
			m_returnPosition = transform.position;
			m_returnRotation = transform.rotation;
		}
		m_view = (m_view + 1) % (static_cast<uint32_t>(std::size(c_viewPositions)) + 1);
		if (m_view == 0)
		{
			transform.position = m_returnPosition;
			transform.rotation = m_returnRotation;
			SetMeadowActive(false);
			Log("풀밭 장면에서 돌아왔다");
		}
		else
		{
			const Math::Vector3 position = c_origin + c_viewPositions[m_view - 1];
			transform.position = position;
			transform.rotation = Scene::CameraRotation(Scene::LookAtAngles(position, c_origin + c_viewTarget));
			SetMeadowActive(true);
			Log("풀밭 장면: {}", c_viewNames[m_view - 1]);
		}
		controller->Destroy();
		camera->AddComponent<FreeCameraController>();
	}

	void MeadowViews::SetMeadowActive(bool active)
	{
		uint32_t gameObjects = 0;
		uint32_t objects = 0;
		for (const std::unique_ptr<Scene::GameObject>& gameObject : GetGameObject().GetLevel().GetGameObjects())
		{
			if (gameObject.get() == &GetGameObject())
			{
				continue;
			}
			gameObject->active = active;
			gameObjects++;
			if (const Scene::MeshInstances* const instances = gameObject->GetComponent<Scene::MeshInstances>())
			{
				objects += instances->GetCount();
			}
		}
		if (active)
		{
			Log("풀밭 장면: 게임오브젝트 {}개, 그중 MeshInstances의 물체 {}개", gameObjects, objects);
		}
	}
}
