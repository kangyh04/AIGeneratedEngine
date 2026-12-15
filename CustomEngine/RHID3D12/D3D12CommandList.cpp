#include "D3D12CommandList.h"

#include "D3D12Resources.h"

#include <pix.h>

namespace RHI
{
	namespace
	{
		static_assert(sizeof(DispatchMeshArguments) == sizeof(D3D12_DISPATCH_MESH_ARGUMENTS));

		struct BarrierState
		{
			D3D12_BARRIER_SYNC Sync;
			D3D12_BARRIER_ACCESS Access;
			D3D12_BARRIER_LAYOUT Layout;
		};

		BarrierState ToBarrierState(TextureState state)
		{
			switch (state)
			{
			case TextureState::Undefined:
				// SYNC_NONE would not allow the texture to have been used earlier in the same frame.
				return { D3D12_BARRIER_SYNC_ALL, D3D12_BARRIER_ACCESS_NO_ACCESS, D3D12_BARRIER_LAYOUT_UNDEFINED };
			case TextureState::RenderTarget:
				return { D3D12_BARRIER_SYNC_RENDER_TARGET, D3D12_BARRIER_ACCESS_RENDER_TARGET, D3D12_BARRIER_LAYOUT_RENDER_TARGET };
			case TextureState::DepthWrite:
				return { D3D12_BARRIER_SYNC_DEPTH_STENCIL, D3D12_BARRIER_ACCESS_DEPTH_STENCIL_WRITE, D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE };
			case TextureState::Present:
				return { D3D12_BARRIER_SYNC_NONE, D3D12_BARRIER_ACCESS_NO_ACCESS, D3D12_BARRIER_LAYOUT_PRESENT };
			case TextureState::PixelShaderRead:
				// Some hardware can read compressed depth in the direct queue layout without decompressing it first.
				return { D3D12_BARRIER_SYNC_PIXEL_SHADING, D3D12_BARRIER_ACCESS_SHADER_RESOURCE, D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_SHADER_RESOURCE };
			case TextureState::ShaderRead:
				return { D3D12_BARRIER_SYNC_PIXEL_SHADING | D3D12_BARRIER_SYNC_COMPUTE_SHADING, D3D12_BARRIER_ACCESS_SHADER_RESOURCE,
					D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_SHADER_RESOURCE };
			case TextureState::DepthRead:
				// The depth read layout allows no shader access; the generic read layout allows both on the direct queue.
				return { D3D12_BARRIER_SYNC_DEPTH_STENCIL | D3D12_BARRIER_SYNC_PIXEL_SHADING,
					D3D12_BARRIER_ACCESS_DEPTH_STENCIL_READ | D3D12_BARRIER_ACCESS_SHADER_RESOURCE, D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_GENERIC_READ };
			}
			throw std::invalid_argument("Unknown texture state.");
		}

		struct BufferBarrierState
		{
			D3D12_BARRIER_SYNC Sync;
			D3D12_BARRIER_ACCESS Access;
		};

		BufferBarrierState ToBarrierState(BufferState state)
		{
			switch (state)
			{
			case BufferState::ComputeReadWrite:
				return { D3D12_BARRIER_SYNC_COMPUTE_SHADING, D3D12_BARRIER_ACCESS_UNORDERED_ACCESS };
			case BufferState::ShaderRead:
				return { D3D12_BARRIER_SYNC_ALL_SHADING, D3D12_BARRIER_ACCESS_SHADER_RESOURCE };
			case BufferState::IndirectArgument:
				return { D3D12_BARRIER_SYNC_EXECUTE_INDIRECT, D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT };
			case BufferState::DrawReadWrite:
				// Vertex shading covers amplification and mesh shaders.
				return { D3D12_BARRIER_SYNC_VERTEX_SHADING, D3D12_BARRIER_ACCESS_UNORDERED_ACCESS };
			case BufferState::CopySource:
				return { D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_SOURCE };
			}
			throw std::invalid_argument("Unknown buffer state.");
		}

		const D3D12Texture& ToNative(const Texture& texture)
		{
			return static_cast<const D3D12Texture&>(texture);
		}

		const D3D12DepthBuffer& ToNative(const DepthBuffer& depthBuffer)
		{
			return static_cast<const D3D12DepthBuffer&>(depthBuffer);
		}

