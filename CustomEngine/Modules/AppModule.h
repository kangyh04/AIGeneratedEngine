#pragma once

#include "Scene\Module.h"

namespace CustomEngine
{
	// What the app gives a module of its world besides the frame: the messages of its window and a call before the app ends.
	// The app finds it on the modules of the world, so a module without it gets neither.
	class AppModule
	{
	public:
		// Every message of the window, before the app handles it.
		virtual void HandleWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam) = 0;

		// When the app quits normally, before the world is destroyed. Can throw, unlike the destructor, which still runs after it.
		virtual void Shutdown() {}

	protected:
		~AppModule() = default;
	};

	// Each graphics module has one function that creates it for the window of the app and the folder of its assets.
	using CreateModuleFunction = std::unique_ptr<Scene::Module> (*)(HWND window, const std::filesystem::path& assetRoot);

	// Input::InputModule from the window messages, Raw Input and XInput.
	std::unique_ptr<Scene::Module> CreateWin32InputModule(HWND window);

	// Draws the world with the RHI into the window.
	std::unique_ptr<Scene::Module> CreateRhiGraphicsModule(HWND window, const std::filesystem::path& assetRoot);

	// Draws nothing, creates no GPU device and loads no asset.
	std::unique_ptr<Scene::Module> CreateNullGraphicsModule(HWND window, const std::filesystem::path& assetRoot);
}
