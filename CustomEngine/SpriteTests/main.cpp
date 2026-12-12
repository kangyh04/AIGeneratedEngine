// Tests the sprite layer without a GPU: PNG decoding of trusted and untrusted data, sprite sheet data and files, the draw orders,
// the screen transform, and levels with sprites. Prints every failed check and returns 1 if there is one.

#include "..\Scene\Level.h"
#include "..\Scene\LevelFile.h"
#include "..\Scene\World.h"
#include "..\Sprites\Billboard.h"
#include "..\Sprites\Png.h"
#include "..\Sprites\Thumbnail.h"
#include "..\Sprites\ScreenTransform.h"
#include "..\Sprites\Sprite.h"
#include "..\Sprites\SpriteOrder.h"
#include "..\Sprites\SpriteSheet.h"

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
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <random>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace
{
	using Sprites::DecodePng;
	using Sprites::Image;
	using Sprites::SpriteSheet;
	using enum Sprites::PngAlpha;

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

	// The function throws std::runtime_error with the fragment in its message.
	template <typename TFunction>
	void CheckThrowsWith(TFunction function, std::string_view fragment, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		bool thrown = false;
		std::string message;
		try
		{
			function();
		}
		catch (const std::runtime_error& exception)
		{
			thrown = true;
			message = exception.what();
		}
		Check(thrown && message.find(fragment) != std::string::npos, std::format("{}: the message is \"{}\" instead of one with \"{}\"",
			expectation, thrown ? message : "(nothing thrown)", fragment), location);
	}

	std::span<const std::byte> Bytes(std::string_view text)
	{
		return std::as_bytes(std::span(text));
	}

	template <size_t N>
	std::vector<std::byte> Bytes(const uint8_t (&data)[N])
	{
		const std::span<const std::byte> bytes = std::as_bytes(std::span(data));
		return std::vector<std::byte>(bytes.begin(), bytes.end());
	}

	// Deletes the folder and what it holds when the test ends, also by an exception.
	struct TemporaryFolder
	{
		TemporaryFolder() : path(std::filesystem::temp_directory_path() / std::format("SpriteTests-{}", _getpid()))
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

	// Data that every corruption test changes this many times, at random places with random bytes, with the same seed in every run.
	constexpr int c_corruptions = 5000;
	constexpr int c_maxChangedBytes = 4;
	constexpr unsigned c_seed = 12345;

	std::vector<std::byte> Corrupt(std::span<const std::byte> data, std::mt19937& random)
	{
		std::uniform_int_distribution<size_t> position(0, data.size() - 1);
		std::uniform_int_distribution<int> byteValue(0, std::numeric_limits<uint8_t>::max());
		std::uniform_int_distribution<int> changedBytes(1, c_maxChangedBytes);
		std::vector<std::byte> corrupted(data.begin(), data.end());
		for (int changed = changedBytes(random); changed > 0; changed--)
		{
			corrupted[position(random)] = static_cast<std::byte>(byteValue(random));
		}
		return corrupted;
	}

	// ---------------------------------------------------------------------------------------------------------------- PNG

	constexpr uint32_t c_maxSize = 4096;

	// Made by a script with zlib; every chunk has its CRC.
	// 3 x 2 RGBA, 8 bits: see c_rgbaPixels.
	constexpr uint8_t c_rgbaPng[] = {
		0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x02,
		0x08, 0x06, 0x00, 0x00, 0x00, 0x9D, 0x74, 0x66, 0x1A, 0x00, 0x00, 0x00, 0x1F, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0xF8, 0xCF, 0xC0, 0xF0,
		0x1F, 0x08, 0x1B, 0x40, 0x14, 0xC3, 0xFF, 0xFF, 0xFF, 0x1D, 0xB8, 0x44, 0xE4, 0xFE, 0x9F, 0x48, 0x31, 0x3A, 0x01, 0x00, 0x89, 0xEA, 0x0B, 0x1B,
		0x9B, 0x94, 0x76, 0x7D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
	};

	// 2 x 1 RGB without alpha, 8 bits: (1, 2, 3) and (250, 251, 252).
	constexpr uint8_t c_rgbPng[] = {
		0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01,
		0x08, 0x02, 0x00, 0x00, 0x00, 0x7B, 0x40, 0xE8, 0xDD, 0x00, 0x00, 0x00, 0x0F, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0x60, 0x64, 0x62, 0xFE,
		0xF5, 0xFB, 0x0F, 0x00, 0x06, 0x03, 0x02, 0xF8, 0xF7, 0xED, 0x11, 0xF1, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
	};

	// A width of 0 with right CRCs.
	constexpr uint8_t c_zeroWidthPng[] = {
		0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
		0x08, 0x06, 0x00, 0x00, 0x00, 0xF0, 0xD7, 0xAF, 0xB7, 0x00, 0x00, 0x00, 0x08, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x03, 0x00, 0x00, 0x00, 0x00,
		0x01, 0x6F, 0xDD, 0xC9, 0x91, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
	};

	// RGBA of 7 bits, which PNG does not have, with right CRCs.
	constexpr uint8_t c_badDepthPng[] = {
		0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
		0x07, 0x06, 0x00, 0x00, 0x00, 0x9D, 0x45, 0x53, 0x58, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0x60, 0x64, 0x62, 0x66,
		0x01, 0x00, 0x00, 0x19, 0x00, 0x0B, 0x38, 0x04, 0x54, 0xB4, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
	};

	// 1 x 1 RGBA with an empty IDAT chunk, with right CRCs.
	constexpr uint8_t c_emptyDataPng[] = {
		0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
		0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00, 0x00, 0x49, 0x44, 0x41, 0x54, 0x35, 0xAF, 0x06, 0x1E, 0x00, 0x00, 0x00,
		0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
	};

	// The straight RGBA of c_rgbaPng.
	constexpr uint8_t c_rgbaPixels[2][3][4] = {
		{ { 255, 0, 0, 255 }, { 0, 255, 0, 128 }, { 0, 0, 255, 0 } },
		{ { 255, 255, 255, 64 }, { 10, 20, 30, 255 }, { 200, 100, 50, 200 } },
	};

	// c_rgbaPixels with the linear color multiplied by alpha and encoded to sRGB again (IEC 61966-2-1), worked out by hand: green 255
	// at alpha 128 is 1 * 128 / 255 = 0.5020 linear, 0.7366 in sRGB, 187.8 as a byte; white at alpha 64 is 0.2510 linear, 137.2;
	// (200, 100, 50) at alpha 200 is (0.5776, 0.1274, 0.0319) linear times 0.7843, (179.4, 89.0, 43.8).
	constexpr uint8_t c_premultipliedPixels[2][3][4] = {
		{ { 255, 0, 0, 255 }, { 0, 188, 0, 128 }, { 0, 0, 0, 0 } },
		{ { 137, 137, 137, 64 }, { 10, 20, 30, 255 }, { 179, 89, 44, 200 } },
	};

	void TestPngValues()
	{
		const Image rgba = DecodePng(Bytes(c_rgbaPng), c_maxSize, Premultiplied);
		Check(rgba.width == 3 && rgba.height == 2 && rgba.pixels.size() == 3 * 2 * 4, "the RGBA image has its size and 4 bytes a pixel");
		int wrong = 0;
		for (size_t y = 0; y < 2; y++)
		{
			for (size_t x = 0; x < 3; x++)
			{
				const uint8_t* const premultiplied = c_premultipliedPixels[y][x];
				const std::byte* const decoded = &rgba.pixels[(y * 3 + x) * 4];
				for (size_t channel = 0; channel < 4; channel++)
				{
					const double expected = premultiplied[channel];
					wrong += std::abs(static_cast<double>(decoded[channel]) - expected) < 1.0 ? 0 : 1;
				}
			}
		}
		Check(wrong == 0, std::format("{} channels of the RGBA image are not the premultiplied colors", wrong));
		Check(rgba.pixels[0] == std::byte{ 255 } && rgba.pixels[3] == std::byte{ 255 } && rgba.pixels[8] == std::byte{ 0 } &&
			rgba.pixels[10] == std::byte{ 0 } && rgba.pixels[11] == std::byte{ 0 }, "opaque pixels keep their color and clear ones are 0");

		const Image rgb = DecodePng(Bytes(c_rgbPng), c_maxSize, Premultiplied);
		constexpr uint8_t c_rgbPixels[] = { 1, 2, 3, 255, 250, 251, 252, 255 };
		const std::vector<std::byte> expected = Bytes(c_rgbPixels);
		Check(rgb.width == 2 && rgb.height == 1 && rgb.pixels == expected, "an image without alpha is opaque");

		const Image straight = DecodePng(Bytes(c_rgbaPng), c_maxSize, Straight);
		const std::span<const std::byte> file = std::as_bytes(std::span(&c_rgbaPixels[0][0][0], sizeof(c_rgbaPixels)));
		Check(straight.width == 3 && straight.height == 2 && std::ranges::equal(straight.pixels, file),
			"straight alpha keeps every byte of the file, also the color of a clear pixel");
		Check(DecodePng(Bytes(c_rgbPng), c_maxSize, Straight).pixels == expected, "an image without alpha is opaque also with straight alpha");

		Check(DecodePng(Bytes(c_rgbaPng), 3, Premultiplied).width == 3, "an image of the largest size loads");
		CheckThrowsWith([] { DecodePng(Bytes(c_rgbaPng), 2, Premultiplied); }, "PNG data: the image is 3 x 2 pixels, not from 1 x 1 to 2 x 2",
			"an image larger than the largest size");
		CheckThrowsWith([] { DecodePng(Bytes(c_zeroWidthPng), c_maxSize, Premultiplied); }, "PNG data: ", "an image of the width 0");
		CheckThrowsWith([] { DecodePng(Bytes(c_badDepthPng), c_maxSize, Premultiplied); }, "PNG data: cannot decode it.\nHRESULT 0x", "a bit depth that PNG lacks");
		CheckThrowsWith([] { DecodePng(Bytes(c_emptyDataPng), c_maxSize, Premultiplied); }, "PNG data: cannot decode it.\nHRESULT 0x", "no image data");
	}

	void TestPngRejects()
	{
		CheckThrowsWith([] { DecodePng({}, c_maxSize, Premultiplied); }, "PNG data: it does not start with the PNG signature.", "no data");
		CheckThrowsWith([] { DecodePng(Bytes("GIF89a\x01\x00\x01\x00"), c_maxSize, Premultiplied); }, "it does not start with the PNG signature", "a GIF");
		CheckThrowsWith([] { DecodePng(Bytes(std::string_view("\xFF\xD8\xFF\xE0\x00\x10JFIF", 10)), c_maxSize, Premultiplied); }, "it does not start with the PNG signature",
			"a JPEG");
		CheckThrowsWith([] { DecodePng(Bytes("not an image at all"), c_maxSize, Premultiplied); }, "it does not start with the PNG signature", "text");

		const std::vector<std::byte> data = Bytes(c_rgbaPng);
		std::vector<std::byte> longer = data;
		longer.push_back(std::byte{ 0 });
		CheckThrowsWith([&] { DecodePng(longer, c_maxSize, Premultiplied); }, "PNG data: 1 bytes follow the IEND chunk.", "a byte after the end");
		std::vector<std::byte> badCrc = data;
		badCrc[data.size() - 1] ^= std::byte{ 1 };
		CheckThrowsWith([&] { DecodePng(badCrc, c_maxSize, Premultiplied); }, std::format("PNG data: the chunk at byte {} fails its CRC check.", data.size() - 12),
			"a wrong CRC");
		std::vector<std::byte> hugeChunk = data;
		hugeChunk[8] = std::byte{ 0x80 };
		CheckThrowsWith([&] { DecodePng(hugeChunk, c_maxSize, Premultiplied); }, "PNG data: the chunk at byte 8 is cut short.", "a chunk longer than the data");

		size_t truncationsLoaded = 0;
		for (size_t size = 0; size < data.size(); size++)
		{
			try
			{
				DecodePng(std::span(data).first(size), c_maxSize, Premultiplied);
				truncationsLoaded++;
			}
			catch (const std::runtime_error&)
			{
			}
		}
		Check(truncationsLoaded == 0, std::format("{} of the {} shortened PNG data load", truncationsLoaded, data.size()));

		// Every bit alone, and the whole byte.
		size_t changesLoaded = 0;
		size_t changes = 0;
		for (size_t position = 0; position < data.size(); position++)
		{
			for (const uint8_t mask : { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0xFF })
			{
				std::vector<std::byte> changed = data;
				changed[position] ^= std::byte{ mask };
				changes++;
				try
				{
					DecodePng(changed, c_maxSize, Premultiplied);
					changesLoaded++;
				}
				catch (const std::runtime_error&)
				{
				}
			}
		}
		Check(changesLoaded == 0, std::format("{} of the {} PNG data with one changed byte load", changesLoaded, changes));

		// A random byte can be the one that was there, which changes nothing.
		std::mt19937 random(c_seed);
		int loaded = 0;
		int corrupted = 0;
		for (int corruption = 0; corruption < c_corruptions; corruption++)
		{
			const std::vector<std::byte> changed = Corrupt(data, random);
			if (changed == data)
			{
				continue;
			}
			corrupted++;
			try
			{
				DecodePng(changed, c_maxSize, Premultiplied);
				loaded++;
			}
			catch (const std::runtime_error&)
			{
			}
		}
		Check(loaded == 0, std::format("{} of the {} corrupted PNG data load", loaded, corrupted));
	}

	void TestPngEncode()
	{
		const std::span<const std::byte> rgba = std::as_bytes(std::span(&c_rgbaPixels[0][0][0], sizeof(c_rgbaPixels)));
		const Image source = { 3, 2, std::vector<std::byte>(rgba.begin(), rgba.end()) };
		const Image decoded = DecodePng(Sprites::EncodeOpaquePng(source), c_maxSize, Straight);
		std::vector<std::byte> opaque = source.pixels;
		for (size_t alpha = 3; alpha < opaque.size(); alpha += 4)
		{
			opaque[alpha] = std::byte{ 255 };
		}
		Check(decoded.width == 3 && decoded.height == 2 && decoded.pixels == opaque, "an encoded image decodes to its colors, opaque");
		for (const Image& wrong : { Image{ 3, 2, std::vector<std::byte>(23) }, Image{ 0, 2, {} } })
		{
			bool thrown = false;
			try
			{
				Sprites::EncodeOpaquePng(wrong);
			}
			catch (const std::invalid_argument&)
			{
				thrown = true;
			}
			Check(thrown, std::format("an image of {} x {} pixels with {} bytes is rejected", wrong.width, wrong.height, wrong.pixels.size()));
		}
	}

	void TestShrink()
	{
		// 4 x 2 pixels, B G R A, shrunk to 2 x 1: each pixel the mean of a 2 x 2 box, rounded.
		const auto bytes = [](std::initializer_list<int> values)
			{
				std::vector<std::byte> result;
				for (const int value : values)
				{
					result.push_back(static_cast<std::byte>(value));
				}
				return result;
			};
		const std::vector<std::byte> source = bytes({
			10, 20, 30, 0,   20, 30, 40, 0,   0, 0, 0, 255,   255, 255, 255, 255,
			30, 40, 50, 0,   40, 50, 61, 0,   0, 0, 0, 255,   255, 255, 255, 255 });
		const Image shrunk = Sprites::ShrinkBgra(4, 2, source, 2);
		Check(shrunk.width == 2 && shrunk.height == 1 && shrunk.pixels == bytes({ 45, 35, 25, 255, 128, 128, 128, 255 }),
			"shrinking takes the mean of each box as RGBA and makes it opaque");
		const Image grown = Sprites::ShrinkBgra(4, 2, source, 8);
		Check(grown.width == 8 && grown.height == 4 && std::equal(grown.pixels.begin(), grown.pixels.begin() + 8,
			bytes({ 30, 20, 10, 255, 30, 20, 10, 255 }).begin()), "a larger width repeats the pixels");
		Check(Sprites::ShrinkBgra(1000, 1, std::vector<std::byte>(4000), 320).height == 1, "a wide image keeps a height of 1");
		for (const auto& [width, height, size] : { std::tuple(4u, 2u, size_t{ 31 }), std::tuple(0u, 2u, size_t{ 0 }) })
		{
			bool thrown = false;
			try
			{
				Sprites::ShrinkBgra(width, height, std::vector<std::byte>(size), 2);
			}
			catch (const std::invalid_argument&)
			{
				thrown = true;
			}
			Check(thrown, std::format("{} bytes of {} x {} pixels are rejected", size, width, height));
		}
	}

	void TestPngFile()
	{
		TemporaryFolder folder;
		const std::filesystem::path path = folder.path / "image.png";
		WriteFile(path, Bytes(c_rgbaPng));
		const Image image = Sprites::LoadPngFile(path, c_maxSize, Premultiplied);
		Check(image.width == 3 && image.height == 2 && image.pixels == DecodePng(Bytes(c_rgbaPng), c_maxSize, Premultiplied).pixels, "a PNG file loads as its data");

		const std::string source = std::format("PNG file {}", (folder.path / "missing.png").string());
		CheckThrowsWith([&] { Sprites::LoadPngFile(folder.path / "missing.png", c_maxSize, Premultiplied); }, source + ": cannot read it.", "a missing file");
		const std::vector<std::byte> data = Bytes(c_rgbaPng);
		WriteFile(path, std::span(data).first(data.size() - 1));
		CheckThrowsWith([&] { Sprites::LoadPngFile(path, c_maxSize, Premultiplied); }, std::format("PNG file {}: the chunk at byte", path.string()),
			"the errors of a file name it");
		WriteFile(path, {});
		CheckThrowsWith([&] { Sprites::LoadPngFile(path, c_maxSize, Premultiplied); }, std::format("PNG file {}: it does not start", path.string()), "an empty file");
	}

	// ---------------------------------------------------------------------------------------------------------------- Sprite sheets

	// A sheet as people write them, without a line break at the end so that every shorter text is not JSON.
	constexpr std::string_view c_sampleSheet = R"({
  "format": "CustomEngine.SpriteSheet",
  "version": 1,
  "image": "Sprites/Hero.png",
  "filter": "linear",
  "frames": [
    { "name": "idle", "x": 0, "y": 0, "width": 16, "height": 24, "pivot": [0.5, 1] },
    { "name": "run 0", "x": 16, "y": 8, "width": 8, "height": 16, "pivot": [0, 0.25] }
  ],
  "note": "members of other names are ignored"
})";

	std::string SheetText(std::string_view filter, std::string_view frames)
	{
		return std::format(R"({{"format": "CustomEngine.SpriteSheet", "version": 1, "image": "a.png", "filter": "{}", "frames": [{}]}})", filter, frames);
	}

	std::string FrameText(std::string_view name, std::string_view x, std::string_view width, std::string_view pivot)
	{
		return std::format(R"({{"name": "{}", "x": {}, "y": 0, "width": {}, "height": 1, "pivot": {}}})", name, x, width, pivot);
	}

	void TestSheetValues()
	{
		const SpriteSheet sheet = SpriteSheet::Load(Bytes(c_sampleSheet));
		Check(sheet.GetImage() == "Sprites/Hero.png" && sheet.GetFilter() == Sprites::SpriteFilter::Linear, "the image and the filter");
		const Sprites::SpriteFrame* const idle = sheet.FindFrame("idle");
		const Sprites::SpriteFrame* const run = sheet.FindFrame("run 0");
		Check(idle != nullptr && idle->x == 0 && idle->y == 0 && idle->width == 16 && idle->height == 24 && idle->pivot.x == 0.5f && idle->pivot.y == 1.0f,
			"the first frame");
		Check(run != nullptr && run->x == 16 && run->y == 8 && run->width == 8 && run->height == 16 && run->pivot.x == 0.0f && run->pivot.y == 0.25f,
			"the second frame");
		Check(sheet.FindFrame("run") == nullptr && sheet.FindFrame("") == nullptr && sheet.FindFrame("IDLE") == nullptr,
			"no frame for names that the sheet lacks");
		Check(SpriteSheet::Load(Bytes(SheetText("point", ""))).GetFilter() == Sprites::SpriteFilter::Point, "the point filter, and no frames");

		sheet.CheckImageSize(24, 24);
		CheckThrowsWith([&] { sheet.CheckImageSize(23, 24); },
			"Sprite sheet data, frames[1]: the frame \"run 0\" at (16, 8) of 8 x 16 pixels reaches past the image of 23 x 24 pixels.", "a frame past the right");
		CheckThrowsWith([&] { sheet.CheckImageSize(24, 23); }, "frames[0]: the frame \"idle\"", "a frame past the bottom");
		const SpriteSheet edge = SpriteSheet::Load(Bytes(SheetText("point", FrameText("edge", "4294967295", "1", "[0, 0]"))));
		CheckThrowsWith([&] { edge.CheckImageSize(UINT32_MAX, UINT32_MAX); }, "reaches past the image", "a frame whose end does not fit 32 bits");
	}

	void TestSheetErrors()
	{
		struct LoadError
		{
			std::string text;
			std::string fragment;
		};
		const auto one = [](std::string_view frame) { return SheetText("point", frame); };
		const auto frame = [](std::string_view members) { return SheetText("point", std::format("{{{}}}", members)); };
		const std::vector<LoadError> errors = {
			{ "not JSON", "Sprite sheet data, JSON line 1" },
			{ "[]", "Sprite sheet data, the root: it is not an object." },
			{ R"({"format": "CustomEngine.AnimationClip", "version": 1, "image": "a.png", "filter": "point", "frames": []})",
				"the root: the format is not \"CustomEngine.SpriteSheet\"" },
			{ R"({"version": 1, "image": "a.png", "filter": "point", "frames": []})", "the root: \"format\" is missing" },
			{ R"({"format": "CustomEngine.SpriteSheet", "version": 2, "image": "a.png", "filter": "point", "frames": []})", "the version is 2 instead of 1" },
			{ R"({"format": "CustomEngine.SpriteSheet", "version": "1", "image": "a.png", "filter": "point", "frames": []})", "the version is not 1" },
			{ R"({"format": "CustomEngine.SpriteSheet", "image": "a.png", "filter": "point", "frames": []})", "\"version\" is missing" },
			{ R"({"format": "CustomEngine.SpriteSheet", "version": 1, "filter": "point", "frames": []})", "\"image\" is missing" },
			{ R"({"format": "CustomEngine.SpriteSheet", "version": 1, "image": 3, "filter": "point", "frames": []})", "\"image\" is not a string" },
			{ R"({"format": "CustomEngine.SpriteSheet", "version": 1, "image": "a.png", "frames": []})", "\"filter\" is missing" },
			{ SheetText("bilinear", ""), "the root: the filter \"bilinear\" is not point or linear" },
			{ R"({"format": "CustomEngine.SpriteSheet", "version": 1, "image": "a.png", "filter": "point"})", "\"frames\" is missing" },
			{ R"({"format": "CustomEngine.SpriteSheet", "version": 1, "image": "a.png", "filter": "point", "frames": {}})", "\"frames\" is not an array" },
			{ one("1"), "Sprite sheet data, frames[0]: it is not an object." },
			{ frame(R"("x": 0, "y": 0, "width": 1, "height": 1, "pivot": [0, 0])"), "frames[0]: \"name\" is missing" },
			{ one(FrameText("", "0", "1", "[0, 0]")), "frames[0]: the name is empty" },
			{ frame(R"("name": "a", "y": 0, "width": 1, "height": 1, "pivot": [0, 0])"), "frames[0]: \"x\" is missing" },
			{ frame(R"("name": "a", "x": 0, "width": 1, "height": 1, "pivot": [0, 0])"), "frames[0]: \"y\" is missing" },
			{ frame(R"("name": "a", "x": 0, "y": 0, "height": 1, "pivot": [0, 0])"), "frames[0]: \"width\" is missing" },
			{ frame(R"("name": "a", "x": 0, "y": 0, "width": 1, "pivot": [0, 0])"), "frames[0]: \"height\" is missing" },
			{ frame(R"("name": "a", "x": 0, "y": 0, "width": 1, "height": 1)"), "frames[0]: \"pivot\" is missing" },
			{ one(FrameText("a", "-1", "1", "[0, 0]")), "frames[0]: \"x\" is not an integer from 0 to 4294967295" },
			{ one(FrameText("a", "0.5", "1", "[0, 0]")), "\"x\" is not an integer from 0 to 4294967295" },
			{ one(FrameText("a", "4294967296", "1", "[0, 0]")), "\"x\" is not an integer from 0 to 4294967295" },
			{ one(FrameText("a", "\"0\"", "1", "[0, 0]")), "\"x\" is not an integer from 0 to 4294967295" },
			{ one(FrameText("a", "0", "0", "[0, 0]")), "frames[0]: the frame is 0 x 1 pixels, which is empty" },
			{ frame(R"("name": "a", "x": 0, "y": 0, "width": 1, "height": 0, "pivot": [0, 0])"), "the frame is 1 x 0 pixels, which is empty" },
			{ one(FrameText("a", "0", "1", "[0]")), "frames[0]: \"pivot\" is not an array of two numbers from 0 to 1" },
			{ one(FrameText("a", "0", "1", "[0, 0, 0]")), "\"pivot\" is not an array of two numbers from 0 to 1" },
			{ one(FrameText("a", "0", "1", "[0, 1.5]")), "\"pivot\" is not an array of two numbers from 0 to 1" },
			{ one(FrameText("a", "0", "1", "[-0.25, 0]")), "\"pivot\" is not an array of two numbers from 0 to 1" },
			{ one(FrameText("a", "0", "1", "[0, \"0\"]")), "\"pivot\" is not an array of two numbers from 0 to 1" },
			{ one(FrameText("a", "0", "1", "[1e39, 0]")), "\"pivot\" is not an array of two numbers from 0 to 1" },
			{ one(FrameText("a", "0", "1", "{}")), "frames[0]: \"pivot\" is not an array" },
			{ one(FrameText("a", "0", "1", "[0, 0]") + ", " + FrameText("b", "1", "1", "[0, 0]") + ", " + FrameText("a", "2", "1", "[0, 0]")),
				"frames[2]: another frame is named \"a\"" },
		};
		for (const LoadError& error : errors)
		{
			CheckThrowsWith([&] { SpriteSheet::Load(Bytes(error.text)); }, error.fragment, "the sheet " + error.text);
		}
	}

	void TestSheetDamage()
	{
		const std::span<const std::byte> data = Bytes(c_sampleSheet);
		size_t truncationsLoaded = 0;
		for (size_t size = 0; size < data.size(); size++)
		{
			try
			{
				SpriteSheet::Load(data.first(size));
				truncationsLoaded++;
			}
			catch (const std::runtime_error&)
			{
			}
		}
		Check(truncationsLoaded == 0, std::format("{} of the {} shortened sheets load", truncationsLoaded, data.size()));

		std::mt19937 random(c_seed);
		int loaded = 0;
		int rejected = 0;
		int wrongFrames = 0;
		for (int corruption = 0; corruption < c_corruptions; corruption++)
		{
			try
			{
				const SpriteSheet sheet = SpriteSheet::Load(Corrupt(data, random));
				loaded++;
				// What the graphics module does with a sheet.
				try
				{
					sheet.CheckImageSize(24, 24);
				}
				catch (const std::runtime_error&)
				{
				}
				const Sprites::SpriteFrame* const idle = sheet.FindFrame("idle");
				wrongFrames += idle != nullptr && (idle->width == 0 || !(idle->pivot.x >= 0.0f && idle->pivot.x <= 1.0f)) ? 1 : 0;
			}
			catch (const std::runtime_error&)
			{
				rejected++;
			}
		}
		Check(loaded + rejected == c_corruptions && wrongFrames == 0, "every corrupted sheet loads with valid frames or throws std::runtime_error");
		std::printf("corrupted sheets: %d loaded, %d rejected\n", loaded, rejected);
	}

	void TestSheetFile()
	{
		TemporaryFolder folder;
		const std::filesystem::path path = folder.path / "sheet.json";
		WriteFile(path, Bytes(c_sampleSheet));
		Check(SpriteSheet::LoadFile(path).FindFrame("run 0") != nullptr, "a sheet file loads");
		CheckThrowsWith([&] { SpriteSheet::LoadFile(folder.path / "missing.json"); }, (folder.path / "missing.json").string(), "a missing file names its path");
		const std::string bad = SheetText("point", FrameText("a", "0", "0", "[0, 0]"));
		WriteFile(path, Bytes(bad));
		CheckThrowsWith([&] { SpriteSheet::LoadFile(path); }, std::format("Sprite sheet file {}, frames[0]: the frame is 0 x 1 pixels", path.string()),
			"the errors of a file name it");
		WriteFile(path, Bytes(SheetText("point", FrameText("a", "8", "1", "[0, 0]"))));
		CheckThrowsWith([&] { SpriteSheet::LoadFile(path).CheckImageSize(8, 8); }, std::format("Sprite sheet file {}, frames[0]: the frame \"a\"", path.string()),
			"and the frames past the image");
	}

	// ---------------------------------------------------------------------------------------------------------------- Draw orders

	struct DepthDraw
	{
		float viewDepth;
		size_t sequence;
	};

	struct OrderDraw
	{
		int32_t order;
		size_t sequence;
	};

	void TestDrawOrders()
	{
		const float nan = std::numeric_limits<float>::quiet_NaN();
		const float infinity = std::numeric_limits<float>::infinity();
		std::vector<DepthDraw> depths = { { 1.0f, 0 }, { 3.0f, 1 }, { 1.0f, 2 }, { nan, 3 }, { -2.0f, 4 }, { 3.0f, 5 }, { infinity, 6 }, { 0.0f, 7 },
			{ -0.0f, 8 } };
		Sprites::SortFarToNear(std::span(depths));
		std::vector<size_t> sequences;
		for (const DepthDraw& draw : depths)
		{
			sequences.push_back(draw.sequence);
		}
		// std::strong_order puts a positive NaN above infinity and 0 above -0.
		Check(sequences == std::vector<size_t>{ 3, 6, 1, 5, 0, 2, 7, 8, 4 }, "translucent draws go far to near, NaN first, ties in the order of the world");

		std::vector<DepthDraw> reversed(depths.rbegin(), depths.rend());
		Sprites::SortFarToNear(std::span(reversed));
		bool same = true;
		for (size_t i = 0; i < depths.size(); i++)
		{
			same = same && reversed[i].sequence == depths[i].sequence;
		}
		Check(same, "the order does not depend on the order before");

		std::vector<OrderDraw> orders = { { 2, 0 }, { -1, 1 }, { 2, 2 }, { 0, 3 }, { INT32_MIN, 4 }, { -1, 5 }, { INT32_MAX, 6 } };
		Sprites::SortByOrder(std::span(orders));
		sequences.clear();
		for (const OrderDraw& draw : orders)
		{
			sequences.push_back(draw.sequence);
		}
		Check(sequences == std::vector<size_t>{ 4, 1, 5, 3, 0, 2, 6 }, "screen draws go by order, ties in the order of the world");
		std::vector<OrderDraw> none;
		Sprites::SortByOrder(std::span(none));
		Check(none.empty(), "no draws");
	}

	// ---------------------------------------------------------------------------------------------------------------- Screen transform

	// Where a point in clip space shows in pixels of the window from its top left corner: through the viewport of a render target
	// of the target size, which the window shows stretched.
	Math::Vector2 ToWindowPixel(const Math::Vector3& clip, uint32_t targetWidth, uint32_t targetHeight, uint32_t windowWidth,
		uint32_t windowHeight)
	{
		const float targetX = (clip.x + 1.0f) * 0.5f * static_cast<float>(targetWidth);
		const float targetY = (1.0f - clip.y) * 0.5f * static_cast<float>(targetHeight);
		return { targetX * static_cast<float>(windowWidth) / static_cast<float>(targetWidth),
			targetY * static_cast<float>(windowHeight) / static_cast<float>(targetHeight) };
	}

	void TestScreenTransform()
	{
		constexpr float c_pixelTolerance = 1.0f / 64.0f;
		constexpr uint32_t c_windowWidth = 2561;
		constexpr uint32_t c_windowHeight = 1441;
		const Sprites::SpriteFrame frame = { 3, 5, 12, 7, { 0.25f, 0.75f } };
		const Math::Vector2 position = { 100.0f, 40.5f };
		constexpr float c_scale = 3.0f;

		const Math::Matrix4x4 transform = Sprites::QuadToScreen(frame, position, c_scale, c_windowWidth, c_windowHeight);
		const Math::Vector3 pivot = Math::TransformPoint({ frame.pivot.x, frame.pivot.y, 0.0f }, transform);
		const Math::Vector3 left = Math::TransformPoint({ 0.0f, frame.pivot.y, 0.0f }, transform);
		const Math::Vector3 right = Math::TransformPoint({ 1.0f, frame.pivot.y, 0.0f }, transform);
		const Math::Vector3 top = Math::TransformPoint({ frame.pivot.x, 0.0f, 0.0f }, transform);
		const Math::Vector3 bottom = Math::TransformPoint({ frame.pivot.x, 1.0f, 0.0f }, transform);

		// The render target as large as the window, and halved as the high resolution policy rounds it.
		const std::array<std::array<uint32_t, 2>, 2> targets = { { { c_windowWidth, c_windowHeight },
			{ (c_windowWidth + 1) / 2, (c_windowHeight + 1) / 2 } } };
		for (const std::array<uint32_t, 2>& target : targets)
		{
			const auto show = [&](const Math::Vector3& clip)
			{
				return ToWindowPixel(clip, target[0], target[1], c_windowWidth, c_windowHeight);
			};
			const std::string size = std::format("on a {}x{} render target", target[0], target[1]);
			const Math::Vector2 pivotPixel = show(pivot);
			Check(std::abs(pivotPixel.x - position.x) < c_pixelTolerance && std::abs(pivotPixel.y - position.y) < c_pixelTolerance,
				"the pivot shows at the position in window pixels " + size);
			Check(std::abs(show(right).x - show(left).x - static_cast<float>(frame.width) * c_scale) < c_pixelTolerance,
				"the frame is width * scale window pixels wide " + size);
			Check(std::abs(show(bottom).y - show(top).y - static_cast<float>(frame.height) * c_scale) < c_pixelTolerance,
				"the frame is height * scale window pixels high, its top row at the top " + size);
		}
	}

	// ---------------------------------------------------------------------------------------------------------------- Billboards

	Math::Vector3 Row(const Math::Matrix4x4& matrix, int row)
	{
		return { matrix.m[row][0], matrix.m[row][1], matrix.m[row][2] };
	}

	bool Near(const Math::Vector3& a, const Math::Vector3& b, float tolerance)
	{
		return Math::Length(a - b) <= tolerance;
	}

	// Upright, its front along the horizontal part of toLight, and a rotation: unit axes, right-handed, nothing else.
	bool FacesHorizontally(const Math::Matrix4x4& rotation, const Math::Vector3& toLight, float tolerance)
	{
		const Math::Vector3 horizontal = Math::Normalize(Math::Vector3{ toLight.x, 0.0f, toLight.z });
		const Math::Vector3 up = { 0.0f, 1.0f, 0.0f };
		const Math::Vector3 front = Row(rotation, 2);
		return Near(front, horizontal, tolerance) && Near(Row(rotation, 1), up, tolerance) &&
			Near(Row(rotation, 0), Math::Cross(up, front), tolerance) && Near(Row(rotation, 3), {}, 0.0f) && rotation.m[3][3] == 1.0f &&
			rotation.m[0][3] == 0.0f && rotation.m[1][3] == 0.0f && rotation.m[2][3] == 0.0f;
	}

	void TestShadowBillboard()
	{
		constexpr float c_tolerance = 1e-5f;
		const Math::Vector3 position = { -0.7f, -0.51f, 0.45f };

		// The direction of the sun of the demo, axes, and directions that are almost vertical, lie in every quadrant or are long.
		const Math::Vector3 towardLights[] = { { 0.5809f, 0.1644f, -0.7972f }, { 1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f },
			{ 0.0f, 0.0f, -1.0f }, { 0.001f, 1.0f, 0.0f }, { 0.0f, -1.0f, -0.001f }, { -3.0f, 2.0f, 4.0f }, { 2.5f, -0.5f, -0.25f },
			{ -1000.0f, 5.0f, -2000.0f } };
		for (const Math::Vector3& toLight : towardLights)
		{
			const std::string light = std::format("({}, {}, {})", toLight.x, toLight.y, toLight.z);
			const Math::Matrix4x4 directional = Sprites::ShadowBillboardRotation(position, { toLight.x, toLight.y, toLight.z, 0.0f });
			Check(FacesHorizontally(directional, toLight, c_tolerance), "a billboard stands upright and faces a directional light toward " + light);
			const Math::Vector3 lightPosition = position + toLight;
			const Math::Matrix4x4 positional =
				Sprites::ShadowBillboardRotation(position, { lightPosition.x, lightPosition.y, lightPosition.z, 1.0f });
			Check(FacesHorizontally(positional, toLight, c_tolerance), "a billboard stands upright and faces a light at its offset " + light);
		}

		// Lights that see it edge on: it stays upright, with some turn.
		const Math::Vector4 edgeOnLights[] = { { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, -1.0f, 0.0f, 0.0f }, { -0.0f, 1.0f, -0.0f, 0.0f },
			{ position.x, position.y + 2.0f, position.z, 1.0f }, { position.x, position.y, position.z, 1.0f } };
		for (const Math::Vector4& light : edgeOnLights)
		{
			const Math::Matrix4x4 rotation = Sprites::ShadowBillboardRotation(position, light);
			const Math::Vector3 front = Row(rotation, 2);
			Check(front.y == 0.0f && std::abs(Math::Length(front) - 1.0f) <= c_tolerance &&
				FacesHorizontally(rotation, front, c_tolerance), std::format("a light at ({}, {}, {}, {}) above, below or at the billboard "
				"leaves it upright", light.x, light.y, light.z, light.w));
		}

		// Random lights all around, the same in every run.
		std::mt19937 random(c_seed);
		std::uniform_real_distribution<float> coordinate(-10.0f, 10.0f);
		constexpr int c_randomLights = 1000;
		int facing = 0;
		for (int i = 0; i < c_randomLights; i++)
		{
			const Math::Vector3 lightPosition = { coordinate(random), coordinate(random), coordinate(random) };
			const Math::Matrix4x4 rotation =
				Sprites::ShadowBillboardRotation(position, { lightPosition.x, lightPosition.y, lightPosition.z, 1.0f });
			facing += FacesHorizontally(rotation, lightPosition - position, c_tolerance) ? 1 : 0;
		}
		Check(facing == c_randomLights, std::format("billboards face {} of {} random lights", facing, c_randomLights));

		// The billboard keeps the position and the scale of the world matrix of its game object, and drops its rotation.
		const Math::Vector3 scale = { 2.0f, 3.0f, 0.5f };
		const Math::Matrix4x4 world = Math::Scaling(scale) * Math::RotationAxis({ 1.0f, 2.0f, -0.5f }, 0.9f) * Math::Translation(position);
		const Math::Matrix4x4 rotation = Sprites::ShadowBillboardRotation(position, { -3.0f, 2.0f, 4.0f, 0.0f });
		const Math::Matrix4x4 billboard = Sprites::Billboard(world, rotation);
		Check(Near(Row(billboard, 0), Row(rotation, 0) * scale.x, c_tolerance) && Near(Row(billboard, 1), Row(rotation, 1) * scale.y, c_tolerance) &&
			Near(Row(billboard, 2), Row(rotation, 2) * scale.z, c_tolerance), "the billboard has the scale of the game object along the turned axes");
		Check(Near(Row(billboard, 3), position, c_tolerance) && billboard.m[3][3] == 1.0f, "the billboard is at the position of the game object");
		Check(Near(Math::TransformPoint({ 0.0f, 0.0f, 0.0f }, billboard), position, c_tolerance), "the pivot stays at the game object");
	}

	// ---------------------------------------------------------------------------------------------------------------- Levels

	void TestLevelRoundTrip()
	{
		Scene::World world;
		Scene::Level& level = world.AddLevel();
		Scene::GameObject* const tree = level.CreateGameObject("Tree");
		Sprites::SpriteRenderer* const sprite = tree->AddComponent<Sprites::SpriteRenderer>();
		sprite->sheet = "Sprites/Trees.json";
		sprite->frame = "oak";
		sprite->color = { 0.5f, 0.25f, 1.0f, 0.75f };
		sprite->pixelsPerUnit = 32.0f;
		sprite->translucent = true;
		sprite->alphaCutoff = 0.125f;
		sprite->billboard = true;
		Scene::GameObject* const icon = level.CreateGameObject("Icon");
		Sprites::ScreenSprite* const screen = icon->AddComponent<Sprites::ScreenSprite>();
		screen->sheet = "Sprites/Hud.json";
		screen->frame = "coin";
		screen->position = { 12.5f, -3.0f };
		screen->scale = 4.0f;
		screen->order = -7;
		Check(tree->GetComponent<Sprites::Sprite>() == sprite && icon->GetComponent<Sprites::Sprite>() == screen, "both kinds are sprites");

		const std::vector<std::byte> data = Scene::LevelFile::Save(level);
		const Scene::Level& loaded = Scene::LevelFile::Load(world, data);
		Check(Scene::LevelFile::Save(loaded) == data, "a level with sprites saves and loads the same");
		const Sprites::SpriteRenderer* const loadedSprite = loaded.GetGameObjects()[0]->GetComponent<Sprites::SpriteRenderer>();
		const Sprites::ScreenSprite* const loadedScreen = loaded.GetGameObjects()[1]->GetComponent<Sprites::ScreenSprite>();
		Check(loadedSprite != nullptr && loadedSprite->sheet == sprite->sheet && loadedSprite->frame == "oak" && loadedSprite->color.y == 0.25f &&
			loadedSprite->color.w == 0.75f && loadedSprite->pixelsPerUnit == 32.0f && loadedSprite->translucent && loadedSprite->alphaCutoff == 0.125f &&
			loadedSprite->billboard, "every property of a world sprite loads");
		Check(loadedScreen != nullptr && loadedScreen->sheet == screen->sheet && loadedScreen->frame == "coin" && loadedScreen->position.x == 12.5f &&
			loadedScreen->position.y == -3.0f && loadedScreen->scale == 4.0f && loadedScreen->order == -7 && loadedScreen->color.x == 1.0f,
			"every property of a screen sprite loads");
	}
}

int main()
{
	// A failed assert writes to the console and does not open a window.
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

	// WIC needs COM on the thread.
	if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
	{
		std::printf("FAILED: COM does not initialize\n");
		return 1;
	}
	int result = 1;
	try
	{
		TestPngValues();
		TestPngRejects();
		TestPngFile();
		TestPngEncode();
		TestShrink();
		TestSheetValues();
		TestSheetErrors();
		TestSheetDamage();
		TestSheetFile();
		TestDrawOrders();
		TestScreenTransform();
		TestShadowBillboard();
		TestLevelRoundTrip();
		std::printf("%d checks, %d failed\n", g_checks, g_failures);
		result = g_failures == 0 ? 0 : 1;
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
	}
	CoUninitialize();
	return result;
}
