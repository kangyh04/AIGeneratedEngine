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

		void TextureBarrier(Texture& texture, TextureState before, TextureState after) override;
		void TextureBarrier(DepthTexture& texture, TextureState before, TextureState after) override;
		void BeginRendering(Texture& renderTarget, const Color& clearColor, Texture& depthBuffer) override;
		void BeginRendering(DepthTexture& depthTexture, uint32_t slice) override;
		void EndRendering() override;
		void SetViewport(const Viewport& viewport) override;
		void SetScissorRect(const ScissorRect& rect) override;
		void SetPipeline(const GraphicsPipeline& pipeline) override;
		void SetDrawConstants(std::span<const std::byte> data) override;
		void DispatchMesh(uint32_t groupCount) override;
		void BeginEvent(const char* name) override;
		void EndEvent() override;

	private:
		void Barrier(ID3D12Resource& resource, TextureState before, TextureState after);

		ComPtr<ID3D12GraphicsCommandList7> m_list;
	};
}
