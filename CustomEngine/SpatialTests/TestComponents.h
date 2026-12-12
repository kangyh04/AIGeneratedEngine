// A reflected component for the tests, which runs what a test gives it when it is destroyed.
#pragma once

#include "..\Scene\GameObject.h"

#include <functional>

namespace Testing
{
	CLASS()
	class DestroyAction : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void OnDestroy() override
		{
			if (onDestroy)
			{
				onDestroy();
			}
		}

		std::function<void()> onDestroy;
	};
}
