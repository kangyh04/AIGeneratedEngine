#include "FontFile.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

// Format, little-endian, with no padding:
//   char[4] magic "CFNT", uint32 version,
//   uint32 emPixels, float ascent, float descent, float lineHeight, float edgeValue, float valuePerTexel,
//   uint32 atlasWidth, uint32 atlasHeight, uint32 glyphCount, uint32 kerningCount,
//   glyphCount glyphs of uint32 codepoint, float advance, int16 left, int16 top, uint16 x, uint16 y, uint16 width, uint16 height,
//   kerningCount pairs of uint32 first, uint32 second, float amount,
//   uint8 atlas[atlasWidth * atlasHeight]
// The values are those of FontData, in its order; floats are IEEE 754 binary32.

namespace Fonts
{
	namespace
	{
		constexpr std::array<char, 4> c_magic = { 'C', 'F', 'N', 'T' };
		constexpr uint32_t c_version = 1;
		constexpr size_t c_headerBytes = sizeof(c_magic) + 11 * sizeof(uint32_t);
		constexpr size_t c_glyphBytes = 2 * sizeof(uint32_t) + 6 * sizeof(uint16_t);
		constexpr size_t c_kerningBytes = 3 * sizeof(uint32_t);
		constexpr uint32_t c_maxCodepoint = 0x10FFFF;
		constexpr uint32_t c_firstSurrogate = 0xD800;
		constexpr uint32_t c_lastSurrogate = 0xDFFF;

		constexpr std::string_view c_dataSource = "Font data";
		constexpr std::string_view c_saveSource = "Font to save";

		[[noreturn]] void Fail(std::string_view source, std::string_view message)
		{
			throw std::runtime_error(std::format("{}: {}.", source, message));
		}

		bool IsScalarValue(uint32_t codepoint)
		{
			return codepoint <= c_maxCodepoint && (codepoint < c_firstSurrogate || codepoint > c_lastSurrogate);
		}

		// False for NaN.
		bool IsWithin(float value, float low, float high)
		{
			return value >= low && value <= high;
		}

		// The checks of everything but the counts, which Load checks before it reads the arrays.
		void CheckValues(const FontData& font, std::string_view source)
		{
			const float maxMetric = c_maxMetricEms * static_cast<float>(font.emPixels);
			if (!IsWithin(font.ascent, 0.0f, maxMetric) || !IsWithin(font.descent, -maxMetric, 0.0f) || !(font.lineHeight > 0.0f) ||
				!(font.lineHeight <= maxMetric))
			{
				Fail(source, std::format("the ascent {}, the descent {} or the line height {} is outside 0 to {}, -{} to 0 and above 0 to {}",
					font.ascent, font.descent, font.lineHeight, maxMetric, maxMetric, maxMetric));
			}
			if (!(font.edgeValue > 0.0f && font.edgeValue < 1.0f) || !(font.valuePerTexel > 0.0f && font.valuePerTexel <= 1.0f))
			{
				Fail(source, std::format("the edge value {} is not between 0 and 1, or the value per texel {} is not above 0 and at most 1",
					font.edgeValue, font.valuePerTexel));
			}
			for (size_t i = 0; i < font.glyphs.size(); i++)
			{
				const Glyph& glyph = font.glyphs[i];
				if (i == 0 ? glyph.codepoint != c_notdefCodepoint : !IsScalarValue(glyph.codepoint))
				{
					Fail(source, i == 0 ? std::format("the first glyph has the code point {:#x} instead of that of .notdef", glyph.codepoint) :
						std::format("glyph {} has the code point {:#x}, which is not a Unicode scalar value", i, glyph.codepoint));
				}
				if (i > 1 && glyph.codepoint <= font.glyphs[i - 1].codepoint)
				{
					Fail(source, std::format("glyph {} has the code point U+{:04X}, which does not follow U+{:04X} of the glyph before it", i,
						glyph.codepoint, font.glyphs[i - 1].codepoint));
				}
				if (!IsWithin(glyph.advance, 0.0f, maxMetric))
				{
					Fail(source, std::format("glyph {} has the advance {} outside 0 to {}", i, glyph.advance, maxMetric));
				}
				if (uint32_t{ glyph.x } + glyph.width > font.atlasWidth || uint32_t{ glyph.y } + glyph.height > font.atlasHeight)
				{
					Fail(source, std::format("glyph {} has the rectangle at ({}, {}) of {} x {} texels, outside the atlas of {} x {}", i, glyph.x,
						glyph.y, glyph.width, glyph.height, font.atlasWidth, font.atlasHeight));
				}
			}
			for (size_t i = 0; i < font.kerning.size(); i++)
			{
				const KerningPair& pair = font.kerning[i];
				if (i > 0 && (pair.first < font.kerning[i - 1].first || (pair.first == font.kerning[i - 1].first && pair.second <= font.kerning[i - 1].second)))
				{
					Fail(source, std::format("kerning pair {} repeats or is out of order", i));
				}
				for (const uint32_t codepoint : { pair.first, pair.second })
				{
					const auto glyphs = std::span(font.glyphs).subspan(1);
					const auto found = std::lower_bound(glyphs.begin(), glyphs.end(), codepoint,
						[](const Glyph& glyph, uint32_t value) { return glyph.codepoint < value; });
					if (found == glyphs.end() || found->codepoint != codepoint)
					{
						Fail(source, std::format("kerning pair {} has the code point {:#x}, which has no glyph", i, codepoint));
					}
				}
				if (!IsWithin(pair.amount, -maxMetric, maxMetric))
				{
					Fail(source, std::format("kerning pair {} has the amount {} outside -{} to {}", i, pair.amount, maxMetric, maxMetric));
				}
			}
		}

