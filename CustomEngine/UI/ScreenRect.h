#pragma once

#include "..\Math\Vector.h"
#include "..\Scene\Component.h"

#include <cstdint>

namespace UI
{
	// A rectangle in pixels of the client area of the window, x to the right and y down from its top left corner.
	struct Rect
	{
		float x;
		float y;
		float width;
		float height;
	};

	// Where the UI components of its game object are on the screen: the pivot, a point of the rectangle, is `position` pixels from
	// the anchor, a point of the window, so the rectangle keeps its place relative to that point when the window changes size.
	// The axes are those of Sprites::ScreenSprite: x to the right and y down. It takes nothing from the transform.
	CLASS()
	class ScreenRect : public Scene::Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() Math::Vector2 anchor = { 0.0f, 0.0f };	// From (0, 0) at the top left of the window to (1, 1) at its bottom right.
		PROPERTY() Math::Vector2 pivot = { 0.0f, 0.0f };	// From (0, 0) at the top left of the rectangle to (1, 1) at its bottom right.
		PROPERTY() Math::Vector2 position = { 0.0f, 0.0f };	// In pixels, finite.
		PROPERTY() Math::Vector2 size = { 0.0f, 0.0f };		// In pixels, finite and at least 0.
		PROPERTY() int32_t order = 0;	// Larger orders draw over smaller ones; equal orders in the order of the game objects.

		// The rectangle in a window of this client size. Throws std::runtime_error, naming the game object, for an anchor or a pivot
		// outside 0 to 1, a position that is not finite, or a size that is not finite or is below 0.
		Rect GetRect(uint32_t windowWidth, uint32_t windowHeight) const;
	};
}
