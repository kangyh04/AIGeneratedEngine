#pragma once

#include "SceneColor.hlsli"
#include "..\..\ThirdParty\PBR_Neutral\PbrNeutral.hlsli"

// From samples of the scene texture (SceneColor.hlsli) to the linear colors from 0 to 1 that the render target shows, and from those
// back to light that can be blurred.

// A sample of the scene texture as linear color from 0 to 1. Where alpha is 0 it is all light and tone mapped, where alpha is 1 it
// shows as it is. Between them, as of a translucent sprite over a surface, the color has light in it that may be far above 1 and
// would show as it is too. What does is therefore at most alpha, as much as sprites of colors up to 1 add, or the tone mapped
// color if that is more.
float3 ToneMapSample(float4 scene)
{
	// Additive particles over a color near the largest one may pass it.
	const float3 color = ClampSceneColor(scene.rgb);
	const float3 toneMapped = PBRNeutralToneMapping(color);
	return (1.0f - scene.a) * toneMapped + scene.a * min(color, max(toneMapped, scene.a));
}

// How PBRNeutralToneMapping compresses the largest channel of a color where it is above a start: to 1 - d * d / (channel + d - start).
static const float c_compressionStart = 0.76f;
static const float c_compression = 1.0f - c_compressionStart;	// The d.
// What a color keeps below 1, where that has no inverse: a color of the light, which comes to about 1000, and one that shows as it is.
// White of a sprite comes to 6.3 so, a bright thing among others, and shows as 254 of 255 again.
static const float c_leastRestOfLight = 0.00006f;
static const float c_leastRestOfScreen = 0.01f;

// The result of ToneMapSample for a sample with this alpha as light again, so that what is bright stays so when it is averaged with
// other colors. Only the compression is undone, for all channels alike: PBRNeutralToneMapping also turns what is bright toward
// white, so it has no light for a bright and strong color of a sprite, and through its inverse red would come back as pink.
float3 LightOfShown(float3 shown, float alpha)
{
	const float peak = max(shown.r, max(shown.g, shown.b));
	if (peak <= c_compressionStart)
	{
		return shown;
	}
	const float rest = max(1.0f - peak, lerp(c_leastRestOfLight, c_leastRestOfScreen, alpha));
	return shown * ((c_compression * c_compression / rest - c_compression + c_compressionStart) / peak);
}

// The inverse of LightOfShown.
float3 ShownOfLight(float3 light)
{
	const float peak = max(light.r, max(light.g, light.b));
	if (peak <= c_compressionStart)
	{
		return light;
	}
	return light * ((1.0f - c_compression * c_compression / (peak + c_compression - c_compressionStart)) / peak);
}
