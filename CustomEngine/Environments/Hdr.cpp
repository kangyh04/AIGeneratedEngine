#include "Hdr.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>

namespace Environments
{
	namespace
	{
		constexpr size_t c_bytesPerPixel = 4;	// Red, green and blue mantissas and the shared exponent.
		static_assert(c_maxHdrFileBytes == c_maxHdrHeaderBytes + 2 * uint64_t{ c_maxHdrWidth } * c_maxHdrHeight * c_bytesPerPixel);
		constexpr size_t c_exponent = 3;
		constexpr size_t c_channels = 3;
		// Radiance's COLXS, the excess of the exponent, plus the 8 bits of the mantissa.
		constexpr int c_exponentBias = 128 + 8;
		constexpr float c_mantissaRounding = 0.5f;

		constexpr std::string_view c_magics[] = { "#?RADIANCE", "#?RGBE" };
		constexpr std::string_view c_formatPrefix = "FORMAT=";
		constexpr std::string_view c_format = "32-bit_rle_rgbe";
		constexpr std::string_view c_exposurePrefix = "EXPOSURE=";
		constexpr std::string_view c_heightPrefix = "-Y ";
		constexpr std::string_view c_widthPrefix = " +X ";

		// A row in the new encoding starts with 2, 2 and its width in two bytes, whose first has no top bit. Radiance reads rows of
		// other widths, its MINELEN and MAXELEN, only in the old encoding.
		constexpr uint8_t c_newRowMark = 2;
		constexpr uint32_t c_minNewRowWidth = 8;
		constexpr uint32_t c_maxNewRowWidth = 0x7fff;
		constexpr uint8_t c_topBit = 0x80;
		constexpr uint8_t c_runFlag = 128;	// A count above it is a run of (count - 128) copies of the next byte.
		constexpr uint8_t c_repeatMark = 1;	// 1, 1, 1, n in the old encoding repeats the pixel before.
		constexpr int c_repeatShiftStep = 8;
		constexpr int c_maxRepeatShift = 24;	// A fourth marker in a row would count beyond 32 bits.

		constexpr std::string_view c_dataSource = "HDR data";

		[[noreturn]] void Fail(std::string_view source, std::string_view message)
		{
			throw std::runtime_error(std::format("{}: {}.", source, message));
		}

		[[noreturn]] void Fail(std::string_view source, uint32_t row, std::string_view message)
		{
			throw std::runtime_error(std::format("{}, row {}: {}.", source, row, message));
		}

		std::string_view Trim(std::string_view text)
		{
			constexpr std::string_view c_space = " \t\r";
			const size_t first = text.find_first_not_of(c_space);
			return first == std::string_view::npos ? std::string_view() : text.substr(first, text.find_last_not_of(c_space) - first + 1);
		}

		// Reads the bytes of the rows one after another.
		class Reader
		{
		public:
			Reader(std::span<const std::byte> data, size_t offset, std::string_view source) : m_data(data), m_offset(offset), m_source(source) {}

			uint8_t Byte(uint32_t row)
			{
				if (m_offset == m_data.size())
				{
					Fail(m_source, row, "the data ends in the row");
				}
				return static_cast<uint8_t>(m_data[m_offset++]);
			}

			void Bytes(uint8_t* destination, size_t count, uint32_t row)
			{
				if (count > m_data.size() - m_offset)
				{
					Fail(m_source, row, "the data ends in the row");
				}
				std::memcpy(destination, m_data.data() + m_offset, count);
				m_offset += count;
			}

			size_t GetLeft() const { return m_data.size() - m_offset; }

		private:
			std::span<const std::byte> m_data;
			size_t m_offset;
			std::string_view m_source;
		};

		// The next line of the header, without its '\n'.
		std::string_view Line(std::span<const std::byte> data, size_t& offset, std::string_view source)
		{
			const size_t limit = std::min(data.size(), size_t{ c_maxHdrHeaderBytes });
			const char* const text = reinterpret_cast<const char*>(data.data());
			const void* const end = offset < limit ? std::memchr(text + offset, '\n', limit - offset) : nullptr;
			if (end == nullptr)
			{
				Fail(source, std::format("the header does not end with an empty line within {} bytes", c_maxHdrHeaderBytes));
			}
			const std::string_view line(text + offset, static_cast<const char*>(end) - (text + offset));
			offset += line.size() + 1;
			return line;
		}

