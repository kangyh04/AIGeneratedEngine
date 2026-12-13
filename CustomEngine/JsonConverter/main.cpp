// Converts a JSON text into binary data (Json::WriteBinary), which Json::Parse reads too, for the incremental build of
// Json\JsonConversion.props.
// Errors are printed as "file(line,column) : error : message", or without the place for other errors than those of the text, so
// that MSBuild lists them and stops the build.
// Usage: JsonConverter <JSON file> <output file>

#include "..\Json\Json.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>

namespace
{
	constexpr int c_argumentCount = 3;

	std::string Utf8(const std::filesystem::path& path)
	{
		const std::u8string text = path.u8string();
		return std::string(text.begin(), text.end());
	}

	std::string ReadFile(const std::filesystem::path& path)
	{
		const uintmax_t size = std::filesystem::file_size(path);
		if (size > Json::c_maxTextBytes)
		{
			throw std::runtime_error(std::format("The JSON file is {} bytes, more than {}.", size, Json::c_maxTextBytes));
		}
		std::string text(static_cast<size_t>(size), '\0');
		std::ifstream file(path, std::ios::binary);
		file.read(text.data(), static_cast<std::streamsize>(text.size()));
		if (!file)
		{
			throw std::runtime_error("Cannot read the JSON file.");
		}
		return text;
	}

	// Writes next to the target and renames, so that a failed write leaves no file that the build takes as up to date.
	void WriteFile(const std::filesystem::path& target, const std::string& data)
	{
		std::filesystem::create_directories(target.parent_path());
		std::filesystem::path temporary = target;
		temporary += ".tmp";
		{
			std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
			file.write(data.data(), static_cast<std::streamsize>(data.size()));
			file.close();
			if (!file)
			{
				throw std::runtime_error(std::format("Cannot write the file {}.", Utf8(temporary)));
			}
		}
		std::filesystem::rename(temporary, target);
	}
}

int wmain(int argumentCount, wchar_t* arguments[])
{
	if (argumentCount != c_argumentCount)
	{
		std::printf("JsonConverter : error : usage: JsonConverter <JSON file> <output file>\n");
		return 1;
	}
	const std::filesystem::path source = arguments[1];
	try
	{
		const std::string text = ReadFile(source);
		const std::string data = Json::WriteBinary(Json::Parse(text, Utf8(source.filename())));
		WriteFile(std::filesystem::absolute(arguments[2]), data);
		std::printf("%s : %zu bytes of JSON text, %zu bytes of binary data\n", Utf8(source).c_str(), text.size(), data.size());
	}
	catch (const Json::TextError& error)
	{
		std::printf("%s(%zu,%zu) : error : %s\n", Utf8(source).c_str(), error.line, error.column, error.what());
		return 1;
	}
	catch (const std::exception& exception)
	{
		std::printf("%s : error : %s\n", Utf8(source).c_str(), exception.what());
		return 1;
	}
	return 0;
}
