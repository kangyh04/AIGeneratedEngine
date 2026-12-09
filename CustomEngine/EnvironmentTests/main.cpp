// Tests environments without a GPU: 16-bit floats, Radiance pictures with what they reject, the cube map faces, the conversion of a
// panorama into the specular and irradiance cubes, the sun taken out of it, the environment BRDF table, and environment data and
// files with what they reject.
// Prints every failed check and returns 1 if there is one.
#include "..\Environments\EnvironmentBrdf.h"
#include "..\Environments\EnvironmentFile.h"
#include "..\Environments\EnvironmentFilter.h"
#include "..\Environments\Half.h"
#include "..\Environments\Hdr.h"

#include <process.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <numbers>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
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

	bool Near(float a, float b, float tolerance)
	{
		return std::fabs(a - b) <= tolerance;
	}

	// Deletes the folder and what it holds when the test ends, also by an exception.
	struct TemporaryFolder
	{
		TemporaryFolder() : path(std::filesystem::temp_directory_path() / std::format("EnvironmentTests-{}", _getpid()))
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

	void TestHalf()
	{
		using Environments::FromHalf;
		using Environments::ToHalf;
		constexpr uint16_t c_one = 0x3C00;
		constexpr uint16_t c_maxHalfBits = 0x7BFF;
		constexpr uint16_t c_infinity = 0x7C00;
		Check(ToHalf(1.0f) == c_one && FromHalf(c_one) == 1.0f, "1 is the half 0x3C00");
		Check(ToHalf(Environments::c_maxHalf) == c_maxHalfBits && FromHalf(c_maxHalfBits) == Environments::c_maxHalf, "the largest half is 65504");
		Check(ToHalf(70000.0f) == c_infinity, "a value beyond the largest half becomes infinity");
		// 1 + 2^-11 lies halfway between 1 and the next half, 1 + 2^-10, and rounds to the even one.
		Check(ToHalf(1.0f + std::ldexp(1.0f, -11)) == c_one && ToHalf(1.0f + 1.5f * std::ldexp(1.0f, -11)) == c_one + 1, "a value rounds to the nearest half");
	}

	std::vector<std::byte> HdrFile(std::string_view header, std::initializer_list<uint8_t> pixels)
	{
		std::vector<std::byte> data;
		for (const char c : header)
		{
			data.push_back(static_cast<std::byte>(c));
		}
		for (const uint8_t value : pixels)
		{
			data.push_back(static_cast<std::byte>(value));
		}
		return data;
	}

	// Red, green and blue of a pixel of the picture.
	bool PixelIs(const Environments::HdrImage& image, uint32_t x, uint32_t y, float red, float green, float blue)
	{
		const float* const pixel = image.pixels.data() + (size_t{ y } * image.width + x) * 3;
		return pixel[0] == red && pixel[1] == green && pixel[2] == blue;
	}

	constexpr std::string_view c_source = "Test picture";

	void TestHdrFlat()
	{
		// Header lines that do not change the pixels are skipped, and EXPOSURE=2 halves the values. Each row is narrower than 8, so
		// 2, 2, 0, 136 starts the second row as a pixel and not as the new encoding; 1, 1, 1, 1 after it repeats it once.
		const std::vector<std::byte> data = HdrFile("#?RGBE\n# A comment\nGAMMA=1\nEXPOSURE=2\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 2\n",
			{ 128, 64, 0, 129, 0, 0, 0, 0, 2, 2, 0, 136, 1, 1, 1, 1 });
		const Environments::HdrImage image = Environments::LoadHdr(data, c_source);
		Check(image.width == 2 && image.height == 2 && image.pixels.size() == 12, "a flat picture of 2 x 2 pixels");
		// (mantissa + 0.5) * 2^(exponent - 136) / exposure.
		Check(PixelIs(image, 0, 0, 128.5f / 256.0f, 64.5f / 256.0f, 0.5f / 256.0f), "a pixel is (mantissa + 0.5) * 2^(exponent - 136) divided by the exposure");
		Check(PixelIs(image, 1, 0, 0.0f, 0.0f, 0.0f), "the exponent 0 gives 0");
		Check(PixelIs(image, 0, 1, 1.25f, 1.25f, 0.25f) && PixelIs(image, 1, 1, 1.25f, 1.25f, 0.25f),
			"a row narrower than 8 starting with 2, 2 is old, and 1, 1, 1, n repeats the pixel before");
	}

	void TestHdrOldRle()
	{
		const Environments::HdrImage image = Environments::LoadHdr(HdrFile("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 6\n",
			{ 10, 20, 30, 130, 1, 1, 1, 2, 40, 50, 60, 0, 1, 1, 1, 2 }), c_source);
		const float a[] = { 10.5f / 64.0f, 20.5f / 64.0f, 30.5f / 64.0f };
		Check(PixelIs(image, 0, 0, a[0], a[1], a[2]) && PixelIs(image, 2, 0, a[0], a[1], a[2]) && PixelIs(image, 3, 0, 0.0f, 0.0f, 0.0f) &&
			PixelIs(image, 5, 0, 0.0f, 0.0f, 0.0f), "old run-length encoding repeats the pixel before");

		// A marker right after a marker counts in units of 256: 43 + 1 * 256 repeats fill a row of 300.
		std::vector<uint8_t> pixels = { 10, 20, 30, 130, 1, 1, 1, 43, 1, 1, 1, 1 };
		std::string header = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 300\n";
		std::vector<std::byte> data(header.size() + pixels.size());
		std::memcpy(data.data(), header.data(), header.size());
		std::memcpy(data.data() + header.size(), pixels.data(), pixels.size());
		const Environments::HdrImage wide = Environments::LoadHdr(data, c_source);
		Check(wide.width == 300 && PixelIs(wide, 299, 0, a[0], a[1], a[2]) && PixelIs(wide, 44, 0, a[0], a[1], a[2]),
			"each marker that follows a marker shifts its count by 8 more bits");
	}

	void TestHdrNewRle()
	{
		// Red is a run, green literals, blue two runs and the exponent a run; the second row starts red with an empty literal.
		const std::vector<std::byte> data = HdrFile("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 8\n",
			{
				2, 2, 0, 8, 136, 64, 8, 0, 16, 32, 48, 64, 80, 96, 112, 132, 0, 132, 128, 136, 129,
				2, 2, 0, 8, 0, 136, 64, 8, 0, 16, 32, 48, 64, 80, 96, 112, 132, 0, 132, 128, 136, 129,
			});
		const Environments::HdrImage image = Environments::LoadHdr(data, c_source);
		bool matches = image.width == 8 && image.height == 2;
		for (uint32_t y = 0; y < 2; y++)
		{
			for (uint32_t x = 0; x < 8; x++)
			{
				matches = matches && PixelIs(image, x, y, 64.5f / 128.0f, (16.0f * x + 0.5f) / 128.0f, (x < 4 ? 0.5f : 128.5f) / 128.0f);
			}
		}
		Check(matches, "new run-length encoding codes red, green, blue and the exponent as runs and literals");
	}

	void TestHdrRejections()
	{
		const std::string header = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n";
		const auto load = [](std::vector<std::byte> data) { return [data] { Environments::LoadHdr(data, c_source); }; };
		CheckThrowsWith(load(HdrFile("BM\n\n-Y 1 +X 1\n", { 1, 2, 3, 4 })), "Test picture: it does not start with", "data that is not a Radiance picture");
		CheckThrowsWith(load(HdrFile("#?RADIANCE\nFORMAT=32-bit_rle_xyze\n\n-Y 1 +X 1\n", { 1, 2, 3, 4 })),
			"the format is \"32-bit_rle_xyze\" instead of \"32-bit_rle_rgbe\"", "another format");
		CheckThrowsWith(load(HdrFile("#?RADIANCE\nEXPOSURE=0\n\n-Y 1 +X 1\n", { 1, 2, 3, 4 })), "the exposure \"0\" is not a finite number above 0",
			"an exposure of 0");
		CheckThrowsWith(load(HdrFile("#?RADIANCE\n" + std::string(Environments::c_maxHdrHeaderBytes, 'a'), {})),
			"the header does not end with an empty line within 65536 bytes", "a header without its end");
		CheckThrowsWith(load(HdrFile(header + "+Y 1 +X 1\n", { 1, 2, 3, 4 })), "does not start with \"-Y \"", "rows from the bottom");
		CheckThrowsWith(load(HdrFile(header + "-Y 1 -X 1\n", { 1, 2, 3, 4 })), "does not go on with \" +X \"", "pixels from the right");
		CheckThrowsWith(load(HdrFile(header + "-Y 0 +X 1\n", {})), "the height is 0 instead of 1 to 4096", "a height of 0");
		CheckThrowsWith(load(HdrFile(header + "-Y 4097 +X 1\n", {})), "the height is 4097 instead of 1 to 4096", "a height above the limit");
		CheckThrowsWith(load(HdrFile(header + "-Y 1 +X 8193\n", {})), "the width is 8193 instead of 1 to 8192", "a width above the limit");
		CheckThrowsWith(load(HdrFile(header + "-Y 1 +X 1 x\n", { 1, 2, 3, 4 })), "the resolution line goes on after the width", "more after the width");
		CheckThrowsWith(load(HdrFile(header + "-Y 2 +X 1\n", { 1, 2, 3, 4 })), "Test picture, row 1: the data ends in the row", "data cut short");
		CheckThrowsWith(load(HdrFile(header + "-Y 1 +X 1\n", { 1, 2, 3, 4, 5 })), "1 bytes follow the last row", "data after the last row");
		CheckThrowsWith(load(HdrFile(header + "-Y 1 +X 8\n", { 2, 2, 0, 9 })), "row 0: the new run-length encoding gives the width 9 instead of 8",
			"a new row of another width");
		CheckThrowsWith(load(HdrFile(header + "-Y 1 +X 8\n", { 2, 2, 0, 8, 137, 1 })), "row 0: a run of 9 bytes at pixel 0 pass the end of the row",
			"a run past the end of a new row");
		CheckThrowsWith(load(HdrFile(header + "-Y 1 +X 8\n", { 2, 2, 0, 8, 4, 1, 2, 3, 4, 5 })), "5 literal bytes at pixel 4 pass the end of the row",
			"literals past the end of a new row");
		CheckThrowsWith(load(HdrFile(header + "-Y 1 +X 4\n", { 10, 20, 30, 130, 1, 1, 1, 4 })), "row 0: a repeat of 4 at pixel 1 passes the end of the row",
			"a repeat past the end of an old row");
		CheckThrowsWith(load(HdrFile(header + "-Y 1 +X 4\n", { 10, 20, 30, 130, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0 })),
			"more repeat markers follow one another at pixel 1 than a count needs", "a fifth repeat marker in a row");
	}

	void TestHdrFiles()
	{
		const TemporaryFolder folder;
		const std::filesystem::path path = folder.path / "picture.hdr";
		WriteFile(path, HdrFile("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 1\n", { 128, 128, 128, 129 }));
		const Environments::HdrImage image = Environments::LoadHdrFile(path);
		Check(image.width == 1 && PixelIs(image, 0, 0, 128.5f / 128.0f, 128.5f / 128.0f, 128.5f / 128.0f), "a picture file loads");
		const std::filesystem::path missing = folder.path / "missing.hdr";
		const std::u8string name = missing.u8string();
		CheckThrowsWith([&] { Environments::LoadHdrFile(missing); }, std::format("HDR file {}: cannot read it", std::string(name.begin(), name.end())),
			"a missing picture file");
		std::filesystem::path damaged = folder.path / "damaged.hdr";
		WriteFile(damaged, HdrFile("#?RADIANCE\n\n-Y 1 +X 2\n", { 1, 2, 3, 4 }));
		CheckThrowsWith([&] { Environments::LoadHdrFile(damaged); }, "damaged.hdr, row 0: the data ends in the row", "errors name the picture file");
	}

	// The face selection of a direction and its inverse, at the directions that the GPU test of the backend samples.
	void TestCubeFaces()
	{
		struct Point
		{
			Math::Vector3 direction;
			uint32_t face;
			float s;
			float t;
		};
		const Point points[] =
		{
			{ { 1.0f, 0.5f, -0.5f }, 0, 0.75f, 0.25f },
			{ { -1.0f, 0.5f, -0.5f }, 1, 0.25f, 0.25f },
			{ { 0.5f, 1.0f, -0.5f }, 2, 0.75f, 0.25f },
			{ { 0.5f, -1.0f, -0.5f }, 3, 0.75f, 0.75f },
			{ { 0.5f, 0.5f, 1.0f }, 4, 0.75f, 0.25f },
			{ { 0.5f, 0.5f, -1.0f }, 5, 0.25f, 0.25f },
		};
		constexpr float c_tolerance = 1e-6f;
		for (const Point& point : points)
		{
			uint32_t face = 0;
			float s = 0.0f;
			float t = 0.0f;
			Environments::CubePoint(point.direction, face, s, t);
			Check(face == point.face && Near(s, point.s, c_tolerance) && Near(t, point.t, c_tolerance),
				std::format("a direction of face {} points to ({}, {})", point.face, point.s, point.t));
			const Math::Vector3 direction = Environments::CubeDirection(point.face, point.s, point.t);
			const Math::Vector3 expected = Math::Normalize(point.direction);
			Check(Near(direction.x, expected.x, c_tolerance) && Near(direction.y, expected.y, c_tolerance) && Near(direction.z, expected.z, c_tolerance),
				std::format("the point of face {} gives the unit direction back", point.face));
		}
		CheckThrowsWith<std::invalid_argument>([] { Environments::CubeDirection(6, 0.5f, 0.5f); }, "A cube has no face 6", "a face past -z");
	}

	Environments::HdrImage Panorama(uint32_t width, uint32_t height, const std::function<Math::Vector3(uint32_t, uint32_t)>& color)
	{
		Environments::HdrImage image = { width, height, {} };
		for (uint32_t y = 0; y < height; y++)
		{
			for (uint32_t x = 0; x < width; x++)
			{
				const Math::Vector3 value = color(x, y);
				image.pixels.insert(image.pixels.end(), { value.x, value.y, value.z });
			}
		}
		return image;
	}

	Math::Vector3 CubeTexel(const Environments::CubeImage& cube, uint32_t face, uint32_t x, uint32_t y)
	{
		const float* const texel = cube.texels.data() + ((size_t{ face } * cube.size + y) * cube.size + x) * 3;
		return { texel[0], texel[1], texel[2] };
	}

	// A cube whose texels get the color of their center directions.
	Environments::CubeImage FillCube(uint32_t size, const std::function<Math::Vector3(const Math::Vector3&)>& color)
	{
		Environments::CubeImage cube = { size, {} };
		for (uint32_t face = 0; face < 6; face++)
		{
			for (uint32_t y = 0; y < size; y++)
			{
				for (uint32_t x = 0; x < size; x++)
				{
					const Math::Vector3 value = color(Environments::CubeDirection(face, (x + 0.5f) / size, (y + 0.5f) / size));
					cube.texels.insert(cube.texels.end(), { value.x, value.y, value.z });
				}
			}
		}
		return cube;
	}

	void TestEquirectangular()
	{
		// Red is the column and green the row of the panorama, so a sample between pixels gives the coordinates between them.
		const Environments::HdrImage image = Panorama(8, 4, [](uint32_t x, uint32_t y) { return Math::Vector3{ static_cast<float>(x), static_cast<float>(y), 0.0f }; });
		const Environments::CubeImage cube = Environments::EquirectangularToCube(image, 1);
		// The texel of a face of 1 x 1 looks along its axis: -z is the center, column 3.5, +x a quarter to the right and -x to the left.
		Check(CubeTexel(cube, 5, 0, 0).x == 3.5f && CubeTexel(cube, 5, 0, 0).y == 1.5f, "the center of the panorama looks along -z");
		Check(CubeTexel(cube, 0, 0, 0).x == 5.5f && CubeTexel(cube, 1, 0, 0).x == 1.5f, "+x is a quarter turn to the right of -z, -x to the left");
		Check(CubeTexel(cube, 4, 0, 0).x == 3.5f, "+z is at the left and right edges, between the last and first columns");
		Check(CubeTexel(cube, 2, 0, 0).y == 0.0f && CubeTexel(cube, 3, 0, 0).y == 3.0f, "+y is the top row and -y the bottom row");
	}

	void TestMips()
	{
		const Environments::CubeImage cube = FillCube(4, [](const Math::Vector3& direction) { return Math::Vector3{ direction.x, direction.y, 1.0f }; });
		const std::vector<Environments::CubeImage> mips = Environments::CreateMips(cube);
		Check(mips.size() == 3 && mips[1].size == 2 && mips[2].size == 1, "mips halve down to 1 x 1");
		float sum = 0.0f;
		for (uint32_t y = 0; y < 4; y++)
		{
			for (uint32_t x = 0; x < 4; x++)
			{
				sum += CubeTexel(cube, 2, x, y).x;
			}
		}
		Check(Near(CubeTexel(mips[2], 2, 0, 0).x, sum / 16.0f, 1e-6f), "the last mip of a face is the average of the face");
		Check(Near(CubeTexel(mips[1], 0, 1, 1).y, (CubeTexel(cube, 0, 2, 2).y + CubeTexel(cube, 0, 3, 2).y + CubeTexel(cube, 0, 2, 3).y + CubeTexel(cube, 0, 3, 3).y) / 4.0f, 1e-6f),
			"a texel of a mip is the average of four of the mip before");
		CheckThrowsWith<std::invalid_argument>([] { Environments::CreateMips(FillCube(3, [](const Math::Vector3&) { return Math::Vector3{}; })); },
			"A cube of 3 texels along a face is not a power of two", "mips of a cube of 3 x 3");
	}

	bool AllTexelsNear(std::span<const uint16_t> halves, const Math::Vector3& color, float tolerance)
	{
		for (size_t i = 0; i < halves.size(); i += Environments::c_halvesPerTexel)
		{
			const float values[] = { Environments::FromHalf(halves[i]), Environments::FromHalf(halves[i + 1]), Environments::FromHalf(halves[i + 2]),
				Environments::FromHalf(halves[i + 3]) };
			if (!Near(values[0], color.x, tolerance * color.x) || !Near(values[1], color.y, tolerance * color.y) ||
				!Near(values[2], color.z, tolerance * color.z) || values[3] != 1.0f)
			{
				return false;
			}
		}
		return true;
	}

	void TestUniformEnvironment()
	{
		// A half has 11 significant bits, about 5e-4 relative; the sums add rounding of floats.
		constexpr float c_relativeTolerance = 1e-3f;
		const Math::Vector3 color = { 0.5f, 1.0f, 2.0f };
		Environments::Sun sun = {};
		const Environments::EnvironmentData environment = Environments::FilterEnvironment(Panorama(16, 8, [&](uint32_t, uint32_t) { return color; }),
			16, 5, 4, 64, sun);
		Check(environment.specularSize == 16 && environment.specularMipCount == 5 && environment.irradianceSize == 4, "the environment has the sizes");
		Check(environment.specular.size() == Environments::CubeTexelCount(16, 5) * 4 && environment.irradiance.size() == Environments::CubeTexelCount(4, 1) * 4,
			"the cubes have the texels of their sizes");
		Check(AllTexelsNear(environment.specular, color, c_relativeTolerance), "a uniform environment has the same light in every mip of the specular cube");
		Check(AllTexelsNear(environment.irradiance, color, c_relativeTolerance), "a uniform environment has its light as the irradiance");

		CheckThrowsWith([&] { Environments::FilterEnvironment(Panorama(8, 8, [](uint32_t, uint32_t) { return Math::Vector3{}; }), 16, 5, 4, 64, sun); },
			"The panorama is 8 x 8 pixels instead of twice as wide as high", "a panorama that is not twice as wide as high");
		CheckThrowsWith<std::invalid_argument>([&] { Environments::FilterEnvironment(Panorama(8, 4, [](uint32_t, uint32_t) { return Math::Vector3{}; }), 16, 5, 32, 64, sun); },
			"are not powers of two with the second up to the first", "an irradiance cube larger than the specular cube");
		CheckThrowsWith<std::invalid_argument>([&] { Environments::FilterEnvironment(Panorama(8, 4, [](uint32_t, uint32_t) { return Math::Vector3{}; }), 16, 6, 4, 64, sun); },
			"6 mips from a chain of 5", "more specular mips than the chain");

		// Values above the largest half are stored as the largest half.
		const Environments::EnvironmentData bright = Environments::FilterEnvironment(Panorama(8, 4, [](uint32_t, uint32_t) { return Math::Vector3{ 1e6f, 1e6f, 1e6f }; }),
			4, 1, 1, 1, sun);
		Check(Environments::FromHalf(bright.specular[0]) == Environments::c_maxHalf && Environments::FromHalf(bright.irradiance[0]) == Environments::c_maxHalf,
			"light above the largest half becomes the largest half");
	}

	// A sky that lights from above: the light of a direction is its height, max(y, 0).
	Math::Vector3 Sky(const Math::Vector3& direction)
	{
		const float light = std::fmax(direction.y, 0.0f);
		return { light, light, light };
	}

	void TestIrradiance()
	{
		// Facing up, ∫ y cos dω / ∫ cos dω over the upper hemisphere is (2π / 3) / π; facing down no light arrives. The texels of a
		// face differ in solid angle by a factor of 5 from the center to the corners, so a sum that ignored it would be far off.
		const Environments::CubeImage irradiance = Environments::ComputeIrradiance(FillCube(16, Sky));
		constexpr float c_tolerance = 0.01f;
		const auto center = [&](uint32_t face) { return (CubeTexel(irradiance, face, 7, 7).x + CubeTexel(irradiance, face, 8, 8).x) / 2.0f; };
		Check(Near(center(2), 2.0f / 3.0f, c_tolerance), std::format("the irradiance facing up is 2 / 3 instead of {}", center(2)));
		// The texels next to the center tilt about 5 degrees, so a sliver of the sky reaches them.
		Check(Near(center(3), 0.0f, c_tolerance), std::format("almost no light arrives facing down instead of {}", center(3)));
	}

	void TestSpecularOrientation()
	{
		// For the roughness 1 the lobe around +y covers the upper hemisphere, which the sky lights; around -y it sees no light.
		const Environments::CubeImage sky = FillCube(16, [](const Math::Vector3& direction) { const float light = direction.y > 0.0f ? 1.0f : 0.0f; return Math::Vector3{ light, light, light }; });
		const std::vector<Environments::CubeImage> specular = Environments::PrefilterSpecular(Environments::CreateMips(sky), 5, 256);
		Check(specular.size() == 5 && specular[4].size == 1 && specular[0].texels == sky.texels, "mip 0 is the cube itself and the last mip is 1 x 1");
		const float up = CubeTexel(specular[4], 2, 0, 0).x;
		const float down = CubeTexel(specular[4], 3, 0, 0).x;
		const float side = CubeTexel(specular[4], 0, 0, 0).x;
		// The samples that graze the horizon read coarse mips that blend the sky with the ground.
		constexpr float c_tolerance = 0.05f;
		Check(Near(up, 1.0f, c_tolerance) && Near(down, 0.0f, c_tolerance) && Near(side, 0.5f, c_tolerance),
			std::format("the rough reflection facing up, down and sideways is 1, 0 and 0.5 instead of {}, {} and {}", up, down, side));
	}

	// The sun needs to cover less than 1 / 1000 of the sphere to be 1000 times its mean, and two of them as well: 4 pixels of 256 x 128
	// cover 1 / 5200 near the horizon.
	constexpr uint32_t c_sunPanoramaWidth = 256;
	constexpr uint32_t c_sunPanoramaHeight = 128;
	constexpr Math::Vector3 c_skyColor = { 0.5f, 0.6f, 0.7f };
	constexpr Math::Vector3 c_sunColor = { 20000.0f, 18000.0f, 15000.0f };

	// A sky that brightens toward the bottom, (row + 1) / 128 times its color.
	Math::Vector3 SkyRow(uint32_t y)
	{
		return c_skyColor * (static_cast<float>(y + 1) / c_sunPanoramaHeight);
	}

	// The pixels of a sun of 2 x 2 at the columns and rows around the horizon a quarter turn to the right of the center, along +x
	// (TestEquirectangular), or at other columns and rows: around the center for -z, and from row 31 for 45 degrees above the horizon.
	bool IsSunPixel(uint32_t x, uint32_t y, uint32_t firstColumn = 191, uint32_t firstRow = 63)
	{
		return (x == firstColumn || x == firstColumn + 1) && (y == firstRow || y == firstRow + 1);
	}

	Environments::HdrImage SunPanorama()
	{
		return Panorama(c_sunPanoramaWidth, c_sunPanoramaHeight, [](uint32_t x, uint32_t y) { return IsSunPixel(x, y) ? c_sunColor : SkyRow(y); });
	}

	bool PanoramaPixelNear(const Environments::HdrImage& image, uint32_t x, uint32_t y, const Math::Vector3& color, float tolerance)
	{
		const float* const pixel = image.pixels.data() + (size_t{ y } * image.width + x) * 3;
		return Near(pixel[0], color.x, tolerance) && Near(pixel[1], color.y, tolerance) && Near(pixel[2], color.z, tolerance);
	}

	void TestRemoveSun()
	{
		Environments::HdrImage image = SunPanorama();
		const Environments::Sun sun = Environments::RemoveSun(image);
		// The 12 pixels around the sun are 4 of row 62, 4 of row 65 and 2 each of rows 63 and 64, so their mean is the sky of row 63.5.
		const Math::Vector3 fill = SkyRow(63) + (SkyRow(64) - SkyRow(63)) * 0.5f;
		// Rows 63 and 64 lie half a row from the horizon, where a pixel spans 2π / 256 by π / 128 times cos(π / 256).
		constexpr float c_pi = std::numbers::pi_v<float>;
		const float solidAngle = 2.0f * c_pi / c_sunPanoramaWidth * c_pi / c_sunPanoramaHeight * std::cos(c_pi / c_sunPanoramaWidth);
		const Math::Vector3 irradiance = (c_sunColor - fill) * (4.0f * solidAngle);
		constexpr float c_relativeTolerance = 1e-5f;
		Check(sun.pixels == 4, std::format("the sun has 4 pixels instead of {}", sun.pixels));
		Check(Near(sun.irradiance.x, irradiance.x, c_relativeTolerance * irradiance.x) && Near(sun.irradiance.y, irradiance.y, c_relativeTolerance * irradiance.y) &&
			Near(sun.irradiance.z, irradiance.z, c_relativeTolerance * irradiance.z),
			std::format("the light of the sun is the sum of (L - fill) times the solid angle of its pixels, ({}, {}, {}), instead of ({}, {}, {})", irradiance.x, irradiance.y, irradiance.z,
				sun.irradiance.x, sun.irradiance.y, sun.irradiance.z));
		constexpr float c_directionTolerance = 1e-5f;
		Check(Near(sun.direction.x, 1.0f, c_directionTolerance) && Near(sun.direction.y, 0.0f, c_directionTolerance) && Near(sun.direction.z, 0.0f, c_directionTolerance),
			std::format("the sun lies along +x instead of ({}, {}, {})", sun.direction.x, sun.direction.y, sun.direction.z));
		bool filled = true;
		bool unchanged = true;
		for (uint32_t y = 0; y < c_sunPanoramaHeight; y++)
		{
			for (uint32_t x = 0; x < c_sunPanoramaWidth; x++)
			{
				if (IsSunPixel(x, y))
				{
					filled = filled && PanoramaPixelNear(image, x, y, fill, 1e-6f);
				}
				else
				{
					unchanged = unchanged && PanoramaPixelNear(image, x, y, SkyRow(y), 0.0f);
				}
			}
		}
		Check(filled, "the pixels of the sun take the mean color of the pixels around them");
		Check(unchanged, "the other pixels stay as they were");

		Environments::HdrImage high = Panorama(c_sunPanoramaWidth, c_sunPanoramaHeight,
			[](uint32_t x, uint32_t y) { return IsSunPixel(x, y, 127, 31) ? c_sunColor : c_skyColor; });
		const Environments::Sun highSun = Environments::RemoveSun(high);
		// The rows 31 and 32 lie 0.7 degrees above and below 45 degrees, and the lower one covers a little more of the sphere.
		constexpr float c_halfSqrt2 = 0.70710678f;
		constexpr float c_rowTolerance = 1e-3f;
		Check(Near(highSun.direction.x, 0.0f, c_directionTolerance) && Near(highSun.direction.y, c_halfSqrt2, c_rowTolerance) &&
			Near(highSun.direction.z, -c_halfSqrt2, c_rowTolerance), std::format("a sun at the center 45 degrees above the horizon lies along (0, 0.71, -0.71) instead of ({}, {}, {})",
				highSun.direction.x, highSun.direction.y, highSun.direction.z));

		// A spot 900 times as bright as the sky is below 1000 times the mean, which it raises by 17 %.
		const auto spot = [](uint32_t x, uint32_t y) { return IsSunPixel(x, y) ? c_skyColor * 900.0f : c_skyColor; };
		Environments::HdrImage noSun = Panorama(c_sunPanoramaWidth, c_sunPanoramaHeight, spot);
		const Environments::Sun none = Environments::RemoveSun(noSun);
		Check(none.pixels == 0 && none.direction.x == 0.0f && none.direction.y == 0.0f && none.direction.z == 0.0f && none.irradiance.x == 0.0f &&
			none.irradiance.y == 0.0f && none.irradiance.z == 0.0f, "a panorama without a pixel above 1000 times the mean has no sun");
		Check(noSun.pixels == Panorama(c_sunPanoramaWidth, c_sunPanoramaHeight, spot).pixels, "a panorama without a sun stays as it is");

		// Two suns a quarter turn apart lie 45 degrees from their mean direction, and the outer pixels of each 0.7 degrees more, as a
		// pixel is 1.4 degrees wide.
		Environments::HdrImage twoSuns = Panorama(c_sunPanoramaWidth, c_sunPanoramaHeight,
			[](uint32_t x, uint32_t y) { return IsSunPixel(x, y) || IsSunPixel(x, y, 127) ? c_sunColor : c_skyColor; });
		CheckThrowsWith([&] { Environments::RemoveSun(twoSuns); }, "has light above 1000 times its mean luminance 45.7 degrees from the direction of its sun",
			"bright light in two places is not one sun");
	}

	// Texels of the specular cubes of two environments that differ, and whether they are all in mip 0.
	bool OnlyMip0Differs(const Environments::EnvironmentData& a, const Environments::EnvironmentData& b, uint32_t& differing)
	{
		const uint64_t faceTexels = Environments::CubeTexelCount(a.specularSize, a.specularMipCount) / 6;
		const uint64_t mip0Texels = uint64_t{ a.specularSize } * a.specularSize;
		bool onlyMip0 = true;
		differing = 0;
		for (uint64_t texel = 0; texel < a.specular.size() / Environments::c_halvesPerTexel; texel++)
		{
			const uint64_t i = texel * Environments::c_halvesPerTexel;
			if (!std::equal(a.specular.begin() + i, a.specular.begin() + i + Environments::c_halvesPerTexel, b.specular.begin() + i))
			{
				differing++;
				onlyMip0 = onlyMip0 && texel % faceTexels < mip0Texels;
			}
		}
		return onlyMip0;
	}

	void TestEnvironmentWithoutSun()
	{
		// The environment of the panorama without its sun is the environment of the panorama apart from mip 0, the background.
		const Environments::HdrImage image = SunPanorama();
		Environments::HdrImage withoutSun = image;
		Environments::RemoveSun(withoutSun);
		Environments::Sun sun = {};
		const Environments::EnvironmentData environment = Environments::FilterEnvironment(image, 32, 6, 4, 64, sun);
		Environments::Sun none = {};
		const Environments::EnvironmentData expected = Environments::FilterEnvironment(withoutSun, 32, 6, 4, 64, none);
		Check(sun.pixels == 4 && sun.direction.x > 0.99f && none.pixels == 0, "the environment takes out the sun and gives it");
		Check(environment.irradiance == expected.irradiance, "the irradiance cube has no light of the sun");
		uint32_t differing = 0;
		Check(OnlyMip0Differs(environment, expected, differing) && differing > 0,
			std::format("only mip 0 of the specular cube keeps the sun, in {} texels", differing));
		Environments::Sun twoSuns = {};
		CheckThrowsWith([&] { Environments::FilterEnvironment(Panorama(c_sunPanoramaWidth, c_sunPanoramaHeight,
			[](uint32_t x, uint32_t y) { return IsSunPixel(x, y) || IsSunPixel(x, y, 127) ? c_sunColor : c_skyColor; }), 32, 6, 4, 64, twoSuns); },
			"degrees from the direction of its sun", "an environment with bright light in two places");
	}

	void TestBrdf()
	{
		// At the roughness 0 and N = V the light reflects straight back with F = f0.
		const Environments::BrdfScaleBias straight = Environments::IntegrateBrdf(1.0f, 0.0f, Environments::c_brdfSampleCount);
		Check(Near(straight.scale, 1.0f, 1e-3f) && Near(straight.bias, 0.0f, 1e-3f),
			std::format("roughness 0 at n.v = 1 gives the scale 1 and the bias 0 instead of {} and {}", straight.scale, straight.bias));

		// A smooth surface reflects nearly all light, and each half rounds a value below 1 by up to 2^-12, so the sum of two can pass 1
		// by twice that.
		constexpr float c_halfRounding = 1.0f / 2048.0f;
		const std::vector<uint16_t> table = Environments::CreateBrdfTable();
		Check(table.size() == size_t{ Environments::c_brdfTableSize } * Environments::c_brdfTableSize * 2, "the table has two halves per texel");
		std::string outside;
		for (size_t i = 0; i < table.size() && outside.empty(); i += 2)
		{
			const float scale = Environments::FromHalf(table[i]);
			const float bias = Environments::FromHalf(table[i + 1]);
			if (!(scale >= 0.0f && bias >= 0.0f && scale + bias <= 1.0f + c_halfRounding))
			{
				outside = std::format(" (texel {} has {} and {})", i / 2, scale, bias);
			}
		}
		Check(outside.empty(), "every scale and bias of the table is from 0 to 1, and so is their sum, the reflectance for f0 = 1" + outside);
	}

	Environments::EnvironmentData SmallEnvironment()
	{
		Environments::EnvironmentData environment = { 4, 3, 2, {}, {} };
		for (uint64_t i = 0; i < Environments::CubeTexelCount(4, 3) * 4; i++)
		{
			environment.specular.push_back(Environments::ToHalf(static_cast<float>(i % 7)));
		}
		environment.irradiance.assign(Environments::CubeTexelCount(2, 1) * 4, Environments::ToHalf(0.5f));
		return environment;
	}

	void TestEnvironmentFile()
	{
		Check(Environments::CubeTexelCount(4, 3) == 6 * (16 + 4 + 1) && Environments::CubeTexelCount(3, 2) == 6 * (9 + 1), "a cube has the texels of its mips");
		const Environments::EnvironmentData environment = SmallEnvironment();
		const std::vector<std::byte> data = Environments::SaveEnvironment(environment);
		const Environments::EnvironmentData loaded = Environments::LoadEnvironment(data);
		Check(loaded.specularSize == 4 && loaded.specularMipCount == 3 && loaded.irradianceSize == 2 && loaded.specular == environment.specular &&
			loaded.irradiance == environment.irradiance, "an environment loads as it was saved");

		constexpr size_t c_header = 20;
		const auto changed = [&](size_t offset, std::initializer_list<uint8_t> bytes)
		{
			std::vector<std::byte> copy = data;
			for (const uint8_t value : bytes)
			{
				copy[offset++] = static_cast<std::byte>(value);
			}
			return [copy] { Environments::LoadEnvironment(copy); };
		};
		CheckThrowsWith(changed(0, { 'X' }), "Environment data: it does not start with \"CENV\"", "another magic");
		CheckThrowsWith(changed(4, { 2 }), "its version is 2 instead of 1", "another version");
		CheckThrowsWith(changed(8, { 0 }), "the specular size is 0 instead of 1 to 1024", "a specular size of 0");
		CheckThrowsWith(changed(8, { 0x01, 0x04 }), "the specular size is 1025 instead of 1 to 1024", "a specular size above the limit");
		CheckThrowsWith(changed(16, { 0 }), "the irradiance size is 0", "an irradiance size of 0");
		CheckThrowsWith(changed(12, { 0 }), "the specular cube has 0 mips instead of 1 to 3", "no mips");
		CheckThrowsWith(changed(12, { 4 }), "the specular cube has 4 mips instead of 1 to 3", "more mips than the chain");
		CheckThrowsWith(changed(12, { 2 }), "bytes instead of the", "a mip count that does not match the data");
		CheckThrowsWith(changed(c_header, { 0x00, 0xBC }), "half 0 of the specular cube is -1, not a finite number from 0", "a negative half");
		CheckThrowsWith(changed(c_header + 2, { 0x00, 0x7C }), "half 1 of the specular cube is inf", "an infinite half");
		CheckThrowsWith(changed(data.size() - 2, { 0x00, 0x7E }), "of the irradiance cube is nan", "a half that is not a number");
		const std::vector<std::byte> shorter(data.begin(), data.end() - 1);
		CheckThrowsWith([&] { Environments::LoadEnvironment(shorter); }, "bytes instead of the", "data cut short");
		std::vector<std::byte> longer = data;
		longer.push_back(std::byte{ 0 });
		CheckThrowsWith([&] { Environments::LoadEnvironment(longer); }, "bytes instead of the", "data with more bytes");
		const std::vector<std::byte> header(data.begin(), data.begin() + c_header - 1);
		CheckThrowsWith([&] { Environments::LoadEnvironment(header); }, "it has 19 bytes, fewer than the 20 of the header", "data shorter than the header");

		Environments::EnvironmentData wrong = SmallEnvironment();
		wrong.irradiance.pop_back();
		CheckThrowsWith([&] { Environments::SaveEnvironment(wrong); }, "Environment to save: the irradiance cube has 95 halves instead of 96",
			"an environment with a half missing does not save");
	}

	void TestEnvironmentFiles()
	{
		const TemporaryFolder folder;
		const std::filesystem::path path = folder.path / "test.environment";
		WriteFile(path, Environments::SaveEnvironment(SmallEnvironment()));
		Check(Environments::LoadEnvironmentFile(path).specular == SmallEnvironment().specular, "an environment file loads");
		const std::filesystem::path missing = folder.path / "missing.environment";
		const std::u8string name = missing.u8string();
		CheckThrowsWith([&] { Environments::LoadEnvironmentFile(missing); },
			std::format("Environment file {}: cannot read it", std::string(name.begin(), name.end())), "a missing environment file");
		const std::filesystem::path empty = folder.path / "empty.environment";
		WriteFile(empty, {});
		CheckThrowsWith([&] { Environments::LoadEnvironmentFile(empty); }, "empty.environment: it has 0 bytes", "errors name the environment file");
	}
}

int main()
{
	// A failed assert writes to the console and does not open a window.
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
	try
	{
		TestHalf();
		TestHdrFlat();
		TestHdrOldRle();
		TestHdrNewRle();
		TestHdrRejections();
		TestHdrFiles();
		TestCubeFaces();
		TestEquirectangular();
		TestMips();
		TestUniformEnvironment();
		TestIrradiance();
		TestSpecularOrientation();
		TestRemoveSun();
		TestEnvironmentWithoutSun();
		TestBrdf();
		TestEnvironmentFile();
		TestEnvironmentFiles();
		std::printf("%d checks, %d failed\n", g_checks, g_failures);
		return g_failures == 0 ? 0 : 1;
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED: %s\n", exception.what());
		return 1;
	}
}