		// A count of the resolution line from the start of the text, which it consumes.
		uint32_t ReadSize(std::string_view& text, uint32_t limit, std::string_view name, std::string_view source)
		{
			uint32_t value = 0;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
			if (error != std::errc() || end == text.data())
			{
				Fail(source, std::format("the resolution line has no {}", name));
			}
			if (value == 0 || value > limit)
			{
				Fail(source, std::format("the {} is {} instead of 1 to {}", name, value, limit));
			}
			text.remove_prefix(end - text.data());
			return value;
		}

		// The new encoding: red, green, blue and exponent of the row one after another, each as chunks that start with a count.
		void ReadNewRow(Reader& reader, std::span<uint8_t> row, uint32_t width, uint32_t y, std::string_view source)
		{
			for (size_t channel = 0; channel < c_bytesPerPixel; channel++)
			{
				for (uint32_t x = 0; x < width;)
				{
					const uint8_t code = reader.Byte(y);
					const bool run = code > c_runFlag;
					const uint32_t count = run ? code - c_runFlag : code;
					if (count > width - x)
					{
						Fail(source, y, std::format("{} at pixel {} pass the end of the row", run ? std::format("a run of {} bytes", count) :
							std::format("{} literal bytes", count), x));
					}
					if (run)
					{
						const uint8_t value = reader.Byte(y);
						for (uint32_t i = 0; i < count; i++)
						{
							row[(x + i) * c_bytesPerPixel + channel] = value;
						}
					}
					else
					{
						for (uint32_t i = 0; i < count; i++)
						{
							row[(x + i) * c_bytesPerPixel + channel] = reader.Byte(y);
						}
					}
					x += count;
				}
			}
		}

		// The old encoding or flat pixels, after the first pixel, which is never a repeat.
		void ReadOldRow(Reader& reader, std::span<uint8_t> row, uint32_t width, uint32_t y, std::string_view source)
		{
			int shift = 0;
			for (uint32_t x = 1; x < width;)
			{
				uint8_t* const pixel = row.data() + size_t{ x } * c_bytesPerPixel;
				reader.Bytes(pixel, c_bytesPerPixel, y);
				if (pixel[0] != c_repeatMark || pixel[1] != c_repeatMark || pixel[2] != c_repeatMark)
				{
					x++;
					shift = 0;
					continue;
				}
				if (shift > c_maxRepeatShift)
				{
					Fail(source, y, std::format("more repeat markers follow one another at pixel {} than a count needs", x));
				}
				const uint64_t count = uint64_t{ pixel[c_exponent] } << shift;
				if (count > width - x)
				{
					Fail(source, y, std::format("a repeat of {} at pixel {} passes the end of the row", count, x));
				}
				for (uint64_t i = 0; i < count; i++)
				{
					std::memcpy(pixel + i * c_bytesPerPixel, pixel - c_bytesPerPixel, c_bytesPerPixel);
				}
				x += static_cast<uint32_t>(count);
				shift += c_repeatShiftStep;
			}
		}

		std::string Utf8(const std::filesystem::path& path)
		{
			const std::u8string text = path.u8string();
			return std::string(text.begin(), text.end());
		}
	}