		void CheckCounts(uint32_t emPixels, uint32_t atlasWidth, uint32_t atlasHeight, size_t glyphCount, size_t kerningCount, std::string_view source)
		{
			if (emPixels == 0 || emPixels > c_maxEmPixels)
			{
				Fail(source, std::format("the em is {} pixels instead of 1 to {}", emPixels, c_maxEmPixels));
			}
			if (atlasWidth == 0 || atlasWidth > c_maxAtlasSize || atlasHeight == 0 || atlasHeight > c_maxAtlasSize)
			{
				Fail(source, std::format("the atlas is {} x {} texels instead of 1 to {} along each side", atlasWidth, atlasHeight, c_maxAtlasSize));
			}
			if (glyphCount == 0 || glyphCount > c_maxGlyphs)
			{
				Fail(source, std::format("it has {} glyphs instead of 1 to {}", glyphCount, c_maxGlyphs));
			}
			if (kerningCount > c_maxKerningPairs)
			{
				Fail(source, std::format("it has {} kerning pairs, more than {}", kerningCount, c_maxKerningPairs));
			}
		}

		template <typename T>
		void Append(std::vector<std::byte>& data, const T& value)
		{
			const auto bytes = std::as_bytes(std::span(&value, 1));
			data.insert(data.end(), bytes.begin(), bytes.end());
		}

		// Reads values one after another from data that Load has checked to be long enough.
		class Reader
		{
		public:
			explicit Reader(const std::byte* data) : m_data(data) {}

			template <typename T>
			T Read()
			{
				T value;
				std::memcpy(&value, m_data, sizeof(T));
				m_data += sizeof(T);
				return value;
			}

			const std::byte* GetPosition() const { return m_data; }

		private:
			const std::byte* m_data;
		};