		void RequireConstantsSize(std::span<const std::byte> data)
		{
			Require(data.size() % sizeof(uint32_t) == 0 && data.size() <= c_maxDrawConstantsSize,
				"The size of draw and compute constants must be a multiple of 4 and at most c_maxDrawConstantsSize.");
		}
	}

	D3D12CommandList::D3D12CommandList(ID3D12Device10& device)
	{
		ThrowIfFailed(device.CreateCommandList1(0, D3D12_COMMAND_LIST_TYPE_DIRECT, D3D12_COMMAND_LIST_FLAG_NONE, IID_PPV_ARGS(&m_list)));
		SetName(*m_list.Get(), "Frame command list");

		// Without a root signature, as the commands change no root argument.
		D3D12_INDIRECT_ARGUMENT_DESC argument = {};
		argument.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH;
		D3D12_COMMAND_SIGNATURE_DESC signature = {};
		signature.ByteStride = sizeof(DispatchMeshArguments);
		signature.NumArgumentDescs = 1;
		signature.pArgumentDescs = &argument;
		ThrowIfFailed(device.CreateCommandSignature(&signature, nullptr, IID_PPV_ARGS(&m_dispatchMeshSignature)));
		SetName(*m_dispatchMeshSignature.Get(), "Dispatch mesh command signature");
	}

	HRESULT D3D12CommandList::Reset(ID3D12CommandAllocator& allocator)
	{
		m_rendering = false;
		return m_list->Reset(&allocator, nullptr);
	}

	// Direct3D 12 allows these between OMSetRenderTargets calls, Vulkan not inside a render pass instance.
	void D3D12CommandList::RequireOutsideRendering() const
	{
		Require(!m_rendering, "Barriers, dispatches and BeginRendering are not allowed between BeginRendering and EndRendering.");
	}

	void D3D12CommandList::TextureBarrier(Texture& texture, TextureState before, TextureState after)
	{
		const bool renderTexture = ToNative(texture).IsRenderTexture();
		const auto isTextureState = [&](TextureState state)
		{
			return state == TextureState::Undefined || state == TextureState::RenderTarget ||
				(renderTexture ? state == TextureState::PixelShaderRead || state == TextureState::ShaderRead : state == TextureState::Present);
		};
		RequireOutsideRendering();
		Require(isTextureState(before) && isTextureState(after), "A texture can only be in TextureState::Undefined and RenderTarget, and an image "
			"of a swap chain in Present, a render texture in PixelShaderRead and ShaderRead.");
		Barrier(ToNative(texture).GetResource(), before, after);
	}

	void D3D12CommandList::TextureBarrier(DepthBuffer& depthBuffer, TextureState before, TextureState after)
	{
		const auto isDepthBufferState = [](TextureState state)
		{
			return state == TextureState::Undefined || state == TextureState::DepthWrite || state == TextureState::DepthRead;
		};
		RequireOutsideRendering();
		Require(isDepthBufferState(before) && isDepthBufferState(after),
			"A depth buffer can only be in TextureState::Undefined, DepthWrite and DepthRead.");
		Barrier(ToNative(depthBuffer).GetResource(), before, after);
	}

	void D3D12CommandList::TextureBarrier(DepthTexture& texture, TextureState before, TextureState after)
	{
		const auto isDepthTextureState = [](TextureState state)
		{
			return state == TextureState::Undefined || state == TextureState::DepthWrite || state == TextureState::PixelShaderRead;
		};
		RequireOutsideRendering();
		Require(isDepthTextureState(before) && isDepthTextureState(after),
			"A depth texture can only be in TextureState::Undefined, DepthWrite and PixelShaderRead.");
		Barrier(static_cast<D3D12DepthTexture&>(texture).GetResource(), before, after);
	}