	HdrImage LoadHdr(std::span<const std::byte> data, std::string_view source)
	{
		size_t offset = 0;
		const std::string_view magic = Trim(Line(data, offset, source));
		if (std::ranges::find(c_magics, magic) == std::end(c_magics))
		{
			Fail(source, "it does not start with \"#?RADIANCE\" or \"#?RGBE\", so it is not a Radiance picture");
		}
		double exposure = 1.0;
		for (std::string_view line = Line(data, offset, source); !Trim(line).empty(); line = Line(data, offset, source))
		{
			if (line.starts_with(c_formatPrefix) && Trim(line.substr(c_formatPrefix.size())) != c_format)
			{
				Fail(source, std::format("the format is \"{}\" instead of \"{}\"", Trim(line.substr(c_formatPrefix.size())), c_format));
			}
			if (line.starts_with(c_exposurePrefix))
			{
				const std::string_view text = Trim(line.substr(c_exposurePrefix.size()));
				double factor = 0.0;
				const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), factor);
				if (error != std::errc() || end != text.data() + text.size() || !(factor > 0.0) || !std::isfinite(factor))
				{
					Fail(source, std::format("the exposure \"{}\" is not a finite number above 0", text));
				}
				exposure *= factor;
			}
		}

		std::string_view resolution = Trim(Line(data, offset, source));
		if (!resolution.starts_with(c_heightPrefix))
		{
			Fail(source, std::format("the resolution line \"{}\" does not start with \"-Y \": only rows from the top are read", resolution));
		}
		resolution.remove_prefix(c_heightPrefix.size());
		const uint32_t height = ReadSize(resolution, c_maxHdrHeight, "height", source);
		if (!resolution.starts_with(c_widthPrefix))
		{
			Fail(source, "the resolution line does not go on with \" +X \": only pixels from the left are read");
		}
		resolution.remove_prefix(c_widthPrefix.size());
		const uint32_t width = ReadSize(resolution, c_maxHdrWidth, "width", source);
		if (!resolution.empty())
		{
			Fail(source, "the resolution line goes on after the width");
		}

		Reader reader(data, offset, source);
		HdrImage image = { width, height, std::vector<float>(size_t{ width } * height * c_channels) };
		std::vector<uint8_t> row(size_t{ width } * c_bytesPerPixel);
		const float scale = static_cast<float>(1.0 / exposure);
		const bool newEncoding = width >= c_minNewRowWidth && width <= c_maxNewRowWidth;
		for (uint32_t y = 0; y < height; y++)
		{
			std::array<uint8_t, c_bytesPerPixel> start;
			reader.Bytes(start.data(), start.size(), y);
			if (newEncoding && start[0] == c_newRowMark && start[1] == c_newRowMark && (start[2] & c_topBit) == 0)
			{
				const uint32_t length = uint32_t{ start[2] } << 8 | start[3];
				if (length != width)
				{
					Fail(source, y, std::format("the new run-length encoding gives the width {} instead of {}", length, width));
				}
				ReadNewRow(reader, row, width, y, source);
			}
			else
			{
				std::memcpy(row.data(), start.data(), start.size());
				ReadOldRow(reader, row, width, y, source);
			}

			float* const pixels = image.pixels.data() + size_t{ y } * width * c_channels;
			for (uint32_t x = 0; x < width; x++)
			{
				const uint8_t* const pixel = row.data() + size_t{ x } * c_bytesPerPixel;
				const int exponent = pixel[c_exponent];
				for (size_t channel = 0; channel < c_channels; channel++)
				{
					pixels[x * c_channels + channel] = exponent == 0 ? 0.0f :
						std::ldexp(pixel[channel] + c_mantissaRounding, exponent - c_exponentBias) * scale;
				}
			}
		}
		if (reader.GetLeft() != 0)
		{
			Fail(source, std::format("{} bytes follow the last row", reader.GetLeft()));
		}
		return image;
	}

	HdrImage LoadHdrFile(const std::filesystem::path& path)
	{
		const std::string source = std::format("HDR file {}", Utf8(path));

		// Each step does nothing on a stream that failed before, so one check at the end covers them all.
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		const std::streamoff size = file.tellg();
		if (size > static_cast<std::streamoff>(c_maxHdrFileBytes))
		{
			Fail(source, std::format("it has {} bytes, more than the {} of the largest picture", size, c_maxHdrFileBytes));
		}
		std::vector<std::byte> data(size > 0 ? static_cast<size_t>(size) : 0);
		file.seekg(0);
		file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!file)
		{
			Fail(source, "cannot read it");
		}
		return LoadHdr(data, source);
	}
}
