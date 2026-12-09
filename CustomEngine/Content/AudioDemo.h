#pragma once

#include "Animation\AnimationEventListener.h"
#include "Physics\ContactListener.h"
#include "Scene\GameObject.h"
#include "Scene\Level.h"

namespace CustomEngine
{
	constexpr int c_musicMuteKey = 'M';

	// Music that loops from the start, streamed in the music group, and M to mute and unmute that group; and a small cube with the
	// spatial sound of a car engine that races back and forth past the start of the camera, rising in pitch as it nears and falling
	// as it leaves. The falling boxes knock (AddHitSound) and the fox steps (AddFootstepSound) where they are. Sounds: Assets\Sounds.
	void CreateAudioDemo(Scene::Level& level);

	// Gives the game object a spatial knock in the effects group and a HitSound that plays it.
	void AddHitSound(Scene::GameObject& gameObject);

	// Gives the game object a spatial step in the effects group and a FootstepSound that plays it.
	void AddFootstepSound(Scene::GameObject& gameObject);

	// Mutes the music group when c_musicMuteKey is pressed, and unmutes it on the next press.
	CLASS()
	class MusicMuteToggle : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Update(float deltaSeconds) override;
	};

	// Plays the AudioSource of its game object from the start when its collider starts to touch another one.
	CLASS()
	class HitSound : public Scene::Component, public Physics::ContactListener
	{
		GENERATED_BODY()
	public:
		void OnCollisionEnter(Physics::Collider& other) override;
	};

	// Plays the AudioSource of its game object from the start at the events named "footstep" of a clip that weighs more than half,
	// so that two clips that blend do not both step.
	CLASS()
	class FootstepSound : public Scene::Component, public Animation::AnimationEventListener
	{
		GENERATED_BODY()
	public:
		void OnAnimationEvent(const Animation::AnimationEvent& event) override;
	};

	// Moves its game object back and forth along the world x axis, from its position at the start to 2 * halfPath on the +x side
	// and back, at `speed`.
	CLASS()
	class Flyby : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void Update(float deltaSeconds) override;

		PROPERTY() float halfPath = 1.0f;	// World units, above 0.
		PROPERTY() float speed = 1.0f;		// World units per second.

	private:
		Math::Vector3 m_start = { 0.0f, 0.0f, 0.0f };
		float m_distance = 0.0f;	// Travelled since the start, less whole round trips.
	};
}
