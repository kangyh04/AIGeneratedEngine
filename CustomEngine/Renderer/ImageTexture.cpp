#include "pch.h"
#include "ImageTexture.h"

#include "..\Scene\AssetPath.h"
#include "..\Textures\TextureFile.h"

namespace CustomEngine
{
	namespace
	{
		constexpr std::string_view c_textureExtension = ".texture";
	}

	ImageTexture LoadImageTexture(RHI::Device& device, const std::filesystem::path& assetRoot, const std::string& path)
	{
		const std::filesystem::path file = Scene::AssetFilePath(assetRoot, path);
		if (!path.ends_with(c_textureExtension))
		{
			return CreateImageTexture(device, Sprites::LoadPngFile(file, RHI::c_maxTextureSize, Sprites::PngAlpha::Premultiplied), path.c_str());
		}
		const Textures::TextureData data = Textures::LoadTextureFile(file);
		if (data.format != RHI::Format::BC7Srgb && data.format != RHI::Format::R8G8B8A8Srgb)
		{
			throw std::runtime_error(std::format("The texture {} of a sprite sheet or a particle effect does not hold colors.", path));
		}
		return { device.CreateTextureArray(data.width, data.height, data.sliceCount, data.mipCount, data.format, data.texels, path.c_str()),
			data.width, data.height, data.sliceCount, true };
	}

	ImageTexture CreateImageTexture(RHI::Device& device, const Sprites::Image& image, const char* name)
	{
		return { device.CreateTextureArray(image.width, image.height, 1, 1, RHI::Format::R8G8B8A8Srgb, image.pixels, name), image.width,
			image.height, 1, false };
	}
}
