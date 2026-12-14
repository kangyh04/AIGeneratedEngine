#include "pch.h"
#include "AutoExposurePass.h"

#include "..\Common\Win32Helper.h"

namespace CustomEngine
{
	namespace
	{
		// These match AutoExposure.hlsli.
		constexpr uint32_t c_bins = 256;
		constexpr uint32_t c_pixelStep = 4;
		constexpr uint32_t c_histogramGroupSize = 8;

		struct HistogramConstants
		{
			uint32_t scene;
			uint32_t histogram;
			uint32_t sceneWidth;
			uint32_t sceneHeight;
			float exposure;
			uint32_t autoExposure;
		};
		static_assert(sizeof(HistogramConstants) <= RHI::c_maxDrawConstantsSize);

		struct AdaptConstants
		{
			uint32_t histogram;
			uint32_t stops;
			float minStops;
			float maxStops;
			float rate;
			uint32_t restart;
		};
		static_assert(sizeof(AdaptConstants) <= RHI::c_maxDrawConstantsSize);

		// The dispatch groups that cover the pixels along one side.
		uint32_t GroupCount(uint32_t pixels)
		{
			constexpr uint32_t c_groupPixels = c_pixelStep * c_histogramGroupSize;
			return (pixels + c_groupPixels - 1) / c_groupPixels;
		}
	}

	AutoExposurePass::AutoExposurePass(RHI::Device& device, uint32_t sampleCount) :
		m_histogramPipeline(device.CreateComputePipeline(ReadData(sampleCount > 1 ? L"HistogramMultisampledComputeShader.cso" :
			L"HistogramComputeShader.cso"), "Luminance histogram pipeline")),
		m_adaptPipeline(device.CreateComputePipeline(ReadData(L"AdaptExposureComputeShader.cso"), "Adapt exposure pipeline")),
		m_histogram(device.CreateWritableBuffer(sizeof(uint32_t), c_bins, {}, "Luminance histogram")),
		m_stops(device.CreateWritableBuffer(sizeof(float), 1, {}, "Auto exposure stops"))
	{
	}

	uint32_t AutoExposurePass::BeginFrame(bool enabled)
	{
		m_adapted = m_adapted && enabled;
		m_frameStops = m_adapted ? m_stops->GetBindlessIndex() : c_noAutoExposure;
		return m_frameStops;
	}

	void AutoExposurePass::Adapt(RHI::CommandList& commandList, const RHI::Texture& scene, uint32_t width, uint32_t height,
		const Scene::PostProcessComponent& settings, float frameSeconds)
	{
		if (settings.exposure == 0.0f)
		{
			return;
		}
		commandList.BeginEvent("Auto exposure");
		const HistogramConstants histogramConstants =
		{
			.scene = scene.GetBindlessIndex(),
			.histogram = m_histogram->GetWritableIndex(),
			.sceneWidth = width,
			.sceneHeight = height,
			.exposure = settings.exposure,
			.autoExposure = m_frameStops,
		};
		commandList.SetPipeline(*m_histogramPipeline);
		commandList.SetComputeConstants(std::as_bytes(std::span(&histogramConstants, 1)));
		commandList.Dispatch(GroupCount(width), GroupCount(height), 1);

		commandList.BufferBarrier(*m_histogram, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ComputeReadWrite);
		commandList.BufferBarrier(*m_stops, RHI::BufferState::ShaderRead, RHI::BufferState::ComputeReadWrite);
		const AdaptConstants adaptConstants =
		{
			.histogram = m_histogram->GetWritableIndex(),
			.stops = m_stops->GetWritableIndex(),
			.minStops = std::log2(settings.autoExposureMin),
			.maxStops = std::log2(settings.autoExposureMax),
			// The way that is left shrinks by the same factor in the same time, however many frames it has.
			.rate = m_adapted ? -std::expm1(-frameSeconds * settings.autoExposureSpeed) : 1.0f,
			.restart = m_adapted ? 0u : 1u,
		};
		commandList.SetPipeline(*m_adaptPipeline);
		commandList.SetComputeConstants(std::as_bytes(std::span(&adaptConstants, 1)));
		commandList.Dispatch(1, 1, 1);
		commandList.EndEvent();
		m_adapted = true;
	}
}
