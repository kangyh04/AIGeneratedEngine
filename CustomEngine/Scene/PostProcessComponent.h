#pragma once

#include "Component.h"
#include "..\Math\Vector.h"

namespace Scene
{
	// What happens to the picture of the world after it is lit: how bright it is, how it glows and what of it is out of focus, then its
	// colors and its corners.
	// It works on the game object of the camera that draws the world, and the defaults are what a camera without it gets. Lights
	// and the environment take the exposure and are tone mapped; sprites and particles show their own colors. The other properties
	// then change all of it, but not the screen sprites and the UI, which draw over the result.
	CLASS()
	class PostProcessComponent : public Component
	{
		GENERATED_BODY()
	public:
		// Scales the light before tone mapping. PBR Neutral shows base colors as they are under light of 1 (unitary-white lighting,
		// PBR_Neutral/README.md of KhronosGroup/ToneMapping); a white diffuse surface facing up in the demo reflects a luminance of
		// about 0.76, 0.23 from its environment without the sun and 0.53 from the sun 9.5 degrees above the horizon (MeshDemo.cpp),
		// which the default brings near 1.
		PROPERTY() float exposure = 1.3f;
		// Scales the light by one more factor, which follows the world like an eye that adapts to it: it brings the average luminance
		// of the light in the picture, without its darkest and brightest parts, to middle gray (0.18) times the exposure. Only what
		// takes the exposure counts. The first frame with it shows a factor of 1, the next one what the first one needed. Not saved:
		// it adapts anew after a load.
		PROPERTY() bool autoExposure = false;
		PROPERTY() float autoExposureMin = 0.25f;	// The least and
		PROPERTY() float autoExposureMax = 4.0f;	// the largest such factor.
		// How fast the factor follows: the stops that are missing shrink to 1 / e of them in 1 / speed seconds. 0 keeps the factor.
		PROPERTY() float autoExposureSpeed = 1.5f;
		// How much of the glow around what is bright is added before tone mapping: 0 adds none, 1 as much light as glows.
		PROPERTY() float bloomIntensity = 0.0f;
		// The brightness, the largest of red, green and blue after the exposure, above which colors glow, by what they have above it.
		// Below 1 the colors of sprites glow too; at 0 everything does.
		PROPERTY() float bloomThreshold = 1.0f;
		// How much of the light of the environment the surfaces near a surface keep from it where they hide its view, in corners and where
		// things touch: 0 nothing, 1 about what they hide, half of it at the edge of a floor and a wall. It darkens neither the light of
		// lights nor emissive colors.
		PROPERTY() float ambientOcclusionIntensity = 0.0f;
		PROPERTY() float ambientOcclusionRadius = 0.5f;	// Meters up to which surfaces do so, less and less toward it. 0 is none.
		// How much what is away from the focus distance blurs: the radius infinitely far away, as a part of the height of the picture. At a
		// distance from the camera along its view the radius is blur * (1 - focusDistance / distance), in front of the focus at most that
		// infinitely far away, and nowhere above 0.02. 0 blurs nothing. Translucent sprites and particles blur as what is behind them.
		PROPERTY() float depthOfFieldBlur = 0.0f;
		PROPERTY() float focusDistance = 2.0f;	// Meters. 0 blurs everything alike.
		// The power to which red, green and blue as ratios to middle gray are raised: 1 changes nothing, more darkens what is darker
		// and brightens what is brighter, 0 leaves only middle gray.
		PROPERTY() float contrast = 1.0f;
		PROPERTY() float saturation = 1.0f;		// 1 changes nothing, 0 leaves only the luminance, more makes colors stronger.
		// Above 0 warmer, below 0 colder: the stops by which red gains on blue, with the luminance of gray kept.
		PROPERTY() float temperature = 0.0f;
		PROPERTY() Math::Vector3 colorFilter = { 1.0f, 1.0f, 1.0f };	// Linear, multiplies the colors.
		// How much darker the corners are than the center: 0 changes nothing, 1 and more makes them black.
		PROPERTY() float vignette = 0.0f;
	};

	// The post-process component of the game object of a camera, or null without one. Throws std::runtime_error, naming the game
	// object, for a value that is not finite, or below 0 other than the temperature, and for an autoExposureMin that is 0 or above
	// the autoExposureMax.
	const PostProcessComponent* FindPostProcess(GameObject& camera);
}