	void D3D12CommandList::Barrier(ID3D12Resource& resource, TextureState before, TextureState after)
	{
		const BarrierState stateBefore = ToBarrierState(before);
		const BarrierState stateAfter = ToBarrierState(after);

		D3D12_TEXTURE_BARRIER barrier = {};
		barrier.SyncBefore = stateBefore.Sync;
		barrier.SyncAfter = stateAfter.Sync;
		barrier.AccessBefore = stateBefore.Access;
		barrier.AccessAfter = stateAfter.Access;
		barrier.LayoutBefore = stateBefore.Layout;
		barrier.LayoutAfter = stateAfter.Layout;
		barrier.pResource = &resource;
		barrier.Subresources.IndexOrFirstMipLevel = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		// Initializes the compression metadata also for textures that are drawn over without a clear (D3D12EnhancedBarriers.md of
		// DirectX-Specs, "Placed Resource Metadata Initialization").
		barrier.Flags = before == TextureState::Undefined ? D3D12_TEXTURE_BARRIER_FLAG_DISCARD : D3D12_TEXTURE_BARRIER_FLAG_NONE;

		D3D12_BARRIER_GROUP group = {};
		group.Type = D3D12_BARRIER_TYPE_TEXTURE;
		group.NumBarriers = 1;
		group.pTextureBarriers = &barrier;
		m_list->Barrier(1, &group);
	}

	void D3D12CommandList::BufferBarrier(WritableBuffer& buffer, BufferState before, BufferState after)
	{
		RequireOutsideRendering();
		const BufferBarrierState stateBefore = ToBarrierState(before);
		const BufferBarrierState stateAfter = ToBarrierState(after);

		D3D12_BUFFER_BARRIER barrier = {};
		barrier.SyncBefore = stateBefore.Sync;
		barrier.SyncAfter = stateAfter.Sync;
		barrier.AccessBefore = stateBefore.Access;
		barrier.AccessAfter = stateAfter.Access;
		barrier.pResource = &static_cast<D3D12WritableBuffer&>(buffer).GetResource();
		barrier.Offset = 0;
		barrier.Size = UINT64_MAX;	// The whole buffer.

		D3D12_BARRIER_GROUP group = {};
		group.Type = D3D12_BARRIER_TYPE_BUFFER;
		group.NumBarriers = 1;
		group.pBufferBarriers = &barrier;
		m_list->Barrier(1, &group);
	}

	void D3D12CommandList::BeginRendering(Texture& renderTarget, const Color& clearColor, DepthBuffer& depthBuffer)
	{
		RequireOutsideRendering();
		const D3D12_CPU_DESCRIPTOR_HANDLE renderTargetView = ToNative(renderTarget).GetView();
		const D3D12_CPU_DESCRIPTOR_HANDLE depthView = ToNative(depthBuffer).GetView();
		const float color[] = { clearColor.Red, clearColor.Green, clearColor.Blue, clearColor.Alpha };
		m_list->ClearRenderTargetView(renderTargetView, color, 0, nullptr);
		m_list->ClearDepthStencilView(depthView, D3D12_CLEAR_FLAG_DEPTH, c_clearDepth, 0, 0, nullptr);
		m_list->OMSetRenderTargets(1, &renderTargetView, FALSE, &depthView);
		m_rendering = true;
	}

	void D3D12CommandList::BeginRendering(Texture& renderTarget, DepthBuffer& depthBuffer)
	{
		RequireOutsideRendering();
		const D3D12_CPU_DESCRIPTOR_HANDLE renderTargetView = ToNative(renderTarget).GetView();
		const D3D12_CPU_DESCRIPTOR_HANDLE depthView = ToNative(depthBuffer).GetReadOnlyView();
		m_list->OMSetRenderTargets(1, &renderTargetView, FALSE, &depthView);
		m_rendering = true;
	}

	void D3D12CommandList::BeginRendering(Texture& renderTarget)
	{
		RequireOutsideRendering();
		const D3D12_CPU_DESCRIPTOR_HANDLE renderTargetView = ToNative(renderTarget).GetView();
		m_list->OMSetRenderTargets(1, &renderTargetView, FALSE, nullptr);
		m_rendering = true;
	}

	void D3D12CommandList::BeginRendering(DepthTexture& depthTexture, uint32_t slice)
	{
		RequireOutsideRendering();
		const D3D12DepthTexture& native = static_cast<const D3D12DepthTexture&>(depthTexture);
		Require(slice < native.GetSliceCount(), "The slice must be one of the depth texture.");
		const D3D12_CPU_DESCRIPTOR_HANDLE depthView = native.GetView(slice);
		m_list->ClearDepthStencilView(depthView, D3D12_CLEAR_FLAG_DEPTH, c_clearDepth, 0, 0, nullptr);
		m_list->OMSetRenderTargets(0, nullptr, FALSE, &depthView);
		m_rendering = true;
	}

