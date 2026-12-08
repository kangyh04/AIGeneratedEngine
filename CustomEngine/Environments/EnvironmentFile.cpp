#include "EnvironmentFile.h"

#include "Half.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

// Format, little-endian, with no padding:
//   char[4] magic "CENV", uint32 version,
//   uint32 specularSize, uint32 specularMipCount, uint32 irradianceSize,
//   uint16 specular[CubeTexelCount(specularSize, specularMipCount) * 4],
//   uint16 irradiance[CubeTexelCount(irradianceSize, 1) * 4]
// The halves are those of EnvironmentData, in its order.

namespace Environments
{
	namespace
	{
		constexpr std::array<char, 4> c_magic = { 'C', 'E', 'N', 'V' };
		constexpr uint32_t c_version = 1;
		constexpr size_t c_headerBytes = sizeof(c_magic) + 4 * sizeof(uint32_t);
		constexpr uint32_t c_cubeFaces = 6;

		constexpr std::string_view c_dataSource = "Environment data";
		constexpr std::string_view c_saveSource = "Environment to save";

		[[noreturn]] void Fail(std::string_view source, std::string_view message)
		{
			throw std::runtime_error(std::format("{}: {}.", source, message));
		}

		void CheckSizes(uint32_t specularSize, uint32_t specularMipCount, uint32_t irradianceSize, std::string_view source)
		{
			for (const auto [size, name] : { std::pair(specularSize, "specular"), std::pair(irradianceSize, "irradiance") })
			{
				if (size == 0 || size > c_maxEnvironmentSize)
				{
					Fail(source, std::format("the {} size is {} instead of 1 to {}", name, size, c_maxEnvironmentSize));
				}
			}
			const uint32_t fullChain = static_cast<uint32_t>(std::bit_width(specularSize));
			if (specularMipCount == 0 || specularMipCount > fullChain)
			{
				Fail(source, std::format("the specular cube has {} mips instead of 1 to {}", specularMipCount, fullChain));
			}
		}

		void CheckHalves(std::span<const uint16_t> halves, uint64_t texels, std::string_view name, std::string_view source)
		{
			if (halves.size() != texels * c_halvesPerTexel)
			{
				Fail(source, std::format("the {} cube has {} halves instead of {}", name, halves.size(), texels * c_halvesPerTexel));
			}
			for (size_t i = 0; i < halves.size(); i++)
			{
				const float value = FromHalf(halves[i]);
				if (!(value >= 0.0f) || !std::isfinite(value))
				{
					Fail(source, std::format("half {} of the {} cube is {}, not a finite number from 0", i, name, value));
				}
			}
		}

		void Validate(const EnvironmentData& environment, std::string_view source)
		{
			CheckSizes(environment.specularSize, environment.specularMipCount, environment.irradianceSize, source);
			CheckHalves(environment.specular, CubeTexelCount(environment.specularSize, environment.specularMipCount), "specular", source);
			CheckHalves(environment.irradiance, CubeTexelCount(environment.irradianceSize, 1), "irradiance", source);
		}

		template <typename T>
		void Append(std::vector<std::byte>& data, const T& value)
		{
			const auto bytes = std::as_bytes(std::span(&value, 1));
			data.insert(data.end(), bytes.begin(), bytes.end());
		}

		void AppendHalves(std::vector<std::byte>& data, const std::vector<uint16_t>& halves)
		{
			const auto bytes = std::as_bytes(std::span(halves));
			data.insert(data.end(), bytes.begin(), bytes.end());
		}

		EnvironmentData Load(std::span<const std::byte> data, std::string_view source)
		{
			if (data.size() < c_headerBytes)
			{
				Fail(source, std::format("it has {} bytes, fewer than the {} of the header", data.size(), c_headerBytes));
			}
			std::array<char, 4> magic;
			std::memcpy(magic.data(), data.data(), sizeof(magic));
			if (magic != c_magic)
			{
				Fail(source, "it does not start with \"CENV\", so it is not an environment file");
			}
			std::array<uint32_t, 4> header;
			std::memcpy(header.data(), data.data() + sizeof(magic), sizeof(header));
			const auto [version, specularSize, specularMipCount, irradianceSize] = header;
			if (version != c_version)
			{
				Fail(source, std::format("its version is {} instead of {}", version, c_version));
			}
			CheckSizes(specularSize, specularMipCount, irradianceSize, source);
			// The sizes within their limits keep the counts far below 64 bits.
			const uint64_t specularHalves = CubeTexelCount(specularSize, specularMipCount) * c_halvesPerTexel;
			const uint64_t irradianceHalves = CubeTexelCount(irradianceSize, 1) * c_halvesPerTexel;
			const uint64_t expected = c_headerBytes + (specularHalves + irradianceHalves) * sizeof(uint16_t);
			if (data.size() != expected)
			{
				Fail(source, std::format("it has {} bytes instead of the {} of its sizes", data.size(), expected));
			}

			EnvironmentData environment = { specularSize, specularMipCount, irradianceSize, std::vector<uint16_t>(specularHalves),
				std::vector<uint16_t>(irradianceHalves) };
			const std::byte* const halves = data.data() + c_headerBytes;
			std::memcpy(environment.specular.data(), halves, specularHalves * sizeof(uint16_t));
			std::memcpy(environment.irradiance.data(), halves + specularHalves * sizeof(uint16_t), irradianceHalves * sizeof(uint16_t));
			CheckHalves(environment.specular, specularHalves / c_halvesPerTexel, "specular", source);
			CheckHalves(environment.irradiance, irradianceHalves / c_halvesPerTexel, "irradiance", source);
			return environment;
		}

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}
	}

	uint64_t CubeTexelCount(uint32_t size, uint32_t mipCount)
	{
		uint64_t texels = 0;
		for (uint32_t mip = 0; mip < mipCount; mip++)
		{
			const uint64_t side = std::max(size >> mip, 1u);
			texels += side * side;
		}
		return texels * c_cubeFaces;
	}

	extern const uint64_t c_maxEnvironmentFileBytes = c_headerBytes + (CubeTexelCount(c_maxEnvironmentSize, static_cast<uint32_t>(std::bit_width(c_maxEnvironmentSize))) +
		CubeTexelCount(c_maxEnvironmentSize, 1)) * c_halvesPerTexel * sizeof(uint16_t);

	std::vector<std::byte> SaveEnvironment(const EnvironmentData& environment)
	{
		Validate(environment, c_saveSource);
		std::vector<std::byte> data;
		Append(data, c_magic);
		for (const uint32_t value : { c_version, environment.specularSize, environment.specularMipCount, environment.irradianceSize })
		{
			Append(data, value);
		}
		AppendHalves(data, environment.specular);
		AppendHalves(data, environment.irradiance);
		return data;
	}

	EnvironmentData LoadEnvironment(std::span<const std::byte> data)
	{
		return Load(data, c_dataSource);
	}

	EnvironmentData LoadEnvironmentFile(const std::filesystem::path& path)
	{
		const std::string source = std::format("Environment file {}", Utf8(path));

		// Each step does nothing on a stream that failed before, so one check at the end covers them all.
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		const std::streamoff size = file.tellg();
		if (size > static_cast<std::streamoff>(c_maxEnvironmentFileBytes))
		{
			Fail(source, std::format("it has {} bytes, more than the {} of the largest environment", size, c_maxEnvironmentFileBytes));
		}
		std::vector<std::byte> data(size > 0 ? static_cast<size_t>(size) : 0);
		file.seekg(0);
		file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			Fail(source, "cannot read it");
		}
		return Load(data, source);
	}
}
