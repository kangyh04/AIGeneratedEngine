#pragma once

#include "D3D12Resources.h"
#include "..\RHI\SwapChain.h"

#include <optional>

namespace RHI
{
	class D3D12SwapChain final : public SwapChain
	{
	public:
		D3D12SwapChain(D3D12Device& device, HWND window, uint32_t width, uint32_t height, Format format);
		~D3D12SwapChain() override;

		Texture* AcquireNextImage() override;
		void Present(bool vsync) override;
		void Resize(uint32_t width, uint32_t height) override;

	private:
		void CreateImages();

		D3D12Device& m_device;
		const bool m_tearing;	// Whether the system supports DXGI_PRESENT_ALLOW_TEARING.
		ComPtr<IDXGISwapChain3> m_swapChain;
		ComPtr<ID3D12DescriptorHeap> m_viewHeap;
		DXGI_FORMAT m_viewFormat;	// Of the render target views, which can be the sRGB form of the format of the images.

		// Empty if the device was lost while they were created.
		std::array<std::optional<D3D12Texture>, c_frameCount> m_images;
	};
}
