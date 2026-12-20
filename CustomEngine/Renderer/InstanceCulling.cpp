#include "pch.h"
#include "InstanceCulling.h"

#include "..\Common\Win32Helper.h"

#include <algorithm>
#include <cmath>

namespace CustomEngine
{
	namespace
	{
		// These match InstanceCulling.hlsli.
		constexpr uint32_t c_partSize = 32;
		constexpr uint32_t c_placeGroupSize = 32;

		struct CullConstants
		{
			uint32_t instances;
			uint32_t firstInstance;
			uint32_t instanceCount;
			uint32_t frustums;
			uint32_t marks;
			uint32_t visible;
			uint32_t instancesPerView;
			uint32_t groupCounts;
			uint32_t arguments;
			uint32_t drawsPerView;
			uint32_t firstDraw;
			uint32_t drawCount;
		};
		static_assert(sizeof(CullConstants) <= RHI::c_maxDrawConstantsSize);

		// Makes a larger buffer if it has fewer than `count` elements.
		void Reserve(RHI::Device& device, std::unique_ptr<RHI::WritableBuffer>& buffer, uint32_t& capacity, uint64_t count, uint32_t stride,
			const char* name)
		{
			if (count > capacity)
			{
				const uint32_t grown = GrowCapacity(count, stride, RHI::c_maxWritableBufferSize, name);
				buffer = device.CreateWritableBuffer(stride, grown, {}, name);
				capacity = grown;
			}
		}
	}

	uint32_t PackEmissive(const Math::Vector3& color)
	{
		// A channel is its mantissa * 2^(exponent - c_mantissaBits), and the exponent is stored plus c_exponentBias.
		constexpr int c_mantissaBits = 9;
		constexpr int c_exponentBias = 15;
		constexpr float c_largest = 65408.0f;	// 511 * 2^(31 - 15 - 9).
		const Math::Vector3 clamped = { std::min(color.x, c_largest), std::min(color.y, c_largest), std::min(color.z, c_largest) };
		const float peak = std::max({ clamped.x, clamped.y, clamped.z });
		int exponent = 0;
		std::frexp(peak, &exponent);
		exponent = std::max(exponent, -c_exponentBias);
		if (std::lround(std::ldexp(peak, c_mantissaBits - exponent)) == 1 << c_mantissaBits)
		{
			exponent++;	// The peak rounds up to the next power of two.
		}
		const auto mantissa = [&](float channel) { return static_cast<uint32_t>(std::lround(std::ldexp(channel, c_mantissaBits - exponent))); };
		return mantissa(clamped.x) | mantissa(clamped.y) << c_mantissaBits | mantissa(clamped.z) << (2 * c_mantissaBits) |
			static_cast<uint32_t>(exponent + c_exponentBias) << (3 * c_mantissaBits);
	}

	InstanceCulling::InstanceCulling(RHI::Device& device) :
		m_device(device),
		m_cullPipeline(device.CreateComputePipeline(ReadData(L"CullInstancesComputeShader.cso"), "Cull instances pipeline")),
		m_placePipeline(device.CreateComputePipeline(ReadData(L"PlaceInstancesComputeShader.cso"), "Place instances pipeline"))
	{
	}

	void InstanceCulling::Clear()
	{
		m_instances.clear();
		m_groupCounts.clear();
		m_batches.clear();
	}

	std::vector<InstanceCulling::Batch> InstanceCulling::Add(std::span<const Instance> instances, std::span<const uint32_t> groupCounts)
	{
		// The limits of a dispatch with the groups of an instance along x and the instances along y.
		const uint32_t most = std::min(RHI::c_maxMeshGroupCount, RHI::c_maxMeshGroupProduct / std::ranges::max(groupCounts));
		std::vector<Batch> batches;
		for (size_t added = 0; added < instances.size(); added += most)
		{
			batches.push_back({ static_cast<uint32_t>(m_instances.size() + added), static_cast<uint32_t>(std::min<size_t>(instances.size() - added, most)),
				static_cast<uint32_t>(m_groupCounts.size()), static_cast<uint32_t>(groupCounts.size()) });
			m_groupCounts.insert(m_groupCounts.end(), groupCounts.begin(), groupCounts.end());
		}
		m_instances.insert(m_instances.end(), instances.begin(), instances.end());
		m_batches.insert(m_batches.end(), batches.begin(), batches.end());
		return batches;
	}

