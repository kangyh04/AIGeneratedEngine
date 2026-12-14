#include "pch.h"
#include "DepthOfFieldPass.h"

#include "..\Common\Win32Helper.h"

namespace CustomEngine
{
	namespace
	{
		constexpr RHI::Format c_pictureFormat = RHI::Format::R16G16B16A16Float;

		// The radius of the largest circle as a part of the height of the picture. The number of samples that fill it is fixed
		// (DepthOfFieldBlurPixelShader.hlsl), so in a larger one very bright points would show as dots.
		constexpr float c_largestCircle = 0.02f;

		// Matches DepthOfFieldDrawConstants in DepthOfField.hlsli.
		struct DepthOfFieldDrawConstants
		{
			uint32_t source;
			uint32_t depth;
			uint32_t sourceWidth;
			uint32_t sourceHeight;
			float nearZ;
			float farZ;
			float focusDistance;
			float blur;
			float largestCircle;
			uint32_t bloom;
			float bloomIntensity;
		};
		static_assert(sizeof(DepthOfFieldDrawConstants) == 44);
	}

	DepthOfFieldPass::DepthOfFieldPass(RHI::Device& device, uint32_t sampleCount) :
		m_device(device)
	{
		const std::vector<std::byte> meshShader = ReadData(L"BackgroundMeshShader.cso");
		const auto createPipeline = [&](const wchar_t* pixelShaderFile, const char* name)
		{
			const std::vector<std::byte> pixelShader = ReadData(pixelShaderFile);
			return device.CreateGraphicsPipeline({
				.MeshShader = meshShader,
				.PixelShader = pixelShader,
				.RenderTargetFormat = c_pictureFormat,
				.Blend = RHI::BlendMode::None,
				.Depth = RHI::DepthMode::Off,
				.Cull = RHI::CullMode::None }, name);
		};
		m_firstPipeline = createPipeline(sampleCount > 1 ? L"DepthOfFieldFirstMultisampledPixelShader.cso" : L"DepthOfFieldFirstPixelShader.cso",
			"Depth of field first pipeline");
		m_blurPipeline = createPipeline(L"DepthOfFieldBlurPixelShader.cso", "Depth of field blur pipeline");
	}

	void DepthOfFieldPass::SetSceneSize(uint32_t width, uint32_t height)
	{
		m_sceneWidth = width;
		m_sceneHeight = height;
		// Rounded up, so that the last column and row of an odd size have a texel too.
		m_width = (width + 1) / 2;
		m_height = (height + 1) / 2;
		m_reduced = m_device.CreateRenderTexture(m_width, m_height, c_pictureFormat, 1, {}, "Depth of field reduced scene");
		m_blurred = m_device.CreateRenderTexture(m_width, m_height, c_pictureFormat, 1, {}, "Depth of field blurred scene");
	}

	DepthOfFieldPass::Result DepthOfFieldPass::Draw(RHI::CommandList& commandList, const RHI::Texture& scene, const RHI::DepthBuffer& depth,
		const Scene::Camera& camera, const Scene::PostProcessComponent& settings, uint32_t bloom, float bloomIntensity)
	{
		commandList.BeginEvent("Depth of field");
		const float sceneHeight = static_cast<float>(m_sceneHeight);
		DepthOfFieldDrawConstants constants =
		{
			.source = scene.GetBindlessIndex(),
			.depth = depth.GetBindlessIndex(),
			.sourceWidth = m_sceneWidth,
			.sourceHeight = m_sceneHeight,
			.nearZ = camera.nearZ,
			.farZ = camera.farZ,
			.focusDistance = settings.focusDistance,
			.blur = settings.depthOfFieldBlur * sceneHeight,
			// Toward the camera circles have no bound; they end at the size of those infinitely far away, so that all samples lie within
			// these too.
			.largestCircle = std::min(settings.depthOfFieldBlur, c_largestCircle) * sceneHeight,
			.bloom = bloom,
			.bloomIntensity = bloomIntensity,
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
		draw(*m_reduced, *m_firstPipeline);
		constants.source = m_reduced->GetBindlessIndex();
		constants.sourceWidth = m_width;
		constants.sourceHeight = m_height;
		draw(*m_blurred, *m_blurPipeline);
		commandList.EndEvent();
		return {
			.depth = constants.depth,
			.width = m_width,
			.height = m_height,
			.picture = m_blurred->GetBindlessIndex(),
			.nearZ = constants.nearZ,
			.farZ = constants.farZ,
			.focusDistance = constants.focusDistance,
			.blur = constants.blur,
			.largestCircle = constants.largestCircle };
	}
}
