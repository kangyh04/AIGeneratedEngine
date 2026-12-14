#include "pch.h"
#include "AmbientOcclusionPass.h"

#include "..\Common\Win32Helper.h"

namespace CustomEngine
{
	namespace
	{
		constexpr RHI::Format c_occlusionFormat = RHI::Format::R8G8B8A8Unorm;

		// Matches AmbientOcclusionDrawConstants in AmbientOcclusion.hlsli.
		struct AmbientOcclusionDrawConstants
		{
			uint32_t depth;
			uint32_t occlusion;
			uint32_t width;
			uint32_t height;
			float nearZ;
			float farZ;
			float pixelsPerMeter;
			float radius;
			int32_t blurStepX;
			int32_t blurStepY;
			float intensity;
		};
		static_assert(sizeof(AmbientOcclusionDrawConstants) == 44);
	}

	AmbientOcclusionPass::AmbientOcclusionPass(RHI::Device& device) :
		m_device(device)
	{
		const std::vector<std::byte> meshShader = ReadData(L"BackgroundMeshShader.cso");
		const auto createPipeline = [&](const wchar_t* pixelShaderFile, const char* name)
		{
			const std::vector<std::byte> pixelShader = ReadData(pixelShaderFile);
			return device.CreateGraphicsPipeline({
				.MeshShader = meshShader,
				.PixelShader = pixelShader,
				.RenderTargetFormat = c_occlusionFormat,
				.Blend = RHI::BlendMode::None,
				.Depth = RHI::DepthMode::Off,
				.Cull = RHI::CullMode::None }, name);
		};
		m_pipeline = createPipeline(L"AmbientOcclusionPixelShader.cso", "Ambient occlusion pipeline");
		m_blurPipeline = createPipeline(L"AmbientOcclusionBlurPixelShader.cso", "Ambient occlusion blur pipeline");
	}

	void AmbientOcclusionPass::SetSceneSize(uint32_t width, uint32_t height)
	{
		m_width = width;
		m_height = height;
		m_occlusion = m_device.CreateRenderTexture(width, height, c_occlusionFormat, 1, {}, "Ambient occlusion");
		m_blurred = m_device.CreateRenderTexture(width, height, c_occlusionFormat, 1, {}, "Ambient occlusion blurred along rows");
	}

	void AmbientOcclusionPass::Draw(RHI::CommandList& commandList, const RHI::DepthTexture& depth, const Scene::Camera& camera,
		const Scene::PostProcessComponent& settings)
	{
		AmbientOcclusionDrawConstants constants =
		{
			.depth = depth.GetBindlessIndex(),
			.width = m_width,
			.height = m_height,
			.nearZ = camera.nearZ,
			.farZ = camera.farZ,
			.pixelsPerMeter = static_cast<float>(m_height) / (2.0f * std::tan(camera.fovAngleY / 2.0f)),
			.radius = settings.ambientOcclusionRadius,
			.intensity = settings.ambientOcclusionIntensity,
		};
		const auto draw = [&](RHI::Texture& target, const RHI::GraphicsPipeline& pipeline)
		{
			commandList.TextureBarrier(target, RHI::TextureState::Undefined, RHI::TextureState::RenderTarget);
			commandList.BeginRendering(target);
			commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height) });
			commandList.SetScissorRect({ 0, 0, m_width, m_height });
			commandList.SetPipeline(pipeline);
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(1);
			commandList.EndRendering();
			commandList.TextureBarrier(target, RHI::TextureState::RenderTarget, RHI::TextureState::PixelShaderRead);
		};
		draw(*m_occlusion, *m_pipeline);
		constants.occlusion = m_occlusion->GetBindlessIndex();
		constants.blurStepX = 1;
		draw(*m_blurred, *m_blurPipeline);
		constants.occlusion = m_blurred->GetBindlessIndex();
		constants.blurStepX = 0;
		constants.blurStepY = 1;
		draw(*m_occlusion, *m_blurPipeline);
	}
}
