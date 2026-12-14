// Tests textures without a GPU: texture data and files with what they reject, the mips of colors, premultiplied colors, data and
// normals, what the block compression keeps of the images, and how the converter cuts the frames of sheets into slices.
// Prints every failed check and returns 1 if there is one.

#include "DecodeTexture.h"

#include "..\Sprites\Png.h"
#include "..\Sprites\Srgb.h"
#include "..\TextureConverter\ImageConverter.h"
#include "..\Textures\TextureBuilder.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <process.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	using Textures::TextureData;
	using Textures::TextureUse;
	using TextureTests::c_maxByte;
	using TextureTests::Texel;

	constexpr uint32_t c_seed = 20261214;
	constexpr size_t c_headerBytes = 36;

	// The byte offsets of the header (TextureFile.cpp).
	constexpr size_t c_versionOffset = 4;
	constexpr size_t c_fileBytesOffset = 8;
	constexpr size_t c_formatOffset = 16;
	constexpr size_t c_widthOffset = 20;
	constexpr size_t c_heightOffset = 24;
	constexpr size_t c_sliceCountOffset = 28;
	constexpr size_t c_mipCountOffset = 32;

	int g_checks = 0;
	int g_failures = 0;

	void Check(bool condition, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation.c_str());
		}
	}

	// The function throws TException with the fragment in its message.
	template <typename TException = std::runtime_error, typename TFunction>
	void CheckThrowsWith(TFunction function, std::string_view fragment, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		bool thrown = false;
		std::string message;
		try
		{
			function();
		}
		catch (const TException& exception)
		{
			thrown = true;
			message = exception.what();
		}
		Check(thrown && message.find(fragment) != std::string::npos, std::format("{}: the message is \"{}\" instead of one with \"{}\"",
			expectation, thrown ? message : "(nothing thrown)", fragment), location);
	}

	// Deletes the folder and what it holds when the test ends, also by an exception.
	struct TemporaryFolder
	{
		TemporaryFolder() : path(std::filesystem::temp_directory_path() / std::format("TextureTests-{}", _getpid()))
		{
			std::filesystem::create_directories(path);
		}

		~TemporaryFolder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(path, ignored);
		}

		const std::filesystem::path path;
	};

	void WriteFile(const std::filesystem::path& path, std::span<const std::byte> data)
	{
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			throw std::runtime_error("Cannot write a test file.");
		}
	}

	using Pixel = std::array<uint8_t, 4>;

	Sprites::Image MakeImage(uint32_t width, uint32_t height, const std::vector<Pixel>& pixels)
	{
		const auto bytes = std::as_bytes(std::span(pixels));
		return { width, height, std::vector<std::byte>(bytes.begin(), bytes.end()) };
	}

	// An image whose pixel at (x, y) is function(x, y).
	template <typename TFunction>
	Sprites::Image MakeImage(uint32_t width, uint32_t height, TFunction function)
	{
		std::vector<Pixel> pixels;
		for (uint32_t y = 0; y < height; y++)
		{
			for (uint32_t x = 0; x < width; x++)
			{
				pixels.push_back(function(x, y));
			}
		}
		return MakeImage(width, height, pixels);
	}

	Sprites::Image NoiseImage(uint32_t width, uint32_t height, std::mt19937& random)
	{
		return MakeImage(width, height, [&](uint32_t, uint32_t)
		{
			const uint32_t bits = random();
			return Pixel{ static_cast<uint8_t>(bits), static_cast<uint8_t>(bits >> 8), static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 24) };
		});
	}

	Pixel PixelOf(const Sprites::Image& image, uint32_t x, uint32_t y)
	{
		Pixel pixel;
		std::memcpy(pixel.data(), image.pixels.data() + (size_t{ y } * image.width + x) * pixel.size(), pixel.size());
		return pixel;
	}

	std::string ToString(const Pixel& pixel)
	{
		return std::format("({}, {}, {}, {})", pixel[0], pixel[1], pixel[2], pixel[3]);
	}

	bool operator==(const TextureData& a, const TextureData& b)
	{
		return a.format == b.format && a.width == b.width && a.height == b.height && a.sliceCount == b.sliceCount && a.mipCount == b.mipCount &&
			a.texels == b.texels;
	}

	// Texels that count up, as many as the sizes need.
	TextureData CountingTexture(RHI::Format format, uint32_t width, uint32_t height, uint32_t sliceCount, uint32_t mipCount)
	{
		TextureData texture = { format, width, height, sliceCount, mipCount,
			std::vector<std::byte>(static_cast<size_t>(RHI::TextureBytes(format, width, height, sliceCount, mipCount))) };
		for (size_t i = 0; i < texture.texels.size(); i++)
		{
			texture.texels[i] = static_cast<std::byte>(i);
		}
		return texture;
	}

	// ------------------------------------------------------------------------------------------------------------- Files

	void TestLayout()
	{
		using RHI::Format;
		Check(RHI::MipBytes(Format::R8G8B8A8Unorm, 5, 3, 0) == 60 && RHI::MipBytes(Format::R8G8B8A8Unorm, 5, 3, 1) == 8 &&
			RHI::MipBytes(Format::R8G8B8A8Unorm, 5, 3, 2) == 4, "a mip has half the texels along a side, rounded down, and at least one");
		Check(RHI::MipBytes(Format::BC7Srgb, 8, 12, 0) == 2 * 3 * 16 && RHI::MipBytes(Format::BC7Srgb, 8, 12, 1) == 1 * 2 * 16 &&
			RHI::MipBytes(Format::BC5Unorm, 8, 12, 3) == 16, "a mip of a BC format has whole blocks");
		Check(RHI::TextureBytes(Format::BC5Unorm, 8, 12, 3, 4) == 3 * (6 + 2 + 1 + 1) * 16, "the bytes of every mip of every slice");
		Check(RHI::FullMipCount(1, 1) == 1 && RHI::FullMipCount(5, 3) == 3 && RHI::FullMipCount(1, 4096) == 13, "the full chain goes to 1 x 1");
		Check(RHI::TextureBytes(Format::R8G8B8A8Unorm, RHI::c_maxTextureSize, RHI::c_maxTextureSize, 1, 13) <= Textures::c_maxTexelBytes,
			"the largest image with its mips fits the limit of texture files");
	}

	void TestRoundTrip()
	{
		const TemporaryFolder folder;
		const TextureData textures[] = {
			CountingTexture(RHI::Format::R8G8B8A8Srgb, 1, 1, 1, 1),
			CountingTexture(RHI::Format::R8G8B8A8Unorm, 5, 3, 2, 3),
			CountingTexture(RHI::Format::BC7Srgb, 4, 12, 6, 4),
			CountingTexture(RHI::Format::BC7Unorm, 16, 8, RHI::c_maxTextureSlices, 2),
			CountingTexture(RHI::Format::BC5Unorm, 8, 8, 1, 1),
		};
		for (const TextureData& texture : textures)
		{
			const std::vector<std::byte> data = Textures::SaveTexture(texture);
			Check(data.size() == c_headerBytes + texture.texels.size() && Textures::LoadTexture(data) == texture, std::format(
				"a texture of format {} loads as it was saved", static_cast<int>(texture.format)));
			const std::filesystem::path path = folder.path / "Test.texture";
			WriteFile(path, data);
			Check(Textures::LoadTextureFile(path) == texture, "a texture file loads as it was saved");
		}
	}

	void TestDamage()
	{
		const std::vector<std::byte> data = Textures::SaveTexture(CountingTexture(RHI::Format::BC5Unorm, 8, 4, 2, 3));
		int loaded = 0;
		for (size_t size = 0; size < data.size(); size++)
		{
			try
			{
				Textures::LoadTexture(std::span(data).first(size));
				loaded++;
			}
			catch (const std::runtime_error&)
			{
			}
		}
		Check(loaded == 0, std::format("{} of the {} shortened textures load", loaded, data.size()));

		std::vector<std::byte> longer = data;
		longer.push_back(std::byte{ 0 });
		CheckThrowsWith([&] { Textures::LoadTexture(longer); }, std::format("Texture data: it has {} bytes and says {}", data.size() + 1, data.size()),
			"a longer texture");

		// Every other value of every byte: the texels can have any, and the header only those of a texture that can be saved again.
		int headers = 0;
		int invalid = 0;
		for (size_t at = 0; at < data.size(); at++)
		{
			for (int change = 1; change < 256; change++)
			{
				std::vector<std::byte> changed = data;
				changed[at] ^= static_cast<std::byte>(change);
				try
				{
					const TextureData texture = Textures::LoadTexture(changed);
					headers += at < c_headerBytes ? 1 : 0;
					invalid += Textures::SaveTexture(texture) == changed ? 0 : 1;
				}
				catch (const std::runtime_error&)
				{
					invalid += at < c_headerBytes ? 0 : 1;
				}
			}
		}
		Check(invalid == 0, std::format("{} textures with one changed byte load wrong or are rejected for their texels", invalid));
		// The formats of 16 byte blocks have one size, so their numbers are the only header values that stand for one another.
		Check(headers == 2, std::format("{} of the changed headers load instead of those of the two other BC formats", headers));
	}

	template <typename T>
	std::vector<std::byte> WithValue(size_t offset, T value)
	{
		std::vector<std::byte> data = Textures::SaveTexture(CountingTexture(RHI::Format::BC7Srgb, 8, 4, 2, 3));
		std::memcpy(data.data() + offset, &value, sizeof(value));
		return data;
	}

	void TestHeader()
	{
		const auto rejects = [](size_t offset, auto value, std::string_view fragment, const std::string& expectation,
			const std::source_location& location = std::source_location::current())
		{
			CheckThrowsWith([&] { Textures::LoadTexture(WithValue(offset, value)); }, fragment, expectation, location);
		};
		rejects(0, uint8_t{ 'X' }, "Texture data: it does not start with \"CETX\"", "another magic");
		rejects(c_versionOffset, 2u, "its version is 2 instead of 1", "another version");
		rejects(c_fileBytesOffset, uint64_t{ 1 } << 40, "and says 1099511627776 instead of", "a wrong file size");
		rejects(c_formatOffset, 5u, "its format is 5 instead of 0 to 4", "a format that is not there");
		rejects(c_widthOffset, 0u, "the size is 0 x 4 instead of 1 x 1 to 4096 x 4096", "a width of 0");
		rejects(c_widthOffset, 4100u, "the size is 4100 x 4", "a width above the limit");
		rejects(c_heightOffset, UINT32_MAX, "the size is 8 x 4294967295", "a height above the limit");
		rejects(c_heightOffset, 6u, "the size is 8 x 6, not a multiple of the 4 x 4 blocks of its format", "a height that cuts blocks");
		rejects(c_sliceCountOffset, 0u, "it has 0 slices instead of 1 to 256", "no slices");
		rejects(c_sliceCountOffset, 257u, "it has 257 slices", "slices above the limit");
		rejects(c_mipCountOffset, 0u, "it has 0 mips instead of 1 to 4", "no mips");
		rejects(c_mipCountOffset, 5u, "it has 5 mips instead of 1 to 4", "mips past 1 x 1");
		rejects(c_mipCountOffset, 4u, "instead of the", "a mip more than the data has");

		// 4096 x 4096 in 256 slices would be 4 GiB.
		std::vector<std::byte> large = WithValue(c_widthOffset, RHI::c_maxTextureSize);
		const uint32_t sizes[] = { RHI::c_maxTextureSize, RHI::c_maxTextureSlices, 1 };
		std::memcpy(large.data() + c_heightOffset, sizes, sizeof(sizes));
		CheckThrowsWith([&] { Textures::LoadTexture(large); }, "its texels have 4294967296 bytes, more than the limit of 134217728",
			"texels above the limit are rejected before memory is taken for them");

		const auto rejectsSave = [](TextureData texture, std::string_view fragment, const std::string& expectation,
			const std::source_location& location = std::source_location::current())
		{
			CheckThrowsWith([&] { Textures::SaveTexture(texture); }, fragment, expectation, location);
		};
		rejectsSave(CountingTexture(RHI::Format::R8Unorm, 4, 4, 1, 1), "Texture to save: its format is not one of a texture file", "another format");
		TextureData cut = CountingTexture(RHI::Format::BC7Srgb, 8, 8, 1, 1);
		cut.texels.pop_back();
		rejectsSave(cut, "Texture to save: its texels have 63 bytes instead of the 64", "too few texels");
		rejectsSave(CountingTexture(RHI::Format::BC7Srgb, 6, 8, 1, 1), "the size is 6 x 8, not a multiple", "a size that cuts blocks");
	}

	void TestFiles()
	{
		const TemporaryFolder folder;
		const std::filesystem::path missing = folder.path / "Missing.texture";
		CheckThrowsWith([&] { Textures::LoadTextureFile(missing); }, "Missing.texture: cannot read it", "a missing texture file");
		const std::filesystem::path path = folder.path / "Test.texture";
		WriteFile(path, {});
		CheckThrowsWith([&] { Textures::LoadTextureFile(path); }, "Test.texture: it has 0 bytes, fewer than the 36 of the header", "an empty texture file");
		std::vector<std::byte> data = Textures::SaveTexture(CountingTexture(RHI::Format::BC5Unorm, 8, 8, 1, 1));
		WriteFile(path, std::span(data).first(data.size() - 1));
		CheckThrowsWith([&] { Textures::LoadTextureFile(path); }, "Test.texture: it has 99 bytes and says 100", "a texture file that is cut short");
		data.push_back(std::byte{ 0 });
		WriteFile(path, data);
		CheckThrowsWith([&] { Textures::LoadTextureFile(path); }, "Test.texture: it has 101 bytes and says 100", "a texture file that is longer");
	}

	// -------------------------------------------------------------------------------------------------------------- Mips

	void TestMipSizes()
	{
		struct Case
		{
			uint32_t width;
			uint32_t height;
			std::vector<std::array<uint32_t, 2>> mips;
		};
		const Case cases[] = {
			{ 1, 1, { { 1, 1 } } },
			{ 4, 4, { { 4, 4 }, { 2, 2 }, { 1, 1 } } },
			{ 1, 7, { { 1, 7 }, { 1, 3 }, { 1, 1 } } },
			{ 10, 6, { { 10, 6 }, { 5, 3 }, { 2, 1 }, { 1, 1 } } },
			{ 17, 1, { { 17, 1 }, { 8, 1 }, { 4, 1 }, { 2, 1 }, { 1, 1 } } },
		};
		std::mt19937 random(c_seed);
		for (const Case& test : cases)
		{
			const Sprites::Image image = NoiseImage(test.width, test.height, random);
			const std::vector<Sprites::Image> mips = Textures::BuildMips(image, TextureUse::Color);
			bool same = mips.size() == test.mips.size() && mips[0].pixels == image.pixels;
			for (size_t i = 0; same && i < mips.size(); i++)
			{
				same = mips[i].width == test.mips[i][0] && mips[i].height == test.mips[i][1] &&
					mips[i].pixels.size() == size_t{ 4 } * mips[i].width * mips[i].height;
			}
			Check(same, std::format("an image of {} x {} keeps its pixels and gets mips down to 1 x 1", test.width, test.height));
		}
		CheckThrowsWith<std::invalid_argument>([] { Textures::BuildMips({ 2, 2, std::vector<std::byte>(15) }, TextureUse::Data); },
			"width * height * 4 bytes", "an image without all its pixels");
		CheckThrowsWith<std::invalid_argument>([] { Textures::BuildMips({ 0, 2, {} }, TextureUse::Data); }, "at least one pixel", "an empty image");
	}

	// The data of one row of pixels or one column with the values in red.
	std::vector<std::vector<int>> RowMips(const std::vector<uint8_t>& values, bool column)
	{
		std::vector<Pixel> pixels;
		for (const uint8_t value : values)
		{
			pixels.push_back({ value, 0, 0, 255 });
		}
		const uint32_t count = static_cast<uint32_t>(values.size());
		std::vector<std::vector<int>> rows;
		for (const Sprites::Image& mip : Textures::BuildMips(MakeImage(column ? 1 : count, column ? count : 1, pixels), TextureUse::Data))
		{
			std::vector<int>& row = rows.emplace_back();
			for (uint32_t i = 0; i < mip.width * mip.height; i++)
			{
				row.push_back(PixelOf(mip, column ? 0 : i, column ? i : 0)[0]);
			}
		}
		return rows;
	}

	void TestMipValues()
	{
		const Sprites::Image halves = MakeImage(4, 4, [](uint32_t x, uint32_t) { return x % 2 == 0 ? Pixel{ 0, 0, 0, 255 } : Pixel{ 255, 255, 255, 255 }; });
		const Pixel color = PixelOf(Textures::BuildMips(halves, TextureUse::Color)[1], 0, 0);
		Check(color == Pixel{ 188, 188, 188, 255 }, std::format("black and white average to half their light, the sRGB value 188, not {}", ToString(color)));
		const Sprites::Image grays = MakeImage(4, 4, [](uint32_t x, uint32_t) { return x % 2 == 0 ? Pixel{ 64, 64, 64, 255 } : Pixel{ 192, 192, 192, 255 }; });
		const Pixel gray = PixelOf(Textures::BuildMips(grays, TextureUse::Color)[1], 0, 0);
		Check(gray == Pixel{ 146, 146, 146, 255 }, std::format("the grays 64 and 192 average to half their light, 146, not {}", ToString(gray)));
		const Pixel data = PixelOf(Textures::BuildMips(halves, TextureUse::Data)[1], 1, 1);
		Check(data == Pixel{ 128, 128, 128, 255 }, std::format("data averages as it is, to 128, not {}", ToString(data)));

		// 5 texels become 2 that cover 2.5 each: (0 + 50 + 100 / 2) / 2.5 and (100 / 2 + 150 + 200) / 2.5.
		const std::vector<std::vector<int>> odd = { { 0, 50, 100, 150, 200 }, { 40, 160 }, { 100 } };
		Check(RowMips({ 0, 50, 100, 150, 200 }, false) == odd && RowMips({ 0, 50, 100, 150, 200 }, true) == odd,
			"along an odd number of texels each counts as far as it is covered");
		Check(RowMips({ 0, 30, 90 }, false) == std::vector<std::vector<int>>{ { 0, 30, 90 }, { 40 } }, "3 texels become their average");
		// 7 texels become 3 that cover 7 / 3 each, so the first covers 1 / 3 of texel 2 and the second the other 2 / 3.
		Check(RowMips({ 210, 0, 0, 0, 0, 0, 0 }, false)[1] == std::vector<int>{ 90, 0, 0 } &&
			RowMips({ 0, 0, 210, 0, 0, 0, 0 }, false)[1] == std::vector<int>{ 30, 60, 0 }, "a texel counts in both that cover a part of it");

		// Whatever the size, the last mip of data is the average of the image.
		std::mt19937 random(c_seed);
		bool averaged = true;
		for (const auto [width, height] : { std::array{ 31u, 5u }, std::array{ 64u, 64u }, std::array{ 13u, 1u }, std::array{ 100u, 3u } })
		{
			const Sprites::Image image = NoiseImage(width, height, random);
			double sum = 0.0;
			for (uint32_t i = 0; i < width * height; i++)
			{
				sum += PixelOf(image, i % width, i / width)[1];
			}
			averaged = averaged && std::abs(PixelOf(Textures::BuildMips(image, TextureUse::Data).back(), 0, 0)[1] - sum / (width * height)) <= 0.51;
		}
		Check(averaged, "the last mip is the average of every pixel of the image");
	}

	void TestPremultipliedMips()
	{
		// Opaque red next to a pixel that does not show. Premultiplied, its color is black, whatever the file has.
		const Sprites::Image image = MakeImage(2, 1, { { 255, 0, 0, 255 }, { 0, 0, 0, 0 } });
		const Pixel average = PixelOf(Textures::BuildMips(image, TextureUse::Color)[1], 0, 0);
		Check(average == Pixel{ 188, 0, 0, 128 }, std::format("half the light of red with half its alpha is {}", ToString(average)));
		const double red = Sprites::DecodeSrgb(average[0] / c_maxByte) / (average[3] / c_maxByte);
		Check(std::abs(red - 1.0) < 0.01, std::format("divided by its alpha it is the same red ({})", red));
	}

	void TestNormalMips()
	{
		std::mt19937 random(c_seed);
		for (const auto [width, height] : { std::array{ 16u, 16u }, std::array{ 7u, 5u } })
		{
			const Sprites::Image image = NoiseImage(width, height, random);
			double worst = 0.0;
			bool above = true;
			for (const Sprites::Image& mip : Textures::BuildMips(image, TextureUse::Normal))
			{
				for (uint32_t i = 0; i < mip.width * mip.height; i++)
				{
					const Pixel pixel = PixelOf(mip, i % mip.width, i / mip.width);
					const auto axis = [&](size_t channel) { return pixel[channel] / c_maxByte * 2.0 - 1.0; };
					worst = std::max(worst, std::abs(std::sqrt(axis(0) * axis(0) + axis(1) * axis(1) + axis(2) * axis(2)) - 1.0));
					above = above && pixel[2] >= 127 && pixel[3] == 255;
				}
			}
			// Rounding moves each axis by up to 1 / 255.
			Check(worst <= std::sqrt(3.0) / c_maxByte && above, std::format("normals of every mip have the length 1 (off by {:.4f}) and a z from 0", worst));
		}

		const auto mip = [](const std::vector<Pixel>& pixels, size_t level)
		{
			return PixelOf(Textures::BuildMips(MakeImage(static_cast<uint32_t>(pixels.size()), 1, pixels), TextureUse::Normal)[level], 0, 0);
		};
		// 45 degrees to either side average to straight up, and a z below 0 becomes 0.
		Check(mip({ { 218, 128, 218, 0 }, { 37, 128, 218, 0 } }, 1) == Pixel{ 128, 128, 255, 255 }, "tilts to either side average to none");
		Check(mip({ { 255, 128, 128, 255 }, { 128, 128, 255, 255 } }, 1) == Pixel{ 218, 128, 218, 255 }, "a quarter turn averages to half of it");
		Check(mip({ { 255, 128, 20, 255 } }, 0) == Pixel{ 255, 128, 128, 255 }, "a normal below the surface gets z 0");
		Check(mip({ { 255, 128, 128, 255 }, { 0, 128, 128, 255 } }, 1) == Pixel{ 128, 128, 255, 255 }, "normals that cancel out become the surface's");
		Check(mip({ { 127, 128, 127, 255 } }, 0) == Pixel{ 128, 128, 255, 255 }, "a vector without a length becomes the surface's normal");
	}

	// ------------------------------------------------------------------------------------------------------- Compression

	struct Error
	{
		double greatest = 0.0;	// Of a channel of a texel, in steps of a byte.
		double rms = 0.0;
	};

	// How far the mips from `firstMip` up to `endMip` of the texture of the image are from its mips, in the first `channels` channels.
	Error CompareMips(const Sprites::Image& image, TextureUse use, size_t channels, uint32_t firstMip = 0, uint32_t endMip = UINT32_MAX)
	{
		const TextureData texture = Textures::BuildTexture(std::span(&image, 1), use);
		const std::vector<Sprites::Image> mips = Textures::BuildMips(image, use);
		Error error;
		double sum = 0.0;
		size_t count = 0;
		for (uint32_t level = firstMip; level < std::min<size_t>(mips.size(), endMip); level++)
		{
			const std::vector<Texel> texels = TextureTests::DecodeMip(texture, 0, level);
			for (uint32_t i = 0; i < texels.size(); i++)
			{
				const Pixel pixel = PixelOf(mips[level], i % mips[level].width, i / mips[level].width);
				for (size_t channel = 0; channel < channels; channel++)
				{
					const double difference = std::abs(texels[i][channel] * c_maxByte - pixel[channel]);
					error.greatest = std::max(error.greatest, difference);
					sum += difference * difference;
					count++;
				}
			}
		}
		error.rms = std::sqrt(sum / count);
		return error;
	}

	// The limits are for mip 0. The smaller mips put ever more of the image into a block, so only their rms has a limit.
	void CheckError(const Sprites::Image& image, TextureUse use, size_t channels, double greatestLimit, double rmsLimit, double mipsRmsLimit,
		const std::string& what, const std::source_location& location = std::source_location::current())
	{
		const Error first = CompareMips(image, use, channels, 0, 1);
		const Error rest = CompareMips(image, use, channels, 1);
		std::printf("%s: mip 0 greatest error %.2f, rms %.3f; other mips greatest error %.2f, rms %.3f\n", what.c_str(), first.greatest, first.rms,
			rest.greatest, rest.rms);
		Check(first.greatest <= greatestLimit && first.rms <= rmsLimit, std::format("{}: the greatest error {:.2f} and the rms {:.3f} of mip 0 are within {} and {}",
			what, first.greatest, first.rms, greatestLimit, rmsLimit), location);
		Check(rest.rms <= mipsRmsLimit, std::format("{}: the rms {:.3f} of the other mips is within {}", what, rest.rms, mipsRmsLimit), location);
	}

	void TestCompression()
	{
		const Sprites::Image gradient = MakeImage(64, 64, [](uint32_t x, uint32_t y)
		{
			return Pixel{ static_cast<uint8_t>(x * 4), static_cast<uint8_t>(y * 4), static_cast<uint8_t>(255 - x * 2 - y * 2), 255 };
		});
		const Sprites::Image fading = MakeImage(64, 64, [](uint32_t x, uint32_t y)
		{
			const uint8_t alpha = static_cast<uint8_t>(x * 4);
			return Pixel{ static_cast<uint8_t>(alpha * 3 / 4), static_cast<uint8_t>(alpha * y / 64), static_cast<uint8_t>(alpha / 2), alpha };
		});
		const Sprites::Image tiles = MakeImage(64, 64, [](uint32_t x, uint32_t y)
		{
			return (x / 6 + y / 6) % 2 == 0 ? Pixel{ 200, 60, 30, 255 } : Pixel{ 40, 90, 220, 255 };
		});
		CheckError(gradient, TextureUse::Color, 4, 6.0, 2.0, 5.0, "a color gradient in BC7");
		CheckError(gradient, TextureUse::Data, 4, 6.0, 2.0, 5.0, "a data gradient in BC7");
		CheckError(fading, TextureUse::Color, 4, 7.0, 2.0, 5.0, "a gradient with alpha in BC7");
		CheckError(tiles, TextureUse::Color, 4, 2.0, 1.0, 5.0, "tiles of two colors in BC7");

		// Blocks of one color.
		std::mt19937 random(c_seed);
		double greatest = 0.0;
		constexpr int c_colors = 200;
		for (int i = 0; i < c_colors; i++)
		{
			const uint32_t bits = random();
			const Pixel color = { static_cast<uint8_t>(bits), static_cast<uint8_t>(bits >> 8), static_cast<uint8_t>(bits >> 16), 255 };
			const Sprites::Image solid = MakeImage(4, 4, [&](uint32_t, uint32_t) { return color; });
			greatest = std::max({ greatest, CompareMips(solid, TextureUse::Color, 4).greatest, CompareMips(solid, TextureUse::Data, 4).greatest });
		}
		Check(greatest <= 1.0, std::format("a block of one opaque color keeps it to a step of a byte (greatest error {})", greatest));
	}

	// The x channel of a normal texture of one block whose normals have the given x, as bytes.
	Error CompareNormals(const std::array<uint8_t, 16>& x)
	{
		return CompareMips(MakeImage(4, 4, [&](uint32_t column, uint32_t row)
		{
			// The z that makes the length 1, so that BuildMips keeps x.
			const double axis = x[row * 4 + column] / c_maxByte * 2.0 - 1.0;
			return Pixel{ x[row * 4 + column], 128, static_cast<uint8_t>(std::lround((std::sqrt(std::max(1.0 - axis * axis, 0.0)) + 1.0) / 2.0 * c_maxByte)), 255 };
		}), TextureUse::Normal, 2);
	}

	void TestNormalCompression()
	{
		Check(CompareNormals({ 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128 }).greatest == 0.0,
			"a flat normal map stays exactly flat");

		std::mt19937 random(c_seed);
		const Sprites::Image noise = NoiseImage(64, 64, random);
		// With the least and the greatest of the 16 values as ends, the 8 values are at most 255 / 7 apart.
		CheckError(noise, TextureUse::Normal, 2, 255.0 / 7.0 / 2.0 + 1.0, 255.0 / 7.0 / std::sqrt(12.0), 10.0, "random normals in BC5");
		const Sprites::Image waves = MakeImage(64, 64, [](uint32_t x, uint32_t y)
		{
			const double nx = 0.5 * std::sin(x * 0.2);
			const double ny = 0.5 * std::cos(y * 0.15);
			const double nz = std::sqrt(1.0 - nx * nx - ny * ny);
			const auto byte = [](double axis) { return static_cast<uint8_t>(std::lround((axis + 1.0) / 2.0 * c_maxByte)); };
			return Pixel{ byte(nx), byte(ny), byte(nz), 255 };
		});
		CheckError(waves, TextureUse::Normal, 2, 2.0, 1.0, 2.0, "waves of normals in BC5");
	}

	void TestBuildTexture()
	{
		std::mt19937 random(c_seed);
		const std::array<Sprites::Image, 3> images = { NoiseImage(8, 12, random), NoiseImage(8, 12, random), NoiseImage(8, 12, random) };
		const TextureData color = Textures::BuildTexture(images, TextureUse::Color);
		Check(color.format == RHI::Format::BC7Srgb && color.width == 8 && color.height == 12 && color.sliceCount == 3 && color.mipCount == 4,
			"images with sides of whole blocks become slices of BC7 with every mip");
		Check(Textures::LoadTexture(Textures::SaveTexture(color)) == color, "a built texture saves and loads");
		const TextureData second = Textures::BuildTexture(std::span(&images[1], 1), TextureUse::Color);
		const size_t sliceBytes = second.texels.size();
		Check(color.texels.size() == 3 * sliceBytes && std::ranges::equal(std::span(color.texels).subspan(sliceBytes, sliceBytes), second.texels),
			"slice 1 has the texels of image 1");
		Check(Textures::BuildTexture(images, TextureUse::Data).format == RHI::Format::BC7Unorm &&
			Textures::BuildTexture(images, TextureUse::Normal).format == RHI::Format::BC5Unorm, "data becomes BC7Unorm and normals BC5Unorm");

		const Sprites::Image uneven = NoiseImage(10, 4, random);
		const TextureData plain = Textures::BuildTexture(std::span(&uneven, 1), TextureUse::Color);
		Check(plain.format == RHI::Format::R8G8B8A8Srgb && plain.mipCount == 4 && CompareMips(uneven, TextureUse::Color, 4).greatest < 1e-9,
			"an image whose width is not a multiple of 4 is not compressed");
		Check(Textures::BuildTexture(std::span(&uneven, 1), TextureUse::Data).format == RHI::Format::R8G8B8A8Unorm &&
			Textures::BuildTexture(std::span(&uneven, 1), TextureUse::Normal).format == RHI::Format::R8G8B8A8Unorm, "nor are data and normals");

		CheckThrowsWith<std::invalid_argument>([] { Textures::BuildTexture({}, TextureUse::Color); }, "needs an image", "no images");
		const std::array<Sprites::Image, 2> sizes = { images[0], uneven };
		CheckThrowsWith<std::invalid_argument>([&] { Textures::BuildTexture(sizes, TextureUse::Color); }, "one size", "images of two sizes");
	}

	// ------------------------------------------------------------------------------------------------------------- Frames of sheets

	struct Frame
	{
		uint32_t x;
		uint32_t y;
		uint32_t width;
		uint32_t height;
	};

	// A sprite sheet file whose frames have names in the opposite order of the data.
	void WriteSheet(const std::filesystem::path& path, std::string_view image, std::string_view filter, const std::vector<Frame>& frames)
	{
		std::string json = std::format(R"({{"format": "CustomEngine.SpriteSheet", "version": 1, "image": "{}", "filter": "{}", "frames": [)",
			image, filter);
		for (size_t i = 0; i < frames.size(); i++)
		{
			json += std::format(R"({}{{"name": "{:03}", "x": {}, "y": {}, "width": {}, "height": {}, "pivot": [0, 0]}})", i == 0 ? "" : ", ",
				frames.size() - i, frames[i].x, frames[i].y, frames[i].width, frames[i].height);
		}
		json += "]}";
		WriteFile(path, std::as_bytes(std::span(json)));
	}

	// The slice of the frame, worked out pixel by pixel: its right and bottom edge go on to the size of the slice.
	Sprites::Image FrameSlice(const Sprites::Image& image, const Frame& frame, uint32_t width, uint32_t height)
	{
		return MakeImage(width, height, [&](uint32_t x, uint32_t y)
		{
			return PixelOf(image, x < frame.width ? frame.x + x : frame.x + frame.width - 1, y < frame.height ? frame.y + y : frame.y + frame.height - 1);
		});
	}

	// 3 x 2 RGBA, 8 bits, made by a script with zlib, whose second pixel is green at the alpha 128.
	constexpr uint8_t c_rgbaPng[] = {
		0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x02,
		0x08, 0x06, 0x00, 0x00, 0x00, 0x9D, 0x74, 0x66, 0x1A, 0x00, 0x00, 0x00, 0x1F, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0xF8, 0xCF, 0xC0, 0xF0,
		0x1F, 0x08, 0x1B, 0x40, 0x14, 0xC3, 0xFF, 0xFF, 0xFF, 0x1D, 0xB8, 0x44, 0xE4, 0xFE, 0x9F, 0x48, 0x31, 0x3A, 0x01, 0x00, 0x89, 0xEA, 0x0B, 0x1B,
		0x9B, 0x94, 0x76, 0x7D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
	};

	void TestConvertImage()
	{
		constexpr uint32_t c_width = 24;
		constexpr uint32_t c_height = 14;
		const TemporaryFolder folder;
		std::mt19937 random(c_seed);
		Sprites::Image image = NoiseImage(c_width, c_height, random);
		for (size_t alpha = 3; alpha < image.pixels.size(); alpha += 4)
		{
			image.pixels[alpha] = std::byte{ 255 };
		}
		std::filesystem::create_directories(folder.path / "Sprites");
		WriteFile(folder.path / "Sprites" / "Sheet.png", Sprites::EncodeOpaquePng(image));
		const std::filesystem::path sheetFile = folder.path / "Sheet.json";
		constexpr std::string_view c_image = "Sprites/Sheet.png";
		constexpr std::string_view c_texture = "Sprites/Sheet.texture";
		const auto convert = [&](std::string_view grid, const std::filesystem::path& sheet)
		{
			return TextureConverter::ConvertImage(folder.path, c_image, grid, sheet);
		};
		Check(TextureConverter::TextureAssetPath(c_image) == c_texture, "a texture has the path of its image with another extension");

		// Frames that touch each other, of different sizes, none a multiple of 4 in both directions, also one that overlaps another.
		const std::vector<Frame> frames = { { 0, 0, 5, 7 }, { 5, 0, 10, 3 }, { 15, 2, 1, 1 }, { 20, 13, 4, 1 }, { 3, 1, 4, 5 } };
		WriteSheet(sheetFile, c_texture, "linear", frames);
		std::vector<Sprites::Image> slices;
		for (const Frame& frame : frames)
		{
			slices.push_back(FrameSlice(image, frame, 12, 8));	// The widest frame is 10 pixels and the highest 7.
		}
		const TextureData sheet = convert("", sheetFile);
		Check(sheet == Textures::BuildTexture(slices, TextureUse::Color) && sheet.format == RHI::Format::BC7Srgb && sheet.sliceCount == frames.size(),
			"each frame of a sheet is a slice in the order of the data, whose rest repeats the edge pixels of the frame");

		slices.clear();
		for (const Frame& cell : { Frame{ 0, 0, 8, 7 }, Frame{ 8, 0, 8, 7 }, Frame{ 16, 0, 8, 7 }, Frame{ 0, 7, 8, 7 }, Frame{ 8, 7, 8, 7 }, Frame{ 16, 7, 8, 7 } })
		{
			slices.push_back(FrameSlice(image, cell, 8, 7));
		}
		const TextureData grid = convert("3x2", {});
		Check(grid == Textures::BuildTexture(slices, TextureUse::Color) && grid.format == RHI::Format::R8G8B8A8Srgb && grid.height == 7,
			"each cell of a grid is a slice of its size, row by row");
		Check(convert("", {}) == Textures::BuildTexture(std::span(&image, 1), TextureUse::Color), "an image without a grid and a sheet is one slice");

		WriteFile(folder.path / "Alpha.png", std::as_bytes(std::span(c_rgbaPng)));
		const TextureData alpha = TextureConverter::ConvertImage(folder.path, "Alpha.png", "", {});
		const std::array<std::byte, 4> green = { std::byte{ 0 }, std::byte{ 188 }, std::byte{ 0 }, std::byte{ 128 } };
		Check(alpha.width == 3 && std::ranges::equal(std::span(alpha.texels).subspan(4, 4), green), "the colors are premultiplied");

		WriteSheet(sheetFile, c_texture, "linear", std::vector<Frame>(RHI::c_maxTextureSlices, { 0, 0, 1, 1 }));
		Check(convert("", sheetFile).sliceCount == RHI::c_maxTextureSlices, "a sheet can have as many frames as a texture has slices");

		CheckThrowsWith([&] { convert("3x2", sheetFile); }, "only one can say which frames it has", "a grid and a sheet");
		for (const std::string_view bad : { "3", "3x", "x2", "0x2", "3x0", "3x2x1", "3 x 2", "-3x2", "3X2", "99999999999x1", " " })
		{
			CheckThrowsWith([&] { convert(bad, {}); }, std::format("The grid \"{}\" is not <columns>x<rows>", bad), "a grid of another form");
		}
		CheckThrowsWith([&] { convert("5x2", {}); }, "The grid 5x2 does not divide the image of 24 x 14 pixels", "a grid that does not divide the width");
		CheckThrowsWith([&] { convert("3x4", {}); }, "The grid 3x4 does not divide the image of 24 x 14 pixels", "a grid that does not divide the height");
		CheckThrowsWith([&] { convert("129x2", {}); }, "has 258 frames, but a texture has from 1 to 256 slices", "a grid of too many cells");
		CheckThrowsWith([&] { convert("4294967295x4294967295", {}); }, "but a texture has from 1 to 256 slices", "a grid of 2^64 cells");

		const auto rejects = [&](std::string_view name, std::string_view imagePath, std::string_view filter, const std::vector<Frame>& sheetFrames,
			std::string_view fragment, const std::string& expectation, const std::source_location& location = std::source_location::current())
		{
			WriteSheet(folder.path / name, imagePath, filter, sheetFrames);
			CheckThrowsWith([&] { convert("", folder.path / name); }, fragment, expectation, location);
			CheckThrowsWith([&] { convert("", folder.path / name); }, name, expectation + " names the sheet", location);
		};
		rejects("Many.json", c_texture, "linear", std::vector<Frame>(RHI::c_maxTextureSlices + 1, { 0, 0, 1, 1 }),
			"has 257 frames, but a texture has from 1 to 256 slices", "a sheet of too many frames");
		rejects("None.json", c_texture, "linear", {}, "has 0 frames", "a sheet without frames");
		rejects("Past.json", c_texture, "linear", { { 20, 0, 5, 1 } }, "reaches past the image of 24 x 14 pixels", "a frame past the image");
		rejects("Point.json", c_texture, "point", frames, "has the point filter", "a sheet with the point filter");
		rejects("Other.json", "Sprites/Other.texture", "linear", frames, "draws the image \"Sprites/Other.texture\", not \"Sprites/Sheet.texture\"",
			"a sheet of another texture");
		rejects("Image.json", c_image, "linear", frames, "not \"Sprites/Sheet.texture\"", "a sheet that draws the PNG file");
		CheckThrowsWith([&] { convert("", folder.path / "Missing.json"); }, "Missing.json", "a missing sheet");
		CheckThrowsWith([&] { TextureConverter::ConvertImage(folder.path, "Missing.png", "", {}); }, "Missing.png", "a missing image");
	}
}

int main()
{
	// A failed assert writes to the console and does not open a window.
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
	if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
	{
		std::printf("FAILED: COM cannot be initialized for WIC.\n");
		return 1;
	}
	try
	{
		TestLayout();
		TestRoundTrip();
		TestDamage();
		TestHeader();
		TestFiles();
		TestMipSizes();
		TestMipValues();
		TestPremultipliedMips();
		TestNormalMips();
		TestCompression();
		TestNormalCompression();
		TestBuildTexture();
		TestConvertImage();
		std::printf("%d checks, %d failed\n", g_checks, g_failures);
		return g_failures == 0 ? 0 : 1;
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED: %s\n", exception.what());
		return 1;
	}
}
