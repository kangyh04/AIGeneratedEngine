#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace Sprites
{
	// What DecodePng does with the red, green and blue of each pixel; alpha stays as it is.
	enum class PngAlpha
	{
		Premultiplied,	// Decoded from sRGB to linear, multiplied by alpha and encoded to sRGB again, for an R8G8B8A8Srgb texture that blends.
		Straight,		// As the file has them, for opaque colors and for data such as normals.
	};

	// RGBA8 with the color as PngAlpha says. Rows from the top without padding.
	struct Image
	{
		uint32_t width;
		uint32_t height;
		std::vector<std::byte> pixels;
	};

	// Decodes PNG data with WIC, treating it as untrusted. Throws std::runtime_error, naming the data and the reason, for data that
	// does not start with the PNG signature, is cut short, has a chunk that fails its CRC or anything after the IEND chunk, that
	// WIC cannot decode, or whose width or height is 0 or more than maxSize. COM has to be initialized on the thread.
	// shortcut: WIC decodes image data that is broken but has right CRCs (no zlib stream, a wrong Adler-32, missing rows) to clear
	// pixels without an error; check the zlib stream here if images come from tools that can write such data.
	Image DecodePng(std::span<const std::byte> data, uint32_t maxSize, PngAlpha alpha);

	// DecodePng for the file, whose path the errors name. Also throws std::runtime_error if the file cannot be read.
	Image LoadPngFile(const std::filesystem::path& path, uint32_t maxSize, PngAlpha alpha);

	// PNG data of the red, green and blue of the image, 8 bits each, without alpha, encoded with WIC. Throws std::runtime_error if
	// WIC fails or cannot write that pixel format, and std::invalid_argument for an image whose pixels are not width * height * 4
	// bytes. COM has to be initialized on the thread.
	std::vector<std::byte> EncodeOpaquePng(const Image& image);
}