	void InstanceCulling::Cull(RHI::CommandList& commandList, std::span<const Math::Matrix4x4> viewProjections)
	{
		if (m_batches.empty())
		{
			return;
		}
		m_frustums.clear();
		std::ranges::transform(viewProjections, std::back_inserter(m_frustums), &Spatial::ToFrustum);
		m_instancesIndex = m_instanceBuffer.Write(m_device, m_instances);
		const uint32_t groupCounts = m_groupCountBuffer.Write(m_device, m_groupCounts);
		const uint32_t frustums = m_frustumBuffer.Write(m_device, m_frustums);
		const uint32_t viewCount = static_cast<uint32_t>(viewProjections.size());
		const uint32_t drawsPerView = static_cast<uint32_t>(m_groupCounts.size());
		const uint32_t instancesPerView = static_cast<uint32_t>(m_instances.size());
		Reserve(m_device, m_arguments, m_argumentCapacity, uint64_t{ viewCount } * drawsPerView, sizeof(RHI::DispatchMeshArguments),
			"Arguments of instance draws");
		Reserve(m_device, m_marks, m_markCapacity, uint64_t{ viewCount } * instancesPerView, sizeof(uint32_t), "Marks of visible instances");
		Reserve(m_device, m_visible, m_visibleCapacity, uint64_t{ viewCount } * instancesPerView, sizeof(uint32_t), "Visible instances");

		CullConstants constants =
		{
			.instances = m_instancesIndex,
			.frustums = frustums,
			.marks = m_marks->GetWritableIndex(),
			.visible = m_visible->GetWritableIndex(),
			.instancesPerView = instancesPerView,
			.groupCounts = groupCounts,
			.arguments = m_arguments->GetWritableIndex(),
			.drawsPerView = drawsPerView,
		};
		// A dispatch for each batch; they write different elements, so no barrier is between them.
		const auto dispatch = [&](const RHI::ComputePipeline& pipeline, uint32_t instancesPerGroup)
		{
			commandList.SetPipeline(pipeline);
			for (const Batch& batch : m_batches)
			{
				constants.firstInstance = batch.firstInstance;
				constants.instanceCount = batch.instanceCount;
				constants.firstDraw = batch.firstDraw;
				constants.drawCount = batch.drawCount;
				commandList.SetComputeConstants(std::as_bytes(std::span(&constants, 1)));
				commandList.Dispatch((batch.instanceCount + instancesPerGroup - 1) / instancesPerGroup, viewCount, 1);
			}
		};
		commandList.BeginEvent("Cull instances");
		dispatch(*m_cullPipeline, c_partSize);
		commandList.BufferBarrier(*m_marks, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ComputeReadWrite);
		dispatch(*m_placePipeline, c_partSize * c_placeGroupSize);
		commandList.BufferBarrier(*m_arguments, RHI::BufferState::ComputeReadWrite, RHI::BufferState::IndirectArgument);
		commandList.BufferBarrier(*m_visible, RHI::BufferState::ComputeReadWrite, RHI::BufferState::ShaderRead);
		commandList.EndEvent();
	}

	InstanceDraw InstanceCulling::GetInstanceDraw(const Batch& batch, uint32_t view) const
	{
		return { m_instancesIndex, m_visible->GetBindlessIndex(), view * static_cast<uint32_t>(m_instances.size()) + batch.firstInstance };
	}

	void InstanceCulling::Draw(RHI::CommandList& commandList, const Batch& batch, uint32_t view, uint32_t draw) const
	{
		commandList.DispatchMeshIndirect(*m_arguments, view * static_cast<uint32_t>(m_groupCounts.size()) + batch.firstDraw + draw);
	}
}
