#pragma once

#include "..\Math\Vector.h"
#include "..\Scene\Component.h"

#include <string>

namespace Sprites
{
	// A frame of a sprite sheet (SpriteSheet.h) that the graphics module draws while the game object is active, and nothing while
	// the sheet is empty. The graphics module throws std::runtime_error for a frame that the sheet lacks.
	CLASS()
	class Sprite : public Scene::Component
	{
		GENERATED_BODY()
	public:
		PROPERTY() std::string sheet;	// Asset path of the sheet.
		PROPERTY() std::string frame;	// Name of the frame in the sheet, which the "sprite" track (Plugins\Animation\SpriteTrack.h) animates.
		PROPERTY() Math::Vector4 color = { 1.0f, 1.0f, 1.0f, 1.0f };	// Multiplies the image: linear color, alpha not premultiplied.

	protected:
		Sprite() = default;
	};

	// A sprite in the world at its game object. The pivot of the frame is at the origin of the game object, and a pixel is
	// 1 / pixelsPerUnit units wide.
	CLASS()
	class SpriteRenderer : public Sprite
	{
		GENERATED_BODY()
	public:
		PROPERTY() float pixelsPerUnit = 100.0f;	// Finite and more than 0.

		// Translucent sprites blend over what is behind them, far ones first, and do not hide what is drawn later. The others are
		// opaque: their pixels with an alpha below alphaCutoff, and those with the alpha 0, are not drawn.
		PROPERTY() bool translucent = false;
		PROPERTY() float alphaCutoff = 0.5f;

		// A billboard turns with the camera, so that it always faces it, at the world position and scale of its game object.
		// Otherwise the sprite takes the whole world matrix, and both of its sides show.
		// shortcut: no billboard that only turns about the vertical axis; add one when sprites stand on the ground.
		PROPERTY() bool billboard = false;
	};

	// A sprite over the world, in pixels of the client area of the window from its top left corner, without a transform.
	CLASS()
	class ScreenSprite : public Sprite
	{
		GENERATED_BODY()
	public:
		PROPERTY() Math::Vector2 position = { 0.0f, 0.0f };	// Where the pivot of the frame is.
		PROPERTY() float scale = 1.0f;	// Window pixels per pixel of the frame.
		PROPERTY() int32_t order = 0;	// Larger orders draw over smaller ones; equal orders in the order of the game objects.
	};
}
