#pragma once

#include "RHI\Device.h"
#include "Scene\World.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>

namespace CustomEngine
{
	constexpr uint32_t c_noEnvironment = UINT32_MAX;	// Matches c_noEnvironment in Lighting.hlsli.

	// The environment of a world (Scene::EnvironmentComponent): the cubes and the BRDF table that light the surfaces from all around
	// (Lighting.hlsli), and the background, the sharpest mip of the specular cube in the direction of each pixel. Makes the BRDF
	// table when it is created and loads each environment file once, on the first frame that needs it, so a new device needs a new
	// pass. Throws std::runtime_error for an environment file that cannot be loaded.
	class EnvironmentPass
	{
	public:
		// The environment fields of FrameConstants in Frame.hlsli: bindless indices, specular c_noEnvironment for a world without an
		// environment.
		struct Lighting
		{
			uint32_t specular;
			uint32_t irradiance;
			uint32_t brdf;
			uint32_t sampler;
			float intensity;
			uint32_t specularMipCount;
		};

		// The device must outlive the pass. The sample count is that of the render target and the depth buffer. Environments name their
		// files by asset paths below the root.
		EnvironmentPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, uint32_t sampleCount,
			std::filesystem::path assetRoot);

		// The environment that Scene::FindEnvironment returns, which throws for one that it rejects.
		Lighting GetLighting(const Scene::World& world);

		// First between BeginRendering and EndRendering, as it neither tests nor writes depth and everything else draws over it: the
		// background of the environment of the frame constants (the bindless index of FrameConstants of Frame.hlsli), nothing
		// without an environment.
		void DrawBackground(RHI::CommandList& commandList, const Lighting& lighting, uint32_t frameConstants);

	private:
		struct LoadedEnvironment
		{
			std::unique_ptr<RHI::SampledTexture> specular;
			std::unique_ptr<RHI::SampledTexture> irradiance;
			uint32_t specularMipCount;
		};

		RHI::Device& m_device;
		std::filesystem::path m_assetRoot;
		std::unique_ptr<RHI::SampledTexture> m_brdf;
		std::unique_ptr<RHI::GraphicsPipeline> m_pipeline;
		std::map<std::string, LoadedEnvironment, std::less<>> m_environments;	// By asset path.
	};
}
