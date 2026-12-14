#pragma once

#include "..\RHI\TextureLayout.h"
#include "..\Textures\TextureFile.h"

#include "..\..\ThirdParty\bc7enc\bc7decomp.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

// Reads texels of textures on the CPU, for tests to compare with images and with what the GPU reads.
namespace TextureTests
{
	// Red, green, blue and alpha from 0 to 1 as the format stores them, without decoding sRGB.
	using Texel = std::array<double, 4>;

	constexpr double c_maxByte = 255.0;

	// A value of a BC4 block, from its definition (https://learn.microsoft.com/en-us/windows/win32/direct3d10/
	// d3d10-graphics-programming-guide-resources-block-compression, "BC4").
	inline double DecodeBc4(const std::byte* block, uint32_t texel)
	{
		constexpr int c_indexBits = 3;
		constexpr int c_endBytes = 2;
		const double first = static_cast<double>(block[0]);
		const double second = static_cast<double>(block[1]);
		uint64_t bits = 0;
		for (int i = 0; i < 6; i++)
		{
			bits |= uint64_t{ static_cast<uint8_t>(block[c_endBytes + i]) } << (8 * i);
		}
		const int index = static_cast<int>(bits >> (c_indexBits * texel)) & 7;
		if (index < 2)
		{
			return (index == 0 ? first : second) / c_maxByte;
		}
		if (first > second)
		{
			return ((8 - index) * first + (index - 1) * second) / 7.0 / c_maxByte;
		}
		if (index < 6)
		{
			return ((6 - index) * first + (index - 1) * second) / 5.0 / c_maxByte;
		}
		return index == 6 ? 0.0 : 1.0;
	}

	// The texels of a mip of a slice, rows from the top.
	inline std::vector<Texel> DecodeMip(const Textures::TextureData& texture, uint32_t slice, uint32_t mip)
	{
		const uint32_t width = RHI::MipSize(texture.width, mip);
		const uint32_t height = RHI::MipSize(texture.height, mip);
		const RHI::TexelBlock block = RHI::GetTexelBlock(texture.format);
		const uint32_t blocksPerRow = (width + block.size - 1) / block.size;
		const std::byte* const data = texture.texels.data() +
			RHI::TextureBytes(texture.format, texture.width, texture.height, 1, texture.mipCount) * slice +
			RHI::TextureBytes(texture.format, texture.width, texture.height, 1, mip);

		std::vector<Texel> texels(size_t{ width } * height);
		for (uint32_t y = 0; y < height; y++)
		{
			for (uint32_t x = 0; x < width; x++)
			{
				const std::byte* const at = data + size_t{ block.bytes } * (size_t{ y / block.size } * blocksPerRow + x / block.size);
				const uint32_t inBlock = y % block.size * block.size + x % block.size;
				Texel& texel = texels[size_t{ y } * width + x];
				switch (texture.format)
				{
				case RHI::Format::R8G8B8A8Srgb:
				case RHI::Format::R8G8B8A8Unorm:
					for (size_t channel = 0; channel < texel.size(); channel++)
					{
						texel[channel] = static_cast<double>(at[channel]) / c_maxByte;
					}
					break;
				case RHI::Format::BC7Srgb:
				case RHI::Format::BC7Unorm:
				{
					std::array<bc7decomp::color_rgba, 16> pixels;
					if (!bc7decomp::unpack_bc7(at, pixels.data()))
					{
						throw std::runtime_error("A BC7 block is not valid.");
					}
					const bc7decomp::color_rgba& pixel = pixels[inBlock];
					texel = { pixel.r / c_maxByte, pixel.g / c_maxByte, pixel.b / c_maxByte, pixel.a / c_maxByte };
					break;
				}
				case RHI::Format::BC5Unorm:
					texel = { DecodeBc4(at, inBlock), DecodeBc4(at + block.bytes / 2, inBlock), 0.0, 1.0 };
					break;
				default:
					throw std::invalid_argument("Not a format of a texture file.");
				}
			}
		}
		return texels;
	}
}
