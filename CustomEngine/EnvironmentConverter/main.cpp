// Converts a Radiance panorama (.hdr) into an environment file (Environments\EnvironmentFile.h) for the incremental build of
// Environments\EnvironmentConversion.props.
// Errors are printed as "file : error : message" so that MSBuild lists them and stops the build. On success it prints the sun that
// it took out of the environment as the directional light that gives its light instead: its direction toward the sun, its color
// (largest channel 1) and its intensity.
// Usage: EnvironmentConverter <.hdr file> <environment file>

#include "..\Environments\EnvironmentFilter.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>

namespace
{
	constexpr int c_argumentCount = 3;

	// A face of 256 x 256 texels has about the pixels of a 1k panorama (1024 / 4 along the equator). The specular mips go down to
	// 8 x 8, whose texels still hold the roughness 1, a lobe as wide as the hemisphere; the irradiance cube has no detail that
	// needs more than 32 x 32. 1024 samples is the default of the Khronos glTF-IBL-Sampler.
	constexpr uint32_t c_specularSize = 256;
	constexpr uint32_t c_specularMipCount = 6;
	constexpr uint32_t c_irradianceSize = 32;
	constexpr uint32_t c_sampleCount = 1024;

	std::string Utf8(const std::filesystem::path& path)
	{
		const std::u8string text = path.u8string();
		return std::string(text.begin(), text.end());
	}

	// Writes next to the target and renames, so that a failed write leaves no file that the build takes as up to date.
	void WriteFile(const std::filesystem::path& target, const std::vector<std::byte>& data)
	{
		std::filesystem::create_directories(target.parent_path());
		std::filesystem::path temporary = target;
		temporary += ".tmp";
		{
			std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
			file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
			file.close();
			if (!file)
			{
				throw std::runtime_error(std::format("Cannot write the environment file {}.", Utf8(temporary)));
			}
		}
		std::filesystem::rename(temporary, target);
	}
}

int wmain(int argumentCount, wchar_t* arguments[])
{
	if (argumentCount != c_argumentCount)
	{
		std::printf("EnvironmentConverter : error : usage: EnvironmentConverter <.hdr file> <environment file>\n");
		return 1;
	}
	const std::filesystem::path source = arguments[1];
	try
	{
		const Environments::HdrImage image = Environments::LoadHdrFile(source);
		Environments::Sun sun = {};
		const Environments::EnvironmentData environment = Environments::FilterEnvironment(image, c_specularSize, c_specularMipCount,
			c_irradianceSize, c_sampleCount, sun);
		WriteFile(std::filesystem::absolute(arguments[2]), Environments::SaveEnvironment(environment));
		if (sun.pixels == 0)
		{
			std::printf("%s : no sun\n", Utf8(source).c_str());
		}
		else
		{
			const float intensity = std::max({ sun.irradiance.x, sun.irradiance.y, sun.irradiance.z });
			const Math::Vector3 color = sun.irradiance / intensity;
			std::printf("%s : sun of %u pixels toward (%.4f, %.4f, %.4f), color (%.4f, %.4f, %.4f), intensity %.4f\n", Utf8(source).c_str(),
				sun.pixels, sun.direction.x, sun.direction.y, sun.direction.z, color.x, color.y, color.z, intensity);
		}
	}
	catch (const std::exception& exception)
	{
		// MSBuild takes one line as one error.
		std::string message = exception.what();
		std::ranges::replace(message, '\n', ' ');
		std::printf("%s : error : %s\n", Utf8(source).c_str(), message.c_str());
		return 1;
	}
	return 0;
}
