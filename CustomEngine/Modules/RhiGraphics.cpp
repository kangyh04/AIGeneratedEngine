#include "pch.h"
#include "AppModule.h"

#include "..\Common\Log.h"
#include "..\Common\PhaseTimes.h"
#include "..\Common\Win32Helper.h"
#include "..\Renderer\WorldRenderer.h"
#include "..\RHID3D12\CreateD3D12Device.h"
#include "..\Scene\SaveModule.h"
#include "..\Sprites\Thumbnail.h"

#include <map>
#include <optional>
#include <utility>

namespace CustomEngine
{
	namespace
	{
		constexpr RHI::Format c_backBufferFormat = RHI::Format::B8G8R8A8Srgb;
		constexpr uint32_t c_thumbnailWidth = 320;	// Pixels of the thumbnail of a save.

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

		Scene::SaveModule* FindSaveModule(const Scene::World& world)
		{
			for (const std::unique_ptr<Scene::Module>& module : world.GetModules())
			{
				if (Scene::SaveModule* const saves = dynamic_cast<Scene::SaveModule*>(module.get()))
				{
					return saves;
				}
			}
			return nullptr;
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
		// touching the world: the components hold no GPU objects, and the module keeps the images of the textures that the game
		// added. The frame of a save (Scene::SaveModule) is read back before it is presented and shrunk on the CPU into the
		// thumbnail of the save.
		class RhiGraphics final : public GraphicsModule, public AppModule
		{
		public:
			// The window must outlive the module.
			RhiGraphics(HWND window, uint32_t sampleCount, std::filesystem::path assetRoot, std::span<const CreateWorldPassFunction> worldPasses) :
				m_window(window),
				m_sampleCount(sampleCount),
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
				// Kept here, as the device is gone after Shutdown.
				m_gpuFrameSeconds = m_device->GetGpuFrameSeconds();
			}

			// The renderer draws after the update, so it has the time of the frame by then.
			void Animate(float deltaSeconds) override
			{
				m_renderer->SetFrameTime(deltaSeconds);
			}

			// Without an image from BeginFrame the world still updates, and only this frame is not drawn.
			void Render(const Scene::World& world) override
			{
				RHI::Texture* const backBuffer = std::exchange(m_backBuffer, nullptr);
				if (backBuffer == nullptr)
				{
					return;
				}
				// A lost device creates nothing, as other light limits need; the next frame draws with a new one.
				if (m_device->IsLost())
				{
					m_device->SubmitFrame();
					return;
				}
				m_renderer->SetMeshletCulling(m_meshletCulling);
				m_renderer->SetLightLimits(m_lightLimits);
				// The names of these phases begin with that of the phase of the world that they are parts of.
				Common::PhaseTimes* const phaseTimes = world.GetPhaseTimes();
				{
					const Common::PhaseTimer timer(phaseTimes, "Render/Renderer", "");
					m_renderer->Render(*m_commandList, *backBuffer, world);
				}
				// Kept here, as the renderer goes with a lost device.
				m_drawStats = m_renderer->GetDrawStats();
				{
					const Common::PhaseTimer timer(phaseTimes, "Render/SubmitFrame", "");
					m_device->SubmitFrame();
				}
				// Before Present, after which a flip model swap chain discards the image. Only the frame of a save waits for the GPU.
				if (const Scene::SaveModule* const saves = FindSaveModule(world); saves != nullptr && saves->IsSavePending())
				{
					CaptureThumbnail(*backBuffer);
				}
				const Common::PhaseTimer timer(phaseTimes, "Render/Present", "");
				m_swapChain->Present(m_vsync);
			}

			// Render has only a const world.
			void EndFrame(Scene::World& world) override
			{
				if (std::optional<Sprites::Image> thumbnail = std::exchange(m_thumbnail, std::nullopt))
				{
					// Render found the module that it is for.
					FindSaveModule(world)->SetThumbnail(std::move(*thumbnail));
				}
			}

			DrawStats GetDrawStats() const override
			{
				return m_drawStats;
			}

			float GetGpuFrameSeconds() const override
			{
				return m_gpuFrameSeconds;
			}

			std::span<const std::unique_ptr<WorldPass>> GetWorldPasses() const override
			{
				return m_renderer->GetPasses();
			}

			void AddTexture(const std::string& name, Sprites::Image image) override
			{
				CheckTextureName(name);
				if (m_textures.contains(name))
				{
					throw std::invalid_argument(std::format("A texture named \"{}\" was added before.", name));
				}
				// A lost device creates nothing; the next frame adds the texture to the renderer of the new one.
				if (!m_device->IsLost())
				{
					m_renderer->AddTexture(name, image);
				}
				m_textures.emplace(name, std::move(image));
			}

			void RemoveTexture(const std::string& name) override
			{
				const auto found = m_textures.find(name);
				if (found == m_textures.end())
				{
					throw std::invalid_argument(std::format("No texture is named \"{}\".", name));
				}
				// After AddTexture on a lost device the renderer lacks it, and the next frame replaces that renderer. After Shutdown,
				// when the world destroys the components that added textures, there is none.
				if (m_renderer != nullptr && !m_device->IsLost())
				{
					m_renderer->RemoveTexture(name);
				}
				m_textures.erase(found);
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
				m_renderer = std::make_unique<WorldRenderer>(*m_device, c_backBufferFormat, m_sampleCount, m_assetRoot, m_worldPasses);
				m_renderer->SetOutputSize(size.Width, size.Height, size.WindowWidth, size.WindowHeight);
				for (const auto& [name, image] : m_textures)
				{
					m_renderer->AddTexture(name, image);
				}
			}

			// A device that is lost, also while it finishes the frame, leaves the save without a thumbnail; the next frame creates a
			// new one.
			void CaptureThumbnail(const RHI::Texture& backBuffer)
			{
				try
				{
					const RHI::TexturePixels pixels = m_device->ReadTexture(backBuffer);
					m_thumbnail = Sprites::ShrinkBgra(pixels.width, pixels.height, pixels.rows, c_thumbnailWidth);
				}
				catch (const std::runtime_error&)
				{
					if (!m_device->IsLost())
					{
						throw;
					}
				}
			}

			// Releases everything that uses the device. The device is idle afterwards and can be destroyed.
			void ReleaseRenderObjects()
			{
				m_renderer.reset();
				m_swapChain.reset();
				m_device->WaitForGpu();
			}

			const HWND m_window;
			const uint32_t m_sampleCount;
			const std::filesystem::path m_assetRoot;
			const std::vector<CreateWorldPassFunction> m_worldPasses;	// Each renderer, also of a new device, creates its passes.

			// Destroyed in reverse order, also when an exception unwinds: the device outlives what it created. The world destroys
			// this module before the app destroys the window, so the window outlives the swap chain that presents to it.
			std::unique_ptr<RHI::Device> m_device;
			std::unique_ptr<RHI::SwapChain> m_swapChain;
			std::unique_ptr<WorldRenderer> m_renderer;
			DrawStats m_drawStats = {};
			float m_gpuFrameSeconds = 0.0f;
			std::map<std::string, Sprites::Image, std::less<>> m_textures;	// By name, for the renderer of each device.
			std::optional<Sprites::Image> m_thumbnail;	// Of the frame of a save, from Render to EndFrame.

			// The image and the commands of the frame from BeginFrame to Render, if the swap chain gave an image.
			RHI::Texture* m_backBuffer = nullptr;
			RHI::CommandList* m_commandList = nullptr;

			bool m_windowSizeChanged = false;
			bool m_displayChanged = false;
		};
	}

	std::unique_ptr<Scene::Module> CreateRhiGraphicsModule(HWND window, uint32_t sampleCount, const std::filesystem::path& assetRoot,
		std::span<const CreateWorldPassFunction> worldPasses)
	{
		return std::make_unique<RhiGraphics>(window, sampleCount, assetRoot, worldPasses);
	}
}
