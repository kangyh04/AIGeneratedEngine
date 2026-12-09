#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace Fonts
{
	// Limits of a font, so that an untrusted file takes bounded memory (c_maxFontFileBytes). The atlas fits in a texture of the
	// RHI (RHI::c_maxTextureSize); metrics are at most c_maxMetricEms em in size.
	constexpr uint32_t c_maxAtlasSize = 4096;
	constexpr uint32_t c_maxEmPixels = 256;
	constexpr uint32_t c_maxGlyphs = 1u << 16;
	constexpr uint32_t c_maxKerningPairs = 1u << 16;
	constexpr float c_maxMetricEms = 8.0f;

	// The code point of the first glyph, the .notdef glyph (glyph 0 of the source font), which stands for code points that the font
	// lacks. It is above every Unicode code point.
	constexpr uint32_t c_notdefCodepoint = 0xFFFFFFFF;

	// A glyph and where its signed distance field is in the atlas. Distances are in pixels of the atlas, at emPixels per em.
	struct Glyph
	{
		uint32_t codepoint;
		float advance;	// From the pen to the pen of the next glyph, from 0.
		// The top left corner of the rectangle from the pen on the baseline, x to the right and y down. The rectangle has the
		// outline at the scale of the atlas with the padding of the field around it, and is empty for a glyph without an outline.
		int16_t left;
		int16_t top;
		uint16_t x;
		uint16_t y;
		uint16_t width;
		uint16_t height;
	};

	// Added to the advance of `first` when `second` follows it.
	struct KerningPair
	{
		uint32_t first;
		uint32_t second;
		float amount;
	};

	// A font as glyphs in a single-channel atlas of signed distance fields (RHI::Format::R8Unorm, one byte per texel): a texel is
	// edgeValue on the outline, more inside and less outside, by valuePerTexel for each texel of distance, clamped to 0 to 1.
	// Distances are in pixels of the atlas, at emPixels per em; the descent is below the baseline and so at most 0, and the
	// distance between baselines is lineHeight. glyphs has the .notdef glyph first, then the others by increasing code point;
	// kerning is by increasing first and then second code point, both of glyphs of the font.
	struct FontData
	{
		uint32_t emPixels;
		float ascent;
		float descent;
		float lineHeight;
		float edgeValue;
		float valuePerTexel;
		uint32_t atlasWidth;
		uint32_t atlasHeight;
		std::vector<Glyph> glyphs;
		std::vector<KerningPair> kerning;
		std::vector<uint8_t> atlas;	// Rows from the top, texels of a row from the left.
	};

	// Largest font file within the limits above.
	extern const uint64_t c_maxFontFileBytes;

	// The bytes of a font file (format in FontFile.cpp). Throws std::runtime_error, naming the font, for a font that LoadFont would
	// reject, so that every saved font loads.
	std::vector<std::byte> SaveFont(const FontData& font);

	// Reads font data, treating it as untrusted. Throws std::runtime_error, naming the data, for data that is not a font of this
	// format and version or is cut short or longer, and for values outside the limits: emPixels from 1 to c_maxEmPixels, an atlas
	// from 1 to c_maxAtlasSize texels wide and high, 1 to c_maxGlyphs glyphs and up to c_maxKerningPairs pairs, metrics, advances
	// and kerning that are not finite or exceed c_maxMetricEms em, an ascent below 0, a descent above 0, a line height of 0 or
	// less, edgeValue not between 0 and 1, valuePerTexel not above 0 and at most 1, a first glyph that is not .notdef, code points
	// that are not Unicode scalar values (up to U+10FFFF, without surrogates), glyphs or kerning pairs that repeat or are out of
	// order, kerning of code points without a glyph, and glyph rectangles outside the atlas.
	FontData LoadFont(std::span<const std::byte> data);

	// LoadFont for a file, whose path the errors name ("Font file <path>"). Also throws std::runtime_error if the file cannot be read
	// or has more than c_maxFontFileBytes.
	FontData LoadFontFile(const std::filesystem::path& path);
}
