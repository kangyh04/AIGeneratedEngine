#pragma once

#include "..\Math\Vector.h"

#include <cmath>
#include <cstdint>
#include <numbers>

// The GGX microfacet distribution and visibility of the glTF 2.0 metallic-roughness BRDF (appendix B.3.2), as Renderer\Lighting.hlsli
// computes them, and its importance sampling with the Hammersley points (Karis 2013, "Real Shading in Unreal Engine 4").
namespace Environments
{
	constexpr float c_pi = std::numbers::pi_v<float>;
	// Matches c_minAlpha in Renderer\Lighting.hlsli.
	constexpr float c_minAlpha = 0.002f;

	// B.2.3: α = roughness², at least c_minAlpha.
	inline float AlphaSquared(float roughness)
	{
		const float alpha = std::fmax(roughness * roughness, c_minAlpha);
		return alpha * alpha;
	}

	// B.3.2: D = α² / (π ((N·H)² (α² - 1) + 1)²) for N·H > 0.
	inline float DistributionGgx(float nDotH, float alphaSquared)
	{
		const float d = nDotH * nDotH * (alphaSquared - 1.0f) + 1.0f;
		return nDotH > 0.0f ? alphaSquared / (c_pi * d * d) : 0.0f;
	}

	// B.3.2: V = G / (4 |N·L| |N·V|) of the separable Smith function, for H·L > 0 and H·V > 0, which the callers ensure.
	inline float VisibilitySmith(float nDotL, float nDotV, float alphaSquared)
	{
		const float light = std::fabs(nDotL) + std::sqrt(alphaSquared + (1.0f - alphaSquared) * nDotL * nDotL);
		const float view = std::fabs(nDotV) + std::sqrt(alphaSquared + (1.0f - alphaSquared) * nDotV * nDotV);
		return 1.0f / (light * view);
	}

	// Point i of n of the Hammersley set in the unit square: (i / n, the bits of i mirrored after the binary point).
	inline void Hammersley(uint32_t i, uint32_t n, float& u, float& v)
	{
		uint32_t bits = i;
		bits = (bits << 16) | (bits >> 16);
		bits = ((bits & 0x55555555u) << 1) | ((bits & 0xAAAAAAAAu) >> 1);
		bits = ((bits & 0x33333333u) << 2) | ((bits & 0xCCCCCCCCu) >> 2);
		bits = ((bits & 0x0F0F0F0Fu) << 4) | ((bits & 0xF0F0F0F0u) >> 4);
		bits = ((bits & 0x00FF00FFu) << 8) | ((bits & 0xFF00FF00u) >> 8);
		constexpr float c_twoToMinus32 = 1.0f / 4294967296.0f;
		u = static_cast<float>(i) / static_cast<float>(n);
		v = static_cast<float>(bits) * c_twoToMinus32;
	}

	// A half vector around +z whose density is D(N·H) (N·H) for the point (u, v) of the unit square.
	inline Math::Vector3 ImportanceSampleGgx(float u, float v, float alphaSquared)
	{
		const float phi = 2.0f * c_pi * u;
		const float cosTheta = std::sqrt((1.0f - v) / (1.0f + (alphaSquared - 1.0f) * v));
		const float sinTheta = std::sqrt(std::fmax(1.0f - cosTheta * cosTheta, 0.0f));
		return { sinTheta * std::cos(phi), sinTheta * std::sin(phi), cosTheta };
	}
}
