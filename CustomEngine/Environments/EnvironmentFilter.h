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

	// A pixel of a panorama is part of its sun if its luminance is above this many times the mean luminance of the panorama over the
	// sphere. The disc of an unclipped sun is brighter by far: in aarfontein_dirt_road_1k.hdr its 6 pixels are 6000 times the mean
	// or more, and the glow around them at most 500 times.
	constexpr float c_sunLuminanceRatio = 1000.0f;
	// The pixels of one sun lie within this angle of its direction: far beyond its radius of 0.27 degrees and a blur of a few pixels.
	// A sun higher than this and its dimmer reflection below the horizon lie farther than this from their mean direction, so they
	// do not pass as one sun.
	constexpr float c_maxSunRadiusDegrees = 5.0f;

	// The sun that RemoveSun takes out of a panorama, as the directional light that gives its light instead.
	struct Sun
	{
		uint32_t pixels;			// The pixels taken out, 0 if the panorama has no sun.
		Math::Vector3 direction;	// Unit vector toward the sun, 0 without one.
		Math::Vector3 irradiance;	// The linear RGB light taken out, on a surface facing the sun: the color times the intensity of the light.
	};

	// Takes the sun out of a panorama, read as EquirectangularToCube reads it: each pixel whose luminance (ITU-R BT.709 weights) is
	// above c_sunLuminanceRatio times the mean becomes the mean color of the pixels around them, the 8 neighbors of each that are not
	// above it. The irradiance of the sun is the light taken away, Σ (L - fill) dω over those pixels, and its direction the mean of
	// theirs weighted by the luminance of the light taken from each. A panorama without such pixels stays as it is. Throws
	// std::runtime_error if one of them lies more than c_maxSunRadiusDegrees from that direction, as light from more than one place.
	Sun RemoveSun(HdrImage& image);

	// The environment of a panorama twice as wide as high, with the sizes of the cubes and the sample count of PrefilterSpecular.
	// specularSize must be a power of two, irradianceSize a power of two up to it and specularMipCount within its chain. Throws
	// std::runtime_error for a panorama of another shape and as RemoveSun. Values above the largest half become the largest half.
	// The sun of the panorama (RemoveSun), which a directional light gives instead, is taken out of the irradiance cube and the
	// specular mips from 1 and stays in mip 0, which the background shows; sun is set to it.
	EnvironmentData FilterEnvironment(const HdrImage& image, uint32_t specularSize, uint32_t specularMipCount, uint32_t irradianceSize,
		uint32_t sampleCount, Sun& sun);
}
