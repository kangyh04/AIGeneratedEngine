#pragma once

#include "RHI\Device.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace CustomEngine
{
	// The glow around what is bright in the scene texture (SceneColor.hlsli), as the lens of a camera scatters it: the scene, half as
	// large and without what is below a threshold, then half as large again and again, and from the smallest level on each added to the
	// one above it, blurred, so that the first level has the glow of all of them (Bloom.hlsli).
	class BloomPass
	{
	public:
		struct Level
		{
			std::unique_ptr<RHI::Texture> texture;
			uint32_t width;
			uint32_t height;
		};

		// The device must outlive the pass. The sample count is that of the scene texture.
		BloomPass(RHI::Device& device, uint32_t sampleCount);

		// Creates the levels for a scene texture of this size in pixels. Must be called before Draw.
		void SetSceneSize(uint32_t width, uint32_t height);

		// Outside BeginRendering and EndRendering: draws the levels from the scene texture of the size of SetSceneSize, which pixel
		// shaders can read, and returns the first one, in TextureState::PixelShaderRead. Null for a scene too small for a level of
		// 2 x 2 texels.
		const Level* Draw(RHI::CommandList& commandList, const RHI::Texture& scene, float threshold);

	private:
		RHI::Device& m_device;
		std::unique_ptr<RHI::GraphicsPipeline> m_firstPipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_downPipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_upPipeline;
		std::vector<Level> m_levels;	// Each half as large as the one before it, the first half as large as the scene.
		uint32_t m_sceneWidth = 0;
		uint32_t m_sceneHeight = 0;
	};
}
