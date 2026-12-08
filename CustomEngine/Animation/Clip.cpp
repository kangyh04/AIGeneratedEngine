#include "Clip.h"

#include "SkeletonClipFile.h"
#include "Tracks.h"

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cstdint>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

// The data is a JSON object (Json.h):
//   "format": "CustomEngine.AnimationClip", "version": 1
//   "length": seconds, a number from 0, more than 0 for a looping clip
//   "loop": a bool
//   "tracks": an array of objects, each with "kind", the name of a registered track kind (RegisterTrackKind), and the members of
//     that kind (Tracks.h for "transform", "property" and "event")
// No key of a track is after the length. Members of other names are ignored. Save writes the members in this order.
// Data that starts like a skeleton clip file (SkeletonClipFile.cpp), which JSON text never does, is read as one instead: a clip of
// the same length and looping with a skeleton track of the target "" for each curve, in their order. Save writes it as JSON.

namespace Animation
{
	namespace
	{
		constexpr std::string_view c_format = "CustomEngine.AnimationClip";
		constexpr uint32_t c_version = 1;

		// Names data that does not come from a file in errors.
		constexpr std::string_view c_dataSource = "Clip data";

		std::map<std::string, ReadTrackFunction, std::less<>>& TrackKinds()
		{
			static std::map<std::string, ReadTrackFunction, std::less<>> kinds = {
				{ std::string(EventTrack::c_kind), &EventTrack::Read },
				{ std::string(PropertyTrack::c_kind), &PropertyTrack::Read },
				{ std::string(SkeletonTrack::c_kind), &SkeletonTrack::Read },
				{ std::string(TransformTrack::c_kind), &TransformTrack::Read },
			};
			return kinds;
		}

		std::optional<std::string> CheckLength(float length, bool looping)
		{
			if (!(length >= 0.0f && length <= FLT_MAX))
			{
				return std::format("the length {} s is not a finite time from 0", length);
			}
			if (looping && length == 0.0f)
			{
				return "a looping clip has the length 0";
			}
			return std::nullopt;
		}

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}

		// The values of a curve of skeleton clip data, which LoadSkeletonClip checked to be as many as they have to be.
		template <typename T>
		std::vector<T> ToValues(const std::vector<float>& floats)
		{
			constexpr size_t c_floats = sizeof(T) / sizeof(float);
			std::vector<T> values(floats.size() / c_floats);
			for (size_t i = 0; i < values.size(); i++)
			{
				if constexpr (std::is_same_v<T, Math::Quaternion>)
				{
					values[i] = { floats[c_floats * i], floats[c_floats * i + 1], floats[c_floats * i + 2], floats[c_floats * i + 3] };
				}
				else
				{
					values[i] = { floats[c_floats * i], floats[c_floats * i + 1], floats[c_floats * i + 2] };
				}
			}
			return values;
		}

		Clip ToClip(SkeletonClipData data)
		{
			Clip clip(data.length, data.looping);
			for (SkeletonCurve& curve : data.curves)
			{
				AnyCurve values = curve.channel == TransformChannel::Rotation ?
					AnyCurve(Curve<Math::Quaternion>(curve.interpolation, std::move(curve.times), ToValues<Math::Quaternion>(curve.values))) :
					AnyCurve(Curve<Math::Vector3>(curve.interpolation, std::move(curve.times), ToValues<Math::Vector3>(curve.values)));
				clip.AddTrack(std::make_unique<SkeletonTrack>(std::string(), std::move(curve.joint), curve.channel, std::move(values)));
			}
			return clip;
		}

