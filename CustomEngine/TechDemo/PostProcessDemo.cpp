#include "pch.h"
#include "PostProcessDemo.h"

#include "..\Input\InputModule.h"
#include "..\Scene\PostProcessComponent.h"
#include "..\Scene\World.h"

namespace CustomEngine
{
	namespace
	{
		constexpr int c_setKey = 'P';

		// What the sets share. The bloom is weak, since the sun of the environment is so bright that more of it whitens the sky around
		// the sun, and what is drawn stays readable; the corners darken by a quarter.
		constexpr float c_bloomIntensity = 0.05f;
		constexpr float c_ambientOcclusionIntensity = 1.0f;
		constexpr float c_vignette = 0.25f;
		// From where the camera starts, the cube and the boxes next to it are about this far away; the land behind blurs.
		constexpr float c_focusDistance = 1.5f;
		constexpr float c_depthOfFieldBlur = 0.01f;

		struct PostProcessSet
		{
			const char* name;
			bool subtle;	// Bloom, ambient occlusion and vignette.
			bool depthOfField;
			bool autoExposure;
		};
		constexpr PostProcessSet c_sets[] = {
			{ .name = "기본(블룸, 차폐, 비네트)", .subtle = true },
			{ .name = "기본 + 피사계 심도", .subtle = true, .depthOfField = true },
			{ .name = "기본 + 자동 노출", .subtle = true, .autoExposure = true },
			{ .name = "모두 끔" },
		};

		void Apply(const PostProcessSet& set, Scene::PostProcessComponent& settings)
		{
			settings.bloomIntensity = set.subtle ? c_bloomIntensity : 0.0f;
			settings.ambientOcclusionIntensity = set.subtle ? c_ambientOcclusionIntensity : 0.0f;
			settings.vignette = set.subtle ? c_vignette : 0.0f;
			settings.depthOfFieldBlur = set.depthOfField ? c_depthOfFieldBlur : 0.0f;
			settings.focusDistance = c_focusDistance;
			settings.autoExposure = set.autoExposure;
		}
	}

	void CreatePostProcessDemo(Scene::GameObject& camera, SaveMenu& menu)
	{
		Apply(c_sets[0], *camera.AddComponent<Scene::PostProcessComponent>());
		camera.AddComponent<PostProcessSets>()->menu = &menu;
	}

	void PostProcessSets::Update(float)
	{
		Scene::GameObject& camera = GetGameObject();
		if (camera.GetLevel().GetWorld().GetModule<Input::InputModule>().WasKeyPressed(c_setKey))
		{
			m_set = (m_set + 1) % static_cast<uint32_t>(std::size(c_sets));
			Apply(c_sets[m_set], *camera.GetComponent<Scene::PostProcessComponent>());
			menu->ShowStatus(std::format("후처리: {}", c_sets[m_set].name));
		}
	}
}
