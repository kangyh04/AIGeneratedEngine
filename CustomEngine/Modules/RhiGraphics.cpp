#include "pch.h"
#include "AppModule.h"

#include "..\Common\Log.h"
#include "..\Common\Win32Helper.h"
#include "..\Renderer\WorldRenderer.h"
#include "..\RHID3D12\CreateD3D12Device.h"

#include <utility>

namespace CustomEngine
{
	namespace
	{
		constexpr RHI::Format c_backBufferFormat = RHI::Format::B8G8R8A8Srgb;

		namespace DisplayMetrics
		{
			// High resolution displays can require a lot of GPU and battery power to render, so a render target that exceeds
			// every threshold below gets half the size of the window and is stretched when it is presented.
			constexpr bool SupportHighResolutions = false;
			constexpr UINT DpiThreshold = 192;			// 200% of standard desktop display.
			constexpr uint32_t WidthThreshold = 1920;	// 1080p width.
			constexpr uint32_t HeightThreshold = 1080;	// 1080p height.
		}

		struct OutputSize
		{
			uint32_t Width;			// Of the render target.
			uint32_t Height;
			uint32_t WindowWidth;	// Of the client area, which shows the render target stretched.
			uint32_t WindowHeight;
		};

		// Sizes in pixels, each at least 1 x 1.
		OutputSize GetOutputSize(HWND window)
		{
			// The process is Per-Monitor V2 DPI aware through the application manifest, so this reports physical pixels.
			RECT clientRect = {};
			if (!GetClientRect(window, &clientRect))
			{
				ThrowLastError();
			}
			const uint32_t windowWidth = std::max(static_cast<uint32_t>(clientRect.right), 1u);
			const uint32_t windowHeight = std::max(static_cast<uint32_t>(clientRect.bottom), 1u);

			const UINT dpi = GetDpiForWindow(window);
			if (dpi == 0)
			{
				// GetDpiForWindow returns 0 for an invalid window handle and documents no last-error code.
				ThrowWin32Error(ERROR_INVALID_WINDOW_HANDLE);
			}

			// The larger side is compared with the width, so the rule is the same in portrait orientation.
			if (!DisplayMetrics::SupportHighResolutions && dpi > DisplayMetrics::DpiThreshold &&
				std::max(windowWidth, windowHeight) > DisplayMetrics::WidthThreshold &&
				std::min(windowWidth, windowHeight) > DisplayMetrics::HeightThreshold)
			{
				return { (windowWidth + 1) / 2, (windowHeight + 1) / 2, windowWidth, windowHeight };
			}
			return { windowWidth, windowHeight, windowWidth, windowHeight };
		}

		void LogValidationMessage(std::string_view message) noexcept
		{
			LogLine(std::format("Validation layer: {}", message));
		}

#if defined(_DEBUG)
		void WriteDebugLayerLog(const std::vector<std::string>& messages)
		{
			std::ofstream file(GetExecutableDirectory() / L"debug-layer.log", std::ios::binary | std::ios::trunc);
			if (messages.empty())
			{
				file << "0 messages\n";
			}
			for (const std::string& message : messages)
			{
				file << message << '\n';
			}
			file.close();
			if (!file)
			{
				throw std::runtime_error("Failed to write the debug layer log file.");
			}
		}
#endif

		// Creates the device, the swap chain and the renderer again when the device is lost or the default GPU changes, without
		// touching the world: the components hold no GPU objects.
		class RhiGraphics final : public GraphicsModule, public AppModule
		{
		public:
			// The window must outlive the module.
			RhiGraphics(HWND window, std::filesystem::path assetRoot, std::span<const CreateWorldPassFunction> worldPasses) :
				m_window(window),
				m_assetRoot(std::move(assetRoot)),
				m_worldPasses(worldPasses.begin(), worldPasses.end())
			{
				CreateDeviceObjects();
			}

			// Window changes are recorded here and applied in BeginFrame, outside the window procedure.
			void HandleWindowMessage(HWND, UINT message, WPARAM wParam, LPARAM) override
			{
				switch (message)
				{
				case WM_SIZE:
					// The app renders nothing while the window is minimized, and restoring it sends WM_SIZE again.
					if (wParam != SIZE_MINIMIZED)
					{
						m_windowSizeChanged = true;
					}
					break;

				case WM_DPICHANGED:
					m_windowSizeChanged = true;
					break;

				case WM_DISPLAYCHANGE:
					m_displayChanged = true;
					break;
				}
			}

