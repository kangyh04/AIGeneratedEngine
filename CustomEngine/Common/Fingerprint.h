#pragma once

#include "..\Json\Json.h"

#include <cstdint>
#include <string_view>

namespace Common
{
	// FNV-1a of 64 bits over the value that the JSON data of an asset holds, which a save keeps with the run-time state that the
	// asset shapes, so that loading can tell that the asset changed since. The text and the binary data of a value (Json::WriteBinary)
	// have the same one. Not a checksum against corruption or tampering. Throws as Json::Parse does.
	inline uint64_t Fingerprint(std::string_view json)
	{
		constexpr uint64_t c_offsetBasis = 14695981039346656037ull;
		constexpr uint64_t c_prime = 1099511628211ull;
		uint64_t hash = c_offsetBasis;
		for (const char byte : Json::WriteBinary(Json::Parse(json, "The asset to fingerprint")))
		{
			hash = (hash ^ static_cast<unsigned char>(byte)) * c_prime;
		}
		return hash;
	}
}
