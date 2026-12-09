// Converts trusted fonts only: stb_truetype reads offsets from the font file without checking them
// (the header of ThirdParty\stb_truetype\stb_truetype.h).

#include "FontConversion.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "..\..\ThirdParty\stb_truetype\stb_truetype.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <memory>
#include <new>
#include <numeric>
#include <stdexcept>

namespace FontConverter
{
	namespace
	{
		constexpr char32_t c_firstAscii = U' ';
		constexpr char32_t c_lastAscii = U'~';

		constexpr UINT c_koreanCodePage = 949;
		constexpr uint8_t c_firstHangulLead = 0xB0;
		constexpr uint8_t c_lastHangulLead = 0xC8;
		constexpr uint8_t c_firstTrail = 0xA1;
		constexpr uint8_t c_lastTrail = 0xFE;
		constexpr char32_t c_firstHangulSyllable = 0xAC00;
		constexpr char32_t c_lastHangulSyllable = 0xD7A3;

		// 48 pixels per em make the strokes of Noto Sans KR Regular about 3 texels wide in Hangul and 4 in Latin, enough for
		// bilinear filtering to keep strokes and gaps apart. The field reaches 5 texels around each outline, the value changing by
		// 128 / 5 per texel, so the blend over one pixel in the shader stays within it down to a tenth of that size.
		constexpr int c_emPixels = 48;
		constexpr int c_padding = 5;
		constexpr uint8_t c_edgeByte = 128;
		constexpr float c_valuePerPixel = static_cast<float>(c_edgeByte) / static_cast<float>(c_padding);
		constexpr float c_byteMax = 255.0f;
		constexpr int c_atlasWidth = 2048;

		// stbtt_FlattenCurves splits a curve until it finds it within about this many texels of its chords, less than one step of
		// the 8-bit field.
		constexpr float c_flatness = 1.0f / 32.0f;

		// The outline of a glyph as polygons in pixels at the scale, y down.
		std::vector<std::vector<Math::Vector2>> Flatten(const stbtt_fontinfo& font, int glyph, float scale)
		{
			const auto freeShape = [&font](stbtt_vertex* vertices) { stbtt_FreeShape(&font, vertices); };
			const auto freeMemory = [&font](void* memory) { STBTT_free(memory, font.userdata); };
			stbtt_vertex* vertices = nullptr;
			const int vertexCount = stbtt_GetGlyphShape(&font, glyph, &vertices);
			const std::unique_ptr<stbtt_vertex, decltype(freeShape)> shape(vertices, freeShape);
			int* lengths = nullptr;
			int contourCount = 0;
			// The internal (static) flattening of stbtt_Rasterize, for the outlines that stb_truetype rasterizes; pinned stb_truetype.h only.
			const std::unique_ptr<stbtt__point, decltype(freeMemory)> points(stbtt_FlattenCurves(vertices, vertexCount, c_flatness / scale,
				&lengths, &contourCount, font.userdata), freeMemory);
			const std::unique_ptr<int, decltype(freeMemory)> ownedLengths(lengths, freeMemory);
			if (points == nullptr && vertexCount > 0)
			{
				throw std::bad_alloc();
			}
			std::vector<std::vector<Math::Vector2>> contours(contourCount);
			const stbtt__point* point = points.get();
			for (int contour = 0; contour < contourCount; contour++)
			{
				for (int i = 0; i < lengths[contour]; i++, point++)
				{
					contours[contour].push_back({ point->x * scale, -point->y * scale });
				}
			}
			return contours;
		}

		float DistanceToSegment(const Math::Vector2& point, const Math::Vector2& a, const Math::Vector2& b)
		{
			const Math::Vector2 along = b - a;
			const float lengthSquared = Math::Dot(along, along);
			const float t = lengthSquared > 0.0f ? std::clamp(Math::Dot(point - a, along) / lengthSquared, 0.0f, 1.0f) : 0.0f;
			return Math::Length(point - (a + along * t));
		}

