#include "AssetPath.h"

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <stdexcept>
#include <string>

namespace Scene
{
	namespace
	{
		// The rules follow "Naming Files, Paths, and Namespaces" of the Win32 documentation.
		constexpr std::string_view c_reservedCharacters = "\\:*?\"<>|";
		constexpr unsigned char c_firstAllowedCharacter = ' ';

		// Windows opens these devices instead of files, also when an extension follows, as in NUL.txt.
		constexpr std::array<std::string_view, 4> c_devices = { "CON", "PRN", "AUX", "NUL" };
		constexpr std::array<std::string_view, 2> c_numberedDevices = { "COM", "LPT" };
		constexpr std::array<std::string_view, 3> c_superscriptDigits = { "\xC2\xB9", "\xC2\xB2", "\xC2\xB3" };	// UTF-8

		// RFC 3629 section 4: no overlong forms, surrogates or code points above U+10FFFF.
		bool IsUtf8(std::string_view text)
		{
			constexpr unsigned char c_firstNonAscii = 0x80;
			constexpr unsigned char c_continuationMask = 0xC0;
			constexpr unsigned char c_continuationBits = 0x80;
			constexpr unsigned c_bitsPerContinuation = 6;
			constexpr char32_t c_surrogateMin = 0xD800;
			constexpr char32_t c_surrogateMax = 0xDFFF;
			constexpr char32_t c_maxCodePoint = 0x10FFFF;

			// The lead byte of each sequence length: the bits that mark it, the mask of those bits and the smallest code point that
			// needs that length.
			struct Lead
			{
				unsigned char bits;
				unsigned char mask;
				char32_t minCodePoint;
			};
			constexpr Lead c_leads[] = { { 0xC0, 0xE0, 0x80 }, { 0xE0, 0xF0, 0x800 }, { 0xF0, 0xF8, 0x10000 } };

			for (size_t i = 0; i < text.size();)
			{
				const unsigned char first = static_cast<unsigned char>(text[i]);
				if (first < c_firstNonAscii)
				{
					i++;
					continue;
				}
				const auto lead = std::ranges::find_if(c_leads, [&](const Lead& candidate) { return (first & candidate.mask) == candidate.bits; });
				const size_t length = static_cast<size_t>(lead - std::begin(c_leads)) + 2;
				if (lead == std::end(c_leads) || text.size() - i < length)
				{
					return false;
				}
				char32_t codePoint = first & static_cast<unsigned char>(~lead->mask);
				for (size_t k = 1; k < length; k++)
				{
					const unsigned char next = static_cast<unsigned char>(text[i + k]);
					if ((next & c_continuationMask) != c_continuationBits)
					{
						return false;
					}
					codePoint = (codePoint << c_bitsPerContinuation) | (next & static_cast<unsigned char>(~c_continuationMask));
				}
				if (codePoint < lead->minCodePoint || codePoint > c_maxCodePoint || (codePoint >= c_surrogateMin && codePoint <= c_surrogateMax))
				{
					return false;
				}
				i += length;
			}
			return true;
		}

		bool EqualsIgnoringCase(std::string_view a, std::string_view b)
		{
			const auto upper = [](char character) { return character >= 'a' && character <= 'z' ? static_cast<char>(character - 'a' + 'A') : character; };
			return std::ranges::equal(a, b, {}, upper, upper);
		}

		bool IsDevice(std::string_view name)
		{
			const std::string_view base = name.substr(0, name.find('.'));
			if (std::ranges::any_of(c_devices, [&](std::string_view device) { return EqualsIgnoringCase(base, device); }))
			{
				return true;
			}
			for (const std::string_view prefix : c_numberedDevices)
			{
				if (base.size() <= prefix.size() || !EqualsIgnoringCase(base.substr(0, prefix.size()), prefix))
				{
					continue;
				}
				const std::string_view number = base.substr(prefix.size());
				if ((number.size() == 1 && number[0] >= '1' && number[0] <= '9') || std::ranges::find(c_superscriptDigits, number) != c_superscriptDigits.end())
				{
					return true;
				}
			}
			return false;
		}
	}

	std::filesystem::path AssetFilePath(const std::filesystem::path& root, std::string_view path)
	{
		if (const std::optional<std::string> error = FindAssetPathError(path))
		{
			throw std::runtime_error(std::format("The asset path \"{}\" {}.", path, *error));
		}
		return root / std::filesystem::path(std::u8string(path.begin(), path.end()));
	}

	std::optional<std::string> FindAssetPathError(std::string_view path)
	{
		if (path.empty())
		{
			return "is empty";
		}
		if (path.front() == '/')
		{
			return "starts with '/', so it is not relative to the asset root";
		}
		for (const char character : path)
		{
			if (static_cast<unsigned char>(character) < c_firstAllowedCharacter)
			{
				return "has a character from 0 to 31";
			}
			if (c_reservedCharacters.find(character) != std::string_view::npos)
			{
				return std::format("has '{}', which Windows reserves", character);
			}
		}
		if (!IsUtf8(path))
		{
			return "is not UTF-8";
		}
		for (size_t start = 0;;)
		{
			const size_t end = std::min(path.find('/', start), path.size());
			const std::string_view name = path.substr(start, end - start);
			if (name.empty())
			{
				return "has an empty name";
			}
			if (name.back() == '.' || name.back() == ' ')
			{
				return std::format("has the name \"{}\", which ends with a period or a space that Windows drops", name);
			}
			if (IsDevice(name))
			{
				return std::format("has the name \"{}\", which Windows reserves for a device", name);
			}
			if (end == path.size())
			{
				return std::nullopt;
			}
			start = end + 1;
		}
	}
}
