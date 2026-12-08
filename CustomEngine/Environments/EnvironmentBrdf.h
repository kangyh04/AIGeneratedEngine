#pragma once

#include <cstdint>
#include <vector>

namespace Environments
{
	// The environment BRDF table: c_brdfTableSize x c_brdfTableSize texels of two 16-bit floats (RHI::Format::R16G16Float), each
	// from c_brdfSampleCount samples. It is smooth in both coordinates, so the linear sampler between 64 texels reads it closely.
	constexpr uint32_t c_brdfTableSize = 64;
	constexpr uint32_t c_brdfSampleCount = 512;

	struct BrdfScaleBias
	{
		float scale;
		float bias;
	};

	// The second sum of the split sum of Karis 2013 ("Real Shading in Unreal Engine 4") for the specular BRDF of glTF 2.0
	// (appendix B.3.2) and Schlick's Fresnel term F = f0 + (1 - f0) (1 - V·H)⁵: the integral of the BRDF times N·L over the
	// hemisphere is f0 scale + bias, for a view at the cosine nDotV to the normal and the roughness, estimated from sampleCount
	// GGX importance samples.
	BrdfScaleBias IntegrateBrdf(float nDotV, float roughness, uint32_t sampleCount);

	// The table as halves: red the scale and green the bias, rows from the top, texel x of row y at n·v = (x + 0.5) / size and
	// roughness (y + 0.5) / size, so that shaders read it at the texture coordinates (n·v, roughness).
	std::vector<uint16_t> CreateBrdfTable();
}
