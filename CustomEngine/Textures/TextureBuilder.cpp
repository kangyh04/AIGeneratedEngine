#include "TextureBuilder.h"

#include "..\..\ThirdParty\bc7enc\bc7enc.h"
#include "..\Math\Vector.h"
#include "..\RHI\TextureLayout.h"
#include "..\Sprites\Srgb.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace Textures
{
	namespace
	{
		constexpr size_t c_channels = 4;	// Red, green, blue and alpha of a pixel of Sprites::Image, a byte each.
		constexpr size_t c_colorChannels = 3;
		constexpr float c_maxByte = 255.0f;
		constexpr std::byte c_opaque{ 255 };

		constexpr uint32_t c_blockSize = RHI::GetTexelBlock(RHI::Format::BC7Srgb).size;
		constexpr uint32_t c_blockTexels = c_blockSize * c_blockSize;
		constexpr uint32_t c_blockBytes = RHI::GetTexelBlock(RHI::Format::BC7Srgb).bytes;
		static_assert(c_blockBytes == BC7ENC_BLOCK_SIZE);

		// A mip as the numbers that are averaged: linear color and alpha, data, or the vector of a normal.
		struct Values
		{
			uint32_t width;
			uint32_t height;
			std::vector<Math::Vector4> texels;
		};

		float ToFloat(std::byte value)
		{
			return static_cast<float>(value) / c_maxByte;
		}

		std::byte ToByte(double value)
		{
			return static_cast<std::byte>(std::lround(std::clamp(value, 0.0, 1.0) * c_maxByte));
		}

		// A vector shorter than a step of a byte has no direction but that of its rounding.
		Math::Vector3 ToUnit(const Math::Vector3& vector)
		{
			constexpr float c_minLength = 2.0f / c_maxByte;
			const float length = Math::Length(vector);
			return length > c_minLength ? vector / length : Math::Vector3{ 0.0f, 0.0f, 1.0f };
		}

		Values ToValues(const Sprites::Image& image, TextureUse use)
		{
			static const std::array<float, 256> c_linear = []
			{
				std::array<float, 256> table;
				for (size_t i = 0; i < table.size(); i++)
				{
					table[i] = static_cast<float>(Sprites::DecodeSrgb(i / double{ c_maxByte }));
				}
				return table;
			}();

			Values values = { image.width, image.height, std::vector<Math::Vector4>(image.pixels.size() / c_channels) };
			for (size_t i = 0; i < values.texels.size(); i++)
			{
				const std::byte* const pixel = image.pixels.data() + i * c_channels;
				switch (use)
				{
				case TextureUse::Color:
					values.texels[i] = { c_linear[static_cast<size_t>(pixel[0])], c_linear[static_cast<size_t>(pixel[1])],
						c_linear[static_cast<size_t>(pixel[2])], ToFloat(pixel[3]) };
					break;
				case TextureUse::Data:
					values.texels[i] = { ToFloat(pixel[0]), ToFloat(pixel[1]), ToFloat(pixel[2]), ToFloat(pixel[3]) };
					break;
				case TextureUse::Normal:
				{
					const Math::Vector3 normal = ToUnit({ ToFloat(pixel[0]) * 2.0f - 1.0f, ToFloat(pixel[1]) * 2.0f - 1.0f,
						std::max(ToFloat(pixel[2]) * 2.0f - 1.0f, 0.0f) });
					values.texels[i] = { normal.x, normal.y, normal.z, 1.0f };
					break;
				}
				}
			}
			return values;
		}

		Sprites::Image ToImage(const Values& values, TextureUse use)
		{
			Sprites::Image image = { values.width, values.height, std::vector<std::byte>(values.texels.size() * c_channels) };
			for (size_t i = 0; i < values.texels.size(); i++)
			{
				const Math::Vector4& value = values.texels[i];
				std::byte* const pixel = image.pixels.data() + i * c_channels;
				switch (use)
				{
				case TextureUse::Color:
					pixel[0] = ToByte(Sprites::EncodeSrgb(value.x));
					pixel[1] = ToByte(Sprites::EncodeSrgb(value.y));
					pixel[2] = ToByte(Sprites::EncodeSrgb(value.z));
					pixel[3] = ToByte(value.w);
					break;
				case TextureUse::Data:
					pixel[0] = ToByte(value.x);
					pixel[1] = ToByte(value.y);
					pixel[2] = ToByte(value.z);
					pixel[3] = ToByte(value.w);
					break;
				case TextureUse::Normal:
				{
					const Math::Vector3 normal = ToUnit({ value.x, value.y, value.z });
					pixel[0] = ToByte((normal.x + 1.0f) / 2.0f);
					pixel[1] = ToByte((normal.y + 1.0f) / 2.0f);
					pixel[2] = ToByte((normal.z + 1.0f) / 2.0f);
					pixel[3] = c_opaque;
					break;
				}
				}
			}
			return image;
		}

		// The texels along a side of a mip that a texel of the next one covers, and the part of the next texel that each covers.
		struct Coverage
		{
			uint32_t first;
			uint32_t count;
			std::array<float, 4> weights;
		};

		// `size` texels along a side become `nextSize`, between 1 and 3 each, so a texel covers at most 4 in part.
		std::vector<Coverage> CoverSide(uint32_t size, uint32_t nextSize)
		{
			std::vector<Coverage> side(nextSize);
			for (uint32_t i = 0; i < nextSize; i++)
			{
				// In units of 1 / (size * nextSize) of the side, where texel i of the next mip covers [begin, end).
				const uint32_t begin = i * size;
				const uint32_t end = begin + size;
				Coverage& coverage = side[i];
				coverage = { begin / nextSize, 0, {} };
				for (uint32_t texel = coverage.first; texel * nextSize < end; texel++)
				{
					const uint32_t covered = std::min((texel + 1) * nextSize, end) - std::max(texel * nextSize, begin);
					coverage.weights[coverage.count++] = static_cast<float>(covered) / static_cast<float>(size);
				}
			}
			return side;
		}

		Values NextMip(const Values& values)
		{
			Values next = { RHI::MipSize(values.width, 1), RHI::MipSize(values.height, 1), {} };
			next.texels.resize(size_t{ next.width } * next.height);
			const std::vector<Coverage> columns = CoverSide(values.width, next.width);
			const std::vector<Coverage> rows = CoverSide(values.height, next.height);
			for (uint32_t y = 0; y < next.height; y++)
			{
				for (uint32_t x = 0; x < next.width; x++)
				{
					Math::Vector4 sum = {};
					for (uint32_t j = 0; j < rows[y].count; j++)
					{
						const Math::Vector4* const row = values.texels.data() + size_t{ rows[y].first + j } * values.width + columns[x].first;
						for (uint32_t i = 0; i < columns[x].count; i++)
						{
							const float weight = rows[y].weights[j] * columns[x].weights[i];
							sum.x += row[i].x * weight;
							sum.y += row[i].y * weight;
							sum.z += row[i].z * weight;
							sum.w += row[i].w * weight;
						}
					}
					next.texels[size_t{ y } * next.width + x] = sum;
				}
			}
			return next;
		}

		// A block of BC4, which BC5 has for each of its channels: two end values, then for each texel 3 bits that pick one of the 8
		// values from the first to the second in equal steps.
		constexpr uint32_t c_bc4Bytes = 8;
		constexpr int c_bc4Steps = 7;
		constexpr int c_bc4IndexBits = 3;
		using Bc4Block = std::array<uint8_t, c_bc4Bytes>;

		// Blocks with the ends above to below have 8 values; the other kind has 6 and the values 0 and 255, which normals seldom need.
		// Tries end values that put the least and the greatest texel on each pair of values at least c_minBc4Span steps apart, as ends
		// beyond the texels can hit the values in between that the least and the greatest as ends miss.
		constexpr int c_minBc4Span = 5;

		Bc4Block EncodeBc4(const std::array<uint8_t, c_blockTexels>& texels)
		{
			const auto [least, greatest] = std::ranges::minmax(texels);
			Bc4Block block = { greatest, least };
			if (least == greatest)
			{
				return block;	// Equal ends and the index 0 for every texel, which is the first end.
			}
			int leastError = std::numeric_limits<int>::max();
			for (int span = c_bc4Steps; span >= c_minBc4Span && leastError > 0; span--)
			{
				for (int below = 0; below <= c_bc4Steps - span; below++)
				{
					const float step = static_cast<float>(greatest - least) / span;
					const int low = std::lround(least - below * step);
					const int high = std::lround(least + (c_bc4Steps - below) * step);
					if (low < 0 || high > std::numeric_limits<uint8_t>::max() || low == high)
					{
						continue;
					}
					int error = 0;
					uint64_t indices = 0;
					for (uint32_t i = 0; i < c_blockTexels; i++)
					{
						// The value `level` steps of (high - low) / 7 above the low end; all in units of 1 / 7.
						const int above = (texels[i] - low) * c_bc4Steps;
						const int range = high - low;
						const int level = std::clamp((above + range / 2) / range, 0, c_bc4Steps);
						error += (above - level * range) * (above - level * range);
						// Index 0 is the high end, 1 the low end and 2 to 7 the values between from high to low.
						const uint64_t index = level == c_bc4Steps ? 0 : level == 0 ? 1 : c_bc4Steps + 1 - level;
						indices |= index << (i * c_bc4IndexBits);
					}
					if (error < leastError)
					{
						leastError = error;
						block[0] = static_cast<uint8_t>(high);
						block[1] = static_cast<uint8_t>(low);
						std::memcpy(block.data() + 2, &indices, block.size() - 2);
					}
				}
			}
			return block;
		}

		void AppendCompressed(std::vector<std::byte>& texels, const Sprites::Image& mip, TextureUse use)
		{
			bc7enc_compress_block_params params;
			bc7enc_compress_block_params_init(&params);
			// An error counts the same in every channel, for data and also for colors, which lights of any color multiply.
			bc7enc_compress_block_params_init_linear_weights(&params);
			for (uint32_t blockY = 0; blockY < mip.height; blockY += c_blockSize)
			{
				for (uint32_t blockX = 0; blockX < mip.width; blockX += c_blockSize)
				{
					// Past the edge of a mip smaller than its blocks the edge goes on; those texels are never read.
					std::array<std::array<std::byte, c_channels>, c_blockTexels> pixels;
					for (uint32_t i = 0; i < c_blockTexels; i++)
					{
						const uint32_t x = std::min(blockX + i % c_blockSize, mip.width - 1);
						const uint32_t y = std::min(blockY + i / c_blockSize, mip.height - 1);
						std::memcpy(pixels[i].data(), mip.pixels.data() + (size_t{ y } * mip.width + x) * c_channels, c_channels);
					}
					std::array<std::byte, c_blockBytes> block;
					if (use == TextureUse::Normal)
					{
						for (size_t channel = 0; channel < 2; channel++)
						{
							std::array<uint8_t, c_blockTexels> values;
							std::ranges::transform(pixels, values.begin(), [&](const auto& pixel) { return static_cast<uint8_t>(pixel[channel]); });
							const Bc4Block half = EncodeBc4(values);
							std::memcpy(block.data() + channel * half.size(), half.data(), half.size());
						}
					}
					else
					{
						bc7enc_compress_block(block.data(), pixels.data(), &params);
					}
					texels.insert(texels.end(), block.begin(), block.end());
				}
			}
		}

		RHI::Format GetFormat(TextureUse use, bool compressed)
		{
			if (use == TextureUse::Color)
			{
				return compressed ? RHI::Format::BC7Srgb : RHI::Format::R8G8B8A8Srgb;
			}
			if (!compressed)
			{
				return RHI::Format::R8G8B8A8Unorm;
			}
			return use == TextureUse::Data ? RHI::Format::BC7Unorm : RHI::Format::BC5Unorm;
		}
	}

	std::vector<Sprites::Image> BuildMips(const Sprites::Image& image, TextureUse use)
	{
		if (image.width == 0 || image.height == 0 || image.pixels.size() != size_t{ image.width } * image.height * c_channels)
		{
			throw std::invalid_argument("The pixels of an image must be width * height * 4 bytes, at least one pixel.");
		}
		Values values = ToValues(image, use);
		std::vector<Sprites::Image> mips = { use == TextureUse::Normal ? ToImage(values, use) : image };
		while (values.width > 1 || values.height > 1)
		{
			values = NextMip(values);
			mips.push_back(ToImage(values, use));
		}
		return mips;
	}

	TextureData BuildTexture(std::span<const Sprites::Image> images, TextureUse use)
	{
		if (images.empty())
		{
			throw std::invalid_argument("A texture needs an image.");
		}
		const uint32_t width = images[0].width;
		const uint32_t height = images[0].height;
		const bool compressed = width % c_blockSize == 0 && height % c_blockSize == 0;
		bc7enc_compress_block_init();

		TextureData texture = { GetFormat(use, compressed), width, height, static_cast<uint32_t>(images.size()), RHI::FullMipCount(width, height), {} };
		for (const Sprites::Image& image : images)
		{
			if (image.width != width || image.height != height)
			{
				throw std::invalid_argument("The images of a texture must have one size.");
			}
			for (const Sprites::Image& mip : BuildMips(image, use))
			{
				if (compressed)
				{
					AppendCompressed(texture.texels, mip, use);
				}
				else
				{
					texture.texels.insert(texture.texels.end(), mip.pixels.begin(), mip.pixels.end());
				}
			}
		}
		return texture;
	}
}
