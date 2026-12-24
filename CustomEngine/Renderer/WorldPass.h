#pragma once

#include "..\Math\Matrix4x4.h"
#include "..\RHI\Device.h"
#include "..\Scene\Camera.h"
#include "..\Scene\World.h"

#include <filesystem>
#include <memory>

namespace CustomEngine
{
	// What a plugin draws of a world with the renderer (WorldRenderer.h), at three points of each frame that has an active camera,
	// and what it loads for a level before. The passes run in the order of the plugins.
	class WorldPass
	{
	public:
		virtual ~WorldPass() = default;

		// Once for each level of the world, in the first frame that the renderer draws with it, also without a camera, outside
		// BeginRendering and EndRendering and before Update: loads what the components of the level draw with, also of those that are
		// not enabled or whose game objects are inactive, so that no later frame waits for it.
		virtual void Preload(const Scene::Level& /*level*/) {}

		// Once per frame with a camera, outside BeginRendering and EndRendering, before the shadow maps and the main pass.
		virtual void Update(RHI::CommandList& commandList, const Scene::World& world, const Scene::Camera& camera) = 0;

		// Between BeginRendering and EndRendering of each slice of a shadow map that the frame draws, after Update: the depth of what
		// casts shadows, through the view-projection matrix of the slice.
		virtual void DrawShadows(RHI::CommandList& commandList, const Math::Matrix4x4& viewProjection) = 0;

		// Between BeginRendering and EndRendering after the translucent world sprites and before the screen sprites and the UI, after
		// Update: tests depth without writing it. The depth buffer, which the camera drew with the view-projection matrix, has the sample
		// count of CreateWorldPassFunction and is in RHI::TextureState::DepthRead.
		virtual void Draw(RHI::CommandList& commandList, const Math::Matrix4x4& viewProjection, const Scene::Camera& camera,
			const RHI::DepthBuffer& depthBuffer) = 0;
	};

	// Creates a pass for a device that outlives it, with the formats of the render target and the depth buffer, the sample count of
	// both, 1 or RHI::c_multisampleCount, the format and the bias of the shadow maps, which have one sample, and the folder of the
	// assets.
	using CreateWorldPassFunction = std::unique_ptr<WorldPass> (*)(RHI::Device& device, RHI::Format renderTargetFormat,
		RHI::Format depthFormat, uint32_t sampleCount, RHI::Format shadowFormat, const RHI::DepthBias& shadowBias,
		const std::filesystem::path& assetRoot);
}
