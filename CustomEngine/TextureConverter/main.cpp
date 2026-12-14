// Converts a PNG file of colors below the source asset root into a texture file with mips at the same asset path with the extension
// .texture below the output asset root (ImageConverter.h), for the incremental build of Textures\TextureConversion.props.
// Errors are printed as "file : error : message" so that MSBuild lists them and stops the build.
// Usage: TextureConverter <source asset root> <PNG file> <output asset root> <grid> <sprite sheet file>
// The grid or the sprite sheet file is "" where the image has none.

#include "ImageConverter.h"

#include "..\Scene\AssetPath.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cstdio>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
	constexpr int c_argumentCount = 6;

	std::string Utf8(const std::filesystem::path& path)
	{
		const std::u8string text = path.u8string();
		return std::string(text.begin(), text.end());
	}

	// The asset path of the file below the root, with '/' between names.
	std::string AssetPathBelow(const std::filesystem::path& root, const std::filesystem::path& file)
	{
		const std::filesystem::path relative = file.lexically_normal().lexically_relative(root.lexically_normal());
		if (relative.empty() || *relative.begin() == "..")
		{
			throw std::runtime_error(std::format("It is not below the asset root {}.", Utf8(root)));
		}
		const std::u8string text = relative.generic_u8string();
		return std::string(text.begin(), text.end());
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
		std::printf("TextureConverter : error : usage: TextureConverter <source asset root> <PNG file> <output asset root> <grid> "
			"<sprite sheet file>\n");
		return 1;
	}

	// WIC, which reads the image, needs COM on the thread.
	if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
	{
		std::printf("TextureConverter : error : COM does not initialize.\n");
		return 1;
	}
	int result = 0;
	const std::filesystem::path imageArgument = arguments[2];
	try
	{
		const std::filesystem::path sourceRoot = std::filesystem::absolute(arguments[1]);
		const std::string imageAssetPath = AssetPathBelow(sourceRoot, std::filesystem::absolute(imageArgument));
		const Textures::TextureData texture = TextureConverter::ConvertImage(sourceRoot, imageAssetPath, Utf8(arguments[4]), arguments[5]);
		WriteFile(Scene::AssetFilePath(std::filesystem::absolute(arguments[3]), TextureConverter::TextureAssetPath(imageAssetPath)),
			Textures::SaveTexture(texture));
		std::printf("%s : %u slices of %u x %u texels with %u mips, %zu bytes\n", Utf8(imageArgument).c_str(), texture.sliceCount,
			texture.width, texture.height, texture.mipCount, texture.texels.size());
	}
	catch (const std::exception& exception)
	{
		// MSBuild takes one line as one error.
		std::string message = exception.what();
		std::ranges::replace(message, '\n', ' ');
		std::printf("%s : error : %s\n", Utf8(imageArgument).c_str(), message.c_str());
		result = 1;
	}
	CoUninitialize();
	return result;
}
