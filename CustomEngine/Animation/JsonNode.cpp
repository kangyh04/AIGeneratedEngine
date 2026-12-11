#include "JsonNode.h"

#include <format>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <utility>

namespace Animation
{
	namespace
	{
		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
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

	std::vector<std::byte> ReadLimitedFile(const std::filesystem::path& path, std::string_view kind, uint64_t maxBytes,
		std::string_view reader)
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

	std::vector<std::byte> ReadJsonFile(const std::filesystem::path& path, std::string_view kind)
	{
		return ReadLimitedFile(path, kind, Json::c_maxTextBytes, "JSON reading");
	}
}
