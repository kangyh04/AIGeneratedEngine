#pragma once

#include "AnimationModule.h"
#include "Controller.h"
#include "Fade.h"

#include "..\..\Scene\GameObject.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Animation
{
	// Plays clips (Clip.h) on its game object and the game objects below it, through the animation module of the world: those
	// that Play and CrossFade choose, or with a controller (Controller.h) those of the states of its layers. Its time moves only
	// while World would update it (Scene::World::CanTick), from the frame in which it starts; calls before that choose what it
	// plays then. What it plays and the values of the parameters are not saved in levels, only its properties.
	CLASS()
	class Animator : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void OnDestroy() override;

		// What it plays, with the controller that it loaded and its parameters. A snapshot whose controller has another fingerprint
		// than the file has now, or whose clip no longer holds the time that it played at, leaves the animator as it would be right
		// after Start: the controller of its property from its default states, or no clip.
		void SaveState(Json::Object& state, const Scene::StateWriter& writer) const override;
		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override;

		// Clip seconds per frame second; below 0 the clips play backwards. The animation module throws std::invalid_argument for
		// a frame in which the frame time times the speed is not finite.
		PROPERTY() float speed = 1.0f;

		// The asset path of the animator controller that it plays, or "" to play the clips that Play and CrossFade choose. It
		// loads the controller (AnimationModule::LoadController, which throws) in Start or in the first call before Start that
		// needs it, and keeps that one.
		PROPERTY() std::string controller;

		// -------------------------------------------------------------------------------------------------- Without a controller
		// These throw std::logic_error with a controller.

		// Plays the clip at the asset path from 0 s, alone. Throws like AnimationModule::LoadClip, and then plays what it played.
		void Play(std::string_view clipPath);

		// Plays the clip from 0 s and blends it in from the pose that the clips playing now give, over `seconds` of the frame time
		// times the absolute speed: its weight goes from 0 to 1 while those of the others go down in proportion to theirs, and the
		// others stop at the end. Their time moves on meanwhile. Without a clip playing, or with 0 seconds, it is Play. Throws
		// std::invalid_argument for seconds that are negative or not finite, and like AnimationModule::LoadClip.
		void CrossFade(std::string_view clipPath, float seconds);

		// The asset path of the clip that Play or CrossFade chose last, or "" before any.
		std::string_view GetClipPath() const;

		// Seconds into that clip: below its length if it loops, up to its length if it does not. Throws std::logic_error before
		// Play or CrossFade.
		float GetTime() const;

		// Moves that clip to the seconds, from 0 to its length, without the events between. The next frame sends the events at
		// the seconds too, as after Play. Throws std::logic_error before Play or CrossFade and std::invalid_argument for seconds
		// outside the clip.
		void SetTime(float seconds);

		// ------------------------------------------------------------------------------------------------------ With a controller
		// These throw std::logic_error without a controller, std::invalid_argument for a parameter that the controller lacks or
		// that has another type, and std::invalid_argument for a layer index past its layers or a state that the layer lacks.

		void SetBool(std::string_view name, bool value);
		void SetInteger(std::string_view name, int32_t value);
		// Throws std::invalid_argument for a value that is not finite.
		void SetFloat(std::string_view name, float value);
		// Turns the trigger on until a transition that tests it is taken or ResetTrigger turns it off.
		void SetTrigger(std::string_view name);
		void ResetTrigger(std::string_view name);
		bool GetBool(std::string_view name) const;
		int32_t GetInteger(std::string_view name) const;
		float GetFloat(std::string_view name) const;
		bool GetTrigger(std::string_view name) const;

		// Plays the state of the layer from the normalized time 0, alone, like Play: also during a transition, which it ends.
		void PlayState(std::string_view stateName, size_t layer);

		// Blends the state of the layer in from the normalized time 0, like CrossFade. The layer takes no transition until the
		// crossfade ends. Throws std::invalid_argument for seconds that are negative or not finite.
		void CrossFadeState(std::string_view stateName, float seconds, size_t layer);

		// From 0 to 1; the first layer takes the weight 1 whatever its weight is. Throws std::invalid_argument for another weight.
		void SetLayerWeight(size_t layer, float weight);
		float GetLayerWeight(size_t layer) const;

		// The state that the layer took last, the destination during a transition or a crossfade.
		std::string_view GetStateName(size_t layer) const;

		// The time that state has played over its length, as exit times count it: on past 1 by the passes of a state that loops
		// and after the end of one that does not, and below 0 backwards.
		float GetNormalizedTime(size_t layer) const;

	private:
		friend class KeyframeAnimation;

		struct Playing
		{
			LoadedClip clip;
			float time;				// Seconds into the clip (GetTime).
			float startWeight;		// Of Fade.
			bool firstEvaluation;	// The range of its next frame includes the time it starts from.
		};

		struct PlayingState
		{
			size_t state;			// Of the states of the layer.
			float time;				// Normalized, from 0 to below 1 if it loops and to 1 if it does not.
			double normalizedTime;	// GetNormalizedTime.
			float startWeight;		// Of Fade.
			bool firstEvaluation;	// As in Playing.
		};

		struct LayerPlayback
		{
			Fade<PlayingState> states;
			float weight;
		};

		// What a controller plays, once loaded.
		struct ControllerPlayback
		{
			std::string path;	// That it was loaded from, which the property can leave.
			const Controller* controller = nullptr;
			std::vector<ParameterValue> parameters;	// In the order of Controller::GetParameters.
			std::vector<LayerPlayback> layers;
		};

		AnimationModule& GetModule() const;
		[[noreturn]] void ThrowNothingPlays() const;
		void RejectController() const;

		// The playback of the controller, which it loads on first use. Throws std::logic_error without a controller.
		ControllerPlayback& UseController() const;
		ParameterValue& FindParameter(std::string_view name, ParameterType type) const;
		LayerPlayback& FindLayer(size_t layer) const;
		PlayingState StartState(std::string_view stateName, size_t layer) const;
		// Plays nothing, or with a controller and once started its default states, as after Start.
		void Restart();
		// Whether the state fits the controller and the clips that the module has now; reading fails for state that is not of their
		// shape.
		bool LoadClips(const Json::Object& clips, const Scene::StateReader& reader);
		bool LoadController(const Json::Object& playback, const Scene::StateReader& reader);

		Fade<Playing> m_clips;	// Without a controller.
		mutable ControllerPlayback m_controllerPlayback;	// Loaded also by the calls that only read it.
		AnimationModule* m_animation = nullptr;	// Set once Start has added the animator.
	};
}
