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
		};
	}

	std::unique_ptr<Scene::Module> CreateNullInputModule()
	{
		return std::make_unique<NullInput>();
	}
}
