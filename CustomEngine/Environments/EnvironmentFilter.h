#pragma once

#include "EnvironmentFile.h"
#include "Hdr.h"

#include "..\Math\Vector.h"

#include <cstdint>
#include <vector>

// The conversion of a panorama into the cubes of an environment (ibl-design.md).
namespace Environments
{
	// A cube of linear RGB: faces in the order +x, -x, +y, -y, +z, -z, each of size x size texels, rows from the top, each from the
	// left.
	struct CubeImage
	{
		uint32_t size;
		std::vector<float> texels;	// Red, green and blue of each texel.
	};

	// The unit direction through the point (s, t) of the face, both from 0 to 1, s to the right and t down: the inverse of the cube
	// map face selection of Vulkan (Table 3 of "Cube Map Face Selection"), which Direct3D shares.
	Math::Vector3 CubeDirection(uint32_t face, float s, float t);

	// The face and the point (s, t) on it that the direction, which is not 0, points to.
	void CubePoint(const Math::Vector3& direction, uint32_t& face, float& s, float& t);

	// The panorama, whose center looks along -z and whose top row looks along +y, at each texel center of a cube of size.
	CubeImage EquirectangularToCube(const HdrImage& image, uint32_t size);

	// The cube and its mips down to 1 x 1, each texel the average of four of the mip before. The size must be a power of two.
	std::vector<CubeImage> CreateMips(CubeImage cube);

	// The specular cube of an environment from the mips of CreateMips: mip m filtered with the GGX distribution of the roughness
	// m / (mipCount - 1) for N = V = R, from sampleCount importance samples that each read the mip whose texels cover the solid
	// angle of the sample (filtered importance sampling, Křivánek and Colbert 2008), and mip 0 the cube itself.
	std::vector<CubeImage> PrefilterSpecular(const std::vector<CubeImage>& mips, uint32_t mipCount, uint32_t sampleCount);

	// The irradiance cube of an environment of the size of the cube: for each texel the light of every texel of the cube on its
	// hemisphere, weighted with the cosine and the solid angle and divided by the sum of the weights, ∫ L cos dω / π.
	CubeImage ComputeIrradiance(const CubeImage& cube);

	// The environment of a panorama twice as wide as high, with the sizes of the cubes and the sample count of PrefilterSpecular.
	// specularSize must be a power of two, irradianceSize a power of two up to it and specularMipCount within its chain. Throws
	// std::runtime_error for a panorama of another shape. Values above the largest half become the largest half.
	EnvironmentData FilterEnvironment(const HdrImage& image, uint32_t specularSize, uint32_t specularMipCount, uint32_t irradianceSize,
		uint32_t sampleCount);
}
