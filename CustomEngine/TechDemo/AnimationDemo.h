#pragma once

#include "Plugins\Animation\AnimationEventListener.h"
#include "Scene\GameObject.h"
#include "Scene\Level.h"

namespace CustomEngine
{
	// Above the rotating cube, a body that sways left and right, wider and tilting as the parameter "speed" rises (a blend tree
	// of two clips), and hops with a turn on the trigger "hop" (a transition there and back at its end). Its head shakes on an
	// additive layer whose mask leaves out the body. The clips set the speed of a spinning cube on the right (a property track),
	// and their events set the size of a cube on the left. Clips and controller: Assets\Animations.
	void CreateAnimationDemo(Scene::Level& level);

	// Moves the parameters of the Animator of its game object with the time: "speed" up and down, and "hop" now and then.
	CLASS()
	class AnimationDemoDriver : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Update(float deltaSeconds) override;

	private:
		STATE() float m_seconds = 0.0f;
		STATE() int32_t m_hops = 0;
	};

	// Sets the size of the marker to the float argument of the events named "pulse".
	CLASS()
	class PulseListener : public Scene::Component, public Animation::AnimationEventListener
	{
		GENERATED_BODY()
	public:
		void OnAnimationEvent(const Animation::AnimationEvent& event) override;

		PROPERTY() Scene::GameObject* marker = nullptr;
	};
}
