#pragma once

#include "Input\InputActions.h"
#include "Renderer\WorldPass.h"
#include "Scene\Module.h"

#include <span>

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

	// Each graphics module has one function that creates it for the window of the app, the samples it draws the scene with in each
	// pixel (WorldRenderer.h), the folder of its assets and the functions that create the world passes of the plugins of the game, in
	// their order. A module that draws keeps the functions.
	using CreateModuleFunction = std::unique_ptr<Scene::Module> (*)(HWND window, uint32_t sampleCount, const std::filesystem::path& assetRoot,
		std::span<const CreateWorldPassFunction> worldPasses);

	// Input::InputModule from the window messages, Raw Input and XInput, with the actions of the game.
	std::unique_ptr<Scene::Module> CreateWin32InputModule(HWND window, Input::ActionMap actions);

	// An Input::InputModule that gives no input, whatever the window gets: no key, no pointer, camera controls of 0 and actions that
	// never start.
	std::unique_ptr<Scene::Module> CreateNullInputModule(Input::ActionMap actions = {});

	// Draws the world with the RHI into the window, with the world passes of each renderer (WorldPass.h).
	std::unique_ptr<Scene::Module> CreateRhiGraphicsModule(HWND window, uint32_t sampleCount, const std::filesystem::path& assetRoot,
		std::span<const CreateWorldPassFunction> worldPasses);

	// Draws nothing, creates no GPU device and loads no asset, so it creates no world pass.
	std::unique_ptr<Scene::Module> CreateNullGraphicsModule(HWND window, uint32_t sampleCount, const std::filesystem::path& assetRoot,
		std::span<const CreateWorldPassFunction> worldPasses);
}