		// The bytes of a file of at most maxBytes; `kind` names the file and `reader` what allows that many in the error.
		std::vector<std::byte> ReadLimitedFile(const std::filesystem::path& path, std::string_view kind, uint64_t maxBytes, std::string_view reader)
		{
			// Each step does nothing on a stream that failed before, so one check at the end covers them all.
			std::ifstream file(path, std::ios::binary | std::ios::ate);
			const std::streamoff size = file.tellg();
			if (size > static_cast<std::streamoff>(maxBytes))
			{
				throw std::runtime_error(std::format("Cannot read the {} file {}: it has {} bytes, more than the {} that {} allows.", kind,
					Utf8(path), size, maxBytes, reader));
			}
			std::vector<std::byte> data(size > 0 ? static_cast<size_t>(size) : 0);
			file.seekg(0);
			file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
			if (!file)
			{
				throw std::runtime_error(std::format("Cannot read the {} file {}.", kind, Utf8(path)));
			}
			return data;
		}
	}

	JsonNode::JsonNode(const Json::Value& value, std::string_view source, std::string path) :
		m_value(value),
		m_source(source),
		m_path(std::move(path))
	{
		if (m_value.AsObject() == nullptr)
		{
			Fail("it is not an object");
		}
	}

	void JsonNode::Fail(std::string_view message) const
	{
		throw std::runtime_error(std::format("{}, {}: {}.", m_source, m_path, message));
	}

	const Json::Value& JsonNode::Get(std::string_view name) const
	{
		const Json::Value* const value = m_value.Find(name);
		if (value == nullptr)
		{
			Fail(std::format("\"{}\" is missing", name));
		}
		return *value;
	}

	const Json::Array& JsonNode::GetArray(std::string_view name) const
	{
		const Json::Array* const array = Get(name).AsArray();
		if (array == nullptr)
		{
			Fail(std::format("\"{}\" is not an array", name));
		}
		return *array;
	}

	const std::string& JsonNode::GetString(std::string_view name) const
	{
		const std::string* const text = Get(name).AsString();
		if (text == nullptr)
		{
			Fail(std::format("\"{}\" is not a string", name));
		}
		return *text;
	}

	bool JsonNode::GetBool(std::string_view name) const
	{
		const bool* const boolean = Get(name).AsBool();
		if (boolean == nullptr)
		{
			Fail(std::format("\"{}\" is not a bool", name));
		}
		return *boolean;
	}

	float JsonNode::GetFloat(std::string_view name) const
	{
		const std::optional<float> number = Get(name).AsNumber<float>();
		if (!number)
		{
			Fail(std::format("\"{}\" is not a number that a float holds", name));
		}
		return *number;
	}

	JsonNode JsonNode::Element(std::string_view arrayName, size_t index) const
	{
		return JsonNode(GetArray(arrayName).at(index), m_source, std::format("{}.{}[{}]", m_path, arrayName, index));
	}

	JsonNode JsonNode::Child(std::string_view name) const
	{
		return JsonNode(Get(name), m_source, std::format("{}.{}", m_path, name));
	}

	void RegisterTrackKind(std::string name, ReadTrackFunction read)
	{
		assert(read != nullptr && "the function is null");
		if (!TrackKinds().try_emplace(name, read).second)
		{
			throw std::logic_error(std::format("The track kind \"{}\" is registered already.", name));
		}
	}

	Clip::Clip(float length, bool looping) :
		m_length(length),
		m_looping(looping)
	{
		if (const std::optional<std::string> error = CheckLength(length, looping))
		{
			throw std::runtime_error(std::format("Cannot make the clip: {}.", *error));
		}
	}

	void Clip::AddTrack(std::unique_ptr<Track> track)
	{
		assert(track != nullptr && "the track is null");
		if (track->GetLastKeyTime() > m_length)
		{
			throw std::runtime_error(std::format("Cannot add the {} track to the clip: it has a key at {} s, after the end of the clip at {} s.",
				track->GetKind(), track->GetLastKeyTime(), m_length));
		}
		m_tracks.push_back(std::move(track));
	}

	std::vector<std::byte> Clip::Save() const
	{
		Json::Array tracks;
		for (const std::unique_ptr<Track>& track : m_tracks)
		{
			Json::Object members;
			members.push_back({ "kind", std::string(track->GetKind()) });
			track->Write(members);
			tracks.push_back(std::move(members));
		}

		Json::Object file;
		file.push_back({ "format", std::string(c_format) });
		file.push_back({ "version", c_version });
		file.push_back({ "length", m_length });
		file.push_back({ "loop", m_looping });
		file.push_back({ "tracks", std::move(tracks) });
		const std::string text = Json::Write(file);
		const std::span<const std::byte> bytes = std::as_bytes(std::span(text));
		return std::vector<std::byte>(bytes.begin(), bytes.end());
	}

	Clip Clip::Load(std::span<const std::byte> data)
	{
		return Load(data, c_dataSource);
	}

	Clip Clip::Load(std::span<const std::byte> data, std::string_view source)
	{
		if (IsSkeletonClip(data))
		{
			return ToClip(LoadSkeletonClip(data, source));
		}
		const Json::Value root = Json::Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()), source);
		const JsonNode file(root, source, "the root");
		if (file.GetString("format") != c_format)
		{
			file.Fail(std::format("the format is not \"{}\"", c_format));
		}
		const std::optional<uint32_t> version = file.Get("version").AsNumber<uint32_t>();
		if (version != c_version)
		{
			file.Fail(version ? std::format("the version is {} instead of {}", *version, c_version) : std::format("the version is not {}", c_version));
		}
		const float length = file.GetFloat("length");
		const bool looping = file.GetBool("loop");
		if (const std::optional<std::string> error = CheckLength(length, looping))
		{
			file.Fail(*error);
		}

		Clip clip(length, looping);
		const Json::Array& tracks = file.GetArray("tracks");
		for (size_t i = 0; i < tracks.size(); i++)
		{
			const JsonNode node(tracks[i], source, std::format("tracks[{}]", i));
			const std::string& kind = node.GetString("kind");
			const auto found = TrackKinds().find(kind);
			if (found == TrackKinds().end())
			{
				node.Fail(std::format("there is no track kind \"{}\"", kind));
			}
			std::unique_ptr<Track> track = found->second(node);
			assert(track != nullptr && "a function that reads a track returned null");
			if (track->GetLastKeyTime() > length)
			{
				node.Fail(std::format("a key is at {} s, after the end of the clip at {} s", track->GetLastKeyTime(), length));
			}
			clip.AddTrack(std::move(track));
		}
		return clip;
	}

	Clip Clip::LoadFile(const std::filesystem::path& path)
	{
		// Json::Parse rejects JSON text above its own limit.
		const uint64_t maxBytes = std::max<uint64_t>(Json::c_maxTextBytes, c_maxSkeletonClipBytes);
		return Load(ReadLimitedFile(path, "clip", maxBytes, "clip reading"), std::format("Clip file {}", Utf8(path)));
	}

	std::vector<std::byte> ReadJsonFile(const std::filesystem::path& path, std::string_view kind)
	{
		return ReadLimitedFile(path, kind, Json::c_maxTextBytes, "JSON reading");
	}
}
