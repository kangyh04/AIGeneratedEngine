#pragma once

// Direct light from the lights of KHR_lights_punctual on the metallic-roughness material of glTF 2.0, with the sample BRDF of its
// appendix B, light from the environment all around (image-based light, ibl-design.md), then the tone mapping of the result for the
// render target. Without an environment a surface that no light reaches is black, apart from its emissive color.

#include "Frame.hlsli"
#include "..\..\ThirdParty\PBR_Neutral\PbrNeutral.hlsli"

// The lights match Scene\Light.h.
struct DirectionalLight
{
	float3 color;
	float intensity;
	float3 direction;
	float padding;
};

struct PointLight
{
	float3 color;
	float intensity;
	float3 position;
	float range;
};

struct SpotLight
{
	float3 color;
	float intensity;
	float3 position;
	float range;
	float3 direction;
	float innerConeAngle;
	float outerConeAngle;
	float3 padding;
};

// A point of a surface, in world space.
struct Surface
{
	float3 position;
	float3 normal;		// Unit length.
	float3 baseColor;	// Linear.
	float metallic;
	float roughness;
};

static const float c_pi = 3.14159265f;
// α = 0 makes D of B.3.2 0 / 0 where N = H; this least α keeps the highlight of a smooth surface finite.
static const float c_minAlpha = 0.002f;
// B.3.5: the f0 of a dielectric with the index of refraction 1.5.
static const float c_dielectricF0 = 0.04f;
// The half vector of light from straight behind the eye has no direction; below this squared length it is 0.
static const float c_minSquaredLength = 1e-12f;
// The least distance from a point or spot light: 1 mm is far below the size of what it lights and keeps 1 / distance² finite (1e6);
// a surface at the light itself has no direction to it and gets none of its light.
static const float c_minLightDistance = 0.001f;
// KHR_lights_punctual: the least difference of the cosines of the cone angles that the falloff of a spot light divides by.
static const float c_minConeCosineDifference = 0.001f;
// Scales the light of the scene before tone mapping. PBR Neutral shows base colors as they are under light of 1 (unitary-white
// lighting, PBR_Neutral/README.md of KhronosGroup/ToneMapping); a white diffuse surface facing up in the demo reflects about 0.91,
// 0.76 from its environment and 0.15 from its sun 9.5 degrees above the horizon (MeshDemo.cpp), which this brings near 1.
static const float c_exposure = 1.1f;
// Matches c_noEnvironment in EnvironmentPass.h.
static const uint c_noEnvironment = 0xFFFFFFFF;

// B.3.2: the Trowbridge-Reitz/GGX distribution D = α² χ⁺(N·H) / (π ((N·H)² (α² - 1) + 1)²).
float DistributionGgx(float nDotH, float alphaSquared)
{
	const float d = nDotH * nDotH * (alphaSquared - 1.0f) + 1.0f;
	return nDotH > 0.0f ? alphaSquared / (c_pi * d * d) : 0.0f;
}

// B.3.2: the visibility V = G / (4 |N·L| |N·V|) of the separable Smith joint masking-shadowing function G:
// χ⁺(H·L) / (|N·L| + sqrt(α² + (1 - α²) (N·L)²)) χ⁺(H·V) / (|N·V| + sqrt(α² + (1 - α²) (N·V)²)).
float VisibilitySmith(float nDotL, float nDotV, float hDotL, float hDotV, float alphaSquared)
{
	const float light = abs(nDotL) + sqrt(alphaSquared + (1.0f - alphaSquared) * nDotL * nDotL);
	const float view = abs(nDotV) + sqrt(alphaSquared + (1.0f - alphaSquared) * nDotV * nDotV);
	return hDotL > 0.0f && hDotV > 0.0f ? 1.0f / (light * view) : 0.0f;
}

// B.3.5: the BRDF of the material for light from toLight that leaves toward toEye, both unit vectors.
float3 Brdf(Surface surface, float3 toLight, float3 toEye)
{
	const float3 sum = toLight + toEye;
	const float3 h = sum * rsqrt(max(dot(sum, sum), c_minSquaredLength));
	const float vDotH = dot(toEye, h);
	const float alpha = max(surface.roughness * surface.roughness, c_minAlpha);	// B.2.3: α = roughness².
	const float alphaSquared = alpha * alpha;
	// B.3.2: specular_brdf(α) = V D.
	const float specular = VisibilitySmith(dot(surface.normal, toLight), dot(surface.normal, toEye), dot(h, toLight), vDotH, alphaSquared) *
		DistributionGgx(dot(surface.normal, h), alphaSquared);
	const float3 diffuse = surface.baseColor / c_pi;	// B.3.3: diffuse_brdf(color) = (1 / π) color.
	const float fresnelWeight = pow(1.0f - abs(vDotH), 5.0f);	// B.3.4: Schlick, F = f0 + (1 - f0) (1 - |V·H|)⁵.
	// B.3.5: metal_brdf = specular_brdf (baseColor + (1 - baseColor) (1 - |V·H|)⁵),
	// dielectric_brdf = mix(diffuse_brdf(baseColor), specular_brdf, 0.04 + (1 - 0.04) (1 - |V·H|)⁵),
	// material = mix(dielectric_brdf, metal_brdf, metallic).
	const float3 metal = specular * (surface.baseColor + (1.0f - surface.baseColor) * fresnelWeight);
	const float3 dielectric = lerp(diffuse, specular.xxx, c_dielectricF0 + (1.0f - c_dielectricF0) * fresnelWeight);
	return lerp(dielectric, metal, surface.metallic);
}