		FontData Load(std::span<const std::byte> data, std::string_view source)
		{
			if (data.size() < c_headerBytes)
			{
				Fail(source, std::format("it has {} bytes, fewer than the {} of the header", data.size(), c_headerBytes));
			}
			Reader reader(data.data());
			if (reader.Read<std::array<char, 4>>() != c_magic)
			{
				Fail(source, "it does not start with \"CFNT\", so it is not a font file");
			}
			const uint32_t version = reader.Read<uint32_t>();
			if (version != c_version)
			{
				Fail(source, std::format("its version is {} instead of {}", version, c_version));
			}
			FontData font = {};
			font.emPixels = reader.Read<uint32_t>();
			font.ascent = reader.Read<float>();
			font.descent = reader.Read<float>();
			font.lineHeight = reader.Read<float>();
			font.edgeValue = reader.Read<float>();
			font.valuePerTexel = reader.Read<float>();
			font.atlasWidth = reader.Read<uint32_t>();
			font.atlasHeight = reader.Read<uint32_t>();
			const uint32_t glyphCount = reader.Read<uint32_t>();
			const uint32_t kerningCount = reader.Read<uint32_t>();
			CheckCounts(font.emPixels, font.atlasWidth, font.atlasHeight, glyphCount, kerningCount, source);
			// The counts within their limits keep the size far below 64 bits.
			const uint64_t atlasBytes = uint64_t{ font.atlasWidth } * font.atlasHeight;
			const uint64_t expected = c_headerBytes + glyphCount * c_glyphBytes + kerningCount * c_kerningBytes + atlasBytes;
			if (data.size() != expected)
			{
				Fail(source, std::format("it has {} bytes instead of the {} of its counts and atlas size", data.size(), expected));
			}

			font.glyphs.resize(glyphCount);
			for (Glyph& glyph : font.glyphs)
			{
				glyph.codepoint = reader.Read<uint32_t>();
				glyph.advance = reader.Read<float>();
				glyph.left = reader.Read<int16_t>();
				glyph.top = reader.Read<int16_t>();
				glyph.x = reader.Read<uint16_t>();
				glyph.y = reader.Read<uint16_t>();
				glyph.width = reader.Read<uint16_t>();
				glyph.height = reader.Read<uint16_t>();
			}
			font.kerning.resize(kerningCount);
			for (KerningPair& pair : font.kerning)
			{
				pair.first = reader.Read<uint32_t>();
				pair.second = reader.Read<uint32_t>();
				pair.amount = reader.Read<float>();
			}
			const auto atlas = reinterpret_cast<const uint8_t*>(reader.GetPosition());
			font.atlas.assign(atlas, atlas + atlasBytes);
			CheckValues(font, source);
			return font;
		}

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}
	}

	extern const uint64_t c_maxFontFileBytes = c_headerBytes + uint64_t{ c_maxGlyphs } * c_glyphBytes + uint64_t{ c_maxKerningPairs } * c_kerningBytes +
		uint64_t{ c_maxAtlasSize } * c_maxAtlasSize;

	std::vector<std::byte> SaveFont(const FontData& font)
	{
		CheckCounts(font.emPixels, font.atlasWidth, font.atlasHeight, font.glyphs.size(), font.kerning.size(), c_saveSource);
		if (font.atlas.size() != uint64_t{ font.atlasWidth } * font.atlasHeight)
		{
			Fail(c_saveSource, std::format("the atlas has {} texels instead of {} x {}", font.atlas.size(), font.atlasWidth, font.atlasHeight));
		}
		CheckValues(font, c_saveSource);

		std::vector<std::byte> data;
		Append(data, c_magic);
		Append(data, c_version);
		Append(data, font.emPixels);
		for (const float value : { font.ascent, font.descent, font.lineHeight, font.edgeValue, font.valuePerTexel })
		{
			Append(data, value);
		}
		for (const uint32_t value : { font.atlasWidth, font.atlasHeight, static_cast<uint32_t>(font.glyphs.size()), static_cast<uint32_t>(font.kerning.size()) })
		{
			Append(data, value);
		}
		for (const Glyph& glyph : font.glyphs)
		{
			Append(data, glyph.codepoint);
			Append(data, glyph.advance);
			Append(data, glyph.left);
			Append(data, glyph.top);
			for (const uint16_t value : { glyph.x, glyph.y, glyph.width, glyph.height })
			{
				Append(data, value);
			}
		}
		for (const KerningPair& pair : font.kerning)
		{
			Append(data, pair.first);
			Append(data, pair.second);
			Append(data, pair.amount);
		}
		const auto atlas = std::as_bytes(std::span(font.atlas));
		data.insert(data.end(), atlas.begin(), atlas.end());
		return data;
	}

	FontData LoadFont(std::span<const std::byte> data)
	{
		return Load(data, c_dataSource);
	}

	FontData LoadFontFile(const std::filesystem::path& path)
	{
		const std::string source = std::format("Font file {}", Utf8(path));

		// Each step does nothing on a stream that failed before, so one check at the end covers them all.
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		const std::streamoff size = file.tellg();
		if (size > static_cast<std::streamoff>(c_maxFontFileBytes))
		{
			Fail(source, std::format("it has {} bytes, more than the {} of the largest font", size, c_maxFontFileBytes));
		}
		std::vector<std::byte> data(size > 0 ? static_cast<size_t>(size) : 0);
		file.seekg(0);
		file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			Fail(source, "cannot read it");
		}
		return Load(data, source);
	}
}
