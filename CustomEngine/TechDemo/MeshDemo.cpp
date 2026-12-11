#include "pch.h"
#include "MeshDemo.h"

#include "AudioDemo.h"

#include "..\Plugins\Animation\Animator.h"
#include "..\Physics\Collider.h"
#include "..\Scene\CameraController.h"
#include "..\Scene\EnvironmentComponent.h"
#include "..\Scene\LightComponents.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\SkinnedMeshRenderer.h"

namespace CustomEngine
{
	namespace
	{
		constexpr char c_pedestalMesh[] = "Meshes/Pedestal.mesh";

		// On the top of the floor near its front edge, left of the walking figure and in front of the falling boxes.
		constexpr Math::Vector3 c_pedestalPosition = { -1.25f, -0.51f, 0.62f };
		// Around its origin on the floor: as wide as its base and, above the floor, as high as the top of the crate (0.36 m).
		constexpr Math::Vector3 c_pedestalColliderSize = { 0.3f, 0.72f, 0.3f };

		constexpr char c_foxMesh[] = "Meshes/Fox/Fox.mesh";
		constexpr char c_foxController[] = "Animations/FoxController.json";

		// On the top of the floor at its front right, seen from the side as it faces right: out of the reach of the corners of the
		// cube (0.71 m from its axis), below the bubbles, and in front of the sign but lower on the screen. The model is about 80
		// units tall and 155 long, so the scale makes it 0.28 m tall and 0.54 m long.
		constexpr Math::Vector3 c_foxPosition = { 0.78f, -0.51f, 0.62f };
		constexpr float c_foxScale = 0.0035f;
		constexpr float c_foxYawRadians = std::numbers::pi_v<float> / 2.0f;
		constexpr Math::Vector3 c_upAxis = { 0.0f, 1.0f, 0.0f };

		// Above the right of the floor, behind the falling boxes and above the sign and the bubbles.
		constexpr char c_spheresMesh[] = "Meshes/MaterialSpheres.mesh";
		constexpr Math::Vector3 c_spheresPosition = { 1.75f, 0.72f, -0.6f };

		// Above the left of the floor, behind the falling boxes and left of the cube, turned toward the camera.
		constexpr char c_tileMesh[] = "Meshes/NormalTile.mesh";
		constexpr Math::Vector3 c_tilePosition = { -1.4f, 0.22f, -0.45f };
		constexpr float c_tileYawRadians = 0.6f;

		// Between the pedestal and the walking figure, a little above the floor. The point light in it lights the floor around it and
		// the side of the pedestal.
		constexpr char c_lampMesh[] = "Meshes/Lamp.mesh";
		constexpr Math::Vector3 c_lampPosition = { -0.95f, -0.35f, 0.5f };
		constexpr Math::Vector3 c_lampColor = { 1.0f, 0.8f, 0.5f };
		constexpr float c_lampIntensity = 0.3f;
		constexpr float c_lampRange = 1.5f;
		// The lamp is a cube of 0.1 m, low enough above the floor that the fox would walk into it.
		constexpr Math::Vector3 c_lampColliderSize = { 0.1f, 0.1f, 0.1f };

		// The sun that the build takes out of the environment below gives its light as this directional light, which shines from this
		// point toward the origin, so that the light counts once: the values that EnvironmentConverter prints for the .hdr.
		constexpr Math::Vector3 c_sunPosition = { 0.5809f, 0.1644f, -0.7972f };
		constexpr Math::Vector3 c_sunColor = { 1.0f, 0.8387f, 0.6021f };
		constexpr float c_sunIntensity = 11.7579f;
		constexpr Math::Vector3 c_origin = { 0.0f, 0.0f, 0.0f };

		// Above and in front of the fox, aimed at its body.
		constexpr Math::Vector3 c_spotPosition = { 0.78f, 0.35f, 1.0f };
		constexpr Math::Vector3 c_spotTarget = { 0.78f, -0.45f, 0.62f };
		constexpr Math::Vector3 c_spotColor = { 0.6f, 0.8f, 1.0f };
		constexpr float c_spotIntensity = 2.0f;
		constexpr float c_spotRange = 3.0f;
		constexpr float c_spotInnerConeAngle = 0.2f;
		constexpr float c_spotOuterConeAngle = 0.35f;

