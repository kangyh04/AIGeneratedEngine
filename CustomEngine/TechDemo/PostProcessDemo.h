#pragma once

#include "SaveDemo.h"

namespace CustomEngine
{
	// Post-processing for `camera`: a Scene::PostProcessComponent with the first of a few sets of its properties, and P to change to the
	// next one (PostProcessSets). The status of the menu shows the name of the set for a few seconds.
	void CreatePostProcessDemo(Scene::GameObject& camera, SaveMenu& menu);

	// On the game object of a camera with a Scene::PostProcessComponent: P sets its properties to the next set, from the subtle one that
	// the demo starts with through the same with depth of field, then with auto exposure, to none of the effects, and back.
	CLASS()
	class PostProcessSets : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Update(float deltaSeconds) override;

		PROPERTY() SaveMenu* menu = nullptr;

	private:
		STATE() uint32_t m_set = 0;
	};
}