			// BeginFrame of the device can wait for the GPU. The world updates after it, so the frame shows the state of now.
			void BeginFrame() override
			{
				if (m_device->IsLost() || (m_displayChanged && m_device->HasDefaultGpuChanged()))
				{
					// The old device has to be gone before a new one is created.
					ReleaseRenderObjects();
					m_device.reset();
					CreateDeviceObjects();
				}
				m_displayChanged = false;

				if (m_windowSizeChanged)
				{
					m_windowSizeChanged = false;
					const OutputSize size = GetOutputSize(m_window);
					m_swapChain->Resize(size.Width, size.Height);
					if (m_device->IsLost())
					{
						return;	// The next frame creates a new device with the current size.
					}
					m_renderer->SetOutputSize(size.Width, size.Height, size.WindowWidth, size.WindowHeight);
				}

				m_backBuffer = m_swapChain->AcquireNextImage();
				if (m_backBuffer == nullptr)
				{
					// The next frame creates a new device if this one is lost. Otherwise the swap chain no longer fits the window.
					m_windowSizeChanged = true;
					return;
				}
				m_commandList = &m_device->BeginFrame();
			}

			// Without an image from BeginFrame the world still updates, and only this frame is not drawn.
			void Render(const Scene::World& world) override
			{
				RHI::Texture* const backBuffer = std::exchange(m_backBuffer, nullptr);
				if (backBuffer == nullptr)
				{
					return;
				}
				m_renderer->Render(*m_commandList, *backBuffer, world);
				// Kept here, as the renderer goes with a lost device.
				m_drawStats = m_renderer->GetDrawStats();
				m_device->SubmitFrame();
				m_swapChain->Present();
			}

			DrawStats GetDrawStats() const override
			{
				return m_drawStats;
			}

			void Shutdown() override
			{
				ReleaseRenderObjects();
#if defined(_DEBUG)
				WriteDebugLayerLog(m_device->GetValidationMessages());
#endif
				m_device.reset();
			}

		private:
			void CreateDeviceObjects()
			{
				const OutputSize size = GetOutputSize(m_window);
				m_device = RHI::CreateD3D12Device(LogValidationMessage);
				Log("Graphics adapter {}", m_device->GetAdapterName());
				m_swapChain = m_device->CreateSwapChain(m_window, size.Width, size.Height, c_backBufferFormat);
				m_renderer = std::make_unique<WorldRenderer>(*m_device, c_backBufferFormat, m_assetRoot, m_worldPasses);
				m_renderer->SetOutputSize(size.Width, size.Height, size.WindowWidth, size.WindowHeight);
			}

			// Releases everything that uses the device. The device is idle afterwards and can be destroyed.
			void ReleaseRenderObjects()
			{
				m_renderer.reset();
				m_swapChain.reset();
				m_device->WaitForGpu();
			}

			const HWND m_window;
			const std::filesystem::path m_assetRoot;
			const std::vector<CreateWorldPassFunction> m_worldPasses;	// Each renderer, also of a new device, creates its passes.

			// Destroyed in reverse order, also when an exception unwinds: the device outlives what it created. The world destroys
			// this module before the app destroys the window, so the window outlives the swap chain that presents to it.
			std::unique_ptr<RHI::Device> m_device;
			std::unique_ptr<RHI::SwapChain> m_swapChain;
			std::unique_ptr<WorldRenderer> m_renderer;
			DrawStats m_drawStats = {};

			// The image and the commands of the frame from BeginFrame to Render, if the swap chain gave an image.
			RHI::Texture* m_backBuffer = nullptr;
			RHI::CommandList* m_commandList = nullptr;

			bool m_windowSizeChanged = false;
			bool m_displayChanged = false;
		};
	}

	std::unique_ptr<Scene::Module> CreateRhiGraphicsModule(HWND window, const std::filesystem::path& assetRoot,
		std::span<const CreateWorldPassFunction> worldPasses)
	{
		return std::make_unique<RhiGraphics>(window, assetRoot, worldPasses);
	}
}
