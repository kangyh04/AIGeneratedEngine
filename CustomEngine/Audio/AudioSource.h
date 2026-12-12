#pragma once

#include "..\Scene\GameObject.h"

#include <limits>
#include <optional>
#include <string>

namespace Audio
{
	class AudioModule;

	// Plays a clip through the audio module of the world (AudioModule.h): the same in both ears wherever its game object is, or, if
	// spatial, from the position of its game object as the AudioListener (AudioListener.h) hears it, quieter with distance and higher
	// or lower as they near or leave each other. The module loads the clip in Start, at once and on the calling thread, and throws
	// there for a clip it cannot load. Calls of Play and Stop before Start choose whether it plays then.
	// While its game object is inactive (IsActiveInHierarchy) a clip that plays holds where it is, from the next EndUpdate of the
	// module, and goes on from there in the EndUpdate after it is active again; IsPlaying stays true meanwhile, so that code that
	// plays the clip unless it plays does not restart it. Play then plays it from its start once active, and Stop stops it.
	CLASS()
	class AudioSource : public Scene::Component
	{
		GENERATED_BODY()
	public:
		void Start() override;
		void OnDestroy() override;
		// The audio module keeps whether the source plays and where in its clip (AudioModule).
		void SaveState(Json::Object& state, const Scene::StateWriter& writer) const override;
		void LoadState(const Json::Object& state, const Scene::StateReader& reader) override;

		// The asset path of a WAV or Ogg Vorbis file, like "Sounds/A Brand New Wisdom.ogg". Read in Start.
		PROPERTY() std::string clip;
		// In AudioGroup::Music instead of AudioGroup::Effects. Read in Start.
		PROPERTY() bool music = false;
		// Decodes the clip while it plays, a few seconds ahead, instead of all of it in Start: for long clips like music. Read in
		// Start.
		PROPERTY() bool stream = false;
		PROPERTY() bool playOnStart = false;
		// A stream decodes up to two seconds ahead with the looping it had then, so a change reaches it that much later.
		PROPERTY() bool loop = false;
		PROPERTY() float volume = 1.0f;	// A linear factor, finite and at least 0.
		PROPERTY() float pitch = 1.0f;	// A factor of the speed and the frequencies, finite and above 0: 2 is twice as fast and high.

		// Heard from the position of the game object instead of the same in both ears. Read in Start.
		PROPERTY() bool spatial = false;
		// Of a spatial source, in world units. Closer than minDistance it is as loud as its volume, and farther the gain falls to
		// minDistance / (minDistance + rolloff * (distance - minDistance)) up to maxDistance, from where it stays. minDistance is
		// finite and above 0, and maxDistance finite and at least minDistance; equal, they leave the gain at 1.
		PROPERTY() float minDistance = 1.0f;
		PROPERTY() float maxDistance = std::numeric_limits<float>::max();
		PROPERTY() float rolloff = 1.0f;		// Finite and at least 0; 0 keeps the gain at 1.
		// Finite and at least 0: how much the speeds of the source and the listener toward each other shift the pitch, 0 not at all.
		PROPERTY() float dopplerFactor = 1.0f;

		// Plays the clip from its start, also while it plays: then once it has played the frames that the mixer read ahead, one
		// mixing period.
		void Play();
		void Stop();
		// False before Start, after Stop and once a clip that does not loop has played to its end.
		bool IsPlaying() const;

	private:
		AudioModule* m_audio = nullptr;			// Set once Start has added the source.
		std::optional<bool> m_playAtStart;		// What Play or Stop chose before Start, instead of playOnStart.
	};
}
