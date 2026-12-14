#include "pch.h"
#include "AppModule.h"

#include "..\Renderer\GraphicsModule.h"

#include <set>

namespace CustomEngine
{
	namespace
	{
		// Takes the place of the graphics module without a GPU: no device, nothing drawn, and the window stays as it is.
		// shortcut: nothing waits for the display, so frames run as fast as one CPU core allows; pace them when the null module is
		// used for more than checking that graphics can be swapped.
		class NullGraphics final : public GraphicsModule
		{
		public:
			DrawStats GetDrawStats() const override
			{
				return {};
			}

			std::span<const std::unique_ptr<WorldPass>> GetWorldPasses() const override
			{
				return {};
			}

			void AddTexture(const std::string& name, Sprites::Image) override
			{
				CheckTextureName(name);
				if (!m_textures.insert(name).second)
				{
					throw std::invalid_argument(std::format("A texture named \"{}\" was added before.", name));
				}
			}

			void RemoveTexture(const std::string& name) override
			{
				if (m_textures.erase(name) == 0)
				{
					throw std::invalid_argument(std::format("No texture is named \"{}\".", name));
				}
			}

		private:
			std::set<std::string, std::less<>> m_textures;	// Names, so that both modules reject the same calls.
		};
	}

	std::unique_ptr<Scene::Module> CreateNullGraphicsModule(HWND, uint32_t, const std::filesystem::path&, std::span<const CreateWorldPassFunction>)
	{
		return std::make_unique<NullGraphics>();
	}
}
