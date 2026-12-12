#pragma once

#include "Png.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Sprites
{
	// An opaque RGBA8 image `width` pixels wide, and as high as keeps the shape of the B8G8R8A8 pixels, at least 1, from rows from
	// the top without padding: each pixel the mean of the box of source pixels under it, of the stored values, which sRGB pixels
	// average as they are. Throws std::invalid_argument for a size of 0 or pixels of another size than width * height * 4 bytes.
	inline Image ShrinkBgra(uint32_t sourceWidth, uint32_t sourceHeight, std::span<const std::byte> bgra, uint32_t width)
	{
		constexpr uint32_t c_bytesPerPixel = 4;
		constexpr uint32_t c_opaque = 255;
		if (sourceWidth == 0 || sourceHeight == 0 || width == 0 || bgra.size() != size_t{ sourceWidth } * sourceHeight * c_bytesPerPixel)
		{
			throw std::invalid_argument(std::format("Cannot shrink {} bytes of {} x {} pixels to the width {}.", bgra.size(), sourceWidth,
				sourceHeight, width));
		}
		const uint32_t height = std::max<uint32_t>(1, static_cast<uint32_t>((uint64_t{ sourceHeight } * width + sourceWidth / 2) / sourceWidth));
		Image image = { width, height, std::vector<std::byte>(size_t{ width } * height * c_bytesPerPixel) };
		// The box of the target pixel i is from i * source / target up to (i + 1) * source / target, and at least one pixel wide when
		// the target is larger than the source.
		const auto box = [](uint32_t i, uint32_t source, uint32_t target)
			{
				const uint32_t first = static_cast<uint32_t>(uint64_t{ i } * source / target);
				return std::pair(first, std::max(first + 1, static_cast<uint32_t>(uint64_t{ i + 1 } * source / target)));
			};
		for (uint32_t y = 0; y < height; y++)
		{
			const auto [top, bottom] = box(y, sourceHeight, height);
			for (uint32_t x = 0; x < width; x++)
			{
				const auto [left, right] = box(x, sourceWidth, width);
				uint64_t blue = 0;
				uint64_t green = 0;
				uint64_t red = 0;
				for (uint32_t row = top; row < bottom; row++)
				{
					for (uint32_t column = left; column < right; column++)
					{
						const size_t pixel = (size_t{ row } * sourceWidth + column) * c_bytesPerPixel;
						blue += static_cast<uint64_t>(bgra[pixel]);
						green += static_cast<uint64_t>(bgra[pixel + 1]);
						red += static_cast<uint64_t>(bgra[pixel + 2]);
					}
				}
				const uint64_t count = uint64_t{ bottom - top } * (right - left);
				const size_t target = (size_t{ y } * width + x) * c_bytesPerPixel;
				image.pixels[target] = static_cast<std::byte>((red + count / 2) / count);
				image.pixels[target + 1] = static_cast<std::byte>((green + count / 2) / count);
				image.pixels[target + 2] = static_cast<std::byte>((blue + count / 2) / count);
				image.pixels[target + 3] = static_cast<std::byte>(c_opaque);
			}
		}
		return image;
	}
}
