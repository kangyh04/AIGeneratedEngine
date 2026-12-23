// Tests the UI layer without a GPU: the code points of the engine fonts, the signed distance fields and the conversion of the
// font of the repository and of Arial of Windows, font files of trusted and untrusted data, UTF-8, text layout, screen
// rectangles, the checks of texts and buttons, how the UI module clicks buttons with the pointer of a scripted input module, and
// levels with UI components. Prints every failed check and returns 1 if there is one.

#include "TestListener.h"

#include "..\..\ThirdParty\stb_truetype\stb_truetype.h"
#include "..\FontConverter\FontConversion.h"
#include "..\Fonts\FontFile.h"
#include "..\Input\InputModule.h"
#include "..\Scene\Level.h"
#include "..\Scene\LevelFile.h"
#include "..\Scene\World.h"
#include "..\UI\Button.h"
#include "..\UI\ScreenRect.h"
#include "..\UI\Text.h"
#include "..\UI\TextLayout.h"
#include "..\UI\UIModule.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	int g_checks = 0;
	int g_failures = 0;

	void Check(bool condition, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation.c_str());
		}
	}

	// The function throws std::runtime_error with every fragment in its message.
	template <typename TFunction>
	void CheckThrowsWith(TFunction function, std::initializer_list<std::string_view> fragments, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		bool thrown = false;
		std::string message;
		try
		{
			function();
		}
		catch (const std::runtime_error& exception)
		{
			thrown = true;
			message = exception.what();
		}
		bool hasFragments = thrown;
		for (const std::string_view fragment : fragments)
		{
			hasFragments = hasFragments && message.find(fragment) != std::string::npos;
		}
		Check(hasFragments, std::format("{}: the message is \"{}\"", expectation, thrown ? message : "(nothing thrown)"), location);
	}

	bool Near(float a, float b)
	{
		constexpr float c_tolerance = 1e-4f;
		return std::abs(a - b) <= c_tolerance;
	}

	bool RectIs(const UI::Rect& rect, float x, float y, float width, float height)
	{
		return Near(rect.x, x) && Near(rect.y, y) && Near(rect.width, width) && Near(rect.height, height);
	}

	// Deletes the folder and what it holds when the test ends, also by an exception.
	struct TemporaryFolder
	{
		TemporaryFolder() : path(std::filesystem::temp_directory_path() / std::format("UITests-{}", _getpid()))
		{
			std::filesystem::create_directories(path);
		}

		~TemporaryFolder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(path, ignored);
		}

		const std::filesystem::path path;
	};

	void WriteFile(const std::filesystem::path& path, std::span<const std::byte> data)
	{
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			throw std::runtime_error("Cannot write a test file.");
		}
	}

	std::vector<std::byte> ReadFile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);
		std::vector<std::byte> data;
		char byte = 0;
		while (file.get(byte))
		{
			data.push_back(static_cast<std::byte>(byte));
		}
		if (data.empty())
		{
			throw std::runtime_error(std::format("Cannot read the test file {}.", path.string()));
		}
		return data;
	}

	// TechDemo\Assets\ of the source tree, from the test in x64\<configuration>\.
	std::filesystem::path SourceAssets()
	{
		std::wstring path(MAX_PATH, L'\0');
		const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
		path.resize(length);
		return std::filesystem::path(path).parent_path().parent_path().parent_path() / "TechDemo" / "Assets";
	}

	// A small font: em 10 pixels, its baseline 9 below the top of a line 12 high, .notdef 6 wide, ' ' 3, 'A' and 'V' 5 with -1
	// between "AV", and '가' 10, in an atlas of 16 x 16.
	Fonts::FontData MakeFont()
	{
		constexpr uint32_t c_atlasSize = 16;
		Fonts::FontData font = {};
		font.emPixels = 10;
		font.ascent = 8.0f;
		font.descent = -2.0f;
		font.lineHeight = 12.0f;
		font.edgeValue = 0.5f;
		font.valuePerTexel = 0.1f;
		font.atlasWidth = c_atlasSize;
		font.atlasHeight = c_atlasSize;
		font.glyphs = {
			{ Fonts::c_notdefCodepoint, 6.0f, 1, -5, 0, 0, 4, 4 },
			{ U' ', 3.0f, 0, 0, 0, 0, 0, 0 },
			{ U'A', 5.0f, 0, -8, 4, 0, 5, 8 },
			{ U'V', 5.0f, 0, -8, 9, 0, 5, 8 },
			{ U'가', 10.0f, 0, -9, 0, 8, 10, 8 },
		};
		font.kerning = { { U'A', U'V', -1.0f } };
		font.atlas.resize(size_t{ c_atlasSize } * c_atlasSize);
		for (size_t i = 0; i < font.atlas.size(); i++)
		{
			font.atlas[i] = static_cast<uint8_t>(i * 7);
		}
		return font;
	}

	// Byte offsets in the font file of MakeFont (Fonts\FontFile.cpp).
	constexpr size_t c_versionOffset = 4;
	constexpr size_t c_emOffset = 8;
	constexpr size_t c_ascentOffset = 12;
	constexpr size_t c_descentOffset = 16;
	constexpr size_t c_lineHeightOffset = 20;
	constexpr size_t c_edgeOffset = 24;
	constexpr size_t c_valuePerTexelOffset = 28;
	constexpr size_t c_atlasWidthOffset = 32;
	constexpr size_t c_glyphCountOffset = 40;
	constexpr size_t c_kerningCountOffset = 44;
	constexpr size_t c_glyphsOffset = 48;
	constexpr size_t c_glyphBytes = 20;
	constexpr size_t c_glyphAdvance = 4;
	constexpr size_t c_glyphX = 12;
	constexpr size_t c_glyphY = 14;
	constexpr size_t c_kerningOffset = c_glyphsOffset + 5 * c_glyphBytes;
	constexpr size_t c_kerningBytes = 12;
	constexpr size_t c_kerningSecond = 4;
	constexpr size_t c_kerningAmount = 8;

	template <typename T>
	std::vector<std::byte> Patched(std::vector<std::byte> data, size_t offset, T value)
	{
		std::memcpy(data.data() + offset, &value, sizeof(T));
		return data;
	}

	size_t GlyphOffset(size_t glyph, size_t field)
	{
		return c_glyphsOffset + glyph * c_glyphBytes + field;
	}

	void TestCodepoints()
	{
		const std::vector<char32_t> hangul = FontConverter::KsX1001Hangul();
		Check(hangul.size() == 2350, std::format("KS X 1001 has 2350 Hangul syllables, not {}", hangul.size()));
		Check(!hangul.empty() && hangul.front() == U'가' && hangul.back() == U'힝', "the Hangul of KS X 1001 go from 가 to 힝");
		Check(std::ranges::adjacent_find(hangul, std::greater_equal<>()) == hangul.end(), "the Hangul of KS X 1001 increase");
		Check(std::ranges::find(hangul, U'똠') == hangul.end() && std::ranges::find(hangul, U'뷁') == hangul.end() &&
			std::ranges::find(hangul, U'각') != hangul.end() && std::ranges::find(hangul, U'한') != hangul.end(),
			"KS X 1001 has 각 and 한 but not 똠 or 뷁");

		// FNV-1a over the code points as little-endian uint32, the same as for the euc_kr codec of Python.
		constexpr uint32_t c_offsetBasis = 0x811C9DC5;
		constexpr uint32_t c_prime = 0x01000193;
		constexpr uint32_t c_expectedHash = 0x9F781BDF;
		uint32_t hash = c_offsetBasis;
		for (const char32_t codepoint : hangul)
		{
			for (int shift = 0; shift < 32; shift += 8)
			{
				hash = (hash ^ ((static_cast<uint32_t>(codepoint) >> shift) & 0xFF)) * c_prime;
			}
		}
		Check(hash == c_expectedHash, std::format("the Hangul of KS X 1001 are those of EUC-KR (hash {:#x})", hash));

		const std::vector<char32_t> engine = FontConverter::EngineCodepoints();
		Check(engine.size() == 95 + 2350 && engine[0] == U' ' && engine[94] == U'~' && engine[95] == U'가' &&
			std::ranges::equal(std::span(engine).subspan(95), hangul), "the engine fonts have ASCII from ' ' to '~' and then the Hangul");
	}

	// The field of a square 6 pixels wide, its corners at (2, 2) and (8, 8), in a bitmap of 10 x 10 from (0, 0).
	std::vector<uint8_t> SquareField(bool reversed, float valuePerPixel)
	{
		std::vector<Math::Vector2> square = { { 2.0f, 2.0f }, { 8.0f, 2.0f }, { 8.0f, 8.0f }, { 2.0f, 8.0f } };
		if (reversed)
		{
			std::ranges::reverse(square);
		}
		const std::vector<std::vector<Math::Vector2>> contours = { square };
		return FontConverter::SignedDistanceField(contours, 0, 0, 10, 10, 128.0f, valuePerPixel);
	}

	void TestSignedDistanceField()
	{
		constexpr int c_width = 10;
		constexpr float c_valuePerPixel = 25.6f;
		const std::vector<uint8_t> field = SquareField(false, c_valuePerPixel);
		const auto at = [&](const std::vector<uint8_t>& values, int x, int y) { return values[size_t(y) * c_width + x]; };
		Check(field.size() == 100, "the field has a value for each pixel");
		Check(at(field, 5, 5) == 192 && at(field, 2, 5) == 140 && at(field, 1, 5) == 115 && at(field, 0, 5) == 89,
			std::format("values are 128 + 25.6 per pixel inside, less outside, truncated (got {} {} {} {})", at(field, 5, 5), at(field, 2, 5),
				at(field, 1, 5), at(field, 0, 5)));
		Check(at(field, 0, 0) == 73, std::format("a pixel off a corner takes its distance to the corner (got {})", at(field, 0, 0)));
		Check(SquareField(true, c_valuePerPixel) == field, "the direction of a contour does not change its field");

		const std::vector<uint8_t> steep = SquareField(false, 200.0f);
		Check(at(steep, 0, 0) == 0 && at(steep, 5, 5) == 255, "values clamp to 0 outside and 255 inside");

		// A circle of radius 3.5 around the center of pixel (5, 5), a polygon of 256 sides within 0.001 pixels of it, either way round.
		constexpr int c_circleWidth = 11;
		constexpr float c_radius = 3.5f;
		constexpr float c_circleCenter = 5.5f;
		constexpr int c_circleSides = 256;
		std::vector<Math::Vector2> circle;
		for (int i = 0; i < c_circleSides; i++)
		{
			const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(c_circleSides);
			circle.push_back({ c_circleCenter + c_radius * std::cos(angle), c_circleCenter + c_radius * std::sin(angle) });
		}
		const std::vector<uint8_t> circleField = FontConverter::SignedDistanceField(std::span(&circle, 1), 0, 0, c_circleWidth,
			c_circleWidth, 128.0f, c_valuePerPixel);
		bool circleRight = true;
		for (int y = 0; y < c_circleWidth; y++)
		{
			for (int x = 0; x < c_circleWidth; x++)
			{
				const float distance = c_radius - std::hypot(static_cast<float>(x) + 0.5f - c_circleCenter, static_cast<float>(y) + 0.5f - c_circleCenter);
				const float expected = std::clamp(128.0f + c_valuePerPixel * distance, 0.0f, 255.0f);
				const float value = circleField[size_t(y) * c_circleWidth + x];
				circleRight = circleRight && value <= expected + 0.05f && value > expected - 1.05f;
			}
		}
		Check(circleRight && circleField[size_t(5) * c_circleWidth + 5] == 217, std::format("each pixel takes its distance to a circle "
			"(center {})", circleField[size_t(5) * c_circleWidth + 5]));
		std::ranges::reverse(circle);
		Check(FontConverter::SignedDistanceField(std::span(&circle, 1), 0, 0, c_circleWidth, c_circleWidth, 128.0f, c_valuePerPixel) == circleField,
			"a circle the other way round has the same field");

		// A square with a square hole: the inner contour against the outer one, then with it.
		const std::vector<Math::Vector2> outer = { { 0.0f, 0.0f }, { 10.0f, 0.0f }, { 10.0f, 10.0f }, { 0.0f, 10.0f } };
		std::vector<Math::Vector2> inner = { { 3.0f, 3.0f }, { 7.0f, 3.0f }, { 7.0f, 7.0f }, { 3.0f, 7.0f } };
		std::vector<Math::Vector2> reversedInner = inner;
		std::ranges::reverse(reversedInner);
		const std::vector<std::vector<Math::Vector2>> hole = { outer, reversedInner };
		const std::vector<uint8_t> holeField = FontConverter::SignedDistanceField(hole, 0, 0, c_width, c_width, 128.0f, c_valuePerPixel);
		Check(at(holeField, 5, 5) == 89 && at(holeField, 1, 5) == 166, std::format("a contour against the outer one is a hole (got {} {})",
			at(holeField, 5, 5), at(holeField, 1, 5)));
		const std::vector<std::vector<Math::Vector2>> twice = { outer, inner };
		const std::vector<uint8_t> twiceField = FontConverter::SignedDistanceField(twice, 0, 0, c_width, c_width, 128.0f, c_valuePerPixel);
		Check(at(twiceField, 5, 5) == 166, std::format("an area that contours wind around twice is inside (nonzero, got {})",
			at(twiceField, 5, 5)));

		// A diamond with its top and side corners on the centers of rows 1 and 5: a corner that the row only touches is outside,
		// and one that the outline passes through is crossed once.
		const std::vector<std::vector<Math::Vector2>> diamond = { { { 5.0f, 1.5f }, { 9.0f, 5.5f }, { 5.0f, 9.5f }, { 1.0f, 5.5f } } };
		const std::vector<uint8_t> diamondField = FontConverter::SignedDistanceField(diamond, 0, 0, c_width, c_width, 128.0f, c_valuePerPixel);
		bool cornersRight = true;
		for (int x = 0; x < c_width; x++)
		{
			cornersRight = cornersRight && at(diamondField, x, 1) < 128 && (at(diamondField, x, 5) >= 128) == (x >= 1 && x <= 8);
		}
		Check(cornersRight, "rows through corners are inside only between the edges");

		// The bitmap is placed by (left, top) in the coordinates of the contours.
		const std::vector<std::vector<Math::Vector2>> square = { { { 2.0f, 2.0f }, { 8.0f, 2.0f }, { 8.0f, 8.0f }, { 2.0f, 8.0f } } };
		const std::vector<uint8_t> shifted = FontConverter::SignedDistanceField(square, 3, 3, 4, 4, 128.0f, c_valuePerPixel);
		Check(shifted[size_t(2) * 4 + 2] == 192 && shifted[0] == 166, std::format("the bitmap starts at (left, top) (got {} {})",
			shifted[size_t(2) * 4 + 2], shifted[0]));
	}

	// Counts where the values of a row cross the edge value.
	int EdgeCrossings(const Fonts::FontData& font, const Fonts::Glyph& glyph, int row)
	{
		const uint8_t edge = static_cast<uint8_t>(std::lround(font.edgeValue * 255.0f));
		int crossings = 0;
		bool inside = false;
		for (int x = 0; x < glyph.width; x++)
		{
			const bool now = font.atlas[size_t(glyph.y + row) * font.atlasWidth + glyph.x + x] >= edge;
			crossings += now != inside ? 1 : 0;
			inside = now;
		}
		return crossings + (inside ? 1 : 0);
	}

	struct FieldComparison
	{
		int pixels;
		int mismatches;
	};

	// The pixels that the rasterizer of stb_truetype covers by less than 1/16 or more than 15/16 must be outside or inside the
	// outline in the field as well: its curves stay within 0.35 pixels of the outline, which keeps their centers on the same side.
	FieldComparison CompareWithRasterizer(std::span<const std::byte> source, const Fonts::FontData& font, std::u32string_view codepoints)
	{
		constexpr int c_clearlyOutside = 16;
		constexpr int c_clearlyInside = 255 - 16;
		const unsigned char* const data = reinterpret_cast<const unsigned char*>(source.data());
		stbtt_fontinfo info = {};
		if (!stbtt_InitFont(&info, data, stbtt_GetFontOffsetForIndex(data, 0)))
		{
			throw std::runtime_error("stb_truetype cannot read the test font.");
		}
		const float scale = stbtt_ScaleForMappingEmToPixels(&info, static_cast<float>(font.emPixels));
		const uint8_t edge = static_cast<uint8_t>(std::lround(font.edgeValue * 255.0f));
		FieldComparison comparison = { 0, 0 };
		for (size_t i = 0; i < codepoints.size(); i++)
		{
			const Fonts::Glyph& glyph = font.glyphs[i + 1];
			int width = 0;
			int height = 0;
			int left = 0;
			int top = 0;
			unsigned char* const bitmap = stbtt_GetCodepointBitmap(&info, scale, scale, static_cast<int>(codepoints[i]), &width, &height, &left, &top);
			for (int y = 0; y < height; y++)
			{
				for (int x = 0; x < width; x++)
				{
					const int coverage = bitmap[size_t(y) * width + x];
					if (coverage > c_clearlyOutside && coverage < c_clearlyInside)
					{
						continue;
					}
					const size_t fieldX = size_t(glyph.x) + x + left - glyph.left;
					const size_t fieldY = size_t(glyph.y) + y + top - glyph.top;
					const bool inside = font.atlas[fieldY * font.atlasWidth + fieldX] >= edge;
					comparison.pixels++;
					comparison.mismatches += inside != (coverage >= c_clearlyInside) ? 1 : 0;
				}
			}
			stbtt_FreeBitmap(bitmap, nullptr);
		}
		return comparison;
	}

	void TestConvertFont()
	{
		const std::filesystem::path path = SourceAssets() / "Fonts" / "NotoSansKR-Regular.otf";
		if (!std::filesystem::exists(path))
		{
			Check(false, std::format("the font is at {}", path.string()));
			return;
		}
		const std::vector<std::byte> source = ReadFile(path);
		const std::u32string codepoints = U" ATVo가힝";
		const Fonts::FontData font = FontConverter::ConvertFont(source, codepoints);

		Check(font.glyphs.size() == codepoints.size() + 1 && font.glyphs[0].codepoint == Fonts::c_notdefCodepoint,
			"the font has .notdef and then the glyphs of the code points");
		bool sameCodepoints = font.glyphs.size() == codepoints.size() + 1;
		for (size_t i = 0; sameCodepoints && i < codepoints.size(); i++)
		{
			sameCodepoints = font.glyphs[i + 1].codepoint == codepoints[i];
		}
		Check(sameCodepoints, "the glyphs are in the order of the code points");
		Check(font.emPixels == 48 && font.edgeValue == 128.0f / 255.0f && font.valuePerTexel == 25.6f / 255.0f,
			"the field has 48 pixels per em and the edge at 128 of 255");
		Check(font.ascent > 0.0f && font.descent < 0.0f && font.lineHeight >= font.ascent - font.descent,
			std::format("the metrics are those of a font (ascent {}, descent {}, line height {})", font.ascent, font.descent, font.lineHeight));
		const Fonts::Glyph& space = font.glyphs[1];
		Check(space.width == 0 && space.height == 0 && space.advance > 0.0f, "a space has an advance and no rectangle");

		// 'o' is a ring of cubic curves in the CFF outlines: its middle row crosses the outline four times.
		const Fonts::Glyph& o = font.glyphs[5];
		Check(o.codepoint == U'o' && o.height > 0 && EdgeCrossings(font, o, o.height / 2) == 4, "the middle row of 'o' crosses its outline four times");
		// 'O' and 'ㅇ' have holes: the middle row crosses the outline four times, and the middle of the glyph is outside.
		const std::u32string holed = U"Oㅇ";
		const Fonts::FontData holes = FontConverter::ConvertFont(source, holed);
		for (const Fonts::Glyph& glyph : std::span(holes.glyphs).subspan(1))
		{
			const int middle = glyph.height / 2;
			const uint8_t value = holes.atlas[size_t(glyph.y + middle) * holes.atlasWidth + glyph.x + glyph.width / 2];
			Check(EdgeCrossings(holes, glyph, middle) == 4 && value < 128, std::format("U+{:04X} has a hole (crossings {}, middle {})",
				static_cast<uint32_t>(glyph.codepoint), EdgeCrossings(holes, glyph, middle), value));
		}
		const FieldComparison holeComparison = CompareWithRasterizer(source, holes, holed);
		Check(holeComparison.mismatches == 0, std::format("the outlines of the holes are those that stb_truetype rasterizes ({} of {} "
			"pixels differ)", holeComparison.mismatches, holeComparison.pixels));
		const Fonts::Glyph& ga = font.glyphs[6];
		Check(ga.width > 0 && ga.height > 0 && ga.advance > space.advance, "가 has a field and is wider than a space");
		const FieldComparison comparison = CompareWithRasterizer(source, font, codepoints);
		Check(comparison.pixels > 1000 && comparison.mismatches == 0, std::format("the outlines of the fields are those that stb_truetype "
			"rasterizes ({} of {} pixels differ)", comparison.mismatches, comparison.pixels));

		Check(!font.kerning.empty() && std::ranges::all_of(font.kerning, [](const Fonts::KerningPair& pair)
		{
			return pair.first >= U' ' && pair.first <= U'~' && pair.second >= U' ' && pair.second <= U'~' && pair.amount != 0.0f;
		}), "kerning is of ASCII pairs only, without pairs of 0");
		const auto amount = [&](char32_t first, char32_t second)
		{
			const auto found = std::ranges::find_if(font.kerning, [&](const Fonts::KerningPair& pair) { return pair.first == first && pair.second == second; });
			return found != font.kerning.end() ? found->amount : 0.0f;
		};
		Check(amount(U'A', U'V') < 0.0f && amount(U'T', U'o') < 0.0f, "\"AV\" and \"To\" are kerned closer");

		const std::vector<std::byte> saved = Fonts::SaveFont(font);
		Check(Fonts::SaveFont(Fonts::LoadFont(saved)) == saved, "a converted font saves and loads the same");
		Check(Fonts::SaveFont(FontConverter::ConvertFont(source, codepoints)) == saved, "the conversion gives the same bytes each time");

		CheckThrowsWith([&] { FontConverter::ConvertFont(source, std::u32string_view(U"BA")); }, { "U+0041", "does not follow U+0042" },
			"code points must increase");
		CheckThrowsWith([&] { FontConverter::ConvertFont(source, std::u32string_view(U"A\U0010FFFD")); }, { "no glyph for U+10FFFD" },
			"a code point needs a glyph");
		const std::vector<std::byte> zeros(64);
		CheckThrowsWith([&] { FontConverter::ConvertFont(zeros, std::u32string_view(U"A")); }, { "cannot read the font" },
			"data that is no font is rejected");
	}

	// The font of the repository has CFF outlines, of cubic curves; Arial, which Windows has, has TrueType outlines, of quadratic ones.
	void TestConvertTrueType()
	{
		std::wstring windows(MAX_PATH, L'\0');
		windows.resize(GetWindowsDirectoryW(windows.data(), static_cast<UINT>(windows.size())));
		const std::filesystem::path path = std::filesystem::path(windows) / "Fonts" / "arial.ttf";
		if (!std::filesystem::exists(path))
		{
			Check(false, std::format("Arial is at {}", path.string()));
			return;
		}
		const std::vector<std::byte> source = ReadFile(path);
		const std::u32string codepoints = U"@AOo";
		const Fonts::FontData font = FontConverter::ConvertFont(source, codepoints);
		const FieldComparison comparison = CompareWithRasterizer(source, font, codepoints);
		Check(comparison.pixels > 1000 && comparison.mismatches == 0, std::format("the outlines of TrueType fields are those that "
			"stb_truetype rasterizes ({} of {} pixels differ)", comparison.mismatches, comparison.pixels));
	}

	void TestFontFile()
	{
		const Fonts::FontData font = MakeFont();
		const std::vector<std::byte> saved = Fonts::SaveFont(font);
		Check(saved.size() == c_kerningOffset + c_kerningBytes + font.atlas.size(), std::format("the file has {} bytes", saved.size()));
		const Fonts::FontData loaded = Fonts::LoadFont(saved);
		Check(loaded.emPixels == 10 && loaded.ascent == 8.0f && loaded.descent == -2.0f && loaded.lineHeight == 12.0f &&
			loaded.edgeValue == 0.5f && loaded.valuePerTexel == 0.1f && loaded.atlasWidth == 16 && loaded.atlasHeight == 16 &&
			loaded.atlas == font.atlas, "the values of a font load");
		Check(loaded.glyphs.size() == 5 && loaded.glyphs[4].codepoint == U'가' && loaded.glyphs[4].top == -9 && loaded.glyphs[4].y == 8 &&
			loaded.glyphs[3].x == 9 && loaded.glyphs[0].left == 1 && loaded.kerning.size() == 1 && loaded.kerning[0].amount == -1.0f,
			"the glyphs and the kerning of a font load");
		Check(Fonts::SaveFont(loaded) == saved, "a font saves and loads the same");

		bool everyCutFails = true;
		for (size_t size = 0; size < saved.size(); size++)
		{
			try
			{
				Fonts::LoadFont(std::span(saved).first(size));
				everyCutFails = false;
			}
			catch (const std::runtime_error&)
			{
			}
		}
		Check(everyCutFails, "a font cut short at any byte is rejected");
		std::vector<std::byte> longer = saved;
		longer.push_back(std::byte{ 0 });
		CheckThrowsWith([&] { Fonts::LoadFont(longer); }, { "Font data", "bytes instead of the" }, "a byte after the atlas is rejected");

		const auto rejects = [&](const std::vector<std::byte>& data, std::string_view fragment, const std::string& expectation,
			const std::source_location& location = std::source_location::current())
		{
			CheckThrowsWith([&] { Fonts::LoadFont(data); }, { "Font data: ", fragment }, expectation, location);
		};
		rejects(Patched(saved, 0, 'X'), "not a font file", "the magic is checked");
		rejects(Patched(saved, c_versionOffset, uint32_t{ 2 }), "version is 2", "the version is checked");
		rejects(Patched(saved, c_emOffset, uint32_t{ 0 }), "the em is 0", "an em of 0 pixels is rejected");
		rejects(Patched(saved, c_emOffset, Fonts::c_maxEmPixels + 1), "the em is 257", "an em above the limit is rejected");
		rejects(Patched(saved, c_atlasWidthOffset, uint32_t{ 0 }), "the atlas is 0 x 16", "an empty atlas is rejected");
		rejects(Patched(saved, c_atlasWidthOffset, Fonts::c_maxAtlasSize + 1), "the atlas is 4097", "an atlas above the limit is rejected");
		rejects(Patched(saved, c_glyphCountOffset, uint32_t{ 0 }), "0 glyphs", "a font without glyphs is rejected");
		rejects(Patched(saved, c_glyphCountOffset, Fonts::c_maxGlyphs + 1), "65537 glyphs", "glyphs above the limit are rejected before reading");
		rejects(Patched(saved, c_kerningCountOffset, Fonts::c_maxKerningPairs + 1), "65537 kerning pairs", "kerning above the limit is rejected");
		rejects(Patched(saved, c_glyphCountOffset, uint32_t{ 4 }), "bytes instead of the", "counts that do not match the size are rejected");
		rejects(Patched(saved, c_ascentOffset, std::numeric_limits<float>::quiet_NaN()), "the ascent nan", "a NaN ascent is rejected");
		rejects(Patched(saved, c_ascentOffset, -1.0f), "the ascent -1", "an ascent below 0 is rejected");
		rejects(Patched(saved, c_descentOffset, 1.0f), "the descent 1", "a descent above 0 is rejected");
		rejects(Patched(saved, c_lineHeightOffset, 0.0f), "the line height 0", "a line height of 0 is rejected");
		rejects(Patched(saved, c_lineHeightOffset, 81.0f), "the line height 81", "a line height above 8 em is rejected");
		rejects(Patched(saved, c_edgeOffset, 1.0f), "the edge value 1", "an edge value of 1 is rejected");
		rejects(Patched(saved, c_edgeOffset, 0.0f), "the edge value 0", "an edge value of 0 is rejected");
		rejects(Patched(saved, c_valuePerTexelOffset, 0.0f), "the value per texel 0", "a value per texel of 0 is rejected");
		rejects(Patched(saved, c_valuePerTexelOffset, 1.5f), "the value per texel 1.5", "a value per texel above 1 is rejected");
		rejects(Patched(saved, GlyphOffset(0, 0), uint32_t{ U'!' }), "instead of that of .notdef", "the first glyph must be .notdef");
		rejects(Patched(saved, GlyphOffset(1, 0), uint32_t{ 0xD800 }), "not a Unicode scalar value", "a surrogate is rejected");
		rejects(Patched(saved, GlyphOffset(1, 0), uint32_t{ 0x110000 }), "not a Unicode scalar value", "a value above U+10FFFF is rejected");
		rejects(Patched(saved, GlyphOffset(2, 0), uint32_t{ U' ' }), "does not follow U+0020", "a repeated code point is rejected");
		rejects(Patched(saved, GlyphOffset(3, 0), uint32_t{ U'@' }), "does not follow U+0041", "code points out of order are rejected");
		rejects(Patched(saved, GlyphOffset(2, c_glyphAdvance), -1.0f), "the advance -1", "a negative advance is rejected");
		rejects(Patched(saved, GlyphOffset(2, c_glyphAdvance), std::numeric_limits<float>::infinity()), "the advance inf",
			"an infinite advance is rejected");
		rejects(Patched(saved, GlyphOffset(2, c_glyphX), uint16_t{ 12 }), "outside the atlas", "a rectangle past the right of the atlas is rejected");
		rejects(Patched(saved, GlyphOffset(2, c_glyphY), uint16_t{ 9 }), "outside the atlas", "a rectangle past the bottom of the atlas is rejected");
		rejects(Patched(saved, c_kerningOffset, uint32_t{ U'B' }), "0x42, which has no glyph", "kerning of a code point without a glyph is rejected");
		rejects(Patched(saved, c_kerningOffset + c_kerningSecond, Fonts::c_notdefCodepoint), "which has no glyph", "kerning of .notdef is rejected");
		rejects(Patched(saved, c_kerningOffset + c_kerningAmount, std::numeric_limits<float>::quiet_NaN()), "the amount nan",
			"a NaN kerning amount is rejected");

		Fonts::FontData twoPairs = MakeFont();
		twoPairs.kerning.push_back({ U'V', U'A', -0.5f });
		const std::vector<std::byte> twoSaved = Fonts::SaveFont(twoPairs);
		const size_t secondPair = c_kerningOffset + c_kerningBytes;
		rejects(Patched(Patched(twoSaved, secondPair, uint32_t{ U'A' }), secondPair + c_kerningSecond, uint32_t{ U'V' }), "kerning pair 1 repeats",
			"a repeated kerning pair is rejected");

		Fonts::FontData wrongAtlas = MakeFont();
		wrongAtlas.atlas.pop_back();
		CheckThrowsWith([&] { Fonts::SaveFont(wrongAtlas); }, { "Font to save: ", "255 texels instead of 16 x 16" }, "saving checks the atlas size");
		Fonts::FontData unordered = MakeFont();
		std::swap(unordered.glyphs[2], unordered.glyphs[3]);
		CheckThrowsWith([&] { Fonts::SaveFont(unordered); }, { "Font to save: ", "does not follow" }, "saving checks the values");

		TemporaryFolder folder;
		const std::filesystem::path file = folder.path / "Small.font";
		WriteFile(file, saved);
		Check(Fonts::SaveFont(Fonts::LoadFontFile(file)) == saved, "a font file loads");
		const std::filesystem::path missing = folder.path / "Missing.font";
		CheckThrowsWith([&] { Fonts::LoadFontFile(missing); }, { "Font file ", "Missing.font: cannot read it" }, "a missing file is named");
		const std::filesystem::path cut = folder.path / "Cut.font";
		WriteFile(cut, std::span(saved).first(saved.size() - 1));
		CheckThrowsWith([&] { Fonts::LoadFontFile(cut); }, { "Cut.font: it has" }, "errors name the file");
	}

	void TestUtf8()
	{
		Check(UI::DecodeUtf8("") == std::u32string(), "empty text has no code points");
		Check(UI::DecodeUtf8("Az~") == U"Az~", "ASCII decodes");
		Check(UI::DecodeUtf8("\xC2\x80\xDF\xBF\xE0\xA0\x80\xEA\xB0\x80\xED\x9F\xBF\xEE\x80\x80\xEF\xBF\xBF\xF0\x90\x80\x80\xF4\x8F\xBF\xBF") ==
			U"\u0080\u07FF\u0800\uAC00\uD7FF\uE000\uFFFF\U00010000\U0010FFFF", "two, three and four bytes decode at the ends of their ranges");
		const char* const invalid[] = {
			"\x80",				// A continuation byte without a lead.
			"\xBF",
			"\xF8\x88\x80\x80\x80",	// Five bytes.
			"\xFF",
			"\xEA\xB0",			// Cut short.
			"A\xF0\x90\x80",
			"\xEA\x41\x80",		// Not a continuation.
			"\xC0\xAF",			// Overlong.
			"\xC1\xBF",
			"\xE0\x9F\xBF",
			"\xF0\x8F\xBF\xBF",
			"\xED\xA0\x80",		// Surrogates.
			"\xED\xBF\xBF",
			"\xF4\x90\x80\x80",	// Above U+10FFFF.
		};
		for (const char* const text : invalid)
		{
			Check(!UI::DecodeUtf8(text).has_value(), std::format("{} bytes that are not UTF-8 are rejected", std::strlen(text)));
		}
		Check(UI::DecodeUtf8(std::string_view("A\0B", 3)) == std::u32string(U"A\0B", 3), "a null byte is a code point");
	}

	std::vector<UI::GlyphQuad> Layout(const Fonts::FontData& font, std::u32string_view text, float size, const UI::Rect& rect,
		const Math::Vector2& alignment, bool wrap)
	{
		std::vector<UI::GlyphQuad> quads;
		UI::LayoutText(font, text, size, rect, alignment, wrap, quads);
		return quads;
	}

	void TestLayout()
	{
		const Fonts::FontData font = MakeFont();
		const UI::Rect point = { 100.0f, 50.0f, 0.0f, 0.0f };
		const Math::Vector2 topLeft = { 0.0f, 0.0f };

		std::vector<UI::GlyphQuad> quads = Layout(font, U"AV", 10.0f, point, topLeft, false);
		Check(quads.size() == 2 && quads[0].glyph == &font.glyphs[2] && quads[1].glyph == &font.glyphs[3], "each glyph with an outline has a quad");
		Check(quads.size() == 2 && RectIs(quads[0].rect, 100.0f, 51.0f, 5.0f, 8.0f) && RectIs(quads[1].rect, 104.0f, 51.0f, 5.0f, 8.0f),
			"glyphs sit on the baseline, kerned by the font");
		quads = Layout(font, U"AV", 20.0f, point, topLeft, false);
		Check(quads.size() == 2 && RectIs(quads[0].rect, 100.0f, 52.0f, 10.0f, 16.0f) && RectIs(quads[1].rect, 108.0f, 52.0f, 10.0f, 16.0f),
			"the size scales from the em of the font");
		quads = Layout(font, U"VA", 10.0f, point, topLeft, false);
		Check(quads.size() == 2 && Near(quads[1].rect.x, 105.0f), "kerning is of ordered pairs");
		quads = Layout(font, U"BA", 10.0f, point, topLeft, false);
		Check(quads.size() == 2 && quads[0].glyph == &font.glyphs[0] && RectIs(quads[0].rect, 101.0f, 54.0f, 4.0f, 4.0f) &&
			Near(quads[1].rect.x, 106.0f), "a code point that the font lacks takes .notdef");
		quads = Layout(font, U"A A가", 10.0f, point, topLeft, false);
		Check(quads.size() == 3 && Near(quads[1].rect.x, 108.0f) && RectIs(quads[2].rect, 113.0f, 50.0f, 10.0f, 8.0f),
			"a space advances without a quad");
		Check(Layout(font, U"", 10.0f, point, topLeft, false).empty() && Layout(font, U"  \n ", 10.0f, point, topLeft, true).empty(),
			"text without outlines has no quads");

		const UI::Rect box = { 0.0f, 0.0f, 100.0f, 40.0f };
		quads = Layout(font, U"AV", 10.0f, box, { 1.0f, 1.0f }, false);
		Check(quads.size() == 2 && RectIs(quads[0].rect, 91.0f, 29.0f, 5.0f, 8.0f), "alignment (1, 1) puts the text at the bottom right");
		quads = Layout(font, U"AV", 10.0f, box, { 0.5f, 0.5f }, false);
		Check(quads.size() == 2 && RectIs(quads[0].rect, 45.5f, 15.0f, 5.0f, 8.0f), "alignment (0.5, 0.5) centers the text");
		quads = Layout(font, U"AV\nA", 10.0f, box, { 1.0f, 1.0f }, false);
		Check(quads.size() == 3 && RectIs(quads[0].rect, 91.0f, 17.0f, 5.0f, 8.0f) && RectIs(quads[2].rect, 95.0f, 29.0f, 5.0f, 8.0f),
			"'\\n' starts a line, and each line is aligned by itself");
		quads = Layout(font, U"A\n\nA", 10.0f, point, topLeft, false);
		Check(quads.size() == 2 && Near(quads[1].rect.y, 75.0f), "an empty line takes its height");

		const UI::Rect narrow = { 0.0f, 0.0f, 12.0f, 0.0f };
		quads = Layout(font, U"AV AV", 10.0f, narrow, topLeft, true);
		Check(quads.size() == 4 && RectIs(quads[2].rect, 0.0f, 13.0f, 5.0f, 8.0f) && Near(quads[3].rect.x, 4.0f),
			"wrapping breaks before the word that would pass the width");
		quads = Layout(font, U"AV   AV", 10.0f, narrow, { 1.0f, 0.0f }, true);
		Check(quads.size() == 4 && Near(quads[0].rect.x, 3.0f) && Near(quads[2].rect.x, 3.0f) && Near(quads[2].rect.y, 13.0f),
			"the spaces at a break are dropped");
		quads = Layout(font, U"AV AV", 10.0f, narrow, topLeft, false);
		Check(quads.size() == 4 && Near(quads[2].rect.y, 1.0f), "without wrap the line passes the width");
		quads = Layout(font, U"AV A", 10.0f, { 0.0f, 0.0f, 9.0f, 0.0f }, topLeft, true);
		Check(quads.size() == 3 && Near(quads[1].rect.y, 1.0f) && Near(quads[2].rect.y, 13.0f), "a line fills the width exactly");
		quads = Layout(font, U"AAAAA", 10.0f, narrow, topLeft, true);
		Check(quads.size() == 5 && Near(quads[1].rect.y, 1.0f) && Near(quads[2].rect.y, 13.0f) && Near(quads[2].rect.x, 0.0f) &&
			Near(quads[4].rect.y, 25.0f), "a word wider than the rectangle breaks between code points");
		quads = Layout(font, U"  AAA", 10.0f, narrow, topLeft, true);
		Check(quads.size() == 3 && RectIs(quads[0].rect, 6.0f, 1.0f, 5.0f, 8.0f) && RectIs(quads[1].rect, 0.0f, 13.0f, 5.0f, 8.0f),
			"spaces that start a paragraph stay with it");
		quads = Layout(font, U"AV AAAAA", 10.0f, narrow, topLeft, true);
		Check(quads.size() == 7 && Near(quads[2].rect.y, 13.0f) && Near(quads[4].rect.y, 25.0f) && Near(quads[6].rect.y, 37.0f),
			"a long word after a break breaks again");
		quads = Layout(font, U"AV", 10.0f, { 0.0f, 0.0f, 1.0f, 0.0f }, topLeft, true);
		Check(quads.size() == 2 && RectIs(quads[1].rect, 0.0f, 13.0f, 5.0f, 8.0f), "each line keeps a code point, unkerned across the break");
		quads = Layout(font, U"AV AV", 20.0f, { 0.0f, 0.0f, 24.0f, 0.0f }, topLeft, true);
		Check(quads.size() == 4 && Near(quads[2].rect.y, 26.0f), "the width is measured at the size");
	}

	void TestScreenRect()
	{
		Scene::World world;
		Scene::Level& level = world.AddLevel();
		UI::ScreenRect* const rect = level.CreateGameObject("Panel")->AddComponent<UI::ScreenRect>();
		Check(RectIs(rect->GetRect(800, 600), 0.0f, 0.0f, 0.0f, 0.0f), "the default rectangle is empty at the top left");
		rect->anchor = { 1.0f, 1.0f };
		rect->pivot = { 1.0f, 1.0f };
		rect->position = { -10.0f, -20.0f };
		rect->size = { 200.0f, 50.0f };
		Check(RectIs(rect->GetRect(800, 600), 590.0f, 530.0f, 200.0f, 50.0f), "the bottom right corner is at the bottom right anchor");
		Check(RectIs(rect->GetRect(1024, 768), 814.0f, 698.0f, 200.0f, 50.0f), "it keeps its distance to the anchor in a larger window");
		rect->anchor = { 0.5f, 0.0f };
		rect->pivot = { 0.5f, 0.0f };
		rect->position = { 0.0f, 10.0f };
		Check(RectIs(rect->GetRect(800, 600), 300.0f, 10.0f, 200.0f, 50.0f), "a top center anchor centers the rectangle");
		rect->pivot = { 0.0f, 0.5f };
		Check(RectIs(rect->GetRect(801, 600), 400.5f, -15.0f, 200.0f, 50.0f), "the pivot is a point of the rectangle");

		const auto rejects = [&](auto change, std::string_view fragment, const std::string& expectation,
			const std::source_location& location = std::source_location::current())
		{
			const Math::Vector2 anchor = rect->anchor;
			const Math::Vector2 pivot = rect->pivot;
			const Math::Vector2 position = rect->position;
			const Math::Vector2 size = rect->size;
			change(*rect);
			CheckThrowsWith([&] { rect->GetRect(800, 600); }, { "The ScreenRect of the game object \"Panel\": ", fragment }, expectation, location);
			rect->anchor = anchor;
			rect->pivot = pivot;
			rect->position = position;
			rect->size = size;
		};
		rejects([](UI::ScreenRect& r) { r.anchor.x = 1.5f; }, "the anchor (1.5, 0)", "an anchor above 1 is rejected");
		rejects([](UI::ScreenRect& r) { r.pivot.y = -0.1f; }, "the pivot (0, -0.1)", "a pivot below 0 is rejected");
		rejects([](UI::ScreenRect& r) { r.pivot.x = std::numeric_limits<float>::quiet_NaN(); }, "the pivot (nan", "a NaN pivot is rejected");
		rejects([](UI::ScreenRect& r) { r.position.y = std::numeric_limits<float>::infinity(); }, "the position (0, inf)",
			"an infinite position is rejected");
		rejects([](UI::ScreenRect& r) { r.size.x = -1.0f; }, "the size (-1, 50)", "a negative size is rejected");
		rejects([](UI::ScreenRect& r) { r.size.y = std::numeric_limits<float>::infinity(); }, "the size (200, inf)", "an infinite size is rejected");
	}

	void TestCheckText()
	{
		Scene::World world;
		Scene::Level& level = world.AddLevel();
		Scene::GameObject* const label = level.CreateGameObject("Label");
		UI::Text* const text = label->AddComponent<UI::Text>();
		text->font = "Fonts/NotoSansKR-Regular.font";
		text->text = "가 A";
		CheckThrowsWith([&] { UI::CheckText(*text, 800, 600); }, { "The Text of the game object \"Label\": the game object has no ScreenRect." },
			"a text needs a ScreenRect");

		UI::ScreenRect* const rect = label->AddComponent<UI::ScreenRect>();
		rect->anchor = { 1.0f, 1.0f };
		rect->size = { 100.0f, 20.0f };
		rect->order = 4;
		const UI::CheckedText checked = UI::CheckText(*text, 800, 600);
		Check(RectIs(checked.rect, 800.0f, 600.0f, 100.0f, 20.0f) && checked.order == 4 && checked.codepoints == U"가 A",
			"a checked text has the rectangle and the order of its ScreenRect and its code points");
		rect->size.x = -1.0f;
		CheckThrowsWith([&] { UI::CheckText(*text, 800, 600); }, { "The ScreenRect of the game object \"Label\"" }, "the ScreenRect is checked");
		rect->size.x = 100.0f;

		const auto rejects = [&](auto change, std::string_view fragment, const std::string& expectation,
			const std::source_location& location = std::source_location::current())
		{
			const std::string font = text->font;
			const std::string string = text->text;
			const float size = text->size;
			const Math::Vector4 color = text->color;
			const Math::Vector2 alignment = text->alignment;
			change(*text);
			CheckThrowsWith([&] { UI::CheckText(*text, 800, 600); }, { "The Text of the game object \"Label\": ", fragment }, expectation, location);
			text->font = font;
			text->text = string;
			text->size = size;
			text->color = color;
			text->alignment = alignment;
		};
		rejects([](UI::Text& t) { t.font = "Fonts/../NotoSansKR-Regular.font"; }, "the font path \"Fonts/../NotoSansKR-Regular.font\"",
			"a font path that leaves the root is rejected");
		rejects([](UI::Text& t) { t.font = "C:/Fonts/A.font"; }, "the font path", "an absolute font path is rejected");
		rejects([](UI::Text& t) { t.size = 0.0f; }, "the size 0", "a size of 0 is rejected");
		rejects([](UI::Text& t) { t.size = std::numeric_limits<float>::infinity(); }, "the size inf", "an infinite size is rejected");
		rejects([](UI::Text& t) { t.size = std::numeric_limits<float>::quiet_NaN(); }, "the size nan", "a NaN size is rejected");
		rejects([](UI::Text& t) { t.color.x = 1.5f; }, "the color (1.5, 1, 1, 1)", "a color above 1 is rejected");
		rejects([](UI::Text& t) { t.color.w = -0.5f; }, "the color (1, 1, 1, -0.5)", "an alpha below 0 is rejected");
		rejects([](UI::Text& t) { t.color.z = std::numeric_limits<float>::quiet_NaN(); }, "the color (1, 1, nan, 1)", "a NaN color is rejected");
		rejects([](UI::Text& t) { t.alignment.y = 2.0f; }, "the alignment (0, 2)", "an alignment above 1 is rejected");
		rejects([](UI::Text& t) { t.text = "A\xEA\xB0"; }, "the text is not UTF-8", "text that is not UTF-8 is rejected");
	}

	void TestCheckButton()
	{
		Scene::World world;
		Scene::Level& level = world.AddLevel();
		Scene::GameObject* const gameObject = level.CreateGameObject("Play");
		UI::Button* const button = gameObject->AddComponent<UI::Button>();
		CheckThrowsWith([&] { UI::CheckButton(*button, 800, 600); }, { "The Button of the game object \"Play\": the game object has no ScreenRect." },
			"a button needs a ScreenRect");

		UI::ScreenRect* const rect = gameObject->AddComponent<UI::ScreenRect>();
		rect->anchor = { 1.0f, 0.0f };
		rect->pivot = { 1.0f, 0.0f };
		rect->size = { 100.0f, 40.0f };
		rect->order = -2;
		const UI::CheckedButton checked = UI::CheckButton(*button, 800, 600);
		Check(RectIs(checked.rect, 700.0f, 0.0f, 100.0f, 40.0f) && checked.order == -2,
			"a checked button has the rectangle and the order of its ScreenRect");
		button->sheet = "Sprites/Hud.json";
		button->frame = "panel";
		Check(RectIs(UI::CheckButton(*button, 800, 600).rect, 700.0f, 0.0f, 100.0f, 40.0f), "a button with a sheet and a frame passes");
		rect->pivot.x = 2.0f;
		CheckThrowsWith([&] { UI::CheckButton(*button, 800, 600); }, { "The ScreenRect of the game object \"Play\"" }, "the ScreenRect is checked");
		rect->pivot.x = 1.0f;

		const auto rejects = [&](auto change, std::string_view fragment, const std::string& expectation,
			const std::source_location& location = std::source_location::current())
		{
			const Math::Vector4 normal = button->normalColor;
			const Math::Vector4 hover = button->hoverColor;
			const Math::Vector4 pressed = button->pressedColor;
			const std::string sheet = button->sheet;
			const std::string frame = button->frame;
			change(*button);
			CheckThrowsWith([&] { UI::CheckButton(*button, 800, 600); }, { "The Button of the game object \"Play\": ", fragment }, expectation,
				location);
			button->normalColor = normal;
			button->hoverColor = hover;
			button->pressedColor = pressed;
			button->sheet = sheet;
			button->frame = frame;
		};
		rejects([](UI::Button& b) { b.normalColor.x = 1.5f; }, "the normalColor (1.5, 0.2, 0.2, 1)", "a normal color above 1 is rejected");
		rejects([](UI::Button& b) { b.hoverColor.w = -0.5f; }, "the hoverColor (0.4, 0.4, 0.4, -0.5)", "a hover alpha below 0 is rejected");
		rejects([](UI::Button& b) { b.pressedColor.y = std::numeric_limits<float>::quiet_NaN(); }, "the pressedColor (0.1, nan, 0.1, 1)",
			"a NaN pressed color is rejected");
		rejects([](UI::Button& b) { b.sheet = "Sprites/../Hud.json"; }, "the sheet path \"Sprites/../Hud.json\"",
			"a sheet path that leaves the root is rejected");
		rejects([](UI::Button& b) { b.sheet.clear(); }, "the frame \"panel\" has no sheet", "a frame without a sheet is rejected");

		button->sheet.clear();
		button->frame.clear();
		Check(&button->GetColor() == &button->normalColor && button->GetState() == UI::ButtonState::Normal,
			"a button that the UI module has not seen is normal and has the normal color");
	}

	constexpr uint32_t c_windowWidth = 800;
	constexpr uint32_t c_windowHeight = 600;
	constexpr float c_frameSeconds = 1.0f / 60.0f;

	// An input module whose pointer the test sets for each frame.
	class ScriptedInput final : public Input::InputModule
	{
	public:
		Input::CameraControls GetCameraControls(float) override { return {}; }
		bool WasKeyPressed(int) const override { return false; }
		std::optional<Input::Pointer> GetPointer() const override { return pointer; }
		void SetCursorLocked(bool) override {}
		bool IsCursorLocked() const override { return false; }

		std::optional<Input::Pointer> pointer;
	};

	std::optional<Input::Pointer> PointerAt(float x, float y, bool down, bool pressed, bool released)
	{
		return Input::Pointer{ { x, y }, c_windowWidth, c_windowHeight, down, pressed, released };
	}

	// The left button over a frame: up, going down, held, going up, both within the frame, and up then down again.
	std::optional<Input::Pointer> Hover(float x, float y) { return PointerAt(x, y, false, false, false); }
	std::optional<Input::Pointer> Press(float x, float y) { return PointerAt(x, y, true, true, false); }
	std::optional<Input::Pointer> Hold(float x, float y) { return PointerAt(x, y, true, false, false); }
	std::optional<Input::Pointer> Release(float x, float y) { return PointerAt(x, y, false, false, true); }
	std::optional<Input::Pointer> QuickClick(float x, float y) { return PointerAt(x, y, false, true, true); }
	std::optional<Input::Pointer> ReleaseAndPress(float x, float y) { return PointerAt(x, y, true, true, true); }

	// A world with the scripted input module, the UI module and a level, and buttons in it that log their clicks.
	class UIWorld
	{
	public:
		UIWorld()
		{
			auto input = std::make_unique<ScriptedInput>();
			m_input = input.get();
			m_world.AddModule(std::move(input));
			m_world.AddModule(UI::CreateUIModule(m_world));
			Testing::g_clicks.clear();
		}

		Scene::Level& GetLevel() { return m_level; }

		// A button with its top left corner at (x, y) and a ClickLog. It starts with the next frame.
		UI::Button& AddButton(const char* name, float x, float y, float width, float height, int32_t order)
		{
			Scene::GameObject* const gameObject = m_level.CreateGameObject(name);
			UI::ScreenRect* const rect = gameObject->AddComponent<UI::ScreenRect>();
			rect->position = { x, y };
			rect->size = { width, height };
			rect->order = order;
			UI::Button* const button = gameObject->AddComponent<UI::Button>();
			gameObject->AddComponent<Testing::ClickLog>();
			return *button;
		}

		void Frame(const std::optional<Input::Pointer>& pointer)
		{
			m_input->pointer = pointer;
			m_world.Update(c_frameSeconds);
		}

	private:
		Scene::World m_world;
		Scene::Level& m_level = m_world.AddLevel();
		ScriptedInput* m_input = nullptr;
	};

	bool ClicksAre(std::initializer_list<const char*> clicks)
	{
		return std::ranges::equal(Testing::g_clicks, clicks, [](const std::string& a, const char* b) { return a == b; });
	}

	void TestClick()
	{
		UIWorld ui;
		UI::Button& button = ui.AddButton("A", 100.0f, 100.0f, 200.0f, 50.0f, 0);
		ui.Frame(Hover(150.5f, 120.5f));
		Check(button.GetState() == UI::ButtonState::Hover && &button.GetColor() == &button.hoverColor && ClicksAre({}),
			"a button under the pointer hovers in the frame that it starts");
		ui.Frame(Press(150.5f, 120.5f));
		Check(button.GetState() == UI::ButtonState::Pressed && &button.GetColor() == &button.pressedColor && ClicksAre({}),
			"pressing the button presses it without a click");
		ui.Frame(Hold(160.5f, 125.5f));
		Check(button.GetState() == UI::ButtonState::Pressed && ClicksAre({}), "it stays pressed while the button is held over it");
		ui.Frame(Release(160.5f, 125.5f));
		Check(ClicksAre({ "A A" }) && button.GetState() == UI::ButtonState::Hover, "releasing it over the button clicks it once");
		ui.Frame(Hover(160.5f, 125.5f));
		ui.Frame(Release(160.5f, 125.5f));
		Check(ClicksAre({ "A A" }), "a release without a press does not click");

		ui.Frame(QuickClick(150.5f, 120.5f));
		Check(ClicksAre({ "A A", "A A" }) && button.GetState() == UI::ButtonState::Hover, "a press and a release in one frame click");
		ui.Frame(Press(150.5f, 120.5f));
		ui.Frame(ReleaseAndPress(150.5f, 120.5f));
		Check(ClicksAre({ "A A", "A A", "A A" }) && button.GetState() == UI::ButtonState::Pressed,
			"a release and a press in one frame, the button down at its end, click and hold the press again");
		ui.Frame(Release(150.5f, 120.5f));
		Check(ClicksAre({ "A A", "A A", "A A", "A A" }), "and the release of that press clicks");

		ui.Frame(QuickClick(100.0f, 100.0f));
		ui.Frame(QuickClick(299.99f, 149.99f));
		Check(Testing::g_clicks.size() == 6, "the rectangle holds its left and top edges");
		ui.Frame(QuickClick(300.0f, 120.0f));
		ui.Frame(QuickClick(150.0f, 150.0f));
		ui.Frame(QuickClick(99.99f, 120.0f));
		Check(Testing::g_clicks.size() == 6, "it does not hold its right and bottom edges, nor what is outside");
		ui.Frame(Hover(10.0f, 10.0f));
		Check(button.GetState() == UI::ButtonState::Normal, "a button that the pointer left is normal");
	}

	void TestPressOutside()
	{
		UIWorld ui;
		UI::Button& button = ui.AddButton("A", 100.0f, 100.0f, 200.0f, 50.0f, 0);
		ui.Frame(Press(10.5f, 10.5f));
		ui.Frame(Hold(150.5f, 120.5f));
		Check(button.GetState() == UI::ButtonState::Normal, "a press from outside does not hover a button");
		ui.Frame(Release(150.5f, 120.5f));
		Check(ClicksAre({}) && button.GetState() == UI::ButtonState::Hover, "pressing outside and releasing inside does not click");
	}

	void TestLeaveAndReturn()
	{
		UIWorld ui;
		UI::Button& a = ui.AddButton("A", 100.0f, 100.0f, 200.0f, 50.0f, 0);
		UI::Button& b = ui.AddButton("B", 100.0f, 300.0f, 200.0f, 50.0f, 0);
		ui.Frame(Press(150.5f, 120.5f));
		ui.Frame(Hold(500.5f, 500.5f));
		Check(a.GetState() == UI::ButtonState::Normal && ClicksAre({}), "a pressed button that the pointer left is normal");
		ui.Frame(Hold(150.5f, 330.5f));
		Check(a.GetState() == UI::ButtonState::Normal && b.GetState() == UI::ButtonState::Normal,
			"another button does not hover while a press is held");
		ui.Frame(Hold(150.5f, 120.5f));
		Check(a.GetState() == UI::ButtonState::Pressed, "it is pressed again when the pointer comes back");
		ui.Frame(Release(150.5f, 120.5f));
		Check(ClicksAre({ "A A" }), "pressing, leaving, coming back and releasing clicks");

		ui.Frame(Press(150.5f, 120.5f));
		ui.Frame(Release(500.5f, 500.5f));
		ui.Frame(Hover(150.5f, 120.5f));
		Check(ClicksAre({ "A A" }) && a.GetState() == UI::ButtonState::Hover, "releasing outside does not click");
		ui.Frame(Press(150.5f, 120.5f));
		ui.Frame(Release(150.5f, 330.5f));
		Check(ClicksAre({ "A A" }) && b.GetState() == UI::ButtonState::Hover, "releasing over another button clicks neither");
	}

	void TestTopmost()
	{
		UIWorld ui;
		UI::Button& a = ui.AddButton("A", 100.0f, 100.0f, 200.0f, 50.0f, 0);
		UI::Button& b = ui.AddButton("B", 150.0f, 110.0f, 100.0f, 50.0f, 0);
		UI::Button& c = ui.AddButton("C", 400.0f, 100.0f, 200.0f, 50.0f, 1);
		UI::Button& d = ui.AddButton("D", 450.0f, 110.0f, 100.0f, 50.0f, 0);
		ui.Frame(Hover(160.5f, 120.5f));
		Check(a.GetState() == UI::ButtonState::Normal && b.GetState() == UI::ButtonState::Hover,
			"of equal orders, the later game object is under the pointer");
		ui.Frame(QuickClick(160.5f, 120.5f));
		Check(ClicksAre({ "B B" }), "only the topmost button is clicked");
		ui.Frame(QuickClick(460.5f, 120.5f));
		Check(ClicksAre({ "B B", "C C" }) && c.GetState() == UI::ButtonState::Hover && d.GetState() == UI::ButtonState::Normal,
			"a larger order is on top of a later game object");
		ui.Frame(QuickClick(110.5f, 120.5f));
		Check(ClicksAre({ "B B", "C C", "A A" }), "where only the lower button is, it is clicked");

		// Added before the UI module of the frame of the press, after the starts of that frame.
		UI::Button* late = nullptr;
		ui.GetLevel().CreateGameObject("Adder")->AddComponent<Testing::EarlyUpdate>()->action = [&]
		{
			if (late == nullptr)
			{
				late = &ui.AddButton("Late", 100.0f, 100.0f, 200.0f, 50.0f, 1);
			}
		};
		ui.Frame(Press(110.5f, 120.5f));
		Check(late != nullptr && !late->HasStarted() && late->GetState() == UI::ButtonState::Normal &&
			a.GetState() == UI::ButtonState::Pressed, "a button that has not started is not under the pointer");
		ui.Frame(Release(110.5f, 120.5f));
		Check(ClicksAre({ "B B", "C C", "A A" }) && late->GetState() == UI::ButtonState::Hover && a.GetState() == UI::ButtonState::Normal,
			"once started it is on top, so the release of the press of the button under it clicks neither");
		ui.Frame(QuickClick(110.5f, 120.5f));
		Check(ClicksAre({ "B B", "C C", "A A", "Late Late" }), "and a new press clicks it");
	}

	void TestCancel()
	{
		UIWorld ui;
		UI::Button& a = ui.AddButton("A", 100.0f, 100.0f, 200.0f, 50.0f, 0);
		ui.Frame(Press(150.5f, 120.5f));
		a.GetGameObject().active = false;
		ui.Frame(Hold(150.5f, 120.5f));
		Check(a.GetState() == UI::ButtonState::Normal, "an inactive button is normal");
		a.GetGameObject().active = true;
		ui.Frame(Release(150.5f, 120.5f));
		Check(ClicksAre({}), "a press ends when its game object becomes inactive, also if it is active again before the release");

		Scene::GameObject* const parent = ui.GetLevel().CreateGameObject("Parent");
		a.GetGameObject().transform.SetParent(&parent->transform);
		ui.Frame(Press(150.5f, 120.5f));
		parent->active = false;
		ui.Frame(Hold(150.5f, 120.5f));
		parent->active = true;
		ui.Frame(Release(150.5f, 120.5f));
		Check(ClicksAre({}), "a press ends when an ancestor becomes inactive");

		ui.Frame(Press(150.5f, 120.5f));
		ui.Frame(std::nullopt);
		Check(a.GetState() == UI::ButtonState::Normal, "a button is normal without a pointer");
		ui.Frame(Release(150.5f, 120.5f));
		Check(ClicksAre({}), "a press ends when the pointer goes away");

		UI::Button& b = ui.AddButton("B", 100.0f, 300.0f, 200.0f, 50.0f, 0);
		ui.Frame(Hover(10.5f, 10.5f));
		ui.Frame(Press(150.5f, 320.5f));
		b.GetGameObject().Destroy();
		ui.Frame(Hold(150.5f, 320.5f));
		ui.Frame(Release(150.5f, 320.5f));
		Check(ClicksAre({}) && ui.GetLevel().GetGameObjects().size() == 2, "a press ends when its button is destroyed");

		// Deleted at the end of the frame of the press, after the UI module took it, and replaced at the same place.
		UI::Button& c = ui.AddButton("C", 100.0f, 300.0f, 200.0f, 50.0f, 0);
		bool destroyed = false;
		ui.GetLevel().CreateGameObject("Deleter")->AddComponent<Testing::LateUpdate>()->action = [&]
		{
			if (!destroyed && c.GetState() == UI::ButtonState::Pressed)
			{
				c.GetGameObject().Destroy();
				destroyed = true;
			}
		};
		ui.Frame(Hover(10.5f, 10.5f));
		ui.Frame(Press(150.5f, 320.5f));
		ui.AddButton("E", 100.0f, 300.0f, 200.0f, 50.0f, 0);
		ui.Frame(Hold(150.5f, 320.5f));
		ui.Frame(Release(150.5f, 320.5f));
		Check(destroyed && ClicksAre({}), "a press ends when its button is deleted, and another button there does not take it");
		ui.Frame(QuickClick(150.5f, 320.5f));
		Check(ClicksAre({ "E E" }), "the button there clicks with a new press");
	}

	void TestEnabled()
	{
		UIWorld ui;
		UI::Button& lower = ui.AddButton("Lower", 100.0f, 100.0f, 200.0f, 50.0f, 0);
		UI::Button& upper = ui.AddButton("Upper", 100.0f, 100.0f, 200.0f, 50.0f, 1);
		upper.enabled = false;
		ui.Frame(QuickClick(150.5f, 120.5f));
		Check(ClicksAre({ "Lower Lower" }) && upper.GetState() == UI::ButtonState::Normal && lower.GetState() == UI::ButtonState::Hover,
			"a button that is not enabled lets the pointer through to the one under it");
		upper.enabled = true;
		ui.Frame(QuickClick(150.5f, 120.5f));
		Check(ClicksAre({ "Lower Lower", "Upper Upper" }), "enabled it is on top and clicks");

		ui.Frame(Press(150.5f, 120.5f));
		upper.enabled = false;
		ui.Frame(Hold(150.5f, 120.5f));
		Check(upper.GetState() == UI::ButtonState::Normal, "a pressed button that is not enabled any more is normal");
		upper.enabled = true;
		ui.Frame(Release(150.5f, 120.5f));
		Check(ClicksAre({ "Lower Lower", "Upper Upper" }), "and its press has ended");

		Testing::ClickLog& log = *upper.GetGameObject().GetComponent<Testing::ClickLog>();
		log.enabled = false;
		ui.Frame(QuickClick(150.5f, 120.5f));
		Check(ClicksAre({ "Lower Lower", "Upper Upper" }), "a listener that is not enabled does not hear the click");
		log.enabled = true;
		ui.Frame(QuickClick(150.5f, 120.5f));
		Check(ClicksAre({ "Lower Lower", "Upper Upper", "Upper Upper" }), "and hears the next one once enabled");
	}

	void TestListenerChanges()
	{
		UIWorld ui;
		UI::Button& a = ui.AddButton("A", 100.0f, 100.0f, 200.0f, 50.0f, 0);
		Scene::GameObject& aObject = a.GetGameObject();
		aObject.GetComponent<Testing::ClickLog>()->onClick = [&](UI::Button& button) { button.GetGameObject().Destroy(); };
		aObject.AddComponent<Testing::ClickLog>();
		ui.Frame(QuickClick(150.5f, 120.5f));
		Check(ClicksAre({ "A A" }) && ui.GetLevel().GetGameObjects().empty(),
			"a listener can destroy its game object during a click, and the next listener does not hear it");
		ui.Frame(QuickClick(150.5f, 120.5f));
		Check(ClicksAre({ "A A" }), "the deleted button no longer clicks");

		UI::Button& b = ui.AddButton("B", 100.0f, 100.0f, 200.0f, 50.0f, 0);
		b.GetGameObject().GetComponent<Testing::ClickLog>()->onClick = [](UI::Button& button) { button.GetGameObject().active = false; };
		b.GetGameObject().AddComponent<Testing::ClickLog>();
		ui.Frame(Hover(10.5f, 10.5f));
		ui.Frame(QuickClick(150.5f, 120.5f));
		Check(ClicksAre({ "A A", "B B" }) && b.GetState() == UI::ButtonState::Normal,
			"a listener can deactivate its game object during a click; the next listener does not hear it and the button is normal");
	}

	void TestModuleChecks()
	{
		{
			Scene::World world;
			world.AddLevel().CreateGameObject("Lonely")->AddComponent<UI::Button>();
			bool thrown = false;
			try
			{
				world.Update(c_frameSeconds);
			}
			catch (const std::logic_error&)
			{
				thrown = true;
			}
			Check(thrown, "a button in a world without a UI module throws std::logic_error in Start");
		}
		{
			UIWorld ui;
			ui.AddButton("Bad", 100.0f, 100.0f, 200.0f, 50.0f, 0).hoverColor.x = 2.0f;
			CheckThrowsWith([&] { ui.Frame(Hover(10.5f, 10.5f)); }, { "The Button of the game object \"Bad\": the hoverColor (2," },
				"the UI module checks the buttons");
		}
	}

	void TestButtonRoundTrip()
	{
		Scene::World world;
		Scene::Level& level = world.AddLevel();
		Scene::GameObject* const gameObject = level.CreateGameObject("Play");
		gameObject->AddComponent<UI::ScreenRect>();
		UI::Button* const button = gameObject->AddComponent<UI::Button>();
		button->normalColor = { 0.5f, 0.25f, 0.125f, 1.0f };
		button->hoverColor = { 0.75f, 0.5f, 0.25f, 0.5f };
		button->pressedColor = { 0.0625f, 0.125f, 0.25f, 0.75f };
		button->sheet = "Sprites/Hud.json";
		button->frame = "panel";

		const std::vector<std::byte> data = Scene::LevelFile::Save(level);
		const Scene::Level& loaded = Scene::LevelFile::Load(world, data);
		Check(Scene::LevelFile::Save(loaded) == data, "a level with a button saves and loads the same");
		const UI::Button* const loadedButton = loaded.GetGameObjects()[0]->GetComponent<UI::Button>();
		Check(loadedButton != nullptr && loadedButton->normalColor.z == 0.125f && loadedButton->hoverColor.w == 0.5f &&
			loadedButton->pressedColor.x == 0.0625f && loadedButton->sheet == "Sprites/Hud.json" && loadedButton->frame == "panel" &&
			loadedButton->GetState() == UI::ButtonState::Normal, "every property of a Button loads, and its state starts normal");
	}

	void TestLevelRoundTrip()
	{
		Scene::World world;
		Scene::Level& level = world.AddLevel();
		Scene::GameObject* const title = level.CreateGameObject("Title");
		UI::ScreenRect* const rect = title->AddComponent<UI::ScreenRect>();
		rect->anchor = { 0.5f, 0.0f };
		rect->pivot = { 0.5f, 0.25f };
		rect->position = { -3.5f, 24.0f };
		rect->size = { 600.0f, 80.0f };
		rect->order = -3;
		UI::Text* const text = title->AddComponent<UI::Text>();
		text->font = "Fonts/NotoSansKR-Regular.font";
		text->text = "안녕 UI\n둘째 \"줄\"";
		text->size = 40.0f;
		text->color = { 1.0f, 0.5f, 0.25f, 0.75f };
		text->alignment = { 0.5f, 1.0f };
		text->wrap = true;

		const std::vector<std::byte> data = Scene::LevelFile::Save(level);
		const Scene::Level& loaded = Scene::LevelFile::Load(world, data);
		Check(Scene::LevelFile::Save(loaded) == data, "a level with UI components saves and loads the same");
		const UI::ScreenRect* const loadedRect = loaded.GetGameObjects()[0]->GetComponent<UI::ScreenRect>();
		const UI::Text* const loadedText = loaded.GetGameObjects()[0]->GetComponent<UI::Text>();
		Check(loadedRect != nullptr && loadedRect->anchor.x == 0.5f && loadedRect->pivot.y == 0.25f && loadedRect->position.x == -3.5f &&
			loadedRect->position.y == 24.0f && loadedRect->size.x == 600.0f && loadedRect->size.y == 80.0f && loadedRect->order == -3,
			"every property of a ScreenRect loads");
		Check(loadedText != nullptr && loadedText->font == text->font && loadedText->text == text->text && loadedText->size == 40.0f &&
			loadedText->color.y == 0.5f && loadedText->color.w == 0.75f && loadedText->alignment.x == 0.5f && loadedText->alignment.y == 1.0f &&
			loadedText->wrap, "every property of a Text loads");
	}
}

int main()
{
	// A failed assert writes to the console and does not open a window.
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

	try
	{
		TestCodepoints();
		TestSignedDistanceField();
		TestConvertFont();
		TestConvertTrueType();
		TestFontFile();
		TestUtf8();
		TestLayout();
		TestScreenRect();
		TestCheckText();
		TestCheckButton();
		TestClick();
		TestPressOutside();
		TestLeaveAndReturn();
		TestTopmost();
		TestCancel();
		TestEnabled();
		TestListenerChanges();
		TestModuleChecks();
		TestButtonRoundTrip();
		TestLevelRoundTrip();
		std::printf("%d checks, %d failed\n", g_checks, g_failures);
		return g_failures == 0 ? 0 : 1;
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}
}
