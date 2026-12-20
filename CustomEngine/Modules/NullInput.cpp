#include "pch.h"
#include "AppModule.h"

#include "..\Input\InputModule.h"

namespace CustomEngine
{
	namespace
	{
		class NullInput final : public Input::InputModule
		{
		public:
			explicit NullInput(Input::ActionMap actions) :
				InputModule(std::move(actions))
			{
			}

			Input::CameraControls GetCameraControls(float) override
			{
				return {};
			}

			bool WasKeyPressed(int) const override
			{
				return false;
			}

			std::optional<Input::Pointer> GetPointer() const override
			{
				return {};
			}

			void SetCursorLocked(bool) override {}

			bool IsCursorLocked() const override
			{
				return false;
			}
		};
	}

	std::unique_ptr<Scene::Module> CreateNullInputModule(Input::ActionMap actions)
	{
		return std::make_unique<NullInput>(std::move(actions));
	}
}
