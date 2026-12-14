#pragma once

#include "RHI\Device.h"
#include "Scene\Camera.h"
#include "Scene\PostProcessComponent.h"

#include <cstdint>
#include <memory>

namespace CustomEngine
{
	// The depth of field of Scene::PostProcessComponent: a blurred picture of the scene, half as large, in which each color covers the
	// circle that a lens spreads it over (DepthOfField.hlsli). The tone map pass shows it where the scene is out of focus.
	class DepthOfFieldPass
	{
	public:
		// What the tone map pass blends by, the last members of ToneMapDrawConstants in ToneMap.hlsli.
		struct Result
		{
			uint32_t depth;		// Bindless index of the depth buffer.
			uint32_t width;		// Of the blurred picture.
			uint32_t height;
			uint32_t picture;	// Bindless index of it: light in red, green and blue, in alpha how much of it shows over what is in focus.
			// The arguments of CircleOfConfusion.
			float nearZ;
			float farZ;
			float focusDistance;
			float blur;
			float largestCircle;
		};

		// The device must outlive the pass. The sample count is that of the scene texture and its depth buffer.
		DepthOfFieldPass(RHI::Device& device, uint32_t sampleCount);

		// Creates the textures for a scene of this size in pixels. Must be called before Draw.
		void SetSceneSize(uint32_t width, uint32_t height);

		// Outside BeginRendering and EndRendering: draws the blurred picture, in TextureState::PixelShaderRead, for the settings, whose
		// depthOfFieldBlur is above 0. The scene texture, which pixel shaders can read, and its depth buffer, in TextureState::DepthRead,
		// are of the size of SetSceneSize and seen by the camera. The bloom is the bindless index of the first level of BloomPass for this
		// scene; with the intensity 0 it is not read.
		Result Draw(RHI::CommandList& commandList, const RHI::Texture& scene, const RHI::DepthBuffer& depth, const Scene::Camera& camera,
			const Scene::PostProcessComponent& settings, uint32_t bloom, float bloomIntensity);

	private:
		RHI::Device& m_device;
		std::unique_ptr<RHI::GraphicsPipeline> m_firstPipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_blurPipeline;
		std::unique_ptr<RHI::Texture> m_reduced;	// The scene, half as large, with the circle of each texel.
		std::unique_ptr<RHI::Texture> m_blurred;
		uint32_t m_sceneWidth = 0;
		uint32_t m_sceneHeight = 0;
		uint32_t m_width = 0;
		uint32_t m_height = 0;
	};
}
