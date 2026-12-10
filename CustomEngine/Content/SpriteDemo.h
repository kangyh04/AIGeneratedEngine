#pragma once

#include "Scene\Level.h"

namespace CustomEngine
{
	// Sprites around the rotating cube: on the left a figure that walks in place (an opaque billboard that cuts out, its frames
	// from a sprite track), on the right three translucent billboards in front of the cube that overlap it and one another, and a
	// sign that stands turned (not a billboard). Over everything a panel and a blinking heart on it (screen sprites), which the
	// clip of the figure animates. The figure and the sign have static colliders, which the fox walks around. Sheets, images, clip
	// and controller: Assets\Sprites.
	void CreateSpriteDemo(Scene::Level& level);
}
