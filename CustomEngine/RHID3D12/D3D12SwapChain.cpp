#include "D3D12SwapChain.h"

#include "D3D12Device.h"

namespace RHI
{
	namespace
	{
		// Flip model swap chains take only UNORM formats; an sRGB view of their images encodes what shaders write.
		DXGI_FORMAT ToBufferFormat(DXGI_FORMAT viewFormat)
		{
			switch (viewFormat)
			{
			case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:	return DXGI_FORMAT_B8G8R8A8_UNORM;
			case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:	return DXGI_FORMAT_R8G8B8A8_UNORM;
			default:								return viewFormat;
			}
		}

		// A failed query means that the system does not know the feature, so it counts as not supported.
		bool SupportsTearing(IDXGIFactory4& factory)
		{
			ComPtr<IDXGIFactory5> factory5;
			BOOL supported = FALSE;
			return SUCCEEDED(factory.QueryInterface(IID_PPV_ARGS(&factory5))) &&
				SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &supported, sizeof(supported))) && supported;
		}

		// ResizeBuffers needs the flags of the creation.
		UINT ToSwapChainFlags(bool tearing)
		{
			return tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
		}
	}

	D3D12SwapChain::D3D12SwapChain(D3D12Device& device, HWND window, uint32_t width, uint32_t height, Format format) :
		m_device(device),
		m_tearing(SupportsTearing(device.GetFactory())),
		m_viewHeap(CreateViewHeap(device.GetNative(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, c_frameCount)),
		m_viewFormat(ToNative(format))
	{
		DXGI_SWAP_CHAIN_DESC1 desc = {};
		desc.Width = width;
		desc.Height = height;
		desc.Format = ToBufferFormat(m_viewFormat);
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = c_frameCount;
		desc.Scaling = DXGI_SCALING_STRETCH;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
		desc.Flags = ToSwapChainFlags(m_tearing);

		IDXGIFactory4& factory = device.GetFactory();
		ComPtr<IDXGISwapChain1> swapChain;
		ThrowIfFailed(factory.CreateSwapChainForHwnd(&device.GetQueue(), window, &desc, nullptr, nullptr, &swapChain));

		// Exclusive full screen is not supported, so DXGI must not switch modes on Alt+Enter.
		ThrowIfFailed(factory.MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER));

		ThrowIfFailed(swapChain.As(&m_swapChain));
		CreateImages();
	}

	D3D12SwapChain::~D3D12SwapChain()
	{
		m_device.FinishGpuWork();
	}

	Texture* D3D12SwapChain::AcquireNextImage()
	{
		return m_device.IsLost() ? nullptr : &*m_images[m_swapChain->GetCurrentBackBufferIndex()];
	}

	void D3D12SwapChain::Present(bool vsync)
	{
		// DXGI allows the tearing flag only with the sync interval 0.
		m_device.Succeeded(m_swapChain->Present(vsync ? 1 : 0, !vsync && m_tearing ? DXGI_PRESENT_ALLOW_TEARING : 0));
	}

	void D3D12SwapChain::Resize(uint32_t width, uint32_t height)
	{
		m_device.WaitForGpu();

		// ResizeBuffers fails while anything references the images.
		for (std::optional<D3D12Texture>& image : m_images)
		{
			image.reset();
		}
		if (m_device.Succeeded(m_swapChain->ResizeBuffers(c_frameCount, width, height, DXGI_FORMAT_UNKNOWN, ToSwapChainFlags(m_tearing))))
		{
			CreateImages();
		}
	}

	void D3D12SwapChain::CreateImages()
	{
		ID3D12Device10& device = m_device.GetNative();
		D3D12_RENDER_TARGET_VIEW_DESC viewDesc = {};
		viewDesc.Format = m_viewFormat;
		viewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
		D3D12_CPU_DESCRIPTOR_HANDLE view = m_viewHeap->GetCPUDescriptorHandleForHeapStart();
		for (uint32_t index = 0; index < c_frameCount; index++)
		{
			ComPtr<ID3D12Resource> resource;
			if (!m_device.Succeeded(m_swapChain->GetBuffer(index, IID_PPV_ARGS(&resource))))
			{
				return;
			}
			SetName(*resource.Get(), std::format("Swap chain image {}", index).c_str());
			device.CreateRenderTargetView(resource.Get(), &viewDesc, view);
			m_images[index].emplace(std::move(resource), view);
			view.ptr += device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
		}
	}
}
