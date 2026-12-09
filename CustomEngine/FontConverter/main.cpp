// Converts a TrueType or OpenType font into a font file (Fonts\FontFile.h) with the glyphs of FontConverter::EngineCodepoints for
// the incremental build of Fonts\FontConversion.props.
// Errors are printed as "file : error : message" so that MSBuild lists them and stops the build. On success it prints the glyphs,
// the kerning pairs and the size of the atlas.
// Usage: FontConverter <font file> <.font file>

#include "FontConversion.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>

namespace
{
	constexpr int c_argumentCount = 3;

	// The fonts of the repository are a few megabytes; this only stops a wrong path from filling the memory.
	constexpr uintmax_t c_maxSourceBytes = uintmax_t{ 64 } << 20;

	std::string Utf8(const std::filesystem::path& path)
	{
		const std::u8string text = path.u8string();
		return std::string(text.begin(), text.end());
	}

	std::vector<std::byte> ReadFile(const std::filesystem::path& path)
	{
		const uintmax_t size = std::filesystem::file_size(path);
		if (size > c_maxSourceBytes)
		{
			throw std::runtime_error(std::format("The font is {} bytes, more than {}.", size, c_maxSourceBytes));
		}
		std::vector<std::byte> data(static_cast<size_t>(size));
		std::ifstream file(path, std::ios::binary);
		file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			throw std::runtime_error("Cannot read the font.");
		}
		return data;
	}

	// Writes next to the target and renames, so that a failed write leaves no file that the build takes as up to date.
	void WriteFile(const std::filesystem::path& target, const std::vector<std::byte>& data)
	{
		std::filesystem::create_directories(target.parent_path());
		std::filesystem::path temporary = target;
		temporary += ".tmp";
		{
			std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
			file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
			file.close();
			if (!file)
			{
				throw std::runtime_error(std::format("Cannot write the font file {}.", Utf8(temporary)));
			}
		}
		std::filesystem::rename(temporary, target);
	}
}

int wmain(int argumentCount, wchar_t* arguments[])
{
	if (argumentCount != c_argumentCount)
	{
		std::printf("FontConverter : error : usage: FontConverter <font file> <.font file>\n");
		return 1;
	}
	const std::filesystem::path source = arguments[1];
	try
	{
		const Fonts::FontData font = FontConverter::ConvertFont(ReadFile(source), FontConverter::EngineCodepoints());
		WriteFile(std::filesystem::absolute(arguments[2]), Fonts::SaveFont(font));
		std::printf("%s : %zu glyphs, %zu kerning pairs, atlas %u x %u\n", Utf8(source).c_str(), font.glyphs.size(), font.kerning.size(),
			font.atlasWidth, font.atlasHeight);
	}
	catch (const std::exception& exception)
	{
		// MSBuild takes one line as one error.
		std::string message = exception.what();
		std::ranges::replace(message, '\n', ' ');
		std::printf("%s : error : %s\n", Utf8(source).c_str(), message.c_str());
		return 1;
	}
	return 0;
}
