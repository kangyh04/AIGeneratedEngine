#pragma once

#include "Types.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <stdexcept>

namespace RHI
{
	// The bytes that the Create functions of textures take: for each slice or cube face mip after mip from mip 0, each mip rows from
	// the top without padding. Mip m has max(1, size >> m) texels along a side.

	// What a format stores at once: one texel, or a block of 4 x 4 for the BC formats, whose mips with another number of texels
	// along a side have whole blocks, of which the texels past the edge are not read.
	struct TexelBlock
	{
		uint32_t size;	// Texels along a side.
		uint32_t bytes;
	};

	constexpr TexelBlock GetTexelBlock(Format format)
	{
		switch (format)
		{
		case Format::R8Unorm:
			return { 1, 1 };
		case Format::R8G8B8A8Unorm:
		case Format::R8G8B8A8Srgb:
		case Format::R16G16Float:
			return { 1, 4 };
		case Format::R16G16B16A16Float:
			return { 1, 8 };
		case Format::BC7Unorm:
		case Format::BC7Srgb:
		case Format::BC5Unorm:
			return { 4, 16 };
		default:
			throw std::invalid_argument("A texture must be R8G8B8A8Srgb, R8G8B8A8Unorm, R8Unorm, R16G16B16A16Float, R16G16Float, BC7Srgb, "
				"BC7Unorm or BC5Unorm.");
		}
	}

	constexpr uint32_t MipSize(uint32_t size, uint32_t mip)
	{
		return std::max(size >> mip, 1u);
	}

	// The mips down to 1 x 1.
	constexpr uint32_t FullMipCount(uint32_t width, uint32_t height)
	{
		return static_cast<uint32_t>(std::bit_width(std::max(width, height)));
	}

	constexpr uint64_t MipBytes(Format format, uint32_t width, uint32_t height, uint32_t mip)
	{
		const TexelBlock block = GetTexelBlock(format);
		const auto blocks = [&](uint32_t size) { return uint64_t{ (MipSize(size, mip) + block.size - 1) / block.size }; };
		return blocks(width) * blocks(height) * block.bytes;
	}

	constexpr uint64_t TextureBytes(Format format, uint32_t width, uint32_t height, uint32_t sliceCount, uint32_t mipCount)
	{
		uint64_t bytes = 0;
		for (uint32_t mip = 0; mip < mipCount; mip++)
		{
			bytes += MipBytes(format, width, height, mip);
		}
		return bytes * sliceCount;
	}
}