// The light that leaves toward the eye for light of this color times intensity arriving from toLight: the BRDF times the light
// on the surface, which falls with the cosine of its angle to the normal.
float3 Reflect(Surface surface, float3 toEye, float3 toLight, float3 light)
{
	const float nDotL = dot(surface.normal, toLight);
	return nDotL > 0.0f ? Brdf(surface, toLight, toEye) * light * nDotL : float3(0.0f, 0.0f, 0.0f);
}

// KHR_lights_punctual, range property: the inverse square law with a smooth cutoff at the range,
// max(min(1 - (distance / range)⁴, 1), 0) / distance².
float RangeAttenuation(float distance, float range)
{
	const float ratio = distance / range;
	const float ratioSquared = ratio * ratio;
	return max(min(1.0f - ratioSquared * ratioSquared, 1.0f), 0.0f) / (distance * distance);
}

// KHR_lights_punctual, inner and outer cone angles: the reference falloff between the cosines of the two angles, squared.
float SpotAttenuation(SpotLight light, float3 toLight)
{
	const float innerCosine = cos(light.innerConeAngle);
	const float outerCosine = cos(light.outerConeAngle);
	const float scale = 1.0f / max(c_minConeCosineDifference, innerCosine - outerCosine);
	const float offset = -outerCosine * scale;
	const float attenuation = saturate(dot(light.direction, -toLight) * scale + offset);
	return attenuation * attenuation;
}

// The light of every light of the frame that leaves the surface toward the camera.
float3 DirectLight(Surface surface, FrameConstants frame)
{
	const float3 toEye = normalize(frame.cameraPosition - surface.position);
	float3 color = float3(0.0f, 0.0f, 0.0f);

	StructuredBuffer<DirectionalLight> directionalLights = ResourceDescriptorHeap[frame.directionalLights];
	for (uint i = 0; i < frame.directionalLightCount; i++)
	{
		const DirectionalLight light = directionalLights[i];
		color += Reflect(surface, toEye, -light.direction, light.color * light.intensity);
	}

	StructuredBuffer<PointLight> pointLights = ResourceDescriptorHeap[frame.pointLights];
	for (uint p = 0; p < frame.pointLightCount; p++)
	{
		const PointLight light = pointLights[p];
		const float3 offset = light.position - surface.position;
		const float distance = max(length(offset), c_minLightDistance);
		color += Reflect(surface, toEye, offset / distance, light.color * light.intensity * RangeAttenuation(distance, light.range));
	}

	StructuredBuffer<SpotLight> spotLights = ResourceDescriptorHeap[frame.spotLights];
	for (uint s = 0; s < frame.spotLightCount; s++)
	{
		const SpotLight light = spotLights[s];
		const float3 offset = light.position - surface.position;
		const float distance = max(length(offset), c_minLightDistance);
		const float3 toLight = offset / distance;
		color += Reflect(surface, toEye, toLight, light.color * light.intensity * RangeAttenuation(distance, light.range) *
			SpotAttenuation(light, toLight));
	}
	return color;
}

// The light of the environment of the frame that leaves the surface toward the camera, scaled by the occlusion of the surface,
// which glTF 2.0 applies to indirect light only (§3.9.3). The split sum of Karis 2013: the specular cube filtered for the roughness
// in the reflected direction times f0 scale + bias of the BRDF table, where f0 is 0.04 for a dielectric and the base color for a
// metal (B.3.5), and the irradiance times the base color for the diffuse part of a dielectric, which mixes with the specular part
// by that same weight as dielectric_brdf mixes them by the Fresnel term.
float3 EnvironmentLight(Surface surface, FrameConstants frame, float occlusion)
{
	if (frame.specularEnvironment == c_noEnvironment)
	{
		return float3(0.0f, 0.0f, 0.0f);
	}
	TextureCube<float4> specularCube = ResourceDescriptorHeap[frame.specularEnvironment];
	TextureCube<float4> irradianceCube = ResourceDescriptorHeap[frame.irradianceEnvironment];
	Texture2D<float4> brdfTable = ResourceDescriptorHeap[frame.environmentBrdf];
	SamplerState environmentSampler = SamplerDescriptorHeap[frame.environmentSampler];

	const float3 toEye = normalize(frame.cameraPosition - surface.position);
	// The table has n·v along x and the roughness along y (Environments\EnvironmentBrdf.h), the specular cube one mip per step of
	// roughness from 0 in mip 0 to 1 in the last (Environments\EnvironmentFile.h).
	const float2 brdf = brdfTable.SampleLevel(environmentSampler, float2(saturate(dot(surface.normal, toEye)), surface.roughness), 0.0f).rg;
	const float3 prefiltered = specularCube.SampleLevel(environmentSampler, reflect(-toEye, surface.normal),
		surface.roughness * (frame.specularMipCount - 1)).rgb;
	const float3 irradiance = irradianceCube.SampleLevel(environmentSampler, surface.normal, 0.0f).rgb;
	const float3 dielectric = lerp(irradiance * surface.baseColor, prefiltered, c_dielectricF0 * brdf.x + brdf.y);
	const float3 metal = (surface.baseColor * brdf.x + brdf.y) * prefiltered;
	return lerp(dielectric, metal, surface.metallic) * frame.environmentIntensity * occlusion;
}

// The light of the scene exposed and tone mapped to 0..1, still linear: the sRGB view of the render target encodes it.
float3 ToneMap(float3 light)
{
	return PBRNeutralToneMapping(light * c_exposure);
}
