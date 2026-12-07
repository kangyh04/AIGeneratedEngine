#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <cstdint>
#include <format>
#include <source_location>
#include <stdexcept>
#include <string>

namespace RHI
{
	using Microsoft::WRL::ComPtr;

	[[noreturn]] inline void ThrowHResult(HRESULT hr, const std::source_location& location)
	{
		throw std::runtime_error(std::format("HRESULT 0x{:08X}\n{}({})\n{}",
			static_cast<uint32_t>(hr), location.file_name(), location.line(), location.function_name()));
	}

	inline void ThrowIfFailed(HRESULT hr, const std::source_location& location = std::source_location::current())
	{
		if (FAILED(hr))
		{
			ThrowHResult(hr, location);
		}
	}

	// Checks arguments against the rules of the RHI headers, which are stricter than what Direct3D 12 itself checks.
	inline void Require(bool condition, const char* message)
	{
		if (!condition)
		{
			throw std::invalid_argument(message);
		}
	}

	inline std::wstring ToWide(const char* utf8)
	{
		const int length = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
		std::wstring wide(static_cast<size_t>(length), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide.data(), length);
		return wide;
	}

	inline void SetName(ID3D12Object& object, const char* utf8)
	{
		ThrowIfFailed(object.SetName(ToWide(utf8).c_str()));
	}
}
