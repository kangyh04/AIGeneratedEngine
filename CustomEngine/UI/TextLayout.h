#pragma once

#include "ScreenRect.h"

#include "..\Fonts\FontFile.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace UI
{
	// The code points of UTF-8 text (RFC 3629), or nothing for text that is not UTF-8: a byte that cannot start a sequence, a
	// sequence cut short, a longer sequence than the code point needs, a surrogate (U+D800 to U+DFFF) or a value above U+10FFFF.
	std::optional<std::u32string> DecodeUtf8(std::string_view text);

	// A glyph to draw: the rectangle of its signed distance field in the atlas at a rectangle in pixels.
	struct GlyphQuad
	{
		Rect rect;
		const Fonts::Glyph* glyph;
	};

	// Places the glyphs of the code points in the rectangle, the em `size` pixels, and appends those with an outline to `quads`.
	// '\n' starts a new line. Glyphs follow one another by their advances and the kerning of the font, and a code point that the
	// font lacks takes its .notdef glyph. With `wrap`, a line also breaks before a word, a run of other code points than ' ',
	// whose end would pass the width of the rectangle, dropping the spaces at the break; a word that is wider than the rectangle by
	// itself breaks before the code point that would pass it, which keeps at least one code point on each line. Lines are
	// lineHeight apart, each with its baseline at the ascent below the top of its line plus half of the line gap. `alignment` puts
	// each line and the block of lines in the rectangle, from (0, 0) at its left and top to (1, 1) at its right and bottom.
	// shortcut: glyphs that pass the rectangle draw where they are, with nothing cut off; clip when a UI needs scrolled text.
	void LayoutText(const Fonts::FontData& font, std::u32string_view codepoints, float size, const Rect& rect, const Math::Vector2& alignment,
		bool wrap, std::vector<GlyphQuad>& quads);
}