	void D3D12CommandList::EndRendering()
	{
		Require(m_rendering, "EndRendering needs a BeginRendering before it.");
		m_rendering = false;
		// Render targets stay set until the next BeginRendering or the end of the frame.
	}

	void D3D12CommandList::SetViewport(const Viewport& viewport)
	{
		const D3D12_VIEWPORT native = { viewport.X, viewport.Y, viewport.Width, viewport.Height, D3D12_MIN_DEPTH, D3D12_MAX_DEPTH };
		m_list->RSSetViewports(1, &native);
	}

	void D3D12CommandList::SetScissorRect(const ScissorRect& rect)
	{
		const D3D12_RECT native = { static_cast<LONG>(rect.X), static_cast<LONG>(rect.Y),
			static_cast<LONG>(rect.X + rect.Width), static_cast<LONG>(rect.Y + rect.Height) };
		m_list->RSSetScissorRects(1, &native);
	}

	void D3D12CommandList::SetPipeline(const GraphicsPipeline& pipeline)
	{
		m_list->SetPipelineState(&static_cast<const D3D12GraphicsPipeline&>(pipeline).GetNative());
	}

	void D3D12CommandList::SetDrawConstants(std::span<const std::byte> data)
	{
		RequireConstantsSize(data);
		m_list->SetGraphicsRoot32BitConstants(0, static_cast<UINT>(data.size() / sizeof(uint32_t)), data.data(), 0);
	}

	void D3D12CommandList::DispatchMesh(uint32_t groupCount)
	{
		Require(groupCount <= c_maxMeshGroupCount, "The mesh group count must be at most c_maxMeshGroupCount.");
		m_list->DispatchMesh(groupCount, 1, 1);
	}

	void D3D12CommandList::DispatchMeshIndirect(WritableBuffer& arguments, uint32_t index)
	{
		const D3D12WritableBuffer& buffer = static_cast<const D3D12WritableBuffer&>(arguments);
		Require(buffer.GetStride() == sizeof(DispatchMeshArguments) && index < buffer.GetCount(),
			"The arguments must be an element of a buffer of DispatchMeshArguments.");
		m_list->ExecuteIndirect(m_dispatchMeshSignature.Get(), 1, &buffer.GetResource(), uint64_t{ index } * sizeof(DispatchMeshArguments),
			nullptr, 0);
	}

	void D3D12CommandList::SetPipeline(const ComputePipeline& pipeline)
	{
		m_list->SetPipelineState(&static_cast<const D3D12ComputePipeline&>(pipeline).GetNative());
	}

	void D3D12CommandList::SetComputeConstants(std::span<const std::byte> data)
	{
		RequireConstantsSize(data);
		m_list->SetComputeRoot32BitConstants(0, static_cast<UINT>(data.size() / sizeof(uint32_t)), data.data(), 0);
	}

	void D3D12CommandList::Dispatch(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ)
	{
		RequireOutsideRendering();
		Require(groupCountX <= c_maxComputeGroupCount && groupCountY <= c_maxComputeGroupCount && groupCountZ <= c_maxComputeGroupCount,
			"The group count of every dimension must be at most c_maxComputeGroupCount.");
		m_list->Dispatch(groupCountX, groupCountY, groupCountZ);
	}

	void D3D12CommandList::CopyToReadback(const WritableBuffer& source, ReadbackBuffer& destination)
	{
		RequireOutsideRendering();
		const D3D12WritableBuffer& buffer = static_cast<const D3D12WritableBuffer&>(source);
		D3D12ReadbackBuffer& readback = static_cast<D3D12ReadbackBuffer&>(destination);
		Require(readback.GetSize() <= uint64_t{ buffer.GetStride() } * buffer.GetCount(),
			"CopyToReadback copies at most the stride times the count of the buffer.");
		m_list->CopyBufferRegion(&readback.GetResource(), readback.TakeFrameCopy(), &buffer.GetResource(), 0, readback.GetSize());
	}

	void D3D12CommandList::BeginEvent(const char* name)
	{
		PIXBeginEvent(m_list.Get(), PIX_COLOR_DEFAULT, ToWide(name).c_str());
	}

	void D3D12CommandList::EndEvent()
	{
		PIXEndEvent(m_list.Get());
	}
}
