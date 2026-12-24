#pragma once

#include "Plugin.h"
#include "Common\FrameTimes.h"
#include "Common\PhaseTimes.h"
#include "Common\StepTimer.h"
#include "Scene\LightComponents.h"
#include "Scene\SaveCheck.h"
#include "Scene\World.h"

#include <chrono>
#include <fstream>
#include <optional>
#include <span>

namespace CustomEngine
{
	// Fills the world of a game with its levels, after the prefab module and before the window and the other modules. The assets of
	// the game are below assetRoot, the folder Assets next to the executable.
	using CreateSceneFunction = void (*)(Scene::World& world, const std::filesystem::path& assetRoot);

	// What a game gives RunGame. The game makes it a constexpr variable at namespace scope, so that no code initializes it.
	struct Game
	{
		// Also the name of the folder of its saves in the Saved Games folder of the user, so 1 to 64 ASCII letters, digits, '_' and
		// '-' that are not the name of a Windows device (Scene::CheckSlotName).
		const wchar_t* windowTitle;
		CreateSceneFunction createScene;
		std::span<const Plugin> plugins;	// In the order of their modules and passes.
		const char* inputActions;	// The asset path of the action file (Input\InputActions.h), or nullptr for a game without actions.
		Scene::LightLimits lightLimits;	// At the start; GraphicsModule::SetLightLimits changes them while the game runs.
	};

	// All of the wWinMain of a game: checks that the CPU and the operating system support AVX2 and FMA before any code compiled for
	// them runs, then registers the globals of the plugins, runs the App with the game and returns the exit code. The only place
	// exceptions are caught: shows the error and returns a nonzero code. wWinMain passes its arguments and the game by reference and
	// nothing else, so that it contains no AVX instruction either.
	int RunGame(HINSTANCE instance, int showCommand, const Game& game);

	// Main entry point for our app. Owns the Win32 window and the world, and runs the message pump and the game loop. The modules of
	// the world do the rest: prefabs, input, UI, graphics, those of the plugins of the game, physics, audio, spatial queries and saves,
	// of which the command line chooses the graphics, physics and audio modules.
	class App
	{
	public:
		App(HINSTANCE instance, int showCommand, const Game& game);
		App(const App&) = delete;
		App& operator=(const App&) = delete;

		// Runs until WM_QUIT and returns its exit code. With -savecheck= on the command line (App.cpp) until the check of saving is
		// over, and returns 0 if a load went on as the save did and another code if not or if WM_QUIT came before.
		int Run();

	private:
		struct WindowDeleter
		{
			void operator()(HWND window) const noexcept;
		};

		static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
		LRESULT HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
		void Shutdown();

		// Before each World::Update: adds the time since the one before, and writes the interval that this ends.
		void MeasureFrame();
		void WriteFrameTimes(const std::string& line);
		void WritePhaseTimes(const std::string& lines);

		// Destroyed after the world, also when an exception unwinds: the window outlives the swap chain of the graphics module.
		std::unique_ptr<std::remove_pointer_t<HWND>, WindowDeleter> m_window;

		StepTimer m_timer;

		// Exception raised inside WindowProc; Run rethrows it outside the user32 callback.
		std::exception_ptr m_windowProcException;

		bool m_minimized = false;

		// Only with -savecheck=.
		std::optional<Scene::SaveCheck> m_saveCheck;

		// Only with -frametimes and without -savecheck=.
		std::optional<FrameTimes> m_frameTimes;
		std::ofstream m_frameTimesFile;
		std::optional<Common::PhaseTimes> m_phaseTimes;	// Of the same frames as m_frameTimes. The world adds to it.
		std::ofstream m_phaseTimesFile;
		uint32_t m_intervalCount = 0;	// Intervals of m_frameTimes that ended.
		std::optional<std::chrono::steady_clock::time_point> m_lastUpdate;	// None before the first and after the window was minimized.

		// Last, so that it is destroyed first, while the rest of App is intact: destroying a module can send window messages
		// (ReleaseCapture when input frees the cursor), and they reach only the modules that are still in the world.
		Scene::World m_world;
	};
}
