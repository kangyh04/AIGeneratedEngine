#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Common
{
	// Base64 with padding (RFC 4648, section 4), in which JSON strings of saves hold bytes.
	inline std::string EncodeBase64(std::span<const std::byte> bytes)
	{
		constexpr std::string_view c_alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		constexpr uint32_t c_sixBits = 0x3F;
		std::string text;
		text.reserve((bytes.size() + 2) / 3 * 4);
		for (size_t i = 0; i < bytes.size(); i += 3)
		{
			const size_t count = std::min<size_t>(3, bytes.size() - i);
			uint32_t group = 0;
			for (size_t j = 0; j < 3; j++)
			{
				group = (group << 8) | (j < count ? static_cast<uint32_t>(bytes[i + j]) : 0u);
			}
			for (size_t j = 0; j < 4; j++)
			{
				text += j <= count ? c_alphabet[(group >> (18 - 6 * j)) & c_sixBits] : '=';
			}
		}
		return text;
	}

	// Nothing for text that EncodeBase64 does not write: a length that is not a multiple of 4, another character, padding
	// elsewhere than at the end, or bits that the padding drops that are not zero.
	inline std::optional<std::vector<std::byte>> DecodeBase64(std::string_view text)
	{
		static constexpr uint8_t c_invalid = 0xFF;
		constexpr std::array<uint8_t, 256> c_values = []
		{
			std::array<uint8_t, 256> values = {};
			values.fill(c_invalid);
			constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
			for (size_t i = 0; i < alphabet.size(); i++)
			{
				values[static_cast<uint8_t>(alphabet[i])] = static_cast<uint8_t>(i);
			}
			return values;
		}();
		if (text.size() % 4 != 0)
		{
			return std::nullopt;
		}
		std::vector<std::byte> bytes;
		bytes.reserve(text.size() / 4 * 3);
		for (size_t i = 0; i < text.size(); i += 4)
		{
			const bool last = i + 4 == text.size();
			const size_t padding = last ? (text[i + 3] == '=') + (text[i + 2] == '=' && text[i + 3] == '=') : 0;
			uint32_t group = 0;
			for (size_t j = 0; j < 4; j++)
			{
				const uint8_t value = j < 4 - padding ? c_values[static_cast<uint8_t>(text[i + j])] : 0;
				if (value == c_invalid)
				{
					return std::nullopt;
				}
				group = (group << 6) | value;
			}
			const size_t count = 3 - padding;
			// The bits below the last byte, which padding leaves out, are zero in text that EncodeBase64 writes.
			if ((group & ((1u << (8 * (3 - count))) - 1)) != 0)
			{
				return std::nullopt;
			}
			for (size_t j = 0; j < count; j++)
			{
				bytes.push_back(static_cast<std::byte>(group >> (16 - 8 * j)));
			}
		}
		return bytes;
	}
}
