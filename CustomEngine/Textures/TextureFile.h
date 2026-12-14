#pragma once

#include "..\RHI\Types.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace Textures
{
	// The most bytes of texels in a texture, so that an untrusted file takes bounded memory: the 128 MiB of one resource that Direct3D
	// 12 guarantees, in which one image of RHI::c_maxTextureSize in any of the formats fits with its mips.
	constexpr uint64_t c_maxTexelBytes = uint64_t{ 1 } << 27;

	// Images of one size with their mips, the arguments of RHI::Device::CreateTextureArray. The format is R8G8B8A8Srgb, R8G8B8A8Unorm,
	// BC7Srgb, BC7Unorm or BC5Unorm.
	struct TextureData
	{
		RHI::Format format;
		uint32_t width;		// Of mip 0, like the height.
		uint32_t height;
		uint32_t sliceCount;
		uint32_t mipCount;
		std::vector<std::byte> texels;	// In the order of RHI\TextureLayout.h.
	};

	// The bytes of a texture file (format in TextureFile.cpp). Throws std::runtime_error, naming the texture, for a texture that
	// LoadTexture would reject, so that every saved texture loads.
	std::vector<std::byte> SaveTexture(const TextureData& texture);

	// Reads texture data, treating it as untrusted: what CreateTextureArray would reject is rejected here before any memory for the
	// texels is taken. Throws std::runtime_error, naming the data, for data that is not a texture of this format and version, is cut
	// short or longer, has a format other than those of TextureData, a size, slices or mips outside the limits of CreateTextureArray,
	// or more than c_maxTexelBytes of texels. The texels themselves can have any value.
	TextureData LoadTexture(std::span<const std::byte> data);

	// LoadTexture for a file, whose path the errors name ("Texture file <path>"). Also throws std::runtime_error if the file cannot be
	// read.
	TextureData LoadTextureFile(const std::filesystem::path& path);
}
