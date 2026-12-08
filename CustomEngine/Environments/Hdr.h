#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace Environments
{
	// Limits of a picture, so that an untrusted file takes bounded memory: an 8k panorama of 8192 x 4096 pixels, within the 32767
	// pixels of a row that the new run-length encoding can count.
	constexpr uint32_t c_maxHdrWidth = 8192;
	constexpr uint32_t c_maxHdrHeight = 4096;
	constexpr uint32_t c_maxHdrHeaderBytes = 1u << 16;

	// A picture in linear RGB: red, green and blue of each pixel, rows from the top, each from the left.
	struct HdrImage
	{
		uint32_t width;
		uint32_t height;
		std::vector<float> pixels;
	};

	// Largest file within the limits above: twice the 4 bytes of each flat pixel, more than any of the encodings needs.
	constexpr uint64_t c_maxHdrFileBytes = c_maxHdrHeaderBytes + 2 * uint64_t{ c_maxHdrWidth } * c_maxHdrHeight * 4;

	// Reads a Radiance picture (.hdr) as Radiance's color.c does, treating it as untrusted:
	// - The header starts with the line "#?RADIANCE" or "#?RGBE" and ends with an empty line. A FORMAT line must name
	//   32-bit_rle_rgbe if there is one. EXPOSURE lines give factors already in the pixels, which the values are divided by. Other lines do not
	//   change the pixels and are skipped.
	// - The resolution line is "-Y <height> +X <width>": rows from the top, pixels from the left.
	// - A row from 8 to 32767 pixels wide can be new run-length encoded (2, 2, width / 256, width % 256, then red, green, blue and
	//   exponent each as runs and literals). Otherwise a row is old run-length encoded or flat (4-byte pixels, where 1, 1, 1, n after the first pixel repeats the pixel before
	//   n << shift times, the shift growing by 8 with each such marker in a row).
	// - A pixel is (mantissa + 0.5) * 2^(exponent - 136) for each of red, green and blue, 0 for the exponent 0.
	// Throws std::runtime_error, naming the source and the row, for data that breaks these rules, is cut short or longer, has a
	// size of 0 or above the limits, or a run past the end of its row.
	HdrImage LoadHdr(std::span<const std::byte> data, std::string_view source);

	// LoadHdr for a file, whose path the errors name ("HDR file <path>"). Also throws std::runtime_error if the file cannot be read
	// or has more than c_maxHdrFileBytes.
	HdrImage LoadHdrFile(const std::filesystem::path& path);
}
