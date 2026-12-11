#pragma once

#include "..\Json\Json.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Animation
{
	// An object of JSON data and where it is in the data, like tracks[2].events[1] of a clip, which errors name. Readers of
	// clips, sprite sheets and particle effects read members through it. Every error is a std::runtime_error.
	class JsonNode
	{
	public:
		// `source` names the data in errors and has to outlive the node. Throws if the value is not an object.
		JsonNode(const Json::Value& value, std::string_view source, std::string path);

		[[noreturn]] void Fail(std::string_view message) const;

		// The value of the member with this name. Throws if there is none.
		const Json::Value& Get(std::string_view name) const;
		// nullptr if there is no member with this name.
		const Json::Value* Find(std::string_view name) const { return m_value.Find(name); }
		const Json::Array& GetArray(std::string_view name) const;
		const std::string& GetString(std::string_view name) const;
		bool GetBool(std::string_view name) const;
		// A number that a float holds, so a finite one (Json::Value::AsNumber).
		float GetFloat(std::string_view name) const;
		// The element of the array member, which has to be an object.
		JsonNode Element(std::string_view arrayName, size_t index) const;
		// The member, which has to be an object.
		JsonNode Child(std::string_view name) const;

	private:
		const Json::Value& m_value;
		std::string_view m_source;
		std::string m_path;
	};

	// The bytes of a file of at most maxBytes. `kind` names the file in errors, like "clip", and `reader` what allows that many.
	// Throws std::runtime_error if the file cannot be read or has more bytes.
	std::vector<std::byte> ReadLimitedFile(const std::filesystem::path& path, std::string_view kind, uint64_t maxBytes,
		std::string_view reader);

	// The bytes of a JSON file, like a sprite sheet. `kind` names the file in errors. Throws std::runtime_error if the file cannot
	// be read or has more bytes than Json::c_maxTextBytes.
	std::vector<std::byte> ReadJsonFile(const std::filesystem::path& path, std::string_view kind);
}
