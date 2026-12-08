#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace Environments
{
	// Limits of an environment, so that an untrusted file takes bounded memory (c_maxEnvironmentFileBytes): faces of 1024 x 1024
	// texels are four times the 256 x 256 that a 1k panorama fills, within the 4096 x 4096 that Vulkan requires of cube images.
	constexpr uint32_t c_maxEnvironmentSize = 1024;
	constexpr uint32_t c_halvesPerTexel = 4;	// Red, green, blue and alpha (1) of RHI::Format::R16G16B16A16Float.

	// The light that the scene gets from all around (ibl-design.md), as 16-bit floats (IEEE 754 binary16) of linear RGB:
	// - specular: the cube that the split sum filters for each roughness, one mip per roughness from 0 in mip 0 to 1 in the last,
	//   with specularSize texels along a face of mip 0 and max(1, specularSize >> m) of mip m.
	// - irradiance: the cube of the light on a surface from the hemisphere around its normal, weighted with the cosine and divided by
	//   π, so that it is the light that a white diffuse surface reflects.
	// Both list the faces in the order +x, -x, +y, -y, +z, -z (RHI::c_cubeFaces), in each face the mips from mip 0, and in each mip
	// the rows from the top and the texels of a row from the left.
	struct EnvironmentData
	{
		uint32_t specularSize;
		uint32_t specularMipCount;
		uint32_t irradianceSize;
		std::vector<uint16_t> specular;
		std::vector<uint16_t> irradiance;
	};

	// The texels of a cube with faces of size texels in mip 0 and mipCount mips.
	uint64_t CubeTexelCount(uint32_t size, uint32_t mipCount);

	// Largest environment file within the limits above.
	extern const uint64_t c_maxEnvironmentFileBytes;

	// The bytes of an environment file (format in EnvironmentFile.cpp). Throws std::runtime_error, naming the environment, for an
	// environment that LoadEnvironment would reject, so that every saved environment loads.
	std::vector<std::byte> SaveEnvironment(const EnvironmentData& environment);

	// Reads environment data, treating it as untrusted. Throws std::runtime_error, naming the data, for data that is not an
	// environment of this format and version, is cut short or longer, has a size of 0 or above c_maxEnvironmentSize, no mips or more
	// than the full chain (floor(log2(specularSize)) + 1), or a half that is not finite or is below 0.
	EnvironmentData LoadEnvironment(std::span<const std::byte> data);

	// LoadEnvironment for a file, whose path the errors name ("Environment file <path>"). Also throws std::runtime_error if the
	// file cannot be read or has more than c_maxEnvironmentFileBytes.
	EnvironmentData LoadEnvironmentFile(const std::filesystem::path& path);
}
