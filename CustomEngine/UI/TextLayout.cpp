#include "TextLayout.h"

#include <algorithm>
#include <span>

namespace UI
{
	namespace
	{
		constexpr char32_t c_space = U' ';
		constexpr char32_t c_newline = U'\n';
		constexpr char32_t c_maxCodepoint = 0x10FFFF;
		constexpr char32_t c_firstSurrogate = 0xD800;
		constexpr char32_t c_lastSurrogate = 0xDFFF;

		// The lead byte of a sequence of each length, the bits of the code point that it holds, and the smallest code point of the
		// length (RFC 3629 §3).
		struct SequenceKind
		{
			uint8_t leadMask;
			uint8_t leadBits;
			char32_t smallest;
		};
		constexpr SequenceKind c_sequenceKinds[] = {
			{ 0x80, 0x00, 0x0 },
			{ 0xE0, 0xC0, 0x80 },
			{ 0xF0, 0xE0, 0x800 },
			{ 0xF8, 0xF0, 0x10000 },
		};
		constexpr uint8_t c_continuationMask = 0xC0;
		constexpr uint8_t c_continuationBits = 0x80;
		constexpr int c_bitsPerContinuation = 6;

		const Fonts::Glyph& FindGlyph(const Fonts::FontData& font, char32_t codepoint)
		{
			const auto glyphs = std::span(font.glyphs).subspan(1);
			const auto found = std::ranges::lower_bound(glyphs, static_cast<uint32_t>(codepoint), {}, &Fonts::Glyph::codepoint);
			return found != glyphs.end() && found->codepoint == codepoint ? *found : font.glyphs[0];
		}

		float FindKerning(const Fonts::FontData& font, char32_t first, char32_t second)
		{
			const auto found = std::ranges::lower_bound(font.kerning, std::pair<uint32_t, uint32_t>(first, second), {},
				[](const Fonts::KerningPair& pair) { return std::pair(pair.first, pair.second); });
			return found != font.kerning.end() && found->first == first && found->second == second ? found->amount : 0.0f;
		}

		// Pixels of the atlas from the start of the line to the pen after it.
		float Measure(const Fonts::FontData& font, std::u32string_view line)
		{
			float pen = 0.0f;
			for (size_t i = 0; i < line.size(); i++)
			{
				pen += (i > 0 ? FindKerning(font, line[i - 1], line[i]) : 0.0f) + FindGlyph(font, line[i]).advance;
			}
			return pen;
		}

		// Splits a paragraph into lines that fit `width`, in pixels of the atlas, as LayoutText describes.
		void Wrap(const Fonts::FontData& font, std::u32string_view paragraph, float width, std::vector<std::u32string_view>& lines)
		{
			size_t start = 0;
			while (true)
			{
				// The first code point other than ' ' whose advance passes the width, if any, after the first code point of the line.
				float pen = 0.0f;
				size_t overflow = paragraph.size();
				for (size_t i = start; i < paragraph.size(); i++)
				{
					pen += (i > start ? FindKerning(font, paragraph[i - 1], paragraph[i]) : 0.0f) + FindGlyph(font, paragraph[i]).advance;
					if (pen > width && paragraph[i] != c_space && i > start)
					{
						overflow = i;
						break;
					}
				}
				if (overflow == paragraph.size())
				{
					lines.push_back(paragraph.substr(start));
					return;
				}
				size_t wordStart = overflow;
				while (wordStart > start && paragraph[wordStart - 1] != c_space)
				{
					wordStart--;
				}
				size_t spacesStart = wordStart;
				while (spacesStart > start && paragraph[spacesStart - 1] == c_space)
				{
					spacesStart--;
				}
				// Before the word if something other than spaces comes before it on the line, otherwise within the word.
				const size_t end = spacesStart > start ? spacesStart : overflow;
				lines.push_back(paragraph.substr(start, end - start));
				start = spacesStart > start ? wordStart : overflow;
			}
		}
	}

	std::optional<std::u32string> DecodeUtf8(std::string_view text)
	{
		std::u32string codepoints;
		codepoints.reserve(text.size());
		for (size_t i = 0; i < text.size();)
		{
			const uint8_t lead = static_cast<uint8_t>(text[i]);
			size_t length = 0;
			while (length < std::size(c_sequenceKinds) && (lead & c_sequenceKinds[length].leadMask) != c_sequenceKinds[length].leadBits)
			{
				length++;
			}
			if (length == std::size(c_sequenceKinds) || i + length >= text.size())
			{
				return std::nullopt;
			}
			const SequenceKind& kind = c_sequenceKinds[length];
			char32_t codepoint = lead & static_cast<uint8_t>(~kind.leadMask);
			for (size_t k = 1; k <= length; k++)
			{
				const uint8_t continuation = static_cast<uint8_t>(text[i + k]);
				if ((continuation & c_continuationMask) != c_continuationBits)
				{
					return std::nullopt;
				}
				codepoint = (codepoint << c_bitsPerContinuation) | (continuation & static_cast<uint8_t>(~c_continuationMask));
			}
			if (codepoint < kind.smallest || codepoint > c_maxCodepoint || (codepoint >= c_firstSurrogate && codepoint <= c_lastSurrogate))
			{
				return std::nullopt;
			}
			codepoints.push_back(codepoint);
			i += length + 1;
		}
		return codepoints;
	}

	void LayoutText(const Fonts::FontData& font, std::u32string_view codepoints, float size, const Rect& rect, const Math::Vector2& alignment,
		bool wrap, std::vector<GlyphQuad>& quads)
	{
		const float scale = size / static_cast<float>(font.emPixels);
		std::vector<std::u32string_view> lines;
		for (size_t start = 0;;)
		{
			const size_t end = std::min(codepoints.find(c_newline, start), codepoints.size());
			const std::u32string_view paragraph = codepoints.substr(start, end - start);
			if (wrap)
			{
				Wrap(font, paragraph, rect.width / scale, lines);
			}
			else
			{
				lines.push_back(paragraph);
			}
			if (end == codepoints.size())
			{
				break;
			}
			start = end + 1;
		}

		const float lineHeight = font.lineHeight * scale;
		const float baseline = (font.ascent + (font.lineHeight - (font.ascent - font.descent)) / 2.0f) * scale;
		const float top = rect.y + (rect.height - lineHeight * static_cast<float>(lines.size())) * alignment.y;
		for (size_t l = 0; l < lines.size(); l++)
		{
			const std::u32string_view line = lines[l];
			const float left = rect.x + (rect.width - Measure(font, line) * scale) * alignment.x;
			const float y = top + lineHeight * static_cast<float>(l) + baseline;
			float pen = 0.0f;
			for (size_t i = 0; i < line.size(); i++)
			{
				const Fonts::Glyph& glyph = FindGlyph(font, line[i]);
				pen += i > 0 ? FindKerning(font, line[i - 1], line[i]) : 0.0f;
				if (glyph.width > 0 && glyph.height > 0)
				{
					quads.push_back({ { left + (pen + glyph.left) * scale, y + glyph.top * scale, glyph.width * scale, glyph.height * scale }, &glyph });
				}
				pen += glyph.advance;
			}
		}
	}
}
