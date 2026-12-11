#include "pch.h"
#include "AppModule.h"

namespace CustomEngine
{
	namespace
	{
		// Takes the place of the graphics module without a GPU: no device, nothing drawn, and the window stays as it is.
		// shortcut: nothing waits for the display, so frames run as fast as one CPU core allows; pace them when the null module is
		// used for more than checking that graphics can be swapped.
		class NullGraphics final : public Scene::Module
		{
		};
	}

	std::unique_ptr<Scene::Module> CreateNullGraphicsModule(HWND, const std::filesystem::path&, std::span<const CreateWorldPassFunction>)
	{
		return std::make_unique<NullGraphics>();
	}
}
