#include "pch.h"
#include "EnvironmentPass.h"

#include "..\Common\Win32Helper.h"
#include "..\Environments\EnvironmentBrdf.h"
#include "..\Environments\EnvironmentFile.h"
#include "..\Scene\AssetPath.h"
#include "..\Scene\EnvironmentComponent.h"

namespace CustomEngine
{
	namespace
	{
		// Matches BackgroundDrawConstants in BackgroundPixelShader.hlsl.
		struct BackgroundDrawConstants
		{
			uint32_t frameConstants;
		};
		static_assert(sizeof(BackgroundDrawConstants) <= RHI::c_maxDrawConstantsSize);

		constexpr RHI::Format c_environmentFormat = RHI::Format::R16G16B16A16Float;
	}

	EnvironmentPass::EnvironmentPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, uint32_t sampleCount,
		std::filesystem::path assetRoot) :
		m_device(device),
		m_assetRoot(std::move(assetRoot))
	{
		const std::vector<uint16_t> brdf = Environments::CreateBrdfTable();
		m_brdf = device.CreateTexture(Environments::c_brdfTableSize, Environments::c_brdfTableSize, RHI::Format::R16G16Float,
			std::as_bytes(std::span(brdf)), "Environment BRDF");
		const std::vector<std::byte> meshShader = ReadData(L"BackgroundMeshShader.cso");
		const std::vector<std::byte> pixelShader = ReadData(L"BackgroundPixelShader.cso");
		m_pipeline = device.CreateGraphicsPipeline({
			.MeshShader = meshShader,
			.PixelShader = pixelShader,
			.RenderTargetFormat = renderTargetFormat,
			.DepthFormat = depthFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::Off,
			.Cull = RHI::CullMode::None,
			.SampleCount = sampleCount }, "Background pipeline");
	}

	EnvironmentPass::Lighting EnvironmentPass::GetLighting(const Scene::World& world)
	{
		const Scene::EnvironmentComponent* const component = Scene::FindEnvironment(world);
		if (component == nullptr)
		{
			return { c_noEnvironment, c_noEnvironment, m_brdf->GetBindlessIndex(), RHI::c_linearClampSampler, 0.0f, 0 };
		}
		auto found = m_environments.find(component->environment);
		if (found == m_environments.end())
		{
			const std::string& path = component->environment;
			const Environments::EnvironmentData data = Environments::LoadEnvironmentFile(Scene::AssetFilePath(m_assetRoot, path));
			LoadedEnvironment loaded =
			{
				.specular = m_device.CreateCubeTexture(data.specularSize, data.specularMipCount, c_environmentFormat,
					std::as_bytes(std::span(data.specular)), std::format("{} specular", path).c_str()),
				.irradiance = m_device.CreateCubeTexture(data.irradianceSize, 1, c_environmentFormat, std::as_bytes(std::span(data.irradiance)),
					std::format("{} irradiance", path).c_str()),
				.specularMipCount = data.specularMipCount,
			};
			found = m_environments.emplace(path, std::move(loaded)).first;
		}
		const LoadedEnvironment& environment = found->second;
		return { environment.specular->GetBindlessIndex(), environment.irradiance->GetBindlessIndex(), m_brdf->GetBindlessIndex(),
			RHI::c_linearClampSampler, component->intensity, environment.specularMipCount };
	}

	void EnvironmentPass::DrawBackground(RHI::CommandList& commandList, const Lighting& lighting, uint32_t frameConstants)
	{
		if (lighting.specular == c_noEnvironment)
		{
			return;
		}
		commandList.BeginEvent("Draw the background");
		commandList.SetPipeline(*m_pipeline);
		const BackgroundDrawConstants constants = { frameConstants };
		commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
		commandList.DispatchMesh(1);
		commandList.EndEvent();
	}
}
