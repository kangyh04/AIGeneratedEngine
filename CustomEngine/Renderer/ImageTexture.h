#pragma once

#include "RHI\Device.h"
#include "Sprites\Png.h"

#include <filesystem>
#include <memory>
#include <string>

namespace CustomEngine
{
	// The image of a sprite sheet or of a particle effect, which shaders read as Texture2DArray.
	struct ImageTexture
	{
		std::unique_ptr<RHI::SampledTexture> texture;
		uint32_t width;			// Of a slice.
		uint32_t height;
		uint32_t sliceCount;
		bool frameInSlice;		// Whether each slice is a frame (Textures\TextureConversion.props); if not, the only slice has all frames.
	};

	// Loads the asset at the path: a .texture file, whose slices are its frames, or else a PNG file, without mips. Throws
	// std::runtime_error, naming the file, for one that cannot be loaded and for a texture file that does not hold colors.
	ImageTexture LoadImageTexture(RHI::Device& device, const std::filesystem::path& assetRoot, const std::string& path);

	// One slice without mips of the image, R8G8B8A8 sRGB with premultiplied alpha. Throws as RHI::Device::CreateTextureArray.
	ImageTexture CreateImageTexture(RHI::Device& device, const Sprites::Image& image, const char* name);
}
