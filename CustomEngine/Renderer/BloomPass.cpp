#include "pch.h"
#include "BloomPass.h"

#include "..\Common\Win32Helper.h"

namespace CustomEngine
{
	namespace
	{
		constexpr RHI::Format c_levelFormat = RHI::Format::R16G16B16A16Float;
		// The last of 6 levels is 20 x 12 texels for a scene of 720 lines, so the glow reaches across a good part of the picture.
		constexpr size_t c_maxLevels = 6;
		constexpr uint32_t c_minLevelSize = 2;	// Of the shorter side: a level of one texel across only shifts the whole picture.

		// Matches BloomDrawConstants in Bloom.hlsli.
		struct BloomDrawConstants
		{
			uint32_t source;
			uint32_t sourceSampler;
			uint32_t sourceWidth;
			uint32_t sourceHeight;
			float threshold;
			float scale;
		};
		static_assert(sizeof(BloomDrawConstants) <= RHI::c_maxDrawConstantsSize);
	}

	BloomPass::BloomPass(RHI::Device& device, uint32_t sampleCount) :
		m_device(device)
	{
		const std::vector<std::byte> meshShader = ReadData(L"BackgroundMeshShader.cso");
		const auto createPipeline = [&](const wchar_t* pixelShaderFile, RHI::BlendMode blend, const char* name)
		{
			const std::vector<std::byte> pixelShader = ReadData(pixelShaderFile);
			return device.CreateGraphicsPipeline({
				.MeshShader = meshShader,
				.PixelShader = pixelShader,
				.RenderTargetFormat = c_levelFormat,
				.Blend = blend,
				.Depth = RHI::DepthMode::Off,
				.Cull = RHI::CullMode::None }, name);
		};
		m_firstPipeline = createPipeline(sampleCount > 1 ? L"BloomFirstMultisampledPixelShader.cso" : L"BloomFirstPixelShader.cso",
			RHI::BlendMode::None, "Bloom first pipeline");
		m_downPipeline = createPipeline(L"BloomDownPixelShader.cso", RHI::BlendMode::None, "Bloom down pipeline");
		m_upPipeline = createPipeline(L"BloomUpPixelShader.cso", RHI::BlendMode::PremultipliedAlpha, "Bloom up pipeline");
	}

	void BloomPass::SetSceneSize(uint32_t width, uint32_t height)
	{
		m_sceneWidth = width;
		m_sceneHeight = height;
		m_levels.clear();
		while (m_levels.size() < c_maxLevels)
		{
			// Rounded up, so that the last column and row of an odd size glow too.
			width = (width + 1) / 2;
			height = (height + 1) / 2;
			if (std::min(width, height) < c_minLevelSize)
			{
				break;
			}
			m_levels.push_back({ m_device.CreateRenderTexture(width, height, c_levelFormat, 1, {}, std::format("Bloom level {}", m_levels.size()).c_str()),
				width, height });
		}
	}

	const BloomPass::Level* BloomPass::Draw(RHI::CommandList& commandList, const RHI::Texture& scene, float threshold)
	{
		if (m_levels.empty())
		{
			return nullptr;
		}
		commandList.BeginEvent("Bloom");
		BloomDrawConstants constants =
		{
			.source = scene.GetBindlessIndex(),
			.sourceSampler = RHI::c_linearClampSampler,
			.sourceWidth = m_sceneWidth,
			.sourceHeight = m_sceneHeight,
			.threshold = threshold,
			.scale = 1.0f / static_cast<float>(m_levels.size()),
		};
		const auto drawLevel = [&](const Level& level, RHI::TextureState before, const RHI::GraphicsPipeline& pipeline)
		{
			commandList.TextureBarrier(*level.texture, before, RHI::TextureState::RenderTarget);
			commandList.BeginRendering(*level.texture);
			commandList.SetViewport({ 0.0f, 0.0f, static_cast<float>(level.width), static_cast<float>(level.height) });
			commandList.SetScissorRect({ 0, 0, level.width, level.height });
			commandList.SetPipeline(pipeline);
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(1);
			commandList.EndRendering();
			commandList.TextureBarrier(*level.texture, RHI::TextureState::RenderTarget, RHI::TextureState::PixelShaderRead);
		};
		const auto setSource = [&](const Level& level)
		{
			constants.source = level.texture->GetBindlessIndex();
			constants.sourceWidth = level.width;
			constants.sourceHeight = level.height;
		};
		drawLevel(m_levels[0], RHI::TextureState::Undefined, *m_firstPipeline);
		for (size_t i = 1; i < m_levels.size(); i++)
		{
			setSource(m_levels[i - 1]);
			drawLevel(m_levels[i], RHI::TextureState::Undefined, *m_downPipeline);
		}
		for (size_t i = m_levels.size() - 1; i > 0; i--)
		{
			setSource(m_levels[i]);
			drawLevel(m_levels[i - 1], RHI::TextureState::PixelShaderRead, *m_upPipeline);
		}
		commandList.EndEvent();
		return &m_levels[0];
	}
}
