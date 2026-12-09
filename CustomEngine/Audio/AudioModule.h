#pragma once

#include "..\Scene\Module.h"

#include <cstddef>
#include <filesystem>
#include <memory>

namespace Audio
{
	class AudioListener;
	class AudioSource;

	// Every AudioSource plays in one of these mixer groups (AudioSource::music), whose volume multiplies those of its sources.
	enum class AudioGroup
	{
		Effects,
		Music,
	};
	constexpr size_t c_audioGroupCount = 2;

	// The sound of a world, as its components see it: World::GetModule<Audio::AudioModule>(). Plays the AudioSource components
	// (AudioSource.h) and mixes them through the two groups. In EndUpdate it gives each sound the volume, the pitch, the looping and
	// the distance and doppler properties of its source, so that what code changes during a frame is heard from the end of that
	// frame; a change of looping once the sound has played the frames that the mixer read ahead, one mixing period. There it also
	// holds the sounds whose game objects are inactive and lets them go on once active, and places the spatial sources, with their
	// speed over the frame, around the AudioListener (AudioListener.h).
	class AudioModule : public Scene::Module
	{
	public:
		// A linear factor, finite and at least 0, that the group starts with at 1. Throws std::invalid_argument for another volume.
		virtual void SetGroupVolume(AudioGroup group, float volume) = 0;
		virtual float GetGroupVolume(AudioGroup group) const = 0;

		// A muted group is silent and keeps its volume, and its sources play on unheard. No group starts muted.
		virtual void SetGroupMuted(AudioGroup group, bool muted) = 0;
		virtual bool IsGroupMuted(AudioGroup group) const = 0;

	private:
		friend class AudioListener;
		friend class AudioSource;

		// From Start and OnDestroy of the sources. Add loads the clip of the source and throws std::runtime_error, naming the game
		// object and the clip, for a property outside its range, a path that Scene::AssetFilePath rejects, or a file that cannot
		// be read or decoded.
		virtual void AddSource(AudioSource& source) = 0;
		virtual void RemoveSource(AudioSource& source) = 0;

		// Of a source that was added.
		virtual void Play(AudioSource& source) = 0;
		virtual void Stop(AudioSource& source) = 0;
		virtual bool IsPlaying(const AudioSource& source) const = 0;

		// From Start and OnDestroy of the listeners.
		virtual void AddListener(const AudioListener& listener) = 0;
		virtual void RemoveListener(const AudioListener& listener) = 0;
	};

	// Each implementation has one function that creates it for the folder of the assets.
	using CreateAudioFunction = std::unique_ptr<AudioModule> (*)(const std::filesystem::path& assetRoot);

	// Plays WAV and Ogg Vorbis files below the folder assetRoot on the default playback device of the system, with miniaudio.
	// Throws std::runtime_error if it cannot open the device.
	std::unique_ptr<AudioModule> CreateMiniaudioModule(const std::filesystem::path& assetRoot);

	// Opens no device, loads no file and plays nothing: no source is ever playing. It keeps the volumes and the muting of the
	// groups, which it checks like the other modules, and checks neither sources nor listeners.
	std::unique_ptr<AudioModule> CreateNullAudioModule(const std::filesystem::path& assetRoot);
}
