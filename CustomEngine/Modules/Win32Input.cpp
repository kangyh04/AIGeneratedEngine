#include "pch.h"
#include "AppModule.h"

#include "..\Input\InputModule.h"
#include "..\Input\InputSystem.h"

namespace CustomEngine
{
	namespace
	{
		class Win32Input final : public Input::InputModule, public AppModule
		{
		public:
			// The window must outlive the module.
			explicit Win32Input(HWND window) :
				m_window(window)
			{
				Input::RegisterRawMouse(window);
			}

			Input::CameraControls GetCameraControls(float elapsedSeconds) override
			{
				return m_input.GetCameraControls(elapsedSeconds);
			}

			bool WasKeyPressed(int key) const override
			{
				return m_input.WasKeyPressed(key);
			}

			std::optional<Input::Pointer> GetPointer() const override
			{
				return m_input.GetPointer(m_window);
			}

			// The components have read the presses and the movement of this frame.
			void EndUpdate() override
			{
				m_input.EndFrame();
			}

			void HandleWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam) override
			{
				m_input.HandleMessage(window, message, wParam, lParam);
			}

		private:
			HWND m_window;
			// Its destructor frees the cursor. The ReleaseCapture in it sends a message that no longer reaches this module, because
			// the world takes a module out of its list before destroying it.
			Input::InputSystem m_input;
		};
	}

	std::unique_ptr<Scene::Module> CreateWin32InputModule(HWND window)
	{
		return std::make_unique<Win32Input>(window);
	}
}
