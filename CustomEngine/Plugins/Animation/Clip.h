#pragma once

#include "..\..\Animation\JsonNode.h"
#include "..\..\Json\Json.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Scene
{
	class GameObject;
}

namespace Animation
{
	class Pose;

	// No argument, a string, a float or an integer.
	using EventArgument = std::variant<std::monostate, std::string, float, int32_t>;

	struct EventKey
	{
		float time;	// Seconds into the clip.
		std::string name;
		EventArgument argument;
	};

	// Clip time that playback passes in a frame, from `from` to `to` in the direction of playback, so `to` is less than `from`
	// backwards. `to` belongs to the range, `from` only if includeFrom; a range from a time to the same time holds it only if
	// includeFrom.
	struct TimeRange
	{
		float from;
		float to;
		bool includeFrom;
	};

	// A part of a clip: keys for a target below the game object of the Animator, or events. Each kind has a name in clip data
	// (RegisterTrackKind). A track does not change once made, so that clips can be shared.
	class Track
	{
	public:
		Track(const Track&) = delete;
		Track& operator=(const Track&) = delete;
		virtual ~Track() = default;

		// The name under which RegisterTrackKind knows the function that reads tracks of this kind.
		virtual std::string_view GetKind() const = 0;

		// Seconds; the clip has to be at least this long.
		virtual float GetLastKeyTime() const = 0;

		// The path below the game object of the Animator (FindTarget) of the game object whose values it gives, which layer masks
		// (Controller.h) test, or nothing for a track that names none, which a layer with a mask does not sample.
		virtual std::optional<std::string_view> GetTarget() const { return std::nullopt; }

		// Adds the value of its target at `seconds`, from 0 to the length of the clip, to the pose with the weight (from
		// c_minWeight on, Pose.h). `root` is the game object of the Animator. Adds nothing for a target that is missing.
		virtual void Sample([[maybe_unused]] float seconds, [[maybe_unused]] float weight, [[maybe_unused]] Scene::GameObject& root,
			[[maybe_unused]] Pose& pose) const {}

		// Adds the events whose times are in the range, ordered by time and, at the same time, as in the track.
		virtual void FindEvents([[maybe_unused]] const TimeRange& range, [[maybe_unused]] std::vector<const EventKey*>& events) const {}

		// Adds its members other than "kind", which Clip::Save writes before them, always in the same order.
		virtual void Write(Json::Object& members) const = 0;

	protected:
		Track() = default;
	};

	// Reads a track of one kind from its object in clip data. Throws std::runtime_error through the node for data it cannot use.
	using ReadTrackFunction = std::unique_ptr<Track> (*)(const JsonNode& node);

	// Lets clip data have tracks of this kind ("kind": name). The kinds of Tracks.h are there from the start. Kinds are known to
	// the whole program, because a clip file has to mean the same in every world. Throws std::logic_error for a name that is
	// taken. Not thread-safe: call it before clips load.
	void RegisterTrackKind(std::string name, ReadTrackFunction read);

	// Tracks over a length of time, which an Animator plays. Its data is UTF-8 JSON text (format in Clip.cpp), which people and
	// tools write, or a skeleton clip file (SkeletonClipFile.h), which MeshConverter writes. Load treats both as untrusted.
	class Clip
	{
	public:
		// Throws std::runtime_error if the length is negative or not finite, or 0 for a looping clip.
		Clip(float length, bool looping);
		Clip(Clip&&) noexcept = default;
		Clip& operator=(Clip&&) noexcept = default;

		float GetLength() const { return m_length; }	// Seconds.
		bool IsLooping() const { return m_looping; }
		std::span<const std::unique_ptr<Track>> GetTracks() const { return m_tracks; }

		// Throws std::runtime_error if the track has a key after the length of the clip.
		void AddTrack(std::unique_ptr<Track> track);

		// The same clip gives the same text.
		std::vector<std::byte> Save() const;

		// Throws std::runtime_error, naming where in the data, for data that is not JSON (Json::Parse), is not a clip of this format
		// and version, lacks a member or has one of another kind, names a track kind that is not registered, or has a track that
		// its kind rejects or with a key after the length; for a skeleton clip file, for data that LoadSkeletonClip rejects.
		static Clip Load(std::span<const std::byte> data);

		// Load from a file, whose path the errors of the data name. Also throws std::runtime_error if the file cannot be read or has
		// more bytes than both kinds of data can have.
		static Clip LoadFile(const std::filesystem::path& path);

	private:
		static Clip Load(std::span<const std::byte> data, std::string_view source);

		float m_length;
		bool m_looping;
		std::vector<std::unique_ptr<Track>> m_tracks;
	};
}
