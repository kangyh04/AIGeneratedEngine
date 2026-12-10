#pragma once

#include "Common\StepTimer.h"
#include "Scene\World.h"

namespace CustomEngine
{
	// Main entry point for our app. Owns the Win32 window and the world, and runs the message pump and the game loop. The modules of
	// the world do the rest: input, UI, graphics, AI, physics, animation, audio and network, of which the command line chooses the
	// graphics, physics and audio modules.
	class App
	{
	public:
		App(HINSTANCE instance, int showCommand);
		App(const App&) = delete;
		App& operator=(const App&) = delete;

		// Runs until WM_QUIT and returns its exit code.
		int Run();

	private:
		struct WindowDeleter
		{
			void operator()(HWND window) const noexcept;
		};

		static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
		LRESULT HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
		void Shutdown();

		// Destroyed after the world, also when an exception unwinds: the window outlives the swap chain of the graphics module.
		std::unique_ptr<std::remove_pointer_t<HWND>, WindowDeleter> m_window;

		StepTimer m_timer;

		// Exception raised inside WindowProc; Run rethrows it outside the user32 callback.
		std::exception_ptr m_windowProcException;

		bool m_minimized = false;

		// Last, so that it is destroyed first, while the rest of App is intact: destroying a module can send window messages
		// (ReleaseCapture when input frees the cursor), and they reach only the modules that are still in the world.
		Scene::World m_world;
	};
}