		// The light from all around and the background, which the build converts from Assets\Environments\aarfontein_dirt_road_1k.hdr.
		constexpr char c_environment[] = "Environments/aarfontein_dirt_road_1k.environment";

		// Lights shine along their local -z axis, as cameras look, so the rotation of a camera that looks at the target aims them.
		Math::Quaternion Aim(const Math::Vector3& from, const Math::Vector3& to)
		{
			return Scene::CameraRotation(Scene::LookAtAngles(from, to));
		}
	}

	Scene::GameObject& CreateMeshDemo(Scene::Level& level)
	{
		Scene::GameObject* const pedestal = level.CreateGameObject("Pedestal");
		pedestal->transform.position = c_pedestalPosition;
		pedestal->AddComponent<Scene::MeshRenderer>()->mesh = c_pedestalMesh;
		pedestal->AddComponent<Physics::BoxCollider>()->size = c_pedestalColliderSize;

		Scene::GameObject* const fox = level.CreateGameObject("Fox");
		fox->transform.position = c_foxPosition;
		fox->transform.rotation = Math::QuaternionFromAxisAngle(c_upAxis, c_foxYawRadians);
		fox->transform.scale = { c_foxScale, c_foxScale, c_foxScale };
		fox->AddComponent<Scene::SkinnedMeshRenderer>()->mesh = c_foxMesh;
		fox->AddComponent<Animation::Animator>()->controller = c_foxController;
		AddFootstepSound(*fox);

		Scene::GameObject* const spheres = level.CreateGameObject("Material spheres");
		spheres->transform.position = c_spheresPosition;
		spheres->AddComponent<Scene::MeshRenderer>()->mesh = c_spheresMesh;

		Scene::GameObject* const tile = level.CreateGameObject("Normal tile");
		tile->transform.position = c_tilePosition;
		tile->transform.rotation = Math::QuaternionFromAxisAngle(c_upAxis, c_tileYawRadians);
		tile->AddComponent<Scene::MeshRenderer>()->mesh = c_tileMesh;

		Scene::GameObject* const lamp = level.CreateGameObject("Lamp");
		lamp->transform.position = c_lampPosition;
		lamp->AddComponent<Scene::MeshRenderer>()->mesh = c_lampMesh;
		lamp->AddComponent<Physics::BoxCollider>()->size = c_lampColliderSize;
		Scene::PointLightComponent* const lampLight = lamp->AddComponent<Scene::PointLightComponent>();
		lampLight->color = c_lampColor;
		lampLight->intensity = c_lampIntensity;
		lampLight->range = c_lampRange;
		lampLight->castShadows = true;

		Scene::GameObject* const sun = level.CreateGameObject("Sun");
		sun->transform.rotation = Aim(c_sunPosition, c_origin);
		Scene::DirectionalLightComponent* const sunLight = sun->AddComponent<Scene::DirectionalLightComponent>();
		sunLight->color = c_sunColor;
		sunLight->intensity = c_sunIntensity;
		sunLight->castShadows = true;

		Scene::GameObject* const spot = level.CreateGameObject("Spot light");
		spot->transform.position = c_spotPosition;
		spot->transform.rotation = Aim(c_spotPosition, c_spotTarget);
		Scene::SpotLightComponent* const spotLight = spot->AddComponent<Scene::SpotLightComponent>();
		spotLight->color = c_spotColor;
		spotLight->intensity = c_spotIntensity;
		spotLight->range = c_spotRange;
		spotLight->innerConeAngle = c_spotInnerConeAngle;
		spotLight->outerConeAngle = c_spotOuterConeAngle;
		spotLight->castShadows = true;

		level.CreateGameObject("Environment")->AddComponent<Scene::EnvironmentComponent>()->environment = c_environment;
		return *fox;
	}
}
