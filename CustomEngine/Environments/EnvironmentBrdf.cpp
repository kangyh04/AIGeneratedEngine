#include "EnvironmentBrdf.h"

#include "Ggx.h"
#include "Half.h"

namespace Environments
{
	namespace
	{
		constexpr float c_texelCenter = 0.5f;
		constexpr float c_fresnelPower = 5.0f;
	}

	BrdfScaleBias IntegrateBrdf(float nDotV, float roughness, uint32_t sampleCount)
	{
		const float alphaSquared = AlphaSquared(roughness);
		const Math::Vector3 view = { std::sqrt(std::fmax(1.0f - nDotV * nDotV, 0.0f)), 0.0f, nDotV };
		float scale = 0.0f;
		float bias = 0.0f;
		for (uint32_t i = 0; i < sampleCount; i++)
		{
			float u = 0.0f;
			float v = 0.0f;
			Hammersley(i, sampleCount, u, v);
			const Math::Vector3 h = ImportanceSampleGgx(u, v, alphaSquared);
			const float vDotH = Math::Dot(view, h);
			const Math::Vector3 light = h * (2.0f * vDotH) - view;
			const float nDotL = light.z;
			if (nDotL <= 0.0f || vDotH <= 0.0f)
			{
				continue;
			}
			// The sample density of the light direction is D (N·H) / (4 V·H), so V D N·L over it is 4 V N·L V·H / N·H.
			const float weight = 4.0f * VisibilitySmith(nDotL, nDotV, alphaSquared) * nDotL * vDotH / h.z;
			const float fresnel = std::pow(1.0f - vDotH, c_fresnelPower);
			scale += (1.0f - fresnel) * weight;
			bias += fresnel * weight;
		}
		return { scale / static_cast<float>(sampleCount), bias / static_cast<float>(sampleCount) };
	}

	std::vector<uint16_t> CreateBrdfTable()
	{
		constexpr uint32_t c_channels = 2;
		std::vector<uint16_t> halves(size_t{ c_brdfTableSize } * c_brdfTableSize * c_channels);
		for (uint32_t y = 0; y < c_brdfTableSize; y++)
		{
			for (uint32_t x = 0; x < c_brdfTableSize; x++)
			{
				const BrdfScaleBias value = IntegrateBrdf((x + c_texelCenter) / c_brdfTableSize, (y + c_texelCenter) / c_brdfTableSize, c_brdfSampleCount);
				const size_t index = (size_t{ y } * c_brdfTableSize + x) * c_channels;
				halves[index] = ToHalf(value.scale);
				halves[index + 1] = ToHalf(value.bias);
			}
		}
		return halves;
	}
}
