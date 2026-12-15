#pragma once

#include "D3D12Common.h"
#include "..\RHI\CommandList.h"

namespace RHI
{
	class D3D12CommandList final : public CommandList
	{
	public:
		explicit D3D12CommandList(ID3D12Device10& device);

		ID3D12GraphicsCommandList7& GetNative() const { return *m_list.Get(); }
		// Starts recording a frame with no state of the previous one.
		HRESULT Reset(ID3D12CommandAllocator& allocator);
		bool IsRendering() const { return m_rendering; }	// Between BeginRendering and EndRendering.

		void TextureBarrier(Texture& texture, TextureState before, TextureState after) override;
		void TextureBarrier(DepthBuffer& depthBuffer, TextureState before, TextureState after) override;
		void TextureBarrier(DepthTexture& texture, TextureState before, TextureState after) override;
		void BufferBarrier(WritableBuffer& buffer, BufferState before, BufferState after) override;
		void BeginRendering(Texture& renderTarget, const Color& clearColor, DepthBuffer& depthBuffer) override;
		void BeginRendering(Texture& renderTarget, DepthBuffer& depthBuffer) override;
		void BeginRendering(Texture& renderTarget) override;
		void BeginRendering(DepthTexture& depthTexture, uint32_t slice) override;
		void EndRendering() override;
		void SetViewport(const Viewport& viewport) override;
		void SetScissorRect(const ScissorRect& rect) override;
		void SetPipeline(const GraphicsPipeline& pipeline) override;
		void SetDrawConstants(std::span<const std::byte> data) override;
		void DispatchMesh(uint32_t groupCount) override;
		void DispatchMeshIndirect(WritableBuffer& arguments, uint32_t index) override;
		void SetPipeline(const ComputePipeline& pipeline) override;
		void SetComputeConstants(std::span<const std::byte> data) override;
		void Dispatch(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ) override;
		void CopyToReadback(const WritableBuffer& source, ReadbackBuffer& destination) override;
		void BeginEvent(const char* name) override;
		void EndEvent() override;

	private:
		void Barrier(ID3D12Resource& resource, TextureState before, TextureState after);
		void RequireOutsideRendering() const;

		ComPtr<ID3D12GraphicsCommandList7> m_list;
		ComPtr<ID3D12CommandSignature> m_dispatchMeshSignature;	// Of DispatchMeshIndirect.
		bool m_rendering = false;	// Between BeginRendering and EndRendering.
	};
}
