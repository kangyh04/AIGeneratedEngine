#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace Common
{
	// FNV-1a of 64 bits over the bytes of an asset file, which a save keeps with the run-time state that the asset shapes, so that
	// loading can tell that the asset changed since. Not a checksum against corruption or tampering.
	constexpr uint64_t Fingerprint(std::span<const std::byte> bytes)
	{
		constexpr uint64_t c_offsetBasis = 14695981039346656037ull;
		constexpr uint64_t c_prime = 1099511628211ull;
		uint64_t hash = c_offsetBasis;
		for (const std::byte byte : bytes)
		{
			hash = (hash ^ static_cast<uint64_t>(byte)) * c_prime;
		}
		return hash;
	}

	inline uint64_t Fingerprint(std::string_view text)
	{
		return Fingerprint(std::as_bytes(std::span(text)));
	}
}
