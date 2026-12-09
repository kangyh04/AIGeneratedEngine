#pragma once

#include "..\Fonts\FontFile.h"
#include "..\Math\Vector.h"

#include <span>
#include <vector>

namespace FontConverter
{
	// The 2,350 Hangul syllables of KS X 1001 in its order, which is that of their code points: rows 16 to 40 of its 94 x 94 cells,
	// the EUC-KR lead bytes 0xB0 to 0xC8 with the trail bytes 0xA1 to 0xFE, decoded with code page 949 of Windows. Throws
	// std::runtime_error if Windows lacks the code page or decodes a cell to something else than a Hangul syllable.
	std::vector<char32_t> KsX1001Hangul();

	// The code points of the fonts of the engine: ASCII from U+0020 to U+007E, then KsX1001Hangul.
	std::vector<char32_t> EngineCodepoints();

	// The signed distance field of a shape in a width x height bitmap, rows from the top, whose top left corner is at
	// (left, top) in the pixels of the contours, y down: for the center of each pixel, edgeValue plus valuePerPixel times its
	// distance to the nearest segment of the contours, positive inside and negative outside, clamped to 0 to 255 and truncated,
	// as stbtt_GetGlyphSDF does (left and top are its xoff and yoff).
	// A contour is a closed polygon whose last point joins its first. A point is inside if the contours wind around it a number of
	// times other than 0 (the nonzero rule of TrueType and CFF outlines). Only distances below (255 - edgeValue) / valuePerPixel
	// inside and edgeValue / valuePerPixel outside are measured, as farther ones clamp.
	// shortcut: where contours overlap, segments inside the shape count as outline too and lighten it there; remove the overlaps
	// first for a font that has them (Noto Sans KR Regular has none).
	std::vector<uint8_t> SignedDistanceField(std::span<const std::vector<Math::Vector2>> contours, int left, int top, int width, int height,
		float edgeValue, float valuePerPixel);

	// Converts a TrueType or OpenType font (glyf or CFF outlines) into a font of signed distance fields with the glyph of each code
	// point, which must increase, its .notdef glyph, and the kerning of the pairs of the code points from U+0020 to U+007E that
	// have it. The font file must be trusted (stb_truetype does not check the offsets in it). Throws std::runtime_error for a file
	// that stb_truetype cannot read, a code point without a glyph, and an atlas that would pass Fonts::c_maxAtlasSize.
	Fonts::FontData ConvertFont(std::span<const std::byte> fontFile, std::span<const char32_t> codepoints);
}
