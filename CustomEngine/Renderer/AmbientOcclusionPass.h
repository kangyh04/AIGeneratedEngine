#pragma once

#include "RHI\Device.h"
#include "Scene\Camera.h"
#include "Scene\PostProcessComponent.h"

#include <cstdint>
#include <memory>

namespace CustomEngine
{
	constexpr uint32_t c_noAmbientOcclusion = UINT32_MAX;	// Matches c_noAmbientOcclusion in Lighting.hlsli.

	// The ambient occlusion of Scene::PostProcessComponent: how much of the light from all around reaches the surface in each pixel,
	// as far as the depth of the picture shows what is near it (AmbientOcclusion.hlsli).
	class AmbientOcclusionPass
	{
	public:
		// The device must outlive the pass.
		explicit AmbientOcclusionPass(RHI::Device& device);

		// Creates the textures for a scene of this size in pixels. Must be called before the other functions.
		void SetSceneSize(uint32_t width, uint32_t height);

		// Bindless index of the texture that Draw leaves the result in, 1 in red where all light reaches the surface. Fixed until the
		// next SetSceneSize.
		uint32_t GetBindlessIndex() const { return m_occlusion->GetBindlessIndex(); }

		// Outside BeginRendering and EndRendering: draws the result, in TextureState::PixelShaderRead, for the intensity and the radius
		// of the settings, both above 0. The depth, one slice of the size of SetSceneSize in TextureState::PixelShaderRead, is that of
		// the scene through the projection of the camera.
		void Draw(RHI::CommandList& commandList, const RHI::DepthTexture& depth, const Scene::Camera& camera,
			const Scene::PostProcessComponent& settings);

	private:
		RHI::Device& m_device;
		std::unique_ptr<RHI::GraphicsPipeline> m_pipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_blurPipeline;
		std::unique_ptr<RHI::Texture> m_occlusion;
		std::unique_ptr<RHI::Texture> m_blurred;	// Along the rows, between the two passes of the blur.
		uint32_t m_width = 0;
		uint32_t m_height = 0;
	};
}