		struct Crossing
		{
			float x;
			int winding;
		};

		struct GlyphBitmap
		{
			int left;
			int top;
			int width;
			int height;
			std::vector<uint8_t> pixels;
		};

		GlyphBitmap RenderGlyph(const stbtt_fontinfo& font, int glyph, float scale)
		{
			int x0 = 0;
			int y0 = 0;
			int x1 = 0;
			int y1 = 0;
			stbtt_GetGlyphBitmapBox(&font, glyph, scale, scale, &x0, &y0, &x1, &y1);
			if (x0 >= x1 || y0 >= y1)
			{
				return { 0, 0, 0, 0, {} };
			}
			GlyphBitmap bitmap = { x0 - c_padding, y0 - c_padding, x1 - x0 + 2 * c_padding, y1 - y0 + 2 * c_padding, {} };
			bitmap.pixels = SignedDistanceField(Flatten(font, glyph, scale), bitmap.left, bitmap.top, bitmap.width, bitmap.height, c_edgeByte,
				c_valuePerPixel);
			return bitmap;
		}

		[[noreturn]] void Fail(std::string_view message)
		{
			throw std::runtime_error(std::string(message));
		}
	}

	std::vector<char32_t> KsX1001Hangul()
	{
		if (!IsValidCodePage(c_koreanCodePage))
		{
			Fail("Windows lacks code page 949, which lists the Hangul of KS X 1001.");
		}
		std::vector<char32_t> codepoints;
		for (int lead = c_firstHangulLead; lead <= c_lastHangulLead; lead++)
		{
			for (int trail = c_firstTrail; trail <= c_lastTrail; trail++)
			{
				const std::array<char, 2> bytes = { static_cast<char>(lead), static_cast<char>(trail) };
				wchar_t character = 0;
				const int length = MultiByteToWideChar(c_koreanCodePage, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()),
					&character, 1);
				if (length != 1 || character < c_firstHangulSyllable || character > c_lastHangulSyllable)
				{
					Fail(std::format("Code page 949 does not decode the bytes {:02X} {:02X} to a Hangul syllable.", lead, trail));
				}
				codepoints.push_back(character);
			}
		}
		return codepoints;
	}

	std::vector<char32_t> EngineCodepoints()
	{
		std::vector<char32_t> codepoints(c_lastAscii - c_firstAscii + 1);
		std::iota(codepoints.begin(), codepoints.end(), c_firstAscii);
		const std::vector<char32_t> hangul = KsX1001Hangul();
		codepoints.insert(codepoints.end(), hangul.begin(), hangul.end());
		return codepoints;
	}

	std::vector<uint8_t> SignedDistanceField(std::span<const std::vector<Math::Vector2>> contours, int left, int top, int width, int height,
		float edgeValue, float valuePerPixel)
	{
		const float reach = std::max(c_byteMax - edgeValue, edgeValue) / valuePerPixel;
		std::vector<float> distances(size_t(width) * height, reach);
		const auto center = [&](int x, int y) { return Math::Vector2{ static_cast<float>(left + x) + 0.5f, static_cast<float>(top + y) + 0.5f }; };
		const auto forEachSegment = [&](auto function)
		{
			for (const std::vector<Math::Vector2>& contour : contours)
			{
				for (size_t i = 0; i < contour.size(); i++)
				{
					function(contour[i], contour[(i + 1) % contour.size()]);
				}
			}
		};

		// Each segment only reaches the pixels whose centers are within `reach` of its bounding box.
		forEachSegment([&](const Math::Vector2& a, const Math::Vector2& b)
		{
			const int firstX = std::max(0, static_cast<int>(std::floor(std::min(a.x, b.x) - reach - 0.5f)) - left);
			const int lastX = std::min(width - 1, static_cast<int>(std::ceil(std::max(a.x, b.x) + reach - 0.5f)) - left);
			const int firstY = std::max(0, static_cast<int>(std::floor(std::min(a.y, b.y) - reach - 0.5f)) - top);
			const int lastY = std::min(height - 1, static_cast<int>(std::ceil(std::max(a.y, b.y) + reach - 0.5f)) - top);
			for (int y = firstY; y <= lastY; y++)
			{
				for (int x = firstX; x <= lastX; x++)
				{
					float& distance = distances[size_t(y) * width + x];
					distance = std::min(distance, DistanceToSegment(center(x, y), a, b));
				}
			}
		});

		// The winding number of each pixel center, from the segments that cross its row to the left of it. A segment crosses a row
		// if one end is at or above it and the other below, so a vertex on the row counts once and a level segment never.
		std::vector<uint8_t> field(distances.size());
		std::vector<Crossing> crossings;
		for (int y = 0; y < height; y++)
		{
			const float rowY = center(0, y).y;
			crossings.clear();
			forEachSegment([&](const Math::Vector2& a, const Math::Vector2& b)
			{
				if ((a.y <= rowY) != (b.y <= rowY))
				{
					crossings.push_back({ a.x + (rowY - a.y) * (b.x - a.x) / (b.y - a.y), b.y > a.y ? 1 : -1 });
				}
			});
			std::ranges::sort(crossings, {}, &Crossing::x);
			int winding = 0;
			size_t next = 0;
			for (int x = 0; x < width; x++)
			{
				const float columnX = center(x, y).x;
				while (next < crossings.size() && crossings[next].x < columnX)
				{
					winding += crossings[next++].winding;
				}
				const size_t index = size_t(y) * width + x;
				const float value = edgeValue + valuePerPixel * (winding != 0 ? distances[index] : -distances[index]);
				field[index] = static_cast<uint8_t>(std::clamp(value, 0.0f, c_byteMax));	// Truncated as stbtt_GetGlyphSDF does.
			}
		}
		return field;
	}

	Fonts::FontData ConvertFont(std::span<const std::byte> fontFile, std::span<const char32_t> codepoints)
	{
		const unsigned char* const data = reinterpret_cast<const unsigned char*>(fontFile.data());
		const int offset = stbtt_GetFontOffsetForIndex(data, 0);
		stbtt_fontinfo font = {};
		if (offset < 0 || !stbtt_InitFont(&font, data, offset))
		{
			Fail("stb_truetype cannot read the font.");
		}
		const float scale = stbtt_ScaleForMappingEmToPixels(&font, static_cast<float>(c_emPixels));
		int ascent = 0;
		int descent = 0;
		int lineGap = 0;
		stbtt_GetFontVMetrics(&font, &ascent, &descent, &lineGap);

		// The .notdef glyph, then the glyphs of the code points.
		std::vector<int> glyphIndices = { 0 };
		for (size_t i = 0; i < codepoints.size(); i++)
		{
			if (i > 0 && codepoints[i] <= codepoints[i - 1])
			{
				Fail(std::format("The code point U+{:04X} does not follow U+{:04X}.", static_cast<uint32_t>(codepoints[i]),
					static_cast<uint32_t>(codepoints[i - 1])));
			}
			const int glyph = stbtt_FindGlyphIndex(&font, static_cast<int>(codepoints[i]));
			if (glyph == 0)
			{
				Fail(std::format("The font has no glyph for U+{:04X}.", static_cast<uint32_t>(codepoints[i])));
			}
			glyphIndices.push_back(glyph);
		}

		std::vector<GlyphBitmap> bitmaps;
		bitmaps.reserve(glyphIndices.size());
		for (const int glyph : glyphIndices)
		{
			bitmaps.push_back(RenderGlyph(font, glyph, scale));
		}

		// Rows of glyphs from the tallest, so that each row is as tall as its first glyph.
		std::vector<size_t> order(bitmaps.size());
		std::iota(order.begin(), order.end(), size_t{ 0 });
		std::ranges::stable_sort(order, std::greater<>(), [&](size_t i) { return bitmaps[i].height; });
		std::vector<std::array<int, 2>> places(bitmaps.size());
		int x = 0;
		int y = 0;
		int rowHeight = 0;
		for (const size_t i : order)
		{
			const GlyphBitmap& bitmap = bitmaps[i];
			if (bitmap.width > c_atlasWidth)
			{
				Fail(std::format("A glyph is {} pixels wide, more than the {} of the atlas.", bitmap.width, c_atlasWidth));
			}
			if (x + bitmap.width > c_atlasWidth)
			{
				x = 0;
				y += rowHeight;
				rowHeight = 0;
			}
			places[i] = { x, y };
			x += bitmap.width;
			rowHeight = std::max(rowHeight, bitmap.height);
		}
		const int atlasHeight = std::max(1, y + rowHeight);
		if (atlasHeight > static_cast<int>(Fonts::c_maxAtlasSize))
		{
			Fail(std::format("The atlas would be {} texels high, more than {}.", atlasHeight, Fonts::c_maxAtlasSize));
		}

		Fonts::FontData result = {};
		result.emPixels = c_emPixels;
		result.ascent = static_cast<float>(ascent) * scale;
		result.descent = static_cast<float>(descent) * scale;
		result.lineHeight = static_cast<float>(ascent - descent + lineGap) * scale;
		result.edgeValue = static_cast<float>(c_edgeByte) / c_byteMax;
		result.valuePerTexel = c_valuePerPixel / c_byteMax;
		result.atlasWidth = c_atlasWidth;
		result.atlasHeight = static_cast<uint32_t>(atlasHeight);
		result.atlas.resize(size_t(c_atlasWidth) * atlasHeight);
		for (size_t i = 0; i < bitmaps.size(); i++)
		{
			const GlyphBitmap& bitmap = bitmaps[i];
			const auto [placeX, placeY] = places[i];
			for (int row = 0; row < bitmap.height; row++)
			{
				std::copy_n(bitmap.pixels.begin() + size_t(row) * bitmap.width, bitmap.width,
					result.atlas.begin() + size_t(placeY + row) * c_atlasWidth + placeX);
			}
			int advance = 0;
			int leftSideBearing = 0;
			stbtt_GetGlyphHMetrics(&font, glyphIndices[i], &advance, &leftSideBearing);
			result.glyphs.push_back({
				.codepoint = i == 0 ? Fonts::c_notdefCodepoint : static_cast<uint32_t>(codepoints[i - 1]),
				.advance = static_cast<float>(advance) * scale,
				.left = static_cast<int16_t>(bitmap.left),
				.top = static_cast<int16_t>(bitmap.top),
				.x = static_cast<uint16_t>(placeX),
				.y = static_cast<uint16_t>(placeY),
				.width = static_cast<uint16_t>(bitmap.width),
				.height = static_cast<uint16_t>(bitmap.height) });
		}

		// Kerning of ASCII pairs only, which holds the Latin text of a UI; stb_truetype finds none for the Hangul of Noto Sans KR Regular.
		for (size_t first = 0; first < codepoints.size() && codepoints[first] <= c_lastAscii; first++)
		{
			for (size_t second = 0; second < codepoints.size() && codepoints[second] <= c_lastAscii; second++)
			{
				if (codepoints[first] < c_firstAscii || codepoints[second] < c_firstAscii)
				{
					continue;
				}
				const int kerning = stbtt_GetGlyphKernAdvance(&font, glyphIndices[first + 1], glyphIndices[second + 1]);
				if (kerning != 0)
				{
					result.kerning.push_back({ static_cast<uint32_t>(codepoints[first]), static_cast<uint32_t>(codepoints[second]),
						static_cast<float>(kerning) * scale });
				}
			}
		}
		return result;
	}
}
