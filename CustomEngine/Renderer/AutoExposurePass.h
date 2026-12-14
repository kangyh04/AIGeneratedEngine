#pragma once

#include "RHI\Device.h"
#include "Scene\PostProcessComponent.h"

#include <cstdint>
#include <memory>

namespace CustomEngine
{
	constexpr uint32_t c_noAutoExposure = UINT32_MAX;	// Matches c_noAutoExposure in SceneColor.hlsli.

	// The auto exposure of Scene::PostProcessComponent: after the world is drawn compute shaders measure its light and move a factor
	// toward what the picture needs (AutoExposure.hlsli). The factor stays on the GPU, as its logarithm to base 2, and scales the
	// light of the next frame.
	class AutoExposurePass
	{
	public:
		// The device must outlive the pass. The sample count is that of the scene texture.
		AutoExposurePass(RHI::Device& device, uint32_t sampleCount);

		// Once per frame, before its frame constants are written: what TotalExposure of SceneColor.hlsli takes for this frame,
		// c_noAutoExposure, the factor 1, without auto exposure and in the first frame with it.
		uint32_t BeginFrame(bool enabled);

		// In a frame with auto exposure, after the world is drawn, outside BeginRendering and EndRendering: measures the scene texture
		// of this size in pixels, in TextureState::ShaderRead, and moves the factor for the time of the frame, or all the way in the
		// first frame. An exposure of 0 shows no light to measure, so it keeps the factor.
		void Adapt(RHI::CommandList& commandList, const RHI::Texture& scene, uint32_t width, uint32_t height,
			const Scene::PostProcessComponent& settings, float frameSeconds);

	private:
		std::unique_ptr<RHI::ComputePipeline> m_histogramPipeline;
		std::unique_ptr<RHI::ComputePipeline> m_adaptPipeline;
		std::unique_ptr<RHI::WritableBuffer> m_histogram;	// Zeros between frames.
		std::unique_ptr<RHI::WritableBuffer> m_stops;
		uint32_t m_frameStops = c_noAutoExposure;	// Of this frame, from BeginFrame.
		bool m_adapted = false;	// The stops are those of the last frame, not older ones.
	};
}
