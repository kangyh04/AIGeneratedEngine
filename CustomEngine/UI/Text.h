#pragma once

#include "ScreenRect.h"

#include <string>

namespace UI
{
	// Text in the ScreenRect of its game object (UI\TextLayout.h), which the graphics module draws over the screen sprites while
	// the game object is active, and nothing while `font` is empty. The graphics module throws std::runtime_error for a font
	// file that cannot be loaded and for what CheckText rejects.
	CLASS()
	class Text : public Scene::Component
	{
		GENERATED_BODY()
	public:
		// Asset path of a font file, like "Fonts/NotoSansKR-Regular.font", which the build converts from
		// Assets\Fonts\NotoSansKR-Regular.otf.
		PROPERTY() std::string font;
		PROPERTY() std::string text;	// UTF-8; '\n' starts a new line.
		PROPERTY() float size = 16.0f;	// The em in pixels, like the font size of CSS: finite and more than 0.
		PROPERTY() Math::Vector4 color = { 1.0f, 1.0f, 1.0f, 1.0f };	// Linear, alpha not premultiplied, each from 0 to 1.
		// Where the lines are in the rectangle, from (0, 0) at its left and top to (1, 1) at its right and bottom, like the pivot.
		PROPERTY() Math::Vector2 alignment = { 0.0f, 0.0f };
		PROPERTY() bool wrap = false;	// Whether lines break at spaces to fit the width of the rectangle.
	};

	// What the graphics module needs to draw a text: the rectangle and the order of its ScreenRect, and its code points.
	struct CheckedText
	{
		Rect rect;
		int32_t order;
		std::u32string codepoints;
	};

	// Checks the text and its ScreenRect for a window of this client size. Throws std::runtime_error, naming the game object, for a
	// game object without a ScreenRect, what ScreenRect::GetRect rejects, a font path that Scene::AssetFilePath rejects, a size,
	// color or alignment outside its range, and text that is not UTF-8.
	CheckedText CheckText(const Text& text, uint32_t windowWidth, uint32_t windowHeight);
}
