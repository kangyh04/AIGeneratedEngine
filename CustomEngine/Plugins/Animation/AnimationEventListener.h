#pragma once

#include "Clip.h"

#include <string_view>

namespace Animation
{
	struct AnimationEvent
	{
		const EventKey& key;		// The time, the name and the argument, which live as long as the animation module.
		std::string_view clipPath;	// The asset path of the clip, which lives as long as the animation module.
		// Of the clip in the frame, from c_minWeight (Pose.h) to 1: with a controller, its weight in its layer times the weight
		// of the layer, 1 for the first layer.
		float weight;
		std::string_view layer;		// With a controller, the names of the layer and the state that play the clip, which live as
		std::string_view state;		// long as the animation module; "" without one.
	};

	// An interface for a component that hears the events of the clips that the Animator of its game object plays. The component
	// derives from it besides its reflected parent: class Listener : public Scene::Component, public Animation::AnimationEventListener.
	// Once the animation module has written the pose of an Animator in a frame, it sends the events of the clips with a weight of
	// at least c_minWeight, the oldest clip first, crossfades included; with a controller, the bottom layer first, in each layer
	// the oldest state first, and the children of a blend tree in their order. Layer masks do not hold back events. A clip sends
	// the events in the clip time that its time passed, in the order passed: (t0, t1] forwards and [t1, t0) backwards, with t0
	// too in the first frame after Play, CrossFade or SetTime chose the clip or its time, or after a state started. A looping clip
	// passes its end and its start at the same moment and sends the events at both, and sends those of at most c_maxLapsPerFrame
	// passes; a clip that does not loop stops at its end and so sends the events there once.
	// A listener hears an event only once it has started and while World would update both it and the Animator
	// (Scene::World::CanTick), checked at each call: a listener can destroy or deactivate the game object, the Animator or
	// another listener, play clips or add components during an event.
	class AnimationEventListener
	{
	public:
		virtual void OnAnimationEvent(const AnimationEvent& event) = 0;

	protected:
		// The game object owns the component, which is not deleted through the interface.
		~AnimationEventListener() = default;
	};
}
