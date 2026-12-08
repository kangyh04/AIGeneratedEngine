#include "AssetPath.h"

#include <algorithm>
#include <array>
#include <format>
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

		[[noreturn]] void Reject(std::string_view path, std::string_view reason)
		{
			throw std::runtime_error(std::format("The asset path \"{}\" {}.", path, reason));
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
		if (path.empty())
		{
			Reject(path, "is empty");
		}
		if (path.front() == '/')
		{
			Reject(path, "starts with '/', so it is not relative to the asset root");
		}
		for (const char character : path)
		{
			if (static_cast<unsigned char>(character) < c_firstAllowedCharacter)
			{
				Reject(path, "has a character from 0 to 31");
			}
			if (c_reservedCharacters.find(character) != std::string_view::npos)
			{
				Reject(path, std::format("has '{}', which Windows reserves", character));
			}
		}
		for (size_t start = 0;;)
		{
			const size_t end = std::min(path.find('/', start), path.size());
			const std::string_view name = path.substr(start, end - start);
			if (name.empty())
			{
				Reject(path, "has an empty name");
			}
			if (name.back() == '.' || name.back() == ' ')
			{
				Reject(path, std::format("has the name \"{}\", which ends with a period or a space that Windows drops", name));
			}
			if (IsDevice(name))
			{
				Reject(path, std::format("has the name \"{}\", which Windows reserves for a device", name));
			}
			if (end == path.size())
			{
				break;
			}
			start = end + 1;
		}

		// The conversion throws std::system_error, a std::runtime_error, for text that is not UTF-8.
		return root / std::filesystem::path(std::u8string(path.begin(), path.end()));
	}
}
